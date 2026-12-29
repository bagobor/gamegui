# Performance

How fast gamegui draws compared with [LVGL](https://github.com/lvgl/lvgl) and
[CEGUI](https://github.com/cegui/cegui), what was measured, and how to measure it again.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/performance-dark.svg">
  <img alt="Bar charts of milliseconds per frame for gamegui, LVGL and CEGUI in three cases: whole frame redrawn, a slider moved, nothing changed" src="images/performance.svg">
</picture>

In short, on one thread at 2048x1536:

- **Whole frame in software**: LVGL takes 2.36 ms, gamegui 3.63 ms with its default (Material) skin,
  1.54x LVGL. On a GPU gamegui rebuilds every window and draws the frame for 0.26–0.29 ms of the
  app's time.
- **A slider moved**: LVGL 0.09 ms, gamegui 0.17 ms on Metal and 0.30 ms in software (it repaints
  2.7% of the pixels), CEGUI 1.80 ms.
- **Nothing changed**: LVGL draws nothing, gamegui 0.06 ms on Metal and 0.08 ms in software (a caret
  blinks), CEGUI 0.91 ms.
- **CEGUI** builds its geometry quickly (0.16 ms for every window with its Null renderer), but its
  OpenGL 3 renderer uploads each piece of geometry separately: 24 ms to regenerate every window,
  1.8 ms for a slider.

## What was compared

| | Version | Drawing |
| --- | --- | --- |
| gamegui | master 6a418b79 (3 Dec 2026), after [#38](https://github.com/bagobor/gamegui/pull/38), [#41](https://github.com/bagobor/gamegui/pull/41) and [#42](https://github.com/bagobor/gamegui/pull/42) | software device; Metal, OpenGL 3.3, Vulkan (MoltenVK) |
| LVGL | 9.6.0 (80ca777), the latest release | its software renderer (`LV_DRAW_SW`), with and without NEON |
| CEGUI | 0.8.7, the latest release | OpenGL 3.2 core renderer, TaharezLook skin; Null renderer |

[#38](https://github.com/bagobor/gamegui/pull/38) made the software device fast (solid distance field fills, uniform skin texels, field tiles,
hidden pixels, a glyph coverage cache, NEON loops), and [#41](https://github.com/bagobor/gamegui/pull/41) added the window draw cache and
unchanged frames (see [Draw caches](../README.md#draw-caches) and
[Unchanged frames](../README.md#unchanged-frames)).

LVGL's GPU backends (NanoVG, OpenGL ES, VG-Lite and vendor 2D units) target embedded GPUs and were
not measured. CEGUI's master branch (the unreleased 1.0) has a different renderer and was not
measured either.

## The scene

All three draw the same scene: the guitest gallery without its `SkinFields` strip and `Layouts`
window, which the other two do not rebuild. `tools/compare/same_data.py` cuts them from
`bin/data`. That leaves three windows of controls (labels, buttons, check boxes, edit boxes, a
combo box, a slider, progress bars, a scroll bar and scroll pane, list boxes, markup text), a
context-menu hint and large text with outline, glow and shadow, in a 1024x768 window at 2x:
2048x1536 pixels.

<table>
  <tr>
    <td><img src="images/compare-gamegui.png" alt="The scene drawn by gamegui" width="270"></td>
    <td><img src="images/compare-lvgl.png" alt="The scene rebuilt with LVGL" width="270"></td>
    <td><img src="images/compare-cegui.png" alt="The scene rebuilt with CEGUI" width="270"></td>
  </tr>
  <tr>
    <td align="center">gamegui, Material skin</td>
    <td align="center">LVGL, default theme</td>
    <td align="center">CEGUI, TaharezLook</td>
  </tr>
</table>

`tools/compare/lvgl_bench.c` and `tools/compare/cegui_bench.cpp` rebuild it widget for widget, at
the same places and sizes, with each library's own look. The pictures differ, the work is
comparable:

- LVGL's bitmap fonts cannot outline text, so the glow and shadow are blurred copies of the label;
  gamegui draws real outline, glow and shadow. LVGL draws its theme's rounded corners and shadows
  with its own code and a shadow cache (`LV_DRAW_SW_SHADOW_CACHE_SIZE 64`).
- gamegui's default skin draws every control from distance field layers. Its classic skin is a
  bitmap skin, closer to TaharezLook; both are measured.
- CEGUI has no outline, glow or shadow text, shows the numeric field as a plain edit box (its
  Spinner needs a PCRE build), and its markup text has colours and an image but no bold, italic or
  links. TaharezLook draws each frame window through a texture of its own.

## How it was measured

On an Apple M5 MacBook Air (10 cores, 24 GB) with nothing else running (load average 3 before and
after). Release builds: gamegui with its CMake Release flags, LVGL with `-O3`, CEGUI with its own
Release build and the bench at `-O2`, all Apple clang for arm64.

`tools/compare/compare.sh` runs everything three times, taking turns so that background load hits
every program alike. Each run draws warm-up frames, then 150 timed frames (whole software frames)
or 300–500 (everything else). A number in the tables is the median frame of a run, and the lowest
of the three runs' medians.

The times are wall-clock time on the app's thread for the calls that make a frame, without the
present (the buffer swap, or copying a software frame to the window), which none of the libraries
controls:

- **gamegui**: `guitest --bench`; GUI update (`System::tick` and `System::draw`, which builds the
  quads) plus device draw (`RenderDevice::render()`: rasterising, or encoding the GPU commands).
- **LVGL**: `lv_timer_handler()` plus `lv_refr_now()` into an XRGB8888 frame buffer, `DIRECT`
  render mode, with a flush callback that does nothing.
- **CEGUI**: `injectTimePulse` plus the change, then `renderAllGUIContexts()`. The tables also give
  the thread's CPU time, as CEGUI's OpenGL calls spend some of the wall time waiting.

GPU time comes from timer queries (OpenGL), command buffer times (Metal) and timestamps (Vulkan).

### The three cases

| Case | gamegui | LVGL | CEGUI |
| --- | --- | --- | --- |
| Whole frame redrawn | software: every pixel painted (`GAMEGUI_SOFTWARE_KEEP=0`); GPU: every window rebuilt (`GAMEGUI_DRAW_CACHE=0`) | `lv_obj_invalidate(screen)` | `root->invalidate(true)`: every window's geometry regenerated |
| A slider moved | `guitest --moving-slider`: the slider, a progress bar and the percentage label change every frame | the same three widgets, `--mode slider` | the same, `--mode slider` |
| Nothing changed | `guitest --still`: nothing but a caret that blinks every half second | `--mode idle` | `--mode static` |

In the slider case LVGL and gamegui step through 0–100%, CEGUI alternates between 25% and 75%.
In every case gamegui still draws and presents each frame; an application that skips the frames
`System::draw()` reports unchanged spends only the GUI update on them.

## Results

Milliseconds per frame. "Same scene" unless it says "full gallery".

### Whole frame in software

| | 1 thread | 2 threads | 8 threads |
| --- | ---: | ---: | ---: |
| LVGL | 2.36 | | 0.89 (4.13 CPU) |
| LVGL with NEON | 2.13 | | 0.84 (3.80 CPU) |
| gamegui, Material skin | 3.63 | 1.99 | 1.11 |
| gamegui, classic skin | 4.01 | 2.42 | 1.57 |
| gamegui, Material skin, full gallery | 4.81 | | 1.35 |
| gamegui, classic skin, full gallery | 5.29 | | 1.88 |

On 8 threads the times are wall time; LVGL's draw units spend 3.8–4.1 ms of CPU among them for
their 0.9 ms. The software device's present (copying the frame into an OpenGL texture) took another
1.5 ms and is left out.

### Whole frame on a GPU

| | App's thread | GPU |
| --- | ---: | ---: |
| gamegui Metal, every window rebuilt, Material / classic | 0.29 / 0.47 | 1.07 / 0.74 |
| gamegui OpenGL, every window rebuilt, Material / classic | 0.26 / 0.41 | 0.98 / 1.00 |
| gamegui Vulkan, every window rebuilt, Material / classic | 0.26 / 0.50 | 1.07 / 0.70 |
| CEGUI OpenGL 3, every window regenerated | 24.42 (20.90 CPU) | 19.89 |
| same, frame windows drawn without textures (`--no-surfaces`) | 24.46 (20.78 CPU) | 0.18 |
| CEGUI Null renderer, every window regenerated | 0.16 | |

### A slider moved

| | App's thread | Repainted |
| --- | ---: | ---: |
| LVGL | 0.09 | |
| LVGL with NEON | 0.08 | |
| gamegui software, 1 thread, Material / classic | 0.30 / 0.33 | 2.73% / 2.12% |
| gamegui software, 8 threads, Material / classic | 0.22 / 0.30 | |
| gamegui Metal, Material / classic | 0.17 / 0.29 | |
| gamegui OpenGL, Material / classic | 0.23 / 0.30 | |
| gamegui Vulkan, Material / classic | 0.16 / 0.31 | |
| CEGUI OpenGL 3 | 1.80 (1.34 CPU) | |
| CEGUI Null renderer | 0.006 | |

### Nothing changed

| | App's thread | |
| --- | ---: | --- |
| LVGL | < 0.001 | nothing drawn |
| gamegui software, 1 thread, Material / classic | 0.08 / 0.19 | 0.10% of the pixels repainted |
| gamegui Metal, Material / classic | 0.06 / 0.14 | 98.8% of frames from kept vertices |
| gamegui OpenGL, Material / classic | 0.18 / 0.21 | 99.2–99.4% |
| gamegui Vulkan, Material / classic | 0.08 / 0.14 | 99.2% |
| CEGUI OpenGL 3 | 0.91 (0.10 CPU) | cached geometry and textures drawn again |
| CEGUI Null renderer | 0.002 | |

## Reading it

- **gamegui's software device is within 1.5x of LVGL on one thread** (3.63 against 2.36 ms, 1.7x
  LVGL's NEON build). Two threads are faster than LVGL's one; on eight it takes 1.25x LVGL's wall time.
- **On a GPU gamegui rebuilds and draws everything for 0.26–0.5 ms of the app's time**, less than a
  tenth of LVGL's software frame. The GPU then takes 0.7–1.1 ms for 2048x1536. The window cache
  pays off when windows do not change.
- **Small changes**: LVGL's dirty rectangles make a slider move cost 0.09 ms. gamegui's software
  device repaints the 32-pixel tiles the change touches (2.7% of the frame), and its GPU devices
  rebuild only the changed windows: 2x LVGL's time on Metal, 3.5x in software.
- **Nothing changed**: LVGL does nothing at all. gamegui repaints the caret's two tiles in software
  and draws kept vertices on a GPU, 0.06–0.2 ms; with frames skipped (`System::draw()` returning
  false) it spends only the update, 0.01–0.06 ms.
- **CEGUI's own work is fast** (0.16 ms to regenerate every window, 0.006 ms for the slider with
  the Null renderer). Its OpenGL 3 renderer is what costs: `OpenGL3GeometryBuffer` uploads its
  buffer on every `appendGeometry` (each image and text run), and on macOS, where OpenGL runs on
  Metal, each `glBufferSubData` flushes a command buffer. A profile puts 97% of the full-regeneration
  time there. Other platforms' drivers would pay less per upload, but it stays one upload per
  piece. TaharezLook's frame windows draw through textures, which costs 20 ms of GPU when they all
  change.

## Partial glyph atlas updates

The font packs fallback glyphs into single-channel A8 pages and emoji into RGBA8 pages.
When a new glyph fits on an existing page, the font passes the full CPU image and the bounds
of the changed texels to `Renderer::updateTextureRegion`. The full image gives each row its
stride and lets a backend rebuild the texture when necessary. Use the renderer entry point
to invalidate cached draws. Custom backends can keep the default full-image implementation.

- **OpenGL** uses `glTexSubImage2D` with the source page's row length. After a draw samples
  an A8 or RGBA8 page, the next edit switches to a second texture so the driver can finish
  reading the first one. Further edits before the next draw use the same texture. The host
  retains its texture binding, pixel-unpack buffer and unpack settings. Use `TextureOGL::bind`
  for each draw because the current OpenGL name can change.
- **Metal** writes with [`replaceRegion`](https://developer.apple.com/documentation/metal/mtltexture/replace%28region%3Amipmaplevel%3Awithbytes%3Abytesperrow%3A%29) when the texture has no outstanding GPU readers.
  A draw can still reference an earlier version, even within the same frame. In that case
  the renderer reuses an idle texture or fills a new one. By default it keeps up to `frames_in_flight`
  spare textures per edited page and recycles the list of readers after GPU completion.
- **Software** copies RGBA rows or expands A8 to white with the supplied alpha inside the
  rectangle. It invalidates cached alpha ranges and glyph coverage for that texture.
- **Vulkan** batches the copies ahead of the draw submission. See [Vulkan glyph uploads](#vulkan-glyph-uploads).

OpenGL and Metal track up to four changed rectangles per spare. They merge nearby edits when
the combined rectangle adds at most 25% padding. This keeps distant glyphs at a shelf wrap
separate. If all four slots are full, the next edit joins the rectangle that adds the least
extra area. The GUI's logical texture size excludes spare copies. To compare full replacements
on a particular driver, call `renderer.setPartialTextureUpdates(false)`. This affects updates
through that renderer. Direct calls to `Texture::updateRegion` still use the backend's own path.

### Tests and benchmarks

Build the tests in Release mode. For example,
from the repository root on macOS, run the following commands.

```sh
cmake -S . -B build/rel -DCMAKE_BUILD_TYPE=Release
cmake --build build/rel --parallel
ctest --test-dir build/rel -C Release -R 'upload_test|metal_.*test|software_renderer_test' --output-on-failure
for api in opengl metal software; do
  test_bin="build/rel/tests/${api}_upload_test"
  "$test_bin" --bench-full
  "$test_bin" --bench
  "$test_bin" --bench-glyphs bin/data
  "$test_bin" --bench-glyphs-full bin/data
  "$test_bin" --bench-stream bin/data
  "$test_bin" --bench-stream-full bin/data
done
build/rel/tests/opengl_upload_test --offscreen --bench
build/rel/tests/opengl_upload_test --offscreen --bench-full
```

Use the executables for the backends in your build. Metal needs an Apple device. The OpenGL
test uses GLFW from the sample build and a hidden core-profile window. On a headless Linux
host, use `xvfb-run -a` before the command. CTest reports a skip if the display or GPU
is unavailable. The software test uses one thread and no window.
Pass `--offscreen` first to draw OpenGL into an RGBA8 framebuffer instead of the hidden
window's back buffer. Both modes create the same GLFW context and use the same flush policy.

The tests compare pixels before and after overlapping edits, including an odd source stride,
changes between draws, and reuse across frames. They reject out-of-bounds edits and short
buffers. The OpenGL test also binds a pixel-unpack buffer and sets nondefault unpack values.
The software tests check that cached distance-field coverage changes after an edit.

`--bench-full` and `--bench` change one 16×16 block on each of two 256×256 pages per frame
for 256 frames after 16 warm-ups. The first replaces both pages. The second submits the
rectangles. `--bench-glyphs` draws 32 lines using the bundled fallback and emoji faces,
then draws the cached sequence for 1,024 frames. The preparation timer includes the CPU
pixel edits or text shaping, rasterization and quad generation. The frame mean also includes
drawing, synchronization and the final drain. The begin and end timers separate frame-slot
waits from submission costs. No mode presents to the display.

For a longer cold test, `--bench-stream` preloads 17 independent fonts. It uses one to warm
the pipeline, waits for that work to finish, then draws 32 lines with each of the 16 fresh
fonts, for 512 timed frames. Add `-full` to either glyph mode to force full-page replacements
in the same executable. The synthetic tests call the texture API directly.

For these three devices, `RenderDevice::textureUpdateStats()` counts full and regional writes
and their byte sizes, including initial images. The software counters measure input bytes
before A8 expansion. Metal counts the actual catch-up rectangles. These figures describe
how many bytes the renderer processed. They do not measure traffic on a GPU bus.

### Submission timing

The OpenGL and Metal upload benchmarks draw without presenting. Use `--batch 1` to submit
every pass as in the original measurements. Compare that with a bounded group of passes
for a throughput workload. Put `--offscreen` before `--batch` on OpenGL.

```sh
for n in 1 8; do
  build/rel/tests/opengl_upload_test --batch "$n" --bench
  build/rel/tests/opengl_upload_test --offscreen --batch "$n" --bench-stream bin/data
done
for n in 1 2; do
  build/rel/tests/metal_upload_test --batch "$n" --bench
  build/rel/tests/metal_upload_test --batch "$n" --bench-stream bin/data
done
```

Both accept 1 to 16 passes per batch. The OpenGL benchmark host flushes every eight passes
by default. A synchronous pixel read consumes pending work without a preceding `glFlush`.
At each measurement boundary the host calls `glFinish` and resets the count. This policy
bounds the interval between explicit flushes. The driver controls actual queue depth.
The OpenGL library issues no explicit flush. The desktop sample still swaps each presented
frame, so the throughput measurements do not predict window presentation latency.

The Metal benchmark host records two passes per command buffer by default, with at most
two command buffers in flight. It commits a partial batch before readback or the final wait.
During a benchmark it budgets one spare texture per pass per slot with
`setTextureSpareLimit`. This setting affects textures created after the call. A larger batch
can retain more texture memory, since later edits must preserve earlier draws.

In a Metal application, encode passes on one host thread. End each encoder before opening
the next. The first GUI draw on a command buffer reserves a slot. Other passes on the
same buffer append vertices there and keep earlier texture versions alive. An empty pass
needs no slot. If the host must avoid blocking, call `tryBeginFrame` to reserve up front
and draw only on success. Commit every accepted command buffer before waiting on more work.
The renderer releases each slot from its own [Metal completion handler](https://developer.apple.com/documentation/metal/mtlcommandbuffer/addcompletedhandler%28_%3A%29),
so buffers on separate queues can finish out of order.

The benchmark reports explicit flushes or command buffer counts and a separate final
drain time. The mean includes that drain. Per-pass percentiles exclude it. Metal slot waits
can occur inside a draw, so use `frameStats().waitNanoseconds` to distinguish them from
CPU preparation. Waiting remains necessary if the host saturates all slots and chooses
the blocking path.

### Metal texture memory

When a batch edits a page between draws, Metal needs the old pixels until those draws
finish. Previously each page kept its spare textures even after the last edit. A stream
that used one font at a time could leave every font holding a full set of spares.

The renderer now drops a page's spares after `frames_in_flight + 1` new command buffer
reservations without a region edit. Reading the page doesn't reset that count. Passes
sharing a reservation don't advance it. A pending draw keeps its own reference until
completion, so eviction never waits on the GPU.

- Call `trimTextureSpares()` when a batch ends and the host stops submitting work.
- Use `setTextureSpareIdleLimit(n)` to tune the interval for existing and new pages.
  Zero restores the previous retention policy. A longer interval can save a full upload
  when a page starts changing again while a draw still needs its previous image.
- Use `setTextureSpareLimit(0)` before creating textures to disable caching altogether.
  Neither setting limits the images needed by outstanding commands.

On the encoding thread, `textureMemoryStats()` reports live texture versions and bytes,
including images held by pending draws. Spare bytes are part of that total. Peak bytes
and allocation count cover the device's lifetime, including warm-up. For a stable snapshot,
wait for the last command on each queue to finish. The renderer sums Metal's
[`allocatedSize`](https://developer.apple.com/documentation/metal/mtlresource/allocatedsize)
for its textures and falls back to pixel payload size on older systems. These counts
exclude host render targets, buffers, CPU images and driver overhead.

```sh
metal=build/rel/tests/metal_upload_test
for batch in 1 2 4 8; do
  for policy in --keep-spares ''; do
    "$metal" $policy --batch "$batch" --bench-memory
    "$metal" $policy --batch "$batch" --bench-stream bin/data
    "$metal" $policy --batch "$batch" --bench
  done
done
```

`--bench-memory` holds 16 pairs of 256×256 A8 and RGBA8 pages. It edits one pair per
command and waits for completion before starting the next pair. On an Apple M5 with
four passes per command, the old policy kept 96 spares (16.50 MiB). The default kept
18 (3.09 MiB). Both allocated 128 images in total. Explicit trimming left just the
32 current images (5.50 MiB). The CTest case checks counts and bytes without timing
thresholds. The slot tests check pixel values across expiry and trimming.

The table shows medians of nine paired Release runs of the 512-pass glyph stream on
the same M5. Each cell compares `--keep-spares` with the default, in that order.
The test alternated which policy ran first. Live bytes were sampled after the final
wait with all 17 fonts alive. Uploaded MB count source bytes during the timed passes.

| Passes per command | Live MiB | Peak MiB | Uploaded MB | µs/pass including drain |
|---:|---:|---:|---:|---:|
| 1 | 17.53 → 6.38 | 17.53 → 6.72 | 19.28 → 19.29 | 167 → 186 |
| 2 | 27.66 → 6.91 | 27.66 → 7.86 | 30.51 → 30.47 | 122 → 119 |
| 4 | 45.95 → 7.97 | 45.95 → 10.33 | 50.48 → 50.45 | 93 → 82 |
| 8 | 81.81 → 10.09 | 81.81 → 14.23 | 85.18 → 85.22 | 67 → 80 |

Timings varied under load. At eight passes the default took longer in eight of nine
pairs. The synthetic benchmark kept editing the same two pages, so both policies
retained the same median storage at each batch size. For that workload, smaller
batches or a lower spare limit can reduce memory further.

### Submission measurements

On an Apple M5 running macOS, we compared the previous implementation (`fd0c702`), the
revised code with `--batch 1`, and the new throughput defaults. We ran 14 trials in shuffled
order with Apple Clang Release builds. The table gives the median of each run's mean time
per pass in microseconds, including the final drain. The machine was under heavy load.
Use the comparisons within this table, not the absolute times from earlier runs.

| Workload | Previous | One pass per submission | Grouped passes |
| --- | ---: | ---: | ---: |
| OpenGL hidden window, 256 synthetic edits | 468 | 476 | 114 |
| OpenGL hidden window, 512 glyph passes | 466 | 429 | 159 |
| Metal, 256 synthetic edits | 541 | 500 | 247 |
| Metal, 512 glyph passes | 1,375 | 1,019 | 896 |

For the OpenGL glyph stream, eight passes per batch cut explicit flushes from 512 to 64.
With the revised host, time inside `glFlush` fell from 301 to 54 µs per pass. The grouped
run finished faster than the one-pass control in all 14 pairs.

For Metal, we measured the old semaphore wait with the same nonblocking probe and timer
as the revised code. The median number of waits over 512 glyph passes fell from 237 to
209.5 with one pass per command and 98.5 with two. The corresponding wait time per pass
was 702, 494 and 357 µs. Two passes kept more texture versions live and increased median
total source bytes from 12.9 MB on the old build to 30.1 MB. Grouping beat the revised
one-pass control in 8 of 14 glyph-stream pairs. Choose a batch size using the target
driver, latency requirements and memory budget. For interactive applications, keep
presenting each frame.

After the load fell, we repeated seven trials on the same machine. The table below uses
the same units and includes the final drain. On the 512-pass stream, grouped OpenGL spent
26 µs per pass inside `glFlush` versus 196 µs for the revised one-pass control. The
corresponding Metal slot waits took 34 versus 81 µs per pass. These are throughput
measurements for draws without presentation. Grouping passes delays submission of the
first pass in each group.

| Workload | Previous | One pass per submission | Grouped passes |
| --- | ---: | ---: | ---: |
| OpenGL hidden window, 256 synthetic edits | 313 | 363 | 79 |
| OpenGL hidden window, 512 glyph passes | 249 | 284 | 108 |
| Metal, 256 synthetic edits | 183 | 152 | 90 |
| Metal, 512 glyph passes | 197 | 191 | 128 |

### Earlier atlas latency investigation (fd0c702)

The earlier windowed OpenGL and cold Metal slowdowns did not repeat consistently. To
separate CPU work from waiting, we ran the same benchmark harness against the renderers at
`4bf1abf` and the revised renderers. Each trial ran both versions and a full-replacement
control in shuffled order. The control used the revised renderer with partial updates off.
The table gives the median of each run's mean frame time in microseconds, including the final
GPU drain, on an Apple M5 with macOS and Apple Clang in Release mode.

| Workload | Trials | Full replacement | Previous regions | Revised regions |
| --- | ---: | ---: | ---: | ---: |
| OpenGL window, synthetic | 32 | 267 | 260 | 260 |
| OpenGL window, 512-frame stream | 11 | 226 | 241 | 240 |
| OpenGL offscreen, synthetic | 11 | 254 | 281 | 144 |
| OpenGL offscreen, 512-frame stream | 11 | 217 | 247 | 107 |
| Metal, 32 cold frames | 32 | 227 | 210 | 213 |
| Metal, 512-frame stream | 11 | 132 | 139 | 136 |
| Metal, synthetic | 11 | 131 | 117 | 118 |
| Metal, 1,024 cached frames | 32 | 95 | 104 | 109 |

On the OpenGL window target, alternating textures reduced median synthetic preparation
time from 182 to 3 µs. The median end-of-frame time rose from 29 to 211 µs. The window
still waited in `glFlush`. With an offscreen framebuffer, both workloads finished faster
in all 11 trials. The spare doubles synthetic region traffic from 320 to 640 KiB over
256 frames, against 80 MiB for full replacements. Allow one extra texture per edited page.

On Metal, the earlier implementation copied the gap between distant glyphs. Keeping
those edits separate cut synthetic region traffic from 1,285,120 to 655,360 bytes.
For 32 cold frames the median fell from 939,084 to 808,572 bytes. The median frame-start
time, including the wait for a free slot, was 136 µs with the revised code. Preparing
the glyphs took 18 µs. Metal timings varied across trials, including the cached runs
with zero texture writes. The measurements support lower transfer volume but do not
establish a consistent Metal frame-time improvement.

### Earlier partial update measurements (4bf1abf)

On an Apple M5 with macOS and Apple Clang in Release mode, we ran each case seven times
in rotating order. Each cell gives the median of that statistic across runs. The byte counts
cover an entire run. For the cold glyph control, we built a second executable with
`Renderer::updateTextureRegion` calling `texture->update(data, size, width, height, format)`
to force the full-image path. Both builds used the same benchmark and renderer settings.

| Renderer and workload | Full bytes | Partial bytes | Prepare p50, full → partial (µs) | Mean frame, full → partial (µs) |
| --- | ---: | ---: | ---: | ---: |
| OpenGL, synthetic | 83,886,080 | 327,680 | 175.12 → 189.54 | 279 → 340 |
| Metal, synthetic | 83,886,080 | 1,283,840 | 54.17 → 0.71 | 196 → 170 |
| Software, synthetic | 83,886,080 | 327,680 | 8.62 → 0.25 | 284 → 269 |
| OpenGL, cold glyphs | 8,650,752 | 404,068 | 459.54 → 457.67 | 668 → 603 |
| Metal, cold glyphs | 8,650,752 | 933,900 | 50.67 → 17.83 | 200 → 360 |
| Software, cold glyphs | 8,650,752 | 404,068 | 15.79 → 11.17 | 31 → 26 |

All three renderers wrote zero texture bytes over the 1,024 warm frames. The relative timings
varied with the workload. OpenGL spent more time on synthetic region edits on this machine.
Metal spent less CPU time preparing cold glyphs, but the frames took longer including GPU
waits. A follow-up with 15 alternating Metal trials measured 317 µs per frame for full
replacements and 352 µs for regions. Compare both timings on the target device before
estimating a frame budget. The regression tests check pixels and write counts without
imposing timing thresholds.

## Vulkan glyph uploads

Adding a new emoji or fallback character used to replace a whole texture and wait for a Vulkan
fence on the calling thread. A new page also took two transfers, one empty and one with glyphs.
On an Apple M5 with MoltenVK, a gallery replay changed one label 64 times, each time adding a
CJK character and an emoji. After startup, the old renderer submitted 122 transfers of
19,202,048 bytes in total. The new renderer sent 226,424 bytes in 64 submissions. The final
screenshots matched byte for byte. System fonts affect these counts.

The font now fills new pages before creating the texture. For later additions it tracks the
rectangle covering the glyphs it just packed. Vulkan copies those rows and keeps the image and
descriptor. If a draw in the current frame already uses that image, the renderer creates a
replacement so the recorded draw still sees its original pixels.

Vulkan keeps a snapshot of pending copies until `endFrame()` and reuses a mapped staging
buffer and a command buffer per frame slot. Each staging buffer retains its peak capacity
until device destruction. Submit the draws on the same graphics queue and wait for the frame
fence before reusing that slot. The renderer uses image barriers to order the transfers and
shader reads. See [Vulkan synchronization and submission order](https://docs.vulkan.org/spec/latest/chapters/synchronization.html#synchronization-submission-order).

### Run the tests and benchmarks

Use a Release build with Vulkan and tests enabled. The offscreen test needs a graphics queue
but no window or swapchain. CTest skips it when no Vulkan driver or graphics queue is available.
The CPU atlas test runs without Vulkan.

```sh
cmake -S . -B build/rel -DCMAKE_BUILD_TYPE=Release -DGAMEGUI_RENDERER_VULKAN=ON
cmake --build build/rel --target atlas_upload_test vulkan_upload_test --parallel
ctest --test-dir build/rel -R '^(atlas|vulkan)_upload_test$' --output-on-failure
build/rel/tests/vulkan_upload_test --bench-full
build/rel/tests/vulkan_upload_test --bench
build/rel/tests/vulkan_upload_test --bench-glyphs bin/data
```

The first two modes change a 16×16 block in each of two 256×256 textures (A8 and RGBA8)
for 256 frames after 16 warm-up frames. Both use the current batched renderer. `--bench-full`
replaces both images. `--bench` updates the two rectangles. On MoltenVK this test keeps
component swizzling off to exercise A8 expansion to RGBA. That gives 128 MiB versus 512 KiB
for the timed run. The region path allocated no new images or staging buffers during those frames.

`--bench-glyphs` draws 32 lines with the bundled DejaVu font as the emoji face and the test
CJK fallback. It repeats the sequence 32 times with the glyphs in cache. The first pass uploaded
604,276 bytes in 32 batches on this device. The next 1,024 frames uploaded nothing.

### Measurements

These are microseconds on an Apple M5, Apple Clang Release, MoltenVK, two frames in flight.
Each number is the median of that statistic across seven runs in rotating order. The baseline
used the same workloads with the original full-update API at `eb3f823`. The percentiles cover
the CPU work from the start of each update through submission of the draw. The last column
includes waiting for frame slots and draining the queue at the end of the run.

| Workload | CPU p50 | CPU p95 | CPU p99 | Mean µs/frame including waits |
| --- | ---: | ---: | ---: | ---: |
| Synthetic, original | 754 | 1,262 | 2,192 | 876 |
| Synthetic, batched full replacement | 203 | 297 | 396 | 302 |
| Synthetic, batched regions | 73 | 133 | 220 | 214 |
| Cold glyphs, original | 585 | 4,118 | 5,861 | 933 |
| Cold glyphs, batched regions | 112 | 773 | 1,845 | 450 |
| Warm glyphs, original | 44 | 94 | 137 | 191 |
| Warm glyphs, batched regions | 40 | 81 | 121 | 185 |

The cold workload took about half as long on this machine. Warm results varied with load.
An initial 32-frame warm run gave 206 µs before and 233 µs after, so the table uses the
longer warm workload. With 32 cold frames the cold p99 is the slowest frame of each run.
Use the copy and allocation counts for regression checks. Timing depends on the driver and
system load.

## Styles and animation

`style_bench` times the animator by itself, with no drawing: 10,000 panels, each with one running
track on `Backcolor`, and one `Animator::step`. Every track writes its property at every step, so
this is 10,000 colours worked out, compared with the value on the window, set through the
property's setter and read back.

| Scenario | One step or tick | |
| --- | ---: | --- |
| `tracks`: 10,000 tracks, linear | 0.34 ms | 34 ns a track |
| `tracks-eased`: the same with the standard curve | 2.53 ms | 253 ns a track; the Bezier curve is searched at every step |
| `idle`: 10,000 windows, no track, `System::tick` | 0.000002 ms | the same 2 ns with and without the animator in the library |

The medians of 200 runs on the Apple M5 above, with other work on the machine (load average 6 to
8); three runs of each agreed within 2%. A window that animates nothing pays one test in
`System::tick`: over two million idle ticks, with the windows' setup counted in, the library
with the animator retires under four more instructions a tick than the one before it.

The property table checks each property's value type once, when it first meets the property, and
keeps the accessor [cpp-props-nonintrusive](https://github.com/bagobor/cpp-props-nonintrusive)
binds to it (`bind_property`): a step sets and reads back with no type test. It made the linear
step 12% faster than the checked access before it (0.38 ms).

A linear easing returns the time itself. Every other Bezier is solved by 32 halvings at each
call, for a transition as for a track: that search is seven eighths of the eased step.

A window with no render-only property draws and takes the pointer through the code it had. Each
costs one test: a window tests one pointer when it draws, the renderer tests one when a quad is
queued, and a hit test asks the system once whether any window has `TransformInput`. A stress
harness kept outside this repository runs 22 scenes (still frames, text, pointer moves, clicks,
windows moved and resized, layouts loaded) against the library before the animator and after it.
Every scene queues the same quads, and the instructions a scene retires stay within 0.7% of the
library before; the two pointer scenes retire 1% fewer.

Three more scenarios time the style engine:

| Scenario | Time | |
| --- | ---: | --- |
| `state-flip`: 10,000 Buttons under a sheet with a `:hovered` rule, all hovered, one `updateStyles()` | 0.59 ms | 59 ns a window; the block for the new state is built once and shared |
| `unstyled-flip`: the same 10,000 flips with no sheet | 0.021 ms | 2 ns a flip: a window with no style data tests one pointer |
| `styled-load`: a generated layout of 4,001 windows loaded with a 200-rule sheet, then one flush | 2.87 ms | against 2.34 ms with no sheet: about 22% more |

The layout has 40 panels of 99 Buttons and Labels each; a third carry a class, and the sheet
names 50 of them by name. Every Button and Label matches at least one rule, so every window gets
style data, a match and an applied block: the worst case for a sheet of that size. Medians of
five runs of 50 loads; other builds ran on the machine (load average 4 to 11), and single runs
ranged from 19% to 26% more. The count of instructions is steadier: 64.6 million a load with the
sheet, 53.9 million without, 20% more, measured as the difference between 150 and 50 loads with
`/usr/bin/time -l`, so that setup cancels out. Each window's `<Area>` makes `Pos` and `Size`
own values, two marks a window; before `<Area>` counted, the load cost 16% more.

The goal was 10%; the engine misses it by about ten points. What it costs, per styled window:

- one `StyleData` allocation and its free;
- the property ids of its `<Properties>` names, looked up so that the layout's own values stay
  over the sheet's stateless rules (they wait in six inline slots and become entries only when a
  rule reaches the property);
- its match: windows of one class with the same classes share one, and the engine keeps it past
  the windows that used it, so a layout loaded again parses no declaration (up to 4,096 kinds of
  window, cleared when a sheet or a variable changes);
- one apply of the block, which writes only the properties whose value differs.

```sh
cmake --build build/rel --target style_bench
build/rel/tests/style_bench bin/data              # or: tracks, tracks-eased, idle, state-flip, unstyled-flip, styled-load
STYLE_BENCH_LOAD=styled STYLE_BENCH_LOADS=150 /usr/bin/time -l build/rel/tests/style_bench bin/data styled-load
```

`STYLE_BENCH_LOAD=styled` or `plain` runs one half of `styled-load`, and `STYLE_BENCH_LOADS` sets
the number of loads, for a counter such as `/usr/bin/time -l`.

## Measuring it again

You need the gamegui build, Git and a C compiler for LVGL; CEGUI is optional (the script skips what
it does not find).

```sh
cmake -S . -B build/rel -DCMAKE_BUILD_TYPE=Release && cmake --build build/rel
tools/compare/build_lvgl.sh                     # clones LVGL v9.6.0 into build/compare/lvgl
tools/compare/compare.sh > build/compare/raw.txt
tools/compare/results.py build/compare/raw.txt build/compare/results.json
tools/compare/chart.py build/compare/results.json docs/images --machine "your machine"
```

`lvgl_bench` and `cegui_bench` also take `--shot out.ppm` to save their
frame.

CEGUI 0.8.7 needs some help with today's tools. The published numbers used the `v0-8-7` tag with
two changes so CMake 4 configures it: the `cmake_policy(SET CMP0017/CMP0045 OLD)` lines in
`CMakeLists.txt` commented out, and the six `get_target_property(... TYPE)` existence checks in
`cmake/CEGUIMacros.cmake` turned into `if (TARGET ...)`. It was configured with
`-DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_CXX_STANDARD=11
-DGLM_H_PATH=<glm 0.9.9.8>`, the OpenGL 3 and Null renderers, Expat and STB, and no samples, PCRE,
Lua or Python, and installed with GLEW 2.2.0 into one prefix. Then:

```sh
CEGUI_PREFIX=<prefix> CEGUI_SRC=<cegui source> GLM=<glm> tools/compare/build_cegui.sh
```

On macOS CEGUI's libraries look for `@executable_path/../Frameworks`, so the script links
`build/Frameworks` to `<prefix>/lib`.

gamegui's own `tools/benchmark.py` times every renderer of a build on the whole gallery; the
[README](../README.md#performance) has its tables.
