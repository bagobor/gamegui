# DevTools: inspect and drive a running GUI over the Chrome DevTools Protocol (design)

Date: 2026-12-04. Status: built on 2026-12-05, after approval on 2026-12-04. The code departs
from this text where [What changed while building](#what-changed-while-building) says.
[docs/devtools.md](../devtools.md) describes the result for hosts and test writers.

## Intent

The goal is UI test automation in CI. A test runs outside the process, connects
to a running gamegui application, finds windows, clicks and types into them,
waits for the GUI to settle, and checks properties and screenshots. When a test
fails, a person opens the same connection in Chrome DevTools and debugs the GUI
the way they would debug a web page: browse the window tree, pick a window on
screen, edit a property and watch it change, run Luau in the console.

Today the only driver is the replay script of the `guitest` sample
(`app/guitest/ui_application.cpp`, commands `click Window.Path`, `key`, `text`,
`touch`, `nav`, `lua`, `shot`). It runs a fixed list of lines from inside the
sample, so a host such as fxforge, or a game, cannot use it, and nothing outside
the process can see or steer the GUI.

The protocol is a subset of the Chrome DevTools Protocol (CDP), the user's
choice on 2026-12-04. Chrome's own DevTools frontend then serves as the
inspector, and the CI client speaks the same protocol.

## Goals

1. A host turns the debugger on with one call. Chrome DevTools connects to it
   and shows:
   - **Elements:** the live window tree. Windows created or destroyed while it
     is open appear and disappear.
   - **Styles:** every registered property of the selected window (the
     registry the PropertyList inspector reads), editable.
   - **Pick and highlight:** hover a window in the running application to
     highlight it, click to select it in the tree; hovering a tree row
     highlights the window.
   - **Console:** Luau typed there runs in the GUI's script state; the
     library's log messages appear there.
2. CI tests drive the GUI through a Python client: find windows by selector,
   click, type, press keys, touch, step a gamepad, wait for a condition, read
   and set properties, run Luau, take screenshots of the frame or one window.
3. Tests are deterministic: in lockstep mode the GUI clock moves only in the
   steps a test asks for, so the same commands give the same frame on every
   machine. Waits complete on GUI state, never on wall-clock sleeps.
4. `guitest` gains `--devtools [port]` and `--headless`. A CI job runs an
   example pytest suite against `guitest --headless --renderer software
   --devtools 0` on Linux and macOS.
5. The replay script moves onto the same in-process automation API, so one
   implementation of selectors and input serves both. `controls.script` keeps
   passing on every renderer, unchanged.
6. An MCP server wraps the Python client, so Claude can drive and inspect the
   GUI with the same calls a test uses.

## Non-goals (this design)

- Luau breakpoints and stepping (the Sources panel, CDP `Debugger` domain).
  Luau has the hooks for it (`lua_breakpoint`, `lua_singlestep`, debug
  interrupts); it is the next design after this one.
- Performance and timeline panels (`Tracing`, `Profiler`), screencast to the
  frontend, the Network, Application and Memory panels.
- Playwright and Puppeteer. Both inject JavaScript into the page they drive,
  and gamegui has no JavaScript engine, so they cannot drive it even over CDP.
- A W3C WebDriver endpoint. It can sit on the same automation core later.
- The Emscripten build. A browser page cannot listen on a socket; the web
  playground stays as it is.
- Access from other machines. The server listens on loopback only; a remote CI
  box is reached through an SSH tunnel.

## Anti-goals

The design fails, even if it works, if:

- it costs a game anything when off. A host that does not link the DevTools
  target links no socket or JSON code. A `System` with no automation attached
  pays one null pointer check per tree change and per tick, nothing else;
- it opens a door. Nothing listens unless the host asks. A web page in the
  user's browser must not be able to connect and run Luau (see Security);
- it changes what a frame looks like while nobody is connected. The highlight
  draws only while a client has set one;
- tests built on it pass or fail with machine speed.

## Prior art

- **Chromium UI DevTools** (`components/ui_devtools`): Chrome exposes its own
  native Views/Aura tree to the DevTools frontend through five domains: DOM,
  CSS, Overlay, Page and Tracing (protocol.json version 1.3). The frontend
  opens at
  `devtools://devtools/bundled/devtools_app.html?uiDevTools=true&ws=127.0.0.1:<port>/<index>`
  (from `chrome://inspect#native-ui`, "Inspect Native UI"). The server accepts
  a WebSocket only when the Host header is localhost and the Origin header,
  when present, has the `devtools` or `chrome-devtools` scheme or is
  localhost. It serves no `/json` endpoints. Its DOM domain adds
  `dispatchMouseEvent`, `dispatchKeyEvent`, `getNodeBoundsInScreen` and
  `getDeviceScaleFactor`. gamegui copies this subset and the security checks.
  It opens the standard frontend (`devtools_app.html?ws=`), not UI DevTools
  mode: see [Spike results](#spike-results).
- **Lynx DevTool** and the **Avalonia/Uno Chrome.DevTools** packages: other
  native UI trees mapped onto the CDP DOM domain.
- **AltTester** and **Poco**: game UI automation through an instrumented game,
  a socket server inside it, and client libraries that select objects in the
  hierarchy and act on them. The Python client follows their shape (find,
  wait, act).
- The `guitest` replay script: the input commands and their GUI-unit
  coordinates move into the library unchanged.

## Approaches

1. **A subset of the Chrome DevTools Protocol** (chosen). Chrome's frontend is
   the inspector, at no UI cost to us; Chromium's UI DevTools proves the
   frontend works on a native tree. Tests use the same protocol through a
   small client of our own. The cost: we follow Chrome's message shapes (node
   ids, attributes as string pairs, styles as CSS declarations), and the
   frontend is Chrome's to change.
2. **A W3C WebDriver endpoint**, as Appium drivers and WinAppDriver do. Any
   Selenium, WebdriverIO or Appium client in any language could drive it. It
   gives a person nothing to look at while debugging.
3. **Our own protocol and web inspector**, as AltTester and Poco do. Full
   freedom over the protocol; we build and maintain the inspector UI.

Option 1's server can take a WebDriver front door later over the same core,
which covers most of option 2's reach.

## Constraints found in the code

- `gui::System` is single-threaded. Every call into it, from a socket or not,
  has to run on the thread that calls `tick()` and `render()`.
- The host owns the frame loop and the swapchain. Frame readback lives in the
  sample (`app/guitest/graphics_gl.cpp` `readBack`, `graphics_metal.mm`,
  `graphics_vulkan.cpp`, `graphics_software.cpp`), not in the library or
  `guiplatform_*`.
- `TreeNode::add` and `remove` (`base.h`) notify nobody. `System::onWindowDestroyed`
  already runs for every destroyed window and drops the system's pointers.
- `System::tick(delta)` takes the host's delta; window transitions and, after
  the styles work (PRs 49 and 51), the `Animator` advance by that delta.
- The props registry gives each window class's properties by XML name:
  `windowProperties(wnd)`, `propertyText(p, owner)`,
  `setPropertyText(p, owner, text)` (`properties.h`).
- Keys are Windows virtual-key codes (`EventArgs::Keys`), the same numbers CDP's
  `Input.dispatchKeyEvent` carries in `windowsVirtualKeyCode`.
- Mouse and touch positions enter `handle_event` in window pixels; scripts and
  the replay script use GUI units, converted with the pixel scale.
- libpng and zlib are already dependencies of the library; there is no JSON
  library and no socket code.
- macOS CI runners cannot open an OpenGL window. Linux CI runs `guitest` under
  `xvfb-run`. The software render device draws into a host buffer and needs no
  window.
- `ScriptSystem::sandbox()` (PR 14) changes the Luau state for good: no
  `getfenv`/`setfenv`, read-only globals, libraries and bindings, one shared
  environment table for scripts (`scripthost.cpp`). `print` is a locked
  built-in.

## Design

```
  Chrome DevTools frontend          Python client, pytest, MCP server
               \                          /
        WebSocket, CDP JSON, 127.0.0.1:<port>  (+ HTTP /json discovery)
                          |
  guidevtools   server thread  ->  command queue  ->  DevTools::update() on the UI thread
                          |
  guilib        gui::Automation: node ids, tree observer, selectors, input,
                waits, virtual time, highlight, frame capture hook
                          |
  guilib        System, WindowBase tree, props registry, ScriptSystem, Renderer
```

### Automation core (in guilib)

`gui::Automation` is an in-process API with no sockets and no JSON. The replay
script and the DevTools server both use it. A host attaches it with
`System::attachAutomation(Automation*)`; detached, the system's hooks are null
pointers.

- **Node ids.** Each window gets an integer id the first time automation sees
  it, stable until it is destroyed. A `WindowBase*` to id map and its inverse;
  `System::onWindowDestroyed` removes the entry. Ids are never reused within a
  session. The document node is id 1.
- **Tree observer.** `System` calls `TreeObserver::childAdded(parent, child,
  index)`, `childRemoved(parent, child)` and `destroyed(wnd)` when a window
  joins or leaves a parent or is destroyed. The calls go in at
  `WindowBase::addChildWindow`, the removal path, and `onWindowDestroyed`.
- **Selectors** (grammar below): `query(selector, root) -> nodes`.
- **Input.** `move`, `click(button, count)`, `down`, `up`, `wheel`, `key`,
  `keyDown`, `keyUp`, `text`, `compose`, `touch(id, phase)`, `navigate`. A
  target is a point in GUI units, or a node plus an offset (default: its
  centre). Acting on a node first checks that it is visible, enabled, and the
  window `hitTest` finds at that point; when another window is on top, the
  call fails and names it. The replay script's code for these moves here.
- **Screen box.** One function, `Automation::screenBox(wnd)`, gives a window's
  rectangle on screen in GUI units. Highlight, pick, `getBoxModel` and "click
  at the centre" all use it. Today it is the area moved to root coordinates;
  when the render-only transforms of the styles work (PR 51: `Translate`,
  `Scale`, `Pivot`) reach master, this function alone learns them.
- **Waits.** A wait holds a condition and a frame budget. `Automation` checks
  every pending wait after each `tick()` and completes it when the condition
  holds or fails it when the budget runs out. Conditions: a selector is
  attached or detached, visible or hidden, enabled or disabled, focused; a
  property's text equals a value; a Luau expression is truthy; the GUI is
  idle. Idle means no state transition running, no animator track running, no
  touch scroll coasting and no layout waiting for `updateLayouts()`. A pending
  tooltip and the caret blink do not count: in lockstep they are
  deterministic anyway.
- **Virtual time.** Two modes, applied inside `System::tick`:
  - `real` (the default): the host's delta, as today.
  - `lockstep`: the GUI clock moves only when a client asks it to, in steps of
    a fixed delta (default 1/60 s). Between commands the host keeps drawing
    with delta 0, so time stands still while the client thinks, however fast
    the host loops. Each input action runs one step after it, `step(n)` runs
    n, and a wait runs one step at a time until its condition holds or its
    budget is spent. Transitions, the animator, the tooltip delay, the caret
    blink and touch coasting all read the same delta, so the same commands
    give the same frame on any machine.
- **Double clicks.** Under automation the library's own double-click timer
  (`m_clock` against the double-click interval) is off, as for a host whose
  platform reports double clicks. A double click happens only when a client
  asks for `count: 2`; two single clicks stay two single clicks, as in CDP.
- **Highlight and pick.** One highlighted window, with colours. `System::render`
  draws its rectangle after the GUI, only while one is set. In pick mode the
  next pointer move highlights the window under the pointer, and the next click
  selects it and goes no further.
- **Frame capture.** The host provides `setFrameCapture(callback)`. A capture
  request completes after the next frame with RGBA pixels and their size. The
  render devices stay as they are: Metal and Vulkan draw inside the host's
  encoder or render pass and never own the image, so readback belongs to the
  host. guitest wires its existing readback (`app/guitest/graphics_*`) into
  the callback; fxforge already reads back in its Vulkan context.
- **Log tee.** Automation wraps the system's `gui::log`, passes every message
  on, and keeps the messages for clients that subscribed.

### Selectors

One grammar, used by tests, by the Chrome frontend's search and by the replay
script's targets:

| Form | Matches |
| --- | --- |
| `path:TestWindow.TestButton` | the window `System::find` finds for that path |
| `Button` | windows of that type (`getType()`) |
| `#TestButton` | windows with that name |
| `[Text="OK"]` | windows whose property text equals the value (`*=` contains) |
| `:visible`, `:enabled`, `:focused` | state |
| `:has-text("Save")` | the `Text` property contains the string |
| `A B`, `A > B` | descendant, child |
| `:nth(2)` | the third match |

Simple selectors combine as in CSS: `Button#Ok:enabled`. A replay-script
target written as `Window.Path` keeps meaning a path.

### DevTools server (target `guidevtools`)

A separate CMake target that a host links on purpose, behind option
`GAMEGUI_DEVTOOLS` (default ON for the sample and tests).

```cpp
gui::DevTools devtools(system, { .port = 9223, .title = "My game" });
devtools.setFrameCapture(...);
// once per frame, on the UI thread, after system.tick():
devtools.update();
```

- **Transport.** Its own small HTTP/1.1 and WebSocket (RFC 6455) server on a
  background thread: POSIX sockets and Winsock, SHA-1 and base64 for the
  handshake, text frames, fragmented messages, ping and pong, close, and a
  16 MiB message limit. Port 0 lets the system pick one. On start the host
  gets one line, in Chrome's own format:
  `DevTools listening on ws://127.0.0.1:<port>/<id>`.
- **JSON.** nlohmann/json, fetched with FetchContent and linked into this
  target alone.
- **Threads.** The server thread parses messages and queues them.
  `DevTools::update()` runs queued commands against the system on the UI
  thread and queues replies and events back to the socket. Waits and steps
  reply in a later frame.
- **Connections.** Several at once: the frontend and a test client can both
  be attached while a failing test is debugged. Each connection gets events
  for the domains it enabled.
- **Discovery.** `GET /json/version` and `GET /json/list` (also `/json`): one
  target per system with `id`, `type`, `title`, `url`,
  `webSocketDebuggerUrl` and `devtoolsFrontendUrl`, so a configured
  `localhost:<port>` shows under "Discover network targets" in
  `chrome://inspect`. Chromium's UI DevTools serves none of these; step 1
  checks that Chrome lists a target from them.

### Security

- Listens on 127.0.0.1 only.
- Rejects an upgrade whose `Host` is not `localhost`, `127.0.0.1` or `[::1]`
  with its port (stops DNS rebinding).
- Rejects an upgrade with an `Origin` header unless it is `devtools://devtools`
  or a `chrome-devtools://` origin. Test clients send no Origin. A web page in
  the user's browser therefore cannot connect.
- Optional token: when the host sets one, the WebSocket path must carry it
  (`/<token>/<id>`); the listening line prints it.
- `Runtime.evaluate` runs Luau with full access to the system. It is a
  debugger. Shipped games leave the target unlinked.

### Protocol: methods gamegui answers

Any other method gets JSON-RPC error -32601 ("'X' wasn't found"), as Chrome's
backends answer.

**DOM**

| Method | gamegui |
| --- | --- |
| `enable`, `disable` | start and stop tree events for this connection |
| `getDocument {depth}` | `#document` (id 1) whose child is the root window. Each window is an element: `nodeName` its type, `attributes` `["name", <name>]` plus `text`, `visible="false"` and `enabled="false"` when they apply, `childNodeCount`, `children` to the depth asked |
| `requestChildNodes {nodeId, depth}` | event `setChildNodes` |
| `querySelector`, `querySelectorAll` | the selector grammar |
| `performSearch`, `getSearchResults`, `discardSearchResults` | the query as a selector; when it does not parse, a substring match on name, type and text |
| `getBoxModel`, `getContentQuads`, `getNodeBoundsInScreen` | the window's screen rectangle in GUI units |
| `getDeviceScaleFactor` | the renderer's pixel scale |
| `getOuterHTML` | the subtree as tags with the same attributes |
| `setAttributeValue`, `setAttributesAsText` | the matching property, through `setPropertyText` |
| `highlightNode`, `hideHighlight` | as Overlay |
| `pushNodesByBackendIdsToFrontend` | backend ids equal node ids |
| `dispatchMouseEvent`, `dispatchKeyEvent` | as Input (UI DevTools sends these) |
| events | `childNodeInserted`, `childNodeRemoved`, `childNodeCountUpdated`, `attributeModified`, `attributeRemoved` |

Attribute events cover the few tag attributes only. Automation compares them
once per frame for the nodes a connection has been sent; property edits made
through the protocol report at once.

**CSS**

| Method | gamegui |
| --- | --- |
| `enable`, `disable` | |
| `getMatchedStylesForNode` | an inline style (`styleSheetId` `node-<id>`) with one declaration per registered property: its XML name and `propertyText` value |
| `getComputedStyleForNode` | the same properties as a flat list |
| `setStyleTexts` | parses `name: value;` pairs and calls `setPropertyText` on each changed one; a refused value fails the edit and the reply carries the property's current text |
| `getStyleSheetText` | the declarations as text |
| events | `styleSheetChanged` after a property edit |

When the styles work lands, a window's style rules can appear as matched rules
next to the inline one. That is outside this design.

**Overlay:** `highlightNode`, `hideHighlight`, `setInspectMode` (`searchForNode`
and `none`); events `inspectNodeRequested {backendNodeId}` and
`nodeHighlightRequested`.

**Page:** `enable`, `getResourceTree` (one frame, URL `gamegui://<title>`),
`captureScreenshot {format: png, clip}` through the frame capture hook, PNG
encoded with libpng.

**Runtime:** `enable` (one execution context named "Luau"), `evaluate
{expression}`: runs `return <expression>` and, if that does not compile, the
text as a chunk; the reply is a `RemoteObject` (`string`, `number`, `boolean`,
`undefined`, or `object` with a short description of a table or a window).
Errors come back as `exceptionDetails` with Luau's message. The console runs
in the shared script environment with the rights layout scripts have, no
more: it sees every global and binding a layout sees and changes nothing the
sandbox locks. `ScriptSystem` replaces the global `print` before `sandbox()`
runs with one that writes to the system log (and to stdout, as now), so
`print` output and errors from event handlers reach the console as
`consoleAPICalled`.
`runIfWaitingForDebugger` succeeds and does nothing.

**Log:** `enable`; `entryAdded` for each `gui::log` message with its level.

**Input:** `dispatchMouseEvent` (pressed, released, moved, wheel; `x`, `y` in
GUI units; `button`; `clickCount`; `modifiers`), `dispatchKeyEvent` (keyDown,
keyUp, char; `windowsVirtualKeyCode`; `text`; `modifiers`), `insertText`,
`imeSetComposition` (to `System::handleComposition`), `dispatchTouchEvent`
(touchStart, touchMove, touchEnd, touchCancel; one point per id).

**GameGUI** (gamegui's own domain; Chrome's frontend never calls it):

| Method | Does |
| --- | --- |
| `query {selector, all}` | node ids, without `getDocument` first |
| `describe {nodeId}` | type, name, path, rectangle, visible, enabled, focused, every property's text |
| `getTree {selector, depth, properties}` | a subtree as one JSON object: a test's snapshot, an agent's view of the screen |
| `getProperty`, `setProperty {nodeId, name, value}` | through the props registry |
| `click`, `move`, `press`, `type`, `key`, `touch`, `navigate`, `focus` | the automation core's actions, on a node or a point, with its checks |
| `waitFor {selector, state, property, equals, lua, timeoutFrames}` | replies when the condition holds; error on timeout, with the last state seen |
| `waitForIdle {timeoutFrames}` | |
| `setTimePolicy {mode: real or lockstep, step}`, `step {frames}` | virtual time; `step` replies after the frames ran |
| `screenshot {nodeId}` | the frame, or the window's rectangle cut from it, as PNG |
| `exit {code}` | asks the host to quit (guitest honours it) |

### guitest

- `--devtools [port]`: starts the server (default port 9223, 0 for any) and
  prints the listening line. With `--devtools`, the sample keeps running until
  the window closes or a client calls `GameGUI.exit`.
- `--headless`: the software device draws into memory, with no GLFW window and
  no OpenGL. The frame loop, input and capture work as with a window. This
  lets the macOS CI job run the DevTools tests.
- `--script` keeps its syntax and behaviour; it parses lines and calls
  `gui::Automation`.

### Python client (`tools/devtools/gamegui_devtools`)

Standard library only (socket, hashlib, base64, json, zlib), so CI needs no
pip install.

```python
from gamegui_devtools import launch

with launch(["build/guitest", "--headless", "--renderer", "software",
             "--devtools", "0"]) as app:
    ui = app.ui
    ui.time.lockstep(1 / 60)
    ui.click("#TestWindow > #TestButton")
    ui.expect("path:TestWindow.ButtonStatus").to_have_text("clicked 1 time(s)")
    ui.expect_screenshot("button.png")
```

- `launch` starts the host, reads the port from the listening line, connects,
  and stops the process when the block ends. `connect(url)` attaches to a
  running one.
- `expect(...)` assertions send `GameGUI.waitFor`; the client never sleeps in
  a loop.
- `expect_screenshot` compares with a reference PNG (decoded with zlib).
  References are kept per platform (`linux-x64`, `macos-arm64`): the software
  device rounds differently with and without NEON (`fmaf` in `mulAdd`), and
  emoji come from each system's font. Within a platform the software device
  compares exactly; GPU devices compare with a tolerance and write a diff
  image. A missing reference is written and the test fails, asking for
  review.
- A pytest example in `tests/devtools/` ports part of `controls.script`
  (button, check box, edit box, slider, list box) and runs in CI.

### MCP server (`tools/devtools/mcp_server.py`)

Wraps the client: `snapshot` (`GameGUI.getTree`), `click`, `type`, `key`,
`wait_for`, `get_property`, `set_property`, `evaluate`, `screenshot` (as an
image). It needs the `mcp` package, which is optional and not used by CI.

## Build order

Each step is one PR.

1. **Spike (thrown away).** A bare server answering `DOM.getDocument`,
   `CSS.getMatchedStylesForNode`, `Overlay.highlightNode` and
   `Runtime.evaluate` for guitest. Open both frontends, the UI DevTools one
   (`devtools_app.html?uiDevTools=true&ws=...`) and the standard one
   (`devtools_app.html?ws=...`). Record which panels each shows, whether the
   Console works in UI DevTools mode, and whether `chrome://inspect` lists a
   target from `/json/list`. The results pick the frontend URL (the
   standard one, see [Spike results](#spike-results)) and are written into
   this document.
2. **Automation core** in guilib: node ids, tree observer, selectors, input,
   waits, virtual time, highlight, log tee. The replay script moves onto it;
   `controls.script` passes on every renderer.
3. **DevTools server:** `guidevtools` with transport, security checks,
   discovery and the DOM, CSS, Overlay, Page, Runtime, Log and Input domains;
   `guitest --devtools` and `--headless` with its readback behind the frame
   capture callback.
4. **Tests from outside:** the GameGUI domain, the Python client, the pytest
   example and the CI jobs (Linux and macOS, headless software device).
5. **MCP server, documentation** (`docs/devtools.md`, a README section with
   screenshots of DevTools on the gallery), GitHub description and topics.

### Spike results

Run on 2026-12-04 against Chrome 158.0.8127.108 (macOS), with a bare server
in guitest on port 9223 answering `DOM.enable`, `DOM.getDocument` (the whole
tree), `CSS.enable`, `CSS.getMatchedStylesForNode` (one inline `Text`
property, empty for the window the spike selected), `Overlay.highlightNode`,
`Runtime.enable` (one context named "Luau", `auxData.frameId` "main"),
`Runtime.evaluate` (`ExecuteString`, reply `undefined`), and -32601 for every
other method. Playwright opened the frontend pages in Chrome; Chrome loaded
`devtools://` URLs that way without complaint.

**Chosen frontend URL prefix:** `devtools://devtools/bundled/devtools_app.html?ws=`
(followed by `127.0.0.1:<port>/0`). Both modes behaved the same in Chrome
158, and the standard mode is the one the frontend has to keep the Console
in, so a later Chrome that trims `uiDevTools=true` mode cannot take the
Console away. The server gives this URL as `devtoolsFrontendUrl` in
`/json/list`; the spike's own `/json/list` still gave the `uiDevTools=true`
one.

| | `?uiDevTools=true&ws=...` | `?ws=...` |
| --- | --- | --- |
| Panel tabs | Elements, Console, Sources, Network, Performance, Memory, Application, Security, Lighthouse, Recorder | the same |
| Elements | the window tree (`<FrameWindow name="TestWindow">`), expandable, breadcrumbs | the same |
| Styles | `element.style { Text: ; }` for the selected `TestWindow`, a frame window with no text | the same |
| Hover in the tree | `Overlay.highlightNode {nodeId}`, then `Overlay.hideHighlight` | the same |
| Console | context picker shows "Luau"; `print("hello from devtools")` reached `ExecuteString`, which returned true; the console printed `undefined` | the same |
| Methods on connect | the list below | the same set (one call in a different order) |

The `uiDevTools=true` parameter changed nothing visible in Chrome 158. The
Console worked even though `Page.getResourceTree` failed with -32601.
The spike did not confirm that Luau's `print` output reached stdout
(stdout is buffered and the process was killed); `ExecuteString` returning
true is the evidence the line ran.

**chrome://inspect** (a non-incognito profile; Playwright's default context
is incognito and the page then says remote debugging is unavailable): with
"Discover network targets" on and `localhost:9223` added under Configure…,
it polls `/json/version` and `/json/list` and lists "localhost:9223 (spike)"
with the target "guitest gamegui://guitest" and the links inspect, pause and
inspect fallback. "inspect" opens
`devtools://devtools/bundled/inspector.html?remoteFrontend=true&disableSelfXssWarnings=true`
in its own window: an empty screencast pane on the left, Elements with the
window tree and Styles on the right. The browser process makes that
WebSocket connection itself: `GET /0` with Host `127.0.0.1:9223` and **no
Origin header**, so the security check has to accept a missing Origin. That
session sends the same connect list as below, plus
`Page.getNavigationHistory` and `Page.startScreencast`.

**Methods the frontend called on connect** (standard mode, first-seen order,
before any user action; the spike answered four of them, `Runtime.enable`,
`DOM.enable`, `CSS.enable` and `DOM.getDocument`, and the rest with -32601,
and the frontend carried on):

`Network.enable`, `Network.configureDurableMessages`,
`Network.setAttachDebugStack`, `Page.enable`, `Page.getResourceTree`,
`Profiler.enable`, `Runtime.enable`, `Debugger.enable`,
`Debugger.setPauseOnExceptions`, `Debugger.setAsyncCallStackDepth`,
`Log.enable`, `Log.startViolationsReport`, `DOM.enable`, `CSS.enable`,
`Overlay.enable`, `Overlay.setShowViewportSizeOnResize`,
`Emulation.setEmulatedMedia`, `Emulation.setEmulatedVisionDeficiency`,
`Accessibility.enable`, `Animation.enable`, `Autofill.enable`,
`Autofill.setAddresses`, `Audits.enable`, `ServiceWorker.enable`,
`Inspector.enable`, `Target.setAutoAttach` (`autoAttach`,
`waitForDebuggerOnStart`, `flatten` all true), `Target.setDiscoverTargets`,
`Target.setRemoteLocations`, `Runtime.addBinding`,
`CSS.trackComputedStyleUpdates`, `CSS.takeComputedStyleUpdates`,
`DOM.getDocument` (params `{}`, so no `depth`), `Network.setBlockedURLs`,
`Network.emulateNetworkConditionsByRule`, `Network.overrideNetworkState`,
`Runtime.getIsolateId`, `Debugger.setBlackboxPatterns`,
`DOMDebugger.setBreakOnCSPViolation`, `Runtime.runIfWaitingForDebugger`,
`Page.setAdBlockingEnabled`, `Emulation.setFocusEmulationEnabled`,
`Overlay.setShowGridOverlays`, `Overlay.setShowFlexOverlays`,
`Overlay.setShowScrollSnapOverlays`, `Overlay.setShowContainerQueryOverlays`,
`Overlay.setShowIsolatedElements`, `Page.addScriptToEvaluateOnNewDocument`,
`DOM.pushNodesByBackendIdsToFrontend` (`backendNodeIds: []`), and
`CSS.getComputedStyleForNode` once for each node the Elements tree showed
(13 calls: the root window and its 12 children).

Selecting a node adds `DOM.setInspectedNode`, `DOM.getBoxModel`,
`CSS.getInlineStylesForNode`, `CSS.getPlatformFontsForNode`,
`CSS.getMatchedStylesForNode`, `CSS.getAnimatedStylesForNode`,
`DOM.resolveNode`, `CSS.getEnvironmentVariables` and
`CSS.trackComputedStyleUpdatesForNode`. Typing in the Console adds
`Runtime.compileScript` on each keystroke, `Runtime.evaluate` previews,
`Runtime.releaseObjectGroup` and `Runtime.globalLexicalScopeNames`.

**The Console evaluates while you type.** For eager previews and
autocompletion the frontend sends `Runtime.evaluate` with
`throwOnSideEffect: true` (and `timeout: 500`), with partial input such as
`print("hello from` and `globalThis`. The spike ran those through
`ExecuteString`. The real server must not run an evaluate that carries
`throwOnSideEffect: true`; it should answer with an `EvalError`-style
exception (or `undefined`) and leave the GUI alone. Only the evaluate sent
on Enter (`objectGroup: "console"`, `userGesture: true`, no
`throwOnSideEffect`) runs the line. `Runtime.compileScript` can answer with
an empty success.

## Tests

- **Unit (ctest, no window, no GPU):** node ids across create, reparent and
  destroy; tree observer calls; every selector form; input against the same
  expectations the replay script checks; waits that complete, time out, and
  see a window destroyed mid-wait; lockstep (no change between commands
  however many frames the host draws, the same transition state on every
  run, two single clicks never make a double click); highlight off draws
  nothing.
- **Server (ctest):** WebSocket handshake and framing (fragments, ping, close,
  oversized message); Host and Origin rejection; token; each CDP method
  through an in-process loopback with JSON fixtures; unknown methods answer
  -32601.
- **End to end (CI):** the pytest example against headless guitest on Linux
  and macOS.
- **By hand, recorded in the PR:** Chrome DevTools on the gallery: tree,
  pick, Styles edit, Console, with screenshots.

## Decisions made here, open to correction

- The automation core lives in guilib; the socket server is a separate,
  opt-in target.
- Our own WebSocket server, not a library (IXWebSocket, civetweb): a few
  hundred lines, no further dependency.
- nlohmann/json for JSON, in the DevTools target only.
- Coordinates in the protocol are GUI units, the analogue of CSS pixels.
- Several connections at once.
- The custom domain is named `GameGUI`.
- The selector grammar above; `path:` keeps today's dotted paths.
- Loopback only, Host and Origin checks, optional token.
- Virtual time is applied inside `System::tick`, with two modes, `real` and
  `lockstep`; in lockstep each action runs one step and waits step until
  their condition holds.
- Under automation the library's double-click timer is off; a double click
  comes only from `count: 2`.
- Frame readback stays with the host behind `setFrameCapture`; the render
  devices do not change.
- The work starts from master. `Automation::screenBox` is the one place that
  learns PR 51's transforms, and the idle check gains the animator's running
  tracks, in whichever of the two lands second.
- Screenshot references are kept per platform.
- The console has the rights of a layout script; `print` goes to the log.
- Idle means no transition, no animator track and no pending layout.
- `guitest --headless` is part of this work, so macOS CI can run the tests.
- The Python client uses the standard library only.
- The build order above.

## Left to the builder

- Which properties appear as tag attributes beyond `name`, `text`, `visible`
  and `enabled`.
- Exact JSON shapes of the GameGUI replies, error codes beyond -32601, and
  the text of error messages.
- Threading primitives and how replies are batched to the socket thread.
- Default timeouts in frames.
- How the client decodes PNGs and draws diff images.
- Whether `getOuterHTML` output matches layout XML closely enough to paste
  back into a layout.

## What changed while building

The build kept to this design except for the points below, grouped by part.
[docs/devtools.md](../devtools.md) and the
[protocol reference](../devtools-protocol.md) describe what was built.

**Automation core**

- One `Automation` per `System`. `DevTools` drives the one the host attached,
  and makes its own only when there is none.
- Selectors match the system windows (`systemdrag`, `systemtooltip`,
  `systemmenu`) too. The root window can stand on the left of a combinator
  but is never a result; `path:` finds windows under the root alone, and
  `:nth` ends a selector.
- A target takes `force`, as Playwright's actions do: it skips the
  visible, enabled, in-view and covered checks, and still needs a live
  window. The replay script forces its window targets, so
  `controls.script` still tests raw input.
- Points go from GUI units to the host's window pixels. A refused action
  names its reason, "ignores input" and "is out of view" among them.
- Waits hold no window pointer: each check runs the selector again, and a
  match that went away reads "no longer exists". `hidden` holds when
  nothing matches. A wait ends in one of three ways (`WaitOutcome`: `Held`,
  `TimedOut`, `Failed`); `Failed` is a wait that could not start, or a Luau
  check that raised an error.
- Idle also waits for the fade between enabled and disabled, and an idle
  wait holds only once a frame was drawn after it began, so a screenshot
  taken then shows the new look.
- In lockstep one event a client sends is one step: `Automation::StepBatch`
  joins the calls it makes (the modifier keys around a key, the move before
  a click).
- A change of the highlight marks the frame changed, so the highlight shows
  on a GUI that is otherwise still. Captured frames never contain it.

**Scripts and the Console**

- An evaluate with `throwOnSideEffect`, which the Console sends for its
  previews while you type, runs nothing and answers with an `EvalError`.
- `Runtime.consoleAPICalled` carries `print` alone. A script error in an
  event handler reaches clients as a `Log.entryAdded` entry of level
  `error`.
- A host that brings its own `lua_State` keeps its own `print`, whose lines
  reach no client.
- A table of one entry reads "table (1 entry)", and `log:msg("")` logs
  nothing.

**DOM**

- The document's child is the system root window, `systemroot`; the
  layout's root lies below it.
- `localName` is the type name with its case kept (`FrameWindow`). Chrome
  shows `localName` when it is as long as `nodeName`, so a lowercase one
  would put lowercase tags in Elements.
- A child that moves among its siblings reports `childNodeRemoved` and then
  `childNodeInserted`.
- `performSearch` returns the selector's matches together with substring
  matches on name, type and text, as Chrome's own search joins its kinds.

**Transport and discovery**

- The frontend URL is the standard one, with no `uiDevTools=true` (Spike
  results).
- An empty `Origin` counts as none. Methods the frontend calls on connect
  whose results have required fields get results of the right shape or
  -32601, never `{}`.
- With a token, every HTTP route carries it (`/<token>/json/list`,
  `/<token>/json/version`) and plain `/json` answers 404, so
  `chrome://inspect` finds only a server with no token.
- An open WebSocket has no idle timeout: a frontend can sit idle for hours.
- A message with no integer `id` gets -32600 with no `id` field, as
  Chrome's backends answer. `/json/version` names the browser
  `gamegui/dev`.

**GameGUI domain**

- `waitFor`'s `state` defaults to `attached`.
- A node id never handed out answers "no node with id N"; the id of a
  destroyed window answers "node N no longer exists".
- `exit {code}` is tested end to end: the example suite launches guitest
  and reads the code it exits with.

**guitest**

- `--pixel-scale <s>` sets a headless run's pixel scale (default 1), so a
  reference does not depend on the display.
- `--headless` with nothing to end the run (`--frames`, `--script` or
  `--devtools`) is refused.

**Python client and CI**

- The client enables `Runtime` and `Log` on connect and keeps the messages
  of both in one list; `errors()` gives those of level `error`.
- `events` and `messages` keep the last 10000 entries, and a reply that
  comes after its request timed out is dropped.
- CI builds Release, so the `macos-arm64` reference comes from a Release
  build. The Python steps run on Linux and macOS. The `linux-x64`
  reference waits for the first CI run after a push.

**MCP server**

- mcp 2.x renamed `FastMCP` to `MCPServer`. The server takes 2.x and falls
  back to 1.x, and needs Python 3.10 or later.
- The tools are `type_text` and `press_key` in place of `type` and `key`,
  plus `set_time` and `step`.
- It connects once and does not reconnect. A lock keeps the calls, which
  mcp 2 runs on worker threads, one at a time on the connection. On
  SIGTERM it waits 5 s at most for a call in flight, then closes and exits.

## Open risks

- **The frontend's UI DevTools mode may hide the Console.** UI DevTools
  implements no Runtime domain. Step 1 settled it: both modes kept the
  Console in Chrome 158, and gamegui uses the standard frontend URL, whose
  Sources and Network panels show empty.
- **Chrome changes its frontend.** UI DevTools ships inside Chromium, so the
  subset it uses is the one least likely to break.
- **Readback stalls the GPU** for a frame. It happens only on request.
- **A host with several systems** gets one target per system; a game that
  creates and destroys systems sees targets come and go.

## Later

- Luau debugging in the Sources panel (`Debugger` domain).
- Frame timings in the Performance panel (`Tracing`), from the bench counters.
- Screencast for GUIs running on another machine.
- A WebDriver endpoint over the automation core.
- Accessibility (roadmap step 20, AccessKit) can share the node model and the
  roles it needs.
