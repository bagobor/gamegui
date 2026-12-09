# DevTools quick wins Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Chrome DevTools can force style states, expand Luau values in the Console, and show the running GUI in its screencast pane.

**Architecture:**
- **Forced states:** a forced-state mask on WindowBase that only the style engine reads, driven by `CSS.forcePseudoState`.
- **Expandable values:** Lua registry references held per DevTools session and grouped by objectGroup, served by `Runtime.getProperties`. Windows are addressed by DOM node id instead of a reference.
- **Screencast:** a per-session loop in `Core::update`. It captures through `Automation::captureFrame`, gated on a System frame counter and on the frontend's ack, and encodes PNG on a worker thread.

**Tech Stack:** C++17, Luau, libpng (already used), the guidevtools CDP server, the repo's own CHECK-style test executables run by ctest.

**Spec:** docs/design/2026-12-07-devtools-quick-wins-design.md

## Global Constraints

- No new dependencies. PNG only, through `encodePng` (src/guidevtools/png_encode.h).
- Branch `feat/devtools-quick-wins`, first stacked on `fix/devtools-console` (PR 67), on master since #67 merged. Worktree `/Users/ps/dev/gamegui-dtqw-wt`.
- Build: `cmake -S . -B build/rel -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAMEGUI_DEVTOOLS=ON`, then `cmake --build build/rel`. Tests: `ctest --test-dir build/rel --output-on-failure`. All 24 must stay green.
- Python suites stay green: `GAMEGUI_GUITEST=build/rel/guitest python3 -m unittest discover -s tests/devtools` and `python3 -m unittest discover -s tools/devtools/tests`.
- Builds use `-Werror` with the repo's warning set (`gamegui_warnings`).
- Commits carry the user's identity only: no Co-Authored-By or Claude attribution.
- Comments and docs follow the repo's existing voice (see src/guidevtools/*.cpp) and stop-slop: no em dashes.
- Update docs/devtools.md and docs/devtools-protocol.md (method tables) in the task that adds each method.

## Review Focus

1. A frontend that expands a table holding itself (`t.self = t`) or a 100 000-entry table: `getProperties` returns at most `kMaxProperties` (500) entries and never recurses. Test in Task 2.
2. A window destroyed while the Console still holds its objectId: `getProperties` answers error -32000 "the object is gone" and doesn't crash. Test in Task 3.
3. A frontend that disconnects mid-screencast while an encode is in flight: the encode finishes on the worker, and nothing is sent to the dead connection or touches a freed Core. Test in Task 5.
4. Two frontends forcing different states on the same window: the window shows the union, and one disconnecting drops only its own forces. Test in Task 1.
5. A `__tostring` or `__index` metamethod that loops forever, on a value being expanded: listing fields stays raw (`lua_next`, `lua_rawget`), and describing each value runs under a 1 s deadline. Test in Task 2.

---

### Task 1: Forced style states

**Files:**
- Modify: `src/guilib/src/window.h` (near `getStateMask`, line ~171), `src/guilib/src/window.cpp`
- Modify: `src/guilib/src/styleengine.cpp:657` and `:1092`: read `styleStateMask()` in place of `getStateMask()`
- Modify: `src/guidevtools/domain_css.cpp`, `src/guidevtools/session.h`, `src/guidevtools/devtools.cpp` (`Core::close`), `src/guidevtools/session.cpp` (drop `CSS.forcePseudoState` from `kEmpty` if present)
- Test: `tests/style_test.cpp`, `tests/devtools_protocol_test.cpp`
- Docs: `docs/devtools.md` (Styles section), `docs/devtools-protocol.md`

**Interfaces:**
- Produces, in WindowBase:
  - `unsigned short getForcedStates() const`
  - `void setForcedStates(unsigned short bits)`: requeues the style like `setStateBits` does
  - `unsigned short styleStateMask() const { return m_stateMask | m_forcedStates; }`
- Produces, in Session: `std::map<int, unsigned short> forcedStates;` (node id → the bits this session forces)
- Produces: CSS method `CSS.forcePseudoState {nodeId, forcedPseudoClasses: string[]}` → `{}`

- [ ] **Step 1: Write the failing tests**
  - `tests/style_test.cpp`, `test_forced_states`:
    - A sheet with a `Button:hovered` rule that sets the text colour to red (written in the sheet syntax the existing style_test cases use). After `btn.setForcedStates(gui::State::Hovered)` and a style pass, the button's text colour is red and `btn.getStateMask() & gui::State::Hovered` is 0.
    - After `setForcedStates(0)`, the colour goes back.
    - A real `setStateBits(Hovered, false)` while forced leaves it red.
  - `tests/devtools_protocol_test.cpp`, `test_css_force_pseudo_state`:
    - `forcedPseudoClasses: ["hover","active","focus"]` → `getForcedStates() == Hovered|Pressed|Focused`.
    - `["focus-visible"]` → Focused. `["checked","disabled"]` → Checked|Disabled.
    - `["visited"]` → 0, with an empty `{}` reply.
    - Review Focus 4: two connections force `hover` and `active` on the same node → Hovered|Pressed. Closing the first leaves Pressed.
    - Closing the last leaves 0.
- [ ] **Step 2: Run them and see them fail**
  - Run: `cmake --build build/rel --target style_test devtools_protocol_test && ctest --test-dir build/rel -R 'style_test|devtools_protocol_test' --output-on-failure`
  - Expected: compile error, `setForcedStates` missing.
- [ ] **Step 3: Implement**
  - In WindowBase, add the three members above and `m_forcedStates`.
  - In the style engine, read `styleStateMask()` in `resolveAndApply` and in the rule-explaining function at line ~1092.
  - Add `forcePseudoState` in domain_css.cpp. Store the session's bits in `session.forcedStates[nodeId]`. Set the window's forced states to the OR of every session's bits for that node, using `Core::forEachSession`.
  - In `Core::close`, before the session goes, recompute the OR for each node the closing session forced, without that session. Skip nodes whose windows are gone.
- [ ] **Step 4: Run the tests and see them pass.** Same command. Expected: PASS, 0 failures. Then run the full ctest.
- [ ] **Step 5: Docs, then commit**
  - Docs: a "Forcing states" paragraph in docs/devtools.md with the mapping, and the `CSS.forcePseudoState` row in docs/devtools-protocol.md.
  - Commit: `git commit -m "devtools: force style states from the Styles pane (CSS.forcePseudoState)"`

### Task 2: ScriptSystem value handles

**Files:**
- Modify: `src/guilib/src/scripthost.h` (`EvalResult`, `ScriptSystem`), `src/guilib/src/scripthost.cpp`
- Test: `tests/script_test.cpp`

**Interfaces:**
- Produces:
  - `EvalResult` gains:
    - `int ref = 0;`: a registry reference when the run asked to keep the value and it is a table or userdata, else 0
    - `std::string windowPath;`: set when the value is a window, the path `System::find` takes
  - `EvalResult ScriptSystem::Evaluate(const std::string& source, const std::string& chunkName, double timeoutSeconds = 5.0, bool keep = false);`
  - `struct ValueField { std::string name; EvalResult value; };`
  - `static constexpr size_t kMaxProperties = 500;` on ScriptSystem
  - `bool ScriptSystem::fields(int ref, std::vector<ValueField>& out, bool keep);`: false for an unknown ref. Each field's value is described the way `Evaluate` describes its result. With `keep`, table and userdata fields get their own refs.
  - `void ScriptSystem::releaseValue(int ref);`: `lua_unref`. Unknown refs and 0 are ignored.
  - `size_t ScriptSystem::keptValues() const;`: how many refs are live (for tests and leak checks)

- [ ] **Step 1: Write the failing test** `test_value_handles` in tests/script_test.cpp:
  - `Evaluate("{b = 2, a = 1, 10, 20}", "t", 5.0, true)`:
    - `ok`, `type == "table"`, `ref != 0`
    - `fields(ref, f, false)` gives the names `1, 2, a, b` in that order (array part first, then keys sorted)
    - the values' `text` is `10`, `20`, `1`, `2`
  - `releaseValue(ref)`: `fields(ref, …)` is false afterwards, and `keptValues()` is back to what it was before.
  - Review Focus 1:
    - `local t = {} t.self = t return t`: the field `self` has `type == "table"` and gets its own ref with `keep`.
    - A 100 000-entry table gives exactly `kMaxProperties` fields.
  - Review Focus 5: a field whose metatable's `__tostring` is `while true do end` describes as an error text within ~1 s, and the other fields are intact.
  - `Evaluate("1+1", "n", 5.0, true).ref == 0`.
- [ ] **Step 2: Run it and see it fail.**
  - Run: `cmake --build build/rel --target script_test && ctest --test-dir build/rel -R script_test --output-on-failure`
  - Expected: compile error.
- [ ] **Step 3: Implement**
  - In Evaluate: when `keep` is set and the value is a table or userdata, `lua_ref` it before describing.
  - `windowPath`: reuse the window detection `describeValue` already does, and set the path when the value is a window.
  - `fields`:
    - List with `lua_next`. Number keys sort first ascending, then string keys sorted, then other keys by their `tostring`.
    - Describe each value under a 1 s `Deadline`, the way Evaluate sets one up. Factor Evaluate's deadline setup into a private helper both use.
    - Stop at `kMaxProperties`.
- [ ] **Step 4: Run it and see it pass.** Then run the full ctest.
- [ ] **Step 5: Commit:** `git commit -m "scripts: keep an evaluated value and list its fields"`

### Task 3: Remote objects in the Console

**Files:**
- Modify: `src/guidevtools/domain_runtime.cpp`, `src/guidevtools/session.h`, `src/guidevtools/devtools.cpp` (`Core::close`)
- Test: `tests/devtools_protocol_test.cpp`
- Docs: `docs/devtools.md` (Console paragraph), `docs/devtools-protocol.md`

**Interfaces:**
- Consumes: Task 2's `Evaluate(..., keep)`, `fields`, `releaseValue`, `EvalResult::ref`, `EvalResult::windowPath`.
- Produces:
  - objectId formats: `"lua:<ref>"` for a Lua value, `"node:<nodeId>"` for a window
  - Session gains `std::map<std::string, std::vector<int>> objectGroups;` (group → refs) and `size_t objectRefs = 0;`, capped at `kMaxObjects = 10000` per session. Past the cap, results carry no objectId.
  - Methods:
    - `Runtime.getProperties {objectId, ownProperties, accessorPropertiesOnly, generatePreview}` → `{result: PropertyDescriptor[]}`
    - `Runtime.releaseObject {objectId}` → `{}`
    - `Runtime.releaseObjectGroup {objectGroup}` → `{}` (replaces `nothing`)

- [ ] **Step 1: Write the failing test** `test_console_remote_objects`:
  - `Runtime.evaluate {expression: "{a = 1, b = {c = 2}}", objectGroup: "console"}`:
    - `result.type == "object"`, `result.objectId` starts with `"lua:"`
    - `result.preview.properties` is `[{name:"a",type:"number",value:"1"},{name:"b",type:"object",value:"table (1 entries)"}]`
  - `Runtime.getProperties {objectId}`:
    - two descriptors, `a` with `value.value == 1`
    - `b` with an objectId; expanding it gives `c`
  - `Runtime.getProperties {objectId, accessorPropertiesOnly: true}` → `result == []`.
  - Windows:
    - `Runtime.evaluate {expression: "root:findChild('Btn')"}` (use the fixture's real lookup) → `objectId == "node:<id>"`, `className` is the window type.
    - Its properties include `text`, plus a `children` entry when it has any.
  - Review Focus 2: destroy the window, then `getProperties` → error -32000 "the object is gone".
  - `releaseObjectGroup {objectGroup: "console"}` → the old lua objectId gives the same error.
  - Closing the connection releases its refs: `keptValues()` goes back to what it was before the connection opened.
- [ ] **Step 2: Run it and see it fail.**
  - Run: `cmake --build build/rel --target devtools_protocol_test && ctest --test-dir build/rel -R devtools_protocol_test --output-on-failure`
- [ ] **Step 3: Implement**
  - `evaluate` asks for `keep` only when `objectGroup` is given and `returnByValue` is false.
  - Remote objects for tables and userdata get `{type:"object", className, description, objectId, preview}`. The preview shows at most 5 properties, with `overflow` set when there are more.
  - The first `throwOnSideEffect` early return stays unchanged.
  - `Core::close` releases every ref the session holds.
- [ ] **Step 4: Run it and see it pass.** Then run the full ctest and the Python suites.
- [ ] **Step 5: Docs, then commit**
  - Docs: the Console paragraph, and the three new rows in docs/devtools-protocol.md.
  - Commit: `git commit -m "devtools: expandable Luau values in the Console (Runtime.getProperties)"`

### Task 4: Frame counter and overlay in captures

**Files:**
- Modify: `src/guilib/src/system.h` / `system.cpp` (`draw()`, line ~1759), `src/guilib/src/automation.h` / `automation.cpp` (`captureFrame`, `drawOverlay` at line ~575)
- Test: `tests/automation_test.cpp`, `tests/system_test.cpp`

**Interfaces:**
- Produces:
  - `uint64_t System::frameVersion() const`: counts the `draw()` calls that returned changed
  - `bool Automation::captureFrame(FramePixels done, bool withOverlay = false)`: a capture with `withOverlay` doesn't count toward hiding the highlight

- [ ] **Step 1: Write the failing tests**
  - `system_test`: two `draw()` calls with nothing changed → `frameVersion()` goes up by 1, not 2. Moving a window → it goes up again.
  - `automation_test`: with a highlight shown, `captureFrame(done, true)` pending → `drawOverlay` still draws. The existing test for `withOverlay = false` stays green.
- [ ] **Step 2: Run them and see them fail.**
- [ ] **Step 3: Implement.** Keep a second counter, `m_overlayCaptures`, next to `m_capturesPending`. The hide check at line ~575 reads only the count of non-overlay captures.
- [ ] **Step 4: Run them and see them pass.** Then run the full ctest.
- [ ] **Step 5: Commit:** `git commit -m "automation: frame version, and captures that keep the highlight"`

### Task 5: Page.startScreencast

**Files:**
- Modify: `src/guidevtools/domain_page.cpp`, `src/guidevtools/core.h`, `src/guidevtools/devtools.cpp` (`update`, `close`, destructor), `src/guidevtools/session.h`, `src/guidevtools/session.cpp` (remove `Page.startScreencast` from `kEmpty`)
- Create: `src/guidevtools/image_scale.h`, `src/guidevtools/image_scale.cpp` (and add them to the guidevtools target in CMakeLists.txt)
- Test: `tests/devtools_protocol_test.cpp`
- Docs: `docs/devtools.md` (new "Screencast" section), `docs/devtools-protocol.md`

**Interfaces:**
- Consumes: Task 4's `frameVersion()` and `captureFrame(done, true)`.
- Produces:
  - `std::vector<unsigned char> downscaleRgba(const unsigned char* rgba, int width, int height, int maxWidth, int maxHeight, int& outWidth, int& outHeight);`: box filter, keeps the aspect ratio, never upscales
  - Session gains:
    - `bool screencast = false; int screencastMaxWidth = 0, screencastMaxHeight = 0, everyNthFrame = 1;`
    - `int screencastFrameId = 0;` (the sessionId of the last frame sent)
    - `bool frameInFlight = false;`, `uint64_t sentVersion = 0;`
  - Methods:
    - `Page.startScreencast {format, quality, maxWidth, maxHeight, everyNthFrame}` → `{}`. `format` may be `"jpeg"` or `"png"`; frames are PNG either way.
    - `Page.stopScreencast` → `{}`
    - `Page.screencastFrameAck {sessionId}` → `{}`
  - Event: `Page.screencastFrame {data, metadata: {offsetTop: 0, pageScaleFactor: 1, deviceWidth, deviceHeight, scrollOffsetX: 0, scrollOffsetY: 0, timestamp}, sessionId}`. `deviceWidth` and `deviceHeight` are in GUI units (the renderer size), so the frontend's mouse coordinates land as the Input domain expects.

- [ ] **Step 1: Write the failing test** `test_screencast`, using the fixture's `setFrameCapture`, which collects `FramePixels` (as at line ~2865):
  - After `startScreencast {maxWidth: 2, maxHeight: 2}` and `f.devtools.update()`:
    - one capture is pending
    - answering it with a 4x4 red frame and pumping `update()` until the event arrives gives one `Page.screencastFrame`
    - its data decodes as a PNG of 2x2 (check the IHDR bytes), and `sessionId == 1`
  - Without an ack, a changed frame asks for no capture.
  - After `screencastFrameAck {sessionId: 1}`, with `frameVersion` unchanged, nothing is asked. After a change, one capture is asked.
  - `stopScreencast`: no more captures.
  - Review Focus 3: start, then close the connection while the capture answer is still being encoded. Pump `update()`: nothing is sent and there's no crash. Destroy the fixture with an encode pending, under ASan in CI.
- [ ] **Step 2: Run it and see it fail.**
- [ ] **Step 3: Implement**
  - In `Core::update`: for each screencasting session with no frame in flight and `frameVersion() != sentVersion`, honouring `everyNthFrame`, call `captureFrame(…, true)`.
  - The callback copies the pixels and hands downscale and `encodePng` to a `std::async(std::launch::async, …)` future, which the Core keeps in a list keyed by connection.
  - `update()` polls the ready futures and sends each frame only when its connection is still open.
  - `close()` drops the session's futures from the send list, but the futures finish.
  - `~Core` waits for every future.
- [ ] **Step 4: Run it and see it pass.** Then run the full ctest and the Python suites.
- [ ] **Step 5: Docs, then commit**
  - Docs: a docs/devtools.md "Screencast" section (what shows, the PNG and change-gating cost, headless use), plus the protocol rows.
  - Commit: `git commit -m "devtools: screencast the GUI to the frontend (Page.startScreencast)"`

### Task 6: Check against a real frontend

**Files:** none. If a fix is needed, it goes in the task that owns the code.

- [ ] **Step 1:** Run `build/rel/guitest --devtools --devtools-hosted` in the background. Open the hosted frontend (revision `5ff9b21a37fbc784561076fb23670ae4694bb605`, `inspector.html?ws=127.0.0.1:9223/0`) in the Playwright browser.
- [ ] **Step 2: Check each feature**
  - The left pane shows the GUI. A click there presses a guitest button.
  - In the Console, `{a = 1, b = {c = 2}}` shows a preview and expands two levels.
  - Selecting a button in Elements and ticking `:hover` in Styles changes its look in the screencast.
  - Expected: all three visible in screenshots. Also check that a PNG sent under a `jpeg` request renders. If it doesn't, have `startScreencast` refuse `jpeg` with -32602 and rely on the frontend's fallback; record that as a Ruling.
- [ ] **Step 3:** Save the screenshots outside the repo, for the PR description.
