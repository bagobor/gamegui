"""Starts a host that serves DevTools and connects to it.

    with launch(["build/dbg/guitest", "--headless", "--renderer", "software",
                 "--devtools", "0"]) as app:
        app.ui.click("path:TestWindow.TestButton")
    print(app.returncode)

The host's stdout and stderr are read to the end on threads, so it never
blocks on a full pipe; the last lines are kept for error messages. Each
thread closes its pipe when the pipe ends, which can be after the host
exited: a process the host started (sh -c, xvfb-run) may hold it open.
"""

from __future__ import annotations

import collections
import queue
import re
import subprocess
import threading
import time

from . import websocket
from .client import DEFAULT_TIMEOUT, HISTORY, GameGUI

LISTENING = re.compile(r"DevTools listening on (ws://\S+)")
# how long a host has to exit after GameGUI.exit, and then after terminate()
EXIT_GRACE = 5.0
_KEPT_LINES = 50


class App:
    """A launched host: process is its Popen, ui its GameGUI connection.
    Leaving the with block (or close()) asks it to exit."""

    def __init__(self, argv: list[str], env: dict | None):
        self.argv = argv
        self.ui: GameGUI | None = None
        self.url: str | None = None
        self._lines: collections.deque[str] = collections.deque(maxlen=_KEPT_LINES)
        self._lock = threading.Lock()
        self._listening: queue.Queue[str | None] = queue.Queue()
        self._closed = False
        self.process = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                        stderr=subprocess.PIPE, env=env, encoding="utf-8", errors="replace")
        self._readers = [
            threading.Thread(target=self._drain, args=(self.process.stdout, True), daemon=True),
            threading.Thread(target=self._drain, args=(self.process.stderr, False), daemon=True),
        ]
        for reader in self._readers:
            reader.start()

    @property
    def returncode(self) -> int | None:
        """The host's exit code once it exited (negative: killed by that signal)."""
        return self.process.poll()

    def output(self) -> list[str]:
        """The last lines the host wrote, stdout and stderr together."""
        with self._lock:
            return list(self._lines)

    def __enter__(self) -> App:
        return self

    def __exit__(self, *exc) -> None:
        self.close()

    def close(self) -> None:
        """Sends GameGUI.exit unless the host exited or was asked to, waits
        EXIT_GRACE seconds, then terminates it, then kills it. A host never
        connected to is terminated at once. Then it waits EXIT_GRACE seconds
        at most for the host's output to end; a pipe still held open by a
        process the host started is left to its reader thread."""
        if self._closed:
            return
        self._closed = True
        if self.ui is None:
            # never connected: there is no one to ask
            self.process.terminate()
        else:
            if self.process.poll() is None and not self.ui.exit_requested:
                try:
                    self.ui.send("GameGUI.exit", reply_timeout=EXIT_GRACE, code=0)
                except Exception:
                    pass   # it may be gone already: the waits below tell
            self.ui.close()
        try:
            self.process.wait(EXIT_GRACE)
        except subprocess.TimeoutExpired:
            self.process.terminate()
            try:
                self.process.wait(EXIT_GRACE)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        # closing a pipe here while its reader still reads would block
        # until the reader's read returns: the readers close their own
        deadline = time.monotonic() + EXIT_GRACE
        for reader in self._readers:
            reader.join(max(0.0, deadline - time.monotonic()))

    def _drain(self, stream, stdout: bool) -> None:
        listening = stdout
        try:
            for line in stream:
                line = line.rstrip("\r\n")
                with self._lock:
                    self._lines.append(line)
                if listening:
                    match = LISTENING.search(line)
                    if match:
                        self._listening.put(match.group(1))
                        listening = False
        finally:
            stream.close()
            if listening:
                self._listening.put(None)

    def _wait_for_url(self, timeout: float) -> str:
        try:
            url = self._listening.get(timeout=timeout)
        except queue.Empty:
            raise TimeoutError("%s printed no 'DevTools listening on' line in %g s%s"
                               % (self.argv[0], timeout, self._last_output())) from None
        if url is None:
            raise RuntimeError("%s ended its output before a 'DevTools listening on' line%s"
                               % (self.argv[0], self.detail()))
        return url

    def detail(self) -> str:
        """The host's state and last output, for an error message."""
        try:
            # a lost connection most often means the host died: let it finish
            self.process.wait(1)
        except subprocess.TimeoutExpired:
            pass
        code = self.process.poll()
        if code is not None:
            for reader in self._readers:
                reader.join(1)
        state = "is still running" if code is None else "exited with code %d" % code
        return "\n%s %s%s" % (self.argv[0], state, self._last_output())

    def _last_output(self) -> str:
        lines = self.output()
        if not lines:
            return "; it wrote nothing"
        return "; its last output:\n" + "\n".join("  " + line for line in lines)


def launch(argv: list[str], timeout: float = DEFAULT_TIMEOUT, env: dict | None = None,
           references: str | None = None, history: int = HISTORY) -> App:
    """Starts argv (a host started with --devtools), reads its stdout up to
    the listening line and connects. timeout bounds that wait, the
    connection and each reply; env is the host's environment (this one's by
    default); references is the root of the screenshot references; history
    is how many events and messages the GameGUI keeps."""
    app = App(list(argv), env)
    try:
        app.url = app._wait_for_url(timeout)
        app.ui = GameGUI(websocket.connect(app.url, timeout), timeout, references, detail=app.detail,
                         history=history)
    except BaseException:
        app.close()
        raise
    return app
