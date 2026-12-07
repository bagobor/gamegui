#!/usr/bin/env python3
"""Checks that the MCP server reaches a gamegui host.

    python3 tools/devtools/mcp_check.py --url ws://127.0.0.1:9223/0
    python3 tools/devtools/mcp_check.py --launch -- build/guitest --headless --renderer software --devtools 0

It starts mcp_server.py with the arguments it was given, speaks MCP to it
over stdin and stdout as an agent would, and makes calls that change
nothing: it lists the tools, takes a snapshot, evaluates Luau and takes a
screenshot. It prints a line for each step and exits with 0 when all of
them worked, 1 otherwise. Run it with the Python you give `claude mcp
add`: this script needs only the standard library, and the server it
starts needs the mcp package.
"""

import base64
import json
import os
import queue
import subprocess
import sys
import threading
import time

from gamegui_devtools import mcp_tools

SERVER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mcp_server.py")
# Longer than the server's own limits: with --launch it may take 30 s for
# the host's listening line and 30 s more to connect.
TIMEOUT = 70.0
# What the server may take to end once its stdin closes (it asks a launched
# host to exit, then terminates it), and once it is terminated.
SHUTDOWN_WAIT = 30.0
TERMINATE_WAIT = 15.0
PROTOCOL = "2025-06-18"


class CheckFailed(Exception):
    """What went wrong; its text is what the user reads."""


class Session:
    """An MCP client over the stdin and stdout of a server it starts. The
    server's stderr is this process's, so its own messages show."""

    def __init__(self, command: list, timeout: float):
        self.timeout = timeout
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        encoding="utf-8", errors="replace")
        self._lines = queue.Queue()
        self._sent = 0
        # a thread reads, so that a server that says nothing can time out
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self) -> None:
        for line in self.process.stdout:
            self._lines.put(line)
        self._lines.put(None)

    def send(self, message: dict) -> None:
        try:
            self.process.stdin.write(json.dumps(message) + "\n")
            self.process.stdin.flush()
        except OSError:
            raise CheckFailed("the server exited") from None

    def request(self, method: str, params: dict) -> dict:
        self._sent += 1
        self.send({"jsonrpc": "2.0", "id": self._sent, "method": method, "params": params})
        deadline = time.monotonic() + self.timeout
        while True:
            try:
                line = self._lines.get(timeout=max(0.0, deadline - time.monotonic()))
            except queue.Empty:
                raise CheckFailed("no reply to %s in %g s" % (method, self.timeout)) from None
            if line is None:
                raise CheckFailed("the server exited")
            try:
                reply = json.loads(line)
            except ValueError:
                reply = None
            if not isinstance(reply, dict):
                raise CheckFailed("the server wrote a line that is no JSON object: %.200r" % line)
            # the server's own requests and notifications carry a method
            if reply.get("id") != self._sent or "method" in reply:
                continue
            if "error" in reply:
                raise CheckFailed("%s: %s" % (method, reply["error"].get("message")))
            if not isinstance(reply.get("result"), dict):
                raise CheckFailed("%s: a reply with no result: %.200r" % (method, line))
            return reply["result"]

    def call(self, tool: str, **arguments) -> list:
        """The tool's content blocks."""
        result = self.request("tools/call", {"name": tool, "arguments": arguments})
        content = result.get("content", [])
        if result.get("isError"):
            raise CheckFailed("%s: %s" % (tool, text_of(content)))
        return content

    def close(self) -> None:
        """Ends the server by closing its stdin, which also stops a host it
        launched."""
        try:
            self.process.stdin.close()
        except OSError:
            pass
        try:
            self.process.wait(SHUTDOWN_WAIT)
        except subprocess.TimeoutExpired:
            self.process.terminate()
            try:
                self.process.wait(TERMINATE_WAIT)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        self.process.stdout.close()


def text_of(content: list) -> str:
    return "\n".join(block.get("text", "") for block in content if block.get("type") == "text")


def check(session: Session) -> None:
    info = session.request("initialize", {"protocolVersion": PROTOCOL, "capabilities": {},
                                          "clientInfo": {"name": "mcp_check", "version": "1"}})
    session.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
    print("server: %s" % info.get("serverInfo", {}).get("name"))

    names = [tool["name"] for tool in session.request("tools/list", {})["tools"]]
    missing = [tool.__name__ for tool in mcp_tools.TOOLS if tool.__name__ not in names]
    if missing:
        raise CheckFailed("tools/list lacks %s" % ", ".join(missing))
    print("tools: %s" % ", ".join(names))

    windows = text_of(session.call("snapshot", depth=1)).splitlines()
    if not windows:
        raise CheckFailed("snapshot: no windows")
    print("snapshot: %d line(s), the first: %s" % (len(windows), windows[0]))

    value = text_of(session.call("evaluate", lua="6 * 7"))
    if value not in ("42", "42.0"):
        raise CheckFailed("evaluate: 6 * 7 gave %s" % value)
    print("evaluate: 6 * 7 = 42")

    try:
        content = session.call("screenshot")
    except CheckFailed as e:
        if "cannot capture frames" not in str(e):
            raise
        print("screenshot: skipped, this host cannot capture frames")
        return
    png = b"".join(base64.b64decode(block["data"]) for block in content if block.get("type") == "image")
    if not png.startswith(b"\x89PNG\r\n\x1a\n"):
        raise CheckFailed("screenshot: no PNG image came back")
    print("screenshot: a PNG of %d bytes" % len(png))


def main(args: list, server: tuple = (sys.executable, SERVER), timeout: float = TIMEOUT) -> int:
    if not args or args[0] in ("-h", "--help"):
        print(__doc__)
        return 0 if args else 2
    session = Session(list(server) + args, timeout)
    try:
        check(session)
    except CheckFailed as e:
        print("FAILED: %s" % e)
        return 1
    finally:
        session.close()
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
