# gamegui

[![CI](https://github.com/bagobor/gamegui/actions/workflows/ci.yml/badge.svg)](https://github.com/bagobor/gamegui/actions/workflows/ci.yml)
![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)
![OpenGL 3.3](https://img.shields.io/badge/OpenGL-3.3%20core-5586a4.svg)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20macOS%20%7C%20Linux-lightgrey.svg)
[![License: MIT OR Apache-2.0](https://img.shields.io/badge/license-MIT%20OR%20Apache--2.0-green.svg)](#license)

A retained-mode GUI library for games, written in C++17. Layouts are described in XML, behaviour is
scripted in [Luau](https://luau.org), and the result is drawn with an OpenGL 3.3 core renderer. The
design takes after the World of Warcraft interface: windows declare their look and their event
handlers in markup, and small scripts glue them together.

![The control gallery of the guitest sample](docs/images/gallery.png)

<table>
  <tr>
    <td><img src="docs/images/combo-box.png" alt="Combo box with its list open" width="300"></td>
    <td><img src="docs/images/tooltip.png" alt="Button with its tooltip" width="300"></td>
    <td><img src="docs/images/context-menu.png" alt="Context menu" width="120"></td>
  </tr>
  <tr>
    <td align="center">Combo box</td>
    <td align="center">Scripted tooltip</td>
    <td align="center">Context menu</td>
  </tr>
</table>

## Features

- **Widgets:** labels, buttons and image buttons, check boxes, edit boxes (plain, numeric, password),
  key binders, combo boxes, sliders, progress and image bars, scroll bars, scroll panes, image boxes,
  list boxes, categorized lists, markup text with colours, inline images, links and tooltips, frame
  windows that drag and resize, panels, tooltips and context menus.
- **XML layouts** with templates: a window can inherit its look from a base file
  (`file="base\button.xml"`) and override only what differs. Windows align and stick to their
  parent's edges when it resizes.
- **Luau scripting** through [LuaBridge3](https://github.com/kunitoki/LuaBridge3). Handlers are
  compiled to bytecode once and cached.
- **Skinning** with imagesets (texture atlases) and nine-slice frame imagery.
- **FreeType text** with kerning, rasterised at the display's pixel density, so it stays sharp on
  HiDPI screens.
- **Memory statistics:** `System::getMemoryStats()` (or `gui:memoryStats()` in script) reports what
  textures, fonts, imagesets and the script heap hold; the texture cache can keep released textures
  for reuse within a budget.
- **Renderer-agnostic core:** `guilib` talks to a small `RenderDevice` interface; `guiplatform`
  implements it with the OpenGL 3.3 core profile.
- **Tested:** a headless test checks the script bindings, and a replay script drives every control
  of the sample on all three platforms in CI.

## Quick start

You need CMake 3.24 or newer and a C++17 compiler. Every dependency (zlib, libpng, FreeType, glm,
Luau, LuaBridge3 and, for the sample, GLFW and efsw) is downloaded at configure time, at the
versions pinned in `CMakeLists.txt`.

```bash
git clone https://github.com/bagobor/gamegui.git
cd gamegui
cmake -S . -B build
cmake --build build --config Release
```

Then run the sample:

```bash
build/guitest
```

On Linux, install the OpenGL and windowing headers first. On Debian or Ubuntu:

```bash
sudo apt-get install libgl-dev libegl-dev xorg-dev libwayland-dev libxkbcommon-dev wayland-protocols
```

To get a Visual Studio solution, pick the generator:
`cmake -S . -B build -G "Visual Studio 17 2022"`.

### Build options

| Option | Default | Effect |
| --- | --- | --- |
| `GAMEGUI_BUILD_SAMPLE` | `ON` | Build the `guitest` sample application |
| `GAMEGUI_BUILD_TESTS` | `ON` | Build the headless script binding test |
| `GAMEGUI_ENABLE_KERNING` | `ON` | Use FreeType kerning tables |

## A taste of the API

A layout names its windows, sets their properties and binds script to their events:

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

The handler is plain Luau. `this` is the window that raised the event (as its real class),
`eventArgs` carries the event data, and `gui`, `render` and `log` reach the rest of the system:

```lua
function Gallery.onButton()
	Gallery.buttonClicks = Gallery.buttonClicks + 1
	gui:find("TestWindow.ButtonStatus").text = "clicked " .. Gallery.buttonClicks .. " time(s)"
end
```

On the C++ side, the host creates a render device, a renderer and a `gui::System`, feeds it input
events and calls it once per frame:

```cpp
auto device   = std::make_shared<gui::ogl_platform::RenderDeviceGL>(fs, 1024, getGLProc);
auto renderer = std::make_shared<gui::Renderer>(*device, fs);
renderer->setPixelScale(framebufferWidth / float(windowWidth)); // HiDPI: before fonts load
auto system   = std::make_shared<gui::System>(*renderer, "default", nullptr, log);

// every frame
system->tick(dt);
system->draw();
system->render();
```

`app/guitest/ui_application.cpp` is a complete, small host built on GLFW.

## The sample and its tests

`guitest` shows `bin/data/guitest/test.xml`, a gallery of every control the library registers. It
finds its data in `data`, then `bin/data`, then the source tree it was built from, so it runs from
any directory. F5 reloads the layout, and the layout reloads by itself when a data file changes.

| Option | Effect |
| --- | --- |
| `--data <dir>` | Use another data directory |
| `--size <width> <height>` | Window size |
| `--frames <n>` | Exit after `n` frames; exit code 1 if the GUI logged an error |
| `--screenshot <file.png>` | Save the last frame |
| `--script <file>` | Replay input from a script, then exit; exit code 1 if a line failed |

`bin/data/guitest/controls.script` drives every control of the gallery and checks the result:

```bash
build/guitest --script guitest/controls.script
```

A script line is one of `frames <n>`, `move|click|rclick <x y | Window.Path [dx dy]>`,
`down|up [left|right|middle]`, `wheel <n>`, `key <name>`, `text <characters>`, `lua <chunk>`
(a failed chunk fails the line), `shot <file.png>`, or a `#` comment.

The unit test (`tests/script_test.cpp`) loads the sample layout and its scripts without a window or
a GPU:

```bash
ctest --test-dir build -C Release --output-on-failure
```

CI builds and runs both on Linux (GCC), macOS (Clang) and Windows (MSVC).

## Scripting notes

Luau is close to Lua 5.1 but sandboxed: there is no `loadstring`, `io` or `os.execute`, and the GUI
removes `getfenv` and `setfenv`. The standard libraries and everything the GUI binds (`gui`, `render`,
`log`, the window classes) are read-only. Scripts share one environment: a global one script defines
(`Gallery = {}`) is seen by every handler, but a script cannot replace a built-in one, so
`string.upper = nil` or `FrameWindow = {}` is an error. A host that passes its own `lua_State` to
`gui::System` keeps it as it is; it can call `ScriptSystem::sandbox()` after its own setup. Handlers may
keep their own fields on a window (`this.counter = 1`). `gui:find` returns a plain window; cast it
to reach typed properties (`to_progress(gui:find("Bar")).progress = 0.5`). The bindings are in
`src/guilib/src/systemscript.cpp`.

## Repository layout

| Path | Contents |
| --- | --- |
| `src/guilib` | The widget library: windows, layout, input, fonts, scripting |
| `src/guiplatform` | OpenGL 3.3 core render device and platform helpers |
| `app/guitest` | Sample host application (GLFW) with input replay |
| `bin/data` | Skins, fonts, base window templates and the sample layout |
| `tests` | Headless script binding test |
| `docs` | [XML layout reference](docs/xml-reference.md) and README images |

## License

Licensed under either of the [Apache License, Version 2.0](LICENSE-APACHE) or the
[MIT license](LICENSE-MIT), at your option. The headers in `external/GL` keep their own licences.
The bundled DejaVu fonts are covered by `bin/data/font/DejaVu-LICENSE.txt`.
