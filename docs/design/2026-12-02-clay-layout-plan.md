# Clay Layouts Implementation Plan

> **For agentic workers:** implement task by task, in order. Each task ends
> with a green build, green `ctest`, and one commit. Steps use checkbox
> (`- [ ]`) syntax for tracking.

**Goal:** any gamegui window can lay out its children in a row or column
(padding, gap, alignment, fixed/fit/grow/percent sizing), solved by Clay v0.14.

**Architecture:** `WindowBase` carries a `LayoutSpec`. Dirty windows are
queued in `System`; `System::updateLayouts()` resolves them to layout roots,
walks each root's subtree into Clay through a plain-C shim, and writes the
resulting rectangles back as `Area`s. No C++ file includes `clay.h`.

**Tech stack:** C++17 (guilib), C99 (shim), CMake 3.24 FetchContent, Clay
v0.14, Luau + LuaBridge3 bindings, ctest.

**Spec:** `docs/design/2026-12-02-clay-layout-design.md` — read it first; it
holds the behaviour rules this plan does not repeat.

## Global Constraints

- guilib stays C++17. `clay.h` is included only by `src/guilib/src/clay_shim.c`.
- No Clay type or include in any gamegui header; the shim header
  `clay_shim.h` uses only C scalars and plain structs.
- A window with `direction == None`, default size rules and a non-layout
  parent must behave exactly as before. `script_test` and the
  `guitest --script guitest/controls.script` replay must stay green unchanged
  (apart from additions).
- `src/guilib/src/system.cpp`, `events.h` and `renderer.cpp` are cp1251. Edit
  them with byte-preserving tools only (e.g. Python reading/writing
  `encoding="cp1251"`, or `perl -pi`), and check `git diff --stat` shows only
  the lines you meant. Never let an editor re-save them as UTF-8.
- Tabs for indentation, existing brace style, existing naming (`m_` members,
  camelCase methods).
- Dependencies come from `FetchContent` at pinned tags. Clay: tag `v0.14`.
- Commits: plain messages, the user's git identity only. No `Co-Authored-By`
  lines and no tool attribution. Do not commit `build/`.
- Build and test (from the worktree root):
  `cmake -S . -B build/layout -DCMAKE_BUILD_TYPE=Release && cmake --build build/layout -j8 && ctest --test-dir build/layout --output-on-failure`

## Review Focus

1. A window destroyed (from script, in `On_Sized`) while its root is being
   applied — no use-after-free, flush completes.
2. A layout root that is never attached, or is re-parented between
   invalidate and flush — solved against its current root, no crash.
3. Zero-size and negative leftover space (children wider than the container,
   empty container, container of size 0) — no NaN areas, no assert; children
   overflow or collapse as Clay decides.
4. More elements than the Clay context holds (1500 children) — capacity grows
   before the solve; rectangles are correct, not stale.
5. Two `System` instances alive at once, each solving — results do not bleed
   between them.

Each has a named test in the task that owns the code (tasks 1, 3, 4).

---

### Task 1: Clay dependency and the C shim

**Files:**
- Modify: `CMakeLists.txt` (FetchContent block near LuaBridge3; `guilib` target; tests section)
- Create: `src/guilib/src/clay_shim.h`, `src/guilib/src/clay_shim.c`
- Test: `tests/clay_shim_test.cpp` (ctest name `clay_shim_test`)

**Interfaces — produces** (`clay_shim.h`, C linkage, include-able from C and C++17):

```c
enum { GG_SIZE_FIT = 0, GG_SIZE_GROW = 1, GG_SIZE_PERCENT = 2, GG_SIZE_FIXED = 3 };
enum { GG_DIR_ROW = 0, GG_DIR_COLUMN = 1 };
enum { GG_ALIGN_START = 0, GG_ALIGN_END = 1, GG_ALIGN_CENTER = 2 };

typedef struct gg_layout_axis {
	int   kind;      /* GG_SIZE_* */
	float value;     /* FIXED: pixels; PERCENT: 0..1 */
	float min, max;  /* FIT/GROW clamps; 0 = unset */
} gg_layout_axis;

typedef struct gg_layout_node {
	gg_layout_axis width, height;
	float padLeft, padTop, padRight, padBottom;
	float gap;
	int   direction;      /* GG_DIR_* */
	int   alignX, alignY; /* GG_ALIGN_* */
} gg_layout_node;

typedef void (*gg_layout_error_fn)(const char* text, int length, void* user);

void gg_layout_set_error_handler(gg_layout_error_fn fn, void* user);
/* nodeCount = number of gg_layout_open calls that will follow. Grows the
   context first if needed. Returns 0 on allocation failure. */
int  gg_layout_begin(float width, float height, int nodeCount);
void gg_layout_open(int index, const gg_layout_node* node); /* index unique per solve, >= 0 */
void gg_layout_close(void);
void gg_layout_end(void);
/* out = x, y, w, h relative to the layout origin. Returns 0 if not found. */
int  gg_layout_rect(int index, float out[4]);
int  gg_layout_capacity(void);   /* current max element count, for tests */
void gg_layout_shutdown(void);   /* frees the context; next begin re-creates it */
```

- [ ] **Step 1: CMake.** FetchContent `clay` from
  `https://github.com/nicbarker/clay.git` tag `v0.14` with a `SOURCE_SUBDIR`
  that has no CMakeLists (copy how `luabridge3` is declared at
  `CMakeLists.txt:~151`). Add `src/guilib/src/clay_shim.c` and `.h` to
  `guilib` explicitly; `target_include_directories(guilib PRIVATE ${clay_SOURCE_DIR})`;
  on the `.c` file set `SKIP_PRECOMPILE_HEADERS ON`, C standard 99, and
  relaxed warnings (`-w` / `/w`). Add `clay_shim_test` linking `guilib`.
- [ ] **Step 2: Write `tests/clay_shim_test.cpp`** (plain `main`, prints
  `FAIL: …` and returns 1 on any failed check, like the other tests). Cases:
  - `row_fixed_and_grow`: root 300×100 FIXED row, pad 10 all sides, gap 5;
    children A FIXED 50×20, B GROW×FIXED 20, C FIXED 50×20 →
    A = (10,10,50,20), B = (65,10,170,20), C = (240,10,50,20).
  - `column_center`: root 200×200 FIXED column, alignX CENTER, alignY CENTER,
    one child FIXED 100×40 → (50,80,100,40).
  - `fit_root`: `gg_layout_begin(0,0,…)`; root FIT×FIT row, pad 4, gap 2,
    children FIXED 30×10 and 20×16 → root = (0,0,60,24).
  - `percent`: root 200×50 FIXED row, children PERCENT 0.25 and GROW →
    widths 50 and 150.
  - `min_max`: root 400×50 row, child GROW max 120 → width 120; root 40×50
    row, child FIT-with-fixed-inner (container FIT min 80 holding FIXED 30) →
    width 80.
  - `nested`: row holding a column holding two FIXED leaves; inner rects are
    root-relative.
  - `capacity_grows` (Review Focus 4): a column of 1500 FIXED 10×2 children
    under a FIT root; `gg_layout_capacity()` ≥ 1502 afterwards; child 1499 is
    at y = 2998; root height 3000.
  - `reuse_across_solves`: two solves back to back with the same indices and
    different sizes return the second solve's rectangles.
  - `not_found`: `gg_layout_rect(9999, out)` returns 0.
  - `shutdown_restart`: shutdown, then a solve works again.
  - `overflow_no_nan` (Review Focus 3): root 20×20 row with two FIXED 50×50
    children, and a root 0×0 with one GROW child — all outputs finite.
- [ ] **Step 3: Run** the build; expect link failure (shim missing).
- [ ] **Step 4: Implement `clay_shim.c`.** `#define CLAY_IMPLEMENTATION`,
  include `clay.h`. One static context + malloc'd arena, created on first
  `begin` at 1024 elements. Growth when `nodeCount + 2 > capacity`: double
  until it fits, `Clay_SetMaxElementCount`, `Clay_MinMemorySize`, malloc,
  `Clay_Initialize`, then free the old arena. Elements via
  `Clay__OpenElement()` + `Clay__ConfigureOpenElement(decl)` with
  `decl.id = Clay__HashString((Clay_String){ .length = 2, .chars = "gg" }, (uint32_t)index, 0)`;
  `gg_layout_rect` uses the same id with `Clay_GetElementData`. `begin` calls
  `Clay_SetCurrentContext`, `Clay_SetLayoutDimensions`, `Clay_BeginLayout`;
  `end` calls `Clay_EndLayout` (pass `0.f` only if the v0.14 signature takes a
  delta time — check the header). Padding and gap: round, clamp to 0..65535.
  min/max of 0 map to Clay's "unset" (max → omit so Clay uses its maximum).
  Clay errors go to the registered handler.
- [ ] **Step 5: Run** build + `ctest`; all tests green including the existing three.
- [ ] **Step 6: Commit** — `Add Clay v0.14 behind a C shim`.

---

### Task 2: Layout types, the size grammar, shared test support

**Files:**
- Create: `src/guilib/src/layout.h`
- Modify: `src/guilib/src/utils.h`, `src/guilib/src/utils.cpp`
- Create: `tests/test_support.h` (moved out of `tests/script_test.cpp`); modify `tests/script_test.cpp` to include it
- Create: `tests/layout_test.cpp`; modify `CMakeLists.txt` (ctest `layout_test`, same argument as `script_test`: the `bin/data` directory)

**Interfaces — produces:**

```cpp
// layout.h, namespace gui
enum LayoutDirection { LayoutNone, LayoutRow, LayoutColumn };
struct SizeRule {
	enum Kind { Auto, Fixed, Fit, Grow, Percent };
	Kind  kind = Auto;
	float value = 0.f;   // Fixed: pixels; Percent: 0..100
	float min = 0.f, max = 0.f;  // 0 = unset
	bool operator==(const SizeRule&) const; bool operator!=(const SizeRule&) const;
};
struct LayoutSpec {
	LayoutDirection direction = LayoutNone;
	Rect  padding = Rect(0,0,0,0);   // m_left/m_top/m_right/m_bottom used as four insets
	float gap = 0.f;
	unsigned int childAlign = Left | Top;   // Align flags
	SizeRule width, height;
	bool ignore = false;
};

// utils.h, namespace gui — all return false and leave `out` untouched on bad input
bool StringToSizeRule(const std::string& s, SizeRule& out);
std::string SizeRuleToString(const SizeRule& r);
bool StringToLayoutDirection(const std::string& s, LayoutDirection& out);
std::string LayoutDirectionToString(LayoutDirection d);
bool StringToPadding(const std::string& s, Rect& out);   // "8" or "l t r b"
```

`tests/test_support.h` exposes what `script_test.cpp` keeps in its anonymous
namespace today — `CollectingLog`, `NullDevice`, `DiskFilesystem` — unchanged,
`inline`/header-only, plus a tiny `CHECK(cond, "name")` helper that prints
`FAIL: name` and counts failures.

- [ ] **Step 1: Move the test support** into `tests/test_support.h`; build;
  `script_test` still passes.
- [ ] **Step 2: Write parser tests** in `tests/layout_test.cpp`
  (`test_parsers()`), case-insensitive, whitespace-tolerant:
  `"120"`→Fixed 120; `"fixed 40"`→Fixed 40; `"fit"`→Fit; `"fit 70"`→Fit min 70;
  `"fit 70 200"`→min 70 max 200; `"grow"`; `"grow 100 300"`; `"25%"`→Percent 25;
  `" 50 % "`→Percent 50; `"auto"`→Auto; failures: `""`, `"wide"`, `"-5"`,
  `"120%"`, `"fit x"`, `"grow 300 100"` (min > max). Round trip:
  `SizeRuleToString` of each parsed rule parses back equal. Direction:
  `row`, `column`, `none`, `Row`; failure `"grid"`. Padding: `"8"`→8,8,8,8;
  `"1 2 3 4"`; failures `"1 2"`, `"a"`, `"-1"`.
- [ ] **Step 3: Run**; expect compile failure.
- [ ] **Step 4: Implement** `layout.h` and the parsers.
- [ ] **Step 5: Run** build + `ctest`; green.
- [ ] **Step 6: Commit** — `Layout spec types and their XML grammar`.

---

### Task 3: Layout state on windows, the solver, explicit flush

After this task a tree loaded from XML is laid out when
`System::updateLayouts()` is called. Automatic invalidation is Task 4.

**Files:**
- Modify: `src/guilib/src/window.h`, `window.cpp` (members, accessors, `init`, `align()` suppression)
- Create: `src/guilib/src/layout.cpp` (solver; declare its entry point in `layout.h`)
- Modify: `src/guilib/src/system.h`, `system.cpp` (cp1251!) — dirty list, `updateLayouts`
- Test: `tests/layout_test.cpp`; test XML under `bin/data/guitest/layout/` (small files, one per scenario or one file with several roots)

**Interfaces — consumes:** Task 1 shim API; Task 2 types and parsers.

**Interfaces — produces:**

```cpp
// WindowBase (window.h)
const LayoutSpec& getLayoutSpec() const;
void setLayoutSpec(const LayoutSpec& spec);         // invalidates
void setLayoutDirection(LayoutDirection d);  LayoutDirection getLayoutDirection() const;
void setLayoutGap(float gap);                float getLayoutGap() const;
void setLayoutPadding(const Rect& p);        Rect getLayoutPadding() const;
void setChildAlign(unsigned int flags);      unsigned int getChildAlign() const;
void setLayoutWidth(const SizeRule& r);      const SizeRule& getLayoutWidth() const;
void setLayoutHeight(const SizeRule& r);     const SizeRule& getLayoutHeight() const;
void setLayoutIgnore(bool ignore);           bool getLayoutIgnore() const;

bool isLayoutContainer() const;      // direction != None && canBeLayoutContainer()
bool isLaidOutByParent() const;      // parent is a container, visible, !ignore, m_stick == 0
WindowBase* getLayoutRoot();         // topmost container reached while isLaidOutByParent(); nullptr if none
void invalidateLayout();             // queue this window in System
void updateLayout();                 // invalidate + System::updateLayouts()

virtual bool canBeLayoutContainer() const { return true; }
virtual Rect getLayoutInsets() const;        // base: zeros
virtual Size getPreferredSize();             // base: current size

// System (system.h)
void invalidateLayout(WindowBase* wnd);
void updateLayouts();
bool isApplyingLayout() const;

// layout.h
// Solves one root and applies the rectangles. Returns false if the shim failed.
bool SolveLayout(WindowBase& root, System& sys);
```

XML read in `WindowBase::init`: `Layout`, `Padding`, `Gap`, `ChildAlign`
(via the existing `StringToAlignment`), `Width`, `Height`, `LayoutIgnore`.
A failed parse logs a warning through the system log naming the window and
the property, and keeps the default.

Solver rules (spec sections "Model" and "The solver"): count participating
nodes first; root axis is `FIT` only when its rule is `Fit`, otherwise
`FIXED` at its current size and that size is passed to `gg_layout_begin`;
`Auto` → `Fit` for containers, `Fixed(current)` for leaves; leaf `Fit` →
`FIXED(getPreferredSize())` clamped by min/max; `Percent` → value/100;
insets added to padding; `childAlign` → `alignX`/`alignY` (HCenter/VCenter →
CENTER, Right/Bottom → END). Results: parent-relative (child rect minus
parent rect), rounded to whole pixels, applied through one private
`WindowBase` method that sets `m_area`, calls `onMoved()` then `onSized()`,
and sends `events::SizedEvent` when the size changed — only for windows
whose rectangle changed. A `Fit` root gets its size set the same way; its
position is left alone. `System::isApplyingLayout()` is true for the
duration. `align()` returns early when `isLaidOutByParent()`.

`System::updateLayouts()` in this task: resolve each queued window to
`getLayoutRoot()` (or itself if it is a container), de-duplicate, solve.
Use the index-based, slot-blanking iteration that `System::tick` uses
(`system.cpp:~793`), holding a `window_ptr` to the root during the solve;
up to 8 passes for roots queued during the flush, then log a warning.
Clear the list in `onWindowDestroyed` (remove that window), `reset()` and
`~System`. Route shim errors to `logEvent`.

- [ ] **Step 1: Write tests** (each loads XML with `system.loadXml`, calls
  `system.updateLayouts()`, then checks `find("Name")->getArea()`):
  - `row_basic`: Panel `Area 0 0 300 100`, row, `Padding 10`, `Gap 5`;
    children `WindowBase` A `Area 0 0 50 20`, B `Width grow` + `Area 0 0 1 20`,
    C `Area 0 0 50 20` → A (10,10,50,20), B (65,10,170,20), C (240,10,50,20)
    as left, top, width, height.
  - `column_align`: 200×200 column, `ChildAlign hcenter | vcenter`, child
    100×40 → at (50,80).
  - `child_align_right_bottom`: row 200×100, `ChildAlign right | bottom`, child
    40×30 → at (160,70).
  - `nested_parent_relative`: column (pad 10) holding a row Panel (`Width grow`,
    pad 4) holding leaf 20×20 → row at (10,10) and leaf `getArea()` at (4,4).
  - `fit_root`: Panel `Area 30 40 1 1`, row, `Width fit`, `Height fit`,
    `Padding 4`, `Gap 2`, children 30×10 and 20×16 → area left/top stay 30/40,
    size 60×24.
  - `percent_and_minmax`: row 400 wide, children `Width 25%`, `Width grow 0 120`,
    `Width grow` → widths 100, 120, 180.
  - `skips`: row with an invisible child (`Visible false`), a `LayoutIgnore true`
    child at `Area 77 66 10 10`, a `Stick` child, and two normal children →
    the two normal children are adjacent from the padding edge; the ignored
    child still has area 77,66.
  - `auto_container_fits`: row containing a column Panel with no `Width` →
    the Panel's size equals its content.
  - `leaf_with_children_untouched`: a non-layout Panel leaf with a hand-placed
    child at `Area 5 6 10 10` inside a row → the grandchild's area is unchanged.
  - `non_layout_tree_untouched`: load `guitest/test.xml`, record every window's
    area, `updateLayouts()`, compare — identical; the dirty list was empty.
  - `align_suppressed`: a laid-out child with `<Align>right</Align>`; resize
    the parent with `setSize`, `updateLayouts()` → child is where the layout
    put it.
  - `bad_property_logs`: `<Width>wide</Width>` → a warning in `CollectingLog`,
    rule stays Auto. (Make `CollectingLog` distinguish warnings from errors if
    it does not already.)
  - `zero_and_overflow` (Review Focus 3): container `Area 0 0 0 0` with a grow
    child; container 20×20 with two 50×50 children — areas finite, no assert.
  - `two_systems` (Review Focus 5): two `gui::System` objects, each loads a
    different layout, flush A, flush B, flush A again after a resize — each
    tree has its own correct rectangles.
  - `many_children` (Review Focus 4): build 1500 children from code under a
    fit column → last child at the expected y.
- [ ] **Step 2: Run**; expect compile failures.
- [ ] **Step 3: Implement** members, accessors and XML reading in `WindowBase`.
- [ ] **Step 4: Implement** `layout.cpp` (`SolveLayout`) and the apply method.
- [ ] **Step 5: Implement** the `System` dirty list and `updateLayouts()`
  (cp1251 file — see Global Constraints).
- [ ] **Step 6: Run** build + `ctest`; green. `git diff --stat` on `system.cpp`
  shows only intended lines; `file src/guilib/src/system.cpp` still reports a
  non-UTF-8 (ISO-8859/extended) text file.
- [ ] **Step 7: Commit** — `Lay out children in rows and columns with Clay`.

---

### Task 4: Automatic invalidation and flush points

**Files:**
- Modify: `src/guilib/src/window.cpp`/`.h`, `label.cpp`, `list.cpp`, `system.cpp` (cp1251)
- Test: `tests/layout_test.cpp`

**Interfaces — consumes:** Task 3 API. **Produces:** no new public names;
`WindowBase` gains private "last solved size" / "last laid-out size" members.

Triggers to wire (spec "When layout runs"):
1. `System::draw()` starts with `updateLayouts()`; `System::loadXml` calls it
   after the loaded window is added to its parent.
2. Container `onSized`: invalidate when the size differs from the size at its
   last solve. Position-only changes do nothing.
3. Participating child `onSized`: invalidate when its size differs from the
   size the layout last applied. Never while `isApplyingLayout()`.
4. `WindowBase::onChildAdd`/`onChildRemove`: invalidate. `BaseList`,
   `ListBox`, `CategorizedList` overrides chain to the base implementation.
5. `setVisible`: invalidate only when the value changes.
6. `Label::setText`, `appendText`, and the label's font setter: invalidate.
7. `resumeLayout()`: invalidate. A root with `m_suspended` set is skipped by
   the flush and stays queued.
8. Every layout setter from Task 3 already invalidates — add a test.

- [ ] **Step 1: Write tests** (no explicit `updateLayouts()` unless stated;
  a "frame" is `system.draw()` on the null device, or `updateLayouts()` where
  draw is not usable headless — pick one helper `frame()` and use it everywhere):
  - `solved_on_load`: after `loadXml` alone, `row_basic` rectangles are correct.
  - `resize_resolves`: `setSize` on the row root to 400 wide, frame → B width 270.
  - `move_does_not_dirty`: `setPosition` on a root → after it, the system's
    dirty list is empty (expose a `size_t pendingLayoutCount() const` on
    `System` for tests).
  - `hide_show`: hide A, frame → B starts at the padding edge; show, frame →
    back.
  - `add_remove_child`: add a 30×20 child from code, frame → placed after C;
    remove it, frame → B grows back.
  - `child_resized_outside`: `C->setSize(Size(80,20))`, frame → B shrinks by 30.
  - `setter_invalidates`: `setLayoutGap(20)`, frame → positions shift.
  - `suspend_resume`: `suspendLayout()` on the root, change gap, frame →
    unchanged; `resumeLayout()`, frame → updated.
  - `list_as_leaf`: a `ListBox` inside a column; add items so it grows, frame →
    the sibling below moves down. `<Layout>row</Layout>` on a list logs a
    warning and is ignored (override `canBeLayoutContainer()` → false on
    `BaseList`).
  - `reparent_before_flush` (Review Focus 2): invalidate a child, remove it
    from its parent and add it to another layout container before the frame →
    both containers end up correct. A container created from code and never
    attached: `updateLayout()` on it solves it and does not crash.
  - `destroy_during_apply` (Review Focus 1): subscribe to a child's
    `SizedEvent` (or a script `On_Sized`) and, in the handler, remove a later
    sibling from the parent; resize the root, frame → no crash, remaining
    children laid out on this or the next frame.
  - `no_work_when_clean`: two frames in a row → `pendingLayoutCount()` is 0
    before the second, and no window receives `onSized` (count via an
    `On_Sized`/`SizedEvent` subscription).
- [ ] **Step 2: Run**; expect failures.
- [ ] **Step 3: Implement** the triggers and the two flush points.
- [ ] **Step 4: Run** build + `ctest`; green, including `script_test`.
- [ ] **Step 5: Run the replay** if a display is available:
  `build/layout/…/guitest --script guitest/controls.script` (see the README /
  CI workflow for the exact invocation and renderer flag); it must pass as
  before. If it cannot run here, say so in the task report.
- [ ] **Step 6: Commit** — `Re-solve layouts when windows change`.

---

### Task 5: Natural sizes and frame window insets

**Files:**
- Modify: `label.h/.cpp`, `button.h/.cpp`, `checkbox.h/.cpp`, `framewindow.h/.cpp`; any `Label` subclass that must opt out
- Test: `tests/layout_test.cpp`

**Interfaces — produces:** `Size Label::getPreferredSize()`,
`Size Button::getPreferredSize()`, `Size Checkbox::getPreferredSize()`,
`Rect FrameWindow::getLayoutInsets() const`; a `FrameWindow` helper returning
the caption height that `render` also uses.

Rules: spec "Natural size" and "Insets". Editbox, Combobox, ImageButton,
Thumb, ScrollThumb and every other `Label` subclass return the current size.

- [ ] **Step 1: Write tests** using `base\label.xml`, `base\button.xml`,
  `base\checkbox.xml`, `base\framewindow.xml` templates (fonts are real in
  the test data):
  - `label_fit`: Label `Width fit`, `Height fit`, text "Hello" → width equals
    `font->getTextExtent("Hello")` rounded up, height equals `getLineSpacing()`.
    Two-line text (`"a\nbb"`) → height 2 × line spacing, width of the wider line.
  - `label_text_change`: `setText("Hello, world")`, frame → wider; a `grow`
    sibling shrank by the same amount.
  - `button_fit`: two buttons `Width fit 70` with texts "OK" and
    "A much longer caption" → first is exactly 70 wide, second is wider than
    its text extent; both keep the template height.
  - `checkbox_fit`: width > text extent (box + spacing included).
  - `editbox_keeps_size`: Editbox `Width fit` → width stays the template's.
  - `null_font`: a Label with no font, `Width fit` → current size, no crash.
  - `frame_insets`: FrameWindow column with `Padding 0`, one child → child top
    equals the caption height helper's value (> 0).
  - `frame_template_buttons`: the Close and Resize template children keep the
    positions they have without a layout (compare with a second, layout-less
    FrameWindow of the same size).
  - `scrollpane_fit_column`: ScrollPane whose target is a `Height fit` column
    of ten 30-high children → target height 300 + padding; the pane's
    scrollbar reflects overflow (use whatever the existing ScrollPane exposes).
- [ ] **Step 2: Run**; expect failures.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** build + `ctest`; green.
- [ ] **Step 5: Commit** — `Text controls report a natural size; frame windows inset their layout`.

---

### Task 6: Script bindings

**Files:**
- Modify: `src/guilib/src/systemscript.cpp` (`BaseWindow` binding, ~`:417-489`)
- Test: `tests/script_test.cpp` (Luau assertions) and/or a Luau block in `tests/layout_test.cpp`
- Modify: `docs/scripting.md`

**Interfaces — produces** (Luau, on every window):
`layout` ("none"|"row"|"column"), `gap` (number), `padding` (Rect),
`childAlign` (string, XML words), `layoutWidth`, `layoutHeight` (strings in
the XML grammar), `layoutIgnore` (bool), `preferredSize` (read-only Size),
`updateLayout()`. Setting a string property to an unparsable value logs a
warning and changes nothing.

- [ ] **Step 1: Write Luau assertions**: build a row from script on an
  existing window (set `layout`, `gap`, `padding`, children's `layoutWidth`),
  call `updateLayout()`, assert children's `area`; read every property back
  and compare; set `layoutWidth = "nonsense"` → value unchanged; `preferredSize`
  of a label is > 0.
- [ ] **Step 2: Run**; expect failures.
- [ ] **Step 3: Implement** the bindings with small string-converting
  getters/setters next to the existing ones.
- [ ] **Step 4: Document** the properties and the "area is stale until
  `updateLayout()` or the next frame" rule in `docs/scripting.md`.
- [ ] **Step 5: Run** build + `ctest`; green.
- [ ] **Step 6: Commit** — `Expose layout properties to scripts`.

---

### Task 7: Gallery, playground, documentation

**Files:**
- Modify: `bin/data/guitest/test.xml` (+ `test.lua` if the gallery needs a handler), `bin/data/guitest/controls.script`
- Modify: `web/playground/schema.json`; create `web/playground/examples/layout.xml` (and register it wherever the other examples are listed)
- Modify: `docs/xml-reference.md`, `docs/window-types.md` (if it lists per-type properties), `README.md` (feature list + third-party credits/licences)

- [ ] **Step 1: Gallery window** "Layouts": a resizable FrameWindow, column
  layout, containing — a title label (`Width grow`); a row with fit buttons
  and a grow spacer pushing one button right; a row of three panels at
  `25%`, `grow`, `fixed 60`; a centred `ChildAlign` example; a footer row
  aligned right. No `Area` on any child except where a fixed size is the
  point. Place the window where it does not cover controls that
  `controls.script` clicks (check the script's coordinates first).
- [ ] **Step 2: Replay script**: append steps that resize the Layouts window
  (drag its resize button), assert via `lua Gallery.expect(...)` that the grow
  panel's width changed and the right-aligned button moved, and `shot
  layouts.png`.
- [ ] **Step 3: `script_test`**: add assertions that the Layouts window's
  children do not overlap and sit inside the frame.
- [ ] **Step 4: Playground**: add the seven property names to every window
  type in `schema.json` (follow how common properties such as `Align` are
  listed); add the example.
- [ ] **Step 5: Docs**: a "Layouts" section in `docs/xml-reference.md` —
  each property, the size grammar table, which children are skipped, `Auto`
  sizing, the fit-root rule, lists as leaves, percent-in-fit caveat, focus
  reordering caveat, a complete example; README feature bullet and Clay
  (zlib) in the credits, with the note that an application embedding its own
  Clay must not also define `CLAY_IMPLEMENTATION` symbols against guilib.
- [ ] **Step 6: Run** build + `ctest`; run the replay with a screenshot
  (`guitest --script guitest/controls.script`, or `--screenshot`) and look at
  `layouts.png`; run `web/build.sh` if Emscripten is installed, otherwise say
  it was not run.
- [ ] **Step 7: Commit** — `Layouts in the gallery, the playground and the docs`.
