# Automatic layouts with Clay — design

Date: 2026-12-02. Status: reviewed against the code and Clay v0.14 source; corrections folded in.

## Intent

Every window in gamegui is placed by hand: an `<Area>x y w h</Area>` in parent
pixels, plus `Align`/`Stick` to keep a distance to a parent edge. Nothing
stretches, nothing measures its content, and a row of three buttons means three
hand-computed rectangles. The only automatic placement is `BaseList`'s
fixed-column stacking.

This change adds real layouts: a window can declare that it arranges its
children in a row or a column, with padding, gaps, alignment, and per-child
sizing (fixed, fit to content, grow to fill, percent of parent). The solver is
[Clay](https://github.com/nicbarker/clay) v0.14 (zlib licence, single header,
flexbox-like).

## Goals

- Any window type can be a layout container, switched on from XML or script.
- Row and column direction, padding, child gap, child alignment on both axes.
- Per-child width and height: fixed pixels, `fit`, `grow`, percent, each with
  optional min and max.
- Text controls (Label, Button, Checkbox) know their natural size, so `fit`
  works on them.
- Layouts nest, and re-solve when the container is resized, a child is added,
  removed, shown or hidden, or a fitted child's text changes.
- Existing XML and scripts keep working unchanged. A window with no layout
  properties behaves exactly as before.
- Builds on all current targets: GCC, Clang, MSVC, Emscripten; guilib stays
  C++17.

## Non-goals

- Grid layout and wrapping rows. Clay has neither. `BaseList` stays as it is.
- Drawing through Clay's render commands. gamegui keeps its own renderer;
  Clay only computes rectangles.
- Clay's scroll containers, floating elements, pointer handling, debug view,
  aspect ratio, borders, images.
- Text that re-wraps to the width a layout gives it (height-for-width). A
  fitted label measures as a single block at its natural width.
- Per-child cross-axis alignment override ("align-self"). Clay has none.
- Converting the existing gallery windows to layouts.

## Anti-goals

- A per-frame layout pass that costs something when nothing changed.
- Clay types leaking into gamegui's public headers.
- Raising guilib's language standard, or breaking the precompiled header, to
  include `clay.h` from C++.

## Constraints found in the code

- `WindowBase` (`src/guilib/src/window.h`) stores `Rect m_area` in parent
  pixels. There is no layout pass: `setArea`/`setSize` call `onSized()`, which
  runs `align()` and recurses into children. Absolute positions exist only at
  draw time.
- `clay.h` refuses to compile as C++ below C++20 (`#error "Clay requires C99,
  C++20, or MSVC"`). guilib is C++17 with a C++ precompiled header.
- Dependencies are fetched with `FetchContent` at pinned tags; the project
  already enables the C language.
- `FrameWindow` has no client area: children start at y≈40 to clear the
  title bar, and its template children (Close, Resize) are placed with `Stick`.
- `ScrollPane` listens for its target's `SizedEvent`, sent by `setSize` but not
  by `setArea`.
- `system.cpp`, `events.h` and `renderer.cpp` are cp1251. Edits there must
  preserve the encoding byte for byte outside the changed lines.

## Approaches

**A. Layout properties on every window, solved by Clay behind a C shim
(chosen).** `WindowBase` gains a small layout block. A window whose `Layout`
is `row` or `column` places its children; every window can carry `Width` and
`Height` rules that its parent's layout honours. A dirty flag defers the solve
to one flush per frame. Works with every existing type and template: a
`FrameWindow`, a `Panel` or a `ScrollPane` target becomes a layout container
by adding one property.

**B. Dedicated container widgets (`Row`, `Column`).** New registered types
that lay out their children; other windows stay untouched. Smaller change to
`WindowBase`, but a framed panel with a column inside needs a wrapper window
at every level, the child sizing rules still have to live on `WindowBase`, and
templates (`file=`) can't opt in. More XML for the same result.

**C. One Clay tree for the whole UI, rebuilt every frame, drawn from Clay's
render commands.** This is how Clay is meant to be used, and it is the wrong
fit: gamegui is retained, scripts hold window objects and set areas, and every
existing XML file would stop meaning what it says.

A wins because it reaches every window type with the least new surface and
leaves non-layout windows untouched.

## Design

### Model

Each window carries a `LayoutSpec` (plain struct, in a new `layout.h`):

| Field | Meaning | Default |
|---|---|---|
| `direction` | `None`, `Row`, `Column` — how this window places its children | `None` |
| `padding` | left, top, right, bottom, pixels | 0 |
| `gap` | pixels between children along the direction | 0 |
| `childAlign` | existing `Align` flags: `Left/HCenter/Right` and `Top/VCenter/Bottom` | left, top |
| `width`, `height` | `SizeRule` for this window inside its parent's layout | `Auto` |
| `ignore` | parent's layout skips this window | false |

`SizeRule` is `{ kind, value, min, max }` with kind one of:

- `Auto` — the default. Resolves to `Fit` for a window that is itself a layout
  container, and to `Fixed` at the window's current size for everything else.
  This is what lets an existing `base\button.xml` (70×28) drop into a row with
  no extra properties.
- `Fixed` — `value` pixels.
- `Fit` — content size: for a layout container, its children plus padding and
  gaps; for a leaf, `getPreferredSize()`.
- `Grow` — share the parent's leftover space.
- `Percent` — `value` in 0–100 of the parent's inner size (Clay's rule: after
  padding and gaps).

`min`/`max` clamp `Fit` and `Grow`; 0 means unset.

**Layout root.** A window with `direction != None` whose parent is not a
layout container (or that is `ignore`d by it). Each root is solved on its own.
The root's own `width`/`height` rule decides whether the layout may resize it:
`Auto`/`Fixed`/`Grow`/`Percent` on a root mean "keep the size I have" (its
`Area`, `Align` and `Stick` still place it); `Fit` on an axis means the root
resizes itself to its content on that axis, the way `BaseList` does.

**Which children take part.** A child is laid out unless it is invisible, has
`ignore` set, or has a non-zero `Stick`. The `Stick` rule is what keeps a
`FrameWindow`'s Close and Resize buttons where the template puts them.
Skipped children keep their `Area`/`Align`/`Stick` behaviour. A child that
does take part has its `Align` suppressed (`align()` returns early), because
the parent's `onSized` cascade would otherwise move it between solves.

`BaseList`, `ListBox` and `CategorizedList` place their own children, so they
cannot be layout containers: `Layout` on them is ignored with a logged
warning. They work as leaves, and because they resize themselves to their
content the parent layout follows (see "When layout runs"). Children are
placed in `m_children` order (creation order; note that `rise()` reorders
that list — a window with `DisableRise` unset inside a layout can change
place when clicked, so layout children that can take focus should not be
top-level-style windows. Documented, not solved).

**Insets.** `virtual Rect WindowBase::getLayoutInsets() const` returns zero;
`FrameWindow` overrides it to return its caption height on top. That height is
a local inside `FrameWindow::render` today and is factored into a helper both
use. Only the top is inset: frame windows have no side or bottom client
margin today and hand-placed children already ignore the border. Insets are added to the padding, so a column in a
frame window starts below the title bar without the author knowing the number.

**Natural size.** `virtual Size WindowBase::getPreferredSize()` returns
the current size. Only three classes measure text: `Label` returns its text extent (widest line
by `Font::getTextExtent`, lines × `getLineSpacing`); `Button` returns text
width plus horizontal padding and keeps its current height (templates set it
with `<Size>`, nothing stores a "template height"); `Checkbox` adds its box
width and spacing. Every other `Label` subclass (Editbox, Combobox,
ImageButton, Thumb, ScrollThumb, …) reports its current size. A null font or
empty text also falls back to the current size. `Font::getTextExtent` and
`Label::wideText()` are non-const, so `getPreferredSize()` is non-const too.
Exact padding numbers are the builder's to pick from how each control draws.

### XML

In `<Properties>`, in the existing child-element style:

```xml
<FrameWindow name="Settings" file="base\framewindow.xml">
    <Properties>
        <Area>20 20 320 240</Area>
        <Layout>column</Layout>              <!-- row | column | none -->
        <Padding>12</Padding>                <!-- one value, or "l t r b" -->
        <Gap>8</Gap>
        <ChildAlign>left | top</ChildAlign>  <!-- same words as Align, plus hcenter/vcenter -->
    </Properties>
    <Children>
        <Label name="Title" file="base\label.xml">
            <Properties><Text>Audio</Text><Width>grow</Width></Properties>
        </Label>
        <Panel name="Buttons">
            <Properties>
                <Layout>row</Layout><Gap>8</Gap>
                <Width>grow</Width>
                <ChildAlign>right | vcenter</ChildAlign>
            </Properties>
            <Children>
                <Button name="Ok" file="base\button.xml">
                    <Properties><Text>OK</Text><Width>fit 70</Width></Properties>
                </Button>
                <Button name="Cancel" file="base\button.xml">
                    <Properties><Text>Cancel</Text><Width>fit 70</Width></Properties>
                </Button>
            </Children>
        </Panel>
    </Children>
</FrameWindow>
```

`Width` / `Height` grammar: `<n>` (fixed), `fixed <n>`, `fit [min [max]]`,
`grow [min [max]]`, `<n>%`, `auto`. `LayoutIgnore` is `true`/`false`.
Parsing lives beside `StringToArea`/`StringToAlignment` in `utils.cpp` as free
functions returning success; `WindowBase::init` logs a warning and keeps the
default on failure.

A `Percent` child inside a parent that is `Fit` on the same axis counts as
zero when the parent is fitted and then overflows it. That is Clay's rule; it
is documented rather than rejected.

`Area` on a laid-out child still loads; its size is the `Auto` size and its
position is overwritten by the layout.

### When layout runs

- `WindowBase::invalidateLayout()` registers *this window* with `System` in a
  dirty list. Cheap and idempotent. The root is not resolved here: windows are
  built parentless (templates), `onChildAdd` fires before the child knows its
  parent, and properties load after attachment, so a root found now can be
  wrong by flush time.
- `System::updateLayouts()` resolves each dirty window to its current layout
  root, de-duplicates, solves each root and applies the result. It is called
  at the start of `System::draw()` and in `System::loadXml` after the loaded
  window is attached to its parent, and is public so applications, tests and
  scripts can force it. When the list is empty it does nothing. `On_Load`
  handlers therefore run before the first solve; a handler that needs solved
  rectangles calls `updateLayout()`.
- The flush is re-entrant-safe, copying the pattern `System::tick` uses for
  its subscriber list: index-based iteration, slots blanked rather than
  erased, `window_ptr`s held while a root is applied (script `On_Sized`
  handlers and `SizedEvent` listeners can destroy windows or dirty other
  roots). Roots dirtied during a flush are solved in the same call, up to 8
  passes; after that the rest wait for the next frame and a warning is logged.
  The list is also cleared in `onWindowDestroyed`, `reset()` and `~System`.
- Invalidation triggers:
  - a layout container's `onSized` when its size differs from the size it was
    last solved at (so dragging a frame window, which calls `setArea` on every
    mouse move, costs nothing);
  - a participating child's `onSized` when its size differs from the size the
    layout last gave it — this catches `BaseList` resizing itself, scripts
    setting `area`, and anything else outside the layout;
  - `Label::setText`/`appendText` (they write the height into `m_area`
    directly, with no `onSized`) and font changes;
  - child added or removed — `BaseList`, `ListBox` and `CategorizedList`
    override `onChildAdd`/`onChildRemove` without chaining today and are
    changed to chain;
  - `setVisible` when the value actually changes (it has no change check
    today), and `init` writing `m_visible`;
  - any layout setter; `resumeLayout()`.
- `suspendLayout()` on a container defers its solve: a window with a suspended
  container between it and its root (the root included) stays in the dirty
  list until `resumeLayout()`, and a root solve treats a suspended nested
  container as a leaf of its current size.
- Applying results goes through one internal path that sets `m_area`, then
  calls `onMoved()` and `onSized()` in that order (as `setArea` does) and
  sends `SizedEvent` when the size changed. An "applying" flag stops those
  notifications re-dirtying the root. Children whose rectangle did not change
  get no notification.

### The solver

`layout.cpp` (C++, in guilib) owns the walk; Clay sits behind a C shim so no
C++ file includes `clay.h`:

- `src/guilib/src/clay_shim.h` — plain C header, `extern "C"`, no Clay types:
  `gg_layout_begin(w, h, nodeCount)`, `gg_layout_open(index, const gg_layout_node*)`,
  `gg_layout_close()`, `gg_layout_end()`, `gg_layout_rect(index, float out[4])`,
  `gg_layout_shutdown()`. `gg_layout_node` is a flat struct of floats and small
  ints mirroring `LayoutSpec` after `Auto` has been resolved.
- `src/guilib/src/clay_shim.c` — compiled as C, defines `CLAY_IMPLEMENTATION`,
  includes `clay.h`, owns one lazily created Clay context and arena, maps
  `gg_layout_node` onto `Clay_ElementDeclaration` via `Clay__OpenElement` /
  `Clay__ConfigureOpenElement` / `Clay__CloseElement`, gives each element the
  id `Clay__HashString("gg", index, 0)` and reads results back with
  `Clay_GetElementData`. Clay errors are forwarded through a callback the C++
  side routes to `System::logEvent`.
- Capacity: the context starts small (1024 elements, not Clay's default 8192,
  which costs about 3.5 MB). Clay does not report element overflow — it sets
  a flag, skips the final layout and leaves stale rectangles — so the C++ side
  counts the nodes first and passes the count to `gg_layout_begin(w, h,
  nodeCount)`, which grows the context (doubling until `nodeCount + 2` fits)
  before the solve: `Clay_SetMaxElementCount`, `Clay_MinMemorySize`, allocate,
  `Clay_Initialize`, then free the old arena.
- `gg_layout_rect` returns false when Clay did not find the element; the C++
  side then leaves that window alone and logs once.
- Padding and gap are `uint16_t` in Clay: values are rounded and clamped to
  0–65535. Percent is passed as 0–1.
- Clay's symbols are all external with no prefix option. An application that
  links guilib and also embeds Clay itself gets duplicate symbols; documented
  as a known limit.
- One context is shared by all `System` instances; layout is single-threaded
  and each solve is begin-to-end with no state carried between solves.

The walk for one root: resolve the root's size (fixed axes use its current
size, `Fit` axes get an unbounded Clay `FIT`), then depth-first over
participating children — a container child opens an element and recurses, a
leaf opens and closes one with its resolved rule (`Fit` on a leaf becomes
`FIXED(getPreferredSize())` clamped by min/max; no Clay text elements and no
measure callback are used). After `gg_layout_end`, rectangles come back in
root-relative pixels and are converted to parent-relative `Area`s by
subtracting the parent's rectangle, then rounded to whole pixels.

A child that is not a layout container but has its own children (a `Panel`
full of hand-placed controls) is a leaf: its inside is untouched and reacts
through the normal `onSized` cascade.

### Script API

On `BaseWindow` in `systemscript.cpp`, matching the existing property style:

- `layout` (string: `"none"`, `"row"`, `"column"`), `gap` (number),
  `padding` (Rect), `childAlign` (string, same words as XML),
  `layoutWidth`, `layoutHeight` (strings in the XML grammar),
  `layoutIgnore` (bool).
- `updateLayout()` on a window — solve its root now.
- `preferredSize` (read-only Size).

Reading `area` from a script right after changing a layout property returns
the old rectangle until `updateLayout()` or the next frame. Documented.

### Build

- `FetchContent` Clay at tag `v0.14`, header only, using the same
  `SOURCE_SUBDIR` trick as LuaBridge3 so Clay's own CMake (needs 3.27, builds
  examples) never runs. The include directory is PRIVATE to guilib.
- `clay_shim.c` added to `guilib` explicitly (the glob only takes C++), with
  `SKIP_PRECOMPILE_HEADERS ON`, C99, and warnings relaxed for that one file if
  Clay trips `-Wall`/`/W4`.
- Emscripten: plain C, no extra flags. Do not define `CLAY_WASM`.

### Tests and docs

- `tests/layout_test.cpp`, a ctest on the null device like `script_test`
  (whose null device, filesystem and log move from an anonymous namespace
  into a shared `tests/test_support.h`):
  parser cases for the size grammar; row and column with fixed, grow and
  percent children; padding, gap and each alignment; nested containers; a
  fit root; min/max clamps; hidden, ignored and sticked children skipped;
  re-solve on resize, on `setVisible`, on add/remove and on `setText`;
  `FrameWindow` insets; a `ScrollPane` whose target is a fit column; an
  unchanged non-layout window; more than 1024 elements (capacity growth).
- Shim-level test of the same solver through `clay_shim.h` alone.
- `script_test`: a few Luau assertions on the new properties.
- Gallery: one new "Layouts" frame window in `bin/data/guitest/test.xml`,
  resizable, built only from layout properties, with a `shot` step in
  `controls.script`.
- Playground: `web/playground/schema.json` gains the new property names; one
  new example in `web/playground/examples/`.
- Docs: a "Layouts" section in `docs/xml-reference.md`, the script properties
  in `docs/scripting.md`, a README mention, Clay in the licence/credits list.

## Decisions made here, open to correction

1. Property names `Layout`, `Padding`, `Gap`, `ChildAlign`, `Width`,
   `Height`, `LayoutIgnore`.
2. `Auto` sizing (fixed at current size for leaves, fit for containers).
3. Sticked children are skipped automatically.
4. Leaves are sized by gamegui, not by Clay text measurement.
5. Deferred solve with a public `updateLayouts()`, not eager on every setter.
6. Clay fetched at a pinned tag rather than vendored.
7. Design and plan documents live in `docs/design/`.

## Left to the builder

- Exact padding constants in `getPreferredSize()` for Button and Checkbox.
- Whether the dirty list holds raw pointers with removal in the destructor or
  weak handles, following what `System` does elsewhere.
- Names and file split inside `layout.cpp`, as long as `clay.h` stays out of
  C++ and `window.h` gains no Clay include.
