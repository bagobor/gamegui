gamegui
=======


Game GUI library.

With Luau scripting support (heavy inspired by World Of Warcraft UI)


Scripting
=======

Widgets are scripted in [Luau](https://github.com/luau-lang/luau); the C++ classes are exposed with
[LuaBridge3](https://github.com/kunitoki/LuaBridge3). Scripts are compiled to bytecode on first use and
the bytecode is cached, so an event handler is parsed once. Event handlers see the globals `this`
(the window, as its real class), `eventArgs`, `gui`, `render` and `log`, and may keep their own fields
on a window (`this.counter = 1`). The binding code is in `src/guilib/src/systemscript.cpp`.

Luau is close to Lua 5.1 but not identical: there is no `loadstring`, `io` or `os.execute`.


Building
=======

`guilib` (the widget library), the OpenGL renderer (`guiplatform`) and the `guitest` sample build on
Windows, macOS and Linux and need a C++17 compiler. The renderer uses the OpenGL 3.3 core profile.
On Linux, install the OpenGL and windowing headers first (on Debian or Ubuntu: `libgl-dev libegl-dev
xorg-dev libwayland-dev libxkbcommon-dev wayland-protocols`).

The build is CMake (3.24 or newer). It downloads zlib, libpng, FreeType, glm, Luau, LuaBridge3 and, for
the sample, GLFW and efsw at configure time. CI runs it on all three platforms:

		cmake -S . -B build/cmake
		cmake --build build/cmake --config Release
		ctest --test-dir build/cmake -C Release --output-on-failure

The test (`tests/script_test.cpp`) loads the sample layout and its scripts without a window or a GPU and
checks what scripts see of the library.

The `guitest` sample opens a window and shows the layout in `bin/data/guitest`. It looks for the data in
`data`, then `bin/data`, then the source tree it was built from, so it runs from any directory:

		build/cmake/guitest

Options: `--data <dir>` picks the data directory, `--size <width> <height>` the window size,
`--frames <n>` exits after `n` frames (with exit code 1 if the GUI logged an error) and
`--screenshot <file.png>` saves the last frame. F5 reloads the layout.

The layout is a gallery of every control the library registers: labels, buttons, check boxes, edit
boxes, a key binder, a combo box, a slider, progress bars, a scroll bar, a scroll pane, image boxes,
a list box, a categorized list and markup text in three frame windows, plus a tooltip and a context
menu (right-click the background).

`--script <file>` replays input from a text file and exits when it ends, with exit code 1 if a line
failed or the GUI logged an error. `bin/data/guitest/controls.script` drives every control of the
gallery and checks the result:

		build/cmake/guitest --script guitest/controls.script

A script line is one of `frames <n>`, `move|click|rclick <x y | Window.Path [dx dy]>`,
`down|up [left|right|middle]`, `wheel <n>`, `key <name>`, `text <characters>`, `lua <chunk>`
(a failed chunk fails the line), `shot <file.png>` or a `#` comment.

Dependencies are downloaded by CMake at configure time, at the versions pinned in `CMakeLists.txt`.
Only the OpenGL core profile header the Windows renderer needs is kept in `external/GL`. For a Visual
Studio solution, let CMake generate one (`cmake -S . -B build/cmake -G "Visual Studio 17 2022"`).


License
=======

Licensed under either of the Apache License, Version 2.0 (`LICENSE-APACHE`) or the MIT license
(`LICENSE-MIT`), at your option. The headers in `external/GL` keep their own licences. The bundled
DejaVu fonts are covered by `bin/data/font/DejaVu-LICENSE.txt`.


XML files structure:
=======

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
			Area - windows size и position (x y w h) "%f %f %f %f" (type: Rect)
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