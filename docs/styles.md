# Styles

A style sheet sets window properties by rule, the way CSS does for a web page: by type, class,
name and state. A rule's values change when the window's state changes, and a rule can fade
between them. The gallery's Styles row (`guitest/test.xml`, sheet
`bin/data/guitest/styles/gallery.styles`) shows each piece below.

```xml
<Styles>
	<Style select=".chip">
		<Transitions properties="Backcolor" duration="0.15" easing="standard" />
	</Style>
	<Style select=".primary">
		<Backcolor>$accent</Backcolor>
	</Style>
	<Style select=".primary:hovered">
		<Backcolor>0.75 1 1 1</Backcolor>
	</Style>
	<Style select=".primary:pressed">
		<Backcolor>0.25 0.5 1 1</Backcolor>
	</Style>
</Styles>
```

Each child of a `<Style>` names a registered property, as under a window's `<Properties>`, and
holds its text form. The window types list their properties in
[window-types.md](window-types.md). A property the selector's type does not have logs one
warning and leaves the declaration out; in a rule with no type, so does a property no window type
has. A type there is no such thing as leaves the whole rule out, with a warning.

## Loading sheets

A scheme loads its sheets with `<Styles file="..."/>` ([xml-reference.md](xml-reference.md)). An
application loads more from a script or from C++:

```lua
gui:loadStyles("guitest/styles/gallery.styles", "app")    -- false when the file does not load
```

```cpp
std::shared_ptr<gui::StyleSheet> sheet = gui::StyleSheet::load(system, "ui/dark.styles");
if (sheet)
	system.styles().addSheet(sheet, "app");
```

`gui:loadStyles` puts the sheet in the place of one it loaded from the same file into that layer,
so a script that runs again after `System::reset` keeps one copy. In C++, `loadSheet` does the
same and `addSheet` always adds.

Sheets sit in layers. The engine starts with `template`, `scheme` and `app`, in rising order;
`StyleEngine::addLayer(name, after)` adds one, for a game's own skin above the scheme, say. A
sheet joins its layer after the sheets already there.

Load the sheets before the layouts they style. A layout loaded first works too, but the engine
then has no record of which of its values the layout's own nodes set (see
[Own values](#own-values)).

## Selectors

```
Button                  type, which matches derived classes too
.danger                 class
#OkButton               window name
Button.danger:hovered   type, class and state in one compound
Button:pressed:focused  several states, all required
```

The states are `checked`, `focused`, `hovered`, `pressed`, `open`, `disabled` and `user1` to
`user4`. The library sets the first six from the code that picks each control's look; a script
sets the four user states with `wnd:setState("user1", true)`.

A window takes classes from the `class="a b"` attribute of its node and of its template's root,
and from scripts: `wnd:addClass(name)`, `wnd:removeClass(name)`, `wnd:hasClass(name)`. A name
with spaces in it, `wnd:addClass("primary large")`, adds or removes each word; `hasClass` with one
is true when the window has every word.

One selector is one compound. A space or a `>` between two of them fails to parse with
"combinators are not supported", and the rule is left out. `Slider::track` parses, but parts
match nothing yet. A rule for `:hovered` or `:pressed` that sets `Pos` or `Size` logs a warning:
it can move the window from under the pointer, which ends the state that moved it. `Translate`
and `Scale` move the drawing and leave the area where it is.

## The cascade

For each property, the declaration with the highest key wins. The key compares, in order:

1. **State weight**: the numeric value of the selector's states. `:pressed` beats `:hovered`, and
   `:disabled` beats both; a rule with no state weighs 0.
2. **Layer**, then the sheet's place in its layer. A window's local declarations come above every
   layer.
3. **Selector weight**: a name, then the number of classes, then a type.
4. **Order** in the sheet: the later rule wins.

The first step is LVGL's, and it differs from CSS. In CSS a state counts the same as a class
toward specificity, so `#ok` beats `.button:hover` and the button keeps its colour under the
cursor. Here a stateful rule beats every rule with fewer state bits, wherever it comes from:
`Button:hovered` in the scheme beats `#Ok` in the application's sheet while the cursor is over
the button. Write the state into the stronger rule (`#Ok:hovered`) to keep the name's colour.

## Own values

A window's own value counts as a local declaration with no state. Two things make a value the
window's own:

- the `<Properties>` of the window's own node in a layout (a template's `<Properties>` are
  defaults, and every sheet beats them). `<Area>` makes `Pos` and `Size` own, and `<TextGlow>`,
  `<TextOutline>` and `<TextShadow>` their colour and each attribute they carry;
- a setter call from a script or C++, after the engine last wrote the property.

So `Button { Forecolor }` in a sheet loses to a button whose node sets `<Forecolor>`, and
`Button:hovered { Forecolor }` shows over it while the cursor is there and gives it back after.
CSS's inline style beats every sheet rule; an own value here beats only the stateless ones.

A node's `<Style state="...">` holds declarations for that window alone, above every sheet.
`wnd:setStyle{ Backcolor = Color(1, 0.9, 0.9, 1), state = "hovered" }` adds one from a script; with
no `state`, `setStyle` sets own values.

`wnd:resetStyles()` cancels the window's animations and applies its styles again from its base
values, own values, rules and state, with no transition. The values the animations leave do not
become own values; a property that no rule and no own value covers keeps the value on screen.
`gui:resetStyles()` does that for every styled window.

## Variables

A declaration's value may name a variable, `$accent`. The scheme's `<Colors>` make one variable
of each colour's name, `<Vars>` adds others, and a script or C++ sets one at run time:

```lua
gui:setVar("accent", "0.5 1 0.5 1")    -- C++: system.styles().setVar("accent", "0.5 1 0.5 1")
```

A change restyles the windows whose rules use the variable, at the next frame, and fades where a
transition covers the property. The gallery's Theme button swaps `$accent` this way. A declaration
that names a variable nobody has set logs one warning per sheet and name, and stays out until the
variable is set.

## Transitions

`<Transitions>` in a rule fades the properties it lists when a state change or a variable gives
them a new value:

```xml
<Transitions properties="Backcolor Forecolor" duration="0.15" easing="standard" delay="0" />
```

With no `properties`, it covers every property. The rule must be in force in the state the
window moves to: put it in a stateless rule to fade both ways. Easings are those of
[animation.md](animation.md). A window that was not drawn in the last frame takes its new values
at once, so a screen that opens shows its styles with no fade.

A style transition is a track of the [animator](animation.md) that runs no handler and fires no
`On_AnimationEnd`. An animation started with `wnd:animate` owns its property while it runs: the
styles wait. A value it leaves on screen becomes the window's own, as a setter's does;
`resetStyles` hands the property back to the styles. `wnd:stopAnimations()` ends a style
transition too, and the property takes its styled value at the next frame.

## Why a window shows what it shows

`gui:explainStyle(wnd, property)` lists the declarations that match the window's property now,
strongest first:

```lua
local why = gui:explainStyle(gui:find("Styles.Go"), "Backcolor")
-- why.origin: "base", "own", "styled" or "animated"
-- why.value: the value on screen, as text
for _, e in ipairs(why.entries) do
	print(e.source, e.selector, e.value, e.won)    -- guitest/styles/gallery.styles  .primary  $accent (0.5 0.75 1 1)  true
end
```

A local declaration has the source `local`. In C++, `StyleEngine::explain(wnd, property)` returns
the same as a `StyleExplanation`. The gallery's Inspector marks each row of a styled window
` (own)` or ` (styled)`.

## Reloading a sheet

`StyleEngine::reload(file)` reads a sheet's file again and swaps the new rules in. A file that
does not load leaves the old sheet in place and returns false. `guitest` watches its data folder
and reloads a changed `.styles` file this way, so an edit shows in the running gallery.

## Changes apply once a frame

A state change, a new class, `setStyle` and `setVar` queue the window; the engine resolves the
queue before the next frame draws, or at `System::updateStyles()`. Ten changes in one handler cost
one resolve. Windows of one type with the same classes share their matched rules, and a change to
a state no rule mentions builds and sets nothing. [performance.md](performance.md#styles-and-animation) has the numbers.

The engine and its sheets belong to the thread that runs the GUI, as the animator does. A
watcher on another thread queues the file name and lets that thread call `reload`, as `guitest`
does.
