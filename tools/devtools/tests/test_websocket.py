import socket
import threading
import time
import unittest
from unittest import mock

import support  # noqa: F401  (puts gamegui_devtools on the path)
from support import FakeServer, accept_key

from gamegui_devtools import websocket
from gamegui_devtools.websocket import (CLOSE, CONTINUATION, PING, PONG, TEXT, ConnectionClosed,
                                        ProtocolError, WebSocket, decode_frame, encode_frame)


class FrameTest(unittest.TestCase):
    def test_masking_round_trip(self):
        # RFC 6455, section 5.7: a masked "Hello"
        mask = bytes([0x37, 0xFA, 0x21, 0x3D])
        frame = encode_frame(TEXT, b"Hello", mask=mask)
        self.assertEqual(frame, bytes([0x81, 0x85, 0x37, 0xFA, 0x21, 0x3D, 0x7F, 0x9F, 0x4D, 0x51, 0x58]))
        self.assertEqual(decode_frame(frame), (True, TEXT, b"Hello", len(frame)))

    def test_unmasked_frame(self):
        frame = encode_frame(TEXT, b"Hello")
        self.assertEqual(frame, bytes([0x81, 0x05]) + b"Hello")

    def test_16_bit_length(self):
        frame = encode_frame(TEXT, b"y" * 256, mask=b"abcd")
        self.assertEqual(frame[1], 0x80 | 126)
        self.assertEqual(frame[2:4], bytes([0x01, 0x00]))
        self.assertEqual(decode_frame(frame), (True, TEXT, b"y" * 256, 2 + 2 + 4 + 256))

    def test_70000_bytes_use_the_64_bit_length(self):
        payload = bytes(range(256)) * 273 + bytes(112)
        self.assertEqual(len(payload), 70000)
        frame = encode_frame(TEXT, payload, mask=b"\x01\x02\x03\x04")
        self.assertEqual(frame[1], 0x80 | 127)
        self.assertEqual(frame[2:10], bytes([0, 0, 0, 0, 0, 1, 0x11, 0x70]))
        self.assertEqual(len(frame), 2 + 8 + 4 + 70000)
        self.assertEqual(decode_frame(frame), (True, TEXT, payload, len(frame)))

    def test_incomplete_frame(self):
        frame = encode_frame(TEXT, b"x" * 300, mask=b"abcd")
        for end in (0, 1, 3, 7, len(frame) - 1):
            self.assertIsNone(decode_frame(frame[:end]))

    def test_fin_clear(self):
        frame = encode_frame(TEXT, b"part", fin=False)
        self.assertEqual(frame[0], 0x01)
        self.assertEqual(decode_frame(frame), (False, TEXT, b"part", len(frame)))


class SocketTest(unittest.TestCase):
    """A WebSocket on one end of a socket pair; the test is the server."""

    def setUp(self):
        client, self.server = socket.socketpair()
        self.ws = WebSocket(client, timeout=5)
        self.server.settimeout(5)
        self.addCleanup(self.server.close)
        self.addCleanup(self.ws.close, 0)
        self.buf = bytearray()

    def client_frame(self):
        """The next frame the client sent: (fin, opcode, payload); it must be masked."""
        while True:
            if len(self.buf) >= 2:
                self.assertTrue(self.buf[1] & 0x80, "client frames are masked")
            frame = decode_frame(self.buf)
            if frame is not None:
                del self.buf[:frame[3]]
                return frame[:3]
            data = self.server.recv(65536)
            self.assertTrue(data, "the client closed the socket")
            self.buf += data

    def test_partial_write_closes_transport(self):
        for failure in (socket.timeout(), BrokenPipeError()):
            with self.subTest(failure=failure):
                sock = mock.Mock(spec=socket.socket)
                sent = bytearray()

                def partial(frame):
                    sent.extend(frame[:12])
                    raise failure

                sock.sendall.side_effect = partial
                ws = WebSocket(sock)
                with self.assertRaises(type(failure)):
                    ws.send("a message longer than the partial write")
                self.assertEqual(len(sent), 12)
                sock.close.assert_called_once()
                with self.assertRaises(ConnectionClosed):
                    ws.send("another message")
                ws.close()
                sock.sendall.assert_called_once()

    def test_timeout_sending_close_is_idempotent(self):
        sock = mock.Mock(spec=socket.socket)
        sock.sendall.side_effect = socket.timeout()
        ws = WebSocket(sock)
        ws.close()
        ws.close()
        sock.close.assert_called_once()

    def test_send_masks_text(self):
        self.ws.send("héllo")
        self.assertEqual(self.client_frame(), (True, TEXT, "héllo".encode("utf-8")))

    def test_fragments_reassemble_around_a_ping(self):
        self.server.sendall(encode_frame(TEXT, b"Hel", fin=False)
                            + encode_frame(PING, b"are you there")
                            + encode_frame(CONTINUATION, b"lo, ", fin=False)
                            + encode_frame(CONTINUATION, b"world"))
        self.assertEqual(self.ws.recv(5), "Hello, world")
        self.assertEqual(self.client_frame(), (True, PONG, b"are you there"))

    def test_frames_split_across_reads(self):
        data = encode_frame(TEXT, "x".encode() * 1000) + encode_frame(TEXT, b"second")

        # A thread writes the pieces while the client reads them. Linux
        # counts each small write of a socket pair at far more than its
        # bytes, so 145 writes with nobody reading fill the buffer and block.
        def feed():
            for i in range(0, len(data), 7):
                self.server.sendall(data[i:i + 7])

        feeder = threading.Thread(target=feed, daemon=True)
        feeder.start()
        self.addCleanup(feeder.join, 5)
        self.assertEqual(self.ws.recv(5), "x" * 1000)
        self.assertEqual(self.ws.recv(5), "second")

    def test_timeout_keeps_a_partial_frame(self):
        frame = encode_frame(TEXT, b"late")
        self.server.sendall(frame[:3])
        with self.assertRaises(TimeoutError):
            self.ws.recv(0.05)
        self.server.sendall(frame[3:])
        self.assertEqual(self.ws.recv(5), "late")

    def test_close_from_the_server(self):
        self.server.sendall(encode_frame(CLOSE, (1001).to_bytes(2, "big") + b"going away"))
        with self.assertRaises(ConnectionClosed) as caught:
            self.ws.recv(5)
        self.assertEqual(caught.exception.code, 1001)
        self.assertIn("going away", str(caught.exception))
        self.assertEqual(self.client_frame(), (True, CLOSE, (1001).to_bytes(2, "big")))
        with self.assertRaises(ConnectionClosed):
            self.ws.recv(5)

    def test_end_of_stream(self):
        self.server.shutdown(socket.SHUT_WR)
        with self.assertRaises(ConnectionClosed):
            self.ws.recv(5)

    def test_close_sends_a_close_frame(self):
        self.server.sendall(encode_frame(CLOSE, (1000).to_bytes(2, "big")))
        self.ws.close()
        self.assertEqual(self.client_frame(), (True, CLOSE, (1000).to_bytes(2, "big")))

    def test_a_frame_over_the_limit_is_refused_on_its_header(self):
        # 64 MiB + 1 announced, and nothing sent after the header
        self.server.sendall(bytes([0x81, 127]) + (websocket.MAX_INBOUND + 1).to_bytes(8, "big"))
        with self.assertRaises(ProtocolError) as caught:
            self.ws.recv(5)
        self.assertIn("a frame of 67108865 bytes, more than the 67108864 this client takes", str(caught.exception))
        self.assertEqual(self.client_frame(), (True, CLOSE, (1002).to_bytes(2, "big")))
        self.assert_failed()

    def test_a_frame_at_the_limit_is_awaited(self):
        self.server.sendall(bytes([0x81, 127]) + websocket.MAX_INBOUND.to_bytes(8, "big"))
        with self.assertRaises(TimeoutError):
            self.ws.recv(0.05)

    def test_a_message_over_the_limit_is_refused(self):
        with mock.patch.object(websocket, "MAX_INBOUND", 100):
            self.server.sendall(encode_frame(TEXT, b"x" * 60, fin=False) + encode_frame(CONTINUATION, b"y" * 40))
            self.assertEqual(self.ws.recv(5), "x" * 60 + "y" * 40)
            self.server.sendall(encode_frame(TEXT, b"x" * 60, fin=False) + encode_frame(CONTINUATION, b"y" * 41))
            with self.assertRaises(ProtocolError) as caught:
                self.ws.recv(5)
        self.assertIn("a message of more than the 100 bytes this client takes", str(caught.exception))
        self.assertEqual(self.client_frame(), (True, CLOSE, (1002).to_bytes(2, "big")))
        self.assert_failed()

    def assert_failed(self):
        """The client sent its close frame and dropped the socket: what
        comes next fails at once, with no wait for the server."""
        self.assertEqual(self.server.recv(65536), b"", "the client keeps the socket open")
        start = time.monotonic()
        with self.assertRaises(ConnectionClosed):
            self.ws.recv(5)
        with self.assertRaises(ConnectionClosed):
            self.ws.send("anything")
        self.assertLess(time.monotonic() - start, 1)

    def test_fail_closes_the_connection(self):
        error = self.ws.fail("the server sent a message that is no JSON object")
        self.assertIsInstance(error, ProtocolError)
        self.assertEqual(str(error), "the server sent a message that is no JSON object")
        self.assertEqual(self.client_frame(), (True, CLOSE, (1002).to_bytes(2, "big")))
        self.assert_failed()
        # closing after a failure does nothing
        self.ws.close()

    def test_message_over_the_server_limit_is_refused(self):
        with self.assertRaises(ValueError):
            self.ws.send("x" * (websocket.MAX_MESSAGE + 1))


class HandshakeTest(unittest.TestCase):
    def test_accept_key(self):
        # RFC 6455, section 1.3
        self.assertEqual(accept_key("dGhlIHNhbXBsZSBub25jZQ=="), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")

    def test_upgrade_headers(self):
        server = FakeServer().start()
        self.addCleanup(server.stop)
        ws = websocket.connect(server.url, timeout=5)
        ws.close()
        headers = server.headers
        self.assertEqual(headers["host"], "127.0.0.1:%d" % server.port)
        self.assertNotIn("origin", headers)
        self.assertEqual(headers["upgrade"].lower(), "websocket")
        self.assertEqual(headers["connection"].lower(), "upgrade")
        self.assertEqual(headers["sec-websocket-version"], "13")

    def test_refused_upgrade_names_the_reason(self):
        server = FakeServer(status=403, body="Host must be 127.0.0.1:1.\n").start()
        self.addCleanup(server.stop)
        with self.assertRaises(ConnectionError) as caught:
            websocket.connect(server.url, timeout=5)
        self.assertIn("403", str(caught.exception))
        self.assertIn("Host must be 127.0.0.1:1.", str(caught.exception))

    def test_only_ws_urls(self):
        with self.assertRaises(ValueError):
            websocket.connect("http://127.0.0.1:1/0")


if __name__ == "__main__":
    unittest.main()
