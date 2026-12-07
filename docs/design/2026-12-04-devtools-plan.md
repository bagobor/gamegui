# DevTools Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Inspect and drive a running gamegui application from outside the process over a subset of the Chrome DevTools Protocol, so Chrome DevTools works as its inspector and CI tests drive it through a Python client.

**Architecture:** An automation core inside guilib (node ids, tree observer, selectors, input, waits, lockstep time, highlight, frame capture hook) serves both the existing replay script and a new opt-in `guidevtools` target. That target runs a small WebSocket server on a background thread and executes CDP commands on the UI thread in `DevTools::update()`. A stdlib-only Python client, an example test suite, CI jobs and an MCP server sit on top.

**Tech Stack:** C++17, CMake + FetchContent, Luau, POSIX sockets / Winsock, nlohmann/json (new, `guidevtools` only), libpng (existing), Python 3.9+ standard library.

**Spec:** `docs/design/2026-12-04-devtools-design.md` (approved 2026-12-04). Read it before any task.

## Global Constraints

- Work on branch `feat/devtools` in a worktree of this repository, cut from master `ac396275`. Five PRs, in order: Task 0 (no PR), Tasks 1–7 (PR A), 8–12 (PR B), 13–15 (PR C), 16–17 (PR D). Each PR starts from the previous one's merged master or stacks on its branch.
- Commits carry only the user's identity. No `Co-Authored-By` lines, no Claude attribution, in commits or PR bodies.
- New code builds clean under master's warnings-as-errors set: `override` without `virtual`, `nullptr`, unnamed unused parameters, `static` file-local functions, no comma operators, no parameter that shadows a member (GCC flags it, Clang does not). Call `gamegui_warnings(<target>)` for every new target.
- One new dependency only: nlohmann/json `v3.12.0` via FetchContent, linked into `guidevtools` alone. No WebSocket or HTTP library.
- `guidevtools` is behind `option(GAMEGUI_DEVTOOLS "Build the DevTools server" ON)` and is never built under Emscripten.
- Server: binds `127.0.0.1` only; default port `9223`; port `0` lets the system choose; message limit 16 MiB (16777216 bytes).
- Upgrade checks: `Host` must be `localhost:<port>`, `127.0.0.1:<port>` or `[::1]:<port>`; `Origin` absent, `devtools://devtools`, or any `chrome-devtools://` origin; anything else gets HTTP 403. With a token set, the WebSocket path is `/<token>/0`, else `/0`.
- Listening line, printed by the host on stdout, exactly: `DevTools listening on ws://127.0.0.1:<port>/0` (with a token: `ws://127.0.0.1:<port>/<token>/0`).
- Unknown methods reply JSON-RPC error code `-32601`, message `'<Domain.method>' wasn't found`.
- Protocol coordinates are GUI units, the same units `System::handle_event` mouse positions use in guitest.
- Lockstep default step `1/60` s. Each input action runs one step after it.
- Custom domain name: `GameGUI`.
- Scripts get no clipboard access: no console path may bind `copy`, `cut`, `paste` or clipboard setters.
- `controls.script` keeps its syntax and passes, unchanged, on every renderer.
- Python client: standard library only, Python 3.9+. Example tests are `unittest` test cases, so `python3 -m unittest` runs them with no pip install.
- Screenshot references live in `tests/devtools/references/<platform>/`, `<platform>` = `linux-x64` or `macos-arm64`.

## Build and test commands

Configure once (Debug, Ninja). The loop hands CMake the sources an existing build already downloaded, so the configure skips those downloads:

```bash
cmake -S . -B build/dbg -G Ninja -DCMAKE_BUILD_TYPE=Debug $(for d in <an existing build>/_deps/*-src; do n=$(basename "$d" -src | tr a-z A-Z); echo "-DFETCHCONTENT_SOURCE_DIR_$n=$d"; done)
```

One test: `cmake --build build/dbg --target <test> && ctest --test-dir build/dbg -R '^<test>$' --output-on-failure`.
Everything: `cmake --build build/dbg && ctest --test-dir build/dbg --output-on-failure`.
Replay on all local renderers (from `bin/data`'s parent as working directory, as README shows):

```bash
for r in gl metal vulkan software; do build/dbg/guitest --renderer $r --script guitest/controls.script || echo "FAIL $r"; done
```

New ctest executables follow the existing block in `CMakeLists.txt` (lines ~526–602): `add_executable`, `gamegui_warnings`, `target_include_directories(... PRIVATE src/guilib)`, `target_link_libraries`, `add_test(... ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)`. Tests use `tests/test_support.h` (`NullDevice`, `DiskFilesystem`, `CollectingLog`, `CHECK`).

## Review Focus

1. A window destroyed while a command or a wait still names it: the reply is an error naming the node id ("node 42 no longer exists"), never a crash or a wait that hangs. Tests in Task 4 and Task 10.
2. A test client that dies while it holds the GUI in lockstep: when the connection that set lockstep closes, time returns to `real`, the double-click time is restored and its waits are dropped, so a game is not left frozen. Test in Task 9.
3. Window names or text with non-ASCII or invalid UTF-8 bytes: every reply is valid JSON, invalid bytes become U+FFFD, nothing throws. Test in Task 10.
4. A highlight left on by the frontend while a test takes a screenshot: captured frames never contain the highlight or pick overlay. Test in Task 5.
5. Luau typed in the console that never ends (`while true do end`): evaluation stops after 5 s with an error and the GUI keeps running. Test in Task 6.

---

## Task 0: Spike: which frontend URL (throwaway, no PR)

Settles the spec's open risk: does Chrome's UI DevTools mode show the Console, and does `chrome://inspect` list a target from `/json/list`. Nothing from this task is merged except the results written into the design doc.

**Files:**
- Throwaway: branch `spike/devtools-frontend` from `feat/devtools`, deleted afterwards.
- Modify (kept): `docs/design/2026-12-04-devtools-design.md` (new section "Spike results" under "Build order").

- [ ] **Step 1:** On the spike branch, add a single-file server to guitest (blocking accept on a thread, hand-rolled handshake, no tests) that answers `GET /json/list` and, over WebSocket, `DOM.enable`, `DOM.getDocument` (root and its children, `nodeName` = type, `attributes` = `["name", name]`), `CSS.enable`, `CSS.getMatchedStylesForNode` (inline style with the `Text` property), `Overlay.highlightNode` (log the node id), `Runtime.enable` (one `executionContextCreated`), `Runtime.evaluate` (`ExecuteString`, reply `{"result":{"type":"undefined"}}`), and `-32601` for the rest. Log every method name the frontend sends.
- [ ] **Step 2:** Run `build/dbg/guitest --devtools-spike 9223`. Try opening each URL with the Chrome tools first; Chrome usually refuses `devtools://` pages to extensions, so then ask the user to paste them into Chrome's address bar and send screenshots:
  - the URL below in UI DevTools mode (the design's Spike results names its parameter)
  - `devtools://devtools/bundled/devtools_app.html?ws=127.0.0.1:9223/0`
  - `chrome://inspect/#devices`, "Discover network targets", Configure… `localhost:9223`.
- [ ] **Step 3:** Record in "Spike results": which panels each URL shows; whether Elements shows the tree and Styles the property; whether the Console panel exists and runs a line in each mode; whether `chrome://inspect` lists the target and what its "inspect" link opens; the full list of methods the frontend called on connect (these become the methods Task 9 answers with empty successes). State the chosen frontend URL; Task 9 puts it in `kFrontendUrlPrefix`.
- [ ] **Step 4:** Delete the spike branch; commit the doc on `feat/devtools`:

```bash
git branch -D spike/devtools-frontend
git add docs/design/2026-12-04-devtools-design.md
git commit -m "DevTools design: record which frontend URL works"
```

---

## PR A: automation core

### Task 1: Tree hooks and node ids

**Files:**
- Modify: `src/guilib/src/base.h` (`TreeNode::add`, `TreeNode::remove`: call new hooks)
- Modify: `src/guilib/src/window.h`, `src/guilib/src/window.cpp` (override the hooks)
- Modify: `src/guilib/src/system.h`, `src/guilib/src/system.cpp` (`attachAutomation`, forward hooks, `onWindowDestroyed`)
- Create: `src/guilib/src/automation.h`, `src/guilib/src/automation.cpp`
- Create: `tests/automation_test.cpp`, `tests/data/automation/tree.xml` (a frame window with a button, a label and a nested panel holding an edit box)
- Modify: `CMakeLists.txt` (test target `automation_test`)

**Interfaces:**
- Produces:
  - `TreeNode<T>`: `protected: virtual void onChildAdded(T& child, size_t index) {}` and `virtual void onChildRemoved(T& child) {}`, called after the deque changed.
  - `class gui::TreeObserver { virtual void childAdded(WindowBase& parent, WindowBase& child, size_t index) = 0; virtual void childRemoved(WindowBase& parent, WindowBase& child) = 0; virtual void destroyed(WindowBase& wnd) = 0; }` in `automation.h`.
  - `void System::attachAutomation(Automation* a)` (null detaches), `Automation* System::automation() const`.
  - `class gui::Automation : public TreeObserver` with `explicit Automation(System&)` (attaches itself; destructor detaches), `static constexpr int kDocumentId = 1`, `int nodeId(WindowBase&)` (assigns on first call, starting at 2, never reused), `WindowBase* window(int id) const` (null when unknown or destroyed), `void addTreeListener(TreeObserver*)`, `void removeTreeListener(TreeObserver*)` (Automation forwards every hook to its listeners).

- [ ] **Step 1: Write the failing tests** in `tests/automation_test.cpp` (fixture as in `controls_test.cpp`, loading `automation/tree.xml`):

```cpp
// node_ids_stable_and_unique
int a = automation.nodeId(*button), b = automation.nodeId(*label);
CHECK(a >= 2 && b >= 2 && a != b, "ids start at 2 and differ");
CHECK(automation.nodeId(*button) == a, "same window, same id");
CHECK(automation.window(a) == button, "id maps back");
// ids_not_reused_after_destroy
int old = automation.nodeId(*edit); destroy(edit);
CHECK(automation.window(old) == nullptr, "destroyed id resolves to null");
CHECK(automation.nodeId(*system.createWindow(&root, "New", "Button")) > old, "no reuse");
// observer_sees_add_remove_destroy
RecordingObserver rec; automation.addTreeListener(&rec);
system.createWindow(panel, "Child", "Label");          // rec.events == {"added Panel Child 1"}
panel->remove(childPtr);                                // + "removed Panel Child"
destroy(childPtr);                                      // + "destroyed Child"
// detached_system_calls_nothing: with no Automation attached, create and destroy 100 windows; nothing crashes; system.automation() == nullptr
```

- [ ] **Step 2:** Run `automation_test`. Expected: compile failure (`automation.h` missing).
- [ ] **Step 3:** Implement the hooks, `System::attachAutomation`, and `Automation` id maps (`std::unordered_map<WindowBase*, int>` and `std::unordered_map<int, WindowBase*>`). `WindowBase` overrides forward to `m_system.automation()` when non-null; `System::onWindowDestroyed` calls `destroyed` before dropping its own pointers.
- [ ] **Step 4:** Run `automation_test`, then the whole ctest suite. Expected: all pass.
- [ ] **Step 5: Commit** `git commit -m "Automation: node ids and tree change hooks"`

### Task 2: Selectors

**Files:**
- Create: `src/guilib/src/selector.h`, `src/guilib/src/selector.cpp`
- Create: `tests/selector_test.cpp`, `tests/data/automation/selectors.xml` (two `Panel` windows `Left` and `Right` (panels have no internal child windows, unlike frame windows), each with buttons `Ok` (text "OK") and `Cancel`; `Right.Ok` disabled; a hidden label `Hint` with text "Save changes")
- Modify: `CMakeLists.txt` (test target `selector_test`)

**Interfaces:**
- Consumes: `windowProperties`, `propertyText` (`properties.h`), `System::find`.
- Produces: `struct gui::Selector` (opaque parsed form); `bool parseSelector(const std::string& text, Selector& out, std::string& error)`; `std::vector<WindowBase*> matchSelector(System&, const Selector&, WindowBase& root, bool all)` in document order (pre-order, children in deque order); `std::vector<WindowBase*> Automation::query(const std::string& selector, WindowBase* root, bool all, std::string& error)`.
- Grammar (spec table): `path:A.B`, `Type`, `#Name`, `[Prop="v"]`, `[Prop*="v"]`, `:visible`, `:enabled`, `:focused`, `:has-text("s")`, descendant ` `, child `>`, `:nth(n)` (0-based, applies to the whole selector's result list). `:visible` and `:enabled` mean effective state (`isVisible`-through-parents, `isEnabled()`).

- [ ] **Step 1: Write the failing tests** (`selector_test.cpp`), one `CHECK` per row:

| Selector | Expected names, in order |
| --- | --- |
| `path:Left.Ok` | `Ok` (Left's) |
| `Button` | `Ok, Cancel, Ok, Cancel` |
| `#Ok` | `Ok, Ok` |
| `#Right > #Ok` | Right's `Ok` |
| `Panel Button:enabled` | `Ok, Cancel, Cancel` |
| `[Text="OK"]` | `Ok, Ok` |
| `[Text*="chan"]` | `Hint` |
| `Label:visible` | (none) |
| `:has-text("Save")` | `Hint` |
| `Button:nth(2)` | Right's `Ok` |
| `Button#Cancel:enabled` | `Cancel, Cancel` |

Parse errors, each `parseSelector` false with a message naming the column: `#`, `[Text=]`, `Button >`, `:nth(x)`, `:bogus`.

- [ ] **Step 2:** Run `selector_test`. Expected: compile failure.
- [ ] **Step 3:** Implement a hand-written recursive-descent parser into a list of compound selectors joined by combinators; match right to left.
- [ ] **Step 4:** Run `selector_test`. Expected: all pass.
- [ ] **Step 5: Commit** `git commit -m "Automation: selectors"`

### Task 3: Input, screen box and actionability

**Files:**
- Create: `src/guilib/src/automation_input.cpp` (the `Automation` input methods)
- Modify: `src/guilib/src/automation.h`
- Create: `src/guilib/src/keynames.h`, `src/guilib/src/keynames.cpp` (the name table now in `ui_application.cpp` `runScriptLine`, plus `COMMAND` and `WORD` platform aliases)
- Test: `tests/automation_test.cpp` (new cases), layout `tests/data/automation/input.xml` (button with a click counter script, an edit box, a check box, a frame window `Cover` that overlaps the button, initially hidden, a scroll pane for touch)

**Interfaces:**
- Produces:
  - `struct gui::ActionResult { bool ok = true; std::string error; };`
  - `struct gui::Target { WindowBase* window = nullptr; point at; bool hasOffset = false; point offset; };` A window target without offset means the centre of `screenBox` floored, as `scriptTarget` does today.
  - `Rect Automation::screenBox(const WindowBase&) const` (area moved to root coordinates).
  - `ActionResult Automation::move(const Target&)`, `click(const Target&, int button = button_left, int count = 1)`, `buttonDown(int button)`, `buttonUp(int button)`, `wheel(int delta)`, `key(EventArgs::Keys)`, `keyDown(EventArgs::Keys)`, `keyUp(EventArgs::Keys)`, `text(const std::string& utf8)`, `compose(const std::string& utf8)` (empty ends it), `touch(int id, touch_phase, const Target&)`, `navigate(navigate_code)`.
  - `bool keyFromName(const std::string& name, EventArgs::Keys& out)` (letters, digits, the table's names, `COMMAND`, `WORD`, or a decimal key code).
  - Actionability for window targets: visible, `isEnabled()`, and `hitTest` at the point returns the window or a child of it. Errors: `"<path> is hidden"`, `"<path> is disabled"`, `"<path> is covered by <other path>"`. Point targets skip the checks.
  - `count == 2` sends the replay script's `dblclick` sequence (press, release, `mouse_dbclick`, release).

- [ ] **Step 1: Write the failing tests:** `click_counts` (two `click` calls → counter label "2"); `click_hidden_fails` (error equals `"Root.Btn is hidden"` after hiding it); `click_disabled_fails`; `click_covered_names_cover` (show `Cover`; error contains `"covered by Root.Cover"`); `click_offset` (offset 6 6 on the check box toggles it); `keys_and_text` (click edit, `text("ab")`, `key(K_BACK)` → text "a"); `double_click_count_2` (one `click(..., 2)` → `onMouseDouble` fired once, observed through a script counter); `touch_scrolls` (down/move/up 100 units on the pane changes its scroll offset); `key_names` (`keyFromName("RETURN")`, `"a"`, `"7"`, `"COMMAND"` resolve; `"NOPE"` fails).
- [ ] **Step 2:** Run `automation_test`. Expected: the new cases fail to compile.
- [ ] **Step 3:** Implement; copy the logic of `sendMouseMove`, `sendMouseButton`, `scriptTarget`'s window branch and the key table from `ui_application.cpp` into the library. Leave guitest untouched: Task 7 switches it over and deletes its copies.
- [ ] **Step 4:** Run `automation_test` and the full suite. Expected: pass.
- [ ] **Step 5: Commit** `git commit -m "Automation: input with actionability checks"`

### Task 4: Lockstep time, waits and idle

**Files:**
- Modify: `src/guilib/src/system.cpp` (`System::tick`: `delta = m_automation ? m_automation->tickDelta(delta) : delta;` first line; `m_automation->afterTick()` last)
- Modify: `src/guilib/src/automation.h`, `src/guilib/src/automation.cpp`
- Test: `tests/automation_test.cpp`, layout `tests/data/automation/time.xml` (a button with a 0.2 s state transition from the scheme, an edit box with a caret, a button with a tooltip)

**Interfaces:**
- Produces:
  - `enum class gui::TimeMode { Real, Lockstep };`
  - `void Automation::setTimeMode(TimeMode, float step = 1.f / 60.f)`: entering lockstep saves `getDoubleClickTime()` and sets it to 0; leaving restores it.
  - `TimeMode timeMode() const`, `float timeStep() const`, `void step(unsigned frames)`, `unsigned pendingSteps() const`.
  - `float tickDelta(float hostDelta)`: Real → `hostDelta`; Lockstep → `timeStep` while `pendingSteps > 0` (decrements), else `0`.
  - In lockstep every input method of Task 3 calls `step(1)` after it acts.
  - `struct gui::WaitCondition { enum Kind { Attached, Detached, Visible, Hidden, Enabled, Disabled, Focused, PropertyEquals, LuaTruthy, Idle } kind; std::string selector, property, value, lua; };`
  - `enum class gui::WaitOutcome { Held, TimedOut, Failed };` `using WaitDone = std::function<void(WaitOutcome outcome, const std::string& detail)>;` `int Automation::wait(const WaitCondition&, unsigned timeoutFrames, WaitDone)` returns a wait id; `void cancelWait(int id)`. In lockstep a pending wait keeps `pendingSteps >= 1` so time advances while it waits. `afterTick()` evaluates every wait; on timeout `detail` names the last state seen (e.g. `"Root.Btn: visible, disabled"`); a selector whose window was destroyed counts as detached (Review Focus 1).
  - `double System::getClock() const` (new accessor for `m_clock`, seconds ticked so far).
  - `bool Automation::isIdle() const`: no window `isTransitioning()`, `!system.isTouchScrolling()`, `system.pendingLayoutCount() == 0`. (When PR 51 is on master, add "no running animator track"; whichever lands second adds it.)

- [ ] **Step 1: Write the failing tests:** `lockstep_freezes` (lockstep, click the transition button, call `system.tick(0.016f)` 1000 times with no `step` → `isTransitioning()` still true and `shownWeight()` unchanged after the one step the click ran); `lockstep_step_exact` (`step(12)` → after 12 host ticks of random deltas 0.001–0.1 the system clock advanced exactly 12/60 s by `system.getClock()`); `transition_same_state_every_run` (two runs with different host deltas give identical `shownWeight()` after `step(6)`); `no_double_click_in_lockstep` (fixture first calls `system.setDoubleClickTime(0.4f)`; two `click` → two clicks counted, `onMouseDouble` not fired; `getDoubleClickTime()` back to 0.4 after `setTimeMode(Real)`); `wait_visible_completes` (wait for a window that a script shows after 0.1 s; done(Held) within 7 steps); `wait_times_out_with_state`; `wait_target_destroyed` (wait for `#Btn:enabled`, destroy `Btn`, `Detached`-style failure `detail` contains `"no longer exists"`, no crash); `idle_after_transition` (`Idle` wait completes once the transition ends; a blinking caret does not block it).
- [ ] **Step 2:** Run `automation_test`. Expected: new cases fail.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run `automation_test`, `transition_test`, the full suite. Expected: pass.
- [ ] **Step 5: Commit** `git commit -m "Automation: lockstep time, waits and idle"`

### Task 5: Highlight, pick mode and frame capture

**Files:**
- Modify: `src/guilib/src/renderer.h`, `src/guilib/src/renderer.cpp` (`void immediateFill(const Rect& dest, const Color& color)`: a lazily created 1×1 white texture through `immediateDraw`)
- Modify: `src/guilib/src/system.cpp` (`render()`: after `doRender()`, `if (m_automation) m_automation->drawOverlay(m_render);` before the cursor; `handle_event`: `if (m_automation && m_automation->handlePickEvent(e)) return true;` first)
- Modify: `src/guilib/src/automation.h`, `src/guilib/src/automation.cpp`
- Test: `tests/automation_test.cpp` with a counting device (extend `NullDevice` locally to count `renderImmediate` calls)

**Interfaces:**
- Produces:
  - `void Automation::setHighlight(WindowBase* wnd, const Color& fill, const Color& border)`, `void clearHighlight()`, `WindowBase* highlighted() const`.
  - `void setPickMode(bool on, std::function<void(WindowBase*)> hovered, std::function<void(WindowBase*)> picked)`: in pick mode a mouse move highlights the window under the pointer and calls `hovered`; a left press calls `picked` and is swallowed (with its release); pick mode then ends.
  - `bool handlePickEvent(const event&)`, `void drawOverlay(Renderer&)`.
  - Member alias `Automation::FramePixels = std::function<void(bool ok, const std::vector<unsigned char>& rgba, int width, int height)>`; `void setFrameCapture(std::function<void(FramePixels)> host)`; `bool captureFrame(FramePixels done)` returns false with no host capture. While a capture is pending, `drawOverlay` draws nothing (Review Focus 4).

- [ ] **Step 1: Write the failing tests:** `no_highlight_draws_nothing` (render with automation attached and nothing set → zero `renderImmediate` calls beyond the cursor's); `highlight_draws_box` (set → fill and four border quads at `screenBox`); `pick_mode_hover_and_pick` (move over the button → `hovered(button)`; press → `picked(button)`, button's click counter unchanged, pick mode off); `capture_hides_highlight` (highlight set, `captureFrame` with a fake host that records whether the overlay quads were drawn in the captured frame → none; the frame after draws them again).
- [ ] **Step 2:** Run. Expected: fail.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run `automation_test` and the full suite. Expected: pass.
- [ ] **Step 5: Commit** `git commit -m "Automation: highlight, pick mode, frame capture hook"`

### Task 6: Luau evaluation, print and log tee

**Files:**
- Modify: `src/guilib/src/scripthost.h`, `src/guilib/src/scripthost.cpp`
- Modify: `src/guilib/src/system.cpp` (route print to `logEvent(log::message, ...)`; install the log tee)
- Modify: `src/guilib/src/automation.h`, `src/guilib/src/automation.cpp`
- Test: `tests/script_test.cpp` (new cases) and `tests/automation_test.cpp`

**Interfaces:**
- Produces:
  - `struct gui::EvalResult { bool ok = false; std::string type; std::string text; std::string error; };` `type` is Luau's type name (`nil`, `boolean`, `number`, `string`, `table`, `function`, `userdata`); `text` is `tostring` of the value, a table as `table (N entries)`, a bound window as `<Type> <path>`.
  - `EvalResult ScriptSystem::Evaluate(const std::string& source, const std::string& chunkName, double timeoutSeconds = 5.0)`: compiles `return <source>`, falls back to `source` as a chunk; runs in the same environment `ExecuteString` uses; a Luau interrupt callback raises `"evaluation took longer than 5 s"` past the deadline.
  - `void ScriptSystem::setPrintHandler(std::function<void(const std::string&)>)`: installed as global `print` before `sandbox()` runs; joins arguments with tabs; still writes to stdout.
  - `int Automation::addLogListener(std::function<void(log::level, const std::string&)>)` and `void removeLogListener(int)`; Automation wraps the system's `log` and passes every message on unchanged.
  - `int Automation::addPrintListener(std::function<void(const std::string&)>)` and `void removePrintListener(int)`. `print` output reaches print listeners and the host log, but not log listeners, so a client sees it once (as `consoleAPICalled`, Task 11).

- [ ] **Step 1: Write the failing tests:** `evaluate_expression` (`"1 + 1"` → ok, type `number`, text `2`); `evaluate_statement` (`"x = 5"` → ok, type `nil`; then `"x"` → `5`); `evaluate_error` (`"nil + 1"` → !ok, error contains `attempt to perform arithmetic`); `evaluate_window` (`"gui:find('Left.Ok')"` → text `Button Left.Ok`); `evaluate_runaway` (`"while true do end"` with timeout 0.2 → !ok, error contains `took longer than`; a following `"1"` evaluates fine; Review Focus 5); `evaluate_sandbox_holds` (`"getfenv"` → nil; `"string.len = nil"` → !ok); `print_goes_to_log` (`print("a", 1)` in a layout script → `CollectingLog` has message `a\t1`); `log_tee_passes_on` (listener and the original log both get each message).
- [ ] **Step 2:** Run `script_test`, `automation_test`. Expected: fail.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run the full suite. Expected: pass.
- [ ] **Step 5: Commit** `git commit -m "Scripts: evaluate with a time limit; print to the log"`

### Task 7: Replay script on the automation core

**Files:**
- Modify: `app/guitest/ui_application.h`, `app/guitest/ui_application.cpp` (own a `gui::Automation`; `runScriptLine` calls it; delete the moved helpers)
- Modify: `README.md` only if a sentence about the replay script's implementation becomes false

**Interfaces:**
- Consumes: Task 3 input, `keyFromName`, `Automation::query("path:" + name, ...)` for window targets. Task 3 copied guitest's helpers into the library without touching guitest; this task deletes guitest's copies.
- Behaviour: time mode stays `Real`; the double-click time stays 0.4; lines still run until `frames n`, `shot` or the end, in one frame, exactly as before. Errors keep today's texts (`"no window named X"`, `"expected y after x"`).

- [ ] **Step 1:** Port `runScriptLine` command by command onto `Automation`.
- [ ] **Step 2:** Run the replay on every renderer (command above). Expected: exit 0 for `gl`, `metal`, `vulkan`, `software`; `guitest --renderer software --scheme classic --script guitest/controls.script` exit 0.
- [ ] **Step 3:** Run the full ctest suite. Expected: pass.
- [ ] **Step 4: Commit** `git commit -m "guitest: run the replay script through gui::Automation"`
- [ ] **Step 5:** Push and open PR A ("Automation core for DevTools: node ids, selectors, input, lockstep time, waits") only after the user says to; the body lists Tasks 1–7 and links the design.

---

## PR B: DevTools server

### Task 8: Target, JSON and WebSocket transport

**Files:**
- Modify: `CMakeLists.txt` (option `GAMEGUI_DEVTOOLS`; FetchContent `nlohmann_json` `v3.12.0`; `add_library(guidevtools STATIC ...)` from `src/guidevtools/*.cpp`, linking `guilib`, `nlohmann_json::nlohmann_json`, `ws2_32` on WIN32, `Threads::Threads`; `if(NOT EMSCRIPTEN)`)
- Create: `src/guidevtools/sha1.h`, `src/guidevtools/sha1.cpp`, `src/guidevtools/base64.h`, `src/guidevtools/base64.cpp`
- Create: `src/guidevtools/websocket_server.h`, `src/guidevtools/websocket_server.cpp`
- Create: `tests/devtools_transport_test.cpp` (real loopback sockets, port 0)

**Interfaces:**
- Produces:
  - `std::string sha1(const std::string&)` (20 raw bytes), `std::string base64Encode(const std::string&)`.
  - `class gui::devtools::WebSocketServer` with `struct Options { int port; std::string token; size_t maxMessage = 16777216; std::function<std::string(const std::string& path)> httpGet; }`, `bool start(const Options&, std::string& error)`, `int port() const`, `void stop()`, `bool send(int conn, const std::string& text)` (thread-safe), `std::vector<Incoming> poll()` where `struct Incoming { enum Kind { Opened, Message, Closed } kind; int conn; std::string text; }`. One background thread with `select`/`poll`; messages cross threads in mutex-guarded queues.
  - Upgrade rules from Global Constraints; `GET` paths other than the WebSocket path go to `httpGet` (empty string → 404).

- [ ] **Step 1: Write the failing tests:** `accept_key_rfc6455` (key `dGhlIHNhbXBsZSBub25jZQ==` → `s3pPLMBiTxaQ9kYGzzhZRbK+xOo=`); `echo_text` (client sends masked "hello", test echoes through `poll`/`send`, client reads "hello"); `fragmented_message` (three fragments → one `Message`); `ping_pong`; `close_handshake` (client close → `Closed`, server answers close); `oversize_closes_1009` (16777217-byte message → close code 1009); `rejects_bad_host` (`Host: evil.com:<port>` → 403); `rejects_web_origin` (`Origin: http://example.com` → 403); `accepts_devtools_origin` (`devtools://devtools` → 101); `token_required` (token `abc`: path `/0` → 404, `/abc/0` → 101); `http_get_routes` (`GET /json/list` → body from `httpGet`).
- [ ] **Step 2:** Run `devtools_transport_test`. Expected: fail.
- [ ] **Step 3:** Implement (POSIX `socket`/`bind`/`listen`/`poll`; Winsock behind `#ifdef _WIN32`; `SO_REUSEADDR`; non-blocking sockets).
- [ ] **Step 4:** Run. Expected: pass. Also `cmake -DGAMEGUI_DEVTOOLS=OFF` configures and builds.
- [ ] **Step 5: Commit** `git commit -m "DevTools: WebSocket transport with Host and Origin checks"`

### Task 9: DevTools facade, sessions and discovery

**Files:**
- Create: `src/guidevtools/devtools.h` (public), `src/guidevtools/devtools.cpp`
- Create: `src/guidevtools/session.h`, `src/guidevtools/session.cpp` (per-connection state: enabled domains, nodes sent, owned waits, whether it set lockstep; method dispatch table)
- Create: `tests/devtools_protocol_test.cpp` (in-process loopback, no sockets)

**Interfaces:**
- Consumes: Task 8 server; `Automation`.
- Produces:
  - `struct gui::DevToolsOptions { int port = 9223; std::string title = "gamegui"; std::string token; };`
  - `class gui::DevTools { DevTools(System&, DevToolsOptions = {}); ~DevTools(); bool start(std::string& error); int port() const; std::string listeningLine() const; std::string frontendUrl() const; void setFrameCapture(std::function<void(Automation::FramePixels)>); void update(); bool exitRequested(int& code) const; Automation& automation(); int openLoopback(); void sendLoopback(int conn, const std::string& json); std::vector<std::string> takeLoopback(int conn); void closeLoopback(int conn); };` `update()` drains incoming messages and runs commands in order. A command that schedules lockstep steps blocks its connection's queue until those steps ran.
  - `kFrontendUrlPrefix` from Task 0. `frontendUrl()` = prefix + `127.0.0.1:<port>/0` (or with the token).
  - `/json/version` → `{"Browser":"gamegui/<version>","Protocol-Version":"1.3"}`; `/json/list` and `/json` → `[{"id":"0","type":"page","title":<title>,"url":"gamegui://<title>","webSocketDebuggerUrl":"ws://127.0.0.1:<port>/0","devtoolsFrontendUrl":<frontendUrl>}]`.
  - Methods the frontend calls on connect (Task 0's list) answer `{}`; others `-32601`.

- [ ] **Step 1: Write the failing tests:** `unknown_method` (`{"id":1,"method":"Foo.bar"}` → `{"id":1,"error":{"code":-32601,"message":"'Foo.bar' wasn't found"}}`); `malformed_json` (→ error `-32700`, connection stays open); `json_list_shape` (`httpGet("/json/list")` parses, fields above); `listening_line` (`"DevTools listening on ws://127.0.0.1:" + port + "/0"`); `disconnect_restores_real_time` (connection sets lockstep through `GameGUI.setTimePolicy` (stub in this task, full in Task 13), opens a wait, closes → `timeMode() == Real`, double-click time restored, wait cancelled; Review Focus 2); `two_connections_independent` (events of a domain go only to connections that enabled it).
- [ ] **Step 2:** Run `devtools_protocol_test`. Expected: fail.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run. Expected: pass.
- [ ] **Step 5: Commit** `git commit -m "DevTools: sessions, dispatch and target discovery"`

### Task 10: DOM, CSS and Overlay

**Files:**
- Create: `src/guidevtools/domain_dom.cpp`, `src/guidevtools/domain_css.cpp`, `src/guidevtools/domain_overlay.cpp`, `src/guidevtools/json_text.h` (UTF-8 repair for JSON strings)
- Test: `tests/devtools_protocol_test.cpp`

**Interfaces:**
- Consumes: `Automation` (ids, tree listener, query, screenBox, highlight, pick), props registry.
- Produces: the DOM, CSS and Overlay rows of the spec's protocol tables. Node: `{"nodeId", "backendNodeId" (same), "nodeType":1, "nodeName":<getType()>, "localName":<getType()> (its case kept), "nodeValue":"", "attributes":[...], "childNodeCount", "children"}`; document node `{"nodeId":1,"nodeType":9,"nodeName":"#document"}`. Tag attributes: `name`; `text` when the window has a `Text` property; `visible="false"`, `enabled="false"` when so. Box model quads are `screenBox` corners. Style sheet id `node-<id>`. A stale node id → error `-32000` `"node <id> no longer exists"`.
- `std::string jsonSafe(const std::string&)` replaces invalid UTF-8 with U+FFFD; every string from the GUI goes through it.

- [ ] **Step 1: Write the failing tests:** `get_document_shape` (depth 2 on `tree.xml`: root element's `nodeName`, `attributes` `["name","Root"]`, children count); `request_child_nodes_event` (`setChildNodes` with the panel's children); `inserted_and_removed_events` (create → `childNodeInserted` with `previousNodeId`; destroy → `childNodeRemoved`; only for parents already sent); `attribute_modified_on_text_change` (script sets a label's text → `attributeModified` `text` within one `update()`); `query_selector` (`DOM.querySelector {"nodeId":1,"selector":"#Ok"}` → Left's `Ok` id); `perform_search_plain_text` (`"Cancel"` → 2 results); `box_model` (content quad equals `screenBox`); `matched_styles_lists_properties` (inline style has `Text` = `OK`, `Visible`, `Pos`, `Size`); `set_style_texts_sets_property` (`Text: Yes;` → button text `Yes`, reply style shows it); `set_style_texts_refused` (`Size: banana;` → error, property unchanged); `highlight_node` (→ `automation.highlighted()` is the node); `inspect_mode_pick` (`setInspectMode searchForNode`, click via automation at the button → `Overlay.inspectNodeRequested {"backendNodeId":<id>}`); `outer_html` (the panel's subtree as tags with the same attributes); `set_attribute_value_text` (`DOM.setAttributeValue name=text value=Hi` → label text `Hi`); `computed_style` (`CSS.getComputedStyleForNode` lists the same names as the matched style); `dom_dispatch_mouse_event` (UI DevTools form clicks the button); `stale_node_error` (Review Focus 1); `invalid_utf8_text` (label text `"a\xff b 😀"` → `getDocument` reply is valid JSON with `"a� b 😀"`; Review Focus 3).
- [ ] **Step 2:** Run. Expected: fail.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run. Expected: pass.
- [ ] **Step 5: Commit** `git commit -m "DevTools: DOM, CSS and Overlay domains"`

### Task 11: Page, Runtime, Log and Input

**Files:**
- Create: `src/guidevtools/domain_page.cpp`, `src/guidevtools/domain_runtime.cpp`, `src/guidevtools/domain_log.cpp`, `src/guidevtools/domain_input.cpp`, `src/guidevtools/png_encode.h`, `src/guidevtools/png_encode.cpp` (libpng `png_image_write_to_memory`, RGBA8)
- Test: `tests/devtools_protocol_test.cpp`

**Interfaces:**
- Consumes: `ScriptSystem::Evaluate`, `Automation` input, log listeners, `captureFrame`.
- Produces: the Page, Runtime, Log and Input rows of the spec. `Runtime.evaluate` result: `{"result":{"type":"number","value":2,"description":"2"}}`; Luau `nil` → `"undefined"`; tables and windows → `{"type":"object","description":<text>}`; failures → `{"result":{"type":"object","subtype":"error","description":<error>},"exceptionDetails":{"exceptionId":1,"text":<error>,"lineNumber":0,"columnNumber":0}}`. `Runtime.evaluate` with `throwOnSideEffect: true` (the Console sends it while the user types, to preview) runs nothing and replies `{"result":{"type":"undefined"},"exceptionDetails":{"exceptionId":<n>,"text":"EvalError: Possible side-effect in debug-evaluate","lineNumber":0,"columnNumber":0}}` (Task 0 found the frontend sends these). `print` → `Runtime.consoleAPICalled {"type":"log","args":[{"type":"string","value":<text>}],"executionContextId":1,"timestamp":<ms>}`; warnings and errors as `"warning"`/`"error"`. `Log.entryAdded` `level` maps `message` → `info`, `warning` → `warning`, `error`/`critical` → `error`, `system` → `verbose`. `Page.captureScreenshot` replies after the next frame with base64 PNG `data`; no host capture → error `-32000` `"this host cannot capture frames"`. Input modifiers bitmask: Alt 1, Ctrl 2, Meta 4, Shift 8 (CDP's), sent as held modifier keys around the event.

- [ ] **Step 1: Write the failing tests:** `evaluate_number`, `evaluate_undefined`, `evaluate_exception`, `evaluate_side_effect_preview_not_run` (`x = 7` with `throwOnSideEffect: true` → the reply carries the EvalError above and a following `x` evaluates to `undefined`), `console_api_called_on_print`, `log_entry_added_levels`, `input_mouse_click` (pressed + released at the button's centre → counter 1), `input_key_and_text` (focus edit; `dispatchKeyEvent keyDown windowsVirtualKeyCode 8` deletes; `insertText "x"` appends), `input_touch`, `capture_screenshot_png` (fake capture 2×2 red → `data` decodes to a PNG signature and IHDR 2×2), `capture_without_host_errors`.
- [ ] **Step 2:** Run. Expected: fail.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run. Expected: pass.
- [ ] **Step 5: Commit** `git commit -m "DevTools: Page, Runtime, Log and Input domains"`

### Task 12: guitest `--devtools` and `--headless`

**Files:**
- Modify: `app/guitest/base_application.h`, `app/guitest/base_application.cpp` (constructor flag `headless`: no `glfwInit`, no window, `std::chrono::steady_clock` for time, loop runs until `isFinished()` or `max_frames`; input callbacks unused)
- Modify: `app/guitest/graphics.h`, `app/guitest/graphics_software.cpp` (`init(nullptr)` allowed for software; `endFrame` presents nothing headless but still copies pixels)
- Modify: `app/guitest/main.cpp` (flags `--devtools [port]`, `--devtools-token <t>`, `--headless`; `--headless` with a renderer other than `software` exits 2 with a message; help text)
- Modify: `app/guitest/ui_application.h`, `app/guitest/ui_application.cpp` (own `std::unique_ptr<gui::DevTools>`; `update()` calls `devtools->update()` after `m_system->tick`; capture callback through `requestScreenshot`'s readback path; `isFinished()` true on `exitRequested`; print `listeningLine()` and `fflush(stdout)`)
- Modify: `CMakeLists.txt` (guitest links `guidevtools` when `GAMEGUI_DEVTOOLS`; define `GAMEGUI_HAS_DEVTOOLS`)

- [ ] **Step 1:** Implement headless; check: `build/dbg/guitest --headless --renderer software --frames 30 --screenshot /tmp/h.png` and `build/dbg/guitest --renderer software --frames 30 --screenshot /tmp/w.png` give byte-identical PNGs (`cmp`). Expected: identical.
- [ ] **Step 2:** `build/dbg/guitest --headless --renderer software --devtools 0` prints `DevTools listening on ws://127.0.0.1:<port>/0`; `curl -s http://127.0.0.1:<port>/json/list` returns the target JSON; this upgrade from a web origin prints `403`:

```bash
curl -s -o /dev/null -w '%{http_code}\n' -H 'Connection: Upgrade' -H 'Upgrade: websocket' -H 'Sec-WebSocket-Version: 13' -H 'Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==' -H 'Origin: http://example.com' http://127.0.0.1:<port>/0
```
- [ ] **Step 3:** Replay still passes on every renderer (command above), and `--headless --renderer software --script guitest/controls.script` exits 0.
- [ ] **Step 4:** By hand with the user: open `frontendUrl()` against `guitest --devtools` (windowed, gl). Check the tree, hover highlight, pick, a Styles edit (`Text` on `TestButton`), and Console `1+1`. Save four screenshots under `docs/images/devtools-*.png` for PR B and the README.
- [ ] **Step 5: Commit** `git commit -m "guitest: --devtools and --headless"`; push and open PR B after the user says to.

---

## PR C: tests from outside

### Task 13: GameGUI domain

**Files:**
- Create: `src/guidevtools/domain_gamegui.cpp`
- Create: `docs/devtools-protocol.md` (every GameGUI method: params, reply, errors, with one JSON example each)
- Test: `tests/devtools_protocol_test.cpp`

**Interfaces:**
- Consumes: everything in `Automation`.
- Produces (params → reply):
  - `query {selector, all=false}` → `{nodeIds:[...]}`; parse errors → `-32602` with the parser's message.
  - `describe {nodeId}` → `{type, name, path, box:{x,y,width,height}, visible, enabled, focused, properties:{<name>:<text>}}`.
  - `getTree {selector="", depth=-1, properties=false}` → nested `{nodeId, type, name, box, visible, enabled, text?, properties?, children:[...]}`.
  - `getProperty {nodeId, name}` → `{value}`; `setProperty {nodeId, name, value}` → `{value}` (the text after setting) or error.
  - `click {nodeId|selector, offset?, button="left", count=1}`, `move`, `press {key, modifiers=[]}`, `type {text}`, `key {name}`, `touch {id, phase, nodeId|selector|x,y}`, `navigate {direction}`, `focus {nodeId|selector}` → `{}` or error `-32000` with `ActionResult::error`.
  - `waitFor {selector, state="attached", property?, equals?, lua?, timeoutFrames=600}` → `{}` when it holds; timeout → `-32000` `"timed out after N frames: <detail>"`.
  - `waitForIdle {timeoutFrames=600}`; `setTimePolicy {mode:"real"|"lockstep", step=0.0166667}`; `step {frames}` → `{}` after the frames ran.
  - `screenshot {nodeId?}` → `{data:<base64 PNG>, width, height}`, cropped to `screenBox × pixel scale` when a node is given.
  - `exit {code=0}` → `{}`; `DevTools::exitRequested` turns true.

- [ ] **Step 1: Write the failing tests:** one per method, plus `click_covered_error_text`, `wait_for_timeout_detail`, `step_blocks_queue` (`step 5` then `describe` → describe's reply comes after 5 host ticks), `screenshot_node_crop` (fake capture 100×100, node box 10,10,20,20 at scale 1 → reply 20×20).
- [ ] **Step 2:** Run. Expected: fail.
- [ ] **Step 3:** Implement; write `docs/devtools-protocol.md`.
- [ ] **Step 4:** Run. Expected: pass.
- [ ] **Step 5: Commit** `git commit -m "DevTools: GameGUI domain for tests"`

### Task 14: Python client

**Files:**
- Create: `tools/devtools/gamegui_devtools/__init__.py` (exports `launch`, `connect`, `GameGUI`, `GameGUIError`)
- Create: `tools/devtools/gamegui_devtools/websocket.py` (client handshake, masked frames, fragments, ping)
- Create: `tools/devtools/gamegui_devtools/client.py` (`GameGUI`, `Node`, `TimeControl`, `Expectation`)
- Create: `tools/devtools/gamegui_devtools/launch.py`
- Create: `tools/devtools/gamegui_devtools/png.py` (decode 8-bit RGB/RGBA non-interlaced PNG with `zlib`; `diff(a, b, tolerance) -> (count, image)`)
- Create: `tools/devtools/tests/test_websocket.py`, `tools/devtools/tests/test_png.py`, `tools/devtools/tests/test_client.py` (against a fake server thread)

**Interfaces:**
- Produces:
  - `connect(url: str, timeout: float = 30.0) -> GameGUI`; `launch(argv: list[str], timeout: float = 30.0, env=None) -> App` (context manager; reads stdout until the listening line; `App.ui`, `App.process`; on exit sends `GameGUI.exit`, then terminates after 5 s).
  - `GameGUI.send(method: str, **params) -> dict` (raises `GameGUIError(code, message)`); `query`, `find(selector) -> Node`, `click(target, offset=None, button="left", count=1)`, `move`, `type(text)`, `key(name)`, `press(key, modifiers=())`, `touch(id, phase, target)`, `navigate(direction)`, `get_property(target, name) -> str`, `set_property(target, name, value)`, `evaluate(lua) -> object` (Python value for number, string, boolean, None), `wait_for(selector, state="visible", property=None, equals=None, lua=None, timeout_frames=600)`, `wait_for_idle(timeout_frames=600)`, `tree(selector="", depth=-1, properties=False) -> dict`, `screenshot(path=None, target=None) -> bytes`, `expect(target) -> Expectation`, `expect_screenshot(name, target=None, tolerance=0)`, `time: TimeControl` (`lockstep(step=1/60)`, `real()`, `step(frames=1)`), `close()`.
  - `Expectation.to_have_text(text)`, `.to_have_property(name, value)`, `.to_be_visible()`, `.to_be_hidden()`, `.to_be_enabled()`, `.to_be_disabled()`, each one `GameGUI.waitFor`; failures raise `AssertionError` with the server's detail.
  - `expect_screenshot`: reference `tests/devtools/references/<platform>/<name>`; missing → write it and fail with "new reference written, review it"; `GAMEGUI_UPDATE_REFERENCES=1` overwrites; tolerance is the max channel difference; on mismatch writes `<stem>.actual.png` and `<stem>.diff.png` (`<stem>`: the reference's path without `.png`) next to the reference and fails.
  - A target is a selector string or a `Node`.

- [ ] **Step 1: Write the failing tests:** `test_websocket` (masking round trip, a 70000-byte frame uses the 64-bit length form, fragments reassemble); `test_png` (decode a 2×2 RGBA written by the server's encoder, fixture bytes in the test; filters 0–4; diff count and tolerance); `test_client` (fake server records methods: `click("#Ok")` sends `GameGUI.click {"selector":"#Ok"}`; an error reply raises `GameGUIError` with code and message; `expect(...).to_have_text("x")` sends `GameGUI.waitFor` with `property:"Text"`, `equals:"x"`).
- [ ] **Step 2:** Run `python3 -m unittest discover -s tools/devtools/tests -v`. Expected: fail (modules missing).
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run. Expected: pass.
- [ ] **Step 5: Commit** `git commit -m "DevTools: Python client (standard library only)"`

### Task 15: Example suite and CI

**Files:**
- Create: `tests/devtools/test_controls.py` (unittest; reads `GAMEGUI_GUITEST`, default `build/dbg/guitest`; launches `--headless --renderer software --devtools 0` once per class)
- Create: `tests/devtools/conftest.py` (pytest fixture `ui` for people who use pytest; unused by CI)
- Create: `tests/devtools/references/linux-x64/*.png`, `tests/devtools/references/macos-arm64/*.png` (generated, reviewed)
- Modify: `.github/workflows/ci.yml` (Linux and macOS jobs: after ctest, `python3 -m unittest discover -s tools/devtools/tests -v` and `GAMEGUI_GUITEST=./build/cmake/guitest python3 -m unittest discover -s tests/devtools -v`)

- [ ] **Step 1: Write the tests** (port of `controls.script`'s first sections, all in lockstep): `test_button_counts` (click `path:TestWindow.TestButton` twice → `path:TestWindow.ButtonStatus` text `clicked 2 time(s)`); `test_checkbox_toggles`; `test_disabled_checkbox_ignores_click` (set `Enabled` false through `set_property`; click raises `GameGUIError` containing `is disabled`); `test_edit_box_typing` (click `path:TestWindow.TestEdit`, `type("123")`, `key("BACK")` → text ends with `12`); `test_slider_drag_updates_label`; `test_list_box_select`; `test_button_screenshot` (`expect_screenshot("button.png", "path:TestWindow.TestButton")`); `test_console_evaluate` (`evaluate("1 + 1") == 2`).
- [ ] **Step 2:** Run locally on macOS: `GAMEGUI_GUITEST=build/dbg/guitest python3 -m unittest discover -s tests/devtools -v`. Expected: only `test_button_screenshot` fails with "new reference written". Look at `references/macos-arm64/button.png`; rerun. Expected: all pass.
- [ ] **Step 3:** Commit, push the branch with the user's go-ahead, let CI write the Linux reference (the failing job uploads it as an artifact: add `actions/upload-artifact` for `tests/devtools/references/**` on failure), review it, commit it. Expected: CI green on Linux and macOS.
- [ ] **Step 4: Commit** `git commit -m "DevTools: example test suite and CI jobs"`; open PR C after the user says to.

---

## PR D: MCP server and documentation

### Task 16: MCP server

**Files:**
- Create: `tools/devtools/mcp_server.py` (FastMCP from the `mcp` package; `--url ws://...` or `--launch -- <argv...>`)
- Create: `tools/devtools/gamegui_devtools/mcp_tools.py` (plain functions taking a `GameGUI`, so they test without `mcp`)
- Create: `tools/devtools/tests/test_mcp_tools.py`

**Interfaces:**
- Produces MCP tools: `snapshot(selector="", depth=-1) -> str` (indented text tree: `Type#name "text" [hidden] [disabled] @x,y wxh`), `click(target, count=1)`, `type_text(text)`, `press_key(name)`, `wait_for(selector, state="visible", timeout_frames=600)`, `get_property(target, name)`, `set_property(target, name, value)`, `evaluate(lua)`, `screenshot(target="") -> Image`, `set_time(mode, step=1/60)`, `step(frames=1)`.

- [ ] **Step 1: Write the failing tests:** `snapshot` text for a fake tree; each tool calls the client method with the right arguments; errors come back as tool errors with the server's message.
- [ ] **Step 2:** Run `python3 -m unittest tools/devtools/tests/test_mcp_tools.py -v`. Expected: fail.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run. Expected: pass. Then with `pip install mcp` in a venv, start `guitest --devtools 9223`, add the server to Claude Code (`claude mcp add gamegui -- python3 tools/devtools/mcp_server.py --url ws://127.0.0.1:9223/0`), and check `snapshot` and `click` from a session.
- [ ] **Step 5: Commit** `git commit -m "DevTools: MCP server"`

### Task 17: Documentation

**Files:**
- Create: `docs/devtools.md` (turning it on in a host: linking, `DevTools` calls, frame capture; opening Chrome DevTools; security; lockstep; writing tests with the client; references per platform; the MCP server)
- Modify: `README.md` (feature bullet, a "DevTools" section with `docs/images/devtools-*.png`, guitest flags table rows for `--devtools`, `--devtools-token`, `--headless`)
- Modify: `docs/scripting.md` (`print` goes to the log), `docs/host-input.md` (automation turns the double-click timer off in lockstep)
- Modify: `docs/design/2026-12-04-devtools-design.md` (Status: built; what changed while building)

- [ ] **Step 1:** Write the docs; every command in them run once as written.
- [ ] **Step 2:** Check links: `grep -o '](docs/[^)]*)' README.md | sort -u` each exists.
- [ ] **Step 3: Commit** `git commit -m "Document DevTools"`; open PR D after the user says to. GitHub description and topics (`devtools`, `test-automation`) change only with the user's go-ahead.
