# Animation

An animation moves a property of a window from one value to another over time. The library
calls one such movement a track: one registered property of one window, a list of keys (a time
and a value each) and a few options. The track's value is a function of its time alone, and it
reaches the window through the property's own setter, the one a layout file and a script use.
A track writes a value only when it differs from the one it wrote last.

The system steps the animator from `System::tick` while a track runs. With no track running the
animator costs one test in a tick; [the measurements](performance.md#styles-and-animation) give
the numbers.

Scripts start animations with `wnd:animate{...}`; an application does the same in C++ through
`System::animator()`. Both end in the same tracks and obey the same rules.

## From a script

```lua
-- a press: shrink, then spring back
this:animate{ Scale = 0.96, duration = 0.08, easing = "quad-out",
	onDone = function(finished)
		if finished then this:animate{ Scale = 1, duration = 0.25, easing = "back-out" } end
	end }

-- a pulse until told to stop
local pulse = this:animate{ Backcolor = Color(1, 0.4, 0.3, 1), duration = 0.6,
	repeats = "forever", reverse = true }
pulse:restore()
```

[Animations in the scripting guide](scripting.md#animations) lists every option and the methods
of the `Animation` a call returns. `wnd:stopAnimations()` cancels every animation of a window,
and `gui:animationStats()` tells what runs.

## From C++

```cpp
#include "guilib.h"

gui::Animator& animator = system.animator();
gui::PropertyTable& table = gui::PropertyTable::instance();

// from the value now to another, over 0.2 seconds
const gui::PropId back = table.find(*panel, "Backcolor");
gui::AnimHandle h = animator.animateTo(*panel, back,
	gui::StyleValue::of(gui::Color(1.f, 0.4f, 0.3f, 1.f)), 0.2f);

// keys: down to 0.96 by 0.08 s, back to 1 by 0.33 s
const gui::PropId scale = table.find(*panel, "Scale");
gui::Easing out, spring;
gui::Easing::parse("quad-out", out);
gui::Easing::parse("back-out", spring);
std::vector<gui::AnimKey> keys(3);
keys[0].time = 0.f;   keys[0].value = gui::StyleValue::of(gui::point(1.f, 1.f));   keys[0].easing = out;
keys[1].time = 0.08f; keys[1].value = gui::StyleValue::of(gui::point(0.96f, 0.96f)); keys[1].easing = spring;
keys[2].time = 0.33f; keys[2].value = gui::StyleValue::of(gui::point(1.f, 1.f));

gui::AnimOptions options;
options.name = "press";
options.onDone = [](bool finished) { /* ... */ };
animator.animate(*panel, scale, keys, options);
```

| Call | What it does |
| --- | --- |
| `animate(window, prop, keys, options)` | Starts a track. The keys are put in order of time. When the first key is later than 0, the track gets a key at 0 that holds the value the property has now |
| `animateTo(window, prop, to, duration, easing, options)` | From the value now to `to`. The easing is `Easing::standard()` unless given |
| `isRunning(handle)` | True while the track lives |
| `find(window, prop)` | The handle of the track on this window and property, or a null handle |
| `cancel(handle)` | Stops the track; the value on screen stays |
| `finish(handle)` | Jumps to the end value. A track that repeats forever goes to the end of the run it is in; a track with `end = Restore` goes to its start value |
| `restore(handle)` | Stops the track and writes the value the property had when the track started |
| `cancelAll(window)` | Cancels every track of the window |
| `hasTracks()` | True while a track runs |
| `step(seconds)` | Moves every track on. `System::tick` calls it; a test or a tool may call it by hand |
| `stats()` | `tracks` running now, then what the last step did: `paused`, `writes`, `layoutWrites` |
| `list(out)` | Adds a `TrackInfo { window, prop, forever }` for each running track |

A handle stays safe after its track has gone: `isRunning` then answers false, and `cancel`,
`finish` and `restore` do nothing. A slot the animator uses again does not answer to an old handle.

`AnimOptions`:

| Field | Default | Meaning |
| --- | --- | --- |
| `delay` | 0 | Seconds before the first run. A negative delay counts as 0 |
| `repeats` | 1 | Runs in all. 0 repeats forever |
| `reverse` | false | Every second run plays backwards |
| `repeatDelay` | 0 | Seconds between runs |
| `speed` | 1 | 2 runs twice as fast |
| `end` | `Hold` | `Hold` leaves the end value; `Restore` writes the start value at the end |
| `runWhenHidden` | false | See [Hidden windows](#hidden-windows) |
| `name` | empty | `On_AnimationEnd` carries it |
| `onDone` | none | `void(bool finished)`, called once when the track goes |

## Which properties

A track drives any property the [PropertyList](window-types.md#propertylist) shows, with three
exceptions the animator refuses:

- a read-only property;
- a property registered with `animate=no`: `Name`, `Transition`, `TransformInput`, and the edit
  box's `MaxLength`, `Password` and `Numeric`;
- `Pos` and `Size` of a window that a layout places. The layout would write over them in its next
  solve. Animate `Translate` and `Scale` there, or the layout's inputs: `Width`, `Height`, `Gap`,
  `Padding`.

What happens between two keys depends on the kind of the value:

| Kind | Between two keys |
| --- | --- |
| number, whole number, `Color`, `Point`, `Size`, `Rect` | Moves along the easing of the earlier key. A whole number rounds |
| a size rule (`Width`, `Height`) | Moves between two rules of one kind (`fixed` to `fixed`, `percent` to `percent`); between rules of different kinds it changes at the later key's time |
| bool, a choice from a list, an image, a font, text | Holds the earlier key's value and changes at the later key's time, whatever the curve |

A property registered with `min` or `max` keeps every number of an animated value inside them:
`back-out` on `Opacity` stops at 1, and on `Gap` at 0.

The animator also refuses, with one warning each: a track with no keys, a key whose value is of
another kind than the property, a key whose value or time is not a finite number, a negative run
count, a speed that is not above 0, and a track that repeats forever with no duration. A refused
call returns a null handle and changes nothing.

An easing function of the application's that returns a number that is not finite counts as
linear for that step. No value that is not finite reaches a setter.

## Who owns the value

One track runs on a property of a window at a time, and the last one to write wins:

- **A second track replaces the first.** The first one's `onDone(false)` runs before the new track
  takes its start value, so the new track starts from the value on screen.
- **A direct write ends the track.** When a script or the application sets the property while its
  track runs, the track sees before its next write that the value is no longer the one it wrote.
  It ends with `onDone(false)` and writes nothing more: the value just set stays. This holds
  during a track's delay too.
- **A setter that refuses ends the track.** When a number, a colour, a point, a size or a
  rectangle reads after a write what it read before, and that is not the value the track asked
  for (a slider past its range), the track ends the same way, with one warning. A value that
  comes back a float step off is no refusal: `Size` reads the width as right minus left.
- **`finish` and `restore` are commands.** They write their value whatever the property holds.

Nothing an animation does can leave a property stuck between two owners: every end of a track
is one of finished, cancelled, restored, replaced or dropped, and each leaves the property with
one plain value.

A track's handlers may do anything: start another animation on the same property, hide the
window, remove it. The animator holds the window for the length of a setter call and checks the
track again after every call out. A handler that removes the window on a track's last write
gets no `onDone`: the track goes with the window.

When a window is destroyed its tracks are dropped: nothing is written and neither `onDone` nor
`On_AnimationEnd` runs. `System::reset` drops every track the same way. A window may stop its
own animations in its destructor (`cancelAll`, `cancel`, `finish`, `restore`): the tracks are
dropped there too, with no write and no handler. `animate` on a window in its destructor is
refused.

### Style transitions

A style sheet's `<Transitions>` start tracks of their own (see [styles.md](styles.md)). Such a
track runs no `onDone` and sends no `On_AnimationEnd`. A style change made while the track runs
retargets it from the value on screen; one that goes back to where the track came from retraces
its way in the time the track has run, when the curve only rises.

An explicit track (`animate`, `animateTo`, `wnd:animate`) owns its property while it runs: the
style engine leaves the property alone. When the track ends with `AnimOptions::Restore` or is
restored, the styles apply again. When it holds its last value (finished, ended with `Hold`, or
cancelled), that value is the window's own, as if a setter had written it.

## Events

`On_AnimationEnd` runs on the window when a track goes, after `onDone`. Its
`AnimationEventArgs` carry `animation`, the name the track was given, and `finished`: true at the
track's end and after `finish`, false when the track was cancelled, restored or replaced.

```xml
<Events>
	<On_AnimationEnd>
		if eventArgs.animation == "fade-out" and eventArgs.finished then this.visible = false end
	</On_AnimationEnd>
</Events>
```

## Hidden windows

A track stands still while its window does not show: the window or one above it is hidden, or
the window is outside the root's tree. Its time does not move, nothing is written, and it carries
on from the same place when the window shows again. `stats().paused` counts such tracks.

Two kinds of track run on: one started with `runWhenHidden` (`whenHidden = "run"` in a script),
and any track on `Visible`, which could not otherwise show its own window.

A screen full of paused tracks costs a walk up the parents for each track in a step and no
drawing: a frame in which no track writes stays an unchanged frame.

## Render-only properties

Six properties change how a window and everything in it draws, and nothing else. The area stays,
no layout solve runs, neither `On_Moved` nor `On_Sized` fires. They are the cheap things to
animate: a change draws the window and the windows in it again, and touches no window outside
it.

| Property | Value | Default | Meaning |
| --- | --- | --- | --- |
| `Modulate` | colour | `1 1 1 1` | Multiplies the colours of every quad of the window and of the windows in it |
| `Opacity` | 0 to 1 | 1 | The alpha of `Modulate` |
| `Translate` | point | `0 0` | Moves the drawing, in GUI units |
| `Scale` | point, or one number for both axes | `1 1` | Scales the drawing about the pivot. At 0 on an axis nothing draws |
| `Pivot` | point | `0.5 0.5` | The point `Scale` leaves in place, as a share of the window's size |
| `TransformInput` | bool | false | The window takes the pointer where it draws; see below |

They have rows in the PropertyList, setters in C++ (`setModulate`, `setOpacity`,
`setTranslate`, `setScale`, `setPivot`, `setTransformInput`) and script properties
(`wnd.modulate`, `wnd.opacity`, `wnd.translate`, `wnd.scale`, `wnd.pivot`, `wnd.transformInput`),
which set a start value at once: `this.opacity = 0` before a fade in. A layout file has no
element for them.

Things to know:

- **`Opacity` and `Modulate` share storage.** `Opacity` is the alpha of `Modulate`, so a track on
  each fights over one number: the one that writes second ends the other as a direct write would.
  Animate one of the two at a time.
- **They nest.** A window inside a scaled, faded window draws under both: scales and colours
  multiply, offsets add up.
- **Clipping follows the drawing.** A window that clips its children clips them where it draws. A
  parent that clips still cuts a translated child at the parent's own edge.
- **There is no rotation.** A rectangle stays a rectangle on the axes, which keeps clipping and
  the software renderer's fast paths as they are.
- **Scale stretches the quads as they are.** Text and distance field shapes are not laid out or
  rasterised again at the new size: their edges soften above 1 and sharpen below it. Right for a
  pop or a zoom that passes; for a size that stays, set the font or the area.
- **Input stays with the layout.** The pointer finds a window in its area, wherever a `Translate`
  or a `Scale` draws it: a button that slides in takes clicks at its resting place from the
  first frame, and a press pop does not move the edge under the cursor. Set `TransformInput` on a
  window that must take the pointer where it draws, a card dragged by `Translate` for one. It
  covers the window and what is in it: `transformToWndCoord` and `transformToRootCoord` map
  through the transform, so an edit box or a slider with the flag places its caret and its thumb
  where they draw.
- **A window scaled to 0 takes no input** when `TransformInput` is set, and draws nothing.
- **Storage is on demand.** A window whose six properties hold their defaults stores nothing for
  them and draws through the path it always had.
- **Two kinds of quads pass untouched.** Quads an application draws at once with
  `Renderer::immediateDraw`, and quads it replays from a cache of its own, are not transformed.
  The library's own window cache holds quads as they were drawn and is keyed by the transform.
- **After-render callbacks get screen rectangles:** the place the window was drawn, not its
  layout area.

## Cost

A step visits each running track once. Per track it computes a value, compares it with the last
one written and calls the setter when they differ. `stats().writes` and `layoutWrites` tell how
many setters a step called and how many of those asked for a layout solve; animate render-only
properties when the second number should stay 0.

[docs/performance.md](performance.md#styles-and-animation) has the timings: 10,000 linear colour
tracks step in 0.34 ms on an Apple M5, and an idle tick costs the same as before the animator
existed.

The animator, the style engine and the property table run on one thread. The property table and
its text pool are one per process and take no lock: two `System` objects on two threads must not
animate or style windows at the same time.
