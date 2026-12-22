import base64
import math
import os
import shutil
import signal
import struct
import sys
import tempfile
import time
import unittest
import zlib
from unittest import mock

import support
from support import FakeServer

import gamegui_devtools
from gamegui_devtools import GameGUI, GameGUIError, connect, launch, png, websocket
from gamegui_devtools.client import Node, platform_name
from gamegui_devtools.png import Image

# the module, which the package's launch() hides
launch_module = sys.modules["gamegui_devtools.launch"]


class ClientTest(unittest.TestCase):
    def setUp(self):
        self.server = FakeServer().start()
        self.addCleanup(self.server.stop)
        self.ui = connect(self.server.url, timeout=5)
        self.addCleanup(self.ui.close)

    def last_call(self):
        return self.server.calls[-1]

    def test_exports(self):
        self.assertIs(gamegui_devtools.GameGUI, GameGUI)
        self.assertTrue(callable(gamegui_devtools.launch))

    def test_connect_enables_runtime_and_log(self):
        self.assertEqual(self.server.calls, [("Runtime.enable", {}), ("Log.enable", {})])

    def test_click_by_selector(self):
        self.ui.click("#Ok")
        self.assertEqual(self.last_call(), ("GameGUI.click", {"selector": "#Ok"}))

    def test_click_with_everything(self):
        self.ui.click(Node(self.ui, 7), offset=(3, 4), button="right", count=2, force=True)
        self.assertEqual(self.last_call(), ("GameGUI.click", {
            "nodeId": 7, "offset": {"x": 3, "y": 4}, "button": "right", "count": 2, "force": True}))

    def test_foreign_node_is_rejected_before_dispatch(self):
        server = FakeServer().start()
        self.addCleanup(server.stop)
        with connect(server.url, timeout=5) as other:
            here, there = Node(self.ui, 2), Node(other, 2)
            self.assertNotEqual(here, there)
            calls = self.server.calls.copy()
            with self.assertRaisesRegex(ValueError, "another connection"):
                self.ui.set_property(there, "Text", "wrong widget")
            with self.assertRaises(ValueError):
                self.ui.click(there)
            self.assertEqual(self.server.calls, calls)

    def test_write_timeout_identifies_the_send(self):
        with mock.patch.object(self.ui._ws, "send", side_effect=TimeoutError("write timed out")):
            with self.assertRaisesRegex(TimeoutError, "GameGUI.click: .*send"):
                self.ui.click("#Ok")

    def test_click_a_point(self):
        self.ui.click((80, 44))
        self.assertEqual(self.last_call(), ("GameGUI.click", {"x": 80, "y": 44}))

    def test_a_target_is_a_selector_a_node_or_a_point(self):
        with self.assertRaises(TypeError):
            self.ui.click(7)

    def test_error_reply_raises(self):
        self.server.errors["GameGUI.click"] = (-32000, "Root.Btn is hidden")
        with self.assertRaises(GameGUIError) as caught:
            self.ui.click("#Btn")
        self.assertEqual(caught.exception.code, -32000)
        self.assertEqual(caught.exception.message, "Root.Btn is hidden")
        self.assertIn("Root.Btn is hidden", str(caught.exception))

    def test_send_any_method(self):
        self.server.results["DOM.getDocument"] = {"root": {"nodeId": 1}}
        self.assertEqual(self.ui.send("DOM.getDocument", depth=1), {"root": {"nodeId": 1}})
        self.assertEqual(self.last_call(), ("DOM.getDocument", {"depth": 1}))

    def test_unknown_method(self):
        self.server.errors["GameGUI.foo"] = (-32601, "'GameGUI.foo' wasn't found")
        with self.assertRaises(GameGUIError) as caught:
            self.ui.send("GameGUI.foo")
        self.assertEqual(caught.exception.code, -32601)

    def test_actions(self):
        self.ui.move("#Btn", offset=(1, 2))
        self.assertEqual(self.last_call(), ("GameGUI.move", {"selector": "#Btn", "offset": {"x": 1, "y": 2}}))
        self.ui.type("héllo")
        self.assertEqual(self.last_call(), ("GameGUI.type", {"text": "héllo"}))
        self.ui.key("RETURN")
        self.assertEqual(self.last_call(), ("GameGUI.key", {"name": "RETURN"}))
        self.ui.press("LEFT")
        self.assertEqual(self.last_call(), ("GameGUI.press", {"key": "LEFT"}))
        self.ui.press("A", modifiers=("Command", "Shift"))
        self.assertEqual(self.last_call(), ("GameGUI.press", {"key": "A", "modifiers": ["Command", "Shift"]}))
        self.ui.touch(1, "down", (80, 44))
        self.assertEqual(self.last_call(), ("GameGUI.touch", {"id": 1, "phase": "down", "x": 80, "y": 44}))
        self.ui.navigate("accept")
        self.assertEqual(self.last_call(), ("GameGUI.navigate", {"direction": "accept"}))
        self.ui.focus("#Edit")
        self.assertEqual(self.last_call(), ("GameGUI.focus", {"selector": "#Edit"}))

    def test_query_and_find(self):
        self.server.results["GameGUI.query"] = {"nodeIds": [2, 3]}
        self.assertEqual(self.ui.query("Button"), [Node(self.ui, 2), Node(self.ui, 3)])
        self.assertEqual(self.last_call(), ("GameGUI.query", {"selector": "Button", "all": True}))
        node = self.ui.find("Button")
        self.assertEqual(node.id, 2)
        self.assertEqual(self.last_call(), ("GameGUI.query", {"selector": "Button"}))

    def test_find_nothing(self):
        self.server.results["GameGUI.query"] = {"nodeIds": []}
        with self.assertRaises(GameGUIError) as caught:
            self.ui.find("#Nothing")
        self.assertEqual(caught.exception.message, "#Nothing: matches nothing")

    def test_properties(self):
        self.server.results["GameGUI.query"] = {"nodeIds": [4]}
        self.server.results["GameGUI.getProperty"] = {"value": "120 14"}
        self.assertEqual(self.ui.get_property("#Btn", "Pos"), "120 14")
        self.assertEqual(self.server.calls[-2:], [
            ("GameGUI.query", {"selector": "#Btn"}),
            ("GameGUI.getProperty", {"nodeId": 4, "name": "Pos"}),
        ])
        self.server.results["GameGUI.setProperty"] = {"value": "0.5"}
        self.assertEqual(self.ui.set_property(Node(self.ui, 4), "Transition", "0.50"), "0.5")
        self.assertEqual(self.last_call(), ("GameGUI.setProperty", {"nodeId": 4, "name": "Transition", "value": "0.50"}))

    def test_describe_and_tree(self):
        self.server.results["GameGUI.describe"] = {"path": "Root.Btn"}
        self.assertEqual(Node(self.ui, 2).describe(), {"path": "Root.Btn"})
        self.assertEqual(self.last_call(), ("GameGUI.describe", {"nodeId": 2}))
        self.server.results["GameGUI.getTree"] = {"nodeId": 2, "children": []}
        self.assertEqual(self.ui.tree("#Root", depth=1), {"nodeId": 2, "children": []})
        self.assertEqual(self.last_call(), ("GameGUI.getTree", {"selector": "#Root", "depth": 1, "properties": False}))

    def test_evaluate(self):
        cases = [
            ({"type": "number", "value": 2, "description": "2"}, 2),
            ({"type": "number", "value": 0.5, "description": "0.5"}, 0.5),
            ({"type": "string", "value": "hi"}, "hi"),
            ({"type": "boolean", "value": False}, False),
            ({"type": "undefined"}, None),
            ({"type": "number", "unserializableValue": "Infinity", "description": "Infinity"}, math.inf),
        ]
        for remote, value in cases:
            with self.subTest(remote=remote):
                self.server.results["Runtime.evaluate"] = {"result": remote}
                result = self.ui.evaluate("x")
                self.assertEqual(result, value)
                self.assertIs(type(result), type(value))
        self.assertEqual(self.last_call(), ("Runtime.evaluate", {"expression": "x"}))
        table = {"type": "object", "description": "table (0 entries)"}
        self.server.results["Runtime.evaluate"] = {"result": table}
        self.assertEqual(self.ui.evaluate("{}"), table)
        self.server.results["Runtime.evaluate"] = {"result": {"type": "number", "unserializableValue": "NaN"}}
        self.assertTrue(math.isnan(self.ui.evaluate("0/0")))

    def test_evaluate_error(self):
        self.server.results["Runtime.evaluate"] = {
            "result": {"type": "object", "subtype": "error", "description": "console:1: boom"},
            "exceptionDetails": {"exceptionId": 1, "text": "console:1: boom", "lineNumber": 0, "columnNumber": 0},
        }
        with self.assertRaises(GameGUIError) as caught:
            self.ui.evaluate("error('boom')")
        self.assertEqual(caught.exception.message, "console:1: boom")

    def test_wait_for(self):
        self.ui.wait_for("#Btn")
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {"selector": "#Btn", "state": "visible", "timeoutFrames": 600}))
        self.ui.wait_for("#Btn", state="detached", timeout_frames=5)
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {"selector": "#Btn", "state": "detached", "timeoutFrames": 5}))
        self.ui.wait_for("#Clicks", property="Text", equals="9")
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {
            "selector": "#Clicks", "property": "Text", "equals": "9", "timeoutFrames": 600}))
        self.ui.wait_for(lua="gui ~= nil")
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {"lua": "gui ~= nil", "timeoutFrames": 600}))
        self.ui.wait_for_idle(timeout_frames=30)
        self.assertEqual(self.last_call(), ("GameGUI.waitForIdle", {"timeoutFrames": 30}))

    def test_wait_for_sends_an_explicit_state_with_a_property(self):
        # the server refuses the mix: the client does not drop the state
        self.server.errors["GameGUI.waitFor"] = (-32602, "state and property: give one of them")
        with self.assertRaises(GameGUIError) as caught:
            self.ui.wait_for("#Clicks", state="hidden", property="Text", equals="9")
        self.assertEqual(caught.exception.code, -32602)
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {
            "selector": "#Clicks", "state": "hidden", "property": "Text", "equals": "9", "timeoutFrames": 600}))
        with self.assertRaises(GameGUIError):
            self.ui.wait_for(lua="gui ~= nil", state="visible")
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {"state": "visible", "lua": "gui ~= nil", "timeoutFrames": 600}))

    def test_time(self):
        self.ui.time.lockstep()
        self.assertEqual(self.last_call(), ("GameGUI.setTimePolicy", {"mode": "lockstep", "step": 1 / 60}))
        self.ui.time.lockstep(0.02)
        self.assertEqual(self.last_call(), ("GameGUI.setTimePolicy", {"mode": "lockstep", "step": 0.02}))
        self.ui.time.step()
        self.assertEqual(self.last_call(), ("GameGUI.step", {"frames": 1}))
        self.ui.time.step(5)
        self.assertEqual(self.last_call(), ("GameGUI.step", {"frames": 5}))
        self.ui.time.real()
        self.assertEqual(self.last_call(), ("GameGUI.setTimePolicy", {"mode": "real"}))

    def test_waits_allow_for_their_frames(self):
        # each reply comes 0.4 s late: past the connection's 0.15 s, within
        # the 1 s that 60 frames add to it (a wait in real time can take
        # timeoutFrames / 60 s), whether the call is typed or raw
        for method in ("GameGUI.waitFor", "GameGUI.step", "GameGUI.describe"):
            self.server.delay[method] = 0.4
        self.ui.timeout = 0.15
        self.ui.wait_for("#Btn", timeout_frames=60)
        self.ui.time.step(60)
        self.ui.send("GameGUI.waitFor", selector="#Btn", timeoutFrames=60)
        self.ui.send("GameGUI.step", frames=60)
        self.assertEqual(self.server.calls[2:], [
            ("GameGUI.waitFor", {"selector": "#Btn", "state": "visible", "timeoutFrames": 60}),
            ("GameGUI.step", {"frames": 60}),
            ("GameGUI.waitFor", {"selector": "#Btn", "timeoutFrames": 60}),
            ("GameGUI.step", {"frames": 60}),
        ])
        # a call with no frames gets the connection's timeout alone
        with self.assertRaises(TimeoutError):
            self.ui.send("GameGUI.describe", nodeId=2)

    def test_expect_to_have_text(self):
        self.ui.expect("#Clicks").to_have_text("x")
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {
            "selector": "#Clicks", "property": "Text", "equals": "x", "timeoutFrames": 600}))

    def test_expectations(self):
        expect = self.ui.expect("#Btn", timeout_frames=3)
        expect.to_have_property("Pos", "1 2")
        self.assertEqual(self.last_call()[1], {"selector": "#Btn", "property": "Pos", "equals": "1 2", "timeoutFrames": 3})
        for check, state in ((expect.to_be_visible, "visible"), (expect.to_be_hidden, "hidden"),
                             (expect.to_be_enabled, "enabled"), (expect.to_be_disabled, "disabled")):
            check()
            self.assertEqual(self.last_call(), ("GameGUI.waitFor", {"selector": "#Btn", "state": state, "timeoutFrames": 3}))

    def test_expect_a_node_waits_on_its_path(self):
        self.server.results["GameGUI.describe"] = {"path": "Root.Btn"}
        self.ui.expect(Node(self.ui, 3)).to_be_enabled()
        self.assertEqual(self.last_call(), ("GameGUI.waitFor", {
            "selector": "path:Root.Btn", "state": "enabled", "timeoutFrames": 600}))

    def test_expect_a_destroyed_node_is_an_assertion(self):
        self.server.errors["GameGUI.describe"] = (-32000, "node 3 no longer exists")
        with self.assertRaises(AssertionError) as caught:
            self.ui.expect(Node(self.ui, 3)).to_be_visible()
        self.assertIn("Node(3) to be visible: node 3 no longer exists", str(caught.exception))
        self.assertNotIn("GameGUI.waitFor", [method for method, _ in self.server.calls])

    def test_expect_failure_is_an_assertion(self):
        detail = 'timed out after 600 frames: Root.Clicks: visible, enabled, Text = "0"'
        self.server.errors["GameGUI.waitFor"] = (-32000, detail)
        with self.assertRaises(AssertionError) as caught:
            self.ui.expect("#Clicks").to_have_text("9")
        self.assertIn(detail, str(caught.exception))

    def test_expect_with_a_bad_selector_is_no_assertion(self):
        self.server.errors["GameGUI.waitFor"] = (-32602, "#(: column 2: expected a name after '#'")
        with self.assertRaises(GameGUIError):
            self.ui.expect("#(").to_be_visible()

    def test_events_before_a_reply(self):
        self.server.events["GameGUI.click"] = [
            {"method": "Runtime.consoleAPICalled", "params": {
                "type": "log", "args": [{"type": "string", "value": "clicked"}], "executionContextId": 1}},
            {"method": "Log.entryAdded", "params": {"entry": {
                "source": "other", "level": "error", "text": "OnClick: test.lua:3: boom"}}},
            {"method": "Log.entryAdded", "params": {"entry": {
                "source": "other", "level": "warning", "text": "careful"}}},
        ]
        self.ui.click("#Btn")
        self.assertEqual([e["method"] for e in list(self.ui.events)[-3:]],
                         ["Runtime.consoleAPICalled", "Log.entryAdded", "Log.entryAdded"])
        self.assertEqual([(m.source, m.level, m.text) for m in self.ui.messages], [
            ("console", "log", "clicked"),
            ("log", "error", "OnClick: test.lua:3: boom"),
            ("log", "warning", "careful"),
        ])
        self.assertEqual([m.text for m in self.ui.errors()], ["OnClick: test.lua:3: boom"])

    def test_a_message_that_is_no_json_object_is_a_connection_error(self):
        for text in ("<html>not json", "[1, 2]"):
            with self.subTest(text=text):
                server = FakeServer().start()
                self.addCleanup(server.stop)
                ui = GameGUI(websocket.connect(server.url, 5), 5, detail=lambda: "\nthe host is still running")
                self.addCleanup(ui.close)
                server.events["GameGUI.click"] = [text]
                with self.assertRaises(ConnectionError) as caught:
                    ui.click("#Ok")
                message = str(caught.exception)
                self.assertIn("GameGUI.click: ", message)
                self.assertIn("no JSON object: %r" % text, message)
                self.assertTrue(message.endswith("\nthe host is still running"), message)

    def test_a_late_reply_is_dropped(self):
        self.server.hold.add("GameGUI.step")
        self.server.results["GameGUI.step"] = {"late": True}
        self.server.results["GameGUI.query"] = {"nodeIds": [9]}
        with self.assertRaises(TimeoutError):
            self.ui.send("GameGUI.step", reply_timeout=0.1, frames=1)
        # the step's reply comes first, then the query's: matched by id
        self.assertEqual(self.ui.find("#X").id, 9)
        # nobody awaits the step's any more: the client keeps nothing of it
        self.assertNotIn("late", repr(vars(self.ui)))

    def test_frames_that_are_no_number_keep_the_flat_timeout(self):
        # send() gives frames / 60 s more than the connection's timeout to a
        # number of frames only: a boolean (True is no 1), a string or a null
        # leaves the reply timeout None, which _request reads as the flat one
        with mock.patch.object(self.ui, "_request", wraps=self.ui._request) as request:
            for frames in (True, False, "60", None, 60):
                for method, name in (("GameGUI.waitFor", "timeoutFrames"), ("GameGUI.step", "frames")):
                    self.ui.send(method, **{name: frames})
        timeouts = [(params, timeout) for (method, params, timeout), _ in request.call_args_list]
        flat = [({name: frames}, None) for frames in (True, False, "60", None) for name in ("timeoutFrames", "frames")]
        self.assertEqual(timeouts, flat + [({"timeoutFrames": 60}, 6.0), ({"frames": 60}, 6.0)])

    def test_a_message_that_is_no_json_object_fails_the_connection(self):
        self.server.events["GameGUI.click"] = ["<html>not json"]
        with self.assertRaises(ConnectionError):
            self.ui.click("#Ok")
        # the socket is dropped: the next call fails at once, sending nothing
        start = time.monotonic()
        with self.assertRaises(ConnectionError) as caught:
            self.ui.send("GameGUI.query", selector="#Ok")
        self.assertLess(time.monotonic() - start, 1)
        self.assertIn("GameGUI.query: ", str(caught.exception))
        self.assertNotIn("GameGUI.query", [method for method, _ in self.server.calls])

    def test_history_is_capped(self):
        self.assertEqual((self.ui.events.maxlen, self.ui.messages.maxlen), (10000, 10000))
        server = FakeServer().start()
        self.addCleanup(server.stop)
        ui = connect(server.url, timeout=5, history=3)
        self.addCleanup(ui.close)
        server.events["GameGUI.click"] = [
            {"method": "Log.entryAdded", "params": {"entry": {"level": "info", "text": str(i)}}} for i in range(5)]
        ui.click("#Ok")
        self.assertEqual([e["params"]["entry"]["text"] for e in ui.events], ["2", "3", "4"])
        self.assertEqual([m.text for m in ui.messages], ["2", "3", "4"])

    def test_screenshot(self):
        data = png.encode(Image(1, 1, b"\x01\x02\x03\x04"))
        self.server.results["GameGUI.screenshot"] = {"data": base64.b64encode(data).decode(), "width": 1, "height": 1}
        self.assertEqual(self.ui.screenshot(), data)
        self.assertEqual(self.last_call(), ("GameGUI.screenshot", {}))
        directory = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, directory)
        path = os.path.join(directory, "shot.png")
        self.ui.screenshot(path, target=Node(self.ui, 5))
        self.assertEqual(self.last_call(), ("GameGUI.screenshot", {"nodeId": 5}))
        with open(path, "rb") as f:
            self.assertEqual(f.read(), data)

    def test_close_twice(self):
        self.ui.close()
        self.ui.close()


class ScreenshotExpectTest(unittest.TestCase):
    def setUp(self):
        self.server = FakeServer().start()
        self.addCleanup(self.server.stop)
        self.root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.root)
        self.ui = connect(self.server.url, timeout=5, references=self.root)
        self.addCleanup(self.ui.close)
        self.reference = os.path.join(self.root, platform_name(), "button.png")
        patcher = mock.patch.dict(os.environ)
        patcher.start()
        self.addCleanup(patcher.stop)
        os.environ.pop("GAMEGUI_UPDATE_REFERENCES", None)
        os.environ.pop("GAMEGUI_REFERENCES", None)

    def serve(self, pixels):
        return self.serve_bytes(png.encode(Image(2, 1, bytes(pixels))))

    def serve_bytes(self, data):
        self.server.results["GameGUI.screenshot"] = {"data": base64.b64encode(data).decode(), "width": 2, "height": 1}
        return data

    def write_reference(self, pixels):
        os.makedirs(os.path.dirname(self.reference), exist_ok=True)
        with open(self.reference, "wb") as f:
            f.write(png.encode(Image(2, 1, bytes(pixels))))

    def read(self, path):
        with open(path, "rb") as f:
            return f.read()

    def test_platform_name(self):
        for system, machine, name in (("Linux", "x86_64", "linux-x64"), ("Darwin", "arm64", "macos-arm64"),
                                      ("Windows", "AMD64", "windows-amd64"), ("Linux", "aarch64", "linux-aarch64")):
            with mock.patch("platform.system", return_value=system), mock.patch("platform.machine", return_value=machine):
                self.assertEqual(platform_name(), name)

    def test_missing_reference_is_written_and_fails(self):
        data = self.serve([1, 2, 3, 255, 4, 5, 6, 255])
        with self.assertRaises(AssertionError) as caught:
            self.ui.expect_screenshot("button.png")
        self.assertIn("new reference written, review it", str(caught.exception))
        self.assertEqual(self.read(self.reference), data)

    def test_same_pixels_pass(self):
        self.write_reference([1, 2, 3, 255, 4, 5, 6, 255])
        self.serve([1, 2, 3, 255, 4, 5, 6, 255])
        self.ui.expect_screenshot("button.png", target=Node(self.ui, 4))
        self.assertEqual(self.last_call(), ("GameGUI.screenshot", {"nodeId": 4}))
        self.assertEqual(sorted(os.listdir(os.path.dirname(self.reference))), ["button.png"])

    def last_call(self):
        return self.server.calls[-1]

    def test_mismatch_writes_actual_and_diff(self):
        self.write_reference([1, 2, 3, 255, 4, 5, 6, 255])
        data = self.serve([1, 2, 3, 255, 4, 9, 6, 255])
        with self.assertRaises(AssertionError) as caught:
            self.ui.expect_screenshot("button.png", tolerance=3)
        self.assertIn("1 pixel", str(caught.exception))
        folder = os.path.dirname(self.reference)
        self.assertEqual(self.read(os.path.join(folder, "button.actual.png")), data)
        diff = png.decode(self.read(os.path.join(folder, "button.diff.png")))
        self.assertEqual(diff.pixel(1, 0), (255, 0, 0, 255))
        self.assertNotEqual(diff.pixel(0, 0), (255, 0, 0, 255))
        # within the tolerance it passes, and the old failure's files go
        self.ui.expect_screenshot("button.png", tolerance=4)
        self.assertEqual(sorted(os.listdir(folder)), ["button.png"])

    def test_size_mismatch_fails(self):
        os.makedirs(os.path.dirname(self.reference))
        with open(self.reference, "wb") as f:
            f.write(png.encode(Image(1, 1, b"\x00\x00\x00\xff")))
        self.serve([1, 2, 3, 255, 4, 5, 6, 255])
        with self.assertRaises(AssertionError) as caught:
            self.ui.expect_screenshot("button.png")
        self.assertIn("2x1", str(caught.exception))

    def test_update_references_overwrites(self):
        self.write_reference([1, 2, 3, 255, 4, 5, 6, 255])
        data = self.serve([9, 9, 9, 255, 9, 9, 9, 255])
        os.environ["GAMEGUI_UPDATE_REFERENCES"] = "1"
        self.ui.expect_screenshot("button.png")
        self.assertEqual(self.read(self.reference), data)

    def test_an_unreadable_reference_differs(self):
        os.makedirs(os.path.dirname(self.reference))
        with open(self.reference, "wb") as f:
            f.write(b"not a png")
        data = self.serve([1, 2, 3, 255, 4, 5, 6, 255])
        with self.assertRaises(AssertionError) as caught:
            self.ui.expect_screenshot("button.png")
        self.assertIn("cannot be read (not a PNG)", str(caught.exception))
        folder = os.path.dirname(self.reference)
        self.assertEqual(self.read(os.path.join(folder, "button.actual.png")), data)
        self.assertEqual(sorted(os.listdir(folder)), ["button.actual.png", "button.png"])
        # update mode writes the screenshot over it, and the failure's file goes
        os.environ["GAMEGUI_UPDATE_REFERENCES"] = "1"
        self.ui.expect_screenshot("button.png")
        self.assertEqual(self.read(self.reference), data)
        self.assertEqual(sorted(os.listdir(folder)), ["button.png"])

    def test_update_references_writes_a_missing_one(self):
        data = self.serve([1, 2, 3, 255, 4, 5, 6, 255])
        os.environ["GAMEGUI_UPDATE_REFERENCES"] = "1"
        self.ui.expect_screenshot("button.png")
        self.assertEqual(self.read(self.reference), data)

    def test_update_references_keeps_matching_pixels(self):
        # other bytes (a new encoder's, say) with the same pixels, then
        # pixels within the tolerance: the reference stays as it was
        self.write_reference([1, 2, 3, 255, 4, 5, 6, 255])
        before = self.read(self.reference)
        os.environ["GAMEGUI_UPDATE_REFERENCES"] = "1"
        self.serve_bytes(with_text_chunk(png.encode(Image(2, 1, bytes([1, 2, 3, 255, 4, 5, 6, 255])))))
        self.ui.expect_screenshot("button.png")
        self.assertEqual(self.read(self.reference), before)
        self.serve([1, 2, 3, 255, 4, 7, 6, 255])
        self.ui.expect_screenshot("button.png", tolerance=2)
        self.assertEqual(self.read(self.reference), before)

    def test_references_root_from_the_environment(self):
        self.ui.close()
        os.environ["GAMEGUI_REFERENCES"] = os.path.join(self.root, "env")
        ui = connect(self.server_url(), timeout=5)
        self.addCleanup(ui.close)
        self.serve([1, 2, 3, 255, 4, 5, 6, 255])
        with self.assertRaises(AssertionError):
            ui.expect_screenshot("a.png")
        self.assertTrue(os.path.exists(os.path.join(self.root, "env", platform_name(), "a.png")))

    def server_url(self):
        self.server = FakeServer().start()
        self.addCleanup(self.server.stop)
        return self.server.url

    def test_default_references_root(self):
        cwd = os.getcwd()
        os.chdir(self.root)
        self.addCleanup(os.chdir, cwd)
        ui = connect(self.server_url(), timeout=5)
        self.addCleanup(ui.close)
        self.serve([1, 2, 3, 255, 4, 5, 6, 255])
        with self.assertRaises(AssertionError):
            ui.expect_screenshot("b.png")
        self.assertTrue(os.path.exists(os.path.join(self.root, "tests", "devtools", "references", platform_name(), "b.png")))


class LaunchTest(unittest.TestCase):
    """launch() against support.py's fake host."""

    def host(self, *args):
        return [sys.executable, support.HERE, "host"] + list(args)

    def test_exit_code(self):
        with launch(self.host()) as app:
            self.assertIsInstance(app.ui, GameGUI)
            app.ui.click("#Ok")
            app.ui.exit(3)
        self.assertEqual(app.returncode, 3)
        self.assertEqual(app.process.returncode, 3)
        self.assertIn('call GameGUI.click {"selector": "#Ok"}', app.output())

    def test_history(self):
        with launch(self.host(), history=2) as app:
            self.assertEqual((app.ui.events.maxlen, app.ui.messages.maxlen), (2, 2))

    def test_leaving_the_block_sends_exit(self):
        with launch(self.host()) as app:
            pass
        self.assertEqual(app.returncode, 0)
        self.assertIn('call GameGUI.exit {"code": 0}', app.output())

    def test_output_keeps_draining(self):
        # 1 MB to each stream after the listening line: more than a pipe holds
        with launch(self.host("--spam", "1000000"), timeout=10) as app:
            app.ui.click("#Ok")
        self.assertEqual(app.returncode, 0)

    def test_death_before_the_listening_line(self):
        argv = [sys.executable, "-c", "import sys; print('no data directory'); sys.exit(4)"]
        with self.assertRaises(RuntimeError) as caught:
            launch(argv)
        self.assertIn("code 4", str(caught.exception))
        self.assertIn("no data directory", str(caught.exception))

    def test_no_listening_line_in_time(self):
        argv = [sys.executable, "-c", "import time; print('starting', flush=True); time.sleep(30)"]
        with self.assertRaises(TimeoutError) as caught:
            launch(argv, timeout=0.5)
        self.assertIn("starting", str(caught.exception))

    def test_death_during_a_call(self):
        with launch(self.host("--die-on", "GameGUI.click")) as app:
            with self.assertRaises(ConnectionError) as caught:
                app.ui.click("#Ok")
            sends = mock.patch.object(app.ui, "send", wraps=app.ui.send)
            send = sends.start()
            self.addCleanup(sends.stop)
        # the host is gone: leaving the block asks it nothing
        send.assert_not_called()
        message = str(caught.exception)
        self.assertIn("code 7", message)
        self.assertIn("dying on GameGUI.click", message)
        self.assertIn("fatal: GameGUI.click", message)
        self.assertEqual(app.returncode, 7)

    @unittest.skipIf(sys.platform == "win32", "needs sh and sleep")
    def test_close_while_another_process_holds_the_pipes(self):
        # sh leaves a child that holds the host's stdout and stderr open after
        # the host exits: close() must not wait for the pipes to end
        script = 'sleep 30 & echo "child $!"; exec "$0" "$1" host'
        with mock.patch.object(launch_module, "EXIT_GRACE", 0.5):
            app = launch(["sh", "-c", script, sys.executable, support.HERE])
            child = next(int(line.split()[1]) for line in app.output() if line.startswith("child "))
            self.addCleanup(kill, child)
            start = time.monotonic()
            app.close()
            elapsed = time.monotonic() - start
        self.assertLess(elapsed, 5)
        self.assertEqual(app.returncode, 0)

    def test_a_host_that_does_not_exit_is_terminated(self):
        with mock.patch.object(launch_module, "EXIT_GRACE", 0.2):
            with launch(self.host("--ignore-exit")) as app:
                pass
        self.assertNotEqual(app.returncode, 0)


def kill(pid):
    try:
        os.kill(pid, signal.SIGKILL)
    except ProcessLookupError:
        pass


def with_text_chunk(data):
    """The PNG with a tEXt chunk before IEND: other bytes, the same pixels."""
    body = b"Comment\x00other bytes"
    chunk = struct.pack(">I", len(body)) + b"tEXt" + body + struct.pack(">I", zlib.crc32(b"tEXt" + body))
    return data[:-12] + chunk + data[-12:]


if __name__ == "__main__":
    unittest.main()
