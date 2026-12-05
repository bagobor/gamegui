"""Test support: puts gamegui_devtools on the path, and a fake DevTools server.

`python3 -m unittest discover -s tools/devtools/tests` imports the test
modules with this directory on sys.path; each imports this module first.

Run as a script, this module is a fake host for launch():

    python3 support.py host [--die-on METHOD] [--spam BYTES] [--ignore-exit]

It prints the listening line, serves one connection, prints each method it
gets as `call <method> <params>`, and once the connection closes exits with
the code the last GameGUI.exit asked.
"""

import base64
import hashlib
import json
import os
import socket
import sys
import threading
import time

sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), os.pardir)))

from gamegui_devtools import websocket  # noqa: E402

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
HERE = os.path.abspath(__file__)


def accept_key(key):
    return base64.b64encode(hashlib.sha1((key + GUID).encode("ascii")).digest()).decode("ascii")


class FakeServer:
    """A DevTools server on 127.0.0.1:0 for one connection.

    calls      (method, params) for each request, in order
    results    method -> result (default {})
    errors     method -> (code, message)
    events     method -> events ({"method", "params"}, or a str sent as it
               is) sent before its reply
    delay      method -> seconds the server waits before its reply
    hold       methods whose reply waits until the next request comes
    headers    the upgrade request's headers, names in lower case
    """

    def __init__(self, status=101, body=""):
        self.status = status
        self.body = body
        self.calls = []
        self.results = {}
        self.errors = {}
        self.events = {}
        self.delay = {}
        self.hold = set()
        self.headers = {}
        self.on_call = None
        self.exit_code = None
        self._held = []
        self._listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._listener.bind(("127.0.0.1", 0))
        self._listener.listen(1)
        self._listener.settimeout(0.05)
        self.port = self._listener.getsockname()[1]
        self.url = "ws://127.0.0.1:%d/0" % self.port
        self._stop = threading.Event()
        self._thread = None

    def start(self):
        self._thread = threading.Thread(target=self.serve, daemon=True)
        self._thread.start()
        return self

    def stop(self):
        self._stop.set()
        if self._thread is not None:
            self._thread.join(5)
        self._listener.close()

    def serve(self):
        """Serves one connection until it closes or the server stops."""
        conn = None
        while conn is None and not self._stop.is_set():
            try:
                conn, _ = self._listener.accept()
            except socket.timeout:
                pass
        if conn is None:
            return
        with conn:
            conn.settimeout(0.05)
            self._serve(conn)

    def _serve(self, conn):
        buf = bytearray()
        while b"\r\n\r\n" not in buf:
            if not self._read(conn, buf):
                return
        head, _, rest = bytes(buf).partition(b"\r\n\r\n")
        lines = head.decode("ascii").split("\r\n")
        for line in lines[1:]:
            name, _, value = line.partition(":")
            self.headers[name.strip().lower()] = value.strip()
        if self.status != 101:
            body = self.body.encode("utf-8")
            conn.sendall(b"HTTP/1.1 %d Refused\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s"
                         % (self.status, len(body), body))
            return
        conn.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                      "Connection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n"
                      % accept_key(self.headers["sec-websocket-key"])).encode("ascii"))
        buf = bytearray(rest)
        while True:
            frame = websocket.decode_frame(buf)
            if frame is None:
                if not self._read(conn, buf):
                    return
                continue
            fin, opcode, payload, size = frame
            del buf[:size]
            if opcode == websocket.CLOSE:
                try:
                    conn.sendall(websocket.encode_frame(websocket.CLOSE, payload[:2]))
                except OSError:
                    pass   # a client that failed the connection dropped its socket
                return
            if opcode == websocket.TEXT:
                self._request(conn, json.loads(payload.decode("utf-8")))

    def _read(self, conn, buf):
        while not self._stop.is_set():
            try:
                data = conn.recv(65536)
            except socket.timeout:
                continue
            except OSError:
                return False
            if not data:
                return False
            buf += data
            return True
        return False

    def _request(self, conn, message):
        method = message["method"]
        params = message.get("params", {})
        self.calls.append((method, params))
        if self.on_call is not None:
            self.on_call(method, params)
        for held in self._held:
            self._send(conn, held)
        self._held = []
        for event in self.events.get(method, ()):
            self._send(conn, event)
        if method in self.errors:
            code, text = self.errors[method]
            reply = {"id": message["id"], "error": {"code": code, "message": text}}
        else:
            reply = {"id": message["id"], "result": self.results.get(method, {})}
        if method in self.hold:
            self._held.append(reply)
            return
        if method in self.delay:
            time.sleep(self.delay[method])
        self._send(conn, reply)
        if method == "GameGUI.exit":
            # as in guitest, a later exit's code replaces an earlier one's
            self.exit_code = params.get("code", 0)

    def _send(self, conn, message):
        text = message if isinstance(message, str) else json.dumps(message)
        conn.sendall(websocket.encode_frame(websocket.TEXT, text.encode("utf-8")))


def host(args):
    """A fake host for launch(): see the module's docstring."""
    server = FakeServer()
    die_on = args[args.index("--die-on") + 1] if "--die-on" in args else None
    spam = int(args[args.index("--spam") + 1]) if "--spam" in args else 0
    ignore_exit = "--ignore-exit" in args

    def on_call(method, params):
        print("call %s %s" % (method, json.dumps(params, sort_keys=True)), flush=True)
        if method == die_on:
            print("dying on %s" % method, flush=True)
            sys.stderr.write("fatal: %s\n" % method)
            sys.stderr.flush()
            os._exit(7)

    server.on_call = on_call
    print("DevTools listening on %s" % server.url, flush=True)
    if spam:
        # more than a pipe holds, to both streams: a client that stops
        # reading after the listening line blocks this host here
        line = "x" * 99 + "\n"
        for _ in range(spam // 100):
            sys.stdout.write(line)
            sys.stderr.write(line)
        sys.stdout.flush()
        sys.stderr.flush()
    server.serve()
    server.stop()
    if ignore_exit:
        threading.Event().wait()
    return server.exit_code or 0


if __name__ == "__main__":
    if sys.argv[1:2] == ["host"]:
        sys.exit(host(sys.argv[2:]))
    sys.exit("usage: support.py host [--die-on METHOD] [--spam BYTES] [--ignore-exit]")
