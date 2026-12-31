Lua interface:

type: Point
---------------------
constructor:
    () - 0,0
    (x,y) - x,y
properties:
    - x: number
    - y: number


type: Size
---------------------
###constructor:
    - ()
    - (width, height)
###properties:
    - width: number
    - height: number


type: Rect
---------------------
###properties:
    - position:Point
    - size : Size
    - wight : number
    - height : float

###functions:
    -getPosition : Point
    -getWidth : number
    -getHeight : number
    -getSize : Size
    -setWidth(number)
    -setHeight(number)
    -setSize(Size)
    -getIntersection
    -offset(Point) - moves the rectangle by the given offset
    -isPointInRect(Point) : bool - checks whether the point is inside the rectangle
    -scale
    -scale_u


type: Color
-----------------
###constructors:
    - ()
    - (r,g,b,a)
###properties:
    -r,g,b,a: number


type: System
----------------------
###properties:
    - root : BaseWindow
    - cursor
    - tooltip
    - menu
    - tooltipdelay : number
    - tooltiplifetime : number

###functions:
    - getRootWindow() - return root window. (parent control for all other controls/panels)
    - getRenderer() - return renderer object
    - getWindowManager() - return window manager object
    - getCursor() - return cursor object. cursor is special control object to display mouse pointer(s)
    - getwindowWithFocus()
    - createWindow
    - log
    - find(name) - find root child control with 'name' specified.
    - startDrag
    - freezeDrag
    - unfreezeDrag (todo: rename to 'resume')
    - isSysKeyPressed(key)
    - loadXml (filename)
    - loadWindow (parent, filename)
    - queryCaptureInput
    - animationStats() - { tracks, paused, writes, layoutWrites, list = { { window, property, forever }, ... } }
    - loadStyles(file [, layer]) : bool - layer: "app" when none is given
    - setVar(name, value) - value: text, as in the XML
    - explainStyle(window, property) - { origin = "base" | "own" | "styled" | "animated", value, entries = { { source, selector, value, won }, ... } }
    - resetStyles() - every window with styles


type: Cursor
-------------
###properties:
    - type - string
    - position - Point {x,y}


type: LogHelper - available through the global variable 'log'
----------------
###functions:
    - warn(string)
    - err(string)
    - msg(string)
    - crit(string)


type: RenderHelper
----------------------
###functions:
        - setGlassSettings(tint, blur, refraction)
        - setGlassReflection(strength)
        - drawImage
        - drawText


type: WindowManager
----------------------
###functions:
    - getImageset
    - getFont


type: Image
----------------------
###constants:
    ImageOps:
      - Stretch
      - Tile

###properties:
    - AdditiveBlend : bool - blending mode: modulate/additive

###functions:
    - GetName()
    - GetSize
    - setAdditiveBlend
    - getAdditiveBlend


type: Imageset
--------------------
###functions:
    - getImage
    - getName
    - getImageCount
    - getImageByIdx



type: BaseWindow derived from ScriptObjectBase
------------------------------------------------
###properties:
    - parent : BaseWindow
    - name : string
    - area : Rect
    - type : string - control type
    - visible : bool
    - enabled : bool
    - backcolor : color
    - forecolor : color
    - modulate : color - render-only: multiplies the colours of the window and what is in it
    - opacity : number - render-only: the alpha of modulate, 0 to 1
    - translate : Point - render-only: moves the drawing
    - scale : Point - render-only: scales the drawing about the pivot
    - pivot : Point - render-only: the point scale leaves in place, as a share of the size
    - transformInput : bool - the window takes the pointer where it draws
    - tag : number
    - alwaysOnTop : bool
    - draggable : bool
    - acceptDrop : bool


###functions:
    -getName : string
    -getType : string
    -setArea(Rect)
    -getArea : Rect
    -isCursorInside : bool
    -hitTest
    -setVisible(bool)
    -getVisible : bool
    -setEnabled(bool)
    -getEnabled : bool
    -setBackColor(color)
    -getBackColor : color
    -setForeColor(color)
    -getForeColor : color
    -setUserData(number)
    -getUserData : number
    -moveToFront()
    -bringToBack()
    -setAlwaysOnTop(bool)
    -getAlwaysOnTop : bool
    -enableTooltip(bool)
    -hasTooltip : bool
    -find(string) : BaseWindow
    -suspendLayout
    -resumeLayout
    -addChild(BaseWindow)
    -setInputFocus
    -resetInputFocus
    -hasInputFocus : bool
    -setIgnoreInputEvents
    -subscribe
    -unsubscribe
    -send
    -addScriptEventHandler
    -startTick
    -stopTick
    -transformToWndCoord
    -transformToRootCoord
    -animate{ Property = value, ..., duration, easing, delay, repeats, reverse, repeatDelay, speed, restore, whenHidden, name, onDone } : Animation
    -stopAnimations
    -setState(name, on) - name: "User1" to "User4"
    -hasState(name) : bool
    -addClass(name)
    -removeClass(name)
    -hasClass(name) : bool
    -setStyle{ Property = value, ..., state = "hovered pressed" }
    -resetStyles


type: Animation - returned by BaseWindow:animate
---------------------
###functions:
    -isRunning : bool
    -cancel
    -finish
    -restore


global cast functions: cast a BaseWindow to a specific control type; returns nil if the cast is not possible
-------------------
    - to_statictext
    - to_staticimage
    - to_checkbox
    - to_editbox
    - to_button
    - to_panel
    - to_framewindow
    - to_progress
    - to_thumb
    - to_slider
    - to_scrollbar
    - to_scrollpane
    - to_list
    - to_listbox
    - to_combobox
    - to_markup
    - to_tooltip
    - to_dragcontainer
    - to_menu
    - to_catlist

Color to number conversion and back:
    - color2hex
    - hex2color


<On_MouseKey>
    local mouseArgs = to_mouseargs(eventArgs);
    --mouseArgs.mbutton
    if mouseArgs.mstate == EventArgs.ButtonState.Down then
        -- show some window
    end
</On_MouseKey>

-- .def_readwrite("mbutton", &MouseEventArgs::mbutton)
-- .def_readwrite("mstate", &MouseEventArgs::mstate)
-- .def_readwrite("mouseX", &MouseEventArgs::mouseX)
-- .def_readwrite("mouseY", &MouseEventArgs::mouseY)
-- .def_readwrite("wheelDelta", &MouseEventArgs::wheelDelta)


type: StaticText
-------------------
###properties:
    - text : string
    - spacing : number
    - formatting

###functions:
    - setFont
    - setText
    - appendText
    - getText
    - setSpacing
    - getSpacing
    - setTextFormatting
    - getTextFormatting


type: ImageBox
---------------------
###properties:
    - imageset
    - image
    - vformat
    - hformat

###functions:
    - setImageset
    - getImageset
    - setImage
    - getImage
    - setVertFormat
    - getVertFormat
    - setHorzFormat
    - getHorzFormat


type: FrameWindow
---------------------
###properties:
    - caption : string
    - movable : bool
    - clamp : bool
    - formatting
    - captioncolor : color

###functions:
    - setFont
    - setCaption
    - getCaption
    - setMovable
    - getMovable
    - setClamp
    - getClamp
    - setCaptionFormatting
    - getCaptionFormatting
    - setCaptionColor
    - getCaptionColor


type: Editbox
---------------------
###properties:
    - text
    - password
    - numeric

###functions:
    - setText
    - getText
    - setPassword
    - getPassword
    - setNumeric
    - isNumeric
    - clearSelection
    - setSelection
    - setCaretPos
    - getMaxLength
    - setMaxLength


type: Combobox
---------------------
###functions:
 - AddItem


type: Checkbox
---------------------
###properties:
    - checked : bool
#functions:
    - isChecked
    - setChecked


type: Progress
---------------------
###properties:
    - progress : number


type: Thumb
---------------------
###properties:
    - progress
    - trackarea

###functions:
    - getProgress
    - setProgress
    - getTrackarea
    - setTrackarea


type: ScrollThumb ref:Thumb
---------------------


type: Button ref Label
---------------------
###properties:
    - name : string

type: Slider
---------------------
###properties:
    - scroll
    - document
    - step

###functions:
    - getScroll
    - setScroll
    - getDocumentSize
    - setDocumentSize
    - getStepSize
    - setStepSize

type: ScrollBar : Slider
-------------------------

type: ScrollPane
-------------------------
###functions:
    - setTarget

type: BaseList
-------------------------
###properties:
    - columnwidth
    - columns

###functions:
 - Clear
 - getColumns
 - setColumns
 - getColumnWidth
 - setColumnWidth

type: ListBox : BaseList
-------------------------
###functions:
- AddItem
- GetSelectedItem

type: CategorizedList : BaseList
-------------------------
###functions:
- AddCategory
- GetCategoryByIndex
- GetCategoryByName
- GetCategoryCount
- RemoveCategory


type: CategorizedList::Category
----------------------------------
###functions:
    - Rename
    - Add
    - Remove
    - GetWndByIndex
    - GetChildrenCount
    - Collapse
    - Expand
    - IsCollapsed

type: MarkupBase : Label
-------------------------

type: MarkupText : MarkupBase
-------------------------

type: MenuItem
-------------------------
###functions:
    - constructor()

###properties
    - text
    - icon
    - col
    - selcol


type: Menu : Panel
-------------------------
###properties:
     - fadein
     - fadeout

###functions:
    - getItemById
    - getItem
    - addItem
    - clear
    - show
    - hide
