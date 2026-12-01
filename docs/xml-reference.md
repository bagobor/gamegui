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

## Imagesets

An imageset (`imageset/<name>.imageset` in the data directory) names the pieces of one or more
textures that the skin is drawn from. Windows refer to an image by imageset and name, as
`base\checkbox.xml` does for its four states.

```xml
<Imageset id="skin">
	<Textures>
		<Texture id="0" file="skin.png" />
		<Texture id="field" file="skin_field.png" />
	</Textures>
	<Images>
		<Image id="Background" width="30" height="20">
			<Rect left="52" top="27" right="82" bottom="47" />
		</Image>
	</Images>
</Imageset>
```

An `Image` has a size in GUI units and one or more `Rect` layers, drawn in order. `left`, `top`,
`right` and `bottom` are the layer's texels; `x` and `y` place it in the image; `texture` names its
texture (the first one when left out). `additive="true"` on the image blends it additively.

### Distance field layers

A bitmap layer is sharp at one size only. A layer with a `field` attribute holds a shape as a
distance field instead: the alpha of each texel is its distance to the shape's outline. The
renderer turns that into an edge one screen pixel wide at whatever size the image is drawn, so the
shape stays sharp when a control is scaled or the display is denser, and a small texture is enough
(the sample's check box is two 48 texel cells). The layer has no colours of its own: the imageset
gives it a fill colour and, as for text, an outline, a glow and a shadow. A theme is the same
shapes with other colours.

```xml
<Image id="CheckboxChecked" width="13" height="13">
	<!-- the box: white, with a grey outline one unit wide -->
	<Rect texture="field" left="0" top="0" right="48" bottom="48" field="8"
		x="1" y="1" width="11" height="11"
		color="1 1 1 1" outline="0.45 0.45 0.45 1" outlineWidth="1" />
	<!-- the tick, over it -->
	<Rect texture="field" left="48" top="0" right="96" bottom="48" field="8"
		x="2.75" y="2.75" width="7.5" height="7.5" color="0.05 0.05 0.05 1" />
</Image>
```

| Attribute | Meaning |
| --- | --- |
| `field` | The field's spread in texels: how far either side of the outline the distances reach. The rectangle is the shape's box plus this margin all round |
| `x`, `y`, `width`, `height` | The shape's box in the image, in GUI units (by default the image from `x`, `y` to its far corner). The margin and the effects lie outside it |
| `color` | Fill colour, `r g b a` (white by default; an alpha of 0 draws the effects only) |
| `outline`, `outlineWidth` | Outline colour and its width outwards from the shape (1) |
| `glow`, `glowSize` | Glow colour and how far it reaches past the outline (4) |
| `shadow`, `shadowOffset`, `shadowSoftness` | Shadow colour, its offset `x y` (`2 2`) and its blur (1.5) |

Sizes are in the image's units and grow with the image when it is drawn larger. Things to know:

- The outline grows outwards, so inset the box by the outline's width to keep the image's size
  (above, an 11 unit box with a 1 unit outline in a 13 unit image).
- An effect can reach no further than the field: a little under `field` texels, measured in the
  image that is `field` × box width ÷ (rectangle width − 2 × `field`) units. Wider effects need a
  larger spread.
- A window that stretches an image over its area clips it there, so leave room in the image for a
  glow or a shadow (the sample's `CheckboxTheme…` images are 17 units with the box at 3).
- The box is placed on whole screen pixels, so straight edges are crisp. Corners rounder than about
  three texels come out clean; finer detail than a texel is lost, as in any distance field.
- The window's colour multiplies every layer, as it does a bitmap's.

`tools/make_distance_field.py` makes the texture from masks: one PNG per shape, drawn large in its
box, white or opaque inside. It needs only Python 3 and prints the `Rect` of each cell:

```sh
tools/make_distance_field.py --size 32 --spread 8 bin/data/imageset/skin_field.png \
	tools/skin_field/box.png tools/skin_field/tick.png
```

The field is 128 on the outline, 255 `spread` texels inside and 0 that far outside, the encoding
the fonts' fields use, and every render device draws it with the shader the text effects use.
