import asyncio
import base64
import importlib.util
import inspect
import os
import subprocess
import sys
import tempfile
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
            ({"type": "object", "description": "table: 0x1"}, "table: 0x1"),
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
