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
script `name.lua` next to it, if there is one, before its handlers fire
([when it runs](scripting.md#where-scripts-live)).

## Window types

`WindowBase` (draws nothing; groups children), `Label`, `ImageBox`, `Button`, `ImageButton`,
`Checkbox`, `RadioButton`, `Editbox`, `KeyBinder`, `Combobox`, `Thumb`, `ScrollThumb`, `Slider`, `ScrollBar`,
`ScrollPane`, `PropertyList`, `Progress`, `ProgressBar`, `ImageBar`, `Panel`, `FrameWindow`, `TabContainer`, `BaseList`, `ListBox`,
`CategorizedList`, `VirtualList`, `MarkupBase`, `MarkupText`. The system also owns a tooltip window and a context
menu (`gui.tooltip`, `gui.menu`).

## Common properties

Every window accepts these properties, and the [layout properties](#layouts); the types above add
their own (`Text`, `Font`, `Formatting`, `Title`, imagery and so on — see the templates in
`bin/data/base`).

| Property | Value | Meaning |
| --- | --- | --- |
| `Area` | `x y width height` | Position and size relative to the parent |
| `Pos` | `x y` | Position only |
| `Size` | `width height` | Size only |
| `Visible` | bool | Shows or hides the window and its children |
| `Enabled` | bool | `false` disables the window and the windows inside it: no input, no focus, drawn fainter. See [Disabled windows](window-types.md#disabled-windows) |
| `Align` | flags | Edges that follow the parent when it resizes |
| `Stick` | flags | Edges pinned to the parent when the layout loads |
| `StickRect` | `x y width height` | Region the window sticks to |
| `Backcolor` | `r g b a` | Background colour, components 0–1 |
| `Forecolor` | `r g b a` | Foreground (content) colour, components 0–1 |
| `TabStop` | bool | Takes the keyboard focus from a press and from Tab |
| `TabIndex` | integer | Where Tab reaches the window. Windows with an index above 0 come first, lowest first; the rest (0, the initial value) follow in the order of the layout |
| `FocusLeft`, `FocusRight`, `FocusUp`, `FocusDown` | window name | Where a step of a gamepad or an arrow-key step takes the focus from the window, in place of the nearest tab stop that way (see [Gamepad](host-input.md#gamepad)). The name of a window beside this one, or a path such as `Panel.Ok` from a window around both; the window's own name keeps the focus on it |
| `Draggable` | bool | Can be dragged |
| `AcceptDrop` | bool | Accepts dropped windows |
| `AlwaysOnTop` | bool | Stays above its siblings |
| `DisableRise` | bool | Does not come to the front when clicked |
| `Tooltip` | bool | Raises tooltip events when hovered |
| `IgnoreInputEvents` | bool | Lets input pass through to the windows below |
| `CacheDraw` | bool | Reuses the window's quads while nothing changes (default `true`); `false` renders it every frame, for a window whose look follows state it does not report (see [Draw caches](../README.md#draw-caches)) |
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

## Layouts

A window can place its children itself, in a row or a column, instead of each child carrying an
`Area`. The children then size themselves to their text, take a share of the space that is left,
or keep a fixed size, and the window places them again whenever it is resized, a child is shown or
hidden, or a child's text changes. The solver is [Clay](https://github.com/nicbarker/clay).
The Layouts window of the gallery (`bin/data/guitest/test.xml`) and the playground's "Rows and
columns" example are worked examples.

```xml
<root>
	<Children>
		<FrameWindow name="Settings" file="base\framewindow.xml">
			<Properties>
				<Area>40 40 320 200</Area>
				<Title>Settings</Title>
				<Layout>column</Layout>
				<Padding>12</Padding>
				<Gap>8</Gap>
			</Properties>
			<Children>
				<Label name="Heading" file="base\label.xml">
					<Properties>
						<Formatting>LeftAligned</Formatting>
						<Text>Audio</Text>
						<Width>grow</Width>
						<Height>fit</Height>
					</Properties>
				</Label>
				<Panel name="Body" file="base\panel.xml">
					<Properties>
						<Width>grow</Width>
						<Height>grow</Height>
					</Properties>
				</Panel>
				<WindowBase name="Buttons">
					<Properties>
						<Layout>row</Layout>
						<Gap>4</Gap>
						<ChildAlign>right</ChildAlign>
						<Width>grow</Width>
					</Properties>
					<Children>
						<Button name="Ok" file="base\button.xml">
							<Properties><Text>OK</Text><Width>fit 70</Width></Properties>
						</Button>
						<Button name="Cancel" file="base\button.xml">
							<Properties><Text>Cancel</Text><Width>fit 70</Width></Properties>
						</Button>
					</Children>
				</WindowBase>
			</Children>
		</FrameWindow>
	</Children>
</root>
```

The heading is as tall as its text and as wide as the window, the body takes the height that is
left, and the two buttons sit at the bottom right, each wide enough for its caption and at least
70. The column starts below the title bar: a frame window adds its caption height to the top
padding.

### Layout properties

The first four are read by the window that places its children (the container); the last three by
a child, about itself.

| Property | Value | Meaning |
| --- | --- | --- |
| `Layout` | `none`, `row` or `column` | How the window places its children. `none`, the default, leaves them where their `Area` puts them |
| `Padding` | `n`, or `left top right bottom` | Space inside the window's edges, in whole GUI units (a fraction rounds to the nearest) |
| `Gap` | `n` | Space between neighbouring children along the row or column, in whole GUI units (a fraction rounds to the nearest) |
| `ChildAlign` | flags | Where the children sit when they take less room than there is: `left`, `hcenter` or `right`, and `top`, `vcenter` or `bottom`, written as for `Align`. Default `left | top` |
| `Width`, `Height` | a size rule, see below | How the parent's layout sizes this window on that axis |
| `LayoutIgnore` | bool | The parent's layout leaves this window alone; its `Area`, `Align` and `Stick` place it as before |

A value that does not read is reported as a warning in the log, and the property keeps the value it
had. Scripts read and set the same properties as `layout`, `padding`, `gap`, `childAlign`,
`layoutWidth`, `layoutHeight` and `layoutIgnore` (see [Scripting](scripting.md#layout-properties)).

### Size rules

| `Width` / `Height` | Meaning |
| --- | --- |
| `auto` | The default. A window that is itself a layout container fits its content; any other window keeps the size its `Area`, `Size` or template gives it |
| `120` or `fixed 120` | Exactly 120 |
| `fit`, `fit min`, `fit min max` | The size of the content. For a container: its children, gaps and padding. For any other window, its natural size (below). `min` and `max` clamp it; 0 means no limit |
| `grow`, `grow min`, `grow min max` | A share of the space the other children leave along the row or column, split evenly between the growing children. Across the row or column, `grow` fills the parent's inner size |
| `25%` | That part of the parent's size less its padding and gaps, 0 to 100 |

**Natural size.** A `Label` is as wide as its widest line and as tall as its lines; a `Button` is
its caption's width plus room for its end caps (at least 12 each side), at its current height; a
`Checkbox` or `RadioButton` is its box, a 4 unit space and its text. Every other window, including edit boxes, key
binders, combo boxes, markup text, progress bars and image buttons, reports its current size, so
`fit` on it keeps that size. A label with no font or no text also keeps its size.

**What a layout places.** A container places each of its children that is visible, does not have
`LayoutIgnore` set and has no `Stick` flags, in the order they were added. The others keep their
`Area`, `Align` and `Stick` behaviour; that is what keeps a frame window's Close and Resize buttons
where the template puts them. An `Area` on a placed child still loads: its size is the `auto`
size, and the layout overwrites its position. `Align` on a placed child has no effect.

**The outermost container** (one whose parent is not a layout container) keeps the size its
`Area`, `Align` and `Stick` give it and places its children inside. With `fit` on an axis it
resizes itself to its content on that axis instead, the way `setSize` would: it keeps its position,
or, with `Align` right or bottom or with `Stick`, the margin to that edge of its parent. Containers
inside it take part in the same solve.

**Lists.** `BaseList`, `ListBox`, `CategorizedList` and `VirtualList` place their own items: `Layout` on them is
ignored with a warning. Inside a layout they work as ordinary children, and when a list resizes
itself to its items the layout around it follows.

**When layouts are solved.** Once per frame before drawing, and at the end of loading a layout
file. `On_Load` handlers run before that first solve, so a handler that needs the placed areas
calls `updateLayout()` on the window first. A script that changes a layout property, or shows,
hides or resizes a placed child, reads the old `area` until the next frame or `updateLayout()`.
A solve places the whole tree before it runs any `On_Sized` or `On_Moved` handler, so a handler
sees every window in its final place. A handler that resizes another window placed by the layout
gets a new solve in the same flush; one that keeps changing sizes is stopped after 8 passes with a
warning, and the rest waits for the next frame.
`suspendLayout()` holds a container's solve back until `resumeLayout()`, for example while adding
many children.

**Things that catch people out.**

- `grow` across the row or column fills it: a `grow` child of a column is as wide as the column.
  Give it `fit` or a fixed width to keep it narrower.
- Children that do not fit are not shrunk below their fixed or natural size, and are not clipped:
  they run past the container's edge.
- A `25%` child inside a container that is `fit` on the same axis counts as nothing while the
  container measures its content, and then overflows it. Give the container a size, or `grow`.
- Clicking a frame window, or anything inside it, brings the frame window to the front of its
  siblings, which also moves it to the end of the list a layout places them in. A frame window
  placed by a layout jumps to the last place when clicked unless it has `DisableRise` set. Other
  windows do not reorder themselves when clicked.
- A fixed `Width` reads back from script as the bare number: `"fixed 120"` reads `"120"`.

## Classes and local styles

A window element may carry a `class` attribute, a space-separated list of names that a style
sheet's `.name` selectors match. A template's root may have one too; the two lists add up.

A window element may also hold `<Style>` children: declarations for this window alone, above every
sheet. Each child of a `<Style>` names a property, as under `<Properties>`. The `state` attribute
names the states the declarations need, all of them: `checked`, `focused`, `hovered`, `pressed`,
`open`, `disabled`, `user1` to `user4`.

```xml
<Button name="Save" class="primary wide" file="base\button.xml">
	<Properties>
		<Text>Save</Text>
	</Properties>
	<Style state="hovered">
		<TextGlowSize>6</TextGlowSize>
	</Style>
</Button>
```

A property set under the window's own `<Properties>` is the window's own value: a sheet's rule
with no state leaves it alone, and a rule with a state shows over it and gives it back when the
state goes. A `<Style>` with no `state` sets own values the same way. A template's `<Properties>`
are defaults: every sheet beats them. Sheets that load after a layout do not know which of its
values are its own, so load the sheets first. [styles.md](styles.md) covers the sheets, the cascade and
variables.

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
`On_TooltipHide`, `On_DragStarted`, `On_DragStopped`, `On_DragDropped`, `On_AnimationEnd` (an
animation on one of the window's properties has gone; see
[scripting.md](scripting.md#event-arguments)).

**Specific windows:**

| Event | Raised by |
| --- | --- |
| `On_Clicked` | `Button`, `ImageButton`, list items |
| `On_StateChanged` | `Checkbox`, `RadioButton` |
| `On_TabChanged` | `TabContainer` |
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
| `slice` | Corner sizes in GUI units, `n`, `h v` or `l t r b`: the layer is [sliced](#sliced-layers) |
| `sliceTexels` | The same corners in the field's texels (half the shape's box by default) |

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

### Sliced layers

A plain layer is stretched with its image, corners and all. A layer with `slice` keeps its corners:
the field is cut in nine, the four corners are drawn at the size `slice` gives and the pieces
between them take up the rest, so one rounded box skins a button of any width, a panel, a window.

```xml
<!-- a pill: a circle whose two halves stay round up to 48 units of height -->
<Image id="ButtonMiddleNormal" width="28" height="28">
	<Rect texture="field" left="72" top="0" right="144" bottom="72" field="12"
		x="0" y="0" width="28" height="28" slice="24" color="0.910 0.871 0.973 1" />
</Image>
<!-- a card: a filled box with corners of 12 units and an outline of 1 -->
<Image id="WindowFill" width="8" height="8">
	<Rect texture="field" left="72" top="0" right="144" bottom="72" field="12"
		x="1" y="1" width="6" height="6" slice="11"
		color="0.996 0.969 1 1" outline="0.792 0.769 0.816 1" outlineWidth="1" />
</Image>
<!-- a text field: a hollow outline 1 unit thick with corners of 4 -->
<Image id="EditFrameMiddle" width="16" height="16">
	<Rect texture="field" left="552" top="0" right="624" bottom="72" field="12"
		x="0" y="0" width="16" height="16" slice="6" color="0.475 0.455 0.494 1" />
</Image>
```

- `slice` is the size of a corner piece on screen, in GUI units; `sliceTexels` is the part of the
  field it shows, by default half the shape's box, the whole corner of a symmetric shape. The
  radius follows: the mask's radius × `slice` ÷ `sliceTexels`. `tools/skin_field/box.png` has a
  radius of 2/11 of its side, so `slice="11"` gives 4 units and `slice="22"` gives 8; the circle
  gives a radius of `slice` itself.
- Where the image is drawn larger, the box keeps its distance from the image's edges (`x`, `y` and
  what is left on the far side) and the outline, glow and shadow keep their sizes.
- Corners that do not fit shrink together, keeping their shape: the pill above drawn 24 units high
  has ends of 12.
- The `outline` effect is drawn behind the fill, everywhere within its width of the shape, so a
  transparent fill does not make a hollow outline. A control that shows what is behind it takes a
  ring for its shape: `tools/skin_field/frame.png` (a line of 4 texels round a corner of 16) sliced
  by 6 is 1 unit thick with corners of 4, `frame_bold.png` sliced by 8 is 2 thick with corners of 2.
- A side with a slice of 0 has no corner: `slice="4 0"` slices across only.
- An image with field layers is always stretched over the window, never tiled.
- Give a thin shape a slice on both axes, or its antialiasing follows the more stretched one.

Controls that are drawn from a left, a middle and a right image (buttons, edit boxes, scroll bars,
captions) and frames with eight border images need only the middle one in such a skin: an image the
imageset does not have is skipped, and the middle is drawn over the whole control.

### Bleed

A window clips its images to its own area, which cuts a shadow off. `bleed` on an `Image` lets it
draw that far past the rect it is given, `n`, `h v` or `l t r b` in GUI units:

```xml
<Image id="MenuFill" width="16" height="16" bleed="4 2 4 6">
	<Rect texture="field" left="72" top="0" right="144" bottom="72" field="12"
		x="0" y="0" width="16" height="16" slice="16" color="0.969 0.949 0.980 1"
		shadow="0 0 0 0.3" shadowOffset="0 2" shadowSoftness="3" />
</Image>
```

The bleed stops at the clip of the window's parent, so a shadow shows over the window's siblings and
not outside a scroll pane, and a side that is itself clipped (a control half scrolled out) does not
bleed. A window that fills its parent has nowhere to bleed into: the gallery's tooltip is a window
12 units larger all round than the panel that draws it.

A plain `WindowBase` with a `Layout` is only a grouping and draws nothing, so it does not stop the
bleed: buttons in a row fitted tightly round them keep their shadows, which reach as far as the row
itself could. Their bodies still clip to the row. A `Panel` or `FrameWindow` row draws its own
frame and holds the bleed inside it.

Two images can share one shape. The material skin's caption and window body are the top and the
bottom half of one rounded box: the caption's box runs past the bottom of its image (`y="0"
height="64"` in an image 32 high), the body's starts above its top (`y="-32"`), and each bleeds only
on the sides where it has no neighbour.

## Skins

A scheme (`scheme/<name>.scheme`) names the default imageset and font; `System` takes the scheme's
name when it is created. The base templates (`base\button.xml` and the rest) name no imageset, so
they take their images from the scheme's, and another skin is another imageset with the same image
names.

```xml
<Scheme Name="default-ui">
	<DefaultImageset file="material" />
	<DefaultFont file="default.font" />
	<Colors>
		<Color name="text" value="0.110 0.110 0.110 1" />
		<Color name="tooltipText" value="0.960 0.960 0.960 1" />
	</Colors>
</Scheme>
```

`<Colors>` names the text colours that go with the skin, since text is not in the imageset. `text`
is the colour a window starts with (black without it) and `captionText` the colour of a frame
window's title (black without it, or the window's own `CaptionColor`); the context menu asks for `menuText` and
`menuSelectedText`, and an empty edit box draws its `Placeholder` in `placeholderText` (its own
colour at half strength without it). A script reads any of them with `gui:schemeColor("tooltipText", Color(0, 0, 0,
1))`, the second argument being what it gets from a scheme that has no such colour, and C++ with
`System::getSchemeColor`.

Each colour is also a style variable of its name, so a style sheet can write
`<Forecolor>$text</Forecolor>`. `<Vars>` adds variables that are not colours, and `<Styles>` loads a
style sheet into the scheme layer, below the application's sheets:

```xml
<Vars>
	<Var name="gap" value="8" />
</Vars>
<Styles file="skin.styles" />
```

`StyleEngine::setVar` changes a variable at run time, a theme switch for one: the windows whose
rules use it are styled again at the next flush.

### Transitions

Controls ease from one look to the next (a button under the cursor, a box checked, an edit box
given the focus) instead of switching at once. The scheme sets how long that takes and the curve:

```xml
<Transitions duration="0.15" easing="standard" />
```

`duration` is in seconds; 0, or no `<Transitions>`, switches at once. `easing` is one of:

- a name: `linear`, `standard`, `ease`, `ease-in`, `ease-out`, `ease-in-out`. `standard` is
  Material's curve, quick to start and slow to settle.
- `cubic-bezier(x1, y1, x2, y2)` as in CSS, or the four numbers alone.
- a shape and a direction, `quad-out` or `elastic-in-out`. The shapes are `sine`, `quad`, `cubic`,
  `quart`, `quint`, `expo`, `circ`, `back`, `elastic`, `bounce` and `spring`; the directions are
  `in` (slow start), `out` (slow end), `in-out` and `out-in`. `overshoot` is `back-out`.
- `steps(n)`: n equal jumps, n from 1 to 1000.

`back`, `elastic` and `spring` pass the end and come back. A look blends by a weight kept in
[0, 1], so on a state transition they stop at the end where they would pass it.

A control overrides both with `transition` and `easing` attributes on its imagery
node (`<States>`, `<StateImagery>` or `<FrameImagery>`), and a script with `setTransition` and
`setTransitionEasing`. A value it cannot read is logged and the scheme's is kept.

On the material skin the two looks blend layer by layer: the shadow rises or sinks, the state
layer fades, the outline thickens. Bitmap images cross-fade. A change turned back part way
retraces its way from what is on screen. The controls that animate are `Button`, `ImageButton`,
`ScrollThumb` (and the buttons and thumbs inside scroll bars, combo boxes and frame windows),
`Checkbox`, `RadioButton`, and the focus frame of `Editbox` and `KeyBinder`; see
[Window types](window-types.md#windowbase) for adding it to a control of your own.

### Focus mark

The window with the keyboard focus gets a mark round it while the keyboard is in use (see
[Keyboard focus](window-types.md#keyboard-focus)). The scheme names the image:

```xml
<!-- default.scheme: one image stretched round the control, 3 units outside it -->
<FocusMark Image="FocusMark" outset="3" />
<!-- classic.scheme: a dot repeated every 2 units, 2 outside: a dotted line -->
<FocusMark Image="FocusDot" outset="2" spacing="2" />
```

| Attribute | Meaning |
| --- | --- |
| `Image` | The image, from the scheme's default imageset |
| `imageset` | Another imageset to take it from |
| `outset` | How far outside the control the mark is drawn, in GUI units. 0 when left out |
| `spacing` | Left out or 0, the image is stretched once over the control's rectangle grown by `outset`: give it a [sliced](#sliced-layers) hollow layer. Above 0, the image is drawn at its own size every `spacing` units along the four sides |

The material skin's `FocusMark` is the `frame` shape sliced by 12: a line 2 thick with corners of
8, which shrink round a control lower than 16. A scheme without `<FocusMark>` draws none, and an
image the imageset lacks is logged as a warning.

### Disabled windows

A disabled window is drawn at 38 percent of its opacity, Material's value. The scheme changes it:

```xml
<Disabled opacity="0.5" />
```

`opacity` is from 0 to 1. A value the scheme cannot read is logged and 0.38 is kept. The change to
and from the faint look takes the time and curve of `<Transitions>`.

### Colour, height and shadow of text

Labels, buttons, edit boxes, key binders and category names draw their text in the window's
`Forecolor`. The library gamegui grew from drew it in the `Backcolor`, the colour of the window's
images, put the text of a centred label 2 units higher and drew a black shadow under all text. A
scheme for layouts and scripts written for that library asks for all three:

```xml
<Text color="backcolor" offset="-2" shadow="0.5" />
```

`color` is `forecolor` (the default) or `backcolor`. `offset` is in GUI units, down for a positive
number, and moves the text of labels with `Centred` on. `shadow` is how far down and to the right
the shadow lies, in GUI units; it is as transparent as the text. A value the scheme cannot read is
logged and the default is kept.

| Scheme | Imageset | |
| --- | --- | --- |
| `default` | `material.imageset` | Material 3: every image is distance field layers over ten shapes (`material_field.png`, 696 × 72 texels), sharp at any size |
| `glass` | `glass.imageset` | Translucent surfaces with a frosted backdrop and refraction at the edges |
| `classic` | `skin.imageset` | The bitmap skin the library started with |

Try `guitest --scheme glass` or `guitest --scheme classic`. A window can still name an imageset
itself (`<Button imageset="skin" ...>`, or `<imageset>skin</imageset>` for an image box; an empty
`<imageset />` gives an image box the scheme's).

### Glass

Drag a window in `guitest --scheme glass` to see the background bend at its edges.
Use **Glass settings** at the bottom of the gallery to tune the effect without reloading.
**Transparency** controls the frame body from opaque to clear and scales the other glass
tints with it. **Blur** and **Refraction** show percentages of the theme's blur radius
and sampling offset. **Reflection** controls how much of the surrounding scene appears
in the curved rim. Drag the thumbs or use the mouse wheel. **Reset** restores 49%
transparency, 100% blur, 100% refraction and 55% reflection.

In your game, choose `"glass"` when you construct `gui::System`. Before calling
`System::draw()`, give the renderer a scene texture from the same device.

```cpp
auto scene = renderer.createTexture(rgba, byteCount, width, height, gui::Texture::PF_RGBA8888);
renderer.setGlassBackdrop(scene, true);
```

Pass `true` to draw the texture behind the GUI. Omit that argument if you draw the
scene yourself. Use an opaque texture with the top row first, mapped to the full
viewport. For a moving scene, call `renderer.updateTexture(...)` before drawing.
Call `renderer.setGlassBackdrop(nullptr)` to keep the translucent fills without refraction.

Use `renderer.setGlassSettings(tint, blur, refraction)` in C++ or
`render:setGlassSettings(tint, blur, refraction)` in Luau. Each argument scales the
corresponding material value. Use 0 to 2 for tint alpha and refraction, and 0 to 3
for blur. Pass `(1, 1, 1)` to restore the imageset values.

Use `renderer.setGlassReflection(strength)` in C++ or `render:setGlassReflection(strength)`
in Luau. Set the strength between 0 and 1. Move the pointer along a curved edge
to steer the glint and the mirrored colours. Drag a window to see a broader
highlight sweep across it, even if you hold the same spot on the title bar.
At zero, you still see the original static edge highlights.

The rim mirrors nearby pixels from the backdrop or previously drawn UI.
The reflection fades toward the centre and cannot show objects outside the
viewport. `System::draw()` uses the pointer's GUI coordinates even when the
host draws its own cursor. The lights stay still when the pointer and UI rest.

Drag a slider to see the track bend through its thumb. Glass controls sample the
UI beneath them before drawing their own shadows, outlines and fills. A button
over a panel sees the panel, and an edit box over another window sees the
composited window. Text, check marks, carets and focus rings stay sharp.
The glass skin runs the track under the thumb and uses the thumb image's width
for the horizontal drag target.

Each capture covers the control and the pixels its lens can reach. Adjacent
controls can share a snapshot when nothing has changed underneath them.
Without a readable target, glass samples the supplied scene texture.

| Renderer | How to enable UI refraction |
| --- | --- |
| OpenGL | Use the same single-sample framebuffer for reading and drawing. |
| Metal | After `beginFrame()`, call `setGlassTarget()` with the stored, blit-readable colour texture. Fetch `currentEncoder()` before `endFrame()` and end that encoder. See `app/guitest/graphics_metal.mm`. |
| Vulkan | After `beginFrame()`, pass the transfer source image and a compatible load pass to `setGlassTarget()`. See `app/guitest/graphics_vulkan.cpp`. |
| Software | No extra setup. With frame caching, a change repaints the affected lenses and the regions they sample. An unchanged frame skips the copy. |

To add glass to an image, use the circle in `material_field.png` with a uniform
[`slice`](#sliced-layers) and omit `sliceTexels`. For example, use this layer in a
32 × 32 image with the atlas named `field`.

```xml
<Rect texture="field" left="72" top="0" right="144" bottom="72" field="12"
      slice="20" glass="0.98" refraction="35" color="0.98 0.995 1 0.51" />
```

Set `glass` between 0 and 1 to control how much of the softened scene you see
under the tint. Set `refraction` to the maximum sampling offset in GUI units,
up to twice the corner radius before the live multiplier. Both default to zero.
The shader approximates a curved air-to-glass surface with a refractive index of 1.5.
It bends the scene most at the rim and leaves the flat centre in place. Use the alpha in `color` to adjust the tint for text contrast.

### Material

The material skin takes its colour roles, corner sizes, elevations and state layers from the Material 3
design tokens (the Expressive update, as published in `androidx.compose.material3`): tonal pill
buttons that keep their shape when pressed (Expressive tightens their corners; this skin does not), outlined text fields
with a primary outline 3 thick when focused, check boxes with a round state layer, a slider
with an active and an inactive track, a line handle and a stop dot, a 4 unit progress line with a
gap and a stop dot, a menu at elevation level 2 whose row under the cursor gets an 8% state layer,
and a dark tooltip without a shadow. The
sizes are compact: the gallery lays its controls out at about 60% of Material's own heights.

In three things the skin goes its own way. Its colours are not Material's tinted ones: the surfaces
are the plain greys of a desktop interface and the primary is a muted blue, laid out in Material's
roles. A frame window is not Material's dialog (corners of 28,
one colour): it has corners of 8 and a caption in the primary colour, with the title in
`captionText`. And whatever is pressed stands above the panel it is on.
Buttons, icon buttons (the close button, the arrows of a scroll bar and of a combo box), check
boxes, the slider's handle and the scroll bar's thumb cast a shadow at rest and under the cursor
(elevation level 1; a button rises to level 2 under the cursor) and none while they are held down,
when they lie level with the panel. Material itself raises only its elevated buttons. Rows of lists
and menus stay flat.

Some of that needs more than images, so the templates name a few parts that the bitmap skin simply
does not have (a part whose image is missing is not drawn):

| Template | Part | |
| --- | --- | --- |
| `editbox.xml`, `combobox.xml`, `keybinder.xml` | `<Focused Image="..." />` in `FrameImagery` | Drawn instead of the background while the box has the keyboard focus |
| `progressbar.xml` | `<Track Image="..." Gap="4" />`, `<Stop Image="..." />` in `Bar` | The track is drawn over the whole bar under the fill; with a field image and a `Gap` it stops that far from the fill on either side. The stop is drawn at the end of the track. A fill that is a field image is drawn over the filled part only, so both its ends keep their shape |
| `checkbox.xml` | `<CheckedPushed Image="..." />`, `<UncheckedPushed Image="..." />` in `StateImagery` | Drawn while the mouse button is held on the box; without them it keeps the image it has under the cursor |
| `slider.xml` | `<Track Active="..." Inactive="..." Stop="..." />` | The track left and right of the thumb (above and below it when the thumb moves vertically), and a mark at its far end |
| `listbox.xml` | `<SelectImagery Image="ListSelection" />` | The row under the cursor; a field image is stretched across the list |
| `combobox.xml` | `DropdownFill` as the list's background | The dropped list is a menu in the material skin, a panel in the bitmap one |
| `menu.xml` | `<Margin>`, `<RightPadding>` | Space round an item (a row is the item height plus two margins) and after the longest item's text |

To recolour the material skin, copy `material.imageset` and change the colours: the palette is
listed at its top, and no texture changes. To change its shapes, edit the masks:
`tools/skin_field/draw_masks.py` draws the circle, the arrows, the close cross, the resize grip and
the two outline rings (`box.png` and `tick.png` are drawn by hand), and its header has the command that packs them into
`material_field.png`.
