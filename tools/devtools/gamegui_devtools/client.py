"""The GameGUI client: drives a gamegui host through its DevTools server.

Each method sends one request of docs/devtools-protocol.md and waits for
its reply. A target is a selector string, a Node (from find or query) or an
(x, y) point in GUI units; methods that need a node take no point.

    ui = connect("ws://127.0.0.1:9223/0")
    ui.time.lockstep()
    ui.click("path:TestWindow.TestButton")
    ui.expect("path:TestWindow.ButtonStatus").to_have_text("clicked 1 time(s)")
    ui.expect_screenshot("button.png")
    ui.close()

Errors: a refused request raises GameGUIError(code, message) with the
server's code and message; a failed expect() raises AssertionError with the
server's detail; no reply in time raises TimeoutError, and a lost
connection, or a message that is no JSON object, ConnectionError. A message
that is no JSON object fails the connection, and so does a broken WebSocket
frame: the next call raises ConnectionError at once. A reply that comes
after its request timed out is dropped.

Messages: on connect the client enables the Runtime and Log domains, and
keeps what they send in ui.messages, a deque of Message(source, level, text):
source "console" for a script's print (Runtime.consoleAPICalled, level
"log"), "log" for what the GUI logs (Log.entryAdded: "info", "warning" or
"error"), the lines from before the connection first. An event handler's
script error comes only through Log, so check ui.errors(), the messages of level "error". ui.events keeps
the events the server sent, as {"method", "params"}, in order. Both keep
the last HISTORY (10000) entries, or as many as the history argument of
connect() or launch() says, so a long-lived client does not grow for ever.
Once full, each new entry pushes the oldest out and an index into them
shifts: to check what comes after a point, clear() them there.

Screenshot references: expect_screenshot(name) compares with
<root>/<platform>/<name>, where root is the references argument of
connect() or launch(), else $GAMEGUI_REFERENCES, else
tests/devtools/references under the current directory, and platform is
linux-x64, macos-arm64 or <system>-<machine>.
"""

from __future__ import annotations

import base64
import json
import os
import platform
import time
from collections import deque, namedtuple
from typing import Callable

from . import png
from . import websocket

DEFAULT_TIMEOUT = 30.0
DEFAULT_REFERENCES = os.path.join("tests", "devtools", "references")
# how many events and messages a GameGUI keeps
HISTORY = 10000

Message = namedtuple("Message", "source level text")


class GameGUIError(Exception):
    """The server refused a request: code and message are its error's."""

    def __init__(self, code: int, message: str):
        super().__init__("%s (%s)" % (message, code))
        self.code = code
        self.message = message


class Node:
    """A window the server handed out an id for; the id stays with it until
    it is destroyed."""

    def __init__(self, ui: GameGUI, node_id: int):
        self.ui = ui
        self.id = node_id

    def describe(self) -> dict:
        """Its type, name, path, box, state and properties."""
        return self.ui.describe(self)

    def __eq__(self, other: object) -> bool:
        return isinstance(other, Node) and other.ui is self.ui and other.id == self.id

    def __hash__(self) -> int:
        return hash(self.id)

    def __repr__(self) -> str:
        return "Node(%d)" % self.id


class TimeControl:
    """The GUI's clock: real time, or lockstep, where it moves only by steps."""

    def __init__(self, ui: GameGUI):
        self._ui = ui

    def lockstep(self, step: float = 1 / 60) -> None:
        """Steps of step seconds: one for each action, and those step() asks."""
        self._ui._request("GameGUI.setTimePolicy", {"mode": "lockstep", "step": step})

    def real(self) -> None:
        """The clock follows the host's again."""
        self._ui._request("GameGUI.setTimePolicy", {"mode": "real"})

    def step(self, frames: int = 1) -> None:
        """Runs frames steps (host frames in real time) and returns after them."""
        self._ui._request("GameGUI.step", {"frames": frames}, self._ui._frames_timeout(frames))


class Expectation:
    """Assertions on one target, each a GameGUI.waitFor: they pass as soon as
    the condition holds, and fail when timeout_frames frames went by first."""

    def __init__(self, ui: GameGUI, target, timeout_frames: int = 600):
        self._ui = ui
        self._target = target
        self._timeout_frames = timeout_frames

    def to_have_text(self, text: str) -> None:
        self._wait('to have Text "%s"' % text, property="Text", equals=text)

    def to_have_property(self, name: str, value: str) -> None:
        self._wait('to have %s "%s"' % (name, value), property=name, equals=value)

    def to_be_visible(self) -> None:
        self._wait("to be visible", state="visible")

    def to_be_hidden(self) -> None:
        self._wait("to be hidden", state="hidden")

    def to_be_enabled(self) -> None:
        self._wait("to be enabled", state="enabled")

    def to_be_disabled(self) -> None:
        self._wait("to be disabled", state="disabled")

    def _wait(self, what: str, **condition) -> None:
        selector = None
        try:
            # describe() refuses a destroyed node: that fails the expectation too
            selector = self._ui._selector(self._target)
            self._ui.wait_for(selector, timeout_frames=self._timeout_frames, **condition)
        except GameGUIError as e:
            # -32602 is a mistake in the test, not a failed expectation
            if e.code != -32000:
                raise
            subject = selector if selector is not None else repr(self._target)
            raise AssertionError("expected %s %s: %s" % (subject, what, e.message)) from None


class GameGUI:
    """A connection to a host's DevTools server. Use connect() or launch().

    timeout bounds each reply (waits and steps get their frames' time on
    top); detail, if given, returns text that a lost connection's or a
    timeout's error adds to its message; history is how many events and
    messages it keeps.

    Calls from more than one thread need a lock around them: each call
    reads the connection for its own reply and drops the others'.
    """

    def __init__(self, ws: websocket.WebSocket, timeout: float = DEFAULT_TIMEOUT,
                 references: str | None = None, detail: Callable[[], str] | None = None,
                 history: int = HISTORY):
        self.timeout = timeout
        self.references = references
        self.events: deque[dict] = deque(maxlen=history)
        self.messages: deque[Message] = deque(maxlen=history)
        self.exit_requested = False
        self.time = TimeControl(self)
        self._ws = ws
        self._detail = detail
        self._next_id = 1
        try:
            self._request("Runtime.enable", {})
            self._request("Log.enable", {})
        except BaseException:
            ws.close(0)
            raise

    def __enter__(self) -> GameGUI:
        return self

    def __exit__(self, *exc) -> None:
        self.close()

    def close(self) -> None:
        """Closes the connection; the host keeps running."""
        self._ws.close()

    def send(self, method: str, reply_timeout: float | None = None, **params) -> dict:
        """Sends any method with params, waits for its reply (reply_timeout
        seconds; by default the connection's timeout, plus their time for
        params that ask for frames, timeoutFrames or frames) and returns its
        result."""
        if reply_timeout is None:
            frames = params.get("timeoutFrames", params.get("frames"))
            if isinstance(frames, (int, float)) and not isinstance(frames, bool) and frames > 0:
                reply_timeout = self._frames_timeout(frames)
        return self._request(method, params, reply_timeout)

    def errors(self) -> list[Message]:
        """The messages of level "error": script errors, among others."""
        return [m for m in self.messages if m.level == "error"]

    # --- nodes ---------------------------------------------------------------

    def query(self, selector: str) -> list[Node]:
        """Every window the selector matches, in document order."""
        result = self._request("GameGUI.query", {"selector": selector, "all": True})
        return [Node(self, i) for i in result["nodeIds"]]

    def find(self, selector: str) -> Node:
        """The selector's first match; GameGUIError when nothing matches."""
        ids = self._request("GameGUI.query", {"selector": selector})["nodeIds"]
        if not ids:
            raise GameGUIError(-32000, "%s: matches nothing" % selector)
        return Node(self, ids[0])

    def describe(self, target) -> dict:
        """The node's type, name, path, box, state and properties."""
        return self._request("GameGUI.describe", {"nodeId": self._node_id(target)})

    def tree(self, selector: str = "", depth: int = -1, properties: bool = False) -> dict:
        """The subtree under the selector's first match (the root window for
        ""), depth levels down (-1 for all), with every property if asked."""
        return self._request("GameGUI.getTree", {"selector": selector, "depth": depth, "properties": properties})

    def get_property(self, target, name: str) -> str:
        """A property's text."""
        return self._request("GameGUI.getProperty", {"nodeId": self._node_id(target), "name": name})["value"]

    def set_property(self, target, name: str, value: str) -> str:
        """Sets a property from text; returns its text once set."""
        params = {"nodeId": self._node_id(target), "name": name, "value": value}
        return self._request("GameGUI.setProperty", params)["value"]

    # --- actions -------------------------------------------------------------

    def click(self, target, offset=None, button: str = "left", count: int = 1, force: bool = False) -> None:
        """Clicks the target: a node's middle, or offset (x, y) from its top left.
        count 2 is a double click; force skips the actionability checks."""
        params = self._target(target, offset, force)
        if button != "left":
            params["button"] = button
        if count != 1:
            params["count"] = count
        self._request("GameGUI.click", params)

    def move(self, target, offset=None, force: bool = False) -> None:
        """Moves the pointer to the target."""
        self._request("GameGUI.move", self._target(target, offset, force))

    def type(self, text: str) -> None:
        """Types text into the window with the focus."""
        self._request("GameGUI.type", {"text": text})

    def key(self, name: str) -> None:
        """Presses and releases one key, with no modifiers and no text."""
        self._request("GameGUI.key", {"name": name})

    def press(self, key: str, modifiers=()) -> None:
        """Presses and releases a key with modifiers ("Shift", "Command", ...) held."""
        params = {"key": key}
        if modifiers:
            params["modifiers"] = list(modifiers)
        self._request("GameGUI.press", params)

    def touch(self, id: int, phase: str, target, offset=None, force: bool = False) -> None:
        """Finger id going "down", or its "move", "up" or "cancel", at the target."""
        params = {"id": id, "phase": phase}
        params.update(self._target(target, offset, force))
        self._request("GameGUI.touch", params)

    def navigate(self, direction: str) -> None:
        """A pad's step: "left", "right", "up", "down", "accept" or "cancel"."""
        self._request("GameGUI.navigate", {"direction": direction})

    def focus(self, target) -> None:
        """Gives the focus to a node or the selector's first match."""
        self._request("GameGUI.focus", self._node(target))

    # --- scripts, waits, screenshots -----------------------------------------

    def evaluate(self, lua: str):
        """Evaluates Luau as the console does. Returns a number, string or
        boolean as such, None for nil, and for other values the server's
        RemoteObject, whose description names them: "table (3 entries)",
        "<Type> <path>" for a window, Luau's own text for a function.
        A script error raises GameGUIError with code -32000."""
        result = self._request("Runtime.evaluate", {"expression": lua})
        if "exceptionDetails" in result:
            raise GameGUIError(-32000, result["exceptionDetails"].get("text", "the expression failed"))
        remote = result["result"]
        if "value" in remote:
            return remote["value"]
        if "unserializableValue" in remote:
            return float(remote["unserializableValue"])   # NaN, Infinity, -Infinity, -0
        if remote.get("type") == "undefined":
            return None
        return remote

    def wait_for(self, selector=None, state: str | None = None, property: str | None = None,
                 equals: str | None = None, lua: str | None = None, timeout_frames: int = 600) -> None:
        """Waits for the selector's first match to be in a state ("visible"
        unless given), or for its property to equal a text, or for a Luau
        expression to hold (with no selector). A state given with property,
        equals or lua goes to the server too, which refuses the mix with
        GameGUIError -32602. GameGUIError -32000 when timeout_frames frames
        went by."""
        params = {}
        if selector is not None:
            params["selector"] = self._selector(selector)
        if state is not None:
            params["state"] = state
        elif property is None and equals is None and lua is None:
            params["state"] = "visible"
        if property is not None:
            params["property"] = property
        if equals is not None:
            params["equals"] = equals
        if lua is not None:
            params["lua"] = lua
        params["timeoutFrames"] = timeout_frames
        self._request("GameGUI.waitFor", params, self._frames_timeout(timeout_frames))

    def wait_for_idle(self, timeout_frames: int = 600) -> None:
        """Waits until nothing on the screen moves by itself."""
        self._request("GameGUI.waitForIdle", {"timeoutFrames": timeout_frames}, self._frames_timeout(timeout_frames))

    def expect(self, target, timeout_frames: int = 600) -> Expectation:
        """Assertions on the target, which wait up to timeout_frames frames.

        A Node's expectation follows its path, read when the assertion
        starts: the wait checks whatever window has that path, as a selector
        does, not the node itself. A node destroyed before the assertion
        starts fails it with AssertionError."""
        return Expectation(self, target, timeout_frames)

    def screenshot(self, path: str | None = None, target=None) -> bytes:
        """The next frame as PNG bytes, cut to the target's box if given;
        written to path too if given."""
        params = {} if target is None else {"nodeId": self._node_id(target)}
        data = base64.b64decode(self._request("GameGUI.screenshot", params)["data"])
        if path is not None:
            _write(path, data)
        return data

    def expect_screenshot(self, name: str, target=None, tolerance: int = 0) -> None:
        """Compares a screenshot with the reference <root>/<platform>/<name>.

        A pixel differs when a channel differs by more than tolerance. A
        missing reference is written, and the check fails so that someone
        reviews it. With GAMEGUI_UPDATE_REFERENCES=1 the check passes: a
        missing reference is written, and one whose pixels differ is written
        over (one whose pixels match stays as it is, whatever its bytes). A
        reference that png.decode() cannot read differs from any screenshot.
        On a mismatch <stem>.actual.png and <stem>.diff.png (the differing
        pixels in red; <stem> is the reference's path less its extension)
        go next to the reference, and the check fails.
        """
        root = self.references or os.environ.get("GAMEGUI_REFERENCES") or DEFAULT_REFERENCES
        path = os.path.join(root, platform_name(), name)
        stem = os.path.splitext(path)[0]
        actual_path = stem + ".actual.png"
        diff_path = stem + ".diff.png"
        update = os.environ.get("GAMEGUI_UPDATE_REFERENCES") == "1"
        data = self.screenshot(target=target)
        if not os.path.exists(path):
            os.makedirs(os.path.dirname(path), exist_ok=True)
            _write(path, data)
            _remove(actual_path, diff_path)
            if not update:
                raise AssertionError("%s: new reference written, review it" % path)
            return
        actual = png.decode(data)
        reference = unreadable = None
        with open(path, "rb") as f:
            try:
                reference = png.decode(f.read())
            except ValueError as e:
                unreadable = e   # it differs from any screenshot
        same_size = reference is not None and (actual.width, actual.height) == (reference.width, reference.height)
        count, image = png.diff(reference, actual, tolerance) if same_size else (None, None)
        if count == 0 or update:
            if count != 0:
                _write(path, data)
            _remove(actual_path, diff_path)
            return
        _write(actual_path, data)
        if reference is None:
            _remove(diff_path)
            raise AssertionError("%s cannot be read (%s); see %s" % (path, unreadable, actual_path))
        if not same_size:
            _remove(diff_path)
            raise AssertionError("%s: the screenshot is %dx%d, the reference %dx%d; see %s"
                                 % (path, actual.width, actual.height, reference.width, reference.height, actual_path))
        _write(diff_path, png.encode(image))
        raise AssertionError("%s: %d pixel(s) differ by more than %d; see %s and %s"
                             % (path, count, tolerance, actual_path, diff_path))

    def exit(self, code: int = 0) -> None:
        """Asks the host to quit with the exit code."""
        self._request("GameGUI.exit", {"code": code})

    # --- the wire ------------------------------------------------------------

    def _request(self, method: str, params: dict, timeout: float | None = None) -> dict:
        timeout = self.timeout if timeout is None else timeout
        msg_id = self._next_id
        self._next_id += 1
        sent = False
        try:
            self._ws.send(json.dumps({"id": msg_id, "method": method, "params": params}))
            sent = True
            reply = self._reply(msg_id, time.monotonic() + timeout)
        except TimeoutError:
            if not sent:
                raise TimeoutError("%s: send timed out%s" % (method, self._more())) from None
            raise TimeoutError("%s: no reply in %g s%s" % (method, timeout, self._more())) from None
        except ConnectionError as e:
            raise ConnectionError("%s: %s%s" % (method, e, self._more())) from e
        if "error" in reply:
            error = reply["error"]
            raise GameGUIError(error.get("code"), error.get("message", ""))
        if method == "GameGUI.exit":
            # a second exit's code would replace this one's: launch() checks
            self.exit_requested = True
        return reply.get("result", {})

    def _reply(self, msg_id: int, deadline: float) -> dict:
        while True:
            text = self._ws.recv(max(0.0, deadline - time.monotonic()))
            try:
                message = json.loads(text)
            except ValueError:
                message = None
            if not isinstance(message, dict):
                raise self._ws.fail("the server sent a message that is no JSON object: %.200r" % (text,))
            if "id" not in message:
                self._event(message)
            elif message["id"] == msg_id:
                return message
            # else the reply to a request that timed out: nobody awaits it

    def _event(self, event: dict) -> None:
        self.events.append(event)
        method = event.get("method")
        params = event.get("params", {})
        if method == "Runtime.consoleAPICalled":
            text = " ".join(_arg_text(arg) for arg in params.get("args", []))
            self.messages.append(Message("console", params.get("type", "log"), text))
        elif method == "Log.entryAdded":
            entry = params.get("entry", {})
            self.messages.append(Message("log", entry.get("level", "info"), entry.get("text", "")))

    def _more(self) -> str:
        return self._detail() if self._detail is not None else ""

    def _frames_timeout(self, frames: int) -> float:
        # a host draws 60 frames a second, in lockstep too
        return self.timeout + frames / 60

    def _target(self, target, offset, force: bool) -> dict:
        if isinstance(target, tuple) and len(target) == 2:
            params = {"x": target[0], "y": target[1]}
        else:
            params = self._node(target)
        if offset is not None:
            params["offset"] = {"x": offset[0], "y": offset[1]}
        if force:
            params["force"] = True
        return params

    def _node(self, target) -> dict:
        if isinstance(target, Node):
            if target.ui is not self:
                raise ValueError("the node belongs to another connection")
            return {"nodeId": target.id}
        if isinstance(target, str):
            return {"selector": target}
        raise TypeError("a target is a selector, a Node or an (x, y) point, not %r" % (target,))

    def _node_id(self, target) -> int:
        params = self._node(target)
        return params["nodeId"] if "nodeId" in params else self.find(params["selector"]).id

    def _selector(self, target) -> str:
        # waitFor takes selectors only: a node waits on its path
        params = self._node(target)
        return params["selector"] if "selector" in params else "path:" + self.describe(target)["path"]


def connect(url: str, timeout: float = DEFAULT_TIMEOUT, references: str | None = None,
            history: int = HISTORY) -> GameGUI:
    """Connects to a running host's DevTools address (ws://127.0.0.1:<port>/0).
    timeout bounds the connection and each reply; references is the root of
    the screenshot references; history is how many events and messages the
    GameGUI keeps."""
    return GameGUI(websocket.connect(url, timeout), timeout, references, history=history)


def platform_name() -> str:
    """linux-x64, macos-arm64, else <system>-<machine> in lower case."""
    system = platform.system().lower()
    machine = platform.machine().lower()
    if system == "linux" and machine == "x86_64":
        return "linux-x64"
    if system == "darwin" and machine == "arm64":
        return "macos-arm64"
    return "%s-%s" % (system, machine)


def _arg_text(arg: dict) -> str:
    value = arg.get("value")
    if isinstance(value, str):
        return value
    if "value" in arg:
        return json.dumps(value)
    return arg.get("description", arg.get("type", ""))


def _write(path: str, data: bytes) -> None:
    with open(path, "wb") as f:
        f.write(data)


def _remove(*paths: str) -> None:
    for path in paths:
        if os.path.exists(path):
            os.remove(path)
