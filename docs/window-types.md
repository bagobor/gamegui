# Window types

This page lists every window type a layout can name: what it draws, the template it is normally
loaded from, the properties it reads beyond the [common ones](xml-reference.md#common-properties)
and the events it raises beyond the [common ones](xml-reference.md#events). The layout format
itself is described in the [XML layout reference](xml-reference.md), the script side in
[Scripting](scripting.md).

Everything here is taken from the `init` function of each class in `src/guilib/src` and from the
templates in `bin/data/base`. `bin/data/guitest/test.xml` shows nearly all of the types working
together.

## Overview

| Type | Extends | Base template | Script class |
| --- | --- | --- | --- |
| [`WindowBase`](#windowbase) | | none | `BaseWindow` |
| [`Label`](#label) | `WindowBase` | `base\label.xml` | `StaticText` |
| [`ImageBox`](#imagebox) | `WindowBase` | none | `ImageBox` |
| [`Button`](#button) | `Label` | `base\button.xml` | `Button` |
| [`ImageButton`](#imagebutton) | `Button` | `base\imagebutton.xml` | `ImageButton` |
| [`Thumb`](#thumb) | `ImageButton` | `base\thumb.xml` | `Thumb` |
| [`ScrollThumb`](#scrollthumb) | `Thumb` | `base\scrollthumb.xml` | `ScrollThumb` |
| [`Slider`](#slider) | `WindowBase` | `base\slider.xml` | `Slider` |
| [`ScrollBar`](#scrollbar) | `Slider` | `base\scrollbar.xml` | `ScrollBar` |
| [`Checkbox`](#checkbox) | `Label` | `base\checkbox.xml` | `Checkbox` |
| [`RadioButton`](#radiobutton) | `Checkbox` | `base\radiobutton.xml` | `RadioButton` |
| [`Editbox`](#editbox) | `Label` | `base\editbox.xml` | `Editbox` |
| [`KeyBinder`](#keybinder) | `Label` | `base\keybinder.xml` | `KeyBinder` |
| [`FrameWindow`](#framewindow) | `Panel` | `base\framewindow.xml` | `FrameWindow` |
| [`Panel`](#panel) | `WindowBase` | `base\panel.xml` | `Panel` |
| [`TabContainer`](#tabcontainer) | `Panel` | `base\tabcontainer.xml` | `TabContainer` |
| [`Progress`](#progress) | `Label` | none | `Progress` |
| [`ProgressBar`](#progressbar) | `Progress` | `base\progressbar.xml` | `BaseWindow`, cast to `Progress` |
| [`ImageBar`](#imagebar) | `Progress` | `base\imagebar.xml` | `BaseWindow`, cast to `Progress` |
| [`ScrollPane`](#scrollpane) | `WindowBase` | `base\scrollpane.xml` | `ScrollPane` |
| [`PropertyList`](#propertylist) | `WindowBase` | none | `PropertyList` |
| [`BaseList`](#baselist) | `Panel` | none | `BaseList` |
| [`ListBox`](#listbox) | `BaseList` | `base\listbox.xml` | `ListBox` |
| [`CategorizedList`](#categorizedlist) | `BaseList` | `base\categorizedlist.xml` | `CategorizedList` |
| [`VirtualList`](#virtuallist) | `Panel` | `base\virtuallist.xml` | `VirtualList` |
| [`Combobox`](#combobox) | `Editbox` | `base\combobox.xml` | `Combobox` |
| [`MarkupBase`](#markupbase) | `Label` | `base\markupbase.xml` | `MarkupBase` |
| [`MarkupText`](#markuptext) | `MarkupBase` | `base\markuptext.xml` | `MarkupText` |
| [`Tooltip`](#tooltip) | `WindowBase` | system-owned | `Tooltip` |
| [`Menu`](#menu) | `Panel` | system-owned, `base\menu.xml` | `Menu` |

A type reads the properties of the types it extends as well as its own: a `Button` accepts
`Text`, `Font` and `Formatting` because it is a `Label`. The "script class" column is the class a
handler sees in `this` or gets back from `gui:find`; see
[Scripting](scripting.md#window-classes).

Every type also reads the [layout properties](xml-reference.md#layouts) (`Layout`, `Padding`,
`Gap`, `ChildAlign`, `Width`, `Height`, `LayoutIgnore`). Where a type behaves differently in a
layout, its section says so: a `Label`, `Button`, `Checkbox` or `RadioButton` measures its text for
`fit`, a `FrameWindow` starts its layout below the title bar, and the lists and the tab container
place their own children, so `Layout` on them is ignored.

## How values are written

Property and attribute names are case-sensitive, and a name the type does not know is skipped
without a message. Two spellings are easy to get wrong: `ImageBox` reads `imageset` in lower case,
and the state elements of an `ImageButton` take a lower-case `image` attribute.

| Kind | Format |
| --- | --- |
| bool | `true` in any letter case, or `1`; anything else is false |
| number | a decimal number, e.g. `0.5` |
| colour | `r g b a`, components 0–1; alpha may be left out and is then 1 |
| font | the name of a font, see below |
| formatting | `LeftAligned`, `RightAligned`, `Centred`, `Justified`, `WordWrapLeftAligned`, `WordWrapRightAligned`, `WordWrapCentred`, `WordWrapJustified`; any other text means `LeftAligned` |

**Fonts.** `<Font>` names a font. `Default` is the scheme's default font
(`bin/data/font/default.font`). Any other name loads `font/<name>.font`, so write it as the file is
named, in lower case: `bigdefault`, `bigdefaultuni`, `osddefault`, `smalldefault`,
`smalldefaultbold`. A file system that ignores case forgives `OSDDefault`; Linux does not.

A font file names the typeface, its size in points and, optionally, the files of its bold and
italic faces and a colour font for emoji:

```xml
<Font Name="Default" Filename="DejaVuSans.ttf" Bold="DejaVuSans-Bold.ttf" Type="FreeType" Emoji="system" Size="9" />
```

`Bold`, `Italic` and `BoldItalic` name the files that draw `[b]` and `[i]` spans of
[markup text](#markup-tags). The font makes a face it has no file for: it thickens the outlines
for a bold and sets the letters a 24th of an em further apart, and it slants them by 12 degrees for
an italic. With only `Bold` named, a bold italic is the bold file slanted. A file the font names
but cannot read is logged, and the face is made the same way. A made face needs a scalable font.

| `Emoji` | Emoji are drawn by |
| --- | --- |
| left out | the font itself, in the text's colour, where it has the glyphs (DejaVu Sans has the faces 😀–🙀) |
| `system` | the system's colour emoji font: Apple Color Emoji on macOS, Segoe UI Emoji on Windows, Noto Color Emoji on Linux where it is installed. Where there is none (a web page has none), as if left out |
| a file name | that font, from the `font` directory like `Filename`: ship one to have the same emoji everywhere. A file that cannot be read is logged as a warning, and emoji are drawn as if `Emoji` were left out |

A colour emoji keeps its own colours: the text's colour gives it only its transparency. Text
effects follow its shape. Fonts with outline layers (COLR, versions 0 and 1) and with PNG pictures
(sbix, CBDT) are read; a picture is scaled to the text's size. Emoji sequences (a flag, a family, a
skin tone) are one picture when the emoji font has them. An emoji the emoji font has no glyph
for is drawn by the font itself, in the text's colour, where the font has one. The fonts in `bin/data/font` all ask for `system`.

`Fallback` names fonts for the characters the font lacks (DejaVu Sans has no Chinese, Japanese,
Korean, Thai or Indic scripts), separated by commas and looked through in that order:

```xml
<Font Name="Default" Filename="DejaVuSans.ttf" Type="FreeType" Fallback="NotoSansJP.ttf, system" Size="9" />
```

A file name is a font in the `font` directory, loaded with the font; one that cannot be read is
logged as a warning. `system` stands for the system's fonts for those scripts, always looked at
after the files named. They are mapped the first time a text needs a character no other font has,
so a game that stays within its own font pays nothing. Which fonts there are depends on the system:
a web page has none, and a Linux system has the Noto fonts it installed. Ship the fonts of the
languages your game supports to have the same text everywhere. Chinese, Japanese and Korean share
characters and draw some differently, so list the player's language first. A fallback's glyphs
stand on the font's line: the line's height stays the font's. In a bold or italic face a fallback
without one is thickened or slanted to match. The shipped fonts, other than the
test ones, ask for `system`.

**Imagery sections.** Controls that are drawn from images take a section such as `<FrameImagery>`
or `<States>`. Its `imageset` attribute names an imageset in `bin/data/imageset` (`material`,
`skin` or `Cursors`); left out or empty, it means the scheme's default imageset: `material` for the
`default` scheme, `skin` for `classic`. The base templates leave it out, so they work with either
scheme. The child elements name images in that set. A part whose image is missing or not named is not drawn.

**Templates and their children.** A template may already contain named children (the `thumb` of a
slider, the `Close` button of a frame window). An element in the layout with the same type and
name configures that existing child instead of creating a new one; such an element must not have a
`file` attribute.

## WindowBase

A window that draws nothing. It groups other windows, catches input for an area, or is drawn by
its own `On_Draw` handler.

There is no template to load it from: `base\common.xml` has a `<BaseWindow>` root, which is not a
type the loader knows. `WindowBase` reads the common properties only and raises the common events
only.

```xml
<root>
	<Children>
		<WindowBase name="Notes">
			<Properties>
				<Area>10 10 600 20</Area>
				<Visible>true</Visible>
				<IgnoreInputEvents>true</IgnoreInputEvents>
			</Properties>
			<Children>
				<Label name="Hint" file="base\label.xml">
					<Properties>
						<Area>0 0 600 18</Area>
						<Formatting>LeftAligned</Formatting>
						<Forecolor>1 1 1 1</Forecolor>
						<Text>A plain window draws nothing itself and groups its children.</Text>
					</Properties>
				</Label>
			</Children>
		</WindowBase>
	</Children>
</root>
```

### Animated changes of look

A control whose look depends on its state eases between looks (see
[Transitions](xml-reference.md#transitions)); `WindowBase` does the timing for any control that
reports its look. A control of your own in C++ does two things:

```cpp
class Toggle : public gui::Label
{
protected:
	// one number per look, as the control likes; the window notices each
	// change before it draws and starts the transition
	int visualState() override { return (m_on ? 1 : 0) | (m_hovered ? 2 : 0); }

	void render(const gui::Rect& rc, const gui::Rect& clip) override
	{
		// shownFrom() under shownTo(), the latter shownWeight() opaque
		m_system.getRenderer().drawBlend(image(shownFrom()), image(shownTo()), shownWeight(),
			rc, 1.f, clip, m_backColor, gui::ImageOps::Stretch, gui::ImageOps::Stretch);
		gui::Label::render(rc, clip);
	}
	const gui::Image* image(int look) const;
	bool m_on = false, m_hovered = false;
};
```

Calling `initTransition(node)` from `init()` reads the `transition` and `easing` attributes of an
imagery node, and `syncVisualState()` from an event handler starts the change at once, so that
`isTransitioning()` is true before the next frame; without it the change starts when the window
next draws. `Renderer::blendSize` gives the size of a part, such as an end cap, part way through.

### Keyboard focus

One window at a time has the keyboard focus and gets the keys. A window takes it when it is
pressed and is a tab stop (`<TabStop>true</TabStop>`; a press on a window that is none gives it to
the nearest tab stop around it), when Tab or Shift+Tab reaches it, or from `setInputFocus(true)`.
Hiding or disabling a window cancels keyboard focus, pointer capture and exclusive input
in the window and its children.

**Tab** moves the focus to the next tab stop and Shift+Tab to the one before, round from the last
to the first. The round is the frame window the focus is in: every tab stop inside it, through
panels, scroll panes and lists, in the order of the layout, and none in another frame window. The
tab stops outside every frame window are a round of their own. `TabIndex` above 0 puts a window
ahead of the layout's order. Hidden and disabled windows are passed by with all that is in them,
and so are the parts of a control (a combo box's button, a slider's thumb). With no focused window
Tab does nothing: a game says when its interface takes the keyboard, with `setInputFocus(true)`
on a window or `System::focusNext()`, which starts at the first tab stop of the frame window in
front. A control of your own keeps Tab out of its parts with `tabsInside()`, and a container
other than a frame window becomes a round with `isTabScope()`. A tab stop that Tab reaches inside
a scroll pane is scrolled into sight.

**A gamepad** moves the focus by direction: a step of its D-pad or stick goes to the nearest tab
stop that way in the same round, or to the window a `FocusLeft`, `FocusRight`, `FocusUp` or
`FocusDown` property names. Its accept button works the focused window as Space does and its
cancel button is Escape. A slider keeps the steps along its length, a list those that move its
selection, an open combo box all of them. The host sends the steps: see
[Gamepad](host-input.md#gamepad).

The focused window is marked with the scheme's [focus mark](xml-reference.md#focus-mark) while the
keyboard is in use: a key press shows the mark and a mouse press hides it, so a player who only
clicks never sees it. Shift, Control, Alt and Command alone do not count. A host driven by a
gamepad shows it for good with `System::showFocusMark(true)`, a script with
`gui.focusMarkShown = true`.

An `Editbox`, `Combobox` or `KeyBinder` whose skin has a `<Focused>` frame shows the focus with
that, mouse or keyboard, and gets no mark. A `CategorizedList` puts the mark round its current
heading. A control of your own does either with `drawsFocusLook()` and `focusMarkArea()`.

### Disabled windows

`Enabled` set to `false` in a layout, `setEnabled(false)` in C++ or `enabled = false` in a script
disables a window and every window inside it:

- it gets no mouse, keyboard or text events, and a press on it goes to no window behind it;
- it takes no drop: a window dragged onto it and let go is dropped on nothing;
- it cannot take the keyboard focus, loses it if it has it, and Tab steps over it;
- it is drawn fainter, at the opacity of the scheme's
  [`<Disabled>`](xml-reference.md#disabled-windows) (0.38 without one). A `Button` or `ImageButton`
  whose skin has a `<Disabled>` state shows that instead, at full strength.

The mouse wheel passes a disabled window on to the windows around it, so a disabled list does not
stop its page from scrolling.

`getEnabled()` is the window's own setting, the one a layout or a property editor reads and
writes. `isEnabled()` is the answer to "does it take input now": false also when a window around
it is disabled. Enabling the outer window gives the inner ones back as they were.

```lua
local form = gui:find("Options.Network")
form.enabled = online          -- every control in the group follows
print(form:find("Port"):isEnabled())
```

## Label

One block of text in one font and one colour (`Forecolor`), aligned and optionally word-wrapped
inside the window's area. Template: `base\label.xml`. In script the class is called `StaticText`.
With `<Width>fit</Width>` or `<Height>fit</Height>` in a [layout](xml-reference.md#layouts) it is as
wide as its widest line and as tall as its lines.

| Property | Value | Meaning |
| --- | --- | --- |
| `Text` | text | The text to show |
| `Font` | font | The font; see the attributes below |
| `Formatting` | formatting | Horizontal alignment and word wrap. The template sets `Centred` |
| `Spacing` | number | Spacing between letters, as a factor. Only this window's text uses it, not the font's other users |
| `Overflow` | `clip` or `ellipsis` | What happens to text that does not fit. `clip`, the default, draws what fits. `ellipsis` ends a line that is too wide with `…`, and wrapped text with more lines than the label is high ends its last line that fits with it. The cut never falls inside a character, and a space before it is dropped. Plain labels only: buttons and boxes ignore it |
| `Centred` | bool | `true` (the initial value) centres the text block vertically in the area. With `false` the label changes its own height to fit the lines whenever its text is set from script |

`<Font>` takes three optional attributes for a plain drop shadow, which is the text drawn once
more, offset, in `Backcolor`. All three are read whenever a `Font` element is present, so state
them together. The [text effects](xml-reference.md#text-effects) are the newer way to get a
shadow.

| Attribute | Value | Meaning |
| --- | --- | --- |
| `shadow` | `true` or `1` | Draws the shadow |
| `shadow_scale` | `width height` | Scale of the shadow text |
| `shadow_offset` | `x y`, whole numbers | Offset of the shadow text |

A label with `Overflow` `ellipsis` still holds its whole text. A script asks `textCut` whether the
label shows less than that, for instance to give it a tooltip with all of it:

```xml
<Label name="Title" file="base\label.xml">
	<Properties>
		<Area>16 16 120 16</Area>
		<Formatting>LeftAligned</Formatting>
		<Overflow>ellipsis</Overflow>
		<Text>A title too long for its place</Text>
	</Properties>
	<Events>
		<On_TooltipShow>if this.textCut then gui.tooltip.text = this.text end</On_TooltipShow>
	</Events>
</Label>
```

A label raises no events of its own.

```xml
<root>
	<Children>
		<Label name="LabelRight" file="base\label.xml">
			<Properties>
				<Area>16 16 298 16</Area>
				<Formatting>RightAligned</Formatting>
				<Font>smalldefault</Font>
				<Forecolor>1 1 1 1</Forecolor>
				<Text>Label, right aligned, small font</Text>
			</Properties>
		</Label>
	</Children>
</root>
```

## ImageBox

One image from an imageset, tinted by `Backcolor`. There is no usable template:
`base\staticimage.xml` has a `<StaticImage>` root, which is not a type the loader knows, so write
the properties in the layout.

| Property | Value | Meaning |
| --- | --- | --- |
| `imageset` | imageset name | The set the image comes from. Note the lower-case name |
| `Image` | image name | The image in that set |
| `HorzFormatting` | `Stretch`, `Tile`, `None`, `Zoom`, `Center` | How the image fills the width. `Stretch` is the initial value |
| `VertFormatting` | the same | How the image fills the height |

The formatting words may also be written in lower case. An image box raises no events of its own.

```xml
<root>
	<Children>
		<ImageBox name="TestImage1">
			<Properties>
				<Area>40 40 12 22</Area>
				<imageset>Cursors</imageset>
				<Image>CursorNormal</Image>
			</Properties>
		</ImageBox>
	</Children>
</root>
```

## Button

A push button: a `Label` drawn over a background that changes with the state of the button.
Template: `base\button.xml`. With `<Width>fit</Width>` in a [layout](xml-reference.md#layouts) it
is as wide as its caption plus its end caps (at least 12 each side); its height stays as the
template sets it.

Beyond the `Label` properties it reads one imagery section, `<States imageset="...">`, with one
child per state: `<Normal>`, `<Hovered>`, `<Pushed>` and `<Disabled>`. Each takes three
attributes:

| Attribute | Meaning |
| --- | --- |
| `Background` | Image for the middle |
| `Left` | Image for the left end, drawn at its own width |
| `Right` | Image for the right end, drawn at its own width |

```xml
<States imageset="skin">
	<Normal Background="ButtonMiddleNormal" Left="ButtonLeftNormal" Right="ButtonRightNormal" />
	<Hovered Background="ButtonMiddleHovered" Left="ButtonLeftHovered" Right="ButtonRightHovered" />
	<Pushed Background="ButtonMiddlePushed" Left="ButtonLeftPushed" Right="ButtonRightPushed" />
</States>
```

| Event | Raised when |
| --- | --- |
| `On_Clicked` | The left button is released over the button after it was pressed on it, or Space or Enter is pressed and released while the button keeps focus |

A button takes every mouse button event that reaches it, so a click on it never moves a
`FrameWindow` underneath.

```xml
<root>
	<Children>
		<Button name="TestButton" file="base\button.xml">
			<Properties>
				<Area>16 16 110 24</Area>
				<Text>Button</Text>
			</Properties>
			<Events>
				<On_Clicked>this.text = "Clicked"</On_Clicked>
			</Events>
		</Button>
	</Children>
</root>
```

`base\tab.xml` is the button of the older tab control that `bin/data/base/common.lua` builds in
script (`Tab.Register`): a `Button` with a grey `Backcolor`, which `Tab.Activate` turns white. New
layouts should use a [`TabContainer`](#tabcontainer).

## ImageButton

A button drawn from one whole image per state, stretched to the window; the label text is drawn
on top. Templates: `base\imagebutton.xml` (the close-button images),
`base\closebutton.xml` (hides its parent when clicked), `base\resize_button.xml` (a corner grip
that resizes its parent) and `base\lockbutton.xml` (toggles `movable` on a parent `FrameWindow`).

It reads the `Label` properties and its own form of `<States imageset="...">`: the children are
again `<Normal>`, `<Hovered>`, `<Pushed>` and `<Disabled>`, but each takes a single lower-case
`image` attribute. The `Background`, `Left` and `Right` attributes of a `Button` are not read.

It raises `On_Clicked` as a `Button` does.

```xml
<root>
	<Children>
		<ImageButton name="TestImageButton" file="base\imagebutton.xml">
			<Properties>
				<Area>16 16 44 20</Area>
				<States imageset="skin">
					<Normal image="CloseButton" />
					<Hovered image="CloseButtonHover" />
					<Pushed image="CloseButtonPushed" />
				</States>
			</Properties>
			<Events>
				<On_Clicked>this.visible = false</On_Clicked>
			</Events>
		</ImageButton>
	</Children>
</root>
```

## Thumb

The part of a slider that is dragged along a track. It is used as the child named `thumb` of a
[`Slider`](#slider) rather than on its own. Template: `base\thumb.xml`.

It reads the `ImageButton` properties, `<States>` with `image` attributes included, and:

| Property | Value | Meaning |
| --- | --- | --- |
| `Horizontal` | bool | `true` (the initial value) moves the thumb along x, `false` along y |
| `TrackArea` | `x y width height` | The area, in the parent's coordinates, the thumb can move in. A `Slider` or `ScrollBar` parent sets it itself |
| `Progress` | number, 0–1 | Position along the track |
| `Movable` | bool | `false` stops the mouse from dragging it. Initially `true` |

Dragging a thumb does not raise `On_Clicked`. The thumb reports its movement to the slider that
owns it, and the slider raises `On_Tracked`.

This is how `base\slider.xml` declares its thumb:

```xml
<Thumb name="thumb" file="base\thumb.xml">
	<Properties>
		<Horizontal>true</Horizontal>
		<Area>0 0 10 16</Area>
	</Properties>
</Thumb>
```

## ScrollThumb

The thumb of a [`ScrollBar`](#scrollbar). Template: `base\scrollthumb.xml`.

It reads the `Thumb` properties, but is drawn the way a `Button` is: its `<States>` children take
`Background`, `Left` and `Right`. On a vertical thumb `Left` is the top end and `Right` the bottom
end.

```xml
<ScrollThumb name="thumb" file="base\scrollthumb.xml">
	<Properties>
		<Horizontal>false</Horizontal>
		<Area>0 17 17 16</Area>
		<Align>hcenter</Align>
		<Stick>hcenter</Stick>
	</Properties>
</ScrollThumb>
```

The excerpt is from `base\scrollbar.xml`.

## Slider

A value between 0 and 1, set by dragging a thumb or with the keys. Template: `base\slider.xml`,
which contains the thumb, makes the slider a tab stop, and has an `On_MouseWheel` handler that
moves the value by a fifth of `Step` per notch (0.01 without a `Step`).

| Property | Value | Meaning |
| --- | --- | --- |
| `Step` | number | How far one arrow key moves the value. 0.05 when left out or 0 |

It needs a child named `thumb` that is a `Thumb`. A press on the thumb gives the slider the
keyboard focus.

| Key | A slider along x | A slider down y |
| --- | --- | --- |
| Right | one step up | one step down the slider |
| Left | one step down | one step up the slider |
| Up | one step up | one step up the slider |
| Down | one step down | one step down the slider |
| Page Up, Page Down | five steps up, five down | five steps up the slider, five down it |
| Home, End | 0 and 1 | 0 (the top) and 1 |

It draws its own track from a `<Track imageset="..." Active="..." Inactive="..." Stop="...">`
element, whose attributes name images: `Active` fills the track up to the thumb, `Inactive` the
rest of it after the thumb, and `Stop` marks the far end while the thumb is clear of it. A slider
whose thumb moves vertically draws the same down its height, from the top. Each image is optional,
and without a `<Track>` the slider draws nothing. The template names the `material` images, which
the `skin` imageset lacks, so with the `classic` scheme the track has to be a separate `ImageBox`
placed behind the slider, as in the example below. With the default scheme its image is missing
and the box draws nothing.

| Event | Raised when |
| --- | --- |
| `On_Tracked` | The thumb moves, whether by the mouse or from script |

In script the value is `scroll`.

```xml
<root>
	<Children>
		<ImageBox name="SliderTrack">
			<Properties>
				<Area>16 26 220 4</Area>
				<!-- empty: the image comes from the scheme's imageset -->
				<imageset />
				<Image>SliderTrack</Image>
				<IgnoreInputEvents>true</IgnoreInputEvents>
			</Properties>
		</ImageBox>
		<Slider name="TestSlider" file="base\slider.xml">
			<Properties>
				<Area>16 20 220 16</Area>
			</Properties>
			<Events>
				<On_Load>this.scroll = 0.5</On_Load>
				<On_Tracked>
					gui:find("SliderValue").text = math.floor(this.scroll * 100 + 0.5) .. "%"
				</On_Tracked>
			</Events>
		</Slider>
		<Label name="SliderValue" file="base\label.xml">
			<Properties>
				<Area>244 20 70 16</Area>
				<Formatting>RightAligned</Formatting>
				<Forecolor>1 1 1 1</Forecolor>
				<Text>50%</Text>
			</Properties>
		</Label>
	</Children>
</root>
```

The layout's `<Events>` section adds `On_Load` and `On_Tracked` to the handlers of the template;
the template's `On_MouseWheel` handler stays.

## ScrollBar

A slider with a track, a thumb sized to the visible share of a document, and a button at each
end. Template: `base\scrollbar.xml`, which is vertical and 17 units wide.

| Property | Value | Meaning |
| --- | --- | --- |
| `Horizontal` | bool | Direction of the bar: `false` (the initial value, and what the template sets) runs along y |
| `Step` | number | How far `scroll` (0–1) moves for one click on an end button or one notch of the wheel. The template sets `0.1` |
| `Document` | number | Length of the scrolled content, in the same units as the bar's own length. The thumb covers the share of the track that the bar's length is of the document |

The imagery section is `<Frame imageset="...">` with three children, each with an `Image`
attribute: `<Background>`, `<Left>` and `<Right>` (the top and bottom ends of a vertical bar).

The bar expects three named children: `thumb` (a `ScrollThumb`), `dec` and `inc` (buttons that
step towards 0 and towards 1). The template provides all three.

The template's bar is no tab stop. One that is made a tab stop takes the two arrows along its own
direction (a `Step` each), Page Up and Page Down (nine tenths of what the bar's length shows of the
document), Home and End. The arrows across it are left to other windows.

It raises `On_Tracked` as a `Slider` does.

```xml
<root>
	<Children>
		<ScrollBar name="TestScroll" file="base\scrollbar.xml">
			<Properties>
				<Area>16 16 17 180</Area>
				<Document>720</Document>
			</Properties>
			<Events>
				<On_Tracked>
					gui:find("ScrollValue").text = "at " .. math.floor(this.scroll * 100 + 0.5) .. "%"
				</On_Tracked>
			</Events>
		</ScrollBar>
		<Label name="ScrollValue" file="base\label.xml">
			<Properties>
				<Area>40 16 80 16</Area>
				<Formatting>LeftAligned</Formatting>
				<Forecolor>1 1 1 1</Forecolor>
				<Text>at 0%</Text>
			</Properties>
		</Label>
	</Children>
</root>
```

## Checkbox

A box that is checked or not, with a label to its right. Template: `base\checkbox.xml`.
With `fit` in a [layout](xml-reference.md#layouts) it is its box, a 4 unit space and its text. The
box is drawn as tall as the check box and keeps its image's shape, so a taller check box has a
wider box.

| Property | Value | Meaning |
| --- | --- | --- |
| `Checked` | bool | The state at start |

The imagery section is `<StateImagery imageset="...">` with four children, each with an `Image`
attribute: `<Checked>`, `<Unchecked>`, `<CheckedHovered>` and `<UncheckedHovered>`. The hovered
images fall back to the plain ones when they are missing. Two more are optional: `<CheckedPushed>`
and `<UncheckedPushed>` are shown while the left mouse button is held down on the box, with the
cursor still over it.

| Event | Raised when |
| --- | --- |
| `On_StateChanged` | The box is toggled: a click released over it, or Space or Enter released while it has the focus |

A check box handles mouse buttons, mouse enter and mouse leave itself, so its `On_MouseButton`,
`On_MouseEnter` and `On_MouseLeave` handlers are not called.

```xml
<root>
	<Children>
		<Checkbox name="TestCheck" file="base\checkbox.xml">
			<Properties>
				<Area>16 16 160 13</Area>
				<Checked>true</Checked>
				<Forecolor>1 1 1 1</Forecolor>
				<Text>Checked at start</Text>
			</Properties>
			<Events>
				<On_StateChanged>this.text = this.checked and "Checked" or "Not checked"</On_StateChanged>
			</Events>
		</Checkbox>
	</Children>
</root>
```

## RadioButton

A `Checkbox` that belongs to a group, of which one button is checked. Template:
`base\radiobutton.xml`. The group is the radio buttons under the same parent with the same `Group`
name; buttons with no `Group` form one group of their own in that parent. Buttons of the same name
under different parents are separate groups.

| Property | Value | Meaning |
| --- | --- | --- |
| `Checked` | bool | The state at start. A layout that checks two buttons of a group keeps the one loaded last |
| `Group` | text | The group's name |

A click, Space or Enter checks the button and unchecks the others of its group. A click on the
checked button changes nothing. With the focus on a button, Right and Down check the next button
of the group and move the focus to it, and Left and Up the one before; they go round from the last
to the first. A step of a D-pad does the same but stops at either end, so the next step takes the
focus out of the group. A hidden or disabled button is stepped over.

The imagery is that of a check box, with the `Radio…` images of the skin.

| Event | Raised when |
| --- | --- |
| `On_StateChanged` | The user checked the button. The button that was unchecked raises nothing |

`setChecked(true)` from code unchecks the other buttons too and raises no event.

```xml
<root>
	<Children>
		<RadioButton name="Easy" file="base\radiobutton.xml">
			<Properties>
				<Area>16 16 140 18</Area>
				<Group>difficulty</Group>
				<Text>Easy</Text>
			</Properties>
		</RadioButton>
		<RadioButton name="Hard" file="base\radiobutton.xml">
			<Properties>
				<Area>16 40 140 18</Area>
				<Group>difficulty</Group>
				<Checked>true</Checked>
				<Text>Hard</Text>
			</Properties>
		</RadioButton>
	</Children>
</root>
```

## Editbox

Editable text with a caret and a selection: one line from `base\editbox.xml`, or several with a
scroll bar from `base\textbox.xml` (see [Text box](#text-box) below).

| Property | Value | Meaning |
| --- | --- | --- |
| `Text` | text | The text at start |
| `MaxLength` | whole number | The longest text it accepts, in UTF-16 units: an emoji counts 2 or more. The template sets `1024` |
| `Password` | bool | Shows `*` in place of every character: an emoji sequence or a letter with its accents is one |
| `Numeric` | bool | Accepts digits only (the gallery test types `a1b2` and gets `12`) |
| `ReadOnly` | bool | Refuses typing and deleting; the caret still moves and text can be selected |
| `Placeholder` | text | Shown in an empty box in a muted colour (the scheme's `placeholderText`, or `Forecolor` at half strength), to say what belongs in it. It is not the box's text |
| `CaretBlink` | seconds | While the box has the keyboard focus, the caret shows and hides every this many seconds; `0` (the default) keeps it shown |
| `MultiLine` | bool | The text wraps to the width of the box, Return starts a line and the box scrolls up and down. A password or a numeric box stays on one line |

The text is always left aligned: `Formatting` is ignored.

The imagery section is `<FrameImagery imageset="...">` with five children, each with an `Image`
attribute: `<Left>`, `<Right>` and `<Background>` for the frame, `<Caret>` and `<Selection>`. An
optional `<Focused>` image takes the place of `<Background>` while the box has the keyboard focus.

Keys, while the box has the keyboard focus. The command and word keys are Command and Option on
Apple systems and Control elsewhere; see [Host input](host-input.md#shortcut-keys).

| Key | Does |
| --- | --- |
| Left, Right | Move the caret one character: an emoji sequence or a letter with its accents is one. With a selection, drop it and stop at its edge |
| Home, End | Move to the start or the end. Where the command key is not the word key, the command key with Left or Right does the same |
| word key + Left, Right | Move to the start of the word before the caret or the end of the word after it. Spaces and punctuation are stepped over. A password box moves to the start or the end |
| Shift + any of the above | Extend the selection from where it started |
| command key + A | Select all |
| command key + C, X, V | Copy, cut, paste through the [clipboard](host-input.md#clipboard). Where the command key is Control, also Control+Insert, Shift+Delete and Shift+Insert |
| Backspace, Delete | Remove the selection, or the character before or after the caret |
| word key + Backspace, Delete | Remove the word before or after the caret |
| command key + Z | Undo. Typing goes back a word at a time, a run of Backspace or Delete as one change, a paste or a cut as one. The box keeps the last 100 changes |
| command key + Shift + Z | Redo. Where the command key is Control, also Control+Y |
| Return | Send `TextAcceptedEvent` to C++ listeners (the property inspector applies the value on it) |

The box reports the keys above as used, so no window around it acts on them: a scroll pane does
not scroll while Home moves the caret. Return in a one-line box and keys the box has no use for
go on to the windows around it.

Text set by the program (`Text`, `setText`) starts the undo history afresh, and a read-only box
undoes nothing.

Pasted text becomes one line: line breaks and tabs turn into spaces. Text past `MaxLength` is cut
off at a character, and a numeric box refuses a paste that is not all digits. A password box copies
and cuts nothing; a read-only box copies and neither cuts nor pastes.

**Input methods.** While an input method composes text (Japanese, Chinese, Korean, dead keys on
some platforms), the host passes the unfinished text to `System::handleComposition`. The box shows
it at the caret with a line under it; it is no part of `Text`, and the keys stay with the input
method until the host ends the composing and sends the final text as characters. A password, a
numeric and a read-only box take no composed text. [Host input](host-input.md#input-methods) has
the host's side.

With the mouse: a press puts the caret, a drag selects, Shift and a press select from the caret
(or from where the selection started) to the cursor, and a double click selects the word under the
cursor, or all of a password box.

An edit box raises no events of its own. To react to typing, handle the common `On_Char` or
`On_KeyboardButton` event.

```xml
<root>
	<Children>
		<Editbox name="TestNumeric" file="base\editbox.xml">
			<Properties>
				<Area>16 16 224 24</Area>
				<Numeric>true</Numeric>
				<MaxLength>8</MaxLength>
				<Text>42</Text>
			</Properties>
		</Editbox>
	</Children>
</root>
```

### Text box

`base\textbox.xml` is an `Editbox` with `MultiLine` on, a `MaxLength` of 65535 and a `ScrollBar`
child named `scrollbar` down its right edge. Any multi-line box with such a child keeps the bar in
step with the text; one without scrolls by the caret and the wheel alone.

In a multi-line box:

| Key | Does |
| --- | --- |
| Return | Starts a new line. With the command key it sends `TextAcceptedEvent` |
| Up, Down | Move the caret a line, keeping its column across shorter lines. On the first line Up goes to the start of the text, on the last Down to its end |
| Page Up, Page Down | Move the caret and the view by one page less a line |
| Home, End | Move to the start or the end of the line; with the command key, of the text. Where the command key is not the word key, the command key with Left and Right is Home and End, and with Up and Down the start and the end of the text |
| Shift + any of the above | Extend the selection |

Lines break at spaces, and a word wider than the box is cut between characters. A line feed in
`Text` starts a line; `\r\n` and a lone `\r` count as one. Pasted text keeps its line breaks. The
wheel scrolls three lines. A script reads `lineCount` and `firstLine` (the first line shown, from
0). Turning `MultiLine` off puts a space in place of every line break.

```xml
<root>
	<Children>
		<Editbox name="Notes" file="base\textbox.xml">
			<Properties>
				<Area>16 16 392 136</Area>
				<Placeholder>Notes go here</Placeholder>
			</Properties>
		</Editbox>
	</Children>
</root>
```

The frame of the classic skin is three images drawn for one line. A taller box keeps their top and
bottom halves at their height and fills the room between with the row under their middle, so the
frame's lines stay as thin as they were drawn.

## KeyBinder

A box that records the next key, mouse button or wheel movement, for key-binding screens.
Template: `base\keybinder.xml`.

It reads the `Label` properties, of which `Formatting` is ignored (the text is left aligned) and
`TabStop` is forced off. The imagery section is `<FrameImagery imageset="...">` with `<Left>`,
`<Right>` and `<Background>`, each with an `Image` attribute, and an optional `<Focused>` that takes
the place of `<Background>` while the box has the focus or is armed.

A left click on the box arms it: it then takes all input, and the next key release, mouse button
release, double click or wheel movement is reported and disarms it. The left Alt, Shift and Ctrl
keys arrive as modifiers of the key that follows. Hiding or disabling the box or its parent,
or leaving the application, disarms it without reporting a binding.

| Event | Raised when |
| --- | --- |
| `On_KeyBind` | An armed box has caught an input. The arguments are a `BinderEventArgs`; see [Scripting](scripting.md#event-arguments) |

The binder does not change its own text; the handler does.

```xml
<root>
	<Children>
		<KeyBinder name="TestBinder" file="base\keybinder.xml">
			<Properties>
				<Area>16 16 224 24</Area>
				<Text>click, then press a key</Text>
			</Properties>
			<Events>
				<On_KeyBind>
					local args = to_bindargs(eventArgs)
					if args.isKbd then
						this.text = "bound to key " .. tostring(args.kbutton)
					elseif args.isWheel then
						this.text = "bound to wheel " .. tostring(args.mwheel)
					else
						this.text = "bound to mouse button " .. tostring(args.mbutton)
					end
				</On_KeyBind>
			</Events>
		</KeyBinder>
	</Children>
</root>
```

## Panel

A rectangle with a frame, drawn from nine images; the usual background for a group of controls.
Template: `base\panel.xml`.

The imagery section is `<FrameImagery imageset="...">`. Each child takes an `Image` attribute:

| Child | Part |
| --- | --- |
| `Background` | The fill |
| `Top`, `Bottom`, `Left`, `Right` | The edges |
| `TopLeft`, `TopRight`, `BottomLeft`, `BottomRight` | The corners |

A panel raises no events of its own. Mouse events that no child handles pass through it to its
parent.

```xml
<root>
	<Children>
		<Panel name="TestSubWindow" file="base\panel.xml">
			<Properties>
				<Area>16 16 298 58</Area>
			</Properties>
			<Children>
				<Label name="PanelLabel" file="base\label.xml">
					<Properties>
						<Area>8 5 282 16</Area>
						<Formatting>LeftAligned</Formatting>
						<Text>Panel with a password edit box</Text>
					</Properties>
				</Label>
				<Editbox name="TestSubEditWindow" file="base\editbox.xml">
					<Properties>
						<Area>8 26 282 24</Area>
						<Password>true</Password>
						<Text>secret</Text>
					</Properties>
				</Editbox>
			</Children>
		</Panel>
	</Children>
</root>
```

## FrameWindow

A panel with a caption bar that the user can drag. Template: `base\framewindow.xml`, which adds a
`Close` button (`base\closebutton.xml`) and a `Resize` grip (`base\resize_button.xml`). The sample
layouts load it through `guitest\testfr.xml`, a thin wrapper around the same template.
With a `Layout` of its own, its children start below the caption bar: the caption's height is
added to the top `Padding`. The `Close` and `Resize` buttons are stuck to its edges, so the layout
leaves them where they are (see [Layouts](xml-reference.md#layouts)).

| Property | Value | Meaning |
| --- | --- | --- |
| `Title` | text | The caption text |
| `Font` | font | The caption font |
| `Formatting` | formatting | Alignment of the caption text. The template sets `Centred` |
| `CaptionColor` | colour | Colour of the caption text. Initially black |
| `Movable` | bool | Whether the mouse can drag the window. Initially `true` |
| `ClampToScreen` | bool | Keeps a dragged window inside its parent. Initially `true` |

It has two imagery sections: the `<FrameImagery>` of a [`Panel`](#panel) for the body, and
`<Caption imageset="...">` with `<Left>`, `<Right>` and `<Background>` (each with an `Image`
attribute) for the caption bar. The caption is as tall as its left image.

| Event | Raised when |
| --- | --- |
| `On_Move` | The window is being dragged |

A movable frame window starts a drag on any mouse button press that reaches it, not only on the
caption. A press reaches it when no child handled it: buttons, check boxes and edit boxes handle
theirs, a plain `Label` or `WindowBase` does not. A child with an `On_MouseButton` handler of its
own has to set `eventArgs.handled = true` on the press, or the frame window takes the mouse and the
child never sees the release.

```xml
<root>
	<Children>
		<FrameWindow name="TestWindow" file="base\framewindow.xml">
			<Properties>
				<Area>10 10 330 120</Area>
				<Title>Basic controls</Title>
			</Properties>
			<Children>
				<Label name="LabelLeft" file="base\label.xml">
					<Properties>
						<Area>16 40 298 16</Area>
						<Formatting>LeftAligned</Formatting>
						<Text>Drag the window by its title, resize it by its corner grip.</Text>
					</Properties>
				</Label>
			</Children>
		</FrameWindow>
	</Children>
</root>
```

## TabContainer

Pages under a row of tabs. Template: `base\tabcontainer.xml`. Every child window is a page: one
shows at a time, below the row, and the container hides the others and sizes them to the area
under the tabs. Tabs run from left to right in the order of the children, each as wide as its text
and `TabPadding` on both sides. A tab shows its page's name, or the title a `<TabTitle>` gives it.
`base\tabpage.xml` is a page with no look of its own.

| Property | Value | Meaning |
| --- | --- | --- |
| `Selected` | whole number | The tab shown at start, from 0. The template shows the first |
| `TabTitle` | text, with a `page` attribute | The text on the tab of the page of that name, in place of the name. One per page |
| `TabDisabled` | a `page` attribute, and optionally `true` or `false` as text | Disables the tab of the page of that name. One per page |
| `Font` | font name | The font of the tabs |
| `HeaderHeight` | number | Height of the row of tabs. The template sets `28` |
| `TabPadding` | number | Space on each side of a tab's text. The template sets `12` |
| `PagePadding` | number | Space between the edges of the page area and a page. The template sets `1`, so the material skin's outline shows round a page |
| `SelectedTextColor` | colour | The text of the selected tab; the scheme's `selectedTabText` by default, and `Forecolor` for the others |

The page area is drawn with a `Panel`'s `<FrameImagery>`. The tabs are drawn from
`<TabImagery imageset="...">`, each child with an `Image` attribute: `<Normal>` under every tab,
`<Selected>` in its place under the selected one, `<Hovered>` and `<Pushed>` over the tab under the
cursor and the one held down, and `<Indicator>` along the bottom of the selected tab, at the
image's own height. Any of them may be left out. The material skin has a state layer under the
cursor and a primary line under the selected tab; the classic skin draws tabs as buttons, the
selected one pushed.

The row eases from one look to the next as a button does: the state layer fades in and out, the
selected tab's background and text colour cross-fade, and the indicator slides to the new tab. The
scheme's `<Transitions>` sets how long that takes; `transition` and `easing` attributes on
`<TabImagery>` override it, and `0` switches at once.

A click on a tab selects it; a press that ends on another tab selects nothing. With the keyboard
focus on the container (a press on a tab gives it), Left and Right select the tab before or after,
and Home and End the first and the last. Ctrl+Tab and Ctrl+Shift+Tab select the next and the
previous tab, going round from the last to the first, wherever in the container the focus is. A
Ctrl+Tab that no tab container uses moves the focus as Tab does. When the page that had the focus
is hidden, the container takes the focus.

A disabled tab (`<TabDisabled>`, or `setTabDisabled` from a script) has faded text and no state
layer, and clicks and keys pass over it. Its page stays as it was, and code can still select it.

| Event | Raised when |
| --- | --- |
| `On_TabChanged` | The user selected another tab. `selected` from a script or `setSelected` from code raises nothing |

The container places its pages itself, so `Layout` on it is ignored; a page can have a layout of its
own.

```xml
<root>
	<Children>
		<TabContainer name="Options" file="base\tabcontainer.xml">
			<Properties>
				<Area>16 16 320 200</Area>
				<TabTitle page="Audio">Sound</TabTitle>
			</Properties>
			<Events>
				<On_TabChanged>print(to_tabcontainer(this).selectedPage.name)</On_TabChanged>
			</Events>
			<Children>
				<Panel name="General" file="base\tabpage.xml" />
				<Panel name="Audio" file="base\tabpage.xml" />
			</Children>
		</TabContainer>
	</Children>
</root>
```

## Progress

The base of the two progress bars: a `Label` that also holds a value. On its own it draws only its
text, and there is no template for it.

| Property | Value | Meaning |
| --- | --- | --- |
| `Progress` | number | The value at start |

It raises no events of its own. The gallery layout has no plain `Progress`; the example below is
the smallest layout the source allows (a label needs a `Font` to draw at all).

```xml
<root>
	<Children>
		<Progress name="Loading">
			<Properties>
				<Area>16 16 200 16</Area>
				<Font>Default</Font>
				<Forecolor>1 1 1 1</Forecolor>
				<Progress>0.5</Progress>
				<Text>Loading</Text>
			</Properties>
		</Progress>
	</Children>
</root>
```

## ProgressBar

A bar that fills from the left as its value goes from 0 to 1, with the label text on top.
Template: `base\progressbar.xml`.

| Property | Value | Meaning |
| --- | --- | --- |
| `Progress` | number | The value at start. Values are kept between −1 and 1 |
| `Signed` | bool | The bar grows from the middle: to the right for positive values, to the left for negative ones |

The imagery section is `<Bar imageset="...">` with `<Left>`, `<Right>` and `<Background>`, each
with an `Image` attribute. Two parts are optional:

- `<Track Image="..." Gap="...">` is drawn behind the bar across the whole control. When the bar is
  a single distance field image (no `<Left>` or `<Right>`), `Gap` leaves that many units clear
  either side of the filled part.
- `<Stop Image="...">` marks where a bar that grows from the left ends. A `Signed` bar has none.

It raises no events. From script a `ProgressBar` arrives as a plain window: cast it with
`to_progress` to reach `progress`.

```xml
<root>
	<Children>
		<ProgressBar name="TestSigned" file="base\progressbar.xml">
			<Properties>
				<Area>16 16 298 16</Area>
				<Signed>true</Signed>
				<Progress>-0.5</Progress>
			</Properties>
			<Events>
				<On_Load>to_progress(this).text = "signed"</On_Load>
			</Events>
		</ProgressBar>
	</Children>
</root>
```

## ImageBar

A progress bar made of two images: a background, and a foreground cut off at the value's share of
the width. Template: `base\imagebar.xml`.

| Property | Value | Meaning |
| --- | --- | --- |
| `Progress` | number, 0–1 | The value at start |

The imagery section is `<Bar imageset="...">` with `<Background>` and `<Foreground>`, each with an
`Image` attribute.

It raises no events. As with `ProgressBar`, cast it with `to_progress` in script.

```xml
<root>
	<Children>
		<ImageBar name="TestImageBar" file="base\imagebar.xml">
			<Properties>
				<Area>16 16 298 12</Area>
				<Progress>0.5</Progress>
			</Properties>
		</ImageBar>
	</Children>
</root>
```

## ScrollPane

A window that shows a taller window through itself and moves it with a scroll bar. Template:
`base\scrollpane.xml`, which contains the bar as the child named `scrollbar`.

A scroll pane reads no properties of its own and raises no events of its own. What it scrolls is
set from script with `setTarget`, usually in `On_Load`; the pane scrolls vertically and passes the
mouse wheel on to its bar. It draws no frame, so the gallery puts a `Panel` behind it. The bar runs
the height of the pane and follows it when the pane is resized.

**Keys.** Up, Down, Page Up, Page Down, Home and End scroll the pane when a window inside it has
the keyboard focus and makes no use of the key: a page of buttons scrolls under the arrows, and an
edit box keeps Home and End for its caret. A pane of plain text has no such window; give the pane
`<TabStop>true</TabStop>` and it takes the focus and the keys itself. A pane whose target fits in
it takes none. `showRect(rect)` scrolls as little as it takes to bring a part of the target into
sight, the rectangle being in the target's own coordinates; the lists use it to follow their
selection.

**Touch.** A finger that drags up or down over the pane scrolls it, also when it went down on a
button or a label inside, and a flick leaves the content coasting to a stop. A slider, a scroll
bar and an edit box inside the pane keep the finger for themselves. The host sends the touches:
see [Touch](host-input.md#touch).

A target that is a [layout](xml-reference.md#layouts) column with `<Height>fit</Height>` grows
with its children, and the pane's scroll range follows it.

```xml
<root>
	<Children>
		<ScrollPane name="TestPane" file="base\scrollpane.xml">
			<Properties>
				<Area>16 16 184 80</Area>
			</Properties>
			<Children>
				<Label name="PaneText" file="base\label.xml">
					<Properties>
						<Area>0 0 163 240</Area>
						<Formatting>WordWrapLeftAligned</Formatting>
						<Forecolor>1 1 1 1</Forecolor>
						<Text>A scroll pane shows a window that is taller than itself and moves it with its scroll bar. This label is 240 units tall inside a pane of 80. Use the arrows, drag the thumb, click the track or turn the wheel.</Text>
					</Properties>
				</Label>
			</Children>
			<Events>
				<On_Load>this:setTarget(this:find("PaneText"))</On_Load>
			</Events>
		</ScrollPane>
	</Children>
</root>
```

## PropertyList

A column of rows that shows the properties of another window and edits them: one row per
property, with its name on the left and its value on the right. A bool gets a checkbox, a
read-only property (`Type`) plain text, anything else a text box. A toggle applies at once; a
text box applies when Return is pressed or it loses focus. Text the property cannot take is
logged as a warning and replaced by the value the window kept, and so is a number outside the
range the property allows (`Transition` is 0 up to 60 seconds). A text box that loses focus with
its text unchanged sets nothing. There is no template for it: the
rows are built from `base\label.xml`, `base\checkbox.xml` and `base\editbox.xml`.

The properties are the XML properties of the window's type and the types it extends, in
alphabetical order, under the same names and in the same text forms (`Pos` is `x y`, `Backcolor`
is `r g b a`, `Width` is `fit`, `grow`, `120`, `50%` and so on; `Padding` takes four numbers or
one for all four sides). They are described once in
`src/guilib/src/properties.cpp` with [cpp-props-nonintrusive](https://github.com/bagobor/cpp-props-nonintrusive), through the
windows' existing getters and setters; a window of a type with none registered shows those of
`WindowBase`.

The text effects appear as their seven values, one row each, where the XML groups them into three
elements: `TextOutlineColor` and `TextOutlineWidth`, `TextGlowColor` and `TextGlowSize`,
`TextShadowColor`, `TextShadowOffset` (`x y`) and `TextShadowSoftness`. `ChildAlign` is written
as in XML (`hcenter | vcenter`), and `TabStop` is a bool. `Align`, `Stick` and `Area` have no
row.

Six rows have no XML element. `Modulate` (`r g b a`), `Opacity`, `Translate` (`x y`), `Scale`
(`x y`, or one number for both), `Pivot` (`x y`, as shares of the size) and `TransformInput`
change how the window and everything in it draws, and nothing else: the area stays, no layout
runs, and input follows the layout rectangle unless `TransformInput` is set. They are set from
code (`WindowBase::setTranslate` and the rest) or from script (`wnd.translate`) and are what an
animation moves, scales and fades a window with: see [Render-only properties](animation.md#render-only-properties).

| Property | Value | Meaning |
| --- | --- | --- |
| `LabelWidth` | number, 0 or more | Width of the name column. Initially 110 |

What it shows is set from script with `setTarget`. It reads the values again after each edit and
when the target moves or is resized; call `refresh` after changing the target some other way.
A text box that is being typed in keeps its text. The list does not own its target: when the
target is destroyed its rows go at once. Changing the target from a script that an edit runs is
safe. It is a [layout](xml-reference.md#layouts) column with
`<Height>fit</Height>`, so it grows with its rows and is usually the target of a `ScrollPane`.

```xml
<root>
	<Children>
		<Label name="Subject" file="base\label.xml">
			<Properties>
				<Area>300 10 100 20</Area>
				<Text>Inspect me</Text>
			</Properties>
		</Label>
		<PropertyList name="Inspector">
			<Properties>
				<Area>0 0 260 1</Area>
				<LabelWidth>70</LabelWidth>
			</Properties>
			<Events>
				<On_Load>this:setTarget(gui:find("Subject"))</On_Load>
			</Events>
		</PropertyList>
	</Children>
</root>
```

## BaseList

A container that arranges its children in rows of one or more columns and sets its own size to
fit them. `ListBox` and `CategorizedList` build on it. There is no template for it. Because it
places its own items, `Layout` on a list is ignored with a warning; inside a parent's
[layout](xml-reference.md#layouts) it is an ordinary child, and the layout follows when the list
resizes itself.

| Property | Value | Meaning |
| --- | --- | --- |
| `Columns` | whole number, 1 or more | Children per row. Initially 1 |
| `ColumnWidth` | number | Distance from one column to the next. Initially 100 |
| `Borders` | `left top right bottom` | Space kept free inside the edges |
| `HasFrame` | bool | Draws the panel frame given by `<FrameImagery>` (see [`Panel`](#panel)). Initially `false` |

It raises no events of its own. The list is laid out again whenever a child is added or removed;
its height in `Area` is only a starting value.

The gallery layout has no plain `BaseList`; this example follows the source:

```xml
<root>
	<Children>
		<BaseList name="Grid">
			<Properties>
				<Area>16 16 240 1</Area>
				<Columns>2</Columns>
				<ColumnWidth>120</ColumnWidth>
				<Borders>4 3 4 3</Borders>
			</Properties>
			<Children>
				<Label name="A" file="base\label.xml">
					<Properties>
						<Size>120 16</Size>
						<Forecolor>1 1 1 1</Forecolor>
						<Text>first</Text>
					</Properties>
				</Label>
				<Label name="B" file="base\label.xml">
					<Properties>
						<Size>120 16</Size>
						<Forecolor>1 1 1 1</Forecolor>
						<Text>second</Text>
					</Properties>
				</Label>
				<Label name="C" file="base\label.xml">
					<Properties>
						<Size>120 16</Size>
						<Forecolor>1 1 1 1</Forecolor>
						<Text>third</Text>
					</Properties>
				</Label>
			</Children>
		</BaseList>
	</Children>
</root>
```

## ListBox

A list of text rows; the row under the cursor is highlighted, and so is the one the keys move to.
Template: `base\listbox.xml`, which turns the frame on, makes the list a tab stop and keeps the
rows inside it with `<Borders>8 6 8 6</Borders>`, clear of the frame's rounded corners.

It reads the `BaseList` properties and:

| Property | Value | Meaning |
| --- | --- | --- |
| `Font` | font | The font of the rows |
| `SelectImagery` | attributes `imageset` and `Image` | The image drawn behind the highlighted row. Both attributes sit on the element itself: `<SelectImagery imageset="skin" Image="TextSelectionBrush" />` |

Rows are added from script with `addItem(text)`; each row is a `Label`.

| Event | Raised when |
| --- | --- |
| `On_Clicked` | A mouse button is released over the list, or Return or Space is released with a row selected. `getSelectedItem()` returns the highlighted row, or `nil` |

**Keys.** With the keyboard focus (a click on the list gives it): Up and Down move the highlight
and stop at either end, Home and End go to the first and last row, Return and Space click the
highlighted row. Page Up and Page Down move by what the scroll pane around the list shows, and to
either end in a list shown whole. In a list of several columns Left and Right go along the row. A
list in a scroll pane keeps the highlighted row in sight. A focused list keeps its highlight when
the cursor leaves it; one without the focus drops it, as before. In script `selectedIndex` reads
and sets the highlighted row, from 0, with -1 for none, and `itemCount` counts the rows.

```xml
<root>
	<Children>
		<ListBox name="TestList" file="base\listbox.xml">
			<Properties>
				<Area>16 16 140 1</Area>
			</Properties>
			<Events>
				<On_Load>
					for _, name in ipairs({ "Apple", "Banana", "Cherry" }) do
						this:addItem(name)
					end
				</On_Load>
				<On_Clicked>
					local item = this:getSelectedItem()
					if item ~= nil then
						gui:find("ListStatus").text = "picked " .. item.text
					end
				</On_Clicked>
			</Events>
		</ListBox>
		<Label name="ListStatus" file="base\label.xml">
			<Properties>
				<Area>170 16 140 16</Area>
				<Formatting>LeftAligned</Formatting>
				<Forecolor>1 1 1 1</Forecolor>
				<Text>nothing picked</Text>
			</Properties>
		</Label>
	</Children>
</root>
```

## CategorizedList

A list of named categories, each of which folds and unfolds when its heading is clicked.
Template: `base\categorizedlist.xml`.

It reads the `BaseList` properties and:

| Property | Value | Meaning |
| --- | --- | --- |
| `Font` | font | The font of the category headings |
| `Indent` | number | How far the items of a category are moved to the right. The template sets `16` |

The imagery section is `<Folding imageset="...">` with `<Folded>` and `<Unfolded>`, each with an
`Image` attribute: the mark drawn beside a heading.

It raises no events of its own. Categories and their items are added from script; an item is any
window, created with `gui:createWindow`. A new category starts folded.

**Keys.** The template makes the list a tab stop. With the focus, Up and Down go from heading to
heading, Home and End to the first and last, Right unfolds the current category and Left folds it,
Return and Space do whichever applies. A click on a heading makes it the current one. In script
`currentCategory` reads and sets it, from 0, with -1 for none.

```xml
<root>
	<Children>
		<CategorizedList name="TestCatList" file="base\categorizedlist.xml">
			<Properties>
				<Area>16 16 140 1</Area>
				<Forecolor>1 1 1 1</Forecolor>
			</Properties>
			<Events>
				<On_Load>
					local category = this:getCategoryByIndex(this:addCategory("Fruit"))
					for _, name in ipairs({ "Apple", "Banana" }) do
						local item = gui:createWindow(this, "Fruit." .. name, "Label")
						item.font = "Default"
						item.formatting = Font.LeftAligned
						item.forecolor = Color(1, 1, 1, 1)
						item.area = Rect(0, 0, 120, 16)
						item.text = name
						category:add(item)
					end
					category:expand()
				</On_Load>
			</Events>
		</CategorizedList>
	</Children>
</root>
```

## VirtualList

A list of many rich rows that keeps windows only for the rows in sight. Use it for a
shop, an inventory or a friends list: 10 000 goods cost what the five or six rows in the pane do.
Template: `base\virtuallist.xml`, which makes the list a tab stop and draws `ListSelection`
under the selected row.

The list holds no item data. You tell it how many items there are, and it asks you to fill a row
window whenever that window starts showing an item: through `On_BindItem` in script, or a C++
`setBinder(function<void(WindowBase& row, int index)>)`. As the list scrolls, it hands the
windows that leave the view to the items that come in, and fills only those. Every row window is
made from one layout file, `ItemTemplate`, holding a single window (not a `<root>`).

Put it in a `ScrollPane` as the pane's target. The list makes itself as tall as all of its rows,
and the pane scrolls it. Window coordinates are floats: past 2^24 units of list height (about
200 000 rows of 84) rows land a unit or more off their place, so keep a list shorter than that.

The list fills the rows that came into sight before the window tree is drawn, when it scrolls or
resizes, and when you call `refresh()`. Your binder and `On_BindItem` may change the list (its
count, its template) or other windows: a fill under way then stops, and the next one starts again
from what the list is now.

| Property | Value | Meaning |
| --- | --- | --- |
| `ItemTemplate` | file | The layout each row window is made from |
| `ItemCount` | number | How many items there are. Default `0` |
| `ItemHeight` | number | The height of a row. `0` (the default) takes the template's height |
| `Columns` | number | Items per row: more than 1 lays them out as a grid. Default `1` |
| `ColumnWidth` | number | The width of a grid cell. `0` takes the template's width |
| `Borders` | rect | Space left free inside the list, as in `BaseList` |
| `HasFrame` | bool | Draws the `Panel` frame |
| `SelectImagery` | attributes `imageset` and `Image` | Drawn under the selected row |

In a one-column list each row is as wide as the list less its borders. A row window that has a
background of its own hides the selection image. The list sets `State::Checked` on the selected
row's window, so a style or the binder can mark it.

| Event | Raised when | `eventArgs` |
| --- | --- | --- |
| `On_BindItem` | A row window starts showing an item, or `refresh()` or `refreshItem()` asks again | `ItemEventArgs`: `index` (from 0) and `item`, the row window |
| `On_SelectionChanged` | The selection moves | `index`, -1 for none; `item`, the row or `nil` |
| `On_ItemClicked` | A press and release on the selected item, or Return or Space with one selected | `index` and `item` |
| `On_Clicked` | With `On_ItemClicked`, as a `ListBox` raises it | `MouseEventArgs` |

A control inside a row takes its own input: a Buy button clicks without selecting the row, and
`getItemIndex(window)` tells its handler which item it belongs to. A press anywhere else in a row
selects its item. To click the item, release the same mouse button on that item inside the view.
When a row hides or starts showing a different item, its controls release pointer capture
and any keyboard focus in the row returns to the list.

**Keys.** The same as a `ListBox`: Up and Down, Home and End, Page Up and Page Down move the
selection and scroll it into sight, Left and Right go along a grid's row, Return and Space click
the selected item. The focus mark goes round the selected row.

In script: `itemTemplate`, `itemCount`, `itemHeight`, `columns`, `columnwidth` and
`selectedIndex` read and write; `firstShown` and `shownCount` read the items in sight;
`refresh()` fills every row in sight again after your data changed, `refreshItem(i)` one row;
`scrollToItem(i)`, `getItemIndex(window)` and `getItemWindow(i)` (`nil` out of sight). Cast with
`to_virtuallist`.

```xml
<root>
	<Children>
		<ScrollPane name="Pane" file="base\scrollpane.xml">
			<Properties>
				<Area>16 16 380 320</Area>
			</Properties>
			<Children>
				<VirtualList name="Goods" file="base\virtuallist.xml">
					<Properties>
						<Area>0 0 362 1</Area>
						<ItemTemplate>guitest\shop_item.xml</ItemTemplate>
						<ItemCount>10000</ItemCount>
					</Properties>
					<Events>
						<On_BindItem>
							to_label(eventArgs.item:find("Name")).text = "Good #" .. eventArgs.index
						</On_BindItem>
					</Events>
				</VirtualList>
			</Children>
			<Events>
				<On_Load>to_scrollpane(this):setTarget(this:find("Goods"))</On_Load>
			</Events>
		</ScrollPane>
	</Children>
</root>
```

`guitest --layout guitest/shop_demo.xml` shows a shop of 10 000 goods filled from a Lua table:
each row tints its icon's slot and its name with the good's rarity, shows icons for its main
damage type and skill tree, and its price in gold, silver and copper coins.
`guitest/shop_demo.script` drives it. The placeholder icons come from
`tools/make_shop_icons.py`. `list_memory_bench` (built with the tests) measures the
heap, windows and time of a long list made each way.

## Combobox

An edit box with a button that drops a list down; picking a row copies its text into the box.
Template: `base\combobox.xml`, which is read-only and contains the two children the type needs:
`_Btn` (an `ImageButton`) and `_List` (a `ListBox`).

It reads the [`Editbox`](#editbox) properties and nothing more, and raises no events of its own.
Its `<FrameImagery>` takes the edit box's optional `<Focused>` image too.
Rows are added from script with `AddItem(text)`; note the capital `A`.

**Keys.** Down or Up opens the list on the row the box shows; a read-only box, as the template
makes it, opens on Space too. While the list is open the arrows, Page Up, Page Down, Home and End
move in it, Return takes the highlighted row and closes the list, and Escape closes it and takes
nothing. The box keeps the focus throughout, and with the list closed its other keys are the edit
box's. In script `showList()` and `hideList()` open and close the list and `listShown` tells
which it is.

The template's `On_Load` handler assigns the box its own area again. A layout that gives the box
an `On_Load` handler of its own replaces that one, so the gallery repeats the two lines:

```xml
<root>
	<Children>
		<Combobox name="TestCombo" file="base\combobox.xml">
			<Properties>
				<Area>16 16 224 24</Area>
				<Text>pick a colour</Text>
			</Properties>
			<Events>
				<On_Load>
					local area = this.area
					this.area = area
					for _, colour in ipairs({ "Red", "Green", "Blue", "Yellow" }) do
						this:AddItem(colour)
					end
				</On_Load>
			</Events>
		</Combobox>
	</Children>
</root>
```

## MarkupBase

Text with inline markup: colours, images, list items. It word-wraps to the width of the window
and sets its own height to fit. Template: `base\markupbase.xml`.

It reads the `Label` properties and:

| Property | Value | Meaning |
| --- | --- | --- |
| `Text` | text with [markup tags](#markup-tags) | The text to lay out |
| `Margin` | `left top right bottom` | Space kept free inside the edges. Initially `4 4 4 4` |
| `TextSpacing` | number | Line spacing as a factor of the line height. Initially 1.2 |
| `ListSpacing` | number | The spacing used for `[*]` list items. Initially 2 |
| `MinWidth` | number | Below this inner width the text is not laid out. Initially 40 |

It raises no events of its own; links and tooltip spans are drawn but only
[`MarkupText`](#markuptext) reacts to them.

```xml
<root>
	<Children>
		<MarkupBase name="Notice" file="base\markupbase.xml">
			<Properties>
				<Area>16 16 280 60</Area>
				<Margin>6 0 6 0</Margin>
				<Formatting>LeftAligned</Formatting>
				<Forecolor>1 1 1 1</Forecolor>
				<Text>Plain words, [color=FFC02020]red[/color] words and an image [img=skin,PlusNormal][/img] in the line.</Text>
			</Properties>
		</MarkupBase>
	</Children>
</root>
```

The gallery layout has no `MarkupBase` of its own; the example uses the same text and properties
as its `MarkupText`.

## MarkupText

A `MarkupBase` that reacts to the mouse: links can be clicked and tooltip spans report when the
cursor rests on them. Template: `base\markuptext.xml`. It reads the same properties as
`MarkupBase`.

| Event | Raised when |
| --- | --- |
| `On_MarkupMouseButton` | A mouse button is pressed or released over a `[url]` span. The arguments are a `MarkupEventArgs`: `type` and `id` come from the tag, `mbutton` and `mstate` from the mouse |
| `On_MarkupTooltipShow` | The cursor has rested on a `[tt]` span; `id` is the number in the tag |
| `On_MarkupTooltipHide` | The cursor has left the span |

```xml
<root>
	<Children>
		<MarkupText name="TestMarkup" file="base\markuptext.xml">
			<Properties>
				<Area>16 16 280 80</Area>
				<Margin>6 0 6 0</Margin>
				<Formatting>LeftAligned</Formatting>
				<Forecolor>1 1 1 1</Forecolor>
				<Text>A [url=link,1][color=FF2040C0]first link[/color][/url] and a [url=link,2][color=FF2040C0]second link[/color][/url] to click.</Text>
			</Properties>
			<Events>
				<On_MarkupMouseButton>
					local args = to_markupargs(eventArgs)
					args.handled = true
					if args.mstate == EventArgs.Up then
						gui:find("MarkupStatus").text = "clicked " .. args.type .. " " .. tostring(args.id)
					end
				</On_MarkupMouseButton>
			</Events>
		</MarkupText>
		<Label name="MarkupStatus" file="base\label.xml">
			<Properties>
				<Area>16 100 280 16</Area>
				<Formatting>LeftAligned</Formatting>
				<Forecolor>1 1 1 1</Forecolor>
				<Text>no link clicked</Text>
			</Properties>
		</Label>
	</Children>
</root>
```

The handler sets `handled` on the press as well as on the release. Inside a `FrameWindow` an
unhandled press would start a drag of the window, and the release would never reach the link.

### Markup tags

Tags are written in square brackets, BBCode style: `[tag]`, `[tag=parameter]`, `[/tag]`.

| Tag | Effect |
| --- | --- |
| `[color=RRGGBB]…[/color]` | Text colour, as hexadecimal digits. Eight digits (`AARRGGBB`) are accepted, but the alpha is ignored: the colour is always opaque |
| `[img=imageset,image][/img]` | An image from an imageset, placed in the line |
| `[url=type,id]…[/url]` | A link. `type` is any word and `id` a number; both arrive in `On_MarkupMouseButton`. The text of a link under the cursor is drawn in its inverse colour |
| `[tt=id]…[/tt]` | A span with a tooltip. `id` is a number that arrives in `On_MarkupTooltipShow` |
| `[*]` | Starts a list item on a new line, spaced by `ListSpacing` |
| `[b]…[/b]`, `[i]…[/i]` | Bold and italic text, and both when nested. The faces come from the [font file](#how-values-are-written), which names their files or leaves the font to make them |

A line break in the text starts a new paragraph. Tags may be nested, as in the link above, whose
colour comes from a `[color]` tag inside the `[url]` tag. A tag the parser does not know has no
effect.

Lines break at spaces. A word wider than the whole line is cut between characters (never inside
an accented letter or an emoji sequence) and goes on in the next line.

This is the text the gallery sets from `test.lua`:

```lua
this.text = "Markup text mixes styles in one block: "
	.. "[color=FFC02020]red[/color], [color=FF207020]green[/color] and [color=FF2040C0]blue[/color] words, "
	.. "[b]bold[/b] and [i]italic[/i] spans, an image [img=skin,PlusNormal][/img] in the line, "
	.. "a [url=link,1][color=FF2040C0]first link[/color][/url] and a [url=link,2][color=FF2040C0]second link[/color][/url] to click, "
	.. "and a [tt=1][color=FF806000]word with a tooltip[/color][/tt]."
	.. "[*]a list item"
	.. "[*]another list item"
```

## Tooltip

The system owns one tooltip window, `gui.tooltip`. It cannot be created in a layout. It is an
empty window that draws nothing: a script loads content into it and places it.

A window opts in with the common property `<Tooltip>true</Tooltip>`. When the cursor has rested
on it for `gui.tooltipdelay` seconds (2 at start) the system raises `On_TooltipShow` on that
window and shows the tooltip window; when the cursor leaves, or a button or the wheel is used, it
raises `On_TooltipHide` and hides it. A `gui.tooltiplifetime` above 1 hides the tooltip after that
many seconds.

The gallery loads `guitest\tooltip.xml` (a `Panel` with a `Label`) into the tooltip once, and
fills it in `On_TooltipShow`. This layout does the same in a few lines:

```xml
<root>
	<Children>
		<Button name="TestButton" file="base\button.xml">
			<Properties>
				<Area>16 16 110 24</Area>
				<Text>Button</Text>
				<Tooltip>true</Tooltip>
			</Properties>
			<Events>
				<On_TooltipShow>
					local text = "A tooltip for the button"
					local width = #text * 6 + 16
					local pos = gui.cursor.position
					local tooltip = gui.tooltip
					local panel = tooltip:find("TooltipPanel")
					local caption = panel:find("TooltipText")
					caption.text = text
					caption.area = Rect(6, 3, width - 6, 19)
					panel.area = Rect(0, 0, width, 22)
					tooltip.area = Rect(pos.x + 14, pos.y + 18, pos.x + 14 + width, pos.y + 40)
				</On_TooltipShow>
			</Events>
		</Button>
	</Children>
	<Events>
		<On_Load>
			gui.tooltipdelay = 0.5
			gui:loadWindow(gui.tooltip, "guitest/tooltip.xml")
		</On_Load>
	</Events>
</root>
```

## Menu

The system owns one context menu, `gui.menu`. It cannot be created in a layout: `Menu` is not a
type the loader knows. The system configures it from `base\menu.xml` and runs `base\menu.lua`,
which defines the `ContextMenu` helper.

`base\menu.xml` is the place to change how the menu looks. It reads the [`Panel`](#panel) frame
imagery and:

| Property | Value | Meaning |
| --- | --- | --- |
| `Font` | font | The font of the items |
| `ItemHeight` | number | Height of one item. Initially 16 |
| `Margin` | number | Space around each item. Initially 1 |
| `MinWidth`, `MaxWidth` | number | Limits of the menu's width. Initially 48 and 512 |
| `RightPadding` | number | Space added after the widest item. Initially 0; the template sets 8 |
| `SelectImagery` | attributes `imageset` and `Image` | The image drawn behind the item under the cursor, across the whole row |

| Event | Raised when |
| --- | --- |
| `On_MenuClicked` | A mouse button is pressed or released over an item, or Return or Space is with an item selected: the keys come as the left button. The arguments are a `MenuEventArgs`; `id` is the index of the item |

A menu has no items of its own. A script fills it and shows it at the cursor, and installs the
handler that reacts to a choice. A click anywhere outside the menu hides it.

**Keys.** While the menu is shown it gets these keys before the focused window: Up and Down go
round the items, Home and End to the first and last, Return and Space choose the selected item as
a click does, Escape hides the menu. Other keys go where they went. In script `selected` is the
index of the item the cursor or the arrows are on, -1 for none, and `itemCount` counts the items.

**Scrolling.** A menu grows to fit its items. A script that gives it a shorter `area` gets a
menu that shows as many whole items as fit and scrolls through the rest: the wheel moves three
items a turn (only the sign of the delta counts), and the arrows, Home and End scroll to the item
they select. A small arrow at the top or bottom right marks a side with more items;
a click on it scrolls three items that way. `rowHeight`
is one item's height, to size the area in whole items; `scroll` is the first item shown, and
`visibleRows` counts the items shown. Set the area after adding the items: each item added
makes the menu one row taller again.

```xml
<root>
	<Children>
		<Label name="MenuStatus" file="base\label.xml">
			<Properties>
				<Area>16 16 400 18</Area>
				<Formatting>LeftAligned</Formatting>
				<Forecolor>1 0.9 0.5 1</Forecolor>
				<IgnoreInputEvents>true</IgnoreInputEvents>
				<Text>Right-click the background for a menu</Text>
			</Properties>
		</Label>
	</Children>
	<Events>
		<On_MouseButton>
			local args = to_mouseargs(eventArgs)
			if args.mbutton == EventArgs.Right and args.mstate == EventArgs.Up then
				ContextMenu.show({ "First item", "Second item", "Third item" })
				gui.menu:addScriptEventHandler("On_MenuClicked", "MenuDemo_onMenu()")
				args.handled = true
			end
		</On_MouseButton>
		<On_Load>
			function MenuDemo_onMenu()
				local args = to_menuargs(eventArgs)
				if args.mstate == EventArgs.Up then
					local item = gui.menu:getItem(args.id)
					local text = item ~= nil and item.text or tostring(args.id)
					gui:find("MenuStatus").text = "Context menu: chose \"" .. text .. "\""
					gui.menu:hide()
				end
				args.handled = true
			end
		</On_Load>
	</Events>
</root>
```

`ContextMenu.show(items)` takes a list of strings, or of tables `{ text = "...", icon = image }`.
The gallery keeps the handler in `test.lua` (`Gallery.onMenu`); here it is defined in `On_Load`
only to keep the example in one file.
