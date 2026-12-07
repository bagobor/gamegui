"""mcp_check.py against a stand-in server, so that it needs no mcp package."""

import contextlib
import io
import os
import sys
import unittest

# as in test_mcp_tools.py: this folder is not on sys.path when the file is
# imported by its dotted path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import support  # noqa: E402, F401  (puts gamegui_devtools on the path)

import mcp_check  # noqa: E402

# Speaks enough MCP over stdin and stdout. Its first argument picks what
# goes wrong.
FAKE_SERVER = r"""
import base64, json, sys
mode = sys.argv[1]
if mode == "exits":
    sys.exit(1)
def reply(message, result):
    print(json.dumps({"jsonrpc": "2.0", "id": message["id"], "result": result}), flush=True)
def text(value, error=False):
    return {"content": [{"type": "text", "text": value}], "isError": error}
for line in sys.stdin:
    message = json.loads(line)
    method = message["method"]
    if mode == "silent":
        continue
    if mode == "noise":
        print("a banner on stdout", flush=True)
    if method == "initialize":
        print(json.dumps({"jsonrpc": "2.0", "method": "notifications/message", "params": {}}), flush=True)
        reply(message, {"serverInfo": {"name": "gamegui"}})
    elif method == "tools/list":
        reply(message, {"tools": [{"name": n} for n in TOOLS if not (mode == "lacks" and n == "step")]})
    elif method == "tools/call":
        name = message["params"]["name"]
        if name == "snapshot":
            reply(message, text("Window#root @0,0 800x600\n  Button#Ok @1,1 10x10"))
        elif name == "evaluate":
            reply(message, text("a script error", True) if mode == "error" else text("42"))
        elif mode == "no-capture":
            reply(message, text("this host cannot capture frames", True))
        else:
            data = base64.b64encode(b"\x89PNG\r\n\x1a\nrest").decode()
            reply(message, {"content": [{"type": "image", "data": data, "mimeType": "image/png"}]})
"""

# the stand-in lists the real tools' names
NAMES = "TOOLS = %r\n" % [tool.__name__ for tool in mcp_check.mcp_tools.TOOLS]


def run(mode, timeout=20.0):
    """mcp_check's exit code and what it printed, with the stand-in."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        code = mcp_check.main([mode], server=(sys.executable, "-c", NAMES + FAKE_SERVER), timeout=timeout)
    return code, out.getvalue()


class McpCheckTest(unittest.TestCase):
    def test_all_steps_pass(self):
        code, out = run("good")
        self.assertEqual(code, 0, out)
        self.assertIn("snapshot: 2 line(s), the first: Window#root @0,0 800x600", out)
        self.assertIn("evaluate: 6 * 7 = 42", out)
        self.assertIn("screenshot: a PNG of 12 bytes", out)
        self.assertTrue(out.endswith("OK\n"), out)

    def test_a_tool_error_fails(self):
        code, out = run("error")
        self.assertEqual(code, 1, out)
        self.assertIn("FAILED: evaluate: a script error", out)

    def test_a_missing_tool_fails(self):
        code, out = run("lacks")
        self.assertEqual(code, 1, out)
        self.assertIn("FAILED: tools/list lacks step", out)

    def test_a_host_without_frame_capture_passes(self):
        code, out = run("no-capture")
        self.assertEqual(code, 0, out)
        self.assertIn("screenshot: skipped", out)

    def test_a_line_that_is_no_json_fails(self):
        code, out = run("noise")
        self.assertEqual(code, 1, out)
        self.assertIn("FAILED: the server wrote a line that is no JSON object", out)
        self.assertIn("a banner on stdout", out)

    def test_a_server_that_exits_fails(self):
        code, out = run("exits")
        self.assertEqual(code, 1, out)
        self.assertIn("FAILED: the server exited", out)

    def test_a_server_that_says_nothing_times_out(self):
        code, out = run("silent", timeout=0.5)
        self.assertEqual(code, 1, out)
        self.assertIn("FAILED: no reply to initialize", out)


if __name__ == "__main__":
    unittest.main()
