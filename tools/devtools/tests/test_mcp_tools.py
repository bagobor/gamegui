import base64
import inspect
import os
import subprocess
import sys
import unittest
from unittest import mock

# `python3 -m unittest tools/devtools/tests/test_mcp_tools.py` imports this
# file by its dotted path, with no folder of it on sys.path: support is here
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import support  # noqa: E402
from support import FakeServer  # noqa: E402

from gamegui_devtools import connect, mcp_tools, png  # noqa: E402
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
        with self.assertRaises(ToolError) as caught:
            mcp_tools.step(self.ui)
        self.assertEqual(str(caught.exception), "GameGUI.step: the connection is closed")


if __name__ == "__main__":
    unittest.main()
