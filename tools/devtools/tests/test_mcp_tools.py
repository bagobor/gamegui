import asyncio
import base64
import importlib.metadata
import importlib.util
import inspect
import json
import os
import signal
import subprocess
import sys
import tempfile
import threading
import time
import types
import unittest
from unittest import mock

# `python3 -m unittest tools/devtools/tests/test_mcp_tools.py` imports this
# file by its dotted path, with no folder of it on sys.path: support is here
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import support  # noqa: E402
from support import FakeServer  # noqa: E402

from gamegui_devtools import connect, mcp_tools, png, websocket  # noqa: E402
from gamegui_devtools.mcp_tools import ToolError  # noqa: E402
from gamegui_devtools.png import Image  # noqa: E402

# GameGUI.getTree's reply for the snapshot test
TREE = {
    "nodeId": 2, "type": "Panel", "name": "Root", "visible": True, "enabled": True,
    "box": {"x": 20, "y": 20, "width": 560, "height": 400},
    "children": [
        {"nodeId": 3, "type": "Button", "name": "Btn", "text": "Click", "visible": True, "enabled": True,
         "box": {"x": 30, "y": 30, "width": 100, "height": 28}, "children": []},
        {"nodeId": 4, "type": "Editbox", "name": "Edit", "text": "", "visible": True, "enabled": False,
         "box": {"x": 30, "y": 80, "width": 200, "height": 24}, "children": []},
        {"nodeId": 5, "type": "FrameWindow", "name": "Cover", "visible": False, "enabled": False,
         "box": {"x": 20.5, "y": 20, "width": 140, "height": 48.25}, "children": [
             {"nodeId": 6, "type": "Label", "name": "", "text": 'say "hi"\nthen 😍', "visible": False,
              "enabled": True, "box": {"x": 24, "y": 24, "width": 60, "height": 20}, "children": []},
         ]},
    ],
}

SNAPSHOT = """\
Panel#Root @20,20 560x400
  Button#Btn "Click" @30,30 100x28
  Editbox#Edit "" [disabled] @30,80 200x24
  FrameWindow#Cover [hidden] [disabled] @20.5,20 140x48.25
    Label "say \\"hi\\"\\nthen 😍" [hidden] @24,24 60x20"""


class McpToolsTest(unittest.TestCase):
    def setUp(self):
        self.server = FakeServer().start()
        self.addCleanup(self.server.stop)
        self.ui = connect(self.server.url, timeout=5)
        self.addCleanup(self.ui.close)

    def last_call(self):
        return self.server.calls[-1]

    def test_the_tools(self):
        # names, parameters and defaults as an MCP server lists them (less ui)
        signatures = {tool.__name__: str(inspect.signature(tool)) for tool in mcp_tools.TOOLS}
        self.assertEqual(signatures, {
            "snapshot": "(ui: gamegui_devtools.client.GameGUI, selector: str = '', depth: int = -1) -> str",
            "click": "(ui: gamegui_devtools.client.GameGUI, target: str, count: int = 1) -> str",
            "type_text": "(ui: gamegui_devtools.client.GameGUI, text: str) -> str",
            "press_key": "(ui: gamegui_devtools.client.GameGUI, name: str) -> str",
            "wait_for": "(ui: gamegui_devtools.client.GameGUI, selector: str, state: str = 'visible', "
                        "timeout_frames: int = 600) -> str",
            "get_property": "(ui: gamegui_devtools.client.GameGUI, target: str, name: str) -> str",
            "set_property": "(ui: gamegui_devtools.client.GameGUI, target: str, name: str, value: str) -> str",
            "evaluate": "(ui: gamegui_devtools.client.GameGUI, lua: str) -> str",
            "screenshot": "(ui: gamegui_devtools.client.GameGUI, target: str = '') -> bytes",
            "set_time": "(ui: gamegui_devtools.client.GameGUI, mode: str, step: float = %r) -> str" % (1 / 60),
            "step": "(ui: gamegui_devtools.client.GameGUI, frames: int = 1) -> str",
        })
        for tool in mcp_tools.TOOLS:
            self.assertTrue(inspect.getdoc(tool), tool.__name__)

    def test_no_mcp_import(self):
        # the tools run where the mcp package is not installed
        code = "import sys; sys.modules['mcp'] = None; sys.path.insert(0, sys.argv[1]); import gamegui_devtools.mcp_tools"
        root = os.path.dirname(os.path.dirname(support.HERE))
        subprocess.run([sys.executable, "-c", code, root], check=True)

    def test_snapshot(self):
        self.server.results["GameGUI.getTree"] = TREE
        self.assertEqual(mcp_tools.snapshot(self.ui), SNAPSHOT)
        self.assertEqual(self.last_call(), ("GameGUI.getTree", {"selector": "", "depth": -1, "properties": False}))
        mcp_tools.snapshot(self.ui, "#Root", 1)
        self.assertEqual(self.last_call(), ("GameGUI.getTree", {"selector": "#Root", "depth": 1, "properties": False}))

    def test_click(self):
        self.assertEqual(mcp_tools.click(self.ui, "#Ok"), "clicked #Ok")
        self.assertEqual(self.last_call(), ("GameGUI.click", {"selector": "#Ok"}))
        self.assertEqual(mcp_tools.click(self.ui, "path:Root.Btn", count=2), "clicked path:Root.Btn 2 times")
        self.assertEqual(self.last_call(), ("GameGUI.click", {"selector": "path:Root.Btn", "count": 2}))

    def test_type_text_and_press_key(self):
        self.assertEqual(mcp_tools.type_text(self.ui, "héllo"), 'typed "héllo"')
        self.assertEqual(self.last_call(), ("GameGUI.type", {"text": "héllo"}))
        self.assertEqual(mcp_tools.press_key(self.ui, "RETURN"), "pressed RETURN")
        self.assertEqual(self.last_call(), ("GameGUI.key", {"name": "RETURN"}))

    def test_wait_for(self):
        self.assertEqual(mcp_tools.wait_for(self.ui, "#Btn"), "#Btn is visible")
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {"selector": "#Btn", "state": "visible", "timeoutFrames": 600}))
        self.assertEqual(mcp_tools.wait_for(self.ui, "#Btn", "detached", 5), "#Btn is detached")
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {"selector": "#Btn", "state": "detached", "timeoutFrames": 5}))

    def test_properties(self):
        self.server.results["GameGUI.query"] = {"nodeIds": [4]}
        self.server.results["GameGUI.getProperty"] = {"value": "120 14"}
        self.assertEqual(mcp_tools.get_property(self.ui, "#Btn", "Pos"), "120 14")
        self.assertEqual(self.server.calls[-2:], [
            ("GameGUI.query", {"selector": "#Btn"}),
            ("GameGUI.getProperty", {"nodeId": 4, "name": "Pos"}),
        ])
        self.server.results["GameGUI.setProperty"] = {"value": "0.5"}
        self.assertEqual(mcp_tools.set_property(self.ui, "#Btn", "Transition", "0.50"), "0.5")
        self.assertEqual(self.last_call(), ("GameGUI.setProperty", {"nodeId": 4, "name": "Transition", "value": "0.50"}))

    def test_evaluate(self):
        cases = [
            ({"type": "number", "value": 2, "description": "2"}, "2"),
            ({"type": "number", "value": 0.5, "description": "0.5"}, "0.5"),
            ({"type": "number", "unserializableValue": "-Infinity", "description": "-Infinity"}, "-inf"),
            ({"type": "string", "value": 'say "hi"'}, '"say \\"hi\\""'),
            ({"type": "boolean", "value": True}, "true"),
            ({"type": "boolean", "value": False}, "false"),
            ({"type": "undefined"}, "nil"),
            ({"type": "object", "description": "table (2 entries)"}, "table (2 entries)"),
            ({"type": "object", "description": "Button Frame.Button"}, "Button Frame.Button"),
        ]
        for remote, text in cases:
            with self.subTest(remote=remote):
                self.server.results["Runtime.evaluate"] = {"result": remote}
                self.assertEqual(mcp_tools.evaluate(self.ui, "x"), text)
        self.assertEqual(self.last_call(), ("Runtime.evaluate", {"expression": "x"}))

    def test_screenshot(self):
        data = png.encode(Image(1, 1, b"\x01\x02\x03\x04"))
        self.server.results["GameGUI.screenshot"] = {"data": base64.b64encode(data).decode(), "width": 1, "height": 1}
        self.assertEqual(mcp_tools.screenshot(self.ui), data)
        self.assertEqual(self.last_call(), ("GameGUI.screenshot", {}))
        self.server.results["GameGUI.query"] = {"nodeIds": [5]}
        self.assertEqual(mcp_tools.screenshot(self.ui, "#Btn"), data)
        self.assertEqual(self.server.calls[-2:], [
            ("GameGUI.query", {"selector": "#Btn"}),
            ("GameGUI.screenshot", {"nodeId": 5}),
        ])

    def test_time(self):
        self.assertEqual(mcp_tools.set_time(self.ui, "lockstep"), "lockstep, 0.0166667 s a step")
        self.assertEqual(self.last_call(), ("GameGUI.setTimePolicy", {"mode": "lockstep", "step": 1 / 60}))
        self.assertEqual(mcp_tools.set_time(self.ui, "lockstep", 0.02), "lockstep, 0.02 s a step")
        self.assertEqual(self.last_call(), ("GameGUI.setTimePolicy", {"mode": "lockstep", "step": 0.02}))
        self.assertEqual(mcp_tools.set_time(self.ui, "real"), "real time")
        self.assertEqual(self.last_call(), ("GameGUI.setTimePolicy", {"mode": "real"}))
        self.assertEqual(mcp_tools.step(self.ui), "stepped 1 frame(s)")
        self.assertEqual(self.last_call(), ("GameGUI.step", {"frames": 1}))
        self.assertEqual(mcp_tools.step(self.ui, 5), "stepped 5 frame(s)")
        self.assertEqual(self.last_call(), ("GameGUI.step", {"frames": 5}))

    def test_a_mode_that_is_no_mode(self):
        calls = len(self.server.calls)
        with self.assertRaises(ToolError) as caught:
            mcp_tools.set_time(self.ui, "fast")
        self.assertEqual(str(caught.exception), "mode is lockstep or real, not 'fast'")
        self.assertEqual(len(self.server.calls), calls)

    # --- failures: a ToolError with the server's message ---------------------

    def test_a_refused_request(self):
        self.server.errors["GameGUI.click"] = (-32000, "Root.Btn is hidden")
        with self.assertRaises(ToolError) as caught:
            mcp_tools.click(self.ui, "#Btn")
        self.assertEqual(str(caught.exception), "Root.Btn is hidden (-32000)")

    def test_a_selector_that_matches_nothing(self):
        self.server.results["GameGUI.query"] = {"nodeIds": []}
        with self.assertRaises(ToolError) as caught:
            mcp_tools.get_property(self.ui, "#Nothing", "Text")
        self.assertEqual(str(caught.exception), "#Nothing: matches nothing (-32000)")

    def test_a_wait_that_times_out(self):
        detail = 'timed out after 5 frames: Root.Clicks: visible, enabled, Text = "0"'
        self.server.errors["GameGUI.waitFor"] = (-32000, detail)
        with self.assertRaises(ToolError) as caught:
            mcp_tools.wait_for(self.ui, "#Clicks", "hidden", 5)
        self.assertEqual(str(caught.exception), detail + " (-32000)")

    def test_a_script_error(self):
        self.server.results["Runtime.evaluate"] = {
            "result": {"type": "object", "subtype": "error", "description": "console:1: boom"},
            "exceptionDetails": {"exceptionId": 1, "text": "console:1: boom", "lineNumber": 0, "columnNumber": 0},
        }
        with self.assertRaises(ToolError) as caught:
            mcp_tools.evaluate(self.ui, "error('boom')")
        self.assertEqual(str(caught.exception), "console:1: boom (-32000)")

    def test_a_failed_assertion(self):
        with mock.patch.object(self.ui, "wait_for", side_effect=AssertionError("expected #Btn to be visible")):
            with self.assertRaises(ToolError) as caught:
                mcp_tools.wait_for(self.ui, "#Btn")
        self.assertEqual(str(caught.exception), "expected #Btn to be visible")

    def test_no_reply_in_time(self):
        self.server.delay["GameGUI.key"] = 0.4
        self.ui.timeout = 0.15
        with self.assertRaises(ToolError) as caught:
            mcp_tools.press_key(self.ui, "RETURN")
        self.assertEqual(str(caught.exception), "GameGUI.key: no reply in 0.15 s")

    def test_a_lost_connection(self):
        self.server.events["GameGUI.step"] = ["<html>not json"]
        with self.assertRaises(ToolError) as caught:
            mcp_tools.step(self.ui)
        self.assertIn("GameGUI.step: the server sent a message that is no JSON object", str(caught.exception))
        self.assertTrue(str(caught.exception).endswith(mcp_tools.LOST))
        # the next call fails at once, and says what to do
        with self.assertRaises(ToolError) as caught:
            mcp_tools.step(self.ui)
        self.assertEqual(str(caught.exception), "GameGUI.step: the connection is closed" + mcp_tools.LOST)
        self.assertIn("restart this MCP server", mcp_tools.LOST)

    def test_a_refused_argument(self):
        # more than a message takes: the client refuses it before sending
        with mock.patch.object(websocket, "MAX_MESSAGE", 100):
            with self.assertRaises(ToolError) as caught:
                mcp_tools.type_text(self.ui, "x" * 200)
        self.assertRegex(str(caught.exception), r"^a message of \d+ bytes: the server takes 100 at most$")
        self.assertNotIn("GameGUI.type", [method for method, _ in self.server.calls])


SERVER_SCRIPT = os.path.join(os.path.dirname(os.path.dirname(support.HERE)), "mcp_server.py")
REQUIRED = "required"

# each tool's parameters as the server lists them: name, JSON type, default
PARAMETERS = {
    "snapshot": [("selector", "string", ""), ("depth", "integer", -1)],
    "click": [("target", "string", REQUIRED), ("count", "integer", 1)],
    "type_text": [("text", "string", REQUIRED)],
    "press_key": [("name", "string", REQUIRED)],
    "wait_for": [("selector", "string", REQUIRED), ("state", "string", "visible"), ("timeout_frames", "integer", 600)],
    "get_property": [("target", "string", REQUIRED), ("name", "string", REQUIRED)],
    "set_property": [("target", "string", REQUIRED), ("name", "string", REQUIRED), ("value", "string", REQUIRED)],
    "evaluate": [("lua", "string", REQUIRED)],
    "screenshot": [("target", "string", "")],
    "set_time": [("mode", "string", REQUIRED), ("step", "number", 1 / 60)],
    "step": [("frames", "integer", 1)],
}


class StandInServer:
    """The mcp package's server class as load_server() gives it: run()
    returns at once, as when stdin closes."""

    def __init__(self, name, instructions=None):
        self.tools = {}

    def add_tool(self, fn, name, description):
        self.tools[name] = fn

    def run(self, transport):
        pass


def load_server():
    """mcp_server.py as a module, over a stand-in for the mcp package: its
    shutdown functions use none of it."""
    stand_in = {name: types.ModuleType(name) for name in
                ("mcp", "mcp.server", "mcp.server.mcpserver", "mcp.server.mcpserver.exceptions")}
    stand_in["mcp.server.mcpserver"].Image = object
    stand_in["mcp.server.mcpserver"].MCPServer = StandInServer
    stand_in["mcp.server.mcpserver.exceptions"].ToolError = Exception
    with mock.patch.dict(sys.modules, stand_in):
        spec = importlib.util.spec_from_file_location("mcp_server_under_test", SERVER_SCRIPT)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
    return module


# a SIGTERM while mcp_server.py closes once stdin closed: main() with
# --launch, a host process that sleeps and an App whose close() hangs
CLOSING_CHILD = """
import subprocess, sys, time
sys.path.insert(0, sys.argv[1])
import test_mcp_tools
server = test_mcp_tools.load_server()
host = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])

class App:
    ui, url, process = None, "ws://127.0.0.1:1/0", host

    def close(self):
        print(host.pid, flush=True)
        time.sleep(30)

server.launch = lambda command: App()
server.main(["--launch", "--", "host"])
"""


class ShutdownTest(unittest.TestCase):
    """How mcp_server.py closes when SIGTERM comes during a call: no wait
    without bound for the call, which holds the gate (no mcp package)."""

    @classmethod
    def setUpClass(cls):
        cls.server = load_server()

    def test_close_once_the_gate_is_free(self):
        gate = self.server.Gate()
        done = []
        self.server.shut(gate, lambda: done.append(("close", gate.locked())), lambda: done.append("force"))
        self.assertEqual(done, [("close", True)])
        self.assertFalse(gate.locked())

    def test_close_after_the_call_returns(self):
        gate = self.server.Gate()
        calling, release = threading.Event(), threading.Event()

        def call():
            with gate:
                calling.set()
                release.wait(10)
        caller = threading.Thread(target=call)
        caller.start()
        self.addCleanup(caller.join)
        calling.wait(5)
        threading.Timer(0.1, release.set).start()
        done = []
        self.server.shut(gate, lambda: done.append("close"), lambda: done.append("force"), wait=5)
        self.assertEqual(done, ["close"])

    def test_force_when_a_call_holds_on(self):
        gate = self.server.Gate()
        calling, release = threading.Event(), threading.Event()

        def call():
            with gate:
                calling.set()
                release.wait(10)
        caller = threading.Thread(target=call)
        caller.start()
        self.addCleanup(caller.join)
        self.addCleanup(release.set)
        calling.wait(5)
        self.assertFalse(gate.held_here())
        done = []
        started = time.monotonic()
        self.server.halt(gate, lambda: done.append("close"), lambda: done.append("force"), wait=0.2)
        self.assertEqual(done, ["force"])
        self.assertLess(time.monotonic() - started, 2)

    def test_force_at_once_on_the_calls_thread(self):
        # mcp 1 runs a call on the main thread, and the SIGTERM handler
        # interrupts it there: waiting for the gate would wait it out
        gate = self.server.Gate()
        done = []
        started = time.monotonic()
        with gate:
            self.server.halt(gate, lambda: done.append("close"), lambda: done.append("force"), wait=5)
        self.assertEqual(done, ["force"])
        self.assertLess(time.monotonic() - started, 1)

    def test_a_call_holds_the_gate_on_its_thread(self):
        gate = self.server.Gate()

        def held(ui):
            return gate.held_here()
        self.assertIs(self.server.bind(held, None, gate)(), True)
        self.assertFalse(gate.locked())
        self.assertFalse(gate.held_here())

    @unittest.skipIf(sys.platform == "win32", "SIGTERM is TerminateProcess on Windows")
    def test_sigterm_while_closing(self):
        # main() holds the gate in close(): the handler it installed for the
        # close terminates the host and exits, with no wait for the gate
        child = subprocess.Popen([sys.executable, "-c", CLOSING_CHILD, os.path.dirname(support.HERE)], stdout=subprocess.PIPE,
                                 stderr=subprocess.DEVNULL, text=True)
        self.addCleanup(child.stdout.close)
        self.addCleanup(lambda: child.poll() is None and child.kill())
        host = int(child.stdout.readline())
        started = time.monotonic()
        child.send_signal(signal.SIGTERM)
        self.assertEqual(child.wait(15), 0)
        self.assertLess(time.monotonic() - started, 3)
        with self.assertRaises(ProcessLookupError):
            os.kill(host, 0)

    def test_terminate(self):
        host = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
        self.server.terminate(host, grace=5)
        self.assertIsNotNone(host.returncode)

    @unittest.skipIf(sys.platform == "win32", "SIGTERM cannot be ignored on Windows")
    def test_terminate_kills_a_host_that_stays(self):
        code = "import signal, time; signal.signal(signal.SIGTERM, signal.SIG_IGN); print(1, flush=True); time.sleep(60)"
        host = subprocess.Popen([sys.executable, "-c", code], stdout=subprocess.PIPE)
        self.addCleanup(host.stdout.close)
        host.stdout.readline()   # its SIGTERM handler is set
        self.server.terminate(host, grace=0.2)
        self.assertEqual(host.returncode, -signal.SIGKILL)


# the mcp package's major version is 1 (mcp 1 runs a sync tool on the main thread)
MCP_1 = bool(importlib.util.find_spec("mcp")) and importlib.metadata.version("mcp").startswith("1.")


def field(obj, snake, camel):
    """A result's field: mcp 2 names it in snake case, mcp 1 in camel case."""
    return getattr(obj, snake) if hasattr(obj, snake) else getattr(obj, camel)


@unittest.skipUnless(importlib.util.find_spec("mcp"), "needs the mcp package (pip install mcp, Python 3.10+)")
class McpServerTest(unittest.TestCase):
    """mcp_server.py over stdio, attached to a FakeServer, as the mcp
    package's own client sees it: what bind() makes of the tools."""

    def test_over_stdio(self):
        server = FakeServer().start()
        self.addCleanup(server.stop)
        data = png.encode(Image(1, 1, b"\x01\x02\x03\x04"))
        server.results["GameGUI.screenshot"] = {"data": base64.b64encode(data).decode(), "width": 1, "height": 1}
        server.errors["GameGUI.click"] = (-32000, "#Nothing: matches nothing")
        # the server's log, out of the test's output; shown if the session fails
        errlog = tempfile.TemporaryFile("w+")
        self.addCleanup(errlog.close)
        try:
            # debug off under -X dev too: the client's process spawn is a slow callback
            tools, click, shot = asyncio.run(self.session(server.url, errlog), debug=False)
        except Exception as e:
            errlog.seek(0)
            self.fail("%r\nthe server's stderr:\n%s" % (e, errlog.read()))

        listed = {}
        for tool in tools:
            schema = field(tool, "input_schema", "inputSchema")
            listed[tool.name] = [(name, p["type"], p.get("default", REQUIRED)) for name, p in schema["properties"].items()]
            self.assertEqual(schema.get("required", []), [n for n, _, d in listed[tool.name] if d is REQUIRED], tool.name)
            self.assertEqual(tool.description, inspect.getdoc(getattr(mcp_tools, tool.name)))
        self.assertEqual(listed, PARAMETERS)

        self.assertTrue(field(click, "is_error", "isError"))
        self.assertIn("#Nothing: matches nothing (-32000)", click.content[0].text)

        self.assertFalse(field(shot, "is_error", "isError"))
        self.assertEqual([c.type for c in shot.content], ["image"])
        self.assertEqual(field(shot.content[0], "mime_type", "mimeType"), "image/png")
        self.assertEqual(base64.b64decode(shot.content[0].data), data)
        self.assertEqual(server.calls[2:], [("GameGUI.click", {"selector": "#Nothing"}), ("GameGUI.screenshot", {})])

    @unittest.skipIf(sys.platform == "win32", "SIGTERM is TerminateProcess on Windows")
    def test_sigterm_during_a_call(self):
        # stdin stays open and the call's reply comes late: the server
        # exits once CLOSE_WAIT has passed all the same
        server = FakeServer().start()
        self.addCleanup(server.stop)
        server.delay["GameGUI.key"] = 30
        process = subprocess.Popen([sys.executable, SERVER_SCRIPT, "--url", server.url], stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        self.addCleanup(process.stdout.close)
        self.addCleanup(process.stdin.close)
        self.addCleanup(lambda: process.poll() is None and process.kill())

        def send(message):
            process.stdin.write(json.dumps(dict(message, jsonrpc="2.0")) + "\n")
            process.stdin.flush()
        send({"id": 1, "method": "initialize", "params": {
            "protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "0"}}})
        self.assertIn('"id":1', process.stdout.readline())
        send({"method": "notifications/initialized"})
        send({"id": 2, "method": "tools/call", "params": {"name": "press_key", "arguments": {"name": "RETURN"}}})
        deadline = time.monotonic() + 10
        while ("GameGUI.key", {"name": "RETURN"}) not in server.calls and time.monotonic() < deadline:
            time.sleep(0.02)
        self.assertIn(("GameGUI.key", {"name": "RETURN"}), server.calls)
        started = time.monotonic()
        process.send_signal(signal.SIGTERM)
        # mcp 2 runs the call on a worker thread: CLOSE_WAIT (5 s) passes,
        # then close() waits up to 1 s for the server's close frame. mcp 1
        # runs it on the main thread, where the handler closes at once.
        self.assertEqual(process.wait(15), 0)
        self.assertLess(time.monotonic() - started, 3 if MCP_1 else 8)

    async def session(self, url, errlog):
        from mcp import ClientSession, StdioServerParameters
        from mcp.client.stdio import stdio_client

        params = StdioServerParameters(command=sys.executable, args=[SERVER_SCRIPT, "--url", url])
        async with stdio_client(params, errlog=errlog) as (read, write):
            async with ClientSession(read, write) as session:
                await session.initialize()
                tools = (await session.list_tools()).tools
                click = await session.call_tool("click", {"target": "#Nothing"})
                shot = await session.call_tool("screenshot", {})
        return tools, click, shot


if __name__ == "__main__":
    unittest.main()
