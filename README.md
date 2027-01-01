# gamegui

[![CI](https://github.com/bagobor/gamegui/actions/workflows/ci.yml/badge.svg)](https://github.com/bagobor/gamegui/actions/workflows/ci.yml)
![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)
![Renderers](https://img.shields.io/badge/renderers-OpenGL%203.3%20%7C%20Metal%20%7C%20Vulkan%20%7C%20Software-5586a4.svg)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20macOS%20%7C%20Linux-lightgrey.svg)
[![License: MIT OR Apache-2.0](https://img.shields.io/badge/license-MIT%20OR%20Apache--2.0-green.svg)](#license)

A retained-mode GUI library for games, written in C++17. Layouts are described in XML, behaviour is
scripted in [Luau](https://luau.org), and the result is drawn with OpenGL 3.3 core, Metal, Vulkan or
on the CPU. The design takes after the World of Warcraft interface: windows declare their look and their event
handlers in markup, and small scripts glue them together.

**[Try it in the browser](https://bagobor.github.io/gamegui/playground/)**: the playground is an XML
editor next to a live preview that reloads as you type, drawn by the library itself compiled to
WebAssembly. The [site](https://bagobor.github.io/gamegui/) also holds the documentation.

![The control gallery of the guitest sample](docs/images/gallery.png)

The default skin follows Material 3 (colour roles, corner sizes, elevation and state layers from
its design tokens) in plain greys with a muted blue primary, and has no bitmaps: every image is
distance field layers over ten shapes in one 696 × 72 texture, coloured in the imageset, so it
stays sharp at any size and pixel density.
The emoji in the labels, the list and the markup text are drawn in colour from the system's emoji
font.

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

![Outline, glow and soft shadow on large and small text, with a colour emoji](docs/images/text-effects.png)

Text effects come from the fonts' distance fields: an outline, a glow and a soft shadow, alone or
together, set in XML or passed to `render:drawText` from a script.

![A check box as a bitmap and as distance field layers at four sizes, and recoloured](docs/images/skin-fields.png)

A skin image can be bitmap layers or distance field layers. The check box is two shapes, a box and
a tick, stored as 48 texel fields and coloured in the imageset. A theme is the same shapes with
other colours, outlines, glows and shadows. A
[sliced](docs/xml-reference.md#sliced-layers) layer keeps its corners when the control grows, so one
rounded box is a button, a panel and a window.

![Two overlapping gallery windows with the glass skin](docs/images/gallery-glass.png)

Run `guitest --scheme glass` and drag one window over another. Buttons and edit boxes refract
the UI behind them. Drag a slider to see the track through its glass thumb.
Move the pointer along a title bar to follow the highlight, then drag the window through the light.
Use **Glass settings** at the bottom of the gallery to adjust transparency, blur, refraction and reflection. **Reset** restores the theme defaults.
To use your own scene, [supply a backdrop texture](docs/xml-reference.md#glass).

![The same gallery with the bitmap skin](docs/images/gallery-classic.png)

The bitmap skin the library started with is the `classic` scheme (`guitest --scheme classic`); see
[Skins](docs/xml-reference.md#skins).

## Features

- **Widgets:** labels, buttons and image buttons, check boxes, radio buttons, edit boxes (plain,
  numeric, password), key binders, combo boxes, sliders, progress and image bars, scroll bars, scroll
  panes, image boxes, list boxes, categorized lists, markup text with colours, inline images, links and
  tooltips, frame windows that drag and resize, panels, tab containers, tooltips and context menus.
- **Long lists:** a [`VirtualList`](docs/window-types.md#virtuallist) keeps row windows only for
  the rows in sight and asks your code or script to fill each one as it scrolls in. A shop of
  10 000 goods, each row with a rarity slot, three icons, three coins, six labels and a Buy button,
  holds 69 windows and 0.17 MB, where one window tree per good takes 170 001 windows and 270 MB.
- **XML layouts** with templates: a window can inherit its look from a base file
  (`file="base\button.xml"`) and override only what differs. Windows align and stick to their
  parent's edges when it resizes.
- **Layouts:** a window can place its children in a [row or a column](docs/xml-reference.md#layouts)
  with padding, gaps and alignment, each child fixed, fitted to its text, a percentage, or growing
  into the space left. Layouts follow resizes, shown and hidden children and changed text, and
  scripts change them at run time. The solver is [Clay](https://github.com/nicbarker/clay).
- **Styles:** sheets set window properties by type, class, name and state
  (`.primary:hovered { Backcolor }`), with a cascade where the state comes first, as in LVGL. A
  window's own values beat the stateless rules, variables (`$accent`) switch a theme at run time,
  and `<Transitions>` fade between states. A sheet reloads while the program runs, and
  `gui:explainStyle` says which rule won. See [docs/styles.md](docs/styles.md).
- **Animation:** any registered property of a window animates through its own setter, from
  [script](docs/scripting.md#animations) (`wnd:animate{ Opacity = 0, duration = 0.2 }`) or from C++:
  keys with easings, a delay, repeats, reverse and restore. `Opacity`, `Modulate`, `Translate`,
  `Scale` and `Pivot` change only how a window draws, so they animate with no layout solve. A
  track ends when something else sets its property, the tracks of a hidden window wait, and a
  screen with no track running pays one test a tick. See [docs/animation.md](docs/animation.md).
- **Luau scripting** through [LuaBridge3](https://github.com/kunitoki/LuaBridge3). Handlers are
  compiled to bytecode once and cached.
- **Skinning** with imagesets (texture atlases) and nine-slice frame imagery. An image can be
  bitmap layers or [distance field layers](docs/xml-reference.md#distance-field-layers): shapes
  coloured in the imageset, with an outline, a glow and a shadow, sharp at any size, sliced so that
  corners keep their size, and with shadows that fall outside the control.
  `tools/make_distance_field.py` makes the fields from masks.
- **Three skins** use the same base templates. Choose Material (the default), refractive glass
  or classic bitmaps through the [scheme](docs/xml-reference.md#skins).
- **Shaped text** through [Skribidi](https://github.com/memononen/Skribidi): HarfBuzz kerning,
  ligatures, marks and Arabic and Indic forms, right-to-left and mixed-direction text through
  SheenBidi, and Unicode line breaking (libunibreak, with BudouX for Japanese and Chinese).
  [Fallback fonts](docs/window-types.md#how-values-are-written) draw the scripts a font lacks, edit
  boxes place caret and selection by the shaped glyphs, and
  [input methods](docs/host-input.md#input-methods) compose in place.
  Colour emoji from the system's emoji font or one you ship (COLR layers and gradients, sbix and
  CBDT pictures), set per [font file](docs/window-types.md#how-values-are-written); without one, emoji
  draw from the font's own glyphs in the text colour.
  FreeType rasterises the glyphs at the display's pixel density, so they stay sharp on HiDPI
  screens. All four renderers support [partial atlas updates](docs/performance.md#partial-glyph-atlas-updates)
  when a new fallback glyph or emoji appears.
- **Text effects:** outline, glow and soft shadow from glyph distance fields, set per window in XML
  (`<TextOutline>`, `<TextGlow>`, `<TextShadow>`) or from script, and passed to `render:drawText`
  for text a script draws. The glyphs stay pixel sharp.
- **Memory statistics:** `System::getMemoryStats()` (or `gui:memoryStats()` in script) reports what
  textures, fonts, imagesets and the script heap hold; the texture cache can keep released textures
  for reuse within a budget.
- **Four render devices:** `guilib` talks to a small `RenderDevice` interface, implemented for the
  OpenGL 3.3 core profile, Metal, Vulkan, and a software rasteriser that needs no graphics API.
  The replay test's screenshots are identical across the three GPU devices; the software one
  differs by one colour level in a few pixels of soft distance field edges.
- **Tested:** a headless test checks the script bindings, and a replay script drives every control
  of the sample on all three platforms in CI.
- **[DevTools](#devtools):** Chrome's DevTools inspects a running GUI: the live window tree, every
  property of a window (editable), picking and highlighting windows on the screen, and a Luau
  console. Tests and agents drive the same server through a Python client on the standard library
  alone, or an MCP server, in lockstep time so that a test gives the same frames on any machine.

## Renderers

| API | Platforms | Library | CMake option | Sample |
| --- | --- | --- | --- | --- |
| OpenGL 3.3 core | Windows, macOS, Linux | `guiplatform` | `GAMEGUI_RENDERER_OPENGL` | `guitest --renderer gl` |
| Metal | macOS | `guiplatform_metal` | `GAMEGUI_RENDERER_METAL` | `guitest --renderer metal` |
| Vulkan 1.0 | Linux, macOS (MoltenVK); Windows untested | `guiplatform_vulkan` | `GAMEGUI_RENDERER_VULKAN` | `guitest --renderer vulkan` |
| Software (CPU) | anywhere C++17 builds | `guiplatform_software` | `GAMEGUI_RENDERER_SOFTWARE` | `guitest --renderer software` |

Each one implements the same `RenderDevice` interface. These four captures come from the same
input replay. The OpenGL, Metal and Vulkan files are identical;
the software renderer's differs from them by one colour step in a single pixel:

<table>
  <tr>
    <td><img src="docs/images/renderer-gl.png" alt="The gallery's basic controls drawn with OpenGL" width="250"></td>
    <td><img src="docs/images/renderer-metal.png" alt="The same controls drawn with Metal" width="250"></td>
    <td><img src="docs/images/renderer-vulkan.png" alt="The same controls drawn with Vulkan" width="250"></td>
    <td><img src="docs/images/renderer-software.png" alt="The same controls drawn by the software renderer" width="250"></td>
  </tr>
  <tr>
    <td align="center">OpenGL 3.3</td>
    <td align="center">Metal</td>
    <td align="center">Vulkan</td>
    <td align="center">Software</td>
  </tr>
</table>

The software device rasterises on the CPU into a pixel buffer the host owns, so it suits servers,
tests, thumbnails and targets without a GPU API. It follows the GPU rules (pixel centres, the
top-left fill rule on a 1/256 pixel grid, nearest-neighbour sampling, the same blend equations),
so its frames match. It draws bands of rows on worker threads (one per core, up to 8;
`setThreadCount()` changes that), and the pixels are the same whatever the thread count.

## Performance

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/performance-dark.svg">
  <img alt="Bar charts of milliseconds per frame for gamegui, LVGL and CEGUI in three cases: whole frame redrawn, a slider moved, nothing changed" src="docs/images/performance.svg">
</picture>

The same scene drawn by gamegui, [LVGL](https://github.com/lvgl/lvgl) 9.6 and
[CEGUI](https://github.com/cegui/cegui) 0.8.7 at 2048x1536. In software gamegui redraws the whole
frame in 3.6 ms on one thread, 1.5x LVGL's time; on a GPU it rebuilds
and draws every window for under 0.3 ms of the app's time. Small changes and still frames cost it
0.06–0.3 ms, where LVGL's dirty rectangles cost 0–0.09 ms and CEGUI's OpenGL renderer 0.9–1.8 ms.
[docs/performance.md](docs/performance.md) has every number, the scene, how it was measured and
how to run it again (`tools/compare`).

### Renderer timings

`tools/benchmark.py build/rel/guitest` times every renderer a build has. These numbers come from a
Release build on an Apple M5 MacBook Air (10 cores) drawing the sample's gallery in a 1024x768
window, 2048x1536 pixels, with vsync off, on master 6a418b79 (3 Dec 2026), with the software device
painting every pixel of every frame (`GAMEGUI_SOFTWARE_KEEP=0`). Each is the median milliseconds
per frame, best of 3 runs of 1000 frames (5 runs for Metal and Vulkan, whose times swing with the
window system's throttling):

| Renderer | GUI update (CPU) | Device draw (CPU) | Submit and present (CPU) | GPU | Frame interval |
| --- | ---: | ---: | ---: | ---: | ---: |
| OpenGL 3.3 | 0.03 | 0.25 | 2.12 | 1.22 | 2.56 |
| Metal | 0.05 | 0.05 | 0.01 | 0.72 | 3.76 |
| Vulkan (MoltenVK) | 0.06 | 0.03 | 0.10 | 0.99 | 13.91 |
| Software, 8 threads | 0.08 | 1.26 | 1.64 | - | 3.13 |
| Software, 1 thread | 0.08 | 4.76 | 1.52 | - | 6.54 |

- **GUI update** is `gui::System` ticking and building its quads, the same work whatever draws them.
- **Device draw** is the render device's `render()`: OpenGL calls, encoding Metal or Vulkan
  commands, or rasterising.
- **Submit and present** is the sample's end of frame: the OpenGL buffer swap, the queue submit
  and present, or uploading the software frame to the window.
- **GPU** is timed by the API: OpenGL timer queries, Metal command buffer times, Vulkan timestamps.
- **Frame interval** runs from the start of one frame to the start of the next, and the window
  system sets most of it. With vsync off, macOS still hands Metal and MoltenVK a
  new drawable only once the compositor lets the last one go, which often pins them to the
  display's refresh: across five runs Metal took 3.8 ms in one and 16.7 ms in others, and
  Vulkan's wait shows up in its present. OpenGL swaps without waiting and drops the frames the
  display never shows.

Metal and Vulkan through MoltenVK need about 0.1 ms of CPU per frame; on macOS, OpenGL runs on
top of Metal and spends five to eight times as much in the device. The software device rasterises
the whole HiDPI frame in 1.3 ms on eight threads (4.8 ms on one); by default it repaints only what
changed (see [Unchanged frames](#unchanged-frames)). The GUI update is small because each window
keeps its quads while it does not change (see [Draw caches](#draw-caches)).
`GAMEGUI_SOFTWARE_THREADS=1` makes the sample draw on one thread.

### Draw caches

Each window keeps the quads its last `render()` made and hands them to the renderer again while
nothing they came from changed: its rect on screen and its clip, how far its skin bleeds, its
change of look (transition), and the textures. A window that changes its own look calls
`invalidate()`, which rebuilds it and its parent (a slider or list box draws from its children's
rects); the controls do this in their setters. Positions are absolute, so moving a window rebuilds
it and every window in it. `System::draw()` returns false for a frame whose quads, batches and
cursor are the same as the last one's, so an application may skip `render()` and the present.
Lua `On_Draw` handlers and after-render callbacks draw outside any cache, and a frame with them
counts as changed.

- `System::setDrawCacheMode` or the environment variable `GAMEGUI_DRAW_CACHE` picks the mode:
  `1` (the default), `0` to build every window every frame, or `verify`, which renders each
  cached window anyway, compares, and logs an error naming any window that drew differently
  without calling `invalidate()`.
- `System::invalidateDrawCaches()` drops every cache; `CacheDraw` (XML) or `setCacheDraw(false)`
  makes one window render every frame.
- `System::getDrawCacheStats()` counts windows rendered and reused in the last frame, and
  `getMemoryStats().drawCaches` the bytes the caches hold. A hidden window gives its caches back.

With the cache on, the gallery's GUI update takes about half the time it takes with the cache off
(Metal 0.24 to 0.13 ms, software 0.31 to 0.15 ms, medians of three 600-frame runs, measured with
the gallery's per-frame overlay on).

### Unchanged frames

The renderer works out what each frame changed and hands it to the device as a `FrameDamage`
(`RenderDevice::frameDamage()`, set just before `render()`): a version that stays the same while
the frame's quads and batches do, and the rects, in GUI units, that may look different. A rect
is the old and new bounds of the quads that differ inside a cached window (a blinking caret
damages its own rect and leaves the edit box alone), the old and new places of windows that came, went or moved
in the drawing order, and every quad drawn outside a window's `render()` (Lua `On_Draw`), this
frame and the last. A new texture generation, a viewport change or an after-render callback
damages everything.

- **The GPU devices** (OpenGL, Metal, Vulkan) keep the vertices they filled. While the version
  is the same they draw them again as they are: no quads turned into vertices, nothing copied or
  uploaded. Metal and Vulkan keep them per frame in flight, so a still GUI draws from kept
  vertices from the second or third frame on; OpenGL keeps one buffer per draw.
  `RenderDevice::vertexReuses()` counts these frames.
- **The software device**, with `setKeepFrame(true, r, g, b, a)`, keeps the last frame in the
  host's buffer (the host stops clearing it; the device clears to that colour) and repaints only
  the 32-pixel tiles the damage touches, padded for antialiasing, shadows and text effects. The
  pixels match a full redraw: `tests/frame_damage_test.cpp` checks them frame by frame.
  `dirtyRects()` lists what it painted, so the host can upload only those rects, as the sample
  does. It paints everything when the target, viewport or scale changes, on an after-render
  callback, and when the damage covers most of the frame. The cursor, drawn after `render()`,
  is repainted over on the next frame.
- **The application** can skip the frame: `System::draw()` returns false when nothing
  changed, and the sample then does not render or present (`--every-frame` turns that off; it is
  off for `--frames`, `--bench` and `--script`, which capture or time every frame).

With `guitest --still` (no input, the gallery's per-frame overlay off, one edit box with a caret
blinking every half second) a blink repaints two tiles, 0.26% of a 1024x768 frame. Over the test's
62 frames of pointer sweeps, presses, moves, hides and shows, the kept frame paints 8.6% of what
whole redraws do. `GAMEGUI_SOFTWARE_KEEP=0` makes the sample's software device paint every frame
whole.

`tools/benchmark.py --static-frames 1000` times still frames that are drawn and presented anyway:

| Renderer | GUI update (CPU) | Device draw (CPU) | Submit and present (CPU) | GPU | Frame interval | GUI unchanged | Kept vertices | Pixels repainted |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| OpenGL 3.3 | 0.02 | 0.18 | 0.85 | 0.46 | 1.08 | 99.7% | 99.7% | - |
| Metal | 0.04 | 0.03 | 0.01 | 0.71 | 16.66 | 96.6% | 89.8% | - |
| Vulkan (MoltenVK) | 0.03 | 0.01 | 0.50 | 1.00 | 15.45 | 98.2% | 96.4% | - |
| Software, 8 threads | 0.02 | 0.12 | 0.75 | - | 0.91 | 99.6% | - | 0.10% |
| Software, 1 thread | 0.02 | 0.08 | 0.75 | - | 0.85 | 99.6% | - | 0.10% |

These ran on the same machine and build as the table above, best of 3 runs; the frame interval
column is the window system's, as above. The software device gains most: its device draw goes
from whole frames (the table above) to the caret's tiles and the cursor, and the sample uploads
only those rects. Metal and Vulkan keep vertices per frame in flight, so after each change (the
caret blinks twice a second) they fill every frame's buffer once more before drawing from kept
vertices again, and their kept share is below the share of unchanged frames.

The still gallery draws 2200 quads in 153 batches, and every new batch starts where the texture
changes; none on a blend change or a callback. It uses 17 textures: 3 of images, 10 glyph pages
and 4 pages of emoji pictures (each font and size has its own of both). Most of the 152 changes go
between images and glyphs, as painter's order takes a window's frame, then its text, then the next
window's frame; the rest go between glyph pages, emoji pages or image textures. Caching does not change the batches, and a still frame
keeps them (`Renderer::batches()`, `batchCount()`). Fewer batches would take shared atlases for
images and glyphs, or drawing text after the frames it does not overlap.

## Quick start

You need CMake 3.24 or newer and a C++17 compiler. CMake fetches the library dependencies
at the versions pinned in `CMakeLists.txt`. The OpenGL renderer adds GLM and the sample adds
GLFW and efsw.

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

For the default Linux build, install the OpenGL and windowing headers first. On Debian or Ubuntu:

```bash
sudo apt-get install libgl-dev libegl-dev xorg-dev libwayland-dev libxkbcommon-dev wayland-protocols
```

To get a Visual Studio solution, pick the generator:
`cmake -S . -B build -G "Visual Studio 17 2022"`.

### Software-only build

To build the CPU renderer and run the headless tests without OpenGL or windowing headers, disable
the three GPU renderers.

```bash
cmake -S . -B build/software -DCMAKE_BUILD_TYPE=Release \
  -DGAMEGUI_RENDERER_OPENGL=OFF -DGAMEGUI_RENDERER_METAL=OFF -DGAMEGUI_RENDERER_VULKAN=OFF
cmake --build build/software --config Release
ctest --test-dir build/software -C Release --output-on-failure
```

The desktop sample uses OpenGL to display the software buffer. With OpenGL off, CMake skips
`guitest` and its GLFW and efsw dependencies. You can still render into your own pixel buffer
with `gamegui::guiplatform_software`.

### Build options

| Option | Default | Effect |
| --- | --- | --- |
| `GAMEGUI_BUILD_SAMPLE` | `ON` | Build the `guitest` sample application when OpenGL is enabled |
| `GAMEGUI_BUILD_TESTS` | `ON` | Build the headless tests |
| `GAMEGUI_RENDERER_OPENGL` | `ON` on native platforms | Build the OpenGL render device (`guiplatform`) and fetch GLM |
| `GAMEGUI_RENDERER_METAL` | `ON` on Apple platforms | Build the Metal render device (`guiplatform_metal`) |
| `GAMEGUI_RENDERER_VULKAN` | `AUTO` | Build the Vulkan render device (`guiplatform_vulkan`): `ON`, `OFF`, or `AUTO` to build it when CMake finds the Vulkan headers and loader |
| `GAMEGUI_RENDERER_SOFTWARE` | `ON` | Build the software render device (`guiplatform_software`) |
| `GAMEGUI_DEVTOOLS` | `ON`, never under Emscripten | Build the [DevTools](docs/devtools.md) server (`guidevtools`) |
| `GAMEGUI_WARNINGS_AS_ERRORS` | `ON` when gamegui is the top project, else `OFF` | Fail the build on a compiler warning in gamegui's own code |
| `GAMEGUI_SANITIZERS` | empty | Sanitizers to build every target with (Clang or GCC), such as `address,undefined` |

For Vulkan, install the [Vulkan SDK](https://vulkan.lunarg.com), or on Debian or Ubuntu
`libvulkan-dev` (and `mesa-vulkan-drivers` for a driver), or on macOS
`brew install vulkan-loader vulkan-headers molten-vk`. The shaders ship compiled to SPIR-V; you need
`glslangValidator` only to change them (`src/guiplatform/vulkan/shaders/compile.sh`).

### In another project

Set the options above as normal variables before you add gamegui with `FetchContent` or
`add_subdirectory`. This example links an existing target named `app` to the software renderer.

```cmake
include(FetchContent)
set(GAMEGUI_BUILD_SAMPLE OFF)
set(GAMEGUI_BUILD_TESTS OFF)
set(GAMEGUI_RENDERER_OPENGL OFF)
set(GAMEGUI_RENDERER_METAL OFF)
set(GAMEGUI_RENDERER_VULKAN OFF)
FetchContent_Declare(gamegui
	GIT_REPOSITORY https://github.com/bagobor/gamegui.git
	GIT_TAG        <commit>)
FetchContent_MakeAvailable(gamegui)
target_link_libraries(app PRIVATE gamegui::guiplatform_software)
```

The targets are `gamegui::guilib`, `gamegui::guiplatform` (OpenGL), `gamegui::guiplatform_metal`,
`gamegui::guiplatform_vulkan`, `gamegui::guiplatform_software` and `gamegui::guidevtools`. gamegui
configures the libraries it fetches inside its own directory scope, so your project's cache
(`BUILD_SHARED_LIBS` and the rest) stays as you set it.

## Using the API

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

If the window moves between displays, call
`system->getWindowManager().setPixelScale(framebufferWidth / float(windowWidth))`
before the next tick when both dimensions are positive. This refreshes the loaded
fonts and invalidates cached draws without rebuilding the window tree.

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
// Check device->isValid() before submitting this frame on info.queue.

// Software: any RGBA or BGRA buffer, top row first
using gui::software_platform::RenderDeviceSoftware;
auto device = std::make_shared<RenderDeviceSoftware>(fs);
RenderDeviceSoftware::Target target;
target.pixels = pixels; target.width = 2048; target.height = 1536;
target.order = RenderDeviceSoftware::BGRA;
// every frame
RenderDeviceSoftware::clear(target, 82, 84, 89, 255);
device->beginFrame(target);
system->render();
device->endFrame();
```

For Metal, pair `beginFrame()` and `endFrame()` for each render encoder. Passes in the
same command buffer share one slot. The first draw on a new command buffer can wait if all
slots are busy. For a nonblocking reservation, use `tryBeginFrame()` instead. If it returns
false, defer that pass and retry after earlier work completes. Commit every command buffer
you reserve, even if you end up drawing nothing. See [submission timing](docs/performance.md#submission-timing).

Metal releases spare texture copies as new command buffers arrive and pages stop changing.
If you stop submitting work after a batch, call `trimTextureSpares()` to release the cache.
Pending draws keep the images they need. See [Metal texture memory](docs/performance.md#metal-texture-memory)
for limits, counters and benchmarks.

For Vulkan, submit the draw command buffer on the **same graphics queue** you pass in
`VulkanInitInfo`. Serialize access to that queue. At `endFrame()` the renderer submits pending
texture copies in one batch ahead of your draws. If `isValid()` returns false, discard the frame
and recreate the device. Wait for the host frame's fence before reusing its `frameIndex`.
See [Vulkan glyph uploads](docs/performance.md#vulkan-glyph-uploads) for measurements and tests.

`app/guitest` is a complete, small host built on GLFW; `graphics_gl.cpp`, `graphics_metal.mm`,
`graphics_vulkan.cpp` and `graphics_software.cpp` set each API up on its window (the software one
shows its buffer as one texture drawn with fixed-function OpenGL).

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
| `--renderer gl\|metal\|vulkan\|software` | Draw with this API (default `gl`); `--help` lists the ones the build has |
| `--data <dir>` | Use another data directory |
| `--scheme <name>` | Choose `default` (Material), `glass` or `classic` (bitmaps) |
| `--size <width> <height>` | Window size |
| `--layout <file>` | Show another layout from the data directory, e.g. `guitest/shop_demo.xml` (10 000 goods in a `VirtualList`) |
| `--frames <n>` | Exit after `n` frames; exit code 1 if the GUI logged an error |
| `--screenshot <file.png>` | Save the last frame |
| `--script <file>` | Replay input from a script, then exit; exit code 1 if a line failed |
| `--bench <n>` | Draw 60 warm-up frames and `n` timed ones with vsync off, then print frame times |
| `--no-vsync` | Do not wait for the display's refresh |
| `--still` | A GUI where almost nothing changes: the overlay off, one edit box with a blinking caret |
| `--moving-slider` | `--still` without the caret: the slider, its progress bar and its label change every frame |
| `--every-frame` | Draw and present every frame, even those that would look the same as the last |
| `--check-formats` | Draw a swatch of every texture format, read the colours back; exit code 1 if one is wrong |
| `--headless` | No window: the software renderer draws into memory until `--frames`, `--script` or a DevTools client ends the run; needs `--renderer software` |
| `--pixel-scale <s>` | With `--headless`: pixels per GUI unit (default 1; a window takes the display's) |
| `--devtools [port]` | Serve [DevTools](#devtools) on 127.0.0.1 (default port 9223, 0 for any free one) and print its address; a client can end the run, as closing the window does |
| `--devtools-token <t>` | With `--devtools`: clients must name the token in the URL (letters, digits and `-`, `.`, `_`, `~`) |
| `--devtools-hosted` | With `--devtools`: let the frontend Google hosts (`chrome-devtools-frontend.appspot.com`) connect |

`bin/data/guitest/controls.script` drives every control of the gallery and checks the result:

```bash
build/guitest --script guitest/controls.script
```

The script runs with every renderer:

```bash
build/guitest --renderer metal --script guitest/controls.script
build/guitest --renderer software --script guitest/controls.script
GAMEGUI_VULKAN_VALIDATION=1 build/guitest --renderer vulkan --script guitest/controls.script
```

With `GAMEGUI_VULKAN_VALIDATION=1` the sample loads the Khronos validation layer and fails if it
reports anything. With Homebrew's layer on macOS, also set
`DYLD_LIBRARY_PATH=$(brew --prefix)/lib` so the loader finds it.

A script line is one of `frames <n>`, `move|click|rclick|dblclick <x y | Window.Path [dx dy]>`,
`down|up [left|right|middle]`, `wheel <n>`, `key|keydown|keyup <name>`, `text <characters>`,
`compose [text]` (text an input method is composing; none ends it),
`touch down|move|up|cancel <x y | Window.Path [dx dy]>` (a finger),
`nav left|right|up|down|accept|cancel` (a gamepad), `lua <chunk>` (a failed chunk
fails the line), `shot <file.png>`, or a `#` comment. `keydown` and
`keyup` hold a modifier around other lines; the names `COMMAND` and `WORD` stand for the shortcut
and word modifiers of the platform the script runs on.

The unit tests run without a window or a GPU: `tests/script_test.cpp` loads the sample layout and
its scripts, `tests/resource_manager_test.cpp` checks the texture cache, and
`tests/software_renderer_test.cpp` checks the software device's coverage, fill rule, blending and
sampling pixel by pixel:

```bash
ctest --test-dir build -C Release --output-on-failure
```

CI builds and runs them on Linux (GCC), macOS (Clang) and Windows (MSVC). It replays the script
with OpenGL, Vulkan (Mesa's software drivers, under validation) and the software renderer on Linux,
and with Metal on macOS (its runners have no accelerated OpenGL to show the software renderer's
frames, so there it is checked by the tests alone). A second Linux job builds the tests with Clang's
AddressSanitizer and UndefinedBehaviorSanitizer and runs them; build the same way with
`-DGAMEGUI_SANITIZERS=address,undefined`.

gamegui's own code builds with a strict warning set (`gamegui_warnings()` in `CMakeLists.txt`;
`/W4` with MSVC), and the headers of the fetched libraries count as system headers. A warning
fails the build. To build past one, configure with
`-DGAMEGUI_WARNINGS_AS_ERRORS=OFF` or `--compile-no-warning-as-error`.

clang-format (`.clang-format`) and clang-tidy (`.clang-tidy`) check the lines each change adds or
edits, as [pre-commit](https://pre-commit.com) hooks and in CI's `Lint` job. Run
`pre-commit install` once per clone; [docs/contributing.md](docs/contributing.md) has the setup
and the checks.

## DevTools

The `guidevtools` server lets Chrome's DevTools inspect a running GUI over the Chrome DevTools
Protocol, and lets tests and agents drive it from outside. Start the sample with it:

```bash
build/guitest --devtools
```

It prints a `devtools://` address; paste it into Chrome's address bar.

![Chrome DevTools: the gallery's window tree in Elements, and the selected button's properties in Styles](docs/images/devtools-elements.png)

Elements shows the gallery's window tree, and Styles lists every property of the selected button.
Its text was edited there to "Edited".

<table>
  <tr>
    <td><img src="docs/images/devtools-highlight.png" alt="The button highlighted in the sample while its row is hovered in Elements" width="340"></td>
    <td><img src="docs/images/devtools-pick.png" alt="Pick mode: the check box under the pointer highlighted" width="340"></td>
  </tr>
  <tr>
    <td align="center">Hovering a row in Elements highlights its window</td>
    <td align="center">Pick mode highlights the window under the pointer; a click selects it</td>
  </tr>
</table>

![The Console with the Luau context: 1+1 gives 2](docs/images/devtools-console.png)

The Console evaluates Luau in the GUI's script state.

A test starts a headless sample in lockstep time, where the clock moves only in the steps the test
asks for, and asserts on what the GUI shows:

```python
from gamegui_devtools import launch   # tools/devtools on sys.path

with launch(["build/guitest", "--headless", "--renderer", "software", "--devtools", "0"]) as app:
    app.ui.time.lockstep()
    app.ui.click("path:TestWindow.TestButton")
    app.ui.expect("path:TestWindow.ButtonStatus").to_have_text("clicked 1 time(s)")
```

From the repository root, run the example tests, or check that the MCP server reaches a headless
sample (this one needs [uv](https://docs.astral.sh/uv/)):

```bash
GAMEGUI_GUITEST=build/guitest python3 -m unittest discover -s tests/devtools -v
uv run --no-project --with mcp python tools/devtools/mcp_check.py --launch -- build/guitest --headless --renderer software --devtools 0
```

[DevTools](docs/devtools.md) covers turning it on in a host, frame capture, security, lockstep,
the Python client, screenshot references and the MCP server, and the
[protocol reference](docs/devtools-protocol.md) lists the `GameGUI` methods.

## Scripting notes

Luau is close to Lua 5.1 but sandboxed: there is no `loadstring`, `io` or `os.execute`, and the GUI
removes `getfenv` and `setfenv`. The standard libraries and everything the GUI binds (`gui`, `render`,
`log`, the window classes) are read-only. Scripts share one environment: a global one script defines
(`Gallery = {}`) is seen by every handler, but a script cannot replace a built-in one, so
`string.upper = nil` or `FrameWindow = {}` is an error. A host that passes its own `lua_State` to
`gui::System` keeps it as it is; it can call `ScriptSystem::sandbox()` after its own setup. Handlers may
keep their own fields on a window (`this.counter = 1`). `gui:find` returns a plain window; cast it
to reach typed properties (`to_progress(gui:find("Bar")).progress = 0.5`). The bindings are in
`src/guilib/src/systemscript.cpp`, and the [scripting reference](docs/scripting.md) lists them.

## Repository layout

| Path | Contents |
| --- | --- |
| `src/guilib` | The widget library: windows, layout, input, fonts, scripting |
| `src/guiplatform` | Render devices: OpenGL 3.3 core (`src`), Metal (`metal`), Vulkan (`vulkan`), software (`software`), and the image decoding and quad layout they share (`common`) |
| `src/guidevtools` | The [DevTools](docs/devtools.md) server: WebSocket transport and the protocol's domains |
| `app/guitest` | Sample host application (GLFW) with input replay |
| `app/web` | The library's entry points for a WebAssembly build, which the playground runs |
| `bin/data` | Skins, fonts, base window templates and the sample layout |
| `tests` | Headless unit tests; `devtools`, the example tests that drive the sample through DevTools |
| `tools` | `benchmark.py`, which times every renderer a build has; `compare`, the comparison with LVGL and CEGUI ([performance](docs/performance.md)); `devtools`, the DevTools Python client and MCP server; `lint`, clang-format and clang-tidy on changed lines ([contributing](docs/contributing.md)) |
| `web` | The [site](https://bagobor.github.io/gamegui/): home page, playground and the script that builds them (see [the library in the browser](docs/web-playground.md)) |
| `docs` | [XML layout reference](docs/xml-reference.md), [window types](docs/window-types.md), [scripting](docs/scripting.md), [styles](docs/styles.md), [animation](docs/animation.md), [DevTools](docs/devtools.md) and its [protocol](docs/devtools-protocol.md), [performance](docs/performance.md), [contributing](docs/contributing.md) and README images |

## License

Licensed under either of the [Apache License, Version 2.0](LICENSE-APACHE) or the
[MIT license](LICENSE-MIT), at your option. The headers in `external/GL` keep their own licences.
The bundled DejaVu fonts are covered by `bin/data/font/DejaVu-LICENSE.txt`.

Layouts are solved by [Clay](https://github.com/nicbarker/clay) (zlib licence), downloaded at
configure time and compiled into `guilib` by `src/guilib/src/clay_shim.c`, which defines
`CLAY_IMPLEMENTATION`. An application that uses Clay itself must not define `CLAY_IMPLEMENTATION`
in a program that links `guilib` as well, or the linker sees Clay's functions twice.
