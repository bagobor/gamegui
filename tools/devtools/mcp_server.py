#!/usr/bin/env python3
"""An MCP server over gamegui's DevTools: an agent such as Claude Code
inspects and drives a running GUI with the calls a test makes.

    python3 tools/devtools/mcp_server.py --url ws://127.0.0.1:9223/0
    python3 tools/devtools/mcp_server.py --launch -- build/dbg/guitest --headless --renderer software --devtools 0

--url connects to a host that runs (guitest --devtools 9223 prints its
address). --launch starts the command after -- with launch(), in the
current directory, and asks it to exit when the server exits (stdin closed,
or SIGTERM). On SIGTERM the server waits CLOSE_WAIT seconds at most for a
call in flight; past that it closes the connection anyway, or with
--launch terminates the host, and then exits. The tools are
gamegui_devtools/mcp_tools.py's: snapshot,
click, type_text, press_key, wait_for, get_property, set_property,
evaluate, screenshot (a PNG image), set_time and step. A call that fails
comes back as a tool error with the server's message. The server does not
reconnect: once the host is gone, each call's error says to restart the
server.

To add it to Claude Code, give absolute paths, since Claude Code starts
the server in the session's directory:

    claude mcp add gamegui -- <python with mcp> <repo>/tools/devtools/mcp_server.py --url ws://127.0.0.1:9223/0

<python with mcp> is a python3 that has the mcp package, and <repo> is
this repository's root. With --launch the command runs in the session's
directory too, and guitest finds bin/data only from the repository root.

It needs the mcp package (pip install mcp; 1.x, where the server class is
FastMCP, or 2.x, where it is MCPServer), and with it Python 3.10 or later;
the rest of gamegui_devtools needs Python 3.9 and the standard library.
MCP runs on stdin and stdout, so nothing else goes to stdout: this
server's own messages go to stderr, and launch() reads the host's output.
"""

import argparse
import functools
import inspect
import os
import signal
import subprocess
import sys
import threading

from gamegui_devtools import GameGUIError, connect, launch, mcp_tools
from gamegui_devtools.launch import EXIT_GRACE

try:
    from mcp.server.mcpserver import Image, MCPServer
    from mcp.server.mcpserver.exceptions import ToolError
except ModuleNotFoundError as e:
    if e.name == "mcp":
        sys.exit("mcp_server.py needs the mcp package (pip install mcp), on Python 3.10 or later")
    # mcp 1.x
    from mcp.server.fastmcp import FastMCP as MCPServer, Image
    from mcp.server.fastmcp.exceptions import ToolError

# how long a SIGTERM waits for a call in flight before it closes anyway
CLOSE_WAIT = 5.0


def main(args: list) -> None:
    options, command = parse(args)
    # mcp 2 runs each call on a worker thread: one at a time on the
    # connection, and close() too, since SIGTERM can come during a call
    lock = threading.Lock()
    # a SIGTERM while launch() waits for the host: launch() stops it
    signal.signal(signal.SIGTERM, lambda signum, frame: sys.exit(0))
    try:
        if options.launch:
            app = launch(command)
            # with a call holding the connection, end the host without it
            ui, close, force = app.ui, app.close, functools.partial(terminate, app.process)
            print("mcp_server.py: launched %s, DevTools at %s" % (command[0], app.url), file=sys.stderr)
        else:
            ui = connect(options.url)
            close = force = ui.close
    except (OSError, RuntimeError, ValueError, GameGUIError) as e:
        sys.exit("mcp_server.py: %s%s" % ("" if options.launch else options.url + ": ", e))
    signal.signal(signal.SIGTERM, lambda signum, frame: stop(lock, close, force))
    try:
        server = MCPServer("gamegui", instructions=mcp_tools.INSTRUCTIONS)
        for tool in mcp_tools.TOOLS:
            server.add_tool(bind(tool, ui, lock), name=tool.__name__, description=inspect.getdoc(tool))
        server.run("stdio")
    finally:
        shut(lock, close, force)


def shut(lock, close, force, wait: float = CLOSE_WAIT) -> None:
    """close() under lock once no call holds it; force() instead when a
    call still holds it after wait seconds. A call waits for its reply up
    to the client's timeout (30 s), and a wait for its frames on top."""
    if lock.acquire(timeout=wait):
        try:
            close()
        finally:
            lock.release()
    else:
        force()


def stop(lock, close, force) -> None:
    """SIGTERM once connected: shut(), then exit at once. A SystemExit
    would not end the server: the mcp package's shutdown waits for stdin
    to close and for the call in flight to return."""
    try:
        shut(lock, close, force)
    finally:
        sys.stderr.flush()
        os._exit(0)


def terminate(process: subprocess.Popen, grace: float = EXIT_GRACE) -> None:
    """Ends a launched host without its connection, which a call holds:
    SIGTERM, then SIGKILL after grace seconds."""
    process.terminate()
    try:
        process.wait(grace)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


def parse(args: list):
    """The options, and the command after -- (None without one)."""
    command = None
    if "--" in args:
        command = args[args.index("--") + 1:]
        args = args[:args.index("--")]
    parser = argparse.ArgumentParser(
        prog="mcp_server.py", usage="%(prog)s (--url ws://127.0.0.1:PORT/0 | --launch -- COMMAND...)",
        description="An MCP server (stdio) that drives a gamegui host through its DevTools server.")
    how = parser.add_mutually_exclusive_group(required=True)
    how.add_argument("--url", help="the DevTools address of a host that runs")
    how.add_argument("--launch", action="store_true",
                     help="start the command after -- (a host with --devtools 0) and stop it on exit")
    options = parser.parse_args(args)
    if options.launch and not command:
        parser.error("--launch takes the host's command after --")
    if not options.launch and command is not None:
        parser.error("a command after -- goes with --launch")
    return options, command


def bind(tool, ui, lock):
    """tool as the mcp package takes it: without its ui parameter or a
    return annotation (the result is text or an image, not structured),
    raising mcp's ToolError, and PNG bytes made an Image."""
    def call(**kwargs):
        with lock:
            try:
                result = tool(ui, **kwargs)
            except mcp_tools.ToolError as e:
                raise ToolError(str(e)) from None
        return Image(data=result, format="png") if isinstance(result, bytes) else result

    signature = inspect.signature(tool)
    call.__signature__ = signature.replace(parameters=list(signature.parameters.values())[1:],
                                           return_annotation=inspect.Signature.empty)
    call.__name__ = tool.__name__
    return call


if __name__ == "__main__":
    main(sys.argv[1:])
