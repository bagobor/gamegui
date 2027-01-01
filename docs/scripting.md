# Scripting

Behaviour is written in [Luau](https://luau.org), a sandboxed language close to Lua 5.1. A layout
names a piece of script for each event it wants to handle; the script reaches the windows and the
system through the classes listed on this page.

The layout side is described in the [XML layout reference](xml-reference.md) and in
[Window types](window-types.md). Everything below is taken from the bindings in
`src/guilib/src/systemscript.cpp` and `scriptbinding.cpp`; the examples come from
`bin/data/guitest/test.lua` and `bin/data/base/*.lua`.

## Where scripts live

**In the layout.** Each element of a window's `<Events>` section holds a chunk of script that runs
when the event is raised:

```xml
<Button name="TestButton" file="base\button.xml">
	<Properties>
		<Area>16 98 110 24</Area>
		<Text>Button</Text>
	</Properties>
	<Events>
		<On_Clicked>Gallery.onButton()</On_Clicked>
	</Events>
</Button>
```

The chunk is XML text, so a `<` or `&` in it has to be written as `&lt;` or `&amp;`. Anything
longer than a few lines is easier to keep in a script file and call from the layout, as the
example does.

**In a file beside the layout.** When a layout or template `name.xml` is loaded, the file
`name.lua` in the same folder is run if it exists. `guitest/test.xml` runs `guitest/test.lua`,
and every button made from `base\closebutton.xml` runs `base/closebutton.lua`. The file runs

- with `this` set to the root window of that XML file,
- after the windows of the file have been created and their properties and events read,
- before any `On_Load` handler, so a function the file defines can be called from `On_Load`,
- once for every time the XML file is loaded: a template used ten times runs its script ten
  times. Defining functions again is harmless; a script that keeps state in a global table should
  create it only if it is missing.

An application can have these files run before the windows, once each: see
[Scripts from an older version](#scripts-from-an-older-version).

A script file usually defines one global table of functions for the layout's handlers to call.
Abridged from `test.lua`:

```lua
Gallery = {
	buttonClicks = 0,
}

local function label(name)
	return gui:find(name)
end

function Gallery.onButton()
	Gallery.buttonClicks = Gallery.buttonClicks + 1
	label("TestWindow.ButtonStatus").text = "clicked " .. Gallery.buttonClicks .. " time(s)"
end
```

**From script.** `window:addScriptEventHandler(event, script)` sets the handler of one event to a
chunk of script given as a string, replacing the one the window had. The gallery uses it to take
over the system menu:

```lua
gui.menu:addScriptEventHandler("On_MenuClicked", "Gallery.onMenu()")
```

A handler in a layout replaces the template's handler for the same event, and an empty
`<Events />` element removes every handler set so far.

## What a handler sees

| Name | What it is |
| --- | --- |
| `this` | The window the event was raised on. A function the handler calls sees the same `this` |
| `eventArgs` | The arguments of the event; see [Event arguments](#event-arguments) |
| `gui` | The system: windows, cursor, tooltip, menu, drag and drop. See [`gui`](#gui) |
| `render` | Drawing calls for `On_Draw` handlers. See [`render`](#render) |
| `log` | Writes to the application's log. See [`log`](#log) |

If a mouse handler changes a slider, the slider's `On_Tracked` handler sees its own `this`
and `eventArgs`. Once the mouse handler resumes, it sees the same window and mouse arguments
as before, even if the inner handler raised an error. You can still set `eventArgs.handled`
to mark the mouse event as handled. Use the arguments only while their handler runs.

A handler that fails is reported in the log, with the name of the event and of the window, and
the application carries on.

Windows accept fields of your own. `base/resize_button.lua` keeps the start of a resize on the
button itself:

```lua
function ResizeButton.On_MouseButton()
	local args = to_mouseargs(eventArgs);
	if args.mbutton ~= EventArgs.Left then return end
	if args.mstate == EventArgs.Down then
		local pos = gui.cursor.position;
		local size = this.parent.area.size;
		this.resizeFrom = { x = pos.x, y = pos.y, width = size.width, height = size.height };
	else
		this.resizeFrom = nil;
	end
end
```

## The sandbox

The library creates its own Luau state and locks it down before any script runs:

- Luau has no `loadstring`, `io` or `os.execute`, and the library removes `getfenv` and
  `setfenv`.
- The standard libraries and everything the library binds are read-only. `string.upper = nil` is
  an error.
- All scripts share one environment. A global one script defines (`Gallery = {}`) is seen by
  every other script and handler, and `_G` names that environment.
- A script global cannot take the name of something built in. `FrameWindow = {}` fails with
  `'FrameWindow' is built in and cannot be replaced`, unless the application allows that name (see
  below).

An application that gives the library a `lua_State` of its own keeps that state as it is; it can
call `ScriptSystem::sandbox()` itself. The scripts run in that state for as long as the
application keeps it open, across `System::reset()` too.

### Scripts from an older version

Scripts written for the library before it moved to Luau can depend on three things that have
changed. The application turns each one on in C++, after it creates the `System` and before it
loads a layout:

```cpp
#include "src/list.h"
#include "src/scriptbridge.h"
#include "src/windowmanager.h"

// scripts may define a global table called Tooltip
system.getScriptSystem().allowReplacing("Tooltip");

// name.lua runs before the windows of name.xml, once
system.getWindowManager().setScriptsBeforeWindows(true);

// more names for the methods of a bound class
luabridge::getGlobalNamespace(system.getScriptSystem().getLuaState())
	.beginClass<gui::CategorizedList>("CategorizedList")
	.addFunction("AddCategory", &gui::CategorizedList::addCategory)
	.endClass();
```

- `allowReplacing(name)` unlocks one built-in name. Scripts that define it all see their own
  value. The library goes on using the built-in one.
- `setScriptsBeforeWindows(true)` runs a layout's script file before the layout's windows are
  made, and only the first time the file is loaded. The script has no `this` of its own. A layout's
  script runs before those of the templates it uses, so a template can use what the layout
  defines. The system menu is loaded with the `System`, before the application can set this.
- Methods added to a class are found on the classes derived from it too.

The first two hold across `System::reset()`. A reset makes a new Lua state, unless the application
gave the library its own, so add the methods again after it.

## Things to know

**A window comes back as the class it was created as, if that class is bound.** `this`,
`window.parent`, `gui:find` and `window:find` hand back a `Checkbox` for a check box, so
`gui:find("TestWindow.TestCheck").checked` works as it is. Two types have no class of their own,
`ProgressBar` and `ImageBar`, and arrive as a plain `BaseWindow`; cast them to reach `progress`:

```lua
to_progress(gui:find("TestWindow2.TestProgress")).progress = 0.5
```

A cast does no harm when it is not needed, and returns `nil` when the window is not of that
type, so casting whatever `gui:find` returns is a safe habit.

**Take the mouse press, or a frame window takes it.** A mouse button event that no handler marks
as handled travels up to the parent. A movable `FrameWindow` answers any press that reaches it by
starting a drag, after which the release goes to the frame window and not to your window. A
handler for `On_MouseButton`, `On_MarkupMouseButton` or `On_MenuClicked` therefore sets `handled`
on the press as well as on the release:

```lua
function Gallery.onMarkupClick()
	local args = to_markupargs(eventArgs)
	-- take the press too: left unhandled it would start a drag of the frame
	-- window, and the release would never reach the link
	args.handled = true
	if args.mstate ~= EventArgs.Up then return end
	label("TestWindow3.MarkupStatus").text = "clicked " .. args.type .. " " .. tostring(args.id)
end
```

**A `Rect` is four edges.** Its constructor takes them, `Rect(left, top, right, bottom)`, and
`left`, `top`, `right` and `bottom` read and write them one by one. This differs from `<Area>` in
a layout, which is `x y width height`. `Rect(point, size)` is the form that matches the layout.
A window's `padding` uses the same four fields as four insets: `Rect(8, 8, 8, 8)` is 8 units on
every side, not an empty rectangle.

**After changing a layout property, `area` is stale until the layout is solved.** Layouts are
solved once per frame, before drawing. A script that sets `layout`, `gap`, `layoutWidth` or any
other [layout property](#layout-properties), or that adds, hides or resizes a child of a layout,
reads the old rectangles from `area` until the next frame. Call `updateLayout()` on the window
first to solve it at once:

```lua
local row = gui:find("Settings.Buttons")
row.gap = 12
row:updateLayout()
local ok = row:find("Ok").area   -- placed with the new gap
```

The same holds in `On_Load`: a loaded file is laid out after its `On_Load` handlers have run.

**Colours, points, sizes, rectangles and text effects come back as copies.** Changing a field of
the copy does not change the window. Change the copy, then assign the whole value back:

```lua
local area = this.area
area.width = 200
this.area = area

local fx = this.textEffects
fx.outlineColor = Color(0, 0, 0, 1)
fx.outlineWidth = 1
this.textEffects = fx
```

`this.area.width = 200` on its own changes a temporary and is lost.

**Names are case-sensitive.** `text`, `checked` and `progress` are lower case; `AddItem` of a
combo box has a capital `A`, while `addItem` of a list box does not.

## Reference

In the tables below "read/write" properties can be assigned, "read-only" ones cannot. Methods are
called with a colon: `window:find("name")`.

### Free functions

| Function | Returns |
| --- | --- |
| `to_label(window)` … | A window cast to another class; see [Window classes](#window-classes) |
| `to_mouseargs(args)` … | Event arguments cast to another class; see [Event arguments](#event-arguments) |
| `color2hex(colour)` | The colour as eight hexadecimal digits, `aarrggbb` |
| `hex2color(text)` | A `Color` from hexadecimal digits. The alpha is always 1 |

### Value types

Each of these is created by calling its name. All their properties are read/write.

| Class | Constructors | Properties |
| --- | --- | --- |
| `Point` | `Point()`, `Point(x, y)` | `x`, `y` |
| `Size` | `Size()`, `Size(width, height)` | `width`, `height` |
| `Color` | `Color()`, `Color(r, g, b, a)`, `Color(colour)` | `r`, `g`, `b`, `a`, each 0–1 |
| `Rect` | `Rect()`, `Rect(left, top, right, bottom)`, `Rect(point, size)` | `position` (a `Point`), `size` (a `Size`), `width`, `height`, `left`, `top`, `right`, `bottom` |
| `TextEffects` | `TextEffects()`, `TextEffects(effects)` | see below |

Methods of `Rect`:

| Method | Does |
| --- | --- |
| `getPosition()`, `getSize()`, `getWidth()`, `getHeight()` | The same values as the properties |
| `setSize(size)`, `setWidth(number)`, `setHeight(number)` | Change the size; the top left corner stays |
| `offset(point)` | Moves the rectangle by the point |
| `scale(size)`, `scale_u(number)` | Scales the rectangle, by a factor per axis or by one factor |
| `getIntersection(rect)` | The part shared with another rectangle |
| `isPointInRect(point)` | Whether the point is inside |

`TextEffects` holds the outline, glow and shadow described under
[Text effects](xml-reference.md#text-effects). An effect whose colour has an alpha of 0, as all
three have in a new `TextEffects()`, is not drawn.

| Member | Type | Meaning |
| --- | --- | --- |
| `outlineColor` | `Color` | Colour of the outline |
| `outlineWidth` | number | Width of the outline. 1 in a new value |
| `glowColor` | `Color` | Colour of the glow |
| `glowSize` | number | Reach of the glow. 4 in a new value |
| `shadowColor` | `Color` | Colour of the shadow |
| `shadowOffset` | `Point` | Offset of the shadow. `2, 2` in a new value |
| `shadowSoftness` | number | Blur of the shadow. 1.5 in a new value |
| `any()` | method | Whether any of the three effects is on |
| `extent()` | method | How far the effects reach past the glyphs, in units |

### `gui`

The global `gui` is the system (class `System`).

| Property | Access | Meaning |
| --- | --- | --- |
| `root` | read-only | The root window |
| `cursor` | read-only | The [cursor](#cursor) |
| `tooltip` | read-only | The system's [tooltip window](window-types.md#tooltip) |
| `menu` | read-only | The system's [context menu](window-types.md#menu) |
| `dragcontainer` | read-only | The window that carries what is being dragged |
| `tooltipdelay` | read/write | Seconds the cursor rests on a window before its tooltip shows |
| `tooltiplifetime` | read/write | Above 1: seconds after which a tooltip hides by itself |

| Method | Does |
| --- | --- |
| `find(name)` | The window at a dotted path from the root, e.g. `"TestWindow.TestCheck"`, or `nil` |
| `createWindow(parent, name, type)` | Creates a window of a [window type](window-types.md), with no template, and adds it to `parent`. `nil` if the type is unknown |
| `loadXml(filename)` | Loads a `<root>` layout into the root window and returns the root window. A file with any other window at the top is not loaded: `nil`, with an error in the log (use `loadWindow`) |
| `loadWindow(parent, filename)` | Loads a file whose root element is a single window and adds that window to `parent` |
| `getRootWindow()`, `getCursor()` | The same as the `root` and `cursor` properties |
| `getWindowManager()` | The [window manager](#fonts-and-images), for fonts and imagesets |
| `getRenderer()` | The renderer. None of its members are bound |
| `getWindowWithFocus()` | The window that has the keyboard focus, or `nil` |
| `focusNext()`, `focusPrevious()` | Move the focus as Tab and Shift+Tab do, and return whether it moved. With no focus they start in the frame window in front |
| `focusLeft()`, `focusRight()`, `focusUp()`, `focusDown()` | Move the focus to the nearest tab stop that way, as a step of a gamepad does, and return whether it moved |
| `arrowKeyNavigation` | Read/write: whether an arrow key the focused window has no use for moves the focus that way. Off to begin with |
| `focusMarkShown` | Read/write: whether the focused window is drawn with the scheme's focus mark. A key press sets it and a mouse press clears it |
| `wantsTextInput` | Read-only: whether the focus is on a box the user can type in |
| `getTargetWindow(point)` | The window under a point given in root coordinates |
| `queryCaptureInput(window)` | Sends all mouse input to one window until the capture ends |
| `setShowCursor(bool)` | Shows or hides the cursor |
| `isSysKeyPressed(flag)` | Whether a modifier key is down. The flags are numbers and have no named constants in script: 1 Shift, 2 right Shift, 4 Ctrl, 8 right Ctrl, 16 Alt, 32 right Alt, 64 Command or the Windows key |
| `startDrag(window, offset)` | Starts dragging a window that is `Draggable`; see [Drag and drop](#drag-and-drop) |
| `stopDrag()` | Asks for the drag to end; returns whether it did |
| `freezeDrag()`, `unfreezeDrag()` | While frozen, `stopDrag` does nothing |
| `log(level, message)` | Writes to the log. Levels: 0 system, 1 message, 2 warning, 3 error, 4 critical |
| `memoryStats()` | A table of memory use: `textures`, `cachedTextures`, `fonts` and `imagesets` (each `{ count, bytes }`), `scriptBytes` and `total` |
| `animationStats()` | A table about the animations: `tracks` (running now), then what the last step did: `paused` (tracks that stood still because their window was hidden), `writes` and `layoutWrites` (properties set, and how many of those asked for a layout). `list` holds one `{ window, property, forever }` for each running track. See [Animations](#animations) |
| `loadStyles(file [, layer])` | Loads a `<Styles>` file into a style layer, `"app"` when none is given, in the place of a sheet loaded from the same file into that layer. Returns `false`, with an error logged, when the file does not load. See [Styles](#styles) |
| `setVar(name, value)` | Sets the style variable a declaration names as `$name`; the value is text, as in the XML |
| `explainStyle(window, property)` | Why the property shows what it shows: `{ origin, value, entries }`. `origin` is `"base"`, `"own"`, `"styled"` or `"animated"`; `value` is the value on screen as text; `entries` lists every declaration that applies in the window's state, strongest first, each `{ source, selector, value, won }` |
| `resetStyles()` | `resetStyles()` for every window with styles |

`gui:loadWindow` is how the gallery fills the tooltip:

```lua
gui.tooltipdelay = 0.5
gui:loadWindow(gui.tooltip, "guitest/tooltip.xml")
```

### Cursor

| Member | Access | Meaning |
| --- | --- | --- |
| `position` | read/write | A `Point` in root coordinates |
| `type` | read/write | Name of the cursor's image in the cursor imageset, e.g. `"CursorNormal"` |
| `visible` | read/write | Whether the cursor is drawn |
| `show()`, `hide()` | methods | Change `visible` |

### `render`

Call `render:setGlassSettings(tint, blur, refraction)` from an input handler to adjust
[glass](xml-reference.md#glass) on the next frame. Pass `(1, 1, 1)` to reset all three multipliers.
Use `render:setGlassReflection(strength)` to adjust the mirrored rim independently
from 0 (off) to 1 (full strength). The default is 0.55.

Use the drawing methods inside `On_Draw`, after the window and its children have drawn.
Positions are in root coordinates.

| Method | Does |
| --- | --- |
| `drawText(font, text, area, clip, format, colour)` | Draws text in a `Rect`, cut off at the `clip` rectangle. `format` is one of the `Font.*` [constants](#constants) |
| `drawText(font, text, area, clip, format, colour, effects)` | The same with a `TextEffects`. The effects reach past the glyphs by `effects:extent()`, so leave them room in `clip` |
| `drawImage(image, area, clip, colour, hformat, vformat)` | Draws an `Image` in a `Rect`. The formats are `Image.Stretch` or `Image.Tile` |

The gallery draws one line of text this way, from the `On_Draw` handler of a plain `WindowBase`:

```lua
local area = this.area
local pos = this:transformToRootCoord(area.position)
local w, h = area.width, area.height
local rect = Rect(pos.x, pos.y, pos.x + w, pos.y + h)
-- the effects reach past the glyphs: leave room for them in the clip
local fx = this.textEffects
local reach = fx:extent()
local clip = Rect(pos.x - reach, pos.y - reach, pos.x + w + reach, pos.y + h + reach)
render:drawText(gui:getWindowManager():getFont("default"),
	"Drawn from script", rect, clip, Font.LeftAligned, Color(1, 1, 1, 1), fx)
```

### `log`

| Method | Level |
| --- | --- |
| `log:msg(text)` | warning (the same level as `warn`) |
| `log:warn(text)` | warning |
| `log:err(text)` | error |
| `log:crit(text)` | critical |

`print(...)` joins its arguments with tabs and writes the line to stdout and to the host's log, at
the message level, below `log:msg`'s warning. A [DevTools](devtools.md) Console shows it too. An
application that gives the library its own `lua_State` keeps that state's own `print`: its lines
reach neither the log nor DevTools.

### Fonts and images

`gui:getWindowManager()` returns the window manager.

| Class | Member | Does |
| --- | --- | --- |
| `WindowManager` | `getFont(name)` | A font by name; an empty name is the default font. Names are those of [`<Font>`](window-types.md#how-values-are-written) |
| | `getImageset(name)` | An imageset by name, e.g. `"skin"` |
| `Imageset` | `getImage(name)` | An image by name |
| | `getName()` | Name of the set |
| | `getImageCount()`, `getImageByIdx(index)` | For walking over every image |
| `Image` | `getName()`, `getSize()` | Name and size (a `Size`) |
| | `AdditiveBlend`, `getAdditiveBlend()`, `setAdditiveBlend(bool)` | Additive blending for this image; the property is read/write |
| `Font` | | No members; it carries the formatting [constants](#constants) |

### Window classes

Every window is a `BaseWindow`. The other classes add members to it or to the class they extend.

| Class | Extends | Cast | Window type |
| --- | --- | --- | --- |
| `BaseWindow` | | | `WindowBase`, and `ProgressBar` and `ImageBar` until cast |
| `StaticText` | `BaseWindow` | `to_label` | `Label` |
| `ImageBox` | `BaseWindow` | `to_imagebox` | `ImageBox` |
| `Button` | `StaticText` | `to_button` | `Button` |
| `ImageButton` | `Button` | `to_imagebutton` | `ImageButton` |
| `Thumb` | `StaticText` | `to_thumb` | `Thumb` |
| `ScrollThumb` | `Thumb` | | `ScrollThumb` |
| `Slider` | `BaseWindow` | `to_slider` | `Slider` |
| `ScrollBar` | `Slider` | `to_scrollbar` | `ScrollBar` |
| `Checkbox` | `StaticText` | `to_checkbox` | `Checkbox` |
| `RadioButton` | `Checkbox` | `to_radiobutton` | `RadioButton` |
| `Editbox` | `StaticText` | `to_editbox` | `Editbox` |
| `KeyBinder` | `StaticText` | | `KeyBinder` |
| `Combobox` | `Editbox` | `to_combobox` | `Combobox` |
| `Panel` | `BaseWindow` | `to_panel` | `Panel` |
| `FrameWindow` | `Panel` | `to_framewindow` | `FrameWindow` |
| `TabContainer` | `Panel` | `to_tabcontainer` | `TabContainer` |
| `Progress` | `StaticText` | `to_progress` | `Progress`, `ProgressBar`, `ImageBar` |
| `ScrollPane` | `BaseWindow` | `to_scrollpane` | `ScrollPane` |
| `PropertyList` | `BaseWindow` | `to_propertylist` | `PropertyList` |
| `BaseList` | `BaseWindow` | `to_list` | `BaseList` |
| `ListBox` | `BaseList` | `to_listbox` | `ListBox` |
| `CategorizedList` | `BaseList` | `to_catlist` | `CategorizedList` |
| `VirtualList` | `Panel` | `to_virtuallist` | `VirtualList` |
| `MarkupBase` | `StaticText` | `to_markup` | `MarkupBase` |
| `MarkupText` | `MarkupBase` | | `MarkupText` |
| `Tooltip` | `BaseWindow` | `to_tooltip` | the system tooltip |
| `Menu` | `Panel` | `to_menu` | the system menu |
| `DragContainer` | `BaseWindow` | `to_dragcontainer` | the system's drag container |

A cast takes any window and returns it as the class named, or `nil` if the window is not of that
type. The script classes do not always extend what the C++ classes extend: `Thumb` is bound as a
`StaticText` and has no `getState`, and `BaseList` is bound as a plain `BaseWindow`.

Older scripts in `bin/data` call `to_statictext` and `to_staticimage`. Neither is bound; use
`to_label` and `to_imagebox`.

#### `BaseWindow`

| Property | Access | Meaning |
| --- | --- | --- |
| `name` | read/write | The window's name |
| `type` | read-only | The window type as a string, e.g. `"Button"` |
| `parent` | read-only | The parent window, or `nil` |
| `area` | read/write | Position and size inside the parent, a `Rect`. Reading it gives a copy: change the copy and assign it back to move the window |
| `visible` | read/write | Whether the window and its children are drawn |
| `tabStop` | read/write | Whether the window takes the focus from a press and from Tab |
| `tabIndex` | read/write | Its place in the Tab order: above 0 comes first, lowest first |
| `focusLeft`, `focusRight`, `focusUp`, `focusDown` | read/write | The name of the window a gamepad's step that way goes to from this one; empty for the nearest tab stop |
| `enabled` | read/write | The window's own setting: `false` disables it and the windows inside it. `isEnabled()` tells whether it takes input now, which also needs every window around it enabled |
| `backcolor`, `forecolor` | read/write | The two colours of the window, each a `Color` |
| `opacity`, `modulate` | read/write | The [render-only](animation.md#render-only-properties) fade and tint of the window and what is in it: a number from 0 to 1, and a `Color`. `opacity` is the alpha of `modulate` |
| `translate`, `scale`, `pivot` | read/write | The render-only move and scale of the drawing, each a `Point`; `pivot` is the point `scale` leaves in place, as a share of the size |
| `transformInput` | read/write | `true`: the window takes the pointer where it draws |
| `textEffects` | read/write | All text effects at once, a `TextEffects` |
| `textOutlineColor`, `textOutlineWidth` | read/write | The outline alone |
| `textGlowColor`, `textGlowSize` | read/write | The glow alone |
| `textShadowColor`, `textShadowOffset`, `textShadowSoftness` | read/write | The shadow alone |
| `alwaysOnTop` | read/write | Kept above its siblings |
| `disableRise` | read/write | Does not come to the front when clicked |
| `draggable` | read/write | Can be picked up for drag and drop |
| `acceptDrop` | read/write | Receives `On_DragDropped` |
| `tag` | read/write | A whole number for the script's own use; it may be negative |
| `preferredSize` | read-only | The size the window would like in a layout, a `Size`: the text's extent for a label, check box or button, the current size for the rest |

The [layout properties](#layout-properties) are listed below.

Any other key is a field of your own: `this.counter = 1` stores a value on the window and
`this.counter` reads it back.

| Method | Does |
| --- | --- |
| `find(name)` | A descendant by name or dotted path (`"Panel.Caption"`), or `nil` |
| `addChild(window)` | Makes a window a child of this one |
| `moveToFront()`, `bringToBack()` | Changes the order among the window's siblings |
| `isCursorInside()` | Whether the cursor is over the window |
| `hitTest(point)` | Whether a point in root coordinates is over the window. Always false for a hidden window or one that ignores input |
| `transformToRootCoord(point)` | Converts a point from the coordinates the window's `area` is in to root coordinates |
| `transformToWndCoord(point)` | The opposite: a point in root coordinates, converted to the coordinates of the window's `area` |
| `setInputFocus(query)` | With `true`, asks the system for the keyboard focus |
| `resetInputFocus()`, `hasInputFocus()` | Drops the focus flag; reads it |
| `setIgnoreInputEvents(bool)` | Makes the mouse pass through the window |
| `enableTooltip(bool)`, `hasTooltip()` | The `Tooltip` property of the layout |
| `suspendLayout()`, `resumeLayout()` | Holds back and resumes re-layout, e.g. while filling a list. A suspended layout is not solved until it resumes |
| `updateLayout()` | Solves the layout this window belongs to now, instead of at the next frame |
| `addScriptEventHandler(event, script)` | Sets the handler of one event; see [Where scripts live](#where-scripts-live) |
| `startTick()`, `stopTick()` | Starts and stops `On_Tick` for this window; see [Ticks](#ticks) |
| `setTransition(seconds)`, `getTransition()` | How long the control takes to change its look; 0 switches at once. See [Transitions](xml-reference.md#transitions) |
| `setTransitionEasing(text)` | The curve of those changes, as `easing` in the XML; false, and no change, for text it cannot read |
| `isTransitioning()` | True while a change of look is still showing |
| `animate(table)` | Starts an animation of one or more properties and returns an `Animation`; see [Animations](#animations) |
| `stopAnimations()` | Cancels every animation of the window: each property keeps the value on screen, except one a style sheet was fading, which takes its styled value at the next frame |
| `setState(name, on)` | Sets or clears one of the states an application owns, `"User1"` to `"User4"`, in any letter case. Any other name logs a warning and changes nothing: the library sets those |
| `hasState(name)` | Whether a state is set: `"checked"`, `"focused"`, `"hovered"`, `"pressed"`, `"open"`, `"disabled"` and the four user states. `false`, with a warning, for a name that is none |
| `addClass(name)`, `removeClass(name)`, `hasClass(name)` | The style classes a selector such as `.primary` matches |
| `setStyle(table)` | Local style declarations, as a `<Style>` node gives: `{ <Property> = value, ..., state = "hovered pressed" }`. With no `state` the values are the window's own. A property the window lacks, or a value it cannot take, logs a warning and is left out |
| `resetStyles()` | Cancels the window's animations and applies its styles again at once; the values the animations leave do not become own values, and a property no rule or own value covers keeps the value on screen |
| `subscribe(name, sender, callback)`, `unsubscribe(name, sender)`, `send(name)` | Named events; see [Named events](#named-events) |
| `getName()`, `setName(name)`, `getType()`, `getArea()`, `setArea(rect)`, `getVisible()`, `setVisible(bool)`, `getEnabled()`, `setEnabled(bool)`, `getBackColor()`, `setBackColor(colour)`, `getForeColor()`, `setForeColor(colour)`, `getAlwaysOnTop()`, `setAlwaysOnTop(bool)`, `getUserData()`, `setUserData(number)` | The properties above as methods (`tag` is `getUserData` and `setUserData`) |
| `scriptState()` | The window itself as a script value |

#### Layout properties

Every window has them. They are the [`Layouts`](xml-reference.md#layouts) properties of the XML
and take the same words: a string property set to something it can't read logs a warning and
keeps its value. `padding` and `gap` take numbers: a negative, infinite or NaN value logs a warning
and changes nothing.

| Property | Access | XML | Meaning |
| --- | --- | --- | --- |
| `layout` | read/write | `Layout` | `"none"`, `"row"` or `"column"`: how the window places its children |
| `padding` | read/write | `Padding` | Space inside the window's edges, a `Rect` used as four insets (`left`, `top`, `right`, `bottom`). Negative or non-finite sides are refused |
| `gap` | read/write | `Gap` | Space between children along the direction. Negative or non-finite values are refused |
| `childAlign` | read/write | `ChildAlign` | Where the children sit, e.g. `"right \| vcenter"`. Reads back as the flags that are set, `"left \| top"` by default |
| `layoutWidth`, `layoutHeight` | read/write | `Width`, `Height` | How the parent's layout sizes this window: `"auto"`, `"120"`, `"fixed 120"`, `"fit 70 200"`, `"grow"`, `"25%"`. Reads back in the same grammar (`"fixed 120"` reads back as `"120"`) |
| `layoutIgnore` | read/write | `LayoutIgnore` | The parent's layout leaves this window where it is |

```lua
local bar = gui:find("Settings.Buttons")
bar.layout = "row"
bar.gap = 8
bar.padding = Rect(4, 4, 4, 4)
bar.childAlign = "right | vcenter"
bar:find("Spacer").layoutWidth = "grow"
bar:updateLayout()
```

#### Text windows

| Class | Member | Access | Meaning |
| --- | --- | --- | --- |
| `StaticText` | `text` | read/write | The text |
| | `overflow` | read/write | `"clip"` or `"ellipsis"`: the `Overflow` property |
| | `textCut` | read | Whether a label with `overflow` `"ellipsis"` shows less than its text at its size now |
| | `font` | read/write | Name of the font |
| | `formatting` | read/write | One of the `Font.*` [constants](#constants) |
| | `spacing` | read/write | The font spacing; the font is shared between windows |
| | `appendText(text)` | method | Adds to the text |
| | `getText()`, `setText(text)`, `getFont()`, `setFont(name)`, `getTextFormatting()`, `setTextFormatting(format)`, `getSpacing()`, `setSpacing(number)` | methods | The properties as methods |
| `Button` | `getState()` | method | One of `Button.Normal`, `Button.Hovered`, `Button.Pushed`, `Button.Disabled` |
| | `name` | read-only | The window's name. On a button it cannot be assigned; use `setName` |
| `ImageButton` | `getStateImage(state)`, `setStateImage(state, image)` | methods | The `Image` drawn for a state |
| `Checkbox` | `checked` | read/write | Whether the box is checked |
| | `isChecked()`, `setChecked(bool)` | methods | The same |
| `RadioButton` | `group` | read/write | The `Group` property: the buttons of a parent with the same group check one at a time |
| | `checkedInGroup()` | method | The checked button of the group, or `nil` |
| `Editbox` | `text` | read/write | The text of the box, as UTF-8; bytes that are not UTF-8 read as U+FFFD (�) |
| | `password`, `numeric` | read/write | The `Password` and `Numeric` properties of the layout |
| | `getMaxLength()`, `setMaxLength(number)` | methods | The longest text accepted, in UTF-16 units (an emoji counts 2 or more); `setText` cuts longer text, never inside a character |
| | `setSelection(start, end)`, `clearSelection()` | methods | Selects by position in UTF-16 units; a selection takes every character it touches whole (an emoji sequence, a flag, a letter with its accents) and stops at the end of the text; clears the selection |
| | `selectAll()` | method | Selects the whole text and puts the caret at its end |
| | `setCaretPos(position)` | method | Moves the caret, kept inside the text; a position inside a character moves to its start |
| | `readOnly` | read/write | The `ReadOnly` property: the user can select and scroll the text and not change it |
| | `undo()`, `redo()` | methods | Take the user's last change back, and make it again |
| | `canUndo`, `canRedo` | read-only | Whether there is a change to take back or to make again |
| | `multiLine` | read/write | The `MultiLine` property: the text wraps, Return starts a line |
| | `lineCount`, `firstLine` | read-only | The lines a multi-line box lays its text out in, and the first one it shows, from 0. A one-line box reads 1 and 0 |
| | `placeholder` | read/write | The `Placeholder` property: text an empty box shows |
| | `caretBlink` | read/write | Seconds the caret shows and hides for while focused; 0 keeps it shown |
| | `getText()`, `setText(text)`, `getPassword()`, `setPassword(bool)`, `isNumeric()`, `setNumeric(bool)` | methods | The properties as methods |
| `Combobox` | `AddItem(text)` | method | Adds a row to the drop-down list |
| | `showList()`, `hideList()` | methods | Open and close the list |
| | `listShown` | read-only | Whether the list is open |
| `Progress` | `progress` | read/write | The value |
| | `getProgress()`, `setProgress(number)` | methods | The same |
| `Thumb` | `progress` | read/write | Position along the track, 0–1 |
| | `trackarea` | read/write | The track, a `Rect` |
| | `getProgress()`, `setProgress(number)`, `getTrackarea()`, `setTrackarea(rect)` | methods | The same |
| `KeyBinder`, `MarkupBase`, `MarkupText`, `ScrollThumb` | | | No members of their own. Markup text is set through `text`; a markup window keeps its text as UTF-8, so bytes that are not UTF-8 read back as U+FFFD (�) |

Assigning `checked` changes the box without raising `On_StateChanged`. On a radio button it
unchecks the others of the group as well.

#### Images, panels and frame windows

| Class | Member | Access | Meaning |
| --- | --- | --- | --- |
| `ImageBox` | `imageset`, `image` | read/write | Names of the imageset and the image |
| | `hformat`, `vformat` | read/write | Formatting words as in the layout: `"Stretch"`, `"Tile"`, … |
| | `getImageset()`, `setImageset(name)`, `getImage()`, `setImage(name)`, `getHorzFormat()`, `setHorzFormat(text)`, `getVertFormat()`, `setVertFormat(text)` | methods | The properties as methods |
| `Panel` | | | No members of its own |
| `FrameWindow` | `caption` | read/write | The title text |
| | `movable` | read/write | Whether the mouse can drag the window |
| | `clamp` | read/write | Whether a dragged window is kept inside its parent |
| | `formatting` | read/write | Alignment of the title, a `Font.*` constant |
| | `captioncolor` | read/write | Colour of the title, a `Color` |
| | `getCaption()`, `setCaption(text)`, `getMovable()`, `setMovable(bool)`, `getClamp()`, `setClamp(bool)`, `getCaptionFormatting()`, `setCaptionFormatting(format)`, `getCaptionColor()`, `setCaptionColor(colour)` | methods | The properties as methods |
| `TabContainer` | `selected` | read/write | The index of the tab shown, from 0; -1 with no pages. Assigning it raises no `On_TabChanged` |
| | `selectedPage` | read-only | The page shown, or `nil` |
| | `tabCount` | read-only | How many pages there are |
| | `getPage(index)` | method | The page of a tab, from 0, or `nil` |
| | `selectPage(name)` | method | Shows the page of that name; `false` when there is none |
| | `getTabTitle(index)`, `setTabTitle(index, text)` | methods | The text on a tab: its title, or the page's name |
| | `isTabDisabled(index)`, `setTabDisabled(index, bool)` | methods | Whether clicks and keys pass over a tab |
| `Tooltip` | `fadein`, `fadeout` | read/write | Fade times of the tooltip window |
| `DragContainer` | | | No members of its own |

`base\lockbutton.xml` uses `movable` to pin a frame window:

```lua
local fw = to_framewindow(this.parent)
fw.movable = not fw.movable
```

#### Sliders and scroll panes

| Class | Member | Access | Meaning |
| --- | --- | --- | --- |
| `Slider` | `scroll` | read/write | The position, 0–1 |
| | `step` | read/write | How far one step moves `scroll` |
| | `document` | read/write | The document size a scroll bar sizes its thumb by |
| | `uservalue` | read/write | A number for the script's own use, 0 at first. The slider ignores it |
| | `getScroll()`, `setScroll(number)`, `getStepSize()`, `setStepSize(number)`, `getDocumentSize()`, `setDocumentSize(number)`, `getUserValue()`, `setUserValue(number)` | methods | The properties as methods |
| `ScrollBar` | | | No members of its own |
| `ScrollPane` | `setTarget(window)` | method | The child window the pane scrolls |
| | `showRect(rect)` | method | Scrolls as little as it takes to show a part of the target, a `Rect` in the target's coordinates |
| `PropertyList` | `target` | read/write | The window whose properties the list shows, or `nil` |
| | `labelwidth` | read/write | Width of the name column |
| | `setTarget(window)`, `getTarget()` | methods | The target as methods |
| | `refresh()` | method | Reads every value from the target again |
| | `getPropertyNames()` | method | The row names, in order, as a table |
| | `getValue(name)` | method | The text a row shows; empty when there is no such row |
| | `setValue(name, text)` | method | Sets a property from text as an edit does; `false` when there is no such row, it is read-only, or the text is refused |

```lua
function Gallery.onSlider()
	local value = this.scroll
	label("TestWindow2.SliderValue").text = percent(value)
	-- gui:find returns a plain window: cast it to reach the progress property
	to_progress(gui:find("TestWindow2.TestProgress")).progress = value
	to_progress(gui:find("TestWindow2.TestSigned")).progress = value * 2 - 1
	to_progress(gui:find("TestWindow2.TestImageBar")).progress = value
end
```

`label` and `percent` are helpers defined in `test.lua`. Assigning `scroll` moves the thumb and
raises `On_Tracked`, just as dragging does.

#### Lists

| Class | Member | Access | Meaning |
| --- | --- | --- | --- |
| `BaseList` | `columns`, `columnwidth` | read/write | The `Columns` and `ColumnWidth` properties of the layout |
| | `clear()` | method | Removes every item |
| | `getColumns()`, `setColumns(number)`, `getColumnWidth()`, `setColumnWidth(number)` | methods | The properties as methods |
| `ListBox` | `addItem(text)` | method | Adds a row |
| | `getSelectedItem()` | method | The highlighted row (under the cursor, or moved to with the keys), a `StaticText`, or `nil` |
| | `selectedIndex` | read/write | Its place in the list from 0, -1 for none. Setting it scrolls the row into sight in a scroll pane |
| | `itemCount` | read-only | How many rows there are |
| `CategorizedList` | `addCategory(name)` | method | Adds a category and returns its index |
| | `getCategoryByIndex(index)` | method | A `Category` |
| | `getCategoryCount()`, `removeCategory(index)` | methods | Counts and removes categories |
| | `currentCategory` | read/write | The category the keys act on, from 0, -1 for none |
| `VirtualList` | `itemTemplate`, `itemCount`, `itemHeight`, `columns`, `columnwidth` | read/write | The layout properties of the same names |
| | `selectedIndex` | read/write | The selected item from 0, -1 for none. Setting it scrolls the item into sight |
| | `firstShown`, `shownCount` | read-only | The first item in sight and how many rows show items |
| | `refresh()`, `refreshItem(index)` | methods | Fill every row in sight, or one item's row, again (`On_BindItem`) |
| | `scrollToItem(index)` | method | Scrolls the pane around the list as little as it takes to show an item |
| | `getItemIndex(window)` | method | The item of the row that holds a window, -1 for none |
| | `getItemWindow(index)` | method | The row window showing an item, `nil` when it is out of sight |
| `Category` | `add(window)` | method | Adds a window as an item and returns its index |
| | `remove(index)`, `getWndByIndex(index)`, `getChildrenCount()` | methods | Removes, reads and counts items |
| | `rename(name)` | method | Changes the heading |
| | `expand()`, `collapse()`, `isCollapsed()` | methods | Unfolds and folds the category; a new one is folded |

```lua
function Gallery.onListClick()
	local args = to_mouseargs(eventArgs)
	if args.mstate ~= EventArgs.Up then return end
	local item = this:getSelectedItem()
	if item ~= nil then
		label("TestWindow3.ListStatus").text = "picked " .. item.text
	end
end
```

#### Menu

| Class | Member | Access | Meaning |
| --- | --- | --- | --- |
| `MenuItem` | `MenuItem()` | constructor | A new, empty item |
| | `text` | read/write | The item's text |
| | `icon` | read/write | An `Image` drawn before the text |
| | `col`, `selcol` | read/write | Text colour, and text colour under the cursor |
| `Menu` | `addItem(item)` | method | Adds a copy of the item |
| | `clear()` | method | Removes every item |
| | `getItem(index)` | method | The item at an index (the `id` of a `MenuEventArgs`), or `nil` |
| | `getItemById(text)` | method | Despite its name, the item with this text |
| | `selected` | read-only | The index of the item the cursor or the arrows are on, -1 for none |
| | `itemCount` | read-only | How many items there are |
| | `rowHeight` | read-only | One item's height, margins included |
| | `scroll` | read/write | The first item shown, in a menu whose area is shorter than its items; kept between 0 and the last row |
| | `visibleRows` | read-only | How many items the area shows |
| | `show(point)` | method | Shows the menu at the cursor, moved up and left by the point |
| | `hide()` | method | Hides the menu |
| | `fadein`, `fadeout` | read/write | Fade times |

`base/menu.lua` wraps these in `ContextMenu.show`:

```lua
function ContextMenu.show(items)
	local menu = gui.menu;
	menu:clear();
	for _, entry in ipairs(items) do
		local item = MenuItem();
		if type(entry) == "table" then
			item.text = entry.text;
			if entry.icon ~= nil then item.icon = entry.icon end
		else
			item.text = entry;
		end
		item.col = Color(0, 0, 0, 1);
		item.selcol = Color(1, 1, 1, 1);
		menu:addItem(item);
	end
	menu:show(Point(0, 0));
end
```

### Event arguments

`eventArgs` arrives as the class the event uses, so its members can be read directly. The casts
return `nil` for arguments of another class, which makes them a cheap check in a handler shared
by several events.

| Class | Extends | Cast | Members |
| --- | --- | --- | --- |
| `EventArgs` | | | `name`, `handled` |
| `MouseEventArgs` | `EventArgs` | `to_mouseargs` | `mbutton`, `mstate`, `mouseX`, `mouseY`, `wheelDelta` |
| `KeyEventArgs` | `EventArgs` | `to_keyargs` | `button`, `state` |
| `TickEventArgs` | `EventArgs` | `to_tickargs` | `delta` |
| `AnimationEventArgs` | `EventArgs` | `to_animationargs` | `animation`, `finished` |
| `ItemEventArgs` | `EventArgs` | `to_itemargs` | `index`, `item` |
| `DragEventArgs` | `EventArgs` | `to_dragargs` | `offset`, `subj` |
| `MarkupEventArgs` | `MouseEventArgs` | `to_markupargs` | `id`, `type` |
| `MenuEventArgs` | `MouseEventArgs` | `to_menuargs` | `id` |
| `BinderEventArgs` | `EventArgs` | `to_bindargs` | `isKbd`, `kbutton`, `isMouse`, `mbutton`, `isWheel`, `mwheel`, `doubleClick`, `systemkey` |

All members are read/write. `name` is the name of the event, e.g. `"On_Clicked"`. Setting
`handled` to `true` stops the event from being passed on to the parent window.

An event fills only the members that concern it:

| Event | Class | Filled |
| --- | --- | --- |
| `On_MouseButton` | `MouseEventArgs` | `mbutton` (`EventArgs.Left`, `Middle` or `Right`), `mstate` (`EventArgs.Down` or `Up`) |
| `On_MouseDouble` | `MouseEventArgs` | `mbutton` |
| `On_MouseMove` | `MouseEventArgs` | `mouseX`, `mouseY`: the cursor position |
| `On_MouseWheel` | `MouseEventArgs` | `wheelDelta`; its sign is the direction |
| `On_MouseEnter`, `On_MouseLeave` | `MouseEventArgs` | nothing |
| `On_Clicked` of a button | `MouseEventArgs` | nothing |
| `On_Clicked` of a list box | `MouseEventArgs` | `mbutton`, `mstate` |
| `On_KeyboardButton` | `KeyEventArgs` | `button` (an `EventArgs.K_*` code), `state` (`EventArgs.Down` or `Up`) |
| `On_Char` | `KeyEventArgs` | nothing a script can read: the character is not bound |
| `On_Tick` | `TickEventArgs` | `delta`: the time step the application passed to the system |
| `On_AnimationEnd` | `AnimationEventArgs` | `animation`: the name the animation was given, empty when it has none; `finished`: `true` at its end, `false` when it was cancelled, restored or replaced |
| `On_DragStarted`, `On_DragStopped`, `On_DragDropped` | `DragEventArgs` | see [Drag and drop](#drag-and-drop) |
| `On_MarkupMouseButton` | `MarkupEventArgs` | `mbutton`, `mstate`, and `type` and `id` of the `[url]` tag |
| `On_MarkupTooltipShow`, `On_MarkupTooltipHide` | `MarkupEventArgs` | `id` of the `[tt]` tag |
| `On_MenuClicked` | `MenuEventArgs` | `mbutton`, `mstate`, `id`: the index of the item |
| `On_BindItem`, `On_ItemClicked`, `On_SelectionChanged` | `ItemEventArgs` | `index`: the item of a `VirtualList`, from 0; `item`: the row window showing it |
| `On_KeyBind` | `BinderEventArgs` | `isKbd` and `kbutton` for a key, `isWheel` and `mwheel` for the wheel, otherwise `isMouse`, `mbutton` and `doubleClick`; `systemkey` holds the modifier flags listed under `gui:isSysKeyPressed` |
| every other event | `EventArgs` | `name` only |

The key binder's handler in the gallery reads them like this:

```lua
function Gallery.onKeyBind()
	local args = to_bindargs(eventArgs)
	local text
	if args.isKbd then
		text = "bound to key " .. tostring(args.kbutton)
	elseif args.isWheel then
		text = "bound to wheel " .. tostring(args.mwheel)
	else
		text = "bound to mouse button " .. tostring(args.mbutton)
	end
	this.text = text
end
```

### Constants

Constants are read as `Class.Name` and are plain numbers.

| Constants | Used for |
| --- | --- |
| `Font.LeftAligned`, `Font.RightAligned`, `Font.Centred`, `Font.Justified`, `Font.WordWrapLeftAligned`, `Font.WordWrapRightAligned`, `Font.WordWrapCentred`, `Font.WordWrapJustified` | `formatting` of text windows and frame windows, `render:drawText` |
| `Image.Stretch`, `Image.Tile` | `render:drawImage` |
| `Button.Normal`, `Button.Hovered`, `Button.Pushed`, `Button.Disabled` | `getState`, `getStateImage`, `setStateImage` |
| `EventArgs.Up`, `EventArgs.Down` | `mstate` and `state` |
| `EventArgs.Left`, `EventArgs.Middle`, `EventArgs.Right` | `mbutton` |
| `EventArgs.K_…` | Key codes: `K_RETURN`, `K_ESCAPE`, `K_SPACE`, `K_TAB`, `K_BACK`, `K_DELETE`, `K_LEFT`, `K_RIGHT`, `K_UP`, `K_DOWN`, `K_HOME`, `K_END`, `K_SHIFT`, `K_CONTROL`, `K_MENU` (Alt), `K_0`–`K_9`, `K_A`–`K_Z`, `K_F1`–`K_F24`, `K_NUMPAD0`–`K_NUMPAD9` and the rest of the Windows virtual-key set. The full list is in `systemscript.cpp` |

## Recipes

### Ticks

After `startTick()` has been called on a window it gets `On_Tick` every time the application
ticks the system, normally once per frame, until `stopTick()`. A control's own animations
(see [Transitions](xml-reference.md#transitions)) tick apart from it: they neither send
`On_Tick` nor stop it. `delta` is the time step the
application passes in; the sample application passes seconds.

This layout is not part of the gallery. It follows the bindings above:

```xml
<root>
	<Children>
		<Label name="Clock" file="base\label.xml">
			<Properties>
				<Area>16 16 200 16</Area>
				<Formatting>LeftAligned</Formatting>
				<Forecolor>1 1 1 1</Forecolor>
				<Text>0 s</Text>
			</Properties>
			<Events>
				<On_Load>
					this.elapsed = 0
					this:startTick()
				</On_Load>
				<On_Tick>
					this.elapsed = this.elapsed + eventArgs.delta
					this.text = math.floor(this.elapsed) .. " s"
				</On_Tick>
			</Events>
		</Label>
	</Children>
</root>
```

### Animations

`wnd:animate{...}` moves properties of a window from the values they have to the values given,
over a duration. A key that is not one of the options below names a property, as the
[PropertyList](window-types.md#propertylist) shows them: `Backcolor`, `Pos`, `Opacity`, `Scale`.
Its value is the property's script type (a number, a boolean, `Color`, `Point`, `Size`, `Rect`)
or its text form (`"1 0 0 1"`). One number sets both axes of `Scale`.
[docs/animation.md](animation.md) has the rules in full, the render-only properties and the C++
calls.

```lua
-- a press: shrink, then spring back
local pop = this:animate{ Scale = 0.92, duration = 0.08, easing = "quad-out",
	onDone = function(finished)
		if finished then this:animate{ Scale = 1, duration = 0.25, easing = "back-out" } end
	end }

-- fade and slide in together; the layout does not move
this.opacity = 0
this.translate = Point(0, 12)
this:animate{ Opacity = 1, Translate = Point(0, 0), duration = 0.2 }

-- a pulse until told to stop
local pulse = this:animate{ Backcolor = Color(1, 0.4, 0.3, 1), duration = 0.6,
	repeats = "forever", reverse = true }
pulse:restore()
```

| Option | Value | Meaning |
| --- | --- | --- |
| `duration` | seconds, 0 or more | How long one run takes. Without it, the duration of the scheme's [`<Transitions>`](xml-reference.md#transitions) |
| `easing` | text | The curve, as `easing` in the XML: `"linear"`, `"ease-out"`, `"back-out"`, `"steps(4)"`, `"cubic-bezier(...)"`. Without it, the scheme's |
| `delay` | seconds | Time before the first run |
| `repeats` | a whole number from 1, or `"forever"` | Runs in all. 1 by default |
| `reverse` | bool | Every second run plays backwards |
| `repeatDelay` | seconds | Time between runs |
| `speed` | above 0 | 2 runs twice as fast |
| `restore` | bool | At its end the property goes back to the value it started from |
| `whenHidden` | `"run"` or `"pause"` | Whether the animation runs while its window is hidden. `"pause"` by default: it waits and carries on when the window shows again |
| `name` | text | `On_AnimationEnd` carries it in `eventArgs.animation` once, when the last property of the call has stopped, right after `onDone`. Its `finished` is the one `onDone` gets |
| `onDone` | `function(finished)` | Called once, when every property of the call has stopped: `true` when each reached its end, `false` when one was cancelled, restored or replaced. `this` is the window while it runs, as in a handler |

The `Animation` a call returns covers every property of the call:

| Method | Description |
| --- | --- |
| `isRunning()` | True while one of its properties still animates |
| `cancel()` | Stops; each property keeps the value on screen |
| `finish()` | Jumps to the end values; an animation that repeats forever goes to the end of its run |
| `restore()` | Stops and gives each property the value it started from |

All four are safe after the animation has ended and after its window is gone.

A property the window does not have, a value its property cannot take and an option that cannot
be read each log one warning; the rest of the call runs. The animator refuses some properties,
also with a warning: one marked as not animatable (`Name`, `Transition`, `TransformInput`), a
read-only one, and `Pos` or `Size` of a window that a layout places. Use `Translate` and `Scale`
there, or the layout's own inputs (`Width`, `Height`, `Gap`, `Padding`).

A second animation of a property replaces the first, whose `onDone` gets `false`. Setting a
property from a script or from code while it animates ends its animation the same way: the
value just set stays. `Opacity` is the alpha of `Modulate`, so animate one of the two at a time.
Neither `onDone` nor `On_AnimationEnd` runs for a window that is being destroyed.

`Opacity`, `Modulate`, `Translate`, `Scale` and `Pivot` change how a window and everything in it
draws, and nothing else: no layout runs, the area stays, and the pointer still finds the window
in its area. They are the cheap things to animate.

### Styles

A script reaches the style sheets of [styles.md](styles.md) through classes, local declarations
and variables. Changes apply at the next frame, all at once.

```lua
this:addClass("danger")                                  -- .danger rules now match
this:setStyle{ Backcolor = Color(1, 0.9, 0.9, 1), state = "hovered" }
gui:setVar("accent", "0 0.5 1 1")                        -- every $accent declaration
gui:loadStyles("styles/dark.styles", "app")

local why = gui:explainStyle(this, "Backcolor")
for _, e in ipairs(why.entries) do
	print(e.source, e.selector, e.value, e.won)
end
```

An animation started with `animate` owns its property while it runs, and a value it leaves on
screen becomes the window's own, as a setter's does. `resetStyles` hands every styled property
back to the styles instead.

### Tooltips

A window with `<Tooltip>true</Tooltip>` gets `On_TooltipShow` and `On_TooltipHide`; the handler
fills and places `gui.tooltip`. The gallery's handler:

```lua
function Gallery.showTooltip(text)
	local tooltip = gui.tooltip
	local panel = tooltip:find("TooltipPanel")
	if panel == nil then return end

	local caption = panel:find("TooltipText")
	local width = #text * 6 + 16
	local pos = gui.cursor.position

	caption.text = text
	caption.area = Rect(6, 3, width - 6, 19)
	panel.area = Rect(0, 0, width, 22)
	tooltip.area = Rect(pos.x + 14, pos.y + 18, pos.x + 14 + width, pos.y + 40)
	Gallery.tooltipText = text
end
```

### Context menu

Fill and show `gui.menu` from a mouse handler, and set the handler that reacts to a choice:

```lua
function Gallery.onRootMouseButton()
	local args = to_mouseargs(eventArgs)
	if args.mbutton == EventArgs.Right and args.mstate == EventArgs.Up then
		ContextMenu.show(Gallery.menuItems)
		gui.menu:addScriptEventHandler("On_MenuClicked", "Gallery.onMenu()")
		args.handled = true
	end
end

function Gallery.onMenu()
	local args = to_menuargs(eventArgs)
	if args.mstate == EventArgs.Up then
		local item = gui.menu:getItem(args.id)
		local text = item ~= nil and item.text or tostring(args.id)
		label("Notes.MenuStatus").text = "Context menu: chose \"" .. text .. "\""
		gui.menu:hide()
	end
	args.handled = true
end
```

### Drag and drop

The sample data has no working drag-and-drop script, so this section describes what the source
does (`dragcontainer.cpp`, `system.cpp`) without a tested example.

- A drag is armed when the left button goes down on a window that is `Draggable`. Once the cursor
  has moved more than 8 units with the button held, the system starts the drag. A script can
  start one directly with `gui:startDrag(window, offset)`; the window still has to be
  `Draggable`.
- Starting a drag shows `gui.dragcontainer` and raises `On_DragStarted` on the dragged window.
  `subj` is that window and `offset` the offset of the cursor inside it, which the handler may
  change. The handler has to set `handled` to `true`, or the drag does not start.
- While the drag lasts the container follows the cursor, `offset` up and left of it. The
  container is an empty window: what it shows is up to the script.
- The library does not end a drag by itself. A script calls `gui:stopDrag()`, typically from a
  mouse button handler. If the window under the cursor (the root window when there is none) has
  `AcceptDrop`, `On_DragDropped` is raised on it with the dragged window in `subj`. Then
  `On_DragStopped` is raised on the dragged window; the drag ends, and the container is hidden,
  only if that handler sets `handled` to `true`.
- After `gui:freezeDrag()`, `stopDrag` does nothing until `gui:unfreezeDrag()`.
- A drag handler may remove the dragged window or the window it is dropped on. When
  `On_DragStarted` removes its window, the drag does not start. When `On_DragDropped` removes the
  dragged window, the drag ends there and `On_DragStopped` is not raised. A window that was
  removed earlier in the same event takes no drop: the root window is asked in its place.

### Named events

Windows can send each other events with names of your own:

- `receiver:subscribe(name, sender, callback)` asks for `callback` to be called when `sender`
  sends `name`. `callback` is a function. Subscribing the same name and sender again replaces
  the callback.
- `sender:send(name)` sends the event.
- `receiver:unsubscribe(name, sender)` ends the subscription to that name; other names from
  the same sender stay subscribed.

The callback receives the string `"On_ScriptEvent"` and sees that same value in `eventArgs.name`.
Use one callback per name to distinguish the events. After `send` returns, the calling handler
can read and update its own `eventArgs` again.
