# The library in the browser

The [site](https://bagobor.github.io/gamegui/) runs gamegui itself, not a copy of it: the library is
compiled to WebAssembly and draws with the software render device, so the pixels in the
[playground](https://bagobor.github.io/gamegui/playground/) are the ones a native build produces
with `--renderer software`.

## How a frame gets to the page

```text
page (web/assets/gamegui-view.js)            worker (web/assets/gamegui-worker.js)
  editor text, mouse, keys   ── messages ──>   app/web/playground.cpp
                                                 gui::System + RenderDeviceSoftware
  <canvas> putImageData      <── pixels ───      RGBA frame buffer
```

- `app/web/playground.cpp` is the whole native side: it creates the render device, the renderer
  and the `gui::System`, and exports a dozen C functions (`gg_init`, `gg_load`, `gg_frame`,
  `gg_mouse_move`, `gg_key` and so on).
- The data directory (`bin/data`: the skin, the fonts, the base templates and the test gallery) is
  packed into the build. Files the page sets with `gg_set_file` shadow it, which is how the layout
  in the editor reaches the library without a disk.
- The module runs in a worker, so a slow frame never holds up typing. The page asks for a frame on
  every animation frame, the worker draws it and hands the pixels back, and the page copies them to
  a 2D canvas. The buffer travels back and forth between the two instead of being allocated anew.
- The rasteriser runs on one thread: GitHub Pages cannot send the headers that shared memory
  between workers needs.

## Hot reload

Every edit, after a quarter of a second without typing, goes through these steps:

1. The page checks that the XML is well formed. If it is not, the line is marked and the preview
   keeps the last layout that loaded.
2. The layout and the script are sent to the worker, which calls
   `System::reset(false, true)` and loads the layout. That reset drops every window and starts the
   script state afresh, but keeps the fonts, imagesets and textures, so no glyph is rasterised
   twice. A reload takes a few milliseconds.
3. Whatever the library logged while loading shows in the log under the editor. A script error
   marks its line in `layout.lua`.
4. The page points out what the library skips without a word: an element under `<Children>` that
   is not a window type, and a `file` that does not exist.

A native application can reload the same way: watch the files, and call `reset(false, true)` and
`loadXml` when one changes.

## Building the site

The site needs the [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html)
(`emcmake` on the `PATH`), CMake and Python 3.

```sh
web/build.sh
python3 -m http.server --directory build/site 8000
```

`web/build.sh` compiles the `playground` target into `build/web`, then runs `web/build.py`, which
renders `README.md` and `docs/*.md` into pages, copies the playground, subsets the fonts and
fetches the editor ([CodeMirror 5](https://codemirror.net/5/), checked against a pinned hash).
The result in `build/site` is plain static files.

`.github/workflows/pages.yml` runs the same script: on a pull request it only builds, on `master`
it also publishes to GitHub Pages.

## Putting a layout on your own page

`GameGuiView` is a small ES module with no dependencies. Serve `gamegui-view.js` and
`gamegui-worker.js` next to each other, and the three `playground.*` files of the build somewhere
the page can fetch them.

```js
import { GameGuiView } from "./assets/gamegui-view.js";

const view = await GameGuiView.create(document.querySelector("canvas"), { engine: "engine/" });
view.setFile("my/layout.xml", xml);
view.setFile("my/layout.lua", lua);
const { ok, errors } = await view.load("my/layout.xml");
```

The canvas takes the size its CSS gives it; the GUI is laid out in CSS pixels and drawn at the
display's pixel density, up to two device pixels per CSS pixel.

## Limits

- No GPU: everything is drawn on the CPU, about 20 ms for a full 2048×1536 frame on a laptop.
- The preview needs WebAssembly with exception handling, which browsers have shipped since 2022.
- Text effects need a font's distance field, made a page of glyphs at a time the first time a font
  draws text with an effect. In the browser that takes about a second per font, once.
- The clipboard and file dialogs of the host are not connected.
