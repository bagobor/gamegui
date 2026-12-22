"""Run the web input bridge and compiled playground in headless Chrome.

Run from the repository root after building the playground:
    python3 web/tests/browser_input.py build/web
Set CHROME to select a particular Chrome or Chromium executable.
"""
import functools
import http.server
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/devtools"))
from gamegui_devtools import connect  # noqa: E402


class BrowserInput(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        scratch = tempfile.TemporaryDirectory()
        cls.addClassCleanup(scratch.cleanup)
        profile = Path(scratch.name) / "profile"
        site = Path(scratch.name) / "site"
        site.mkdir()
        for name in ("playground.js", "playground.wasm", "playground.data"):
            shutil.copyfile(engine / name, site / name)
        for name in ("gamegui-view.js", "gamegui-worker.js"):
            shutil.copyfile(ROOT / "web/assets" / name, site / name)
        (site / "index.html").write_text('<!doctype html><canvas tabindex="0" width="400" height="200"></canvas>')

        handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(site))
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        cls.addClassCleanup(server.server_close)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        cls.addClassCleanup(server.shutdown)
        cls.url = f"http://127.0.0.1:{server.server_port}/"
        chrome = os.environ.get("CHROME") or shutil.which("google-chrome") or shutil.which("chromium")
        if not chrome and sys.platform == "darwin":
            chrome = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
        if not chrome:
            raise RuntimeError("Set CHROME to the browser executable")
        proc = subprocess.Popen([chrome, "--headless", "--no-first-run", "--no-default-browser-check",
                                 "--remote-debugging-port=0", f"--user-data-dir={profile}", "about:blank"])
        cls.addClassCleanup(proc.wait, 10)
        cls.addClassCleanup(proc.terminate)
        port_file = profile / "DevToolsActivePort"
        deadline = time.monotonic() + 20
        while proc.poll() is None and time.monotonic() < deadline:
            port = port_file.read_text().partition("\n")[0] if port_file.exists() else ""
            if port.isdecimal():
                try:
                    with urllib.request.urlopen(f"http://127.0.0.1:{port}/json/list", timeout=5) as response:
                        page = next((p for p in json.load(response) if p["url"] == "about:blank"), None)
                except OSError:
                    page = None
                if page:
                    cls.browser = connect(page["webSocketDebuggerUrl"], timeout=20)
                    cls.addClassCleanup(cls.browser.close)
                    return
            time.sleep(0.05)
        raise RuntimeError("Chrome did not open the input fixture")

    def js(self, expression):
        reply = self.browser.send("Runtime.evaluate", expression=expression, awaitPromise=True, returnByValue=True)
        if "exceptionDetails" in reply:
            self.fail(reply["exceptionDetails"])
        return reply["result"].get("value")

    def setUp(self):
        # A fresh worker and document keep focus and selection independent.
        url = self.url + "?" + self._testMethodName
        self.browser.send("Page.navigate", url=url)
        deadline = time.monotonic() + 15
        while self.js("document.readyState === 'complete' && location.href") != url:
            if time.monotonic() >= deadline:
                self.fail("Chrome did not finish loading the test page")
            time.sleep(0.05)
        self.js("""(async () => {
            const { GameGuiView } = await import('/gamegui-view.js');
            const canvas = document.querySelector('canvas');
            window.messages = [];
            window.view = await GameGuiView.create(canvas, {
                engine: '/', onLog: (_, text) => messages.push(text),
            });
            view.setFile('test.xml', `<root><Children>
                <Editbox name="Password" file="base/editbox.xml">
                    <Properties><Area>10 10 300 30</Area><Password>true</Password><Text>abc</Text></Properties>
                    <Events><On_Char>print("edited:" .. this.text)</On_Char></Events>
                </Editbox>
                <Editbox name="Text" file="base/editbox.xml">
                    <Properties><Area>10 60 300 30</Area><Text>a👍🏻b</Text></Properties>
                </Editbox>
            </Children></root>`);
            const result = await view.load('test.xml');
            if (!result.ok || result.errors) throw Error(JSON.stringify(result));
            await view.nextFrame();
            await view.nextFrame();
        })()""")
        self.addCleanup(self.js, "view.worker.terminate(); view.stopped = true")

    def state(self):
        # The worker posts the updated text immediately after the frame.
        return self.js("view.nextFrame().then(() => view.nextFrame()).then(() => view.textState)")

    def tap(self, y):
        self.browser.send("Emulation.setTouchEmulationEnabled", enabled=True)
        self.browser.send("Input.dispatchTouchEvent", type="touchStart", touchPoints=[{"x": 40, "y": y}])
        self.browser.send("Input.dispatchTouchEvent", type="touchEnd", touchPoints=[])
        self.assertTrue(self.state()["wants"])
        self.assertTrue(self.js("document.activeElement === view.field"))

    def test_password_backspace(self):
        self.tap(30)
        self.assertEqual(self.js("view.field.value"), "***")
        self.js("view.field.setSelectionRange(2, 2)")
        self.state()
        for kind in ("rawKeyDown", "keyUp"):
            self.browser.send("Input.dispatchKeyEvent", type=kind, key="Backspace", code="Backspace", windowsVirtualKeyCode=8)
        state = self.state()
        self.assertEqual((state["text"], state["caret"]), ("**", 1))
        self.assertIn("edited:ac", self.js("messages"))

    def test_emoji_replacement(self):
        self.tap(80)
        self.js("view.field.setSelectionRange(1, 5)")
        self.state()
        self.browser.send("Input.insertText", text="👍🏿")
        state = self.state()
        self.assertEqual((state["text"], state["caret"]), ("a👍🏿b", 5))

    def test_cancel_composition(self):
        self.browser.send("Emulation.setTouchEmulationEnabled", enabled=False)
        for kind in ("mousePressed", "mouseReleased"):
            self.browser.send("Input.dispatchMouseEvent", type=kind, x=40, y=80, button="left", clickCount=1)
        self.state()
        self.assertTrue(self.js("document.activeElement === view.keys"))
        self.js("view.send({op:'textSelect', anchor:1, caret:5, seq:++view.fieldSent})")
        selected = self.state()
        self.assertEqual((selected["start"], selected["end"]), (1, 5))
        self.browser.send("Input.imeSetComposition", text="n", selectionStart=1, selectionEnd=1)
        self.assertEqual(self.state()["text"], "a👍🏻b")
        self.assertTrue(self.js("view.keysComposing"))
        self.browser.send("Input.imeSetComposition", text="", selectionStart=0, selectionEnd=0)
        state = self.state()
        self.assertFalse(self.js("view.keysComposing"))
        self.assertEqual((state["text"], state["start"], state["end"]), ("a👍🏻b", 1, 5))
        self.browser.send("Input.insertText", text="文")
        self.assertEqual(self.state()["text"], "a文b")


if __name__ == "__main__":
    engine = Path(sys.argv.pop(1))
    unittest.main(verbosity=2)
