# XML layout reference

A layout file describes a tree of windows. The `root` window is created by the system; every other
window is its descendant. `bin/data/guitest/test.xml` uses every window type and is the best
worked example.

```xml
<root>
	<Children>
		<FrameWindow name="TestWindow" file="guitest\testfr.xml">
			<Properties>
				<Area>10 10 330 430</Area>
				<Title>Basic controls</Title>
			</Properties>
			<Children>
				<Button name="TestButton" file="base\button.xml">
					<Properties>
						<Area>16 98 110 24</Area>
						<Text>Button</Text>
					</Properties>
					<Events>
						<On_Clicked>Gallery.onButton()</On_Clicked>
					</Events>
				</Button>
			</Children>
		</FrameWindow>
	</Children>
</root>
```

Each window element is named after its type and has three optional sections: `Properties`,
`Events` and `Children`. The `file` attribute loads a template first (for example
`base\button.xml`), so the element only needs to state what differs from it. A window is found from
script by its dotted path, e.g. `gui:find("TestWindow.TestButton")`. A layout `name.xml` runs the
script `name.lua` next to it, if there is one, before its handlers fire.

## Window types

`WindowBase` (draws nothing; groups children), `Label`, `ImageBox`, `Button`, `ImageButton`,
`Checkbox`, `Editbox`, `KeyBinder`, `Combobox`, `Thumb`, `ScrollThumb`, `Slider`, `ScrollBar`,
`ScrollPane`, `Progress`, `ProgressBar`, `ImageBar`, `Panel`, `FrameWindow`, `BaseList`, `ListBox`,
`CategorizedList`, `MarkupBase`, `MarkupText`. The system also owns a tooltip window and a context
menu (`gui.tooltip`, `gui.menu`).

## Common properties

Every window accepts these properties; the types above add their own (`Text`, `Font`,
`Formatting`, `Title`, imagery and so on — see the templates in `bin/data/base`).

| Property | Value | Meaning |
| --- | --- | --- |
| `Area` | `x y width height` | Position and size relative to the parent |
| `Pos` | `x y` | Position only |
| `Size` | `width height` | Size only |
| `Visible` | bool | Shows or hides the window and its children |
| `Align` | flags | Edges that follow the parent when it resizes |
| `Stick` | flags | Edges pinned to the parent when the layout loads |
| `StickRect` | `x y width height` | Region the window sticks to |
| `Backcolor` | `r g b a` | Background colour, components 0–1 |
| `Forecolor` | `r g b a` | Foreground (content) colour, components 0–1 |
| `TabStop` | bool | Takes part in focus cycling |
| `Draggable` | bool | Can be dragged |
| `AcceptDrop` | bool | Accepts dropped windows |
| `AlwaysOnTop` | bool | Stays above its siblings |
| `DisableRise` | bool | Does not come to the front when clicked |
| `Tooltip` | bool | Raises tooltip events when hovered |
| `IgnoreInputEvents` | bool | Lets input pass through to the windows below |
| `TextOutline` | `r g b a`, attribute `width` | Outline around the window's text (default width 1) |
| `TextGlow` | `r g b a`, attribute `size` | Glow around the text, fading out over `size` (default 4) |
| `TextShadow` | `r g b a`, attributes `offset`, `softness` | Soft shadow under the text (defaults `2 2` and 1.5) |

Booleans are `true`, `false`, `1` or `0`. `Align` and `Stick` take a list of `left`, `top`, `right`,
`bottom`, `hcenter` and `vcenter`, separated by `|` or `,` (case-insensitive first letter), for
example `<Align>bottom | right</Align>`.

### Text effects

`TextOutline`, `TextGlow` and `TextShadow` draw under the text of labels, buttons, edit boxes, lists,
menus, markup text and frame window captions. They come from the font's distance field, made the
first time a font draws text with effects, so they work only with scalable (FreeType outline) fonts.
Sizes are in GUI units and stay below 6 units past the glyphs. A layer is drawn when its colour is
not fully transparent; the glyphs themselves are drawn exactly as without effects.

```xml
<Label name="Title" file="base\label.xml">
	<Properties>
		<Font>osddefault</Font>
		<Forecolor>1 1 1 1</Forecolor>
		<TextOutline width="1">0.6 0.1 0.1 1</TextOutline>
		<TextGlow size="4">1 0.5 0.1 0.8</TextGlow>
		<TextShadow offset="2 3" softness="2.5">0 0 0 0.8</TextShadow>
		<Text>All three</Text>
	</Properties>
</Label>
```

Scripts set them through `textOutlineColor`, `textOutlineWidth`, `textGlowColor`, `textGlowSize`,
`textShadowColor`, `textShadowOffset` and `textShadowSoftness` on any window. On labels and the
windows built on them (buttons, check boxes, progress bars) the effects may reach past the window's
area, as far as its parent's; the other windows keep them inside their own area, as they do their
text.

Text a script draws itself takes effects too. `TextEffects()` makes a set with none drawn; its
fields are `outlineColor`, `outlineWidth`, `glowColor`, `glowSize`, `shadowColor`, `shadowOffset`
and `shadowSoftness`, with `any()` and `extent()` (how far the effects reach past the glyphs).
A window's `textEffects` property reads or sets all of its effects at once. Colours, points and
`textEffects` come back as copies: change a field, then assign the whole value. Pass the set as
the last argument of `render:drawText`; leave it out, or pass `nil`, for plain text. The effects
are drawn inside the clip rectangle, so leave them room:

```lua
-- in an On_Draw handler
local area = this.area
local pos = this:transformToRootCoord(area.position)
local fx = this.textEffects           -- or TextEffects(), then set its fields
local e = fx:extent()
render:drawText(gui:getWindowManager():getFont("default"), "Hello",
	Rect(pos.x, pos.y, pos.x + area.width, pos.y + area.height),
	Rect(pos.x - e, pos.y - e, pos.x + area.width + e, pos.y + area.height + e),
	Font.LeftAligned, Color(1, 1, 1, 1), fx)
```

## Events

An event element holds a Luau chunk that runs when the event fires. Inside it, `this` is the window
(as its real class) and `eventArgs` the event data; every event has `eventArgs.name` and
`eventArgs.handled`. Set `handled` to `true` to stop the event from reaching other windows.
Typed arguments are reached with a cast, e.g. `to_mouseargs(eventArgs)`.

**Every window:** `On_Load` (after the window and its children are created), `On_Draw`,
`On_Tick` (each update, once started with `startTick`), `On_Show`, `On_Hide`, `On_Sized`,
`On_Moved`, `On_MouseEnter`, `On_MouseLeave`, `On_MouseMove`, `On_MouseWheel`, `On_MouseButton`,
`On_MouseDouble`, `On_Char`, `On_KeyboardButton`, `On_FocusGained`, `On_FocusLost`,
`On_CaptureGained`, `On_CaptureLost`, `On_SuspendLayout`, `On_ResumeLayout`, `On_TooltipShow`,
`On_TooltipHide`, `On_DragStarted`, `On_DragStopped`, `On_DragDropped`.

**Specific windows:**

| Event | Raised by |
| --- | --- |
| `On_Clicked` | `Button`, `ImageButton`, list items |
| `On_StateChanged` | `Checkbox` |
| `On_Tracked` | `Slider`, `ScrollBar` |
| `On_KeyBind` | `KeyBinder` |
| `On_Move` | `FrameWindow` while dragged |
| `On_MarkupMouseButton`, `On_MarkupTooltipShow`, `On_MarkupTooltipHide` | `MarkupText` links and `[tt]` spans |
| `On_MenuClicked` | the context menu |
| `On_Init` | the root window, once the system starts |

Script can attach a handler at run time as well, as the gallery does for the context menu:
`gui.menu:addScriptEventHandler("On_MenuClicked", "Gallery.onMenu()")`.
