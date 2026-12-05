# Cascading styles and property animation — design

Status: approved 2026-12-03. Nothing is built. The task plan is
`2026-12-03-styles-animation-plan.md`.

## Intent

The LVGL comparison left two rows where gamegui has no answer:

| Row | LVGL | gamegui today |
|---|---|---|
| Styling | Cascading styles with state selectors, local styles | Each control reads its own imagery XML; a scheme names an imageset, a font and a few colours |
| Animation | `lv_anim` plus timelines, on any property | A two-state crossfade per window (`StateTransition`), nothing else |

This design gives gamegui both, shaped so later features (themes, parts,
inheritance, keyframes, render-only transforms) plug into the same
machinery, and so a frame that changes nothing costs what it costs today.

## Goals

- A style is a set of property values. Rules pick windows by type, class,
  name and state. Several rules cascade onto one window in a defined order.
- A window can carry local styles, with state selectors too.
- An animation moves any registered window property over time, with easing,
  delay, repeat and reverse. A timeline plays many of them as one unit that
  can pause, seek and run backwards.
- A state change can animate the properties it changes (style transitions).
- One property system serves the inspector, styles and animation. A property
  registered once is styleable and animatable with no further code.
- Existing layouts, skins, scripts and C++ callers keep working, and the
  gallery stays byte-identical on all four renderers until a phase changes a
  skin on purpose.

## Non-goals

- A CSS engine. No descendant or sibling combinators, no `calc()`, no media
  queries in this work. The selector grammar reserves the syntax for them.
- A new layout system. Layout properties become styleable; Clay still solves.
- Skeletal or sprite-sheet animation. Tracks animate property values.
- A visual animation editor.

## Anti-goals

- Style lookups inside `render()`. They would tax every frame and fight the
  draw cache.
- A second property registry next to cpp-props-nonintrusive.
- Rewriting every control's `render()` in one change.
- Any per-frame cost for windows that have no style rule and no animation.

## Constraints found in the code

- `properties.cpp` registers most built-in window classes with
  cpp-props-nonintrusive, with text forms for `Color`, `point`, `Size`,
  `Rect`, `SizeRule` and the enums. `props::property` gives typed access
  (`get<V>` / `set`) through an `object_ref`. Menu, Tooltip and
  DragContainer fall back to WindowBase. The registry covers a subset of
  what `<Properties>` takes: each control's `init()` parses its XML by hand
  and writes members without a setter, and the text effects, `TabStop`,
  `ChildAlign`, `Align`, `Stick` and `Area` are not registered.
- Setters call `WindowBase::invalidate()`. The draw cache (PR 41) and frame
  damage (PR 43) depend on that: a window whose setters ran re-renders, the
  rest replay cached quads, and an unchanged frame is skipped.
  `GAMEGUI_DRAW_CACHE=verify` reports a setter that forgot.
- `WindowBase` owns one `StateTransition`: `visualState()` numbers a
  control's looks, `syncVisualState()` runs from `draw()`, and `render()`
  crossfades two images with `Renderer::drawBlend`. Duration and easing come
  from the scheme's `<Transitions>` or a control's imagery node.
- `Easing` is a cubic Bezier and clamps its input to [0, 1];
  `StateTransition::weight` clamps the output.
- `draw()` snaps a look that changed while the window was not drawn
  (`m_lastDrawn`): a change made off screen is not replayed.
- Ticks are per window: `System::subscribeTick` keeps a vector, and
  `startAnimationTick()` exists for the window's own transition.
- States live in each control (`Button::States`, `Checkbox::visualState`).
  `System` knows the hovered, focused and capturing window.
- Skins are imagery names inside base templates (`<States><Hovered
  Background="ButtonMiddleHovered" .../>`). Colours and shapes are baked
  into imageset layers. A scheme adds named colours (`gui:schemeColor`).
- A window made by type alone is a bare object from the factory. A node
  with `file=` loads a template first (`createFromFile`), and only then
  takes the instance's name and its own `<Properties>`. There is no `class`
  attribute.
- Lua bindings sit in `systemscript.cpp` (LuaBridge3 on Luau).
  `web/playground/schema.json`, `docs/xml-reference.md` and
  `docs/window-types.md` are kept by hand and must follow XML changes.

## Approaches

**A. Pull, as LVGL does it.** `render()` asks `style(prop, part)` and the
library walks the window's style list at draw time, with a per-window cache.
Closest to LVGL. It touches every `render()`, puts lookups on the frame
path, and needs its own invalidation next to the draw cache's.

**B. Push through the property registry (picked).** Styles resolve only
when their inputs change: a state bit, a class, a sheet, a variable. The
result reaches the window through the setters it already has. Animations
write through the same setters. `render()` reads plain members as today, so
the draw path gains nothing, and `invalidate()` keeps the draw cache and
frame damage right without new code. Controls need no change to take part.

**C. Computed-style structs.** Each window holds a shared, immutable
`ComputedStyle` and `render()` reads from it; members such as `m_backColor`
go away. The cleanest end state, and the largest rewrite: every control,
every setter, every binding. B's resolved blocks are the same data, so C
stays reachable later, one control at a time.

For animation the same split exists: per-window `onTick` code (what
`StateTransition` does now) against one central animator. The central
animator wins on every count that matters here: one branch when idle, flat
storage, seekable timelines, one place to cancel when a window dies.

## Design

### One property system

A `PropertyTable` interns `(class, property name)` into a `PropId`
(16 bits) the first time a sheet, a script or an animation names it. Each
entry holds:

- the `props::property` and a typed accessor, resolved once;
- a value kind: `Float`, `Int`, `Bool`, `Color`, `Point`, `Size`, `Rect`,
  `SizeRule`, `Enum`, `Image`, `Font`, `String`, or `Text` for any other
  registered type;
- flags: `Animatable`, `AffectsLayout`, `Inherited` (reserved),
  `RenderOnly` (reserved);
- an interpolator for the kind.

`StyleValue` is a small tagged value (four floats, or a pointer, or an
interned string id). Sheets parse text into `StyleValue` once, with the
text forms `properties.cpp` already defines. A `Text` kind property is
styleable through `from_string` and steps instead of interpolating.

Anything registered with props is in reach: a new control, a game's own
window class, a part of a control (below). This is the single extension
point for "any property".

### State bits

`WindowBase` gains a 16-bit state mask, set by the library:

| Bit (low to high priority) | Set by |
|---|---|
| `Checked` | Checkbox, later tabs and list rows |
| `Focused` | input focus |
| `Hovered` | cursor enter and leave |
| `Pressed` | the control, when it shows its pressed look |
| `Open` | combo box, menu |
| `Disabled` | `setEnabled(false)` |
| `User1`..`User4` | scripts and C++ (`setState`) |

Each bit has one owner. `WindowBase` owns `Focused` and `Disabled` and
tracks `Hovered` by default. A control owns `Pressed`, `Checked` and `Open`
for itself, and sets them from the code paths that pick its look today
(Space pushes a Button with no capture; a Checkbox shows pushed only with
the cursor inside). The bits then agree with `visualState()` by
construction, which phase 5 needs to stay byte-identical. A quirk that is a
bug (a Button showing Hovered after a release away from it) gets its own
fix and its own pull request.

A change calls into the style engine only when the window has style data.
`visualState()` stays as it is until phase 5.

### Rules and selectors

```
Button                  type (matches derived classes too)
.danger                 class
#OkButton               window name
Button.danger:hovered   compound, with a state
Button:pressed:focused  several states, all required
Slider::track           a part of a control
```

A selector is one compound: optional type, any classes, optional name, any
states, optional part. The grammar keeps the space and `>` free for
combinators later.

Windows take classes from a new `class="a b"` attribute on their XML node
or their template's root, and from script (`addClass`, `removeClass`).

### Cascade

For one property, the winner is the declaration with the highest key:

1. **State weight.** The numeric value of the selector's state mask, as in
   LVGL. `:pressed` beats `:hovered`; `:disabled` beats both; no state is 0.
2. **Origin.** Scheme sheet, then application sheets in load order, then
   sheets attached to a window's ancestors from the outermost in, then the
   window's local styles. Origins are an ordered list of named layers, so a
   game can add its own. A sheet attached to a window covers that window
   and everything in it, as a Godot theme set on a control does: a HUD
   panel or a dark popup carries its own skin.
3. **Selector weight.** Name, then class count, then type.
4. **Source order.** Later wins.

A window's own value (the `<Properties>` of its own XML node, any setter
call) counts as a local declaration with no state. So a sheet's
`Button { Forecolor }` loses to a window that sets `<Forecolor>`, and a
sheet's `Button:hovered` wins over it while the cursor is there. LVGL
behaves the same way.

A template's `<Properties>` rank below every sheet: they are the control's
defaults, as a constructor's are. `base/label.xml` sets `<Font>Default`,
and a sheet's `.title { Font }` must still win on a Label made from it.

### Matching and resolving

- A sheet indexes its rules by type, class and name.
- Once a window has its name and classes (after the instance node's
  attributes are read, or at once for a window made by type), the engine
  collects the rules that can match its type chain, classes and name,
  orders them, and interns the list. `addClass`, a renamed window, a sheet
  loaded later, hot reload and `setVar` run the same match again. All
  windows with the same type, classes and attached-sheet chain share one
  `MatchedRules`. A window that matches nothing and has no local style
  keeps a null style pointer.
- Changes queue; they do not resolve on the spot. A state bit, `addClass`,
  `setStyle` or `setVar` marks the window, and the engine resolves each
  marked window once at the points where layouts flush today (before a
  draw, or on `System::updateStyles()`). Ten changes in one handler cost
  one resolve, and a setter's handler that changes state again during an
  apply is picked up by the same flush. Godot needs
  `begin_bulk_theme_override()` for this; a queue needs no call.
- `resolve(MatchedRules, state)` returns a `Resolved` block: a sorted array
  of `(PropId, value)` plus the transition specs in force. The block is
  memoised per `MatchedRules`, keyed by the state bits its rules mention. A
  state change that no rule cares about returns the same pointer and ends
  there.
- When the pointer differs, the engine walks the old and new blocks side by
  side. A property with a new value is set, or animated when a transition
  covers it. A property that left the block returns to the window's own
  value.

### Base values and the window's own values

Per styled window the engine keeps three things for each property it
holds: the base value (what the field held before the engine first wrote:
a constructor or template default), whether the window owns the property,
and the value the engine last wrote.

A window owns a property in two ways:

- Its own XML node sets it. The loader knows which elements the instance's
  `<Properties>` holds and marks them after `init()` has run; `init()` does
  not change. Template nodes mark nothing.
- A script or C++ code calls the setter. Before the engine writes a
  property again it compares the field with what it last wrote. A
  difference is a direct write: that value shows at once and becomes the
  window's own.

Stateless sheet rules skip owned properties. State rules apply over them
and give the own value back when they leave. A property no rule sets any
more returns to its own value, or to its base value when the window owns
none.

A change made while the window was not drawn in the last frame applies with
no transition. The engine reads `m_lastDrawn`, which `draw()` already
keeps, so the rule that a change made off screen is not replayed holds
without new code in `draw()`.

### Parts

Some things a style should reach are not windows: a progress bar's fill, a
slider's track, a list's rows, an edit box's selection. A control exposes
each as a part: a small struct registered with props, returned by
`partObject(name)`. `::part` selectors resolve against it with the same
table, cascade and animator. Child windows (a slider's thumb, a scroll
bar's arrows) are windows already; their templates give them a class.

### Variables

A value may name a variable: `$primary`. Variables come from the scheme's
`<Colors>` and a new `<Vars>`. The sheet records which rules use which
variable; changing one (a theme switch) drops the memoised blocks and
re-applies to styled windows only.

### XML

A scheme names its sheets; an application loads more.

```xml
<Scheme Name="default-ui">
    <Styles file="material.styles" />
</Scheme>
```

```xml
<Styles>
    <Style select="Button">
        <Forecolor>$text</Forecolor>
        <Transitions properties="Backcolor Forecolor" duration="0.15" easing="standard" />
    </Style>
    <Style select="Button:hovered">
        <Backcolor>0.95 0.95 0.95 1</Backcolor>
    </Style>
    <Style select="Button.danger:pressed">
        <Backcolor>0.8 0.2 0.2 1</Backcolor>
    </Style>
    <Style select=".title">
        <Font>Caption</Font>
    </Style>
</Styles>
```

A window's local styles sit beside its properties:

```xml
<Button name="Delete" class="danger">
    <Properties>
        <Text>Delete</Text>
    </Properties>
    <Style state="hovered">
        <TextGlowColor>1 0.3 0.3 1</TextGlowColor>
        <TextGlowSize>4</TextGlowSize>
    </Style>
</Button>
```

An element inside `<Style>` names a registered property; its text is the
property's text form. Phase 1 registers what has a getter and a setter
today and is missing from the registry: the seven text effect values,
`TabStop`, `ChildAlign`, and the classes of Menu, Tooltip and
DragContainer. The inspector lists them from then on, so its screenshot
changes in that phase and no other does. `<Transitions>` in a style is the
scheme's element with a property list; the float property `Transition`
(the imagery crossfade time) stays a property like any other. The compound
forms (`<TextGlow size="4">`), `Align`, `Stick` and `Area` stay
`<Properties>` only. `<Properties>` stays the window's own values.

### The animator

`System` owns one `Animator`. `System::tick` calls it when it holds a
running track, and not otherwise.

A **track** drives one property of one target (a window or a part):

- keys: `(time, value, easing to the next key)`. A plain from/to animation
  is two keys; `from` left out means "the value now".
- duration, delay, repeat count or forever, reverse on alternate runs,
  repeat delay, speed.
- at the end: hold the last value (it becomes the window's own value), or
  restore (the style engine applies its value again).

A track's value is a pure function of its local time. The animator writes
it through the property's setter only when it differs from the last value
written, and the setter's `invalidate()` does the rest. Nothing subscribes
to window ticks.

Tracks live in a pool with generation handles. A window carries one bit
saying it has tracks; its destructor cancels them when the bit is set.

A track pauses while its target is hidden (the window or a parent has
`Visible` off) and carries on when it shows again, as a Godot tween bound
to a node halts while the node is out of the tree. A pulse on a closed
window then costs nothing and keeps no frame from being skipped.
`whenHidden = "run"` turns this off, and tracks on `Visible` itself always
run. `Animator::step(delta)` advances time by hand, for tests. A
new track on the same target and property replaces the old one and starts
from the value on screen.

Explicit animations rank above styles: while a track runs on a property,
the style engine leaves it alone and applies its own value when the track
restores. Style transitions are tracks the engine owns, so a state change
half way through retargets them from the value on screen. Turning back
retraces the way come, as `StateTransition` does now.

`Easing` grows from a Bezier into a small tagged curve: cubic Bezier (all
current names keep their meaning), `steps(n)`, a C++ function, and Godot's
grid of a shape and a direction: `sine`, `quad`, `cubic`, `quart`, `quint`,
`expo`, `circ`, `back`, `elastic`, `bounce`, `spring`, each with `-in`,
`-out`, `-in-out` or `-out-in` (`back-out`, `elastic-in-out`). All have
closed forms.
Numeric kinds may leave [0, 1]; colours clamp per channel; crossfades clamp
the weight.

### Timelines

A `TimelineDef` is immutable and shared: entries of `(start time, target
path, property, keys)`, nested definitions with an offset, named labels,
and markers that fire a callback. It comes from XML, Lua or C++.

A `Timeline` is a definition bound to a root window: targets resolved by
path, plus a playhead, direction, speed and repeat count. It evaluates its
tracks at the playhead itself, so `seek`, `reverse` and `setProgress` are
exact at any moment, including while paused.

```xml
<Animations>
    <Timeline name="appear">
        <Track target="." property="Backcolor" from="1 1 1 0" duration="0.2" easing="standard" />
        <Track target="Title" property="Pos" by="0 -12" at="0.05" duration="0.25" easing="ease-out" />
        <Track target="Ok" property="Size" at="0.2">
            <Key time="0" value="60 28" />
            <Key time="0.15" value="76 30" easing="overshoot" />
            <Key time="0.25" value="70 28" />
        </Track>
    </Timeline>
</Animations>
```

Controls: `play`, `pause`, `resume`, `stop`, `reverse`, `seek(time | label)`,
`setProgress(0..1)`, `setSpeed`, `setRepeats(n | forever)`, `onDone`. This
covers `lv_anim_timeline` (add, start, pause, set_progress, set_reverse,
repeat, merge) and adds keyframes, labels and nesting.

`<Animations>` sits in one of two places. Inside a window's node in a
layout file or a template, its timelines belong to that window: target
paths start there, and a lookup by name walks from the given window up
through its parents. In a file of its own, named by the scheme
(`<Animations file="..."/>`) or loaded with `gui:loadAnimations`, its
timelines are global and checked last. `gui:timeline(name, wnd)` binds the
first match to `wnd`.

### Script and C++ API

```lua
wnd:addClass("danger")             wnd:removeClass("danger")
wnd:setState("User1", true)        wnd:hasState("Hovered")
wnd:setStyle{ Backcolor = c, state = "hovered" }
gui:loadStyles("game.styles")      gui:setVar("primary", c)

local a = wnd:animate{ Backcolor = c, duration = 0.3, easing = "ease-out",
                       delay = 0.1, repeats = 2, reverse = true, onDone = f }
a:cancel()

local t = gui:timeline("appear", wnd)
t:play()  t:reverse()  t:seek("settled")  t:setProgress(0.5)

-- steps run one after another unless marked parallel, as Godot's Tween does
local s = gui:sequence(wnd)
s:to{ Scale = 0.96, duration = 0.08, easing = "quad-out" }
s:to{ Scale = 1, duration = 0.2, easing = "back-out" }
s:parallel():to{ Modulate = c, duration = 0.2 }
s:wait(0.1)  s:call(f)  s:play()
```

A sequence builds an ordinary `TimelineDef`; the builder only works out the
start times.

C++ mirrors it: `System::styles()`, `System::animator()`,
`Animator::animate(target, prop, keys, options)` returning a handle, and
`Timeline`. A window sends `On_AnimationEnd` with the animation's name.

### Render-only properties

Five properties change how a window and everything in it draws, and
nothing else: no layout, no `On_Moved` or `On_Sized`, no solve.

| Property | Kind | Effect |
|---|---|---|
| `Modulate` | Color | multiplies the colour and alpha of the subtree's quads |
| `Opacity` | Float | the alpha of `Modulate`, as a property of its own |
| `Translate` | Point | moves the subtree, in GUI units |
| `Scale` | Point | scales the subtree about `Pivot`; one number sets both axes |
| `Pivot` | Point | the centre of `Scale`, as a share of the size; `0.5 0.5` by default |

There is no rotation: quads and clips stay rectangles on the axes.

Input follows the layout rectangle, not the drawn one, unless the window
sets `TransformInput`. Godot arrived at the same split: its controls gained
`offset_transform_*` properties with `offset_transform_visual_only` on by
default, after years of `scale` being reset by containers and tweens on
`position` fighting them.

`Modulate` multiplies each quad. Where a child overlaps its parent's
background, a half faded group shows the parent through the child. Fading a
group as one picture needs a render to texture and is not in this work.

### What existing features become

- `<Properties>`: the window's own values. No change.
- Scheme `<Colors>`: variables. `gui:schemeColor` keeps working.
- `setTransition`, `transition=` and `easing=` on imagery nodes, scheme
  `<Transitions>`: kept. In phase 5 they turn into a `<Transitions>`
  declaration for the imagery properties.
- `<States>` and `<StateImagery>`: kept, and the base templates stay the
  source of both skins. In phase 5 the loader reads them as style rules
  with state selectors over image properties, at template rank, and
  `StateTransition` becomes the animator's crossfade track. A window made
  by type alone stays as bare as it is today.
- The PropertyList inspector reads the same registry, so it shows parts and
  new properties without change.

## Safety: what may animate, and who wins

"Any property" means any property the registry marks animatable. Without
rules, a track could cut an edit box's text, fight the layout solver, or
leave a window stuck half way through a colour change. These rules close
those cases.

### What may animate

- Continuous kinds (`Float`, `Color`, `Point`, `Size`, `Rect`) animate
  unless the property is registered with `animate=no`.
- Discrete kinds (`Bool`, `Enum`, `Image`, `Font`, `String`) take step keys
  only. The track writes once when the playhead crosses a key, never per
  frame, so `Visible` or `Checked` in a timeline runs its handlers once.
- Refused, with one log line when the track is made: read-only properties,
  identity (`Name`, `Type`), and properties whose setter destroys data or
  changes behaviour (`MaxLength` cuts the text; `Password`, `Numeric`,
  `CacheDraw`, `Transition`).
- The animator clamps to a property's `min` and `max` attributes, which the
  inspector already reads. An overshoot curve cannot drive `Gap` below 0.
- A value that is not finite never reaches a setter.

### One writer per property

A property has four possible writers: the layout solver, the style engine,
a track, and direct calls (a script, C++ code, a control's own logic such
as a drag or `Align`). The rules give each property one writer at a time.

- **Track against track.** The new one replaces the old one and starts from
  the value on screen.
- **Track against style.** An explicit track outranks the style engine,
  which applies its own value when the track ends or restores.
- **Track against a direct write.** Before each write the animator compares
  the field with the value it last wrote. A difference means someone else
  set the property: the track ends and that value stays. The last writer
  wins and nothing fights.
- **Track against layout.** `Pos` and `Size` of a window a layout places
  belong to the solver. The animator refuses those tracks and names the
  alternatives: `Translate`, or the layout's inputs (`Width`, `Height`,
  `Gap`, `Padding`). Layout inputs may animate; each frame then solves that
  layout root, and the animator's statistics count it.
- **Style transitions.** The style engine records the animator's writes for
  a transition as its own writes, never as the window's own value. An
  interrupted transition cannot leave a half way colour behind as the value
  to return to.

### Loops and re-entry

- A setter runs handlers (`On_Sized`, `On_Moved`, events), and a handler
  may destroy the window, cancel the track or start new ones in the middle
  of a tick. The animator walks its pool by index, frees slots after the
  walk, and checks the handle again after each setter returns. Each case
  has a test.
- A `:hovered` rule that moves or resizes its window can push it from under
  the cursor, lose the state, move back and repeat. Input ignores the
  render-only properties unless `TransformInput` is set, so hover effects
  built on them cannot loop.
  The sheet loader warns when a `:hovered` or `:pressed` rule sets `Pos` or
  `Size`.
- A track's value is a function of its time alone. Springs use their closed
  form and no step-by-step integration, so a long frame cannot make one
  diverge.
- A setter that refuses a value ends its track with one warning, not one
  per frame.
- A track or timeline that repeats forever with no duration is refused.

### Getting back

- For a styled property the value shown is a function of four inputs: base
  value, own value, rules and state bits. Tracks are the only history.
  `wnd:resetStyles()` cancels the window's tracks and resolves again from
  those inputs; `gui:resetStyles()` does it for every styled window, and
  hot reload uses it.
- Each track keeps the value it started from. `a:cancel()` leaves the
  value on screen, `a:finish()` jumps to the end, `a:restore()` goes back
  to the start.
- A relative key (`by=`) resolves against the value captured when the
  timeline first bound its target. Playing it again does not drift, and
  `stop()` returns to the captured values.
- Seeking fires no markers and no `onDone` unless asked to.
- A track that repeats forever keeps frames from being skipped, by its
  nature. `gui:animationStats()` lists running tracks and the layout solves
  they cause, so a forgotten one is easy to find.

## What Godot's UI adds to this

Checked against the Godot 4 class reference and `scene/gui/button.cpp` on
2026-12-03. Taken into the design above:

- Controls fill a typed `theme_cache` when the theme changes and draw from
  it (`BIND_THEME_ITEM`, `_update_theme_item_cache`). Godot resolves on
  change and reads plain fields at draw, which is approach B.
- A theme set on a control covers its subtree: sheets attached to a window.
- Bulk overrides: the change queue.
- `Tween`: steps in sequence by default, the shape and direction grid of
  easings, a tween bound to a node that halts while the node is away,
  manual stepping, no endless loop without a duration.
- `modulate`, and the `offset_transform_*` group that is visual only by
  default: the render-only properties and `TransformInput`.
- A button's focus box drawn over its state box, and a style box's content
  margins: overlay slots and image margins in phase 5.

Godot has no state selectors, no cascade beyond type variations, and no
transition between a button's state boxes: `button.cpp` picks one box per
draw. Style transitions are where this design goes past it.

Noted and left out of this work:

- `StyleBoxFlat` draws a box from numbers: fill, border, corner radii,
  shadow. With the analytic rounded box already discussed for gamegui,
  those numbers become style properties, and a hover could animate a
  radius or a border instead of fading between two pictures. The most
  valuable step after phase 6.
- Focus neighbours (`focus_neighbor_*`, `focus_next`) for gamepad and
  keyboard navigation. gamegui has `TabStop` only.
- Mirrored style boxes and `layout_direction` for right-to-left languages.
- A `RESET` animation as the rest pose. Timelines here capture start
  values instead; gamegui saves no scenes that could keep a mid-animation
  value.

## What this asks of cpp-props-nonintrusive

Nothing blocks the work. The pinned commit (e36e733) already gives lookup
by name, the base chain, typed `get` and `set` through an `object_ref`,
text forms, the attribute string and each property's value type. Four
small additions make the result faster or cleaner. Each is a pull request
to the library and a pin bump here.

1. **An accessor bound to a run-time class.** `typed_property<T, V>` checks
   once and then costs one virtual call, but it needs the class at compile
   time. The animator holds a `WindowBase*` whose property may belong to
   `ScrollThumb`, five bases down. `property::set(object_ref, v)` compares
   the value type and walks the base chain on every call. Wanted: the same
   accessor made from a `class_info` and a property. Without it gamegui
   reaches into `aux::upcast` once per track and keeps the adjusted
   pointer. Needed by phase 2's 10,000-track gate.
2. **Text to value with no object.** A property reads text only into an
   owner (`from_string(owner, text)`). A sheet wants to read each value
   once, at load, and report a bad one with its file and line. gamegui can
   do that for the kinds it knows; for an enum or a game's own type it
   cannot. Wanted: `property::parse(text)` returning a `std::any` of the
   value type, empty on failure. Without it the engine reads the text on
   first use and reports errors late. Wanted by phase 3.
3. **Setters that report refusal.** `reg` takes `void` setters only, and
   `set` returns true whenever a setter exists. `setLayoutGap(-1)` keeps
   the old value and props cannot say so. Wanted: `reg` also takes a setter
   returning `bool` and passes the result on. Without it the animator finds
   a refusal one frame late, by the same comparison that finds direct
   writes, and cannot tell the two apart in its warning.
4. **Callable accessors.** `reg` takes member function pointers. A property
   whose getter is not `const`, whose setter takes two arguments, or that
   lives behind a part needs a new member function on the control today.
   Wanted: `reg(name, getter, setter)` with any callables; `prop_holder_f`
   stores `std::function` already. Wanted by phase 5.

One rule needs no code: registering a name again replaces the `property`
object, and the `PropertyTable` keeps pointers to them. Registration ends
before the first sheet loads. A generation counter in the registry would
turn a broken rule into an assert.

Not asked for: change notification (the engine compares values instead),
new value types, an attribute parser (gamegui reads `animate=no` from the
string it already splits for `min` and `max`), thread safety.

## Performance contract

Each line is a test or a benchmark gate on every phase.

1. `render()` gains no code. `draw()` gains one null-pointer test, for the
   render-only properties. No style lookup runs during a draw.
2. A tick with no running track costs one branch in `System::tick`.
3. A window with no matching rule and no local style pays 8 bytes for a
   null pointer and 2 for its state mask. A state change on it is a compare.
4. A state change on a styled window sets a bit and queues the window. The
   flush costs one memo lookup, a pointer compare, and a merge walk over
   two short sorted arrays, once per window per frame at most.
5. Rule matching runs once per distinct (type, classes, name) set per sheet
   generation, not once per window.
6. A frame with no change stays skipped: the animator holds no track after
   the last one ends, and nothing else ticks.
7. An animation costs one setter call per changed property per frame, plus
   the re-render of that window that any setter call costs today.

Gates, compared against master on an idle machine, interleaved best of five:

- `tools/compare/compare.sh` and `tools/benchmark.py`: full redraw, moving
  slider, still frame. No change beyond noise.
- gamegui-stress harness, all scenarios, with `load-flex` (4,004 windows)
  for load time: within 3%.
- `GAMEGUI_DRAW_CACHE=verify` clean on the gallery and the control script.
- Control-script screenshots byte-identical on GL, Metal, Vulkan and the
  software device.
- New benchmarks: a state flip on 10,000 styled windows; 10,000 running
  tracks; a 4,000-window load with a 200-rule sheet.

## Phases

Each phase is one pull request, useful alone, and passes the gates.

1. **Foundations.** `PropertyTable`, `StyleValue`, interpolators, state bits
   on `WindowBase`, the wider `Easing`. No behaviour change.
2. **Animator.** Tracks, handles, lifetime, the safety rules above,
   `wnd:animate`, C++ API, `On_AnimationEnd`, statistics, a gallery row,
   docs. The render-only properties arrive here in their plain form (a
   translated or scaled window re-renders as a moved one does today),
   because they are the targets that conflict with nothing.
3. **Styles.** Sheets, selectors, cascade, matching, resolving, the
   window's own value, classes, local `<Style>`, variables, style
   transitions on the animator, hot reload, playground schema, docs.
   `gui:explainStyle(wnd, property)` names the declaration that won and
   the ones that lost, and the inspector marks each value as base, own or
   styled.
4. **Timelines.** Definitions, instances, `<Animations>`, the Lua and C++
   controls, the sequence builder, nesting and labels.
5. **Skins on styles.** Image properties and parts on every control,
   `<States>` in the templates read as style rules, `StateTransition`
   folded into the animator. Screenshots stay byte-identical. Two additions
   follow in their own pull request, since they change the skin: overlay
   image slots tied to one state bit each (a focus ring, Material's hover
   and press layers), drawn over the state image as Godot draws a button's
   focus box, so a skin needs no image per combination of states; and
   content margins on an image, which feed `getLayoutInsets()` so a restyle
   keeps padding and picture in step.
6. **Reach.** The render-only properties applied when cached quads are
   appended, so a fading or sliding panel does not re-render its children;
   sheets attached to a window;
   the `Inherited` flag for font and text colour; an `Animation` style
   property so a state rule can start a timeline.

## Decisions made here, open to correction

1. Push model (approach B), with C left reachable.
2. Cascade order puts state before origin, as LVGL does. CSS would put
   origin first: a local value would then silence every sheet state rule.
3. Sheets are XML with CSS-like selector strings, to match the rest of the
   library and the playground's schema. A CSS-like text format could be a
   second front end to the same rules.
4. A direct setter call becomes the window's own value. No setter changes.
5. Type selectors match derived classes.
6. No combinators in this work.
7. The animator lands before styles, because style transitions run on it.
8. Skins move onto the style machinery only in phase 5, after it has run
   in the gallery for three phases, and the templates stay their source.
   Moving a skin wholly into a sheet, so that a window made by type alone
   gets one, changes behaviour and waits for a separate decision.
9. Template values rank below sheets; the instance's own XML ranks above
   stateless sheet rules.
10. Adding the missing properties to the registry changes the inspector's
    screenshot in phase 1. Every other screenshot stays byte-identical.
11. Each state bit has one owner, and controls set `Pressed`, `Checked` and
    `Open` from the code that picks their look today.
12. `<Animations>` is scoped to the window that holds it, with global files
    checked last.
13. Animatable means: continuous kinds by default, discrete kinds as step
    keys, a refusal list for identity and destructive setters.
14. A direct write ends a running track on that property.
15. `Pos` and `Size` tracks are refused on windows a layout places.
16. Input ignores the render-only properties unless the window sets
    `TransformInput`, as Godot's `offset_transform_visual_only` does.
17. Style changes resolve at a flush, once per window, not at the call.
18. A track pauses while its target is hidden.
19. No rotation.

## Left to the builder

- `StyleValue` layout and the memo's container.
- Whether each props addition lands before the phase that wants it or the
  phase ships on the fallback named in that section.
- Exact Lua names and argument forms, within the shapes above.
- The part list per control in phase 5.
- Whether phase 6's `Translate` can reuse cached quads under a moving clip,
  or re-renders the subtree as a moved window does today.
