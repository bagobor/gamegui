"""A WebSocket client (RFC 6455) on the standard library.

Enough for gamegui's DevTools server: ws:// URLs only, no extensions, text
messages out, and in: fragments put back together, pings answered, a close
frame echoed, a frame or message over MAX_INBOUND (64 MiB) refused with
ProtocolError. A ProtocolError fails the connection: the client sends a
close frame and drops the socket, so later calls raise ConnectionClosed at
once. The handshake sends Host as the URL names it
(`127.0.0.1:<port>` for the address the server prints) and no Origin.

    ws = connect("ws://127.0.0.1:9223/0", timeout=30)
    ws.send('{"id":1,"method":"GameGUI.query","params":{"selector":"Button"}}')
    reply = ws.recv(timeout=30)
    ws.close()
"""

from __future__ import annotations

import base64
import hashlib
import os
import socket
import time
from urllib.parse import urlsplit

CONTINUATION, TEXT, BINARY, CLOSE, PING, PONG = 0x0, 0x1, 0x2, 0x8, 0x9, 0xA

# the largest message the server takes; it closes the connection on a larger one
MAX_MESSAGE = 16 * 1024 * 1024
# the largest frame, and message, this client takes from the server
MAX_INBOUND = 64 * 1024 * 1024

_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
_MAX_HEAD = 64 * 1024


class ConnectionClosed(ConnectionError):
    """The connection ended. code is the server's close code, if it sent one."""

    def __init__(self, message: str, code: int | None = None):
        super().__init__(message)
        self.code = code


class ProtocolError(ConnectionError):
    """The server broke the WebSocket protocol."""


def apply_mask(data: bytes, mask: bytes) -> bytes:
    """data XORed with the 4-byte mask, repeated: masks and unmasks alike."""
    n = len(data)
    if n == 0:
        return b""
    key = (mask * (n // 4 + 1))[:n]
    return (int.from_bytes(data, "little") ^ int.from_bytes(key, "little")).to_bytes(n, "little")


def encode_frame(opcode: int, payload: bytes, fin: bool = True, mask: bytes | None = None) -> bytes:
    """One frame; masked when mask (4 bytes) is given, as a client's must be."""
    header = bytearray([(0x80 if fin else 0) | opcode])
    masked = 0x80 if mask is not None else 0
    n = len(payload)
    if n < 126:
        header.append(masked | n)
    elif n <= 0xFFFF:
        header.append(masked | 126)
        header += n.to_bytes(2, "big")
    else:
        header.append(masked | 127)
        header += n.to_bytes(8, "big")
    if mask is None:
        return bytes(header) + payload
    return bytes(header) + mask + apply_mask(payload, mask)


def decode_frame(buf: bytes | bytearray, limit: int | None = None) -> tuple[bool, int, bytes, int] | None:
    """The frame at buf's start as (fin, opcode, payload, size), its payload
    unmasked and size its length in buf; None while buf holds only part of it.
    A payload longer than limit bytes raises ProtocolError as soon as the
    header names its length."""
    if len(buf) < 2:
        return None
    first, second = buf[0], buf[1]
    if first & 0x70:
        raise ProtocolError("a frame sets reserved bits")
    n = second & 0x7F
    pos = 2
    if n == 126:
        if len(buf) < 4:
            return None
        n = int.from_bytes(buf[2:4], "big")
        pos = 4
    elif n == 127:
        if len(buf) < 10:
            return None
        n = int.from_bytes(buf[2:10], "big")
        pos = 10
    if limit is not None and n > limit:
        raise ProtocolError("a frame of %d bytes, more than the %d this client takes" % (n, limit))
    mask = None
    if second & 0x80:
        if len(buf) < pos + 4:
            return None
        mask = bytes(buf[pos:pos + 4])
        pos += 4
    if len(buf) < pos + n:
        return None
    payload = bytes(buf[pos:pos + n])
    if mask is not None:
        payload = apply_mask(payload, mask)
    return bool(first & 0x80), first & 0x0F, payload, pos + n


class WebSocket:
    """An open connection over a connected socket.

    buffered holds bytes already read past the handshake. timeout bounds
    each send; recv takes its own.
    """

    def __init__(self, sock: socket.socket, buffered: bytes = b"", timeout: float | None = 30.0):
        self._sock = sock
        self._buf = bytearray(buffered)
        self._timeout = timeout
        self._fragments: list[bytes] | None = None
        self._fragment_opcode = TEXT
        self._fragment_size = 0
        self._close_sent = False
        self._closed_by_server: ConnectionClosed | None = None

    def send(self, text: str) -> None:
        """Sends a text message."""
        data = text.encode("utf-8")
        if len(data) > MAX_MESSAGE:
            raise ValueError("a message of %d bytes: the server takes %d at most" % (len(data), MAX_MESSAGE))
        self._send_frame(TEXT, data)

    def recv(self, timeout: float | None = None) -> str | bytes:
        """The next message: str for text, bytes for binary. Answers pings on
        the way. Raises TimeoutError when none came in timeout seconds (None
        waits for ever), ConnectionClosed when the connection ended."""
        deadline = None if timeout is None else time.monotonic() + timeout
        while True:
            fin, opcode, payload = self._next_frame(deadline)
            if opcode == PING:
                self._send_frame(PONG, payload)
            elif opcode == PONG:
                pass
            elif opcode == CLOSE:
                self._server_closed(payload)
            elif opcode in (TEXT, BINARY):
                if self._fragments is not None:
                    raise self._fail("a new message began inside a fragmented one")
                if fin:
                    return self._message(opcode, payload)
                self._fragments = [payload]
                self._fragment_opcode = opcode
                self._fragment_size = len(payload)
            elif opcode == CONTINUATION:
                if self._fragments is None:
                    raise self._fail("a continuation frame with no message to continue")
                self._fragment_size += len(payload)
                if self._fragment_size > MAX_INBOUND:
                    raise self._fail("a message of more than the %d bytes this client takes" % MAX_INBOUND)
                self._fragments.append(payload)
                if fin:
                    data = b"".join(self._fragments)
                    self._fragments = None
                    return self._message(self._fragment_opcode, data)
            else:
                raise self._fail("a frame with opcode %d" % opcode)

    def close(self, timeout: float = 1.0) -> None:
        """Sends a close frame, waits up to timeout seconds for the server's,
        and closes the socket. Closing twice does nothing."""
        if self._sock is None:
            return
        try:
            if not self._close_sent and self._closed_by_server is None:
                self._send_frame(CLOSE, (1000).to_bytes(2, "big"))
            deadline = time.monotonic() + timeout
            while self._closed_by_server is None:
                if self._next_frame(deadline)[1] == CLOSE:
                    break
        except (OSError, ConnectionError, TimeoutError):
            pass
        finally:
            self._drop_socket()

    def _drop_socket(self) -> None:
        sock, self._sock = self._sock, None
        if sock is not None:
            sock.close()
        self._buf.clear()
        self._fragments = None
        self._fragment_size = 0

    def _message(self, opcode: int, data: bytes) -> str | bytes:
        if opcode == BINARY:
            return data
        try:
            return data.decode("utf-8")
        except UnicodeDecodeError:
            raise self._fail("a text message that is not UTF-8") from None

    def _server_closed(self, payload: bytes) -> None:
        code = int.from_bytes(payload[:2], "big") if len(payload) >= 2 else None
        reason = payload[2:].decode("utf-8", "replace")
        if not self._close_sent:
            try:
                self._send_frame(CLOSE, payload[:2])
            except OSError:
                pass
        message = "the server closed the connection"
        if code is not None:
            message += " (%d%s)" % (code, ": " + reason if reason else "")
        self._closed_by_server = ConnectionClosed(message, code)
        raise self._closed_by_server

    def fail(self, message: str) -> ProtocolError:
        """Fails the connection: sends a close frame (1002, protocol error)
        if it can, drops the socket without waiting for the server's, and
        returns ProtocolError(message) for the caller to raise. What comes
        next raises ConnectionClosed at once."""
        if self._sock is not None:
            if not self._close_sent and self._closed_by_server is None:
                try:
                    self._send_frame(CLOSE, (1002).to_bytes(2, "big"))
                except OSError:
                    pass   # TimeoutError and ConnectionError are OSErrors
        self._drop_socket()
        return ProtocolError(message)

    def _fail(self, what: str) -> ProtocolError:
        return self.fail("WebSocket protocol error: " + what)

    def _send_frame(self, opcode: int, payload: bytes) -> None:
        if self._sock is None:
            raise ConnectionClosed("the connection is closed")
        if opcode == CLOSE:
            self._close_sent = True
        self._sock.settimeout(self._timeout)
        try:
            self._sock.sendall(encode_frame(opcode, payload, mask=os.urandom(4)))
        except OSError as error:
            # sendall may have written part of a frame. Even a close frame
            # would be read as the rest of that message.
            self._drop_socket()
            if isinstance(error, socket.timeout):
                raise TimeoutError("could not send to the server in %g s" % self._timeout) from None
            raise

    def _next_frame(self, deadline: float | None) -> tuple[bool, int, bytes]:
        if self._closed_by_server is not None:
            raise self._closed_by_server
        if self._sock is None:
            raise ConnectionClosed("the connection is closed")
        while True:
            try:
                frame = decode_frame(self._buf, MAX_INBOUND)
            except ProtocolError as e:
                raise self._fail(str(e)) from None
            if frame is not None:
                del self._buf[:frame[3]]
                return frame[:3]
            self._buf += _recv_some(self._sock, deadline)


def _recv_some(sock: socket.socket, deadline: float | None) -> bytes:
    """What the socket has, waiting until the deadline at most."""
    if deadline is None:
        sock.settimeout(None)
    else:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("nothing from the server in time")
        sock.settimeout(remaining)
    try:
        data = sock.recv(1 << 18)
    except socket.timeout:
        raise TimeoutError("nothing from the server in time") from None
    if not data:
        raise ConnectionClosed("the server closed the connection")
    return data


def connect(url: str, timeout: float = 30.0) -> WebSocket:
    """Opens a WebSocket at a ws:// URL; timeout bounds the connection and
    the handshake, and then each send."""
    parts = urlsplit(url)
    if parts.scheme != "ws" or not parts.hostname:
        raise ValueError("not a ws:// URL: %r" % url)
    port = parts.port or 80
    host = "[%s]" % parts.hostname if ":" in parts.hostname else parts.hostname
    target = (parts.path or "/") + ("?" + parts.query if parts.query else "")
    deadline = time.monotonic() + timeout
    try:
        sock = socket.create_connection((parts.hostname, port), timeout)
    except socket.timeout:
        raise TimeoutError("could not connect to %s in %g s" % (url, timeout)) from None
    try:
        key = base64.b64encode(os.urandom(16)).decode("ascii")
        sock.sendall(("GET %s HTTP/1.1\r\n"
                      "Host: %s:%d\r\n"
                      "Upgrade: websocket\r\n"
                      "Connection: Upgrade\r\n"
                      "Sec-WebSocket-Key: %s\r\n"
                      "Sec-WebSocket-Version: 13\r\n\r\n" % (target, host, port, key)).encode("ascii"))
        buf = bytearray()
        while b"\r\n\r\n" not in buf:
            if len(buf) > _MAX_HEAD:
                raise ProtocolError("%s: the server's answer has no end to its head" % url)
            buf += _recv_some(sock, deadline)
        head, _, rest = bytes(buf).partition(b"\r\n\r\n")
        lines = head.decode("iso-8859-1").split("\r\n")
        headers = {}
        for line in lines[1:]:
            name, _, value = line.partition(":")
            headers[name.strip().lower()] = value.strip()
        status = lines[0].split(" ", 2)
        if len(status) < 2 or status[1] != "101":
            body = _rest_of_body(sock, rest, headers, deadline)
            raise ConnectionError("%s refused the WebSocket upgrade: %s%s"
                                  % (url, lines[0], (": " + body.strip()) if body.strip() else ""))
        accept = base64.b64encode(hashlib.sha1((key + _GUID).encode("ascii")).digest()).decode("ascii")
        if headers.get("sec-websocket-accept") != accept:
            raise ProtocolError("%s: the server's Sec-WebSocket-Accept is wrong" % url)
        return WebSocket(sock, rest, timeout)
    except BaseException:
        sock.close()
        raise


def _rest_of_body(sock: socket.socket, body: bytes, headers: dict, deadline: float) -> str:
    """A refusal's body, which names the reason: as long as Content-Length says."""
    try:
        length = int(headers.get("content-length", "0"))
    except ValueError:
        length = 0
    data = bytearray(body)
    try:
        while len(data) < min(length, _MAX_HEAD):
            data += _recv_some(sock, deadline)
    except (ConnectionError, TimeoutError, OSError):
        pass
    return data.decode("utf-8", "replace")
