# gamegui

[![CI](https://github.com/bagobor/gamegui/actions/workflows/ci.yml/badge.svg)](https://github.com/bagobor/gamegui/actions/workflows/ci.yml)
![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)
![Renderers](https://img.shields.io/badge/renderers-OpenGL%203.3%20%7C%20Metal%20%7C%20Vulkan-5586a4.svg)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20macOS%20%7C%20Linux-lightgrey.svg)
[![License: MIT OR Apache-2.0](https://img.shields.io/badge/license-MIT%20OR%20Apache--2.0-green.svg)](#license)

A retained-mode GUI library for games, written in C++17. Layouts are described in XML, behaviour is
scripted in [Luau](https://luau.org), and the result is drawn with OpenGL 3.3 core, Metal or Vulkan. The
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
- **Text effects:** outline, glow and soft shadow from glyph distance fields, set per window in XML
  (`<TextOutline>`, `<TextGlow>`, `<TextShadow>`) or from script, and passed to `render:drawText`
  for text a script draws. The glyphs stay pixel sharp.
- **Memory statistics:** `System::getMemoryStats()` (or `gui:memoryStats()` in script) reports what
  textures, fonts, imagesets and the script heap hold; the texture cache can keep released textures
  for reuse within a budget.
- **Three render devices:** `guilib` talks to a small `RenderDevice` interface, implemented for the
  OpenGL 3.3 core profile, Metal and Vulkan. They draw the same pixels: the replay test's screenshots
  match exactly across all three.
- **Tested:** a headless test checks the script bindings, and a replay script drives every control
  of the sample on all three platforms in CI.

## Renderers

| API | Platforms | Library | CMake option | Sample |
| --- | --- | --- | --- | --- |
| OpenGL 3.3 core | Windows, macOS, Linux | `guiplatform` | always built | `guitest --renderer gl` |
| Metal | macOS | `guiplatform_metal` | `GAMEGUI_RENDERER_METAL` | `guitest --renderer metal` |
| Vulkan 1.0 | Linux, macOS (MoltenVK); Windows untested | `guiplatform_vulkan` | `GAMEGUI_RENDERER_VULKAN` | `guitest --renderer vulkan` |

Each one implements the same `RenderDevice` interface and draws the same pixels. These three
captures come from the same input replay, and the files are identical:

<table>
  <tr>
    <td><img src="docs/images/renderer-gl.png" alt="The gallery's basic controls drawn with OpenGL" width="250"></td>
    <td><img src="docs/images/renderer-metal.png" alt="The same controls drawn with Metal" width="250"></td>
    <td><img src="docs/images/renderer-vulkan.png" alt="The same controls drawn with Vulkan" width="250"></td>
  </tr>
  <tr>
    <td align="center">OpenGL 3.3</td>
    <td align="center">Metal</td>
    <td align="center">Vulkan</td>
  </tr>
</table>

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
| `GAMEGUI_RENDERER_METAL` | `ON` on Apple platforms | Build the Metal render device (`guiplatform_metal`) |
| `GAMEGUI_RENDERER_VULKAN` | `AUTO` | Build the Vulkan render device (`guiplatform_vulkan`): `ON`, `OFF`, or `AUTO` to build it when CMake finds the Vulkan headers and loader |

For Vulkan, install the [Vulkan SDK](https://vulkan.lunarg.com), or on Debian or Ubuntu
`libvulkan-dev` (and `mesa-vulkan-drivers` for a driver), or on macOS
`brew install vulkan-loader vulkan-headers molten-vk`. The shaders ship compiled to SPIR-V; you need
`glslangValidator` only to change them (`src/guiplatform/vulkan/shaders/compile.sh`).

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

The Metal and Vulkan devices draw into a frame the host has begun. The host keeps its device,
command queue and swapchain, and hands the GUI the encoder or command buffer for each frame:

```cpp
// Metal: the device and the drawable's pixel format
auto device = std::make_shared<gui::metal_platform::RenderDeviceMetal>(
	fs, (__bridge void*)mtlDevice, MTLPixelFormatBGRA8Unorm);
// every frame, inside a render pass
device->beginFrame((__bridge void*)commandBuffer, (__bridge void*)encoder);
system->render();
device->endFrame();

// Vulkan: the device, a graphics queue and the render pass the GUI draws in
gui::vulkan_platform::VulkanInitInfo info;
info.physicalDevice = physicalDevice; info.device = vkDevice;
info.queueFamily = queueFamily;       info.queue = queue;
info.renderPass = renderPass;         info.framesInFlight = 2;
auto device = std::make_shared<gui::vulkan_platform::RenderDeviceVulkan>(fs, info);
// every frame, inside that render pass
device->beginFrame(commandBuffer, frameIndex, swapchainExtent);
system->render();
device->endFrame();
```

`app/guitest` is a complete, small host built on GLFW; `graphics_gl.cpp`, `graphics_metal.mm` and
`graphics_vulkan.cpp` set each API up on its window.

Textures can be created in any uncompressed `Texture::PixelFormat`: the 8-bit RGBA and RGB formats,
the packed 16-bit ones, the one- and two-channel `PF_A8`, `PF_R8`, `PF_RG8`, and the half-float
`PF_R16F` and `PF_RGBA16F`. OpenGL stores all of them as given. Metal and Vulkan store the 8-bit
and half-float ones natively and widen the rest to RGBA8; `getPixelFormat()` reports what was
stored, and the memory statistics count that. `PF_A8` samples as white with that alpha, through a
swizzle; the glyph atlases use it, one byte per pixel. Vulkan's portability subset (MoltenVK) only
swizzles when the device was created with `imageViewFormatSwizzle`: enable that feature and set
`VulkanInitInfo::portabilitySwizzle`, or `PF_A8` is stored as RGBA8.

## The sample and its tests

`guitest` shows `bin/data/guitest/test.xml`, a gallery of every control the library registers. It
finds its data in `data`, then `bin/data`, then the source tree it was built from, so it runs from
any directory. F5 reloads the layout, and the layout reloads by itself when a data file changes.

| Option | Effect |
| --- | --- |
| `--renderer gl\|metal\|vulkan` | Draw with this API (default `gl`); `--help` lists the ones the build has |
| `--data <dir>` | Use another data directory |
| `--size <width> <height>` | Window size |
| `--frames <n>` | Exit after `n` frames; exit code 1 if the GUI logged an error |
| `--screenshot <file.png>` | Save the last frame |
| `--script <file>` | Replay input from a script, then exit; exit code 1 if a line failed |
| `--check-formats` | Draw a swatch of every texture format, read the colours back; exit code 1 if one is wrong |

`bin/data/guitest/controls.script` drives every control of the gallery and checks the result:

```bash
build/guitest --script guitest/controls.script
```

The script draws the same pixels with every renderer:

```bash
build/guitest --renderer metal --script guitest/controls.script
GAMEGUI_VULKAN_VALIDATION=1 build/guitest --renderer vulkan --script guitest/controls.script
```

With `GAMEGUI_VULKAN_VALIDATION=1` the sample loads the Khronos validation layer and fails if it
reports anything. With Homebrew's layer on macOS, also set
`DYLD_LIBRARY_PATH=$(brew --prefix)/lib` so the loader finds it.

A script line is one of `frames <n>`, `move|click|rclick <x y | Window.Path [dx dy]>`,
`down|up [left|right|middle]`, `wheel <n>`, `key <name>`, `text <characters>`, `lua <chunk>`
(a failed chunk fails the line), `shot <file.png>`, or a `#` comment.

The unit test (`tests/script_test.cpp`) loads the sample layout and its scripts without a window or
a GPU:

```bash
ctest --test-dir build -C Release --output-on-failure
```

CI builds and runs both on Linux (GCC), macOS (Clang) and Windows (MSVC). It replays the script
with OpenGL and Vulkan (Mesa's software drivers, under validation) on Linux, and with Metal on
macOS.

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
| `src/guiplatform` | Render devices: OpenGL 3.3 core (`src`), Metal (`metal`), Vulkan (`vulkan`), and the image decoding and quad layout they share (`common`) |
| `app/guitest` | Sample host application (GLFW) with input replay |
| `bin/data` | Skins, fonts, base window templates and the sample layout |
| `tests` | Headless script binding test |
| `docs` | [XML layout reference](docs/xml-reference.md) and README images |

## License

Licensed under either of the [Apache License, Version 2.0](LICENSE-APACHE) or the
[MIT license](LICENSE-MIT), at your option. The headers in `external/GL` keep their own licences.
The bundled DejaVu fonts are covered by `bin/data/font/DejaVu-LICENSE.txt`.
