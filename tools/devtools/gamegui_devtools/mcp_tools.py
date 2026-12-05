"""The MCP server's tools, as plain functions of a GameGUI.

tools/devtools/mcp_server.py hands each of TOOLS to the mcp package as a
tool, with its name and docstring, and its parameters less the first, ui.
Here they take the GameGUI and return text, or PNG bytes for screenshot,
so they run and test where mcp is not installed: this module must not
import it.

A call that fails raises ToolError with the text the agent reads: the
server's message and code for a refused request (GameGUIError), the
detail of a failed assertion, a timeout's message, a refused argument's
(ValueError: text over the 16 MiB a message takes, say), or a lost
connection's, with LOST after it: the server does not reconnect.

    ui = connect("ws://127.0.0.1:9223/0")
    print(snapshot(ui, "path:TestWindow", depth=1))
    click(ui, "path:TestWindow.TestButton")
"""

# no `from __future__ import annotations`: the mcp package reads these
# annotations as types, not strings

import functools
import json

from .client import GameGUI, GameGUIError

INSTRUCTIONS = """\
These tools drive a running gamegui GUI through its DevTools server.
Start with snapshot to see the windows. Targets and selectors are the
automation's selectors: path:Root.Btn (a dotted path), Button (a type),
#Ok (a name), [Text="OK"], :visible, :enabled, A B, A > B, and :nth(n) last;
Button#Ok:enabled joins parts, and a tool acts on the first match. In a
snapshot, Type#name selects a line's window and any other of that type and
name; path: with the names from below the root window down to it, joined
by dots, selects it alone (path:TestWindow.TestButton). Boxes are GUI
units from the screen's top left. In lockstep time (set_time) the GUI
moves only on actions and step, so what you see stays put between calls."""

# what a failed call raises, as the GameGUI's methods raise them
FAILURES = (GameGUIError, AssertionError, TimeoutError, ConnectionError, ValueError)

# a lost connection's ToolError ends with this
LOST = ("\nThe connection to the GUI is lost. Once the GUI runs again, restart this MCP server "
        "(in Claude Code: /mcp) to reach it.")


class ToolError(Exception):
    """A tool call that failed; its text is what the agent reads."""


def _tool(fn):
    """fn, a failure it raises turned into a ToolError."""
    @functools.wraps(fn)
    def tool(*args, **kwargs):
        try:
            return fn(*args, **kwargs)
        except FAILURES as e:
            raise ToolError(str(e) + (LOST if isinstance(e, ConnectionError) else "")) from e
    return tool


@_tool
def snapshot(ui: GameGUI, selector: str = "", depth: int = -1) -> str:
    """The GUI's windows as an indented tree, one line each:
    Type#name "text" [hidden] [disabled] @x,y wxh

    selector picks the subtree's top (the root window for ""); depth is how
    many levels below it to show, -1 for all. #name is left out for a
    window with no name, "text" for one whose class has no Text property.
    The box is in GUI units from the screen's top left."""
    lines = []
    _snapshot_lines(ui.tree(selector, depth), 0, lines)
    return "\n".join(lines)


@_tool
def click(ui: GameGUI, target: str, count: int = 1) -> str:
    """Clicks the middle of the target selector's first match, as a user
    would: it fails, with the reason, when the window is hidden, disabled,
    out of view or covered by another. count 2 is a double click."""
    ui.click(target, count=count)
    return "clicked %s" % target if count == 1 else "clicked %s %d times" % (target, count)


@_tool
def type_text(ui: GameGUI, text: str) -> str:
    """Types text into the window that has the focus (click it first)."""
    ui.type(text)
    return "typed %s" % json.dumps(text, ensure_ascii=False)


@_tool
def press_key(ui: GameGUI, name: str) -> str:
    """Presses and releases one key: a letter, a digit, or RETURN, BACK,
    DELETE, TAB, ESCAPE, SPACE, LEFT, RIGHT, UP, DOWN, HOME, END, PAGEUP,
    PAGEDOWN."""
    ui.key(name)
    return "pressed %s" % name


@_tool
def wait_for(ui: GameGUI, selector: str, state: str = "visible", timeout_frames: int = 600) -> str:
    """Waits until the selector's first match is in the state: attached,
    detached, visible, hidden, enabled, disabled or focused. Fails with the
    state seen last when timeout_frames frames went by first."""
    ui.wait_for(selector, state=state, timeout_frames=timeout_frames)
    return "%s is %s" % (selector, state)


@_tool
def get_property(ui: GameGUI, target: str, name: str) -> str:
    """A property's text (Text, Pos, Size, Visible, ...) of the target
    selector's first match. Booleans read 0 and 1."""
    return ui.get_property(target, name)


@_tool
def set_property(ui: GameGUI, target: str, name: str, value: str) -> str:
    """Sets a property of the target selector's first match from text, as
    a layout file would; returns its text once set."""
    return ui.set_property(target, name, value)


@_tool
def evaluate(ui: GameGUI, lua: str) -> str:
    """Evaluates Luau as the GUI's console does (an expression, else a
    chunk of statements; the gui global is the GUI) and returns its value:
    a number, a quoted string, true, false, nil, or a description: "table
    (3 entries)" for a table, "<Type> <path>" for a window ("Button
    Frame.Button"), and Luau's own text for anything else ("function:
    0x..."). A script error fails the call with its message."""
    value = ui.evaluate(lua)
    if value is None:
        return "nil"
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (int, float)):
        return str(value)
    if isinstance(value, str):
        return json.dumps(value, ensure_ascii=False)
    return value.get("description", value.get("type", ""))


@_tool
def screenshot(ui: GameGUI, target: str = "") -> bytes:
    """The next frame as a PNG image, cut to the box of the target
    selector's first match if given."""
    return ui.screenshot(target=target or None)


@_tool
def set_time(ui: GameGUI, mode: str, step: float = 1 / 60) -> str:
    """The GUI's clock. lockstep: time moves only step seconds for each
    action and each frame the step tool asks, so animations and timers
    wait for you; real: it follows the host's clock again."""
    if mode == "lockstep":
        ui.time.lockstep(step)
        return "lockstep, %g s a step" % step
    if mode == "real":
        ui.time.real()
        return "real time"
    raise ToolError("mode is lockstep or real, not %r" % mode)


@_tool
def step(ui: GameGUI, frames: int = 1) -> str:
    """Runs frames frames of the GUI (steps in lockstep, host frames in
    real time) and returns after them."""
    ui.time.step(frames)
    return "stepped %d frame(s)" % frames


TOOLS = (snapshot, click, type_text, press_key, wait_for, get_property, set_property, evaluate, screenshot,
         set_time, step)


def _snapshot_lines(node: dict, level: int, lines: list) -> None:
    line = node["type"]
    if node.get("name"):
        line += "#" + node["name"]
    if "text" in node:
        line += " " + json.dumps(node["text"], ensure_ascii=False)
    if not node.get("visible", True):
        line += " [hidden]"
    if not node.get("enabled", True):
        line += " [disabled]"
    box = node["box"]
    line += " @%s,%s %sx%s" % (_number(box["x"]), _number(box["y"]), _number(box["width"]), _number(box["height"]))
    lines.append("  " * level + line)
    for child in node.get("children", ()):
        _snapshot_lines(child, level + 1, lines)


def _number(value) -> str:
    # GUI units: 30 for 30.0, 20.5 as it is
    return "%d" % value if value == int(value) else "%g" % value
