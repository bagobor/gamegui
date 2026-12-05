# Cascading Styles and Property Animation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: use
> superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task by task, in order.
> Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** gamegui windows take cascading styles with state selectors and
local styles, and any registered property animates through one central
animator with timelines, at no cost to a frame that changes nothing.

**Architecture:** a push model. A `PropertyTable` gives every property
registered with cpp-props-nonintrusive a 16-bit id, a value kind and an
interpolator. The `StyleEngine` resolves rules only when a state bit, class,
sheet or variable changes and writes the result through the setters windows
already have. The `Animator` in `System` writes through the same setters.
`render()` reads plain members as today.

**Tech stack:** C++17 (guilib), cpp-props-nonintrusive (pin `e36e7338`),
pugixml through `xml::node`, Luau + LuaBridge3, CMake 3.24, ctest.

**Spec:** `docs/design/2026-12-03-styles-animation-design.md`. Read it
first. It holds the behaviour rules; this plan holds file names, signatures
and tests, and does not repeat the rules.

## Global Constraints

- guilib stays C++17. Tabs for indentation, the existing brace style,
  `m_` members, camelCase methods, namespace `gui`.
- New `.cpp` and `.h` files go in `src/guilib/src/`; the CMake glob picks
  them up. A header a test or an application needs is added to
  `src/guilib/guilib.h`.
- A new test `X_test` is registered in `CMakeLists.txt` after
  `transition_test`, the same four lines, with `${CMAKE_CURRENT_SOURCE_DIR}/bin/data`
  as its argument. Tests use `tests/test_support.h` (`CHECK(cond, "name")`,
  `NullDevice`, `DiskFilesystem`) and end with
  `return g_failures ? 1 : 0;`.
- Build and test, from the worktree root:
  `cmake -S . -B build/styles -DCMAKE_BUILD_TYPE=Release && cmake --build build/styles -j8 && ctest --test-dir build/styles --output-on-failure`
- No second property registry. Every property the engine or the animator
  touches is registered with props in `properties.cpp`.
- The `PropertyTable` keeps pointers to `props::property` objects, and
  registering a name again replaces the object. Every `reg` call runs
  before the first sheet loads and before the first `PropertyTable::find`:
  the library's in `registerWindowProperties()`, an application's before
  it makes its `System`.
- `WindowBase::render()` gains no code in any phase. `WindowBase::draw()`
  gains one null-pointer test, for the render-only properties (task 2.5).
  No style lookup runs during a draw.
- A window with no matching rule, no local style and no class pays one null
  pointer (8 bytes) and a 16-bit state mask. A tick with no running track
  costs one branch in `System::tick`.
- Until phase 5's follow-up, control-script screenshots stay byte-identical
  on GL, Metal, Vulkan and the software device. Two exceptions, each
  confined to its own commit: the inspector's rows (task 1.4) and the new
  gallery rows (tasks 2.8, 3.9, 4.4), where the differing pixels must lie
  inside the new row.
- One phase is one branch and one pull request. Phase 1 uses
  `feat/styles-animation`. Phase N (N > 1) uses `feat/styles-N-<name>` cut
  from phase N-1's branch, or from master once N-1 is merged.
- Commits: plain messages, the user's git identity only. No
  `Co-Authored-By` lines and no tool attribution. Do not commit `build/`.
  Do not push and do not open a pull request without the user's word.
- Never run a compile while a benchmark runs.
- Every XML or Lua addition updates `docs/xml-reference.md`,
  `docs/scripting.md`, `docs/window-types.md` and
  `web/playground/schema.json` in the same task.

## Task cycle

Every task runs the same five steps. The task lists what is particular to
it under the matching checkbox.

1. **Tests.** Write the tests the task lists, in the file it names.
2. **Red.** Build and run that test. It fails to compile or its new checks
   fail.
3. **Code.** Implement the interfaces the task lists.
4. **Green.** Run the whole build-and-test line above. All tests pass.
5. **Commit.** `git add` the task's files and commit with the message given.

Before the first task of a phase, compare the Interfaces blocks of that
phase with the merged code of the phases before it. Where a review changed
a name or a signature, correct the blocks first, in a commit of their own.

## Review Focus

1. A handler destroys the window, or its parent, while the animator or the
   style engine writes one of its properties. Expected: no use after free,
   the step or flush completes, the other windows get their values.
   Tests: `animator_test` "destroy in setter" (task 2.3), `style_test`
   "destroy during apply" (task 3.5).
2. A sheet with a broken selector, an unknown property, a value that does
   not parse, or a variable nobody defined. Expected: one warning with the
   file and the selector, that declaration skipped, the other rules of the
   sheet applied. Tests: `style_test` "bad sheet input" (task 3.2), "a late
   bad value" (task 3.3), the undefined variable check (task 3.6).
3. `System::reset()`, or a hot reload, while tracks run and windows hold
   style data. Expected: no dangling track or style record, and a fresh
   layout loads and styles as on a first start. Tests: `animator_test`
   "reset with live tracks" (task 2.3), `style_test` "reload" (task 3.7).
4. A tick with a delta of 0, a negative delta, 10 seconds, or NaN.
   Expected: no non-finite value reaches a setter, a long delta lands on
   the end value, a NaN delta is ignored. Test: `animator_test`
   "odd deltas" (task 2.2).
5. A layout node that names a child its template already made
   (`parent->child(name)` in `WindowManager::createWindow`). Expected: the
   instance node's `<Properties>` count as the window's own values, and its
   `class` adds to the template's. Test: `style_test` "instance over
   template child" (task 3.4).

---

## Phase 1: Foundations

No behaviour change except the inspector's rows.

### Task 1.1: Gate script

**Files:**
- Create: `tools/phase_gate.sh`

**Interfaces:**
- Produces: `tools/phase_gate.sh <base-ref> [--allow-diff "<renderers>"]`,
  used at the end of every phase. Exit status 0 when every check passes.

- [ ] **Code:** the script, in this order:
  1. `git worktree add --detach build/gate-base <base-ref>` (reused when it
     exists and points at that commit), then a Release build of it into
     `build/gate-base/build` and of the working tree into `build/styles`.
  2. For each renderer of `gl metal vulkan software` that the build has:
     `guitest --renderer <r> --script guitest/controls.script --screenshot <out>.png`
     from both builds, then `cmp` on the two files. A difference fails the
     gate and prints the renderer.
  3. `GAMEGUI_DRAW_CACHE=verify guitest --renderer software --script guitest/controls.script`
     from the working tree's build. Any log line holding `draw cache`
     at error level fails the gate.
  4. `tools/benchmark.py <guitest>` and
     `tools/benchmark.py <guitest> --static-frames 1000` for both builds,
     printed one after the other. The script does not judge these; the
     phase's gate task reads them.
  5. `--allow-diff "<renderers>"` skips the `cmp` failure for a commit
     that changes pixels on purpose and writes both images next to each
     other for the reader.
- [ ] **Green:** `tools/phase_gate.sh origin/master` on the untouched branch
  prints four identical screenshots and exits 0.
- [ ] **Commit:** `Add tools/phase_gate.sh: screenshots, verify mode and timings against a base`

### Task 1.2: StyleValue

**Files:**
- Create: `src/guilib/src/stylevalue.h`, `src/guilib/src/stylevalue.cpp`
- Test: `tests/property_table_test.cpp` (new, registered in `CMakeLists.txt`)

**Interfaces:**
- Consumes: the text forms in `properties.h` (`operator>>` for `point`,
  `Size`, `Rect`, `Color`, `SizeRule`).
- Produces:

```cpp
enum class ValueKind : unsigned char
{ Float, Int, Bool, Color, Point, Size, Rect, SizeRule, Enum, Image, Font, String, Text };

class StyleValue
{
public:
	StyleValue();	// Float 0
	static StyleValue of(float v);
	static StyleValue of(int v);
	static StyleValue of(bool v);
	static StyleValue of(const Color& v);
	static StyleValue of(const point& v);
	static StyleValue of(const Size& v);
	static StyleValue of(const Rect& v);
	static StyleValue of(const SizeRule& v);
	/// Enum, Image, Font, String, Text: the text is interned
	static StyleValue text(ValueKind kind, const std::string& s);

	ValueKind kind() const;
	float asFloat() const;   int asInt() const;     bool asBool() const;
	Color asColor() const;   point asPoint() const; Size asSize() const;
	Rect asRect() const;     SizeRule asSizeRule() const;
	const std::string& asText() const;
	bool finite() const;	// false when any number in it is NaN or infinite
	bool operator==(const StyleValue& o) const;
	bool operator!=(const StyleValue& o) const;
};

/// Float, Int, Color, Point, Size, Rect
bool isContinuous(ValueKind kind);
/// Reads the kind's text form. scalarBoth lets one number fill both axes
/// of a Point. False, and out untouched, for text of another form.
bool parseStyleValue(ValueKind kind, const std::string& text, StyleValue& out, bool scalarBoth = false);
std::string formatStyleValue(const StyleValue& v);
/// t is not clamped. Colour channels clamp to [0, 1]. Int rounds to
/// nearest. SizeRule interpolates value, min and max when both ends have
/// the same kind, and steps otherwise. Every other kind steps: a below
/// t = 1, b from there.
StyleValue interpolate(const StyleValue& a, const StyleValue& b, float t);
```

  `sizeof(StyleValue) <= 24`. The layout is the builder's.

- [ ] **Tests:** `test_style_value()`:

```cpp
gui::StyleValue v;
CHECK(gui::parseStyleValue(gui::ValueKind::Color, "1 0.5 0 1", v) && v.asColor() == gui::Color(1.f, 0.5f, 0.f, 1.f), "reads a colour");
CHECK(!gui::parseStyleValue(gui::ValueKind::Color, "red", v), "refuses a colour that is no colour");
CHECK(gui::parseStyleValue(gui::ValueKind::Point, "0.96", v, true) && v.asPoint() == gui::point(0.96f, 0.96f), "one number fills a point when asked");
CHECK(!gui::parseStyleValue(gui::ValueKind::Point, "0.96", v), "and does not otherwise");
CHECK(gui::formatStyleValue(gui::StyleValue::of(gui::Size(60.f, 28.f))) == "60 28", "formats as the XML does");
const gui::StyleValue a = gui::StyleValue::of(gui::Color(0.f, 0.f, 0.f, 1.f)), b = gui::StyleValue::of(gui::Color(1.f, 1.f, 1.f, 1.f));
CHECK(near(gui::interpolate(a, b, 0.25f).asColor().r, 0.25f), "a colour moves by channel");
CHECK(gui::interpolate(a, b, 1.5f).asColor().r == 1.f, "and clamps past the end");
CHECK(near(gui::interpolate(gui::StyleValue::of(10.f), gui::StyleValue::of(20.f), 1.5f).asFloat(), 25.f), "a float overshoots");
CHECK(gui::interpolate(gui::StyleValue::of(1), gui::StyleValue::of(4), 0.5f).asInt() == 3, "an int rounds to nearest");
const gui::StyleValue s1 = gui::StyleValue::text(gui::ValueKind::Font, "Default"), s2 = gui::StyleValue::text(gui::ValueKind::Font, "Caption");
CHECK(gui::interpolate(s1, s2, 0.99f) == s1 && gui::interpolate(s1, s2, 1.f) == s2, "a font steps at the end");
CHECK(!gui::StyleValue::of(std::nanf("")).finite(), "knows a value that is not finite");
CHECK(sizeof(gui::StyleValue) <= 24, "stays small");
```

  Add a `SizeRule` pair: `"100"` to `"200"` at 0.5 gives Fixed 150;
  `"fit"` to `"200"` at 0.5 gives `fit`.
- [ ] **Code:** as above.
- [ ] **Commit:** `Add StyleValue: a tagged property value with text forms and interpolation`

### Task 1.3: PropertyTable

**Files:**
- Create: `src/guilib/src/propertytable.h`, `src/guilib/src/propertytable.cpp`
- Modify: `src/guilib/src/properties.cpp` (attributes on existing registrations)
- Test: `tests/property_table_test.cpp`

**Interfaces:**
- Consumes: `StyleValue`, `windowProperties(WindowBase&)`.
- Produces:

```cpp
typedef unsigned short PropId;
const PropId InvalidProp = 0xFFFF;

enum PropFlags : unsigned char
{ PropAnimatable = 1, PropAffectsLayout = 2, PropInherited = 4, PropRenderOnly = 8, PropReadOnly = 16, PropScalarBoth = 32 };

struct PropertyEntry
{
	const props::property* prop;
	props::class_info owner;	// the class that registered it
	std::string name;
	ValueKind kind;
	unsigned char flags;
	bool hasMin, hasMax;
	float min, max;
};

/// A property of one object, with the object already cast to the class
/// that registered the property: get and set walk no base chain.
struct BoundProp
{
	PropId id = InvalidProp;
	props::object_ref object;
};

class PropertyTable
{
public:
	/// One table per process, as the props registry is.
	static PropertyTable& instance();
	/// Interns (class that registered the property, name). InvalidProp
	/// when no class in wnd's chain has the name.
	PropId find(WindowBase& wnd, const std::string& name);
	PropId find(const props::class_info& cls, const std::string& name);
	const PropertyEntry& entry(PropId id) const;
	BoundProp bind(PropId id, WindowBase& wnd) const;
	bool get(const BoundProp& p, StyleValue& out) const;
	/// False for a read-only property or a value of another kind.
	bool set(const BoundProp& p, const StyleValue& v) const;
	std::size_t size() const;
};
```

- Kind from the property's `value_type`: `float` Float; `int`, `unsigned`,
  `size_t` Int; `bool` Bool; `Color`, `point`, `Size`, `Rect`, `SizeRule`
  their own kinds; `std::string` String, or Image or Font when the
  attribute string holds `kind=image` or `kind=font`; `LayoutDirection`,
  `TextFormatting` and the other enums `properties.cpp` gives a text form
  Enum; anything else Text (get and set through the text form).
- Flags from the attribute string: `animate=no` clears `PropAnimatable`
  (set by default on every writable property); `layout=yes` sets
  `PropAffectsLayout`; `render=yes` sets `PropRenderOnly`; `scalar=both`
  sets `PropScalarBoth`. `min` and `max` are read as `properties.cpp` reads
  them.
- `properties.cpp` gains attributes: `animate=no` on `Name`, `MaxLength`,
  `Password`, `Numeric`, `Transition`; `layout=yes` on `Layout`, `Gap`,
  `Padding`, `Width`, `Height`, `LayoutIgnore`; `kind=font` on Label's
  `Font`; `kind=image` on ImageBox's `Image`. `CacheDraw` is an XML
  property with no registration, so no track and no rule can name it.

- [ ] **Tests:** `test_property_table()` on a `System` with a Button
  `b` and a Slider `s` made by type:

```cpp
gui::PropertyTable& t = gui::PropertyTable::instance();
const gui::PropId back = t.find(*b, "Backcolor");
CHECK(back != gui::InvalidProp && back == t.find(*s, "Backcolor"), "a base class property has one id for every class");
CHECK(t.find(*b, "NoSuchThing") == gui::InvalidProp, "an unknown name has no id");
CHECK(t.find(*b, "Position") == gui::InvalidProp && t.find(*s, "Position") != gui::InvalidProp, "a property belongs to its class chain");
CHECK(t.entry(back).kind == gui::ValueKind::Color && (t.entry(back).flags & gui::PropAnimatable), "a colour animates");
CHECK(t.entry(t.find(*b, "Type")).flags & gui::PropReadOnly, "Type is read only");
CHECK(!(t.entry(t.find(*b, "Name")).flags & gui::PropAnimatable), "Name does not animate");
const gui::PropertyEntry& gap = t.entry(t.find(*b, "Gap"));
CHECK(gap.hasMin && gap.min == 0.f && (gap.flags & gui::PropAffectsLayout), "Gap has a minimum and feeds layout");
CHECK(t.entry(t.find(*b, "Font")).kind == gui::ValueKind::Font, "Font is a font");
const gui::BoundProp bp = t.bind(back, *b);
CHECK(t.set(bp, gui::StyleValue::of(gui::Color(1.f, 0.f, 0.f, 1.f))) && b->getBackColor() == gui::Color(1.f, 0.f, 0.f, 1.f), "sets through the setter");
gui::StyleValue got;
CHECK(t.get(bp, got) && got.asColor() == gui::Color(1.f, 0.f, 0.f, 1.f), "and reads through the getter");
CHECK(!t.set(bp, gui::StyleValue::of(1.f)), "refuses a value of another kind");
CHECK(!t.set(t.bind(t.find(*b, "Type"), *b), gui::StyleValue::text(gui::ValueKind::String, "x")), "refuses a read-only property");
```

  Add one Enum round trip: `Formatting` set from
  `StyleValue::text(ValueKind::Enum, "Centred")` reads back `Centred`.
- [ ] **Code:** `bind` casts once with `aux::upcast` (or the props accessor
  of task 1.7 when the pin has it) and stores an `object_ref` of the owner
  class.
- [ ] **Commit:** `Add PropertyTable: ids, kinds and flags for registered window properties`

### Task 1.4: Missing properties in the registry

**Files:**
- Modify: `src/guilib/src/properties.cpp`, `src/guilib/src/properties.h`,
  `src/guilib/src/window.h` (`setTabStop`), `tests/propertylist_test.cpp`,
  `docs/window-types.md`
- Test: `tests/property_table_test.cpp`

**Interfaces:**
- Produces, on `WindowBase`: `TextOutlineColor`, `TextOutlineWidth`
  (`min=0`), `TextGlowColor`, `TextGlowSize` (`min=0`), `TextShadowColor`,
  `TextShadowOffset`, `TextShadowSoftness` (`min=0`), `TabStop`
  (`void setTabStop(bool)`, new), `ChildAlign` (`layout=yes`, text form
  the same words `readLayoutProperty` takes for `ChildAlign`, through a
  stream operator pair on a one-member wrapper `ChildAlignFlags`).
- Produces: `registry::class_<Menu>("Menu")`, `class_<Tooltip>("Tooltip")`,
  `class_<DragContainer>("DragContainer")`, each with its true base.

- [ ] **Tests:** `test_registry_additions()`: each of the nine names has an
  id on a Label; `TextGlowSize` set to 4 through the table reads back
  `getTextGlowSize() == 4.f`; `ChildAlign` set from the text the XML takes
  for children centred both ways (see `readLayoutProperty`) gives
  `getChildAlign() == (HCenter | VCenter)`, with the flag names `align.h`
  uses; `props::registry::type_of(typeid(menu))`
  is valid for a Menu, a Tooltip and a DragContainer. Update
  `propertylist_test`'s expected row lists.
- [ ] **Code:** as above.
- [ ] **Green:** plus `tools/phase_gate.sh origin/master --allow-diff "gl metal vulkan software"`:
  the differing pixels lie inside the gallery's PropertyList.
- [ ] **Commit:** `Register text effects, TabStop, ChildAlign and the Menu, Tooltip and DragContainer classes`

### Task 1.5: State bits

**Files:**
- Create: `src/guilib/src/states.h`
- Modify: `src/guilib/src/window.h`, `window.cpp`, `system.cpp`,
  `button.cpp`, `checkbox.cpp`, `combobox.cpp`, `menu.cpp`
- Test: `tests/states_test.cpp` (new)

**Interfaces:**
- Produces:

```cpp
namespace State
{
	enum : unsigned short
	{
		Checked = 1, Focused = 2, Hovered = 4, Pressed = 8, Open = 16, Disabled = 32,
		User1 = 64, User2 = 128, User3 = 256, User4 = 512
	};
}
/// "hovered", "User1": letter case does not matter. False for any other.
bool parseStateName(const std::string& name, unsigned short& bit);
const char* stateName(unsigned short bit);

// WindowBase
unsigned short getStateMask() const { return m_stateMask; }
bool hasState(unsigned short bits) const { return (m_stateMask & bits) == bits; }
/// Applications set User1..User4. Each library bit has one owner (below).
/// Not named setState: Button::setState(States) would hide it.
void setStateBits(unsigned short bits, bool on);
protected:
bool m_ownsHover = false;	// a control that sets Hovered itself
```

- Owners: `WindowBase` sets `Focused` in `setInputFocus` and
  `resetInputFocus`, `Disabled` in `setEnabled`. `System` sets and clears
  `Hovered` where it calls `onMouseEnter` and `onMouseLeave`
  (`system.cpp`, the `m_containsMouse` block), for windows with
  `m_ownsHover == false`. `onWindowDestroyed` writes no state: the window
  is going, and from Phase 3 a state write queues a window for a flush. Button and
  Checkbox set `m_ownsHover` and derive `Hovered` and `Pressed` from the
  members that pick their look: Button in `Button::setState(States)`, Checkbox in a
  private `syncStateBits()` called wherever `m_hovered`, `m_pushed` or the
  cursor-inside test can change. Checkbox sets `Checked` in `setChecked`.
  Combobox and Menu set `Open` where they show and hide their list.
- `setStateBits` changes the mask and nothing else in this phase: no
  `invalidate()`, no call out.

- [ ] **Tests:**
  - names: `parseStateName("hovered", bit) && bit == State::Hovered`;
    `parseStateName("USER3", bit) && bit == State::User3`;
    `!parseStateName("glowing", bit)`.
  - order: `State::Disabled > State::Pressed && State::Pressed > State::Hovered && State::Hovered > State::Focused && State::Focused > State::Checked`.
  - a Button driven with `System::handle_event` (move in, press, move out
    with the button held, release, move in, press, release inside): after
    each event, `Normal` means none of `Hovered | Pressed`, `Hovered` means
    `Hovered` without `Pressed`, `Pushed` means `Pressed`.
  - a Checkbox through the same script: `(mask & Checked) != 0` equals
    `isChecked()`, and `(mask & Pressed) != 0` equals bit 4 of
    `visualState()` after each event.
  - `setEnabled(false)` sets `Disabled`; focus gained and lost toggles
    `Focused`; a plain Panel under the cursor has `Hovered` and loses it
    when the cursor leaves; `setStateBits(State::User1, true)` sets only
    that bit.
  - an unchanged frame: after `setStateBits(State::User2, true)` on a drawn
    window, the next `System::draw()` returns false.
- [ ] **Code:** as above.
- [ ] **Commit:** `Add a state mask to WindowBase, set by the code that picks each control's look`

### Task 1.6: Wider Easing

**Files:**
- Modify: `src/guilib/src/transition.h`, `transition.cpp`
- Test: `tests/transition_test.cpp`

**Interfaces:**
- Produces, on `Easing` (the four Bezier fields and every existing member
  keep their meaning):

```cpp
enum Type : unsigned char { Bezier, Steps, Function, Shaped };
enum Shape : unsigned char { Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic, Bounce, Spring };
enum Direction : unsigned char { In, Out, InOut, OutIn };
Type type = Bezier;
Shape shape = Sine;
Direction direction = In;
int stepCount = 1;
float (*function)(float) = nullptr;

static Easing steps(int n);
static Easing shaped(Shape s, Direction d);
static Easing custom(float (*f)(float));
/// False for Back, Elastic, Bounce, Spring, Function, and a Bezier whose
/// y control values leave [0, 1].
bool monotonic() const;
bool operator==(const Easing& o) const;
```

- `parse` also reads `steps(n)` with n in 1..1000, `<shape>-<direction>`
  for every pair (`quad-out`, `elastic-in-out`), and `overshoot` as
  `back-out`.
- Formulas: Robert Penner's equations for the first ten shapes, with the
  back constant 1.70158, elastic period 0.3, and the four-segment bounce.
  `spring-out(t) = 1 - exp(-7t) * cos(4*pi*t) * (1 - t)`. For every shape,
  `in(t) = 1 - out(1 - t)`; `in-out` runs `in` on the first half and `out`
  on the second, each scaled to half; `out-in` the other way round.
  `steps(n)(t) = floor(t * n) / n`, and 1 at t = 1.
- `operator()` clamps its input to [0, 1] for every type. `inverse` is
  exact for a Bezier and a bisection for any other monotonic curve; for a
  curve that is not monotonic it returns its argument.

- [ ] **Tests:** `test_easing_shapes()`:
  - for each of the 44 names: parses, `e(0.f) == 0.f`, `near(e(1.f), 1.f)`.
  - for each shape: `near(out(t), 1.f - in(1.f - t))` at t = 0.2, 0.5, 0.9;
    `near(inOut(0.5f), 0.5f)`; `near(outIn(0.5f), 0.5f)`.
  - `quad-in(0.5) == 0.25`; `cubic-out(0.5) == 0.875`;
    `back-out` exceeds 1 somewhere in (0, 1); `elastic-out` exceeds 1;
    `bounce-out` stays inside [0, 1] at 100 samples.
  - `steps(4)`: 0 at 0.24, 0.25 at 0.25, 0.75 at 0.99, 1 at 1.
  - `!parse("steps(0)")`, `!parse("quad-sideways")`, `!parse("-out")`.
  - `parse("overshoot") == shaped(Back, Out)`.
  - `standard().monotonic()`, `!shaped(Back, Out).monotonic()`,
    `near(shaped(Cubic, InOut).inverse(shaped(Cubic, InOut)(0.3f)), 0.3f)`.
  - every existing check in `test_easing()` still passes unchanged.
- [ ] **Code:** as above.
- [ ] **Commit:** `Widen Easing: steps, shape and direction curves, C++ functions`

### Task 1.7: props additions 1 and 2 (other repository)

Work in `/Users/ps/dev/cpp-props-nonintrusive`, on a branch
`runtime-accessor-parse`. It is the user's library: commit there, and stop
before any push.

**Files:**
- Modify: `include/props/props.h`, the library's tests and README
- Modify here, after the user merges and names the commit: `CMakeLists.txt`
  (the `GIT_TAG` of `props`), `src/guilib/src/propertytable.cpp`

**Interfaces:**
- Produces in props:

```cpp
// a typed accessor made from a run-time class; invalid when the class
// does not have the property or V is not its value type
template <typename V> class bound_property
{
public:
	explicit operator bool() const;
	V get(void* object) const;	// object: the class given to bind_property
	void set(void* object, const V& value) const;
};
template <typename V> bound_property<V> bind_property(const class_info& cls, const property& p);

// reads text into a value of the property's type; empty std::any on failure
std::any property::parse(const std::string& text) const;
```

- [ ] **Tests** (the library's own suite): a property registered on a base
  and reached from a class three bases down returns the same value through
  `bound_property` as through `property::get`; a wrong `V` gives an invalid
  accessor; `parse("0.5")` on a float property holds `0.5f`;
  `parse("nope")` is empty; `parse` on an enum with stream operators holds
  the enum.
- [ ] **Code:** as above. No change to existing signatures.
- [ ] **Commit** (props repository): `Add bind_property for run-time classes and property::parse`
- [ ] **Here:** when the user gives the merged commit, bump `GIT_TAG`, use
  `bind_property` in `PropertyTable::bind` and `property::parse` for the
  Enum and Text kinds, run the build-and-test line, commit
  `Use props bind_property and parse`. Until then the phase ships on the
  fallback and this step stays open.

### Task 1.8: Phase 1 gate

- [ ] `tools/phase_gate.sh origin/master --allow-diff "gl metal vulkan software"`
  on an idle machine: the only differing pixels are the inspector's rows
  (task 1.4); verify mode is clean; `benchmark.py` medians lie within the
  spread of two runs of the base against itself.
- [ ] The stress harness in `/Users/ps/dev/gamegui-stress/harness`, built
  against the base and against this branch, all scenarios, five interleaved
  runs: every scenario within 3%, `load-flex` included.
- [ ] Write the numbers into the pull request text. Stop for the user.

---

## Phase 2: Animator

### Task 2.1: Tracks and handles

**Files:**
- Create: `src/guilib/src/animator.h`, `src/guilib/src/animator.cpp`
- Modify: `src/guilib/src/system.h`, `system.cpp`, `window.h`, `window.cpp`,
  `src/guilib/guilib.h`
- Test: `tests/animator_test.cpp` (new), `tests/test_support.h`

**Interfaces:**
- Consumes: `PropertyTable`, `BoundProp`, `StyleValue`, `interpolate`,
  `Easing`.
- Produces, in `tests/test_support.h`: `ProbeWindow`, a `WindowBase`
  registered with props as class `ProbeWindow` through
  `registerProbeWindow()` (call it before the first `System` is made). Its
  properties: `Flag` (bool), `Level` (float), `Stubborn` (float; the setter
  keeps the old value). Public counters `flagSets`, `levelSets`,
  `stubbornSets` count setter calls. The animator and style tests use it
  wherever they count writes.
- Produces:

```cpp
struct AnimHandle
{
	unsigned index = 0, generation = 0;
	explicit operator bool() const { return generation != 0; }
};

struct AnimKey
{
	float time = 0.f;	// seconds from the track's start
	StyleValue value;
	Easing easing;		// towards the next key
};

struct AnimOptions
{
	float delay = 0.f;
	int repeats = 1;			// runs in all; 0 repeats forever
	bool reverse = false;		// every second run plays backwards
	float repeatDelay = 0.f;
	float speed = 1.f;
	enum End { Hold, Restore } end = Hold;
	bool runWhenHidden = false;
	std::string name;			// On_AnimationEnd carries it
	std::function<void(bool finished)> onDone;
};

class Animator
{
public:
	explicit Animator(System& system);
	/// A first key later than 0 gets a key at 0 holding the value now.
	/// A null handle, with one warning, for a track the rules refuse.
	AnimHandle animate(WindowBase& target, PropId prop, const std::vector<AnimKey>& keys, const AnimOptions& options = AnimOptions());
	/// From the value now to `to`.
	AnimHandle animateTo(WindowBase& target, PropId prop, const StyleValue& to, float duration,
		const Easing& easing = Easing::standard(), const AnimOptions& options = AnimOptions());
	bool isRunning(AnimHandle h) const;
	AnimHandle find(const WindowBase& target, PropId prop) const;
	void cancel(AnimHandle h);	// the value on screen stays
	void finish(AnimHandle h);	// jumps to the end value
	void restore(AnimHandle h);	// back to the value it started from
	void cancelAll(WindowBase& target);
	bool hasTracks() const { return m_live != 0; }
	void step(float delta);

	struct Stats { std::size_t tracks = 0, paused = 0, writes = 0, layoutWrites = 0; };
	const Stats& stats() const;	// tracks and paused now; writes in the last step
};

// System
Animator& animator() { return m_animator; }
// System::tick, first line of the body:
//   if (m_animator.hasTracks()) m_animator.step(delta);
```

- `WindowBase` gains `bool m_hasTracks = false` (set by the animator, in
  the padding beside the other flags). `System::onWindowDestroyed` calls
  `m_animator.cancelAll(*wnd)` when the flag is set. `System::reset`
  cancels every track before it drops the windows.
- A track holds its `BoundProp`, keys, options, local time, run count, the
  start value, the last value written and a `WindowBase*`. Tracks sit in a
  vector reused through a free list; a slot's generation rises on each
  reuse.
- A new track on a target and property that already has one replaces it:
  the old track's `onDone(false)` runs, and the new track's implicit start
  is the value on screen.
- At its end a track with `End::Hold` leaves the last value; with
  `End::Restore` it writes the start value. Then `onDone(true)` runs and
  the window's `On_AnimationEnd` handler is called through
  `callHandler` with a new `AnimationEventArgs { std::string animation; bool finished; }`
  (added to `input.h`).

- [ ] **Tests:** `test_tracks()` on a Panel `p`, with
  `const PropId back = table.find(*p, "Backcolor")` and
  `Animator& a = sys.animator()`:

```cpp
CHECK(!a.hasTracks(), "idle at the start");
p->setBackColor(gui::Color(0.f, 0.f, 0.f, 1.f));
gui::AnimHandle h = a.animateTo(*p, back, gui::StyleValue::of(gui::Color(1.f, 1.f, 1.f, 1.f)), 1.f, gui::Easing::linear());
CHECK(h && a.hasTracks() && a.isRunning(h), "a track runs");
a.step(0.25f);
CHECK(near(p->getBackColor().r, 0.25f), "a quarter of the way after a quarter of the time");
a.step(1.f);
CHECK(p->getBackColor().r == 1.f && !a.isRunning(h) && !a.hasTracks(), "ends on the end value and leaves no track");
```

  Further checks, each its own block:
  - delay 0.5: no write before 0.5 s, half way at 1.0 s.
  - `repeats = 2, reverse = true`: back at the start value at 2.0 s.
  - `repeats = 0` with a duration of 0: a null handle and one warning in
    the test log.
  - three keys with `steps(1)` easing between the first two: the value
    jumps at the second key's time.
  - `End::Restore`: the start value is back after the end.
  - a second `animateTo` on the same property half way: the first
    `onDone(false)` ran once, and the new track starts from the half-way
    colour.
  - `cancel` keeps the value on screen, `finish` jumps to the end value,
    `restore` returns the start value; each leaves no track, and a stale
    handle is not running.
  - `speed = 2`: done at half the duration.
  - `onDone(true)` runs once at the end; an `On_AnimationEnd` handler set
    from XML sees `eventArgs.animation == "pulse"`.
  - `sys.tick(0.1f)` advances a track (the hook in `System::tick`).
- [ ] **Code:** as above.
- [ ] **Commit:** `Add the Animator: keyframe tracks on registered properties, with handles`

### Task 2.2: What may animate

**Files:**
- Modify: `src/guilib/src/animator.cpp`
- Test: `tests/animator_test.cpp`

**Interfaces:**
- Consumes: `PropertyEntry` flags, `min`, `max`;
  `WindowBase::isLaidOutByParent()`.
- Produces: no new signature. `animate` refuses, with one warning naming
  the window, the property and the reason: an invalid `PropId`; a read-only
  property; a property without `PropAnimatable`; `Pos` or `Size` on a
  window where `isLaidOutByParent()` is true (the warning names
  `Translate`, `Width`, `Height`, `Gap` and `Padding`); a key whose value
  has another kind than the property; a value that is not finite.

- [ ] **Tests:** `test_rules()`:
  - `Name`, `Type` and an Editbox's `MaxLength`: null handles, one warning
    each.
  - `Pos` on a child of a `Layout=row` panel: a null handle, and the
    warning holds `Translate`. `Pos` on a child of a plain panel: runs.
  - `Gap` from 4 to 0 with `back-in` (which dips below its start): every
    value written is `>= 0`; `layoutSolveCount()` rises with each write,
    and `stats().layoutWrites` counts them.
  - a discrete kind: `Visible` with keys `(0, true)`, `(0.5, false)`: the
    setter runs once, when the time crosses 0.5. The same on a
    `ProbeWindow`'s `Flag`: `flagSets == 1` after ten steps across the key.
  - "odd deltas": `step(0.f)` writes nothing; `step(-1.f)` writes nothing
    and moves no time; `step(10.f)` on a 1 s track lands on the end value;
    `step(std::nanf(""))` is ignored; a key holding a NaN float is refused
    when the track is made.
- [ ] **Code:** clamp each computed value to `min` and `max` before the
  write. A discrete property writes only when its stepped value differs
  from the last written.
- [ ] **Commit:** `Animator: refuse unsafe tracks, clamp to property limits, step discrete kinds`

### Task 2.3: One writer, and re-entry

**Files:**
- Modify: `src/guilib/src/animator.cpp`
- Test: `tests/animator_test.cpp`

**Interfaces:**
- Produces: no new signature. Before each write a track reads the property
  and compares it with the value it last wrote; a difference ends the
  track with `onDone(false)` and leaves the value. After each write it
  reads again; a value that differs from the one written (after the clamp)
  means the setter refused: the track ends with one warning.
- A text kind (Enum, Image, Font, String, Text) has many spellings for one
  value, and `get` returns one of them (`ChildAlign` takes
  `vcenter | hcenter` and reads back `hcenter | vcenter`). For these kinds
  the value a track remembers as last written is the read-back after its
  write, and the refusal test does not run.
- `step` walks the slots by index up to the count at its start, frees
  slots only after the walk, and after each setter returns checks the
  slot's generation and target before it touches the track again.

- [ ] **Tests:** `test_writers()`:
  - direct write: a 1 s `Backcolor` track, `step(0.3f)`, then
    `p->setBackColor(green)`, `step(0.3f)`: the colour is green, the track
    is gone, `onDone(false)` ran once.
  - refusal: a track on a `ProbeWindow`'s `Stubborn`: one warning, the
    track gone after the first step, `stubbornSets == 1`.
  - "destroy in setter": a `Size` track on a window whose `On_Sized`
    handler destroys the window (and a second case: its parent). `step`
    returns, `hasTracks()` is false afterwards, and a track on a sibling
    wrote its value in the same step.
  - start in handler: an `onDone` that starts a new track on the same
    property: the new one runs from the next step.
  - cancel in handler: an `On_Sized` handler that cancels the running
    track through its handle: no crash, no further write.
  - "reset with live tracks": 100 tracks, then `sys.reset()`:
    `hasTracks()` is false, and a new layout animates as before.
  - two `System` objects: a track in one does not run when the other
    ticks.
- [ ] **Code:** as above.
- [ ] **Commit:** `Animator: a direct write ends a track; handlers may destroy, cancel and start`

### Task 2.4: Pause while hidden, statistics

**Files:**
- Modify: `src/guilib/src/animator.cpp`
- Test: `tests/animator_test.cpp`, `tests/frame_damage_test.cpp`

**Interfaces:**
- Produces: a track whose target, or any ancestor, has `getVisible()`
  false keeps its time still, unless `runWhenHidden` is set or the property
  is `Visible`. `stats().paused` counts them. A window outside the root's
  tree counts as hidden.

- [ ] **Tests:**
  - a forever track (`repeats = 0`, 1 s) on a child of a hidden panel:
    ten `step(0.1f)` calls write nothing; show the panel, one step writes;
    the value continues from time 0.1, not 1.1.
  - `runWhenHidden = true`: writes while hidden.
  - a `Visible` track on a hidden window runs and shows it.
  - `frame_damage_test`: with one forever track on a hidden window, after
    a first `draw()`, `sys.tick(0.016f)` then `sys.draw()` returns false.
    With no track at all the same holds (the idle branch).
- [ ] **Code:** as above. The hidden test walks the parent chain once per
  track per step.
- [ ] **Commit:** `Animator: a track pauses while its target is hidden`

### Task 2.5: Render-only properties

**Files:**
- Modify: `src/guilib/src/window.h`, `window.cpp`, `renderer.h`,
  `renderer.cpp`, `properties.cpp`, `system.cpp` (hit testing)
- Test: `tests/render_props_test.cpp` (new), `tests/draw_cache_test.cpp`

**Interfaces:**
- Produces:

```cpp
// renderer.h
struct RenderTransform
{
	vec2 scale = vec2(1.f, 1.f);	// final = p * scale + offset
	vec2 offset = vec2(0.f, 0.f);
	Color modulate = Color(1.f, 1.f, 1.f, 1.f);
	Rect clip;						// in final space
	unsigned id = 0;				// 0: none
};
void Renderer::setRenderTransform(const RenderTransform* t);	// null: none
const RenderTransform* Renderer::getRenderTransform() const;
unsigned Renderer::nextTransformId();
// DrawCache::Key gains: unsigned xform = 0; compared in operator==

// window.h
Color getModulate() const;     void setModulate(Color c);
float getOpacity() const;      void setOpacity(float alpha);	// Modulate's alpha, clamped to [0, 1]
point getTranslate() const;    void setTranslate(point t);
point getScale() const;        void setScale(point s);
point getPivot() const;        void setPivot(point share);
bool getTransformInput() const; void setTransformInput(bool on);
```

- Storage: `std::unique_ptr<RenderProps> m_renderProps` on `WindowBase`,
  null until a setter stores a value that is not the default (`1 1 1 1`,
  `0 0`, `1 1`, `0.5 0.5`, false). Each setter calls `invalidate()`.
- Registered on `WindowBase`: `Modulate`, `Opacity` (`min=0;max=1`),
  `Translate`, `Scale` (`scalar=both`), `Pivot`, `TransformInput`
  (`animate=no`), all with `render=yes`.
- `WindowBase::draw`: when `m_renderProps` is set, compose this window's
  transform with the renderer's current one, about the pivot point
  `destrect.pos + pivot * destrect.size`, with `clip` set to the incoming
  `clip` mapped by the outer transform; take a new id from
  `nextTransformId()` only when the composed value differs from the one
  this window composed last frame; set it for the window and its children;
  restore the outer one on the way out. `drawSelf` stores
  `renderer.getRenderTransform()`'s id (0 for none) in `key.xform`.
- `Renderer::addQuad(p0, p1, p2, p3, ...)`: with a transform set, map the
  four points, multiply the four colours by `modulate`, then clip against
  `clip`: a quad whose sides lie on the axes is cut with its texture
  rectangle in proportion; any other quad is dropped when its bounds lie
  outside `clip` and kept whole otherwise.
- Input: `WindowBase::hitTest` and `transformToWndCoord` map the point
  back through a window's `Translate` and `Scale` when that window has
  `TransformInput` set. A window without it, or with no render properties,
  runs the code it runs today.

- [ ] **Tests:** `render_props_test`, on the `NullDevice`, which keeps the
  drawn quads:
  - a Panel at `10 10 100 50` with `Translate = 5 -3`: its quads' bounds
    are `15 7 115 57`; `getArea()` is unchanged; no `On_Moved` ran.
  - `Scale = 2` about the default pivot: bounds `-40 -15 160 85`; a child
    Label's quads lie inside those bounds.
  - `Modulate = 1 1 1 0.5`: every quad colour's alpha of the panel and of
    its child is half what it was.
  - `setOpacity(0.25f)` reads back as `getModulate().a == 0.25f`.
  - nested: a translated child inside a scaled parent lands at
    `parent(childPos + translate)`.
  - clip: a panel translated half out of a parent sized `100 100` leaves
    no quad point outside the parent's rectangle.
  - input: with `Translate = 200 0`, `sys.getTargetWindow(point(20, 20))`
    is the panel and `point(220, 20)` is not; with `TransformInput` set it
    is the other way round.
  - defaults: after `setScale(point(1, 1))` on a fresh window,
    `m_renderProps` is still null (through a `hasRenderProps()` accessor
    kept for tests).
  - `draw_cache_test`: a frame after `setTranslate` renders the window and
    its children (`DrawCacheStats::rendered` equals the subtree size) and
    the frame after that reuses all of them; verify mode reports no
    mismatch over both.
  - no layout: `layoutSolveCount()` does not change over any of the above.
- [ ] **Code:** as above.
- [ ] **Green:** plus `tools/phase_gate.sh origin/master`: screenshots
  identical (nothing sets these properties yet).
- [ ] **Commit:** `Add render-only properties: Modulate, Opacity, Translate, Scale, Pivot, TransformInput`

### Task 2.6: Lua API

**Files:**
- Modify: `src/guilib/src/systemscript.cpp`, `docs/scripting.md`,
  `scripting.info.lua`
- Test: `tests/script_test.cpp`

**Interfaces:**
- Produces in Lua:
  - `wnd:animate{ <Property> = value, ..., duration = s, easing = "name", delay = s, repeats = n, reverse = bool, repeatDelay = s, speed = k, restore = bool, whenHidden = "run", name = "text", onDone = function(finished) end }`
    returns an `Animation`. Every key that is not an option names a
    property; its value is the property's Lua type (`Color`, `Point`,
    `Size`, `Rect`, number, boolean) or its text form. A number for a
    `scalar=both` property fills both axes. `repeats = "forever"` is 0.
    Without `duration` the scheme's `<Transitions>` duration applies.
  - `Animation`: `cancel()`, `finish()`, `restore()`, `isRunning()`. One
    `Animation` holds the handles of every property in the call.
  - `wnd:stopAnimations()`; `gui:animationStats()` returning
    `{ tracks = n, paused = n, writes = n, layoutWrites = n, list = { { window = name, property = name, forever = bool }, ... } }`.
  - `wnd:setState(name, on)`, `wnd:hasState(name)`, bound to
    `setStateBits` and `hasState` (names as `parseStateName` takes them;
    `setState` accepts only `User1`..`User4` and warns for any other).
- An unknown property name, or a value that does not fit, warns once and
  leaves that property out; the others in the call still run.

- [ ] **Tests:** in `script_test`, Lua run through the script system:
  - `a = w:animate{ Backcolor = Color(1, 0, 0, 1), duration = 1, easing = "linear" }`,
    two `gui:tick`-equivalent steps from C++: the colour is half way;
    `a:isRunning()`; `a:finish()` gives red.
  - `w:animate{ Scale = 0.5, duration = 0.1 }` then a 0.1 s step:
    `getScale() == point(0.5, 0.5)`.
  - `onDone` runs with `true`; after `a:cancel()` it runs with `false`.
  - `w:animate{ NoSuch = 1, Opacity = 0, duration = 0.1 }`: one warning,
    opacity animates.
  - `w:setState("User1", true)` then `w:hasState("user1")`;
    `w:setState("Hovered", true)` warns and changes nothing.
  - `gui:animationStats().tracks` equals the live count.
- [ ] **Code:** as above.
- [ ] **Commit:** `Lua: wnd:animate, Animation handles, animation statistics, user states`

### Task 2.7: Benchmarks

**Files:**
- Create: `tests/style_bench.cpp` (built with the tests, not added to ctest)
- Modify: `CMakeLists.txt`, `docs/performance.md`

**Interfaces:**
- Produces: `style_bench <bin/data> [scenario]`, printing one line per
  scenario: name, windows, median milliseconds of 200 runs. Scenario
  `tracks`: 10,000 Panels, one running `Backcolor` track each, time of one
  `Animator::step`. Scenario `idle`: the same windows and no track, time
  of `System::tick`.

- [ ] **Code:** as above.
- [ ] **Green:** run on an idle machine. Targets: `tracks` under 1.0 ms
  with the props accessor of task 1.7 (record the fallback's number too);
  `idle` equal to the base's `System::tick` within noise. Put both numbers
  in `docs/performance.md` under a new heading "Styles and animation".
- [ ] **Commit:** `Add style_bench with the 10,000-track and idle-tick scenarios`

### Task 2.8: Gallery row, docs, phase gate

**Files:**
- Modify: `bin/data/guitest/test.xml`, `bin/data/guitest/test.lua`,
  `bin/data/guitest/controls.script`, `README.md`, `docs/scripting.md`
- Create: `docs/animation.md`

- [ ] **Gate first:** `tools/phase_gate.sh origin/master` on the commit
  before the gallery changes: identical screenshots, clean verify mode,
  timings and stress harness as in task 1.8.
- [ ] **Code:** a gallery row "Animation" with four buttons, each starting
  one animation on a sample panel when clicked and none before: a press
  pop (`Scale` 1 to 0.96 to 1 with `quad-out` then `back-out`), a fade
  (`Opacity`), a slide (`Translate`), a colour change (`Backcolor`).
  `controls.script` clicks each, steps time past its end and checks the
  end value with `Gallery.expect`. `docs/animation.md` covers the Lua and
  C++ API, the rules of tasks 2.2 to 2.4 and the render-only properties.
  README: the feature list and the LVGL comparison row.
- [ ] **Green:** `tools/phase_gate.sh origin/master --allow-diff "gl metal vulkan software"`:
  the differing pixels lie inside the new row; `guitest --still` still
  reports unchanged frames (`tools/benchmark.py --static-frames 1000`).
- [ ] **Commit:** `Gallery: an animation row; docs/animation.md`
- [ ] Stop for the user: the phase 2 pull request.

---

## Phase 3: Styles

### Task 3.1: Selectors

**Files:**
- Create: `src/guilib/src/selector.h`, `src/guilib/src/selector.cpp`
- Test: `tests/style_test.cpp` (new)

**Interfaces:**
- Produces:

```cpp
struct Selector
{
	std::string type;					// empty: any
	std::vector<std::string> classes;	// sorted, no repeats
	std::string name;
	unsigned short states = 0;
	std::string part;

	/// One compound. False, with a message in error, for anything else:
	/// a space or '>' between parts gets "combinators are not supported".
	static bool parse(const std::string& text, Selector& out, std::string& error);
	/// name 0x10000, each class 0x100, type 1
	unsigned weight() const;
	/// Type against a window's class chain (derived classes match),
	/// classes as a subset, name exact. States are not looked at.
	bool matches(const std::vector<std::string>& typeChain, const std::vector<std::string>& classes, const std::string& name) const;
};
```

- [ ] **Tests:** `test_selectors()`:
  - `"Button.danger:hovered"`: type `Button`, classes `{danger}`, states
    `State::Hovered`, weight `0x101`.
  - `"#OkButton"`: weight `0x10000`. `".a.b"`: weight `0x200`.
  - `"Button:pressed:focused"`: states `Pressed | Focused`.
  - `"Slider::track"`: part `track`.
  - `" Button "` parses; `""`, `"Button Label"`, `"Panel > Button"`,
    `"Button:glowing"`, `"..a"`, `"#"`, `"Button::"` do not, each with a
    message.
  - matching: `Button` matches the chain of an ImageButton
    (`{ImageButton, Button, Label, WindowBase}`) and not a Label's;
    `.a.b` matches classes `{a, b, c}` and not `{a}`.
- [ ] **Code:** as above.
- [ ] **Commit:** `Add style selectors: type, class, name, state and part in one compound`

### Task 3.2: Sheets

**Files:**
- Create: `src/guilib/src/stylesheet.h`, `src/guilib/src/stylesheet.cpp`
- Test: `tests/style_test.cpp`, data in `bin/data/guitest/styles/`

**Interfaces:**
- Consumes: `Selector`, `Easing::parse`, `StateTransition::parseDuration`.
- Produces:

```cpp
struct TransitionSpec
{
	std::vector<std::string> properties;	// empty: every property the change touches
	float duration = 0.f;
	Easing easing;
	float delay = 0.f;
};

struct StyleDeclaration
{
	std::string property;
	std::string text;		// the value as written, or "$name"
	int line = 0;
};

struct StyleRule
{
	Selector selector;
	std::vector<StyleDeclaration> declarations;
	std::vector<TransitionSpec> transitions;
	unsigned order = 0;		// position in the sheet
};

class StyleSheet
{
public:
	/// Reads a <Styles> file. Null, with an error logged, when the file
	/// is missing or is not XML with a <Styles> root.
	static std::shared_ptr<StyleSheet> load(System& system, const std::string& file);
	static std::shared_ptr<StyleSheet> parse(System& system, xml::node styles, const std::string& source);
	const std::string& source() const;
	const std::vector<StyleRule>& rules() const;
	/// Rules whose selector can match this type chain, classes and name,
	/// through an index by type, class and name.
	void candidates(const std::vector<std::string>& typeChain, const std::vector<std::string>& classes,
		const std::string& name, std::vector<const StyleRule*>& out) const;
	bool usesVariable(const std::string& name) const;
};
```

- XML as in the spec: `<Styles>` holds `<Style select="...">`; each child
  element of a `<Style>` is a declaration named by its tag, except
  `<Transitions properties="A B" duration="0.15" easing="standard" delay="0"/>`.
- At load: a selector that does not parse skips its rule with a warning
  (`<source>: <select text>: <error>`); a declaration in a rule with a
  type whose class chain lacks the property warns and is skipped; a
  `:hovered` or `:pressed` rule setting `Pos` or `Size` warns and stays.

- [ ] **Tests:** `test_sheets()`:
  - the spec's four-rule example parses to four rules, with
    `rules()[0].transitions[0].properties == {"Backcolor", "Forecolor"}`
    and `duration == 0.15f`.
  - `candidates` for a Button with class `danger` returns the `Button`,
    `Button:hovered` and `Button.danger:pressed` rules and not `.title`.
  - "bad sheet input": a sheet with a broken selector, `<NoSuchProp>` under
    `Button`, `<Backcolor>red</Backcolor>` and `<Backcolor>$undefined</Backcolor>`
    loads; the log holds one warning for each of the first two at load;
    the good rules are all present.
  - a missing file returns null with one error.
  - a `:hovered` rule with `<Pos>` logs the loop warning.
- [ ] **Code:** as above.
- [ ] **Commit:** `Add style sheets: <Styles> files, rules, transitions, an index for matching`

### Task 3.3: Engine: matching and the cascade

**Files:**
- Create: `src/guilib/src/styleengine.h`, `src/guilib/src/styleengine.cpp`
- Modify: `src/guilib/src/window.h`, `window.cpp`, `system.h`, `system.cpp`,
  `src/guilib/guilib.h`
- Test: `tests/style_test.cpp`

**Interfaces:**
- Consumes: `StyleSheet`, `PropertyTable`, `StyleValue`.
- Produces:

```cpp
class StyleEngine
{
public:
	explicit StyleEngine(System& system);

	/// Layers in rising order. "template", "scheme" and "app" exist from
	/// the start, in that order.
	void addLayer(const std::string& name, const std::string& after);
	void addSheet(const std::shared_ptr<StyleSheet>& sheet, const std::string& layer = "app");
	void removeSheet(const std::shared_ptr<StyleSheet>& sheet);

	/// The window has its name and classes: match it. Cheap when no sheet
	/// is loaded and the window has no class and no local style.
	void windowReady(WindowBase& wnd);
	void windowDestroyed(WindowBase& wnd);
	void classesChanged(WindowBase& wnd);
	void stateChanged(WindowBase& wnd);	// queues
	void flush();						// resolves each queued window once

	std::size_t pending() const;
	std::size_t matchCount() const;		// MatchedRules built since the start
	std::size_t resolveCount() const;	// Resolved blocks built since the start
	std::size_t generation() const;		// rises when sheets or variables change
};

// WindowBase
void addClass(const std::string& name);
void removeClass(const std::string& name);
bool hasClass(const std::string& name) const;
std::string getClasses() const;				// "a b", sorted
void setClasses(const std::string& spaceSeparated);
private: StyleData* m_style = nullptr;		// the engine's; null for an unstyled window

// System
StyleEngine& styles() { return m_styles; }
void updateStyles() { if (m_styles.pending()) m_styles.flush(); }
// System::updateLayouts, first line: updateStyles();
```

- `StyleData` (private to `styleengine.cpp`): the window's classes, its
  `MatchedRules*`, its current `Resolved*`, its local declarations, and per
  property held the base value, the own flag and value, and the value last
  written (task 3.4 fills those in).
- `MatchedRules`: the candidate rules of every sheet, each declaration
  resolved to a `PropId` and a parsed `StyleValue` for this window type,
  sorted by the cascade key of the spec (state weight, layer and sheet
  order, selector weight, source order). Interned by (type name, classes,
  name when any rule names it, engine generation).
- `Resolved`: for one `MatchedRules` and one state mask, the winning
  `(PropId, StyleValue)` pairs sorted by id, plus the transition specs in
  force. Memoised by `mask & statesTheRulesMention`.
- `WindowBase::setStateBits`, `addClass`, `removeClass` and `setName` call the
  engine only when `m_style` is set or (for classes) to create it.
  `WindowBase::onChildAdd` calls `windowReady` for the added subtree when
  `generation() != 0`. `addSheet` and `removeSheet` raise the generation
  and re-match every window under the root, the tooltip, the menu and the
  drag container.
- A flush applies a changed `Resolved` by walking the old and the new
  block side by side: set a property with a new value, and return a
  property that left the block to its own or base value (task 3.4). A
  window marked again during the flush is resolved in the same call, up
  to 8 passes.

- [ ] **Tests:** `test_cascade()`, each on a fresh `System` with sheets
  built from strings through `StyleSheet::parse`:
  - an unstyled window: with no sheet, after loading the gallery layout,
    every window's style pointer is null (`hasStyleData()` accessor for
    tests) and `pending() == 0`.
  - type: `Button { Forecolor: red }` colours a Button and an ImageButton
    and not a Label.
  - state before origin: with `Button:hovered { Backcolor: A }` in the
    scheme layer and `Button { Backcolor: B }` in the app layer, a hovered
    Button shows A.
  - state weight: with `:hovered` A and `:pressed` B, a Button with both
    bits shows B; with `:disabled` C added and the bit set, C.
  - several states: `Button:pressed:focused` applies only with both bits.
  - origin: the same selector in scheme and app: app wins.
  - selector weight: `#Ok` beats `.danger` beats `Button`, whatever their
    order in the sheet.
  - source order: two `Button` rules, the later wins.
  - leave: a hovered Button returns to its earlier colour when the bit
    clears.
  - classes: `addClass("danger")` applies `.danger` at the next flush;
    `removeClass` takes it back.
  - queue: ten `setStateBits` flips in a row, then one `updateStyles()`:
    `resolveCount()` rose by at most 1 and, with a rule setting `Level` on
    a `ProbeWindow`, `levelSets` rose by at most 1.
  - sharing: 100 Buttons with the same classes: `matchCount()` rose by 1.
  - no interest: a `Focused` change on a window whose rules mention only
    `Hovered` builds no new `Resolved` and calls no setter.
  - a sheet added after the windows exist styles them; removed, they
    return to their earlier values.
  - a window made by `createWindow(type, name)` after the sheet loaded is
    styled once it joins the tree.
  - a flap: `Hovered` on and off before the flush calls no setter.
  - a late bad value: `.x { Backcolor: red }` (no type, so unchecked at
    load) on a Panel with class `x`: one warning naming the sheet's source
    and the selector, however many windows match, and the rule's other
    declarations apply.
- [ ] **Code:** as above.
- [ ] **Commit:** `Add the style engine: matching, the cascade, resolved blocks, a change queue`

### Task 3.4: Own values, local styles, the loader

**Files:**
- Modify: `src/guilib/src/styleengine.h`, `styleengine.cpp`,
  `windowmanager.cpp`, `windowmanager.h`
- Test: `tests/style_test.cpp`, data in `bin/data/guitest/styles/`

**Interfaces:**
- Produces:

```cpp
// StyleEngine
/// The window's own XML node set this property: stateless sheet rules
/// leave it alone. The loader calls it after init() has run.
void markOwn(WindowBase& wnd, const std::string& property);
/// A local declaration; states 0 for none.
bool setLocalStyle(WindowBase& wnd, unsigned short states, const std::string& property, const std::string& text);
void clearLocalStyles(WindowBase& wnd);
```

- `WindowManager::createWindow(parent, node, newWindows)`, after
  `loadWindowProperties(wnd, n)`: reads the node's `class` attribute into
  `addClass` (a template's root `class` was read the same way inside
  `createFromFile`, so the two add up); calls `markOwn` for each child
  element name of the instance's `<Properties>` that
  `PropertyTable::find` knows, only when the engine has a sheet or the
  window has style data; reads each `<Style state="a b">` child of the
  window node into `setLocalStyle` (no `state` attribute: states 0); then
  calls `windowReady`. Template nodes loaded by `createFromFile` mark
  nothing.
- Local declarations rank as the top origin. A stateless local declaration
  and an own value are the same thing: the later one stands.
- Before the engine writes a property it compares the field with the value
  it last wrote there. A difference is a direct write: that value becomes
  the window's own and shows at once. The first time the engine writes a
  property of a window it records the field's value as the base.
- For a text kind the value "last wrote" is the read-back after the write
  (see task 2.3): another spelling of the same value is no direct write.

- [ ] **Tests:** `test_own_values()`:
  - a sheet's `Button { Forecolor: red }` loses to an instance node with
    `<Forecolor>0 1 0 1</Forecolor>`, and `Button:hovered { Forecolor: blue }`
    wins over it while hovered and gives green back after.
  - template rank: `base/label.xml` sets `Font` to `Default`; a sheet's
    `.title { Font: Caption }` wins on a `<Label class="title" file="base/label.xml">`.
  - "instance over template child": a FrameWindow template with a child
    `Title`; a layout node names that child again with `class="big"` and
    `<Forecolor>`: the child has class `big`, and its `Forecolor` is its
    own (a stateless sheet rule does not change it).
  - direct write: a styled Button, then `b->setForeColor(yellow)` from
    C++, then a hover and a leave: yellow is back, not the sheet's value.
  - base: a property set only by a `:hovered` rule returns to the value
    the constructor gave when the bit clears.
  - local: `<Style state="hovered"><TextGlowSize>4</TextGlowSize></Style>`
    applies while hovered; a local stateless `<Style>` beats a sheet's
    stateless rule and loses to the sheet's `:hovered` rule.
  - `class="a b"` on a node gives `getClasses() == "a b"`.
  - no sheet, no class, no `<Style>`: loading the gallery calls `markOwn`
    zero times (a counter) and leaves every style pointer null.
- [ ] **Code:** as above. Update `docs/xml-reference.md` and
  `web/playground/schema.json` for `class` and `<Style>`.
- [ ] **Commit:** `Styles: a window's own values, local <Style> nodes, class attributes`

### Task 3.5: Style transitions

**Files:**
- Modify: `src/guilib/src/animator.h`, `animator.cpp`, `styleengine.cpp`
- Test: `tests/style_test.cpp`

**Interfaces:**
- Produces:

```cpp
// Animator
/// A track the style engine owns. A second call on the same property
/// retargets it from the value on screen; when `to` is the value the
/// running track started from and its easing is monotonic, it retraces
/// its way in the time it has spent.
AnimHandle transition(WindowBase& target, PropId prop, const StyleValue& to, const TransitionSpec& spec);
bool isStyleTrack(AnimHandle h) const;
```

- The engine starts a transition for a changed property when a
  `TransitionSpec` in force covers it (the spec of the highest ranked
  matching rule that names the property, or has an empty list), the
  property is continuous and animatable, and the window was drawn in the
  last frame (`m_lastDrawn + 1 >= System::getDrawCount()`). Otherwise it
  sets the value.
- Each write of a style track updates the engine's last-written value for
  that property, never the own value.
- While an explicit track (`animate`, `animateTo`) runs on a property the
  engine skips it; when that track ends with `Restore`, is restored, or is
  cancelled by `resetStyles`, the engine applies its value. A track that
  ends with `Hold` leaves its value as the window's own.

- [ ] **Tests:** `test_transitions()`:
  - `Button { Transitions: Backcolor 1s linear }` and
    `Button:hovered { Backcolor: white }` over a black base: after a draw,
    hover, flush and `tick(0.25)`, the colour is a quarter of the way.
  - interrupted: leave at 0.5 s: 0.25 s later the colour is a quarter of
    the way and falling; at the end it is black, and the own value was
    never anything but black (hover again later returns to black).
  - not covered: `Forecolor` changing in the same rule switches at once.
  - off screen: a hover on a window not drawn last frame sets the colour
    with no track.
  - explicit over style: `animateTo` on `Backcolor`, then a hover: the
    explicit track keeps writing; after `restore`, the hover colour shows.
  - "destroy during apply": a styled window whose `On_Sized` handler
    destroys it, with a `:hovered { Size }` rule: the flush completes and
    the other queued windows get their values.
  - a discrete property (`Font`) under a transition switches at once.
- [ ] **Code:** as above.
- [ ] **Commit:** `Styles: transitions on the animator, retargeted from the value on screen`

### Task 3.6: Variables and the scheme

**Files:**
- Modify: `src/guilib/src/styleengine.h`, `styleengine.cpp`,
  `windowmanager.cpp`, `bin/data/scheme/default.scheme` (no sheet added;
  comment only)
- Test: `tests/style_test.cpp`, data in `bin/data/guitest/styles/`

**Interfaces:**
- Produces:

```cpp
// StyleEngine
void setVar(const std::string& name, const std::string& text);
bool getVar(const std::string& name, std::string& text) const;
```

- `WindowManager::loadScheme`: each scheme `<Colors>` entry becomes a
  variable of its name; `<Vars><Var name="gap" value="8"/></Vars>` adds
  more; each `<Styles file="..."/>` child of the scheme loads into the
  `scheme` layer. `getSchemeColor` keeps working from the same map.
- A declaration whose text is `$name` takes the variable's text and parses
  it for the property's kind when the `MatchedRules` is built. An
  undefined variable warns once per sheet and skips the declaration.
- `setVar` raises the generation only when a loaded sheet uses the name,
  and re-matches styled windows only.

- [ ] **Tests:** `test_variables()`:
  - `Button { Forecolor: $text }` with the scheme colour `text`: a Button
    shows it; `gui::System::getSchemeColor("text", ...)` returns the same.
  - `setVar("text", "1 0 0 1")`: the Button is red after a flush; a window
    with no style data was not visited (`matchCount()` rose only for
    styled window groups).
  - `setVar` on a name no sheet uses leaves `generation()` unchanged.
  - `Button { Forecolor: $undefined }`: one warning for the sheet, the
    declaration skipped, the rule's other declarations applied; defining
    the variable later applies it.
  - a scheme file with `<Styles file="guitest/styles/test.styles"/>`
    styles a window loaded afterwards.
- [ ] **Code:** as above.
- [ ] **Commit:** `Styles: variables from the scheme's <Colors> and <Vars>, scheme sheets`

### Task 3.7: Reset, reload, explain, Lua, inspector

**Files:**
- Modify: `src/guilib/src/styleengine.h`, `styleengine.cpp`,
  `systemscript.cpp`, `propertylist.cpp`, `app/guitest/ui_application.cpp`
  (file watcher), `docs/scripting.md`, `scripting.info.lua`
- Test: `tests/style_test.cpp`, `tests/script_test.cpp`,
  `tests/propertylist_test.cpp`

**Interfaces:**
- Produces:

```cpp
// StyleEngine
void resetStyles(WindowBase& wnd);	// cancels its tracks, resolves again from base, own, rules and state
void resetAll();
/// Reads the file again and swaps the sheet in its place. False, with the
/// old sheet kept, when the new text does not load.
bool reload(const std::string& file);

struct StyleExplanation
{
	enum Origin { Base, Own, Styled, Animated } origin = Base;
	std::string value;		// the value shown, as text
	struct Entry { std::string source, selector, value; bool won = false; };
	std::vector<Entry> entries;	// every declaration that matched, strongest first
};
StyleExplanation explain(WindowBase& wnd, const std::string& property);
```

- Lua: `wnd:addClass(name)`, `wnd:removeClass(name)`, `wnd:hasClass(name)`,
  `wnd:setStyle{ <Property> = value, ..., state = "hovered pressed" }`,
  `wnd:resetStyles()`, `gui:resetStyles()`, `gui:loadStyles(file [, layer])`,
  `gui:setVar(name, value)`, `gui:explainStyle(wnd, property)` returning
  `{ origin = "styled", value = "...", entries = { { source =, selector =, value =, won = }, ... } }`.
- PropertyList: for a target with style data, a row's name cell gains
  ` (own)` or ` (styled)`; a target without style data shows what it shows
  today.
- guitest's file watcher (efsw) calls `styles().reload(file)` for a changed
  `.styles` file.

- [ ] **Tests:**
  - reset: a styled, hovered Button with a running explicit track:
    `resetStyles` leaves no track and the hover value on screen.
  - "reload": a sheet file rewritten on disk with another colour, then
    `reload`: styled windows show it; a rewrite that is not XML returns
    false and keeps the old look; `System::reset(false, true)` followed by
    loading the layout again styles it as the first load did, with
    `pending() == 0` after one flush.
  - explain: for the state-before-origin case of task 3.3, the first entry
    is the `:hovered` rule with `won == true`, the second the app rule;
    origin is `Styled`. On an own value: `Own`. During an explicit track:
    `Animated`.
  - Lua: each function above, once, with its effect checked from C++.
  - PropertyList: a styled target shows `Backcolor (styled)`; the gallery's
    default target shows its rows unchanged.
- [ ] **Code:** as above.
- [ ] **Commit:** `Styles: reset, hot reload, gui:explainStyle, Lua bindings, inspector marks`

### Task 3.8: Benchmarks

**Files:**
- Modify: `tests/style_bench.cpp`, `docs/performance.md`

**Interfaces:**
- Produces: scenario `state-flip`: 10,000 Buttons under one sheet with a
  `:hovered` rule, all flipped, time of one `updateStyles()`. Scenario
  `styled-load`: a generated 4,000-window layout loaded with a 200-rule
  sheet, against the same load with no sheet. Scenario `unstyled-flip`:
  10,000 flips with no sheet loaded.

- [ ] **Green:** targets on an idle machine: `state-flip` under 1.0 ms;
  `styled-load` within 10% of the load with no sheet; `unstyled-flip`
  under 0.02 ms. Record the numbers in `docs/performance.md`.
- [ ] **Commit:** `style_bench: state flips and a styled load`

### Task 3.9: Gallery, docs, phase gate

**Files:**
- Create: `bin/data/guitest/styles/gallery.styles`, `docs/styles.md`
- Modify: `bin/data/guitest/test.xml`, `test.lua`, `controls.script`,
  `README.md`, `docs/xml-reference.md`, `web/playground/schema.json`

- [ ] **Gate first:** `tools/phase_gate.sh origin/master` on the commit
  before the gallery changes, plus the stress harness, as in task 1.8.
- [ ] **Code:** a gallery row "Styles": three buttons in a panel that loads
  `gallery.styles` from Lua into the `app` layer when the row is first
  shown (classes `primary` and `danger`, hover and press colours with a
  0.15 s transition, a local `<Style state="hovered">` glow), and a button
  that swaps a variable. The sheet's selectors all carry a class or a
  name, so no other gallery window matches. `controls.script` hovers and
  presses each and checks colours with `Gallery.expect`.
  `docs/styles.md`: selectors, the cascade with the LVGL and CSS
  difference, own values, variables, transitions, `gui:explainStyle`.
- [ ] **Green:** `tools/phase_gate.sh origin/master --allow-diff "gl metal vulkan software"`:
  differing pixels inside the new row only.
- [ ] **Commit:** `Gallery: a styles row; docs/styles.md`
- [ ] Stop for the user: the phase 3 pull request.

---

## Phase 4: Timelines

### Task 4.1: Definitions and instances

**Files:**
- Create: `src/guilib/src/timeline.h`, `src/guilib/src/timeline.cpp`
- Modify: `src/guilib/src/animator.h`, `animator.cpp`
- Test: `tests/timeline_test.cpp` (new)

**Interfaces:**
- Consumes: `Animator`, `AnimKey`, `PropertyTable`, the writer rules of
  tasks 2.2 and 2.3.
- Produces:

```cpp
struct TimelineKey { float time = 0.f; std::string value; Easing easing; };

struct TimelineTrack
{
	float at = 0.f;				// start, in the timeline's time
	std::string target = ".";	// ".", a child's name, or names joined by '/'
	std::string property;
	std::vector<TimelineKey> keys;
	bool fromCurrent = false;	// the first key is the value at bind
	bool relative = false;		// values add to the value at bind ("by")
};

class TimelineDef
{
public:
	void add(const TimelineTrack& track);
	void addNested(const std::shared_ptr<const TimelineDef>& def, float at);
	void label(const std::string& name, float time);
	void marker(float time, const std::string& name);
	float duration() const;		// the latest end of any track or nested definition
	bool labelTime(const std::string& name, float& time) const;
};

class Timeline
{
public:
	void play();   void pause();   void resume();
	void stop();					// back to the values captured at bind
	void reverse();					// turns round where it is
	void seek(float time, bool fireMarkers = false);
	bool seek(const std::string& label, bool fireMarkers = false);
	void setProgress(float share);	// 0..1 of the duration
	void setSpeed(float speed);
	void setRepeats(int runs);		// 0: forever
	void onDone(std::function<void()> f);
	void onMarker(std::function<void(const std::string&)> f);
	bool isPlaying() const;
	float time() const;
	float duration() const;
};

// Animator
/// Resolves targets from root and parses values for their properties. A
/// track whose target or property is missing, or whose value does not
/// parse, warns and is left out. Null for a forever timeline of duration 0.
std::shared_ptr<Timeline> bind(const std::shared_ptr<const TimelineDef>& def, WindowBase& root);
```

- A `Timeline` evaluates every track at its playhead in `Animator::step`
  while it plays, and at once in `seek` and `setProgress`. It holds no
  entries in the track pool; `hasTracks()` counts a playing timeline. Its
  writes follow the track rules: a direct write to a property takes that
  track out until the next `stop()` or `play()` from the start; a window
  that dies takes its tracks out.
- At bind each track captures its property's value. `relative` and
  `fromCurrent` resolve against it, so a replay does not drift.

- [ ] **Tests:**
  - three tracks at 0, 0.05 and 0.2 as in the spec's `appear` example:
    at 0.1 the first is half way, the second a fifth, the third untouched.
  - `seek(0.3)` while paused sets all three exactly; `setProgress(1)`
    gives every end value; `seek(0)` gives every start value.
  - `reverse()` at 0.3 runs back to 0 and fires `onDone` once.
  - `setRepeats(2)`: the playhead passes the end once and stops at the
    second end.
  - labels: `seek("settled")` equals `seek(labelTime)`; an unknown label
    returns false and moves nothing.
  - markers fire once each on the way forward, again on the way back, and
    not during `seek` unless asked.
  - relative: `Pos by 0 -12` played twice ends at the same place both
    times; `stop()` puts the captured position back.
  - nested: a definition added at 0.5 runs its tracks from 0.5.
  - missing target `Nope`: one warning, the other tracks play.
  - a direct write mid-play takes that track out, the others carry on.
  - the root destroyed mid-play: `step` returns, no timeline left.
  - `Pos` track on a laid-out target is left out with the task 2.2
    warning.
- [ ] **Code:** as above.
- [ ] **Commit:** `Add timelines: shared definitions, instances that seek, reverse and nest`

### Task 4.2: `<Animations>` in XML

**Files:**
- Modify: `src/guilib/src/timeline.h`, `timeline.cpp`, `windowmanager.cpp`,
  `system.h`, `system.cpp`, `docs/xml-reference.md`,
  `web/playground/schema.json`
- Test: `tests/timeline_test.cpp`, data in `bin/data/guitest/animation/`

**Interfaces:**
- Produces:

```cpp
class TimelineLibrary
{
public:
	/// scope null: global
	void define(const std::string& name, const std::shared_ptr<const TimelineDef>& def, WindowBase* scope);
	/// From `from` up through its parents, then the global ones.
	std::shared_ptr<const TimelineDef> find(const std::string& name, WindowBase& from) const;
	bool loadFile(System& system, const std::string& file);	// a file with an <Animations> root: global
	void windowDestroyed(WindowBase& wnd);
};
// System
TimelineLibrary& timelines();
std::shared_ptr<Timeline> timeline(const std::string& name, WindowBase& wnd);	// find + bind; null with a warning when not found

/// <Timeline name=...> with <Track target property from to by at duration easing>,
/// <Key time value easing>, <Label name time>, <Marker name time>, <Play timeline at>.
std::shared_ptr<const TimelineDef> parseTimeline(System& system, xml::node timeline, const std::string& source);
```

- `<Track>` short form: `to` or `by` with `duration` makes two keys;
  `from` left out sets `fromCurrent`. The long form holds `<Key>` children
  and ignores `from`, `to`, `by` and `duration`. `<Play>` nests another
  timeline of the same `<Animations>` block.
- `WindowManager::createWindow` reads an `<Animations>` child of a window
  node (layout or template) into the library with that window as scope.
  `loadScheme` reads `<Animations file="..."/>`.

- [ ] **Tests:** the spec's `appear` XML inside a FrameWindow node: found
  from a grandchild; target paths start at the FrameWindow; plays as the
  task 4.1 test. A global file is found last: a window-scoped timeline of
  the same name wins. A window destroyed drops its scoped definitions.
  A `<Track>` with neither keys nor `to` nor `by` warns and is left out.
- [ ] **Code:** as above.
- [ ] **Commit:** `Timelines from XML: <Animations> scoped to a window or global`

### Task 4.3: Lua controls and the sequence builder

**Files:**
- Modify: `src/guilib/src/systemscript.cpp`, `docs/scripting.md`,
  `scripting.info.lua`
- Test: `tests/script_test.cpp`

**Interfaces:**
- Produces in Lua: `gui:timeline(name, wnd)` returning a `Timeline` with
  `play`, `pause`, `resume`, `stop`, `reverse`, `seek(time | label)`,
  `setProgress`, `setSpeed`, `setRepeats(n | "forever")`, `onDone(f)`,
  `onMarker(f)`, `isPlaying`, `time`, `duration`; `gui:loadAnimations(file)`;
  `gui:sequence(wnd)` returning a builder with `to{ <Property> = value, ..., duration, easing, target = "path" }`,
  `parallel()` (the next step starts with the one before it), `wait(seconds)`,
  `call(f)` (a marker), `label(name)`, `play()` returning the `Timeline`.
- The builder produces a `TimelineDef` and binds it; each `to` step is one
  track per property with `fromCurrent` set.

- [ ] **Tests:** the spec's sequence (`Scale` 0.96 in 0.08, `Scale` 1 in
  0.2 with a parallel `Modulate`, a 0.1 wait, a call): the timeline's
  duration is `0.08 + 0.2 + 0.1`; at 0.08 the scale is 0.96; the call runs
  once, after the wait; `gui:timeline("appear", w):seek("settled")` works
  from Lua.
- [ ] **Code:** as above.
- [ ] **Commit:** `Lua: timelines and the sequence builder`

### Task 4.4: Gallery, docs, phase gate

- [ ] **Gate first**, as in task 2.8.
- [ ] **Code:** the gallery's animation row gains a panel with an
  `<Animations>` block (`appear`) and three buttons: play, reverse, and a
  slider bound to `setProgress`. `controls.script` drives them.
  `docs/animation.md` gains the timeline and sequence sections.
- [ ] **Green:** `tools/phase_gate.sh origin/master --allow-diff "gl metal vulkan software"`:
  differing pixels inside the row.
- [ ] **Commit:** `Gallery: a timeline with play, reverse and progress`
- [ ] Stop for the user: the phase 4 pull request.

---

## Phase 5: Skins on styles

Every task here ends with `tools/phase_gate.sh origin/master` showing
identical screenshots on four renderers and a clean verify run. A task that
cannot reach that stops and reports; it does not adjust the baseline.

### Task 5.1: props additions 3 and 4 (other repository)

As task 1.7, on a branch `callable-accessors`: `reg(name, getter, setter)`
accepts any callables (`std::function`-convertible, the object as first
argument), and a setter returning `bool` whose result `property::set`
passes on. Tests in the library; commit there; stop before any push; bump
the pin here when the user names the commit. Tasks 5.2 to 5.4 need
addition 4.

### Task 5.2: Image slots and the crossfade track

**Files:**
- Create: `src/guilib/src/imageslot.h`
- Modify: `src/guilib/src/animator.cpp`, `stylevalue.cpp`,
  `propertytable.cpp`
- Test: `tests/style_test.cpp`

**Interfaces:**
- Produces:

```cpp
/// An image a control draws, with the image it is changing from.
struct ImageSlot
{
	const Image* from = nullptr;
	const Image* to = nullptr;
	float weight = 1.f;	// how much of `to` shows
	const Image* shown() const { return to; }
};
/// Draws a slot as controls draw a state today.
void drawSlot(Renderer& r, const ImageSlot& slot, const Rect& dest, float z, const Rect& clip,
	const ColorRect& colors, ImageOps horz, ImageOps vert);
```

- An Image-kind property registered with the attribute `slot=yes` has a
  getter and setter over an `ImageSlot` member, taking and returning the
  image's name. A style transition on it runs a crossfade track: the
  setter stores `from` and `to`, the animator moves `weight` with the
  spec's easing and clamps it to [0, 1], and each step calls
  `invalidate()`. Turning back retraces, as `StateTransition` does.
- `drawSlot` with `weight == 1` or `from == nullptr` makes the same quads
  as today's single-image draw, and otherwise the same as
  `Renderer::drawBlend(from, to, weight, ...)`.

- [ ] **Tests:** a test control with one slot: the weights of a 0.15 s
  `standard` crossfade at each 16 ms step equal `StateTransition`'s for the
  same change, to the last bit; a reversal mid-way matches too.
- [ ] **Commit:** `Add image slots and the animator's crossfade track`

### Task 5.3: Templates as style rules

**Files:**
- Modify: `src/guilib/src/windowmanager.cpp`, `styleengine.cpp`
- Test: `tests/style_test.cpp`

**Interfaces:**
- Produces: `StyleEngine::addTemplateRules(const std::string& templateFile, const std::string& type, xml::node states)`.
  The loader calls it once per template file for a `<States>` or
  `<StateImagery>` node: each state element becomes a rule in the
  `template` layer, selected by a class the loader gives every window made
  from that template (`tpl-<file stem>`), with the state mask of the
  table below and one declaration per image attribute. The node's
  `transition` and `easing` attributes, or the scheme's `<Transitions>`,
  become that rule set's `TransitionSpec` over the slot properties.
  `setTransition` and `setTransitionEasing` edit the window's local spec.

| Template state | Selector states |
|---|---|
| `Normal` | none |
| `Hovered` | `:hovered` |
| `Pushed` | `:pressed` |
| `Disabled` | `:disabled` |
| Checkbox `Checked*` variants | `:checked` joined with the above |
| Editbox focus image | `:focused` |

- [ ] **Tests:** a Button from `base/button.xml` has the class
  `tpl-button`; the engine holds four template rules for it; two Buttons
  share one `MatchedRules`; a window made by type alone has no template
  class and no rules.
- [ ] **Commit:** `Read template <States> as style rules in the template layer`

### Task 5.4: Controls onto slots, one commit each

**Files:** per control, its `.h`, `.cpp`, its registrations in
`properties.cpp`, its checks in `tests/controls_test.cpp` and
`tests/transition_test.cpp`.

Order: Button (with ImageButton, Thumb, ScrollThumb), Checkbox, Editbox
(with Combobox, KeyBinder), Slider and ScrollBar, Progress (ProgressBar,
ImageBar), FrameWindow, the lists, Menu and Tooltip.

**Interfaces, per control:**
- Each image the control picks by state becomes an `ImageSlot` member and
  a registered slot property named after the template attribute with
  `Image` appended (`BackgroundImage`, `LeftImage`, `RightImage` for
  Button). `render()` draws each slot with `drawSlot` in place of its
  `shownFrom`/`shownTo`/`shownWeight` code. The control's `visualState()`
  override, its state members and its `init()` parsing of `<States>` stay
  until task 5.5, unused by `render()`.
- A control exposes each non-window piece a style should reach as a part:
  `virtual props::object_ref partObject(const std::string& name)` on
  `WindowBase` (invalid by default). The part list is the builder's, from
  each control's `render()`: at least Progress `fill`, Slider `track`,
  Editbox `selection` and `caret`, list `row`. `Selector::part` rules
  resolve against the part's registered properties; a part's property
  change calls the owner's `invalidate()`.
- `BoundProp PropertyTable::bindPart(PropId id, WindowBase& owner, const std::string& part) const`
  binds a part's property; `Animator::animate` gains an overload taking a
  part name after the target, and Lua's `wnd:animate` a `part = "name"`
  option. A part's tracks die with their owner.

- [ ] **Per control:** the control's existing tests pass unchanged; its
  state bits (task 1.5) drive its look; the gate shows identical
  screenshots; `transition_test`'s crossfade checks for it pass with the
  same quad weights.
- [ ] **Commit, per control:** `<Control>: draw from image slots set by style rules`

### Task 5.5: Retire StateTransition from WindowBase

**Files:**
- Modify: `src/guilib/src/window.h`, `window.cpp`, `renderer.h`
  (`DrawCache::Key` loses `from`, `to`, `weight`), every control,
  `tests/transition_test.cpp`

**Interfaces:**
- Removes: `WindowBase::visualState`, `syncVisualState`, `shownFrom`,
  `shownTo`, `shownWeight`, `m_transition`, `m_visualKnown`,
  `startAnimationTick`, `stopAnimationTick`. `StateTransition` the class
  stays in `transition.h` for applications.
- Keeps, with the same behaviour: `setTransition`, `getTransition`,
  `setTransitionEasing`, `getTransitionEasing`, `isTransitioning()` (true
  while a style track runs on the window), the `Transition` property, the
  scheme's `<Transitions>`.

- [ ] **Tests:** `transition_test` rewritten against the public behaviour
  (colours and quad weights over time), same values as before.
- [ ] **Green:** the gate, the stress harness, `style_bench`.
- [ ] **Commit:** `Fold window state transitions into the animator`
- [ ] Stop for the user: the phase 5 pull request.

### Task 5.6: Overlay slots and image content margins (own pull request)

Changes the Material skin on purpose; branch `feat/styles-5b-overlays`.

**Interfaces:**
- Template `<Overlays>` under `<States>`: `<Overlay state="focused" Image="..."/>`,
  one state bit each, drawn over the state image in rising bit order, each
  an `ImageSlot` with weight 0 while its bit is clear and a crossfade to 1
  when set.
- An imageset image may carry `content="l t r b"`; a control's
  `getLayoutInsets()` adds the content margins of its background slot's
  shown image.

- [ ] **Tests:** an overlay's weight follows its bit with the template's
  transition; two bits set draw two overlays; `getLayoutInsets()` changes
  with the background image's content margins and queues one solve.
- [ ] **Code:** the Material skin gains a focus ring overlay and hover and
  press layers; images removed from the skin are listed in the commit.
- [ ] **Green:** `--allow-diff` on all four renderers; the user reviews the
  new screenshots before the commit.
- [ ] **Commit:** `Skins: overlay images per state bit, content margins on images`

---

## Phase 6: Reach

### Task 6.1: Render-only properties at the cached-quad append

**Files:**
- Modify: `src/guilib/src/renderer.h`, `renderer.cpp`, `window.cpp`
- Test: `tests/draw_cache_test.cpp`, `tests/render_props_test.cpp`

**Interfaces:**
- `Renderer::appendCached(const DrawCache& cache)` applies the current
  `RenderTransform` to the quads it appends. A window's cache holds quads
  made with no transform; `DrawCache::Key::xform` goes away.
- `Translate` under a clip that moves with it reuses cached quads when the
  transformed clip cuts no cached quad, and renders the subtree afresh
  otherwise.

- [ ] **Tests:** a frame after `setOpacity` on a panel with 50 children:
  `DrawCacheStats::rendered == 0`; the quads equal those of a fresh render
  with the same properties (verify mode clean); the same for `Translate`
  inside the clip and for `Scale`; a translate that pushes a child across
  the parent's clip renders that subtree and matches a fresh render.
- [ ] **Green:** `style_bench` gains `fade-panel` (a 500-window panel
  fading): its frame costs under a tenth of phase 2's number.
- [ ] **Commit:** `Apply render-only properties when cached quads are appended`

### Task 6.2: Sheets attached to a window

**Interfaces:**
- `StyleEngine::attachSheet(WindowBase& wnd, const std::shared_ptr<StyleSheet>& sheet)`,
  `detachSheet`; XML `<Styles file="..."/>` as a child of a window node;
  Lua `wnd:attachStyles(file)`, `wnd:detachStyles(file)`.
- Origin order: scheme, app layers, attached sheets from the outermost
  ancestor in, local. `MatchedRules` is interned with the attached-sheet
  chain. A window moved to another parent is matched again.

- [ ] **Tests:** a sheet attached to a panel styles its descendants and
  nothing outside; an inner attached sheet beats an outer one and both beat
  app sheets; a child moved out loses the look at the next flush.
- [ ] **Commit:** `Styles: sheets attached to a window cover its subtree`

### Task 6.3: Inherited properties

**Interfaces:**
- Attribute `inherit=yes` sets `PropInherited`; given to Label's `Font`
  and to `Forecolor`. For an inherited property with no declaration and no
  own value on a window, the engine takes the nearest ancestor's resolved
  or own value. An ancestor's change marks descendants that inherit it.

- [ ] **Tests:** `.dark { Forecolor }` on a panel colours its Labels; a
  Label with its own `Forecolor` keeps it; with no sheet loaded, no window
  inherits and no window gains style data.
- [ ] **Commit:** `Styles: Font and Forecolor inherit through the tree`

### Task 6.4: The `Animation` style property

**Interfaces:**
- A style declaration `<Animation>name</Animation>` (with optional
  attributes `repeats`, `speed`) plays the timeline `name`, found from the
  window, while the rule applies, and stops it (back to captured values)
  when the rule leaves. It is not a registered window property; the engine
  handles the name itself.

- [ ] **Tests:** `Button:hovered { Animation: pulse }` plays while hovered
  and stops on leave; an unknown name warns once; a window destroyed
  mid-play leaves no timeline.
- [ ] **Commit:** `Styles: a rule can play a timeline while it applies`

### Task 6.5: Docs and phase gate

- [ ] Docs for 6.1 to 6.4 in `docs/styles.md` and `docs/animation.md`;
  the gate, the stress harness and `style_bench` as before.
- [ ] Stop for the user: the phase 6 pull request.

---

## Calls made in this plan

The spec leaves these open or silent. Each is a default the user can
overrule.

1. `Int` interpolates and rounds; `SizeRule` interpolates between two rules
   of the same kind and steps otherwise.
2. One `PropertyTable` per process, since the props registry is per process.
3. Button and Checkbox own `Hovered` as well as `Pressed`, so the bits
   agree with their looks.
4. `spring` uses `1 - exp(-7t) * cos(4*pi*t) * (1 - t)`; `overshoot` is
   `back-out`.
5. Style flushes run at the start of `System::updateLayouts()`.
6. Under a render transform, a quad that is not a rectangle on the axes is
   dropped or kept whole against the outer clip, not cut.
7. `draw()` gains one null-pointer test for the render-only properties.
   The spec's performance contract, line 1, now says so.
8. Benchmark targets: 10,000 tracks under 1.0 ms a step, 10,000 state
   flips under 1.0 ms a flush, a styled 4,000-window load within 10% of an
   unstyled one.
9. Gallery additions change screenshots inside their own rows; the gate
   runs on the commit before them.
10. The inspector marks rows with ` (own)` and ` (styled)` only for targets
    that hold style data.
11. Template windows get a class `tpl-<file stem>`; template rules select
    on it.

## Notes from the Phase 1 review

The whole-branch review of Phase 1 left these for the tasks that follow.
Each names the task that owns it.

1. Task 2.2: check `t` before `interpolate`. A custom easing may return
   NaN, and an Int then comes out finite and wrong; `finite()` on the
   result does not catch it.
2. Task 2.2: `min` and `max` clamp floats only. An overshooting track on
   `Padding` or a size rule goes negative and its setter refuses. Clamp per
   component, or floor Rect and SizeRule in `interpolate`.
3. Task 2.2: decide what `isContinuous(SizeRule)` means. It is false, yet
   `interpolate` moves two rules of one kind and the spec animates `Width`
   and `Height`. A track that keys "write once per key" on it would step.
4. Task 3.2: `PropertyTable::entry(InvalidProp)` reads past the table. A
   sheet with an unknown property name must never reach it; return a
   static empty entry.
5. Task 3.5: `System::reset` zeroes `m_containsMouse` and `m_focusWindow`
   without clearing `Hovered` and `Focused`. A window a host keeps across
   the reset carries stale bits.
6. Task 3.5: `PropertyTable` and the interned text pool are one per
   process and take no lock. Say "one thread" in the docs, or lock the
   intern paths, before two `System` objects on two threads style windows.
7. Task 5.x: a pushed Button sets `Pressed` without `Hovered`; a pressed
   Checkbox keeps `Hovered`. Pin both in a test and say so in the docs.
8. The gate: compare the control script's `shot` files too, take a
   rectangle for `--allow-diff`, and fail when the base run fails.
