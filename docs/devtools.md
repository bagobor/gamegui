# DevTools

`guidevtools` is a server inside your program. It speaks a subset of the Chrome DevTools Protocol
on a WebSocket on 127.0.0.1, and Chrome's own DevTools inspects the running GUI through it as it
would a web page:

- **Elements** shows the live window tree. Windows created or destroyed while it is open come and
  go, and after `System::reset` (guitest's F5, or its reload when a data file changes) it reads
  the new tree.
- **Styles** lists every registered property of the selected window. An edit there sets the
  property. Its `:hov` box forces states for the window's styles (`CSS.forcePseudoState`):
  `:hover` is `hovered`, `:active` is `pressed`, `:focus`, `:focus-visible` and `:focus-within`
  are `focused`, and `:checked` and `:disabled` are their own states. Only the style engine sees a
  forced state: the control's own state bits and its behaviour stay as they are. A state stays
  forced until you untick it or the frontend disconnects.
- **Pick and highlight:** the inspect button picks a window on the screen, and hovering a row of
  the tree highlights its window.
- **Console** runs Luau in the GUI's script state and shows what scripts print and the GUI logs.
  A table or a window it returns expands: a table lists its keys and values (read raw, at most
  500), a window its properties and its children. Each connection can retain up to 10 000
  values. Releasing a value, resetting the scripts or disconnecting frees its handle.

Tests and agents drive the same server from outside: they find windows by selector, click, type,
wait for a state, read and set properties and take screenshots. The Python client in
`tools/devtools` does this with the standard library alone, and an MCP server wraps it for agents
such as Claude Code. The [protocol reference](devtools-protocol.md) lists the `GameGUI` methods
they send.

## Turning it on in a host

The CMake option `GAMEGUI_DEVTOOLS` (`ON` by default) builds the `guidevtools` library. An
Emscripten build never has it, as a browser page cannot listen on a socket. A host links it on
purpose, and a program that leaves it out carries no socket or JSON code:

```cmake
if(TARGET guidevtools)
	target_link_libraries(mygame PRIVATE guidevtools)
endif()
```

Make a `gui::DevTools` for the `gui::System`, before you load your layouts so that the
[Console](#opening-chrome-devtools) keeps their lines. Start it, print its listening line, then call
`update()` once a frame, after `System::tick`, on the thread that ticks the system:

```cpp
#include <guidevtools/devtools.h>

gui::DevToolsOptions options;
options.port = 9223;          // 0 picks a free port
options.title = "My game";    // the target's name in chrome://inspect
gui::DevTools devtools(system, options);
std::string error;
if (devtools.start(error))
	printf("%s\n", devtools.listeningLine().c_str());
else
	fprintf(stderr, "DevTools: %s\n", error.c_str());

// each frame
system.tick(dt);
devtools.update();
// ... draw the frame

int code = 0;
if (devtools.exitRequested(code))
	quit(code);               // a client sent GameGUI.exit
```

`listeningLine()` is `DevTools listening on ws://127.0.0.1:<port>/0`, the line Chrome prints for
its own debugging port. The Python client's `launch()` reads the port from it on stdout.
`frontendUrl()` is the address to open in Chrome. `update()` runs what the clients sent: call it
before you draw, and an edit a client makes shows in the same frame. If the server's socket breaks,
the server takes no more connections, and `update()` logs one error through the system's log.

The `gui::DevTools` must not outlive the system. It drives the system's `gui::Automation` when the
host made one, and makes its own otherwise. A host that makes its own automation makes it before
the `gui::DevTools` and keeps it until the `gui::DevTools` is gone.

`guitest` is the worked example: `app/guitest/ui_application.cpp` makes the automation, the frame
capture and the server, and `app/guitest/main.cpp` reads its flags:

| Flag | Effect |
| --- | --- |
| `--devtools [port]` | Serve DevTools on 127.0.0.1 (default port 9223, 0 for any free one) and print the listening line and the frontend URL. A client's `GameGUI.exit` ends the run with its code |
| `--devtools-token <t>` | With `--devtools`: clients must name the token in the URL |
| `--devtools-hosted` | With `--devtools`: let [the frontend Google hosts](#opening-chrome-devtools) connect |
| `--headless` | No window: the software renderer draws into memory. Needs `--renderer software` and one of `--frames`, `--script` or `--devtools` |
| `--pixel-scale <s>` | With `--headless`: pixels per GUI unit (default 1) |

```sh
build/guitest --devtools
```

It prints:

```text
DevTools listening on ws://127.0.0.1:9223/0
DevTools frontend (open it in Chrome): devtools://devtools/bundled/devtools_app.html?ws=127.0.0.1:9223/0
```

Tests run it with no window and a free port:

```sh
build/guitest --headless --renderer software --devtools 0
```

### Frame capture

Screenshots (`Page.captureScreenshot`, `GameGUI.screenshot`) need the frame's pixels, and only the
host can read them back: Metal and Vulkan draw inside the host's own encoder or render pass.
`setFrameCapture` gives DevTools a function that asks the host for its next frame:

```cpp
std::vector<gui::Automation::FramePixels> captures;
devtools.setFrameCapture([&captures](gui::Automation::FramePixels done) {
	captures.push_back(std::move(done));
});

// after a frame is drawn in full
for (const gui::Automation::FramePixels& done : captures)
	done(true, rgba, width, height);    // RGBA, 4 bytes a pixel, top row first
captures.clear();
```

DevTools calls the function from `update()`. Call each `done` once, on the same thread, with the
first frame you draw in full after that; `false` in place of `true` reports a failed read-back. If
your loop skips frames that did not change (`System::draw()` returned false), draw one while a
capture waits: the frame already on the screen does not count.

- If you drop a `done` without calling it, the client gets -32000 `the host dropped the frame`.
- With no capture function set, a screenshot gets -32000 `this host cannot capture frames`.
- Screenshots never show the highlight or the pick overlay; screencast frames do.

guitest reads back with each renderer's code in `app/guitest/graphics_*` and hands the pixels over
in `ApplicationGUI::onFramePixels`.

## Opening Chrome DevTools

Paste the URL `frontendUrl()` gives into Chrome's address bar. guitest prints it:
`devtools://devtools/bundled/devtools_app.html?ws=127.0.0.1:9223/0`. Elements, Styles and the
Console work as described above; the other panels show nothing of the GUI.

Chrome can also find the target. In `chrome://inspect`, turn on "Discover network targets", add
`localhost:9223` under "Configure…", and click "inspect" under the target named after
`DevToolsOptions::title` (`guitest` for the sample). Discovery reads `/json/list` with no token, so
with a token set, paste the `devtools://` URL instead.

Google's hosted copy of the frontend, which `chrome://inspect` opens for "inspect fallback", gets
403 unless the host allows it: guitest's `--devtools-hosted`, `DevToolsOptions::allowHostedFrontend`.
Chrome does the same and wants `--remote-allow-origins` for it, since any page of that site could
then reach the server. Without it the hosted Console shows nothing and runs nothing, with no error.
With it, and a [token](#security), open

```text
https://chrome-devtools-frontend.appspot.com/serve_rev/@<revision>/inspector.html?ws=127.0.0.1:9223/<token>/0
```

`<revision>` is the hash on the "Revision" line of `chrome://version`, up to its first `-`. Without
a token the address ends in `ws=127.0.0.1:9223/0`; with one, `chrome://inspect` cannot list the
host, so paste the address yourself. Chrome asks once whether that site may reach devices on your
local network: allow it.

Luau typed in the Console runs in the shared script environment with a layout script's rights:
it sees every global and binding, and changes nothing the sandbox locks. The Console runs a line
when you press Enter. The previews it asks for while you type run no Luau.

The Console shows what scripts `print` (`Runtime.consoleAPICalled`) and what the GUI logs
(`Log.entryAdded`); a script error in an event handler arrives as a log entry of level `error`.
The GUI's own messages arrive at level `info`, which the Console shows by default.

The server keeps the last lines of each, at most 1000 and 8 MiB (a line over 8 MiB is not kept),
and a frontend that connects later gets them when it enables Log or Runtime. The history starts
when the `gui::DevTools` is made: make it before you load your layouts, as guitest does, and their
lines show too. What the system logged while it was being constructed is not in it. The Console's
clear button (`Log.clear`, `Runtime.discardConsoleEntries`) drops the history for every
connection: a client that connects after someone cleared the Console gets only the lines logged
since.

Protocol clients that keep evaluated objects should also send
`Runtime.releaseObjectGroup` with the same `objectGroup` they passed to
`Runtime.evaluate`. Clearing the history leaves those objects available.
Use `Runtime.releaseObject` to free a single handle.

A host that gives the library its own `lua_State` keeps that state's own `print`. Lines printed
there reach no print listener (`Automation::addPrintListener`), so neither the Console nor a test
client's messages show them.

## Screencast

The frontend's device toolbar and the `chrome://inspect` window ask for a screencast
(`Page.startScreencast`): DevTools sends the GUI as it draws, highlight and pick overlay included,
so you can watch what you hover in Elements light up. It needs the frame capture above, and stops
with no error on a host without one.

- Frames go one at a time. DevTools asks the host for the next one after the frontend
  acknowledged the last (`Page.screencastFrameAck`) and `System::draw()` reported a changed frame
  since. A GUI that sits still costs nothing.
- Frames are PNG, whatever format the frontend asks for: the frontend draws either. A worker thread
  scales each frame down to `maxWidth` x `maxHeight` and encodes it, so the GUI thread only copies
  the pixels.
- `everyNthFrame` skips changed frames; `quality` changes nothing.
- A screenshot hides the highlight for the frame it takes, so a screencast frame drawn while one is
  taken has none, and the highlight blinks in the screencast.
- A capture that fails, or that the host drops, is asked for again once the GUI changes.
- Headless hosts screencast too (`guitest --headless --renderer software --devtools`), which
  makes a CI run watchable from a frontend.

## Security

The server is a debugger: a client can run Luau with a layout script's rights, set any property
and send any input.

- It listens on 127.0.0.1 only. To reach a host on another machine, forward a local port over SSH
  to the same port number there: the Host check below names the port.
- A request must name the server in its `Host` header: `localhost:<port>`, `127.0.0.1:<port>` or
  `[::1]:<port>`. Any other gets 403, so a site that points its DNS name at 127.0.0.1 reads nothing.
- A request with an `Origin` header gets 403 unless the origin is `devtools://devtools` or starts
  with `chrome-devtools://`. `https://chrome-devtools-frontend.appspot.com`, the frontend Google
  hosts, passes only with `allowHostedFrontend` (`--devtools-hosted`); set a token with it. Test clients send no Origin, and `chrome://inspect` sends none or an
  empty one. A web page open in your browser can neither connect nor read `/json`.
- With a token (`--devtools-token`, `DevToolsOptions::token`: letters, digits, `-`, `.`, `_` and
  `~`), every route carries it: `ws://127.0.0.1:<port>/<token>/0`, `/<token>/json/list` and
  `/<token>/json/version`. Plain `/json/...` answers 404.
- A message over 16 MiB closes its connection with WebSocket code 1009.
- Scripts get no clipboard access, the Console's included.

Anyone on the machine who can reach the port can drive the GUI and run Luau. On a shared machine,
set a token:

```sh
build/guitest --devtools --devtools-token 7f3c9a
```

A shipped game leaves `guidevtools` unlinked.

## Lockstep

In real time, the default, the GUI's clock follows the host's frame times, and a test that waits
for an animation passes or fails with the machine's speed. In lockstep the clock moves only in
steps of a fixed length, and the host's frames between them tick with 0. A client turns it on with
`GameGUI.setTimePolicy {mode: "lockstep", step}`, or `ui.time.lockstep()` in the Python client. The
step is 1/60 s unless the client gives another.

- Each input action runs one step after it, and its reply goes out once the step ran. One input
  event from Chrome's frontend is one step too.
- `GameGUI.step {frames}` runs more steps and replies after them.
- A pending wait runs one step a frame until its condition holds or its frames run out.
- The library's double-click timer is off: two clicks a step apart stay two clicks, and a double
  click comes from a click with `count: 2`.

The same commands then leave the GUI in the same state on any machine. When the connection that
set lockstep closes, time goes back to real, unless another connection holds lockstep or the host
set it. The waits that connection started, and the steps it asked for that have not run, are
dropped. A host sets lockstep itself with `gui::Automation::setTimeMode(gui::TimeMode::Lockstep)`.

## Writing tests with the client

`tools/devtools/gamegui_devtools` needs Python 3.9 or later and nothing outside the standard
library. `launch(argv)` starts the host command `argv`, which must turn DevTools on (for guitest,
`--devtools 0` on a free port), reads the port from its listening line and connects. Leaving the
`with` block sends `GameGUI.exit`, gives the host 5 s to quit, then terminates it. `connect(url)`
attaches to a host that runs.

```python
import os
import sys
import unittest

sys.path.insert(0, os.path.join("tools", "devtools"))
from gamegui_devtools import GameGUIError, launch

GUITEST = ["build/guitest", "--headless", "--renderer", "software", "--devtools", "0"]


class ButtonTest(unittest.TestCase):
    def test_button(self):
        with launch(GUITEST) as app:
            ui = app.ui
            ui.time.lockstep()
            ui.click("path:TestWindow.TestButton")
            ui.expect("path:TestWindow.ButtonStatus").to_have_text("clicked 1 time(s)")

            ui.set_property("path:TestWindow.TestCheck2", "Enabled", "false")
            with self.assertRaises(GameGUIError) as caught:
                ui.click("path:TestWindow.TestCheck2", offset=(6, 6))
            self.assertIn("is disabled", caught.exception.message)

            self.assertEqual(ui.errors(), [])


if __name__ == "__main__":
    unittest.main()
```

- A target is a selector (the [grammar](devtools-protocol.md#conventions)) or a `Node` from
  `find()` or `query()`. A `path:` selector names one window by its dotted path.
- `expect(target)` makes assertions: `to_have_text`, `to_have_property`, `to_be_visible`,
  `to_be_hidden`, `to_be_enabled` and `to_be_disabled`. Each sends one `GameGUI.waitFor`, passes
  as soon as the condition holds, and raises `AssertionError` with the last state the server saw
  once `timeout_frames` (600) frames went by.
- `wait_for()` waits for a selector's state, a property's text or a Luau expression, and
  `wait_for_idle()` until nothing on the screen moves by itself.
- A refused request raises `GameGUIError` with the server's `code` and `message`.
- `ui.messages` keeps what the GUI said, as `Message(source, level, text)`: source `console` and
  level `log` for a script's `print`, source `log` for the GUI's log, with level `info`, `warning` or
  `error`. On connect it also gets the server's [history](#opening-chrome-devtools) of lines logged and
  printed before.
  A script error in an event handler arrives through the log alone, so check `ui.errors()`, the
  messages of level `error`, at the end of a test. `ui.messages` and `ui.events` keep the last
  10000 entries; clear `ui.messages` when a test starts, so that each test sees its own.

The example suite, `tests/devtools/test_controls.py`, ports the first sections of
`guitest/controls.script`: the button, check boxes, an edit box, a slider dragged by touch, a list
box, the Console, a screenshot and `GameGUI.exit`'s code. Run it from the repository root:

```sh
GAMEGUI_GUITEST=build/guitest python3 -m unittest discover -s tests/devtools -v
```

`GAMEGUI_GUITEST` names the guitest binary, `build/dbg/guitest` by default. For pytest,
`tests/devtools/conftest.py` gives a `ui` fixture: a guitest of its own in lockstep for each test.
The client's own tests need no host:

```sh
python3 -m unittest discover -s tools/devtools/tests -v
```

CI runs both on Linux and macOS, after the replay script.

### Client calls

`launch(argv, timeout=30, env=None, references=None, history=10000)` returns an `App`:
`app.ui` is the connection, `app.process` the `Popen`, `app.returncode` the host's exit code and
`app.output()` its last lines. `connect(url, timeout=30, references=None, history=10000)` returns
the connection alone. `timeout` bounds each reply in seconds (waits and steps get their frames'
time on top), `references` is the root of the screenshot references and `history` is how many
events and messages are kept.

In the calls below a `target` is a selector or a `Node`. `click`, `move` and `touch` also take an
`(x, y)` point. Points and offsets are GUI units. `offset=(x, y)` counts from the target's top
left in place of its middle, and `force=True` skips the checks that refuse a hidden, disabled or
covered window.

| Call on `app.ui` | Does |
| --- | --- |
| `query(selector)`, `find(selector)` | Every match as a list of `Node`, or the first one (an error when nothing matches) |
| `describe(target)` | Type, name, path, box, state and properties, as a dict |
| `tree(selector="", depth=-1, properties=False)` | The windows below the selector's first match (the root window for `""`) |
| `get_property(target, name)`, `set_property(target, name, value)` | Read or set a property as text |
| `click(target, offset=None, button="left", count=1, force=False)` | A click; `count=2` is a double click |
| `move(target, offset=None, force=False)` | Moves the pointer |
| `type(text)` | Types into the window with the focus |
| `key(name)`, `press(key, modifiers=())` | One key, alone or with modifiers held (`"Shift"`, `"Command"`) |
| `touch(id, phase, target, offset=None, force=False)` | A finger: `down`, `move`, `up` or `cancel` |
| `navigate(direction)` | A gamepad step: `left`, `right`, `up`, `down`, `accept` or `cancel` |
| `focus(target)` | Gives the window the focus |
| `evaluate(lua)` | Luau, as the Console runs it |
| `wait_for(selector=None, state=None, property=None, equals=None, lua=None, timeout_frames=600)` | Waits for a state, a property's text or a Luau expression |
| `wait_for_idle(timeout_frames=600)` | Waits until nothing on the screen moves by itself |
| `expect(target, timeout_frames=600)` | Assertions, listed above |
| `screenshot(path=None, target=None)` | PNG bytes of the next frame, cut to the target's box if given, also written to `path` |
| `expect_screenshot(name, target=None, tolerance=0)` | Compares with a [reference](#screenshot-references) |
| `time.lockstep(step=1/60)`, `time.real()`, `time.step(frames=1)` | The GUI's [clock](#lockstep) |
| `errors()` | The messages of level `error` |
| `send(method, reply_timeout=None, **params)` | Any [protocol method](devtools-protocol.md), for what has no call of its own |
| `exit(code=0)`, `close()` | Asks the host to quit, or drops the connection and leaves it running |

## Screenshot references

`ui.expect_screenshot(name, target=None, tolerance=0)` compares a screenshot of the frame, or of
the target's box, with `tests/devtools/references/<platform>/<name>`. `references=` of `launch()`
or `connect()`, or `GAMEGUI_REFERENCES`, sets another root. The platform is `linux-x64`,
`macos-arm64`, or `<system>-<machine>` elsewhere. Each platform keeps its own references: the
software renderer rounds differently with and without NEON, and emoji come from each system's
font. Within a platform the software renderer draws the same pixels on every run, so the example
compares them with `tolerance` 0.

- A missing reference is written, and the check fails with `new reference written, review it`.
- A reference that differs fails the check, which leaves `<stem>.actual.png` and `<stem>.diff.png`
  (the differing pixels in red) next to it.
- With `GAMEGUI_UPDATE_REFERENCES=1` the check passes. It writes missing references and writes the
  screenshot over each reference that differs:

```sh
GAMEGUI_UPDATE_REFERENCES=1 GAMEGUI_GUITEST=build/guitest python3 -m unittest discover -s tests/devtools -v
```

When the example tests fail in CI, the job uploads `tests/devtools/references` as the artifact
`devtools-references-Linux` or `devtools-references-macOS`, with each new reference and each
`.actual.png` and `.diff.png`.

The committed `linux-x64` and `macos-arm64` references come from Release builds, as CI makes
them. A new screenshot, or a change to the GUI's look, fails CI until its references are in. To
take them from the run:

1. Download the artifact into an empty folder, from the run's page on GitHub or with
   `gh run download <run id> -n devtools-references-Linux -D <folder>`.
2. Look at each new reference, and at each `.actual.png` beside the reference it differs from.
3. Commit the new reference, or the `.actual.png` under the reference's name. The next run passes.

## The MCP server

`tools/devtools/mcp_server.py` gives an agent such as Claude Code the calls a test makes, to
inspect and drive a running GUI. It needs the `mcp` package (`pip install mcp`), and with it Python
3.10 or later. The package is optional, and CI does not use it. The server works with mcp 1.x,
whose server class is `FastMCP`, and 2.x, where it is `MCPServer`.

Attach it to a host that runs, or let it start one:

```sh
python3 tools/devtools/mcp_server.py --url ws://127.0.0.1:9223/0
python3 tools/devtools/mcp_server.py --launch -- build/guitest --headless --renderer software --devtools 0
```

MCP messages go over stdin and stdout; the server writes its own messages to stderr. With
`--launch` it stops the host when it exits. It connects once and does not reconnect: once the host
is gone, each call's error says to restart the server (`/mcp` in Claude Code). On SIGTERM it waits
5 s at most for a call in flight, then closes the connection anyway (with `--launch`, terminates
the host) and exits.

To add it to Claude Code:

```sh
claude mcp add gamegui -- <python with mcp> <repo>/tools/devtools/mcp_server.py --url ws://127.0.0.1:9223/0
```

`<python with mcp>` is a Python 3.10 or later with the `mcp` package, and `<repo>` is this
repository's root. Give both as absolute paths: Claude Code starts the server in the session's
directory. With `--launch`, give the host's absolute path too.

With [uv](https://docs.astral.sh/uv/) there is nothing to install first, as `uv run` keeps `mcp`
in its own cache:

```sh
claude mcp add gamegui -- uv run --no-project --with mcp python <repo>/tools/devtools/mcp_server.py --url ws://127.0.0.1:9223/0
```

| Tool | Does |
| --- | --- |
| `snapshot(selector, depth)` | The windows as an indented tree, one line each: `Type#name "text" [hidden] [disabled] @x,y wxh` |
| `click(target, count)` | Clicks the middle of the selector's first match; `count` 2 is a double click |
| `type_text(text)` | Types into the window that has the focus |
| `press_key(name)` | Presses and releases one key |
| `wait_for(selector, state, timeout_frames)` | Waits for a state: attached, detached, visible, hidden, enabled, disabled or focused |
| `get_property(target, name)` | A property's text |
| `set_property(target, name, value)` | Sets a property from text |
| `evaluate(lua)` | Runs Luau as the Console does and returns the value |
| `screenshot(target)` | The next frame, or the target's box, as a PNG image |
| `set_time(mode, step)` | `lockstep` or `real` time |
| `step(frames)` | Runs frames and returns after them |

A call that fails comes back as a tool error with the server's message.

### Checking the setup

`tools/devtools/mcp_check.py` takes the server's options, starts the server, speaks MCP to it as
an agent would and makes calls that change nothing: the tool list, a snapshot, `6 * 7` in Luau and
a screenshot. Run it with the Python you gave Claude Code:

```sh
uv run --no-project --with mcp python tools/devtools/mcp_check.py --launch -- build/guitest --headless --renderer software --devtools 0
uv run --no-project --with mcp python tools/devtools/mcp_check.py --url ws://127.0.0.1:9223/0
```

It prints a line for each step and ends with `OK`, or with `FAILED:`, the reason and exit code 1.
