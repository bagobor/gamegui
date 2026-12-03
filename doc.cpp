XML files structure:	

	<root> - system 'root' window
		Create automaticly on system state
	 	This winwdow is 'parent' for all other windows.

	<base_window> - base window (widget) base class for all other widgets/windows. Have no any visual.
		Parameters:
			Visible - true/false/0/1 - determite window visibility (and all child windows) (type: Bool)
			Align - flags lis with delemeters ", |"
				[l|L]eft 	- 
				[t|T]op  	-
				[r|R]ight 	-
				[b|B]ottom 	-
				[h|H]center -
				[v|V]center -
			Stick - flags lis with delemeters ", |"
				[l|L]eft 	- 
				[t|T]op  	-
				[r|R]ight 	-
				[b|B]ottom 	-
				[h|H]center -
				[v|V]center -
			StickRect - region x y w h
			Area - window size and position (x y w h) "%f %f %f %f" (type: Rect)
				x,y - top-left angle position
				w,h - widht and height
			Backcolor - window backgourd color rgba "%f %f %f %f" (type: Color)
			Forecolor - window fore (base or content) rgba "%f %f %f %f" (type: Color)
			TabStop - true/false/0/1  (type: Bool)
			Draggable - true/false/0/1  (type: Bool)
			AcceptDrop - 
			AlwaysOnTop
			Tooltip -  true/false/0/1 is tooltip enabled (type: Bool)
			Size - "%f %f" w h window size 
			Pos - "%f %f" x y windows position
			IgnoreInputEvents - true/false/0/1  (type: Bool)

		Events - Script Event Handlers, 
			- event params are passed as 'eventArgs' variable with fields:
				- string name - event name 
				- bool handled - 'true' if event already was handled by other window/control

			Base windows script events:
			- On_Draw - on window render. 
			- On_Load - called just after window fully created
			- On_MouseEnter
			- On_MouseLeave
			- On_MouseMove
			- On_MouseWheel
			- On_MouseButton
			- On_Char
			- On_KeyboardButton
			- On_CaptureGained
			- On_CaptureLost
			- On_SuspendLayout
			- On_ResumeLayout
			- On_FocusGained
			- On_FocusLost
			- On_Sized
			- On_Moved
			- On_Tick - called on each gui update. disabled by default. controlled by 'startTick' and 'stopTick' functions.
			- On_TooltipShow
			- On_TooltipHide

		Children - child widgets

	<Label> - displays text
		Parameters:
			- Font 			- font name
			- Spacing		- float (needs checking, may not work correctly)
			- Centred		- true/false/0/1 (ref: Bool)
			- Text 			- text to display
			- Formatting 	- text formatting options (ref: TextFormatting)
				- RightAligned
				- Centred
				- Justified
				- WordWrapLeftAligned
				- WordWrapRightAligned
				- WordWrapCentred
				- WordWrapJustified
				- LeftAligned;

	ImageBox - displays a static image
		Parameters:
			- Imageset			- imageset name
			- Image 			- sprite name in the imageset
			- VertFormatting	- vertical display mode [T|t]ile or [S|s]tretch (ref: ImageOps)
			- HorzFormatting	- horizontal display mode [T|t]ile or [S|s]tretch (ref: ImageOps)

	Button - button with text; stretches correctly; extends Label. Made of 3 sprites (left, middle, right) and text.
		Parameters:
			- FrameImagery 
				- Imageset attribute - imageset to load the button sprites from.
				<Hovered|Pushed|Normal> - button state 
					<Background|Left|Right Image="image name in the imageset"/>

	<Panel> - panel with a background and a frame; resizes correctly.
		<Parameters>:
			- <FrameImagery Imageset="imageset to load the panel sprites from">
				<Background|Top|TopLeft|TopRight|Left|Right|Bottom|BottomLeft|BottomRight Image="image name in the imageset"/>


	<FrameWindow> - window derived from Panel; resizable; has a background, a frame and a caption.
		<Parameters>:
			- Title 		- window caption text
			- Formatting 	- caption text formatting options (ref: TextFormatting ref: Label )
			- CaptionColor 	- caption text color rgba "%f %f %f %f" (ref: Color)
			- Movable		- whether the window can be dragged with the mouse true/false/0/1 (ref: Bool)
			- ClampToScreen - keeps the window inside the screen when moved true/false/0/1 (ref: Bool)
			- <Caption Imageset="imageset to load the caption sprites from"
				- <Background|Left|Right Image="window caption sprite name"

	<ImageButton - fixed-size button with a whole image per state; derived from Button 
		<Parameters>:
			- <StateImagery Imageset="imageset to load the sprites from"
				<Hovered|Pushed|Normal Image="button state sprite name"
	
	
	
	m_factory->RegisterCreator<Progress>();
	m_factory->RegisterCreator<ProgressBar>();
	m_factory->RegisterCreator<Combobox>();
	m_factory->RegisterCreator<CategorizedList>();
	m_factory->RegisterCreator<ScrollPane>();
	m_factory->RegisterCreator<BaseList>();
	m_factory->RegisterCreator<ListBox>();	
	m_factory->RegisterCreator<ImageBar>();
	m_factory->RegisterCreator<Thumb>();
	m_factory->RegisterCreator<ScrollThumb>();
	m_factory->RegisterCreator<Slider>();
	m_factory->RegisterCreator<ScrollBar>();
	m_factory->RegisterCreator<Checkbox>();
	m_factory->RegisterCreator<Editbox>();
	m_factory->RegisterCreator<KeyBinder>();
	m_factory->RegisterCreator<MarkupBase>();
	m_factory->RegisterCreator<MarkupText>();