// The DevTools transport over real sockets on 127.0.0.1, port 0: SHA-1 and
// base64, the WebSocket handshake with its Host, Origin and token checks,
// the plain GET routes, text messages whole and fragmented, ping, close,
// the close codes for frames a client must not send, and the limits that
// keep a broken peer from holding memory. Every blocking read and write of
// the test client has a timeout, so a bug fails a check instead of hanging.

#include "guidevtools/base64.h"
#include "guidevtools/sha1.h"
#include "guidevtools/socket_shim.h"
#include "guidevtools/websocket_server.h"
#include "test_support.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace test_support;
using gui::devtools::WebSocketServer;
using Incoming = WebSocketServer::Incoming;
namespace net = gui::devtools::net;

namespace
{
	const int kTimeoutMs = 5000;
	const char* kKey = "dGhlIHNhbXBsZSBub25jZQ==";

	std::string hex(const std::string& bytes)
	{
		static const char digits[] = "0123456789abcdef";
		std::string out;
		for (char c : bytes)
		{
			const unsigned char b = static_cast<unsigned char>(c);
			out += digits[b >> 4];
			out += digits[b & 15];
		}
		return out;
	}

	/// One client frame: opcode, FIN, RSV bits and the mask as given.
	std::string frame(int opcode, const std::string& payload, bool fin = true, bool masked = true, int rsv = 0)
	{
		std::string out;
		out.reserve(payload.size() + 14);
		out += static_cast<char>((fin ? 0x80 : 0) | rsv | opcode);
		const int maskBit = masked ? 0x80 : 0;
		const size_t n = payload.size();
		if (n < 126)
			out += static_cast<char>(maskBit | static_cast<int>(n));
		else if (n < 65536)
		{
			out += static_cast<char>(maskBit | 126);
			out += static_cast<char>((n >> 8) & 0xff);
			out += static_cast<char>(n & 0xff);
		}
		else
		{
			out += static_cast<char>(maskBit | 127);
			for (int i = 7; i >= 0; --i)
				out += static_cast<char>((static_cast<uint64_t>(n) >> (8 * i)) & 0xff);
		}
		if (!masked)
			return out + payload;
		const char key[4] = { 0x37, static_cast<char>(0xfa), 0x21, 0x3d };
		out.append(key, 4);
		for (size_t i = 0; i < n; ++i)
			out += static_cast<char>(payload[i] ^ key[i % 4]);
		return out;
	}

	std::string closeBody(int code, const std::string& reason = std::string())
	{
		std::string body;
		body += static_cast<char>((code >> 8) & 0xff);
		body += static_cast<char>(code & 0xff);
		return body + reason;
	}

	/// A blocking test client with a timeout on every read and write.
	struct Client
	{
		net::Socket fd = net::kNoSocket;
		std::string buffer;		// read and not used yet

		Client() = default;
		Client(const Client&) = delete;
		Client& operator=(const Client&) = delete;
		~Client()
		{
			if (fd != net::kNoSocket)
				net::closeSocket(fd);
		}

		bool connectTo(int port)
		{
			fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
			if (fd == net::kNoSocket)
				return false;
			net::setTimeouts(fd, kTimeoutMs);
			net::noSigPipe(fd);
			const sockaddr_in addr = net::loopback(port);
			return connect(fd, reinterpret_cast<const sockaddr*>(&addr), static_cast<socklen_t>(sizeof(addr))) == 0;
		}

		bool sendAll(const std::string& data)
		{
			size_t sent = 0;
			while (sent < data.size())
			{
				const long long n = net::sendSome(fd, data.data() + sent, std::min<size_t>(data.size() - sent, 1 << 20));
				if (n <= 0)
					return false;
				sent += static_cast<size_t>(n);
			}
			return true;
		}

		/// Reads more into buffer; false at the end of the stream, on an
		/// error or when nothing came within the timeout.
		bool readMore()
		{
			char chunk[65536];
			const long long n = net::recvSome(fd, chunk, sizeof(chunk));
			if (n <= 0)
				return false;
			buffer.append(chunk, static_cast<size_t>(n));
			return true;
		}

		bool readExactly(size_t n)
		{
			while (buffer.size() < n)
				if (!readMore())
					return false;
			return true;
		}

		/// True when the server closes the stream within the timeout. What
		/// arrives before the end is dropped.
		bool readEof()
		{
			for (;;)
			{
				char chunk[65536];
				const long long n = net::recvSome(fd, chunk, sizeof(chunk));
				if (n == 0)
					return true;
				if (n < 0)
					return false;
			}
		}

		/// True when the server ends the stream, or resets it, well before
		/// the read timeout. What arrives before the end is dropped.
		bool endsSoon()
		{
			const auto start = std::chrono::steady_clock::now();
			char chunk[65536];
			while (net::recvSome(fd, chunk, sizeof(chunk)) > 0)
			{
			}
			return std::chrono::steady_clock::now() - start < std::chrono::milliseconds(kTimeoutMs / 2);
		}

		/// Reads an HTTP response head, and for anything but 101 the body up
		/// to the end of the stream. The status code, or 0 when none came.
		int readResponse(std::string* head = nullptr, std::string* body = nullptr)
		{
			size_t end;
			while ((end = buffer.find("\r\n\r\n")) == std::string::npos)
				if (!readMore())
					return 0;
			const std::string h = buffer.substr(0, end + 4);
			buffer.erase(0, end + 4);
			if (head)
				*head = h;
			if (h.compare(0, 9, "HTTP/1.1 ") != 0 || h.size() < 12)
				return 0;
			const int status = std::atoi(h.substr(9, 3).c_str());
			if (status != 101)
			{
				while (readMore())
				{
				}
				if (body)
					*body = buffer;
				buffer.clear();
			}
			return status;
		}

		/// Reads one server frame; false on a timeout, the end of the
		/// stream, or a frame the server must not send (a masked one).
		bool readFrame(int& opcode, std::string& payload, bool* fin = nullptr)
		{
			if (!readExactly(2))
				return false;
			const unsigned char b0 = static_cast<unsigned char>(buffer[0]);
			const unsigned char b1 = static_cast<unsigned char>(buffer[1]);
			if (b1 & 0x80)
				return false;
			size_t header = 2;
			uint64_t length = b1 & 0x7f;
			if (length == 126)
			{
				if (!readExactly(4))
					return false;
				length = (static_cast<uint64_t>(static_cast<unsigned char>(buffer[2])) << 8) |
					static_cast<unsigned char>(buffer[3]);
				header = 4;
			}
			else if (length == 127)
			{
				if (!readExactly(10))
					return false;
				length = 0;
				for (size_t i = 2; i < 10; ++i)
					length = (length << 8) | static_cast<unsigned char>(buffer[i]);
				header = 10;
			}
			if (!readExactly(header + static_cast<size_t>(length)))
				return false;
			opcode = b0 & 0x0f;
			if (fin)
				*fin = (b0 & 0x80) != 0;
			payload = buffer.substr(header, static_cast<size_t>(length));
			buffer.erase(0, header + static_cast<size_t>(length));
			return true;
		}

		/// Reads frames up to a close frame; its status code, 1005 for a
		/// close with no body, or 0 when no close frame came.
		int readCloseCode()
		{
			int opcode = 0;
			std::string payload;
			while (readFrame(opcode, payload))
			{
				if (opcode != 8)
					continue;
				if (payload.size() < 2)
					return 1005;
				return (static_cast<unsigned char>(payload[0]) << 8) | static_cast<unsigned char>(payload[1]);
			}
			return 0;
		}
	};

	std::string upgradeRequest(const std::string& path, const std::string& host, const std::string& extraHeaders = std::string())
	{
		return "GET " + path + " HTTP/1.1\r\n"
			"Host: " + host + "\r\n"
			"Upgrade: websocket\r\n"
			"Connection: Upgrade\r\n"
			"Sec-WebSocket-Key: " + kKey + "\r\n"
			"Sec-WebSocket-Version: 13\r\n" +
			extraHeaders + "\r\n";
	}

	std::string getRequest(const std::string& path, const std::string& host, const std::string& extraHeaders = std::string())
	{
		return "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\n" + extraHeaders + "\r\n";
	}

	/// A server on a free port, and the events poll() gave that a test has
	/// not looked at yet.
	struct Server
	{
		WebSocketServer server;
		std::deque<Incoming> pending;
		bool started = false;

		explicit Server(WebSocketServer::Options options = WebSocketServer::Options())
		{
			options.port = 0;
			std::string error;
			started = server.start(options, error);
			if (!started)
				printf("start: %s\n", error.c_str());
		}

		std::string host() const { return "127.0.0.1:" + std::to_string(server.port()); }

		/// The next event, waiting up to the timeout for one.
		bool next(Incoming& out)
		{
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kTimeoutMs);
			while (pending.empty())
			{
				for (Incoming& e : server.poll())
					pending.push_back(std::move(e));
				if (!pending.empty())
					break;
				if (std::chrono::steady_clock::now() > deadline)
					return false;
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			out = std::move(pending.front());
			pending.pop_front();
			return true;
		}

		bool nextIs(Incoming::Kind kind, int conn, Incoming* out = nullptr)
		{
			Incoming e;
			if (!next(e) || e.kind != kind || (conn && e.conn != conn))
				return false;
			if (out)
				*out = e;
			return true;
		}

		/// No event comes within a short while.
		bool quiet()
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
			for (Incoming& e : server.poll())
				pending.push_back(std::move(e));
			return pending.empty();
		}

		/// Connects client and upgrades it on path; the conn poll() reported,
		/// or 0 when the upgrade failed.
		int open(Client& client, const std::string& path = "/0")
		{
			if (!client.connectTo(server.port()) || !client.sendAll(upgradeRequest(path, host())))
				return 0;
			if (client.readResponse() != 101)
				return 0;
			Incoming e;
			if (!next(e) || e.kind != Incoming::Opened)
				return 0;
			return e.conn;
		}

		/// The status of one plain request on a new connection.
		int status(const std::string& request, std::string* head = nullptr, std::string* body = nullptr)
		{
			Client client;
			if (!client.connectTo(server.port()) || !client.sendAll(request))
				return 0;
			return client.readResponse(head, body);
		}
	};

	void test_accept_key_rfc6455()
	{
		printf("accept_key_rfc6455\n");
		CHECK(gui::devtools::webSocketAccept(kKey) == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", "RFC 6455 accept key");

		CHECK(hex(gui::devtools::sha1("")) == "da39a3ee5e6b4b0d3255bfef95601890afd80709", "sha1 of nothing");
		CHECK(hex(gui::devtools::sha1("abc")) == "a9993e364706816aba3e25717850c26c9cd0d89d", "sha1 abc");
		CHECK(hex(gui::devtools::sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
			"84983e441c3bd26ebaae4aa1f95129e5e54670f1", "sha1 of 56 bytes (padding spills into a second block)");
		CHECK(hex(gui::devtools::sha1(std::string(1000000, 'a'))) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f",
			"sha1 of a million a");

		using gui::devtools::base64Encode;
		CHECK(base64Encode("") == "", "base64 empty");
		CHECK(base64Encode("f") == "Zg==", "base64 f");
		CHECK(base64Encode("fo") == "Zm8=", "base64 fo");
		CHECK(base64Encode("foo") == "Zm9v", "base64 foo");
		CHECK(base64Encode("foob") == "Zm9vYg==", "base64 foob");
		CHECK(base64Encode("fooba") == "Zm9vYmE=", "base64 fooba");
		CHECK(base64Encode("foobar") == "Zm9vYmFy", "base64 foobar");
		CHECK(base64Encode(std::string("\xfb\xff\x00", 3)) == "+/8A", "base64 uses + and /");

		Server s;
		CHECK(s.started, "server starts on port 0");
		CHECK(s.server.port() > 0, "port 0 gives a real port");
		Client client;
		std::string head;
		CHECK(client.connectTo(s.server.port()) && client.sendAll(upgradeRequest("/0", s.host())), "upgrade sent");
		CHECK(client.readResponse(&head) == 101, "handshake answers 101");
		CHECK(head.find("\r\nSec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n") != std::string::npos,
			"the 101 carries the accept key");
		CHECK(head.find("\r\nUpgrade: websocket\r\n") != std::string::npos, "the 101 says Upgrade: websocket");
		CHECK(head.find("\r\nConnection: Upgrade\r\n") != std::string::npos, "the 101 says Connection: Upgrade");
	}

	void test_echo_text()
	{
		printf("echo_text\n");
		Server s;
		Client client;
		const int conn = s.open(client);
		CHECK(conn > 0, "client opens");

		const std::string sizes[] = { "hello", std::string(300, 'm'), std::string(70000, 'L') };
		for (const std::string& text : sizes)
		{
			CHECK(client.sendAll(frame(1, text)), "client sends a masked text frame");
			Incoming e;
			CHECK(s.nextIs(Incoming::Message, conn, &e), "the message arrives");
			CHECK(e.text == text, "with the client's text");
			CHECK(s.server.send(conn, e.text), "send to an open conn");
			int opcode = 0;
			bool fin = false;
			std::string payload;
			CHECK(client.readFrame(opcode, payload, &fin), "client reads the echo");
			CHECK(opcode == 1 && fin, "as one unmasked text frame");
			CHECK(payload == text, "with the same text");
		}
	}

	void test_fragmented_message()
	{
		printf("fragmented_message\n");
		Server s;
		Client client;
		const int conn = s.open(client);
		CHECK(conn > 0, "client opens");
		// a ping may come between the fragments of a message
		CHECK(client.sendAll(frame(1, "Run", false) + frame(0, "time.", false) + frame(9, "p") +
			frame(0, "evaluate")), "three fragments and a ping sent");
		Incoming e;
		CHECK(s.nextIs(Incoming::Message, conn, &e), "one message");
		CHECK(e.text == "Runtime.evaluate", "the fragments joined");
		CHECK(s.quiet(), "and nothing else");
		int opcode = 0;
		std::string payload;
		CHECK(client.readFrame(opcode, payload) && opcode == 10 && payload == "p", "the ping in between is answered");
	}

	void test_ping_pong()
	{
		printf("ping_pong\n");
		Server s;
		Client client;
		const int conn = s.open(client);
		CHECK(conn > 0, "client opens");
		CHECK(client.sendAll(frame(9, "xyz")), "ping sent");
		int opcode = 0;
		std::string payload;
		CHECK(client.readFrame(opcode, payload), "an answer comes");
		CHECK(opcode == 10 && payload == "xyz", "pong with the ping's payload");
		// an unasked pong is ignored and the connection stays open
		CHECK(client.sendAll(frame(10, "unasked")), "pong sent");
		CHECK(s.quiet(), "pings and pongs reach no one");
		CHECK(s.server.send(conn, "still here"), "the connection is still open");
		CHECK(client.readFrame(opcode, payload) && opcode == 1 && payload == "still here", "and still works");
	}

	void test_close_handshake()
	{
		printf("close_handshake\n");
		Server s;
		Client client;
		const int conn = s.open(client);
		CHECK(conn > 0, "client opens");
		CHECK(client.sendAll(frame(8, closeBody(1000, "bye"))), "close sent");
		CHECK(client.readCloseCode() == 1000, "the server answers close with the same code");
		CHECK(client.readEof(), "then closes the stream");
		CHECK(s.nextIs(Incoming::Closed, conn), "the host hears Closed");
		CHECK(!s.server.send(conn, "late"), "send to a closed conn is false");

		Client bare;
		const int conn2 = s.open(bare);
		CHECK(conn2 > 0, "a second client opens");
		CHECK(bare.sendAll(frame(8, "")), "close with no body sent");
		CHECK(bare.readCloseCode() == 1005, "answered with a close with no body");
		CHECK(s.nextIs(Incoming::Closed, conn2), "Closed");
	}

	void test_oversize_closes_1009()
	{
		printf("oversize_closes_1009\n");
		Server s;
		Client client;
		const int conn = s.open(client);
		CHECK(conn > 0, "client opens");
		CHECK(client.sendAll(frame(1, std::string(16777217, 'x'))), "a 16777217-byte message sent");
		CHECK(client.readCloseCode() == 1009, "closed with 1009");
		CHECK(client.readEof(), "then the stream ends");
		CHECK(s.nextIs(Incoming::Closed, conn), "Closed, and no Message before it");
	}

	void test_oversize_fragments_1009()
	{
		printf("oversize_fragments_1009\n");
		WebSocketServer::Options options;
		options.maxMessage = 1024;
		Server s(options);

		Client exact;
		const int conn = s.open(exact);
		CHECK(exact.sendAll(frame(1, std::string(512, 'a'), false) + frame(0, std::string(512, 'b'))),
			"1024 bytes in two fragments sent");
		Incoming e;
		CHECK(s.nextIs(Incoming::Message, conn, &e) && e.text.size() == 1024, "a message of exactly maxMessage passes");

		CHECK(exact.sendAll(frame(1, std::string(600, 'a'), false) + frame(0, std::string(600, 'b'))),
			"1200 bytes in two fragments sent");
		CHECK(exact.readCloseCode() == 1009, "fragments are counted together");
		CHECK(s.nextIs(Incoming::Closed, conn), "Closed");

		Client one;
		const int conn2 = s.open(one);
		CHECK(one.sendAll(frame(1, std::string(1025, 'a'))), "one 1025-byte frame sent");
		CHECK(one.readCloseCode() == 1009, "closed with 1009");
		CHECK(s.nextIs(Incoming::Closed, conn2), "Closed");
	}

	void test_rejects_bad_host()
	{
		printf("rejects_bad_host\n");
		Server s;
		const std::string port = std::to_string(s.server.port());
		const std::string bad[] = {
			"evil.com:" + port, "127.0.0.1:1", "localhost", "127.0.0.1", "[::1]",
			"localhost:" + port + ".evil.com", "127.0.0.1:" + port + "0", "localhost:" + port + " x" };
		for (const std::string& host : bad)
			CHECK(s.status(upgradeRequest("/0", host)) == 403, ("Host " + host + " gets 403").c_str());

		CHECK(s.status("GET /0 HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
			"Sec-WebSocket-Key: " + std::string(kKey) + "\r\nSec-WebSocket-Version: 13\r\n\r\n") == 403,
			"no Host gets 403");

		const std::string good[] = { "localhost:" + port, "127.0.0.1:" + port, "[::1]:" + port, "LocalHost:" + port };
		for (const std::string& host : good)
			CHECK(s.status(upgradeRequest("/0", host)) == 101, ("Host " + host + " gets 101").c_str());
		CHECK(s.server.port() > 0, "still running");
	}

	void test_json_list_rejects_bad_host()
	{
		printf("json_list_rejects_bad_host\n");
		std::mutex mutex;
		int calls = 0;
		WebSocketServer::Options options;
		options.httpGet = [&](const std::string&) {
			std::lock_guard<std::mutex> lock(mutex);
			++calls;
			return std::string("[]");
		};
		Server s(options);
		const std::string port = std::to_string(s.server.port());
		CHECK(s.status(getRequest("/json/list", "evil.com:" + port)) == 403, "GET /json/list with a foreign Host gets 403");
		CHECK(s.status(getRequest("/json/version", "evil.com:" + port)) == 403, "and /json/version too");
		std::lock_guard<std::mutex> lock(mutex);
		CHECK(calls == 0, "httpGet is never asked");
	}

	void test_rejects_web_origin()
	{
		printf("rejects_web_origin\n");
		Server s;
		const std::string port = std::to_string(s.server.port());
		const std::string bad[] = {
			"http://example.com", "null", "http://localhost:" + port, "https://devtools", "devtools://devtools.evil.com",
			"devtools://devtools/x", "chrome-devtools:/x", "https://chrome-devtools-frontend.appspot.com" };
		for (const std::string& origin : bad)
			CHECK(s.status(upgradeRequest("/0", s.host(), "Origin: " + origin + "\r\n")) == 403,
				("Origin " + origin + " gets 403").c_str());
	}

	void test_get_rejects_web_origin()
	{
		printf("get_rejects_web_origin\n");
		std::mutex mutex;
		int calls = 0;
		WebSocketServer::Options options;
		options.httpGet = [&](const std::string&) {
			std::lock_guard<std::mutex> lock(mutex);
			++calls;
			return std::string("[]");
		};
		Server s(options);
		CHECK(s.status(getRequest("/json/list", s.host(), "Origin: http://example.com\r\n")) == 403,
			"a web page's fetch of /json/list gets 403");
		{
			std::lock_guard<std::mutex> lock(mutex);
			CHECK(calls == 0, "httpGet is not asked");
		}
		CHECK(s.status(getRequest("/json/list", s.host(), "Origin: devtools://devtools\r\n")) == 200,
			"the DevTools frontend's fetch gets 200");
		CHECK(s.status(getRequest("/json/list", s.host())) == 200, "a fetch with no Origin gets 200");
	}

	void test_accepts_devtools_origin()
	{
		printf("accepts_devtools_origin\n");
		Server s;
		const std::string origins[] = { "devtools://devtools", "chrome-devtools://devtools", "chrome-devtools://abc" };
		for (const std::string& origin : origins)
		{
			Client client;
			CHECK(client.connectTo(s.server.port()) &&
				client.sendAll(upgradeRequest("/0", s.host(), "Origin: " + origin + "\r\n")), "upgrade sent");
			CHECK(client.readResponse() == 101, ("Origin " + origin + " gets 101").c_str());
		}
		// chrome://inspect connects with no Origin; an empty one counts as none
		Client empty;
		CHECK(empty.connectTo(s.server.port()) && empty.sendAll(upgradeRequest("/0", s.host(), "Origin: \r\n")),
			"upgrade sent");
		CHECK(empty.readResponse() == 101, "an empty Origin gets 101");
	}

	// The frontend Google hosts (chrome://inspect's "inspect fallback")
	// connects only when the host allows it, as Chrome itself asks for
	// --remote-allow-origins: any page of that site could reach the server.
	void test_hosted_frontend_opt_in()
	{
		printf("hosted_frontend_opt_in\n");
		WebSocketServer::Options options;
		options.allowHostedFrontend = true;
		Server s(options);
		Client client;
		CHECK(client.connectTo(s.server.port()) &&
			client.sendAll(upgradeRequest("/0", s.host(), "Origin: https://chrome-devtools-frontend.appspot.com\r\n")),
			"upgrade sent");
		CHECK(client.readResponse() == 101, "with allowHostedFrontend, the hosted frontend gets 101");
		const std::string bad[] = { "http://chrome-devtools-frontend.appspot.com",
			"https://chrome-devtools-frontend.appspot.com.evil.com", "https://evil.chrome-devtools-frontend.appspot.com",
			"http://example.com" };
		for (const std::string& origin : bad)
			CHECK(s.status(upgradeRequest("/0", s.host(), "Origin: " + origin + "\r\n")) == 403,
				("with allowHostedFrontend, Origin " + origin + " still gets 403").c_str());
	}

	void test_token_required()
	{
		printf("token_required\n");
		WebSocketServer::Options options;
		options.token = "abc";
		Server s(options);
		CHECK(s.status(upgradeRequest("/0", s.host())) == 404, "/0 without the token gets 404");
		CHECK(s.status(upgradeRequest("/abd/0", s.host())) == 404, "a wrong token gets 404");
		CHECK(s.status(upgradeRequest("/abc/1", s.host())) == 404, "another id gets 404");
		Client client;
		CHECK(s.open(client, "/abc/0") > 0, "/abc/0 gets 101 and opens");
	}

	void test_http_get_routes()
	{
		printf("http_get_routes\n");
		std::mutex mutex;
		std::vector<std::string> paths;
		WebSocketServer::Options options;
		options.httpGet = [&](const std::string& path) {
			std::lock_guard<std::mutex> lock(mutex);
			paths.push_back(path);
			if (path == "/json/list" || path == "/json")
				return std::string("[{\"id\":\"0\"}]");
			if (path == "/json/version")
				return std::string("{\"Protocol-Version\":\"1.3\"}");
			if (path == "/throw")
				throw std::runtime_error("broken");
			return std::string();
		};
		Server s(options);
		std::string head, body;
		CHECK(s.status(getRequest("/json/list", s.host()), &head, &body) == 200, "GET /json/list gets 200");
		CHECK(body == "[{\"id\":\"0\"}]", "with httpGet's body");
		CHECK(head.find("\r\nContent-Type: application/json; charset=UTF-8\r\n") != std::string::npos, "as JSON");
		CHECK(head.find("\r\nContent-Length: 12\r\n") != std::string::npos, "with its length");
		CHECK(s.status(getRequest("/json/version", s.host()), nullptr, &body) == 200 &&
			body == "{\"Protocol-Version\":\"1.3\"}", "GET /json/version");
		CHECK(s.status(getRequest("/json?t=5", s.host()), nullptr, &body) == 200 && body == "[{\"id\":\"0\"}]",
			"the query string is not part of the path");
		CHECK(s.status(getRequest("/nothing", s.host())) == 404, "an empty body is a 404");
		CHECK(s.status(getRequest("/throw", s.host())) == 500, "an httpGet that throws is a 500");
		CHECK(s.status(getRequest("/json/list", s.host())) == 200, "and the server goes on");
		std::lock_guard<std::mutex> lock(mutex);
		CHECK(paths.size() == 6 && paths[2] == "/json" && paths[3] == "/nothing", "httpGet got the paths");

		Server none;
		CHECK(none.status(getRequest("/json/list", none.host())) == 404, "no httpGet: 404");
	}

	void test_bad_requests()
	{
		printf("bad_requests\n");
		Server s;
		const std::string host = s.host();
		CHECK(s.status("POST /json/list HTTP/1.1\r\nHost: " + host + "\r\nContent-Length: 0\r\n\r\n") == 405,
			"POST gets 405");
		CHECK(s.status("garbage\r\n\r\n") == 400, "a broken request line gets 400");
		CHECK(s.status("GET /0 HTTP/1.1\r\nHost: " + host + "\r\nno colon here\r\n\r\n") == 400,
			"a header line with no colon gets 400");
		CHECK(s.status(getRequest("/0", host)) == 400, "GET on the WebSocket path without an upgrade gets 400");
		CHECK(s.status(getRequest("/0", host, "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n")) == 400,
			"an upgrade with no key gets 400");
		CHECK(s.status(getRequest("/0", host, "Upgrade: websocket\r\nConnection: Upgrade\r\n"
			"Sec-WebSocket-Key: short\r\nSec-WebSocket-Version: 13\r\n")) == 400, "a malformed key gets 400");
		std::string head;
		CHECK(s.status(getRequest("/0", host, "Upgrade: websocket\r\nConnection: Upgrade\r\n"
			"Sec-WebSocket-Key: " + std::string(kKey) + "\r\nSec-WebSocket-Version: 8\r\n"), &head) == 426,
			"another WebSocket version gets 426");
		CHECK(head.find("\r\nSec-WebSocket-Version: 13\r\n") != std::string::npos, "naming version 13");
		CHECK(s.status("GET /json HTTP/1.1\r\nHost: " + host + "\r\nHost: evil.com\r\n\r\n") == 400,
			"two Host headers get 400");
		// Connection may list several tokens, as Firefox sends it
		Client firefox;
		CHECK(firefox.connectTo(s.server.port()) && firefox.sendAll(
			"GET /0 HTTP/1.1\r\nHost: " + host + "\r\nUpgrade: websocket\r\nConnection: keep-alive, Upgrade\r\n"
			"Sec-WebSocket-Key: " + std::string(kKey) + "\r\nSec-WebSocket-Version: 13\r\n\r\n"), "upgrade sent");
		CHECK(firefox.readResponse() == 101, "Connection: keep-alive, Upgrade upgrades");
	}

	void test_oversized_head_closes()
	{
		printf("oversized_head_closes\n");
		Server s;
		Client client;
		CHECK(client.connectTo(s.server.port()), "connects");
		const std::string pad(WebSocketServer::kMaxRequestHead + 1024, 'a');
		CHECK(client.sendAll("GET /0 HTTP/1.1\r\nHost: " + s.host() + "\r\nX-Pad: " + pad), "a head with no end sent");
		CHECK(client.readResponse() == 431, "431, and the connection is closed");

		CHECK(s.status("GET /0 HTTP/1.1\r\nHost: " + s.host() + "\r\nX-Pad: " + pad + "\r\n\r\n") == 431,
			"a complete head over the limit gets 431 too");
		Client ok;
		CHECK(s.open(ok) > 0, "the server still takes connections");
	}

	void test_unmasked_frame_1002()
	{
		printf("unmasked_frame_1002\n");
		Server s;
		Client client;
		const int conn = s.open(client);
		CHECK(client.sendAll(frame(1, "hello", true, false)), "an unmasked frame sent");
		CHECK(client.readCloseCode() == 1002, "closed with 1002");
		CHECK(client.readEof(), "then the stream ends");
		CHECK(s.nextIs(Incoming::Closed, conn), "Closed, and no Message");
	}

	void test_binary_frame_1003()
	{
		printf("binary_frame_1003\n");
		Server s;
		Client client;
		const int conn = s.open(client);
		CHECK(client.sendAll(frame(2, std::string("\x00\x01", 2))), "a binary frame sent");
		CHECK(client.readCloseCode() == 1003, "closed with 1003");
		CHECK(s.nextIs(Incoming::Closed, conn), "Closed, and no Message");
	}

	void test_protocol_errors()
	{
		printf("protocol_errors\n");
		struct Case
		{
			const char* name;
			std::string bytes;
			int code;
		};
		const Case cases[] = {
			{ "RSV1 set", frame(1, "x", true, true, 0x40), 1002 },
			{ "RSV3 set", frame(1, "x", true, true, 0x10), 1002 },
			{ "opcode 3", frame(3, "x"), 1002 },
			{ "opcode 11", frame(11, "x"), 1002 },
			{ "ping over 125 bytes", frame(9, std::string(126, 'p')), 1002 },
			{ "fragmented ping", frame(9, "p", false), 1002 },
			{ "continuation with no message", frame(0, "x"), 1002 },
			{ "text inside a fragmented message", frame(1, "a", false) + frame(1, "b"), 1002 },
			{ "close with a 1-byte body", frame(8, "x"), 1002 },
			{ "64-bit length with the top bit set",
				std::string("\x81\xff\x80\x00\x00\x00\x00\x00\x00\x01", 10) + std::string("\x37\xfa\x21\x3d", 4), 1002 },
			{ "fragmented binary", frame(2, "a", false), 1003 },
			{ "invalid UTF-8", frame(1, "a\xff"), 1007 },
			{ "overlong UTF-8", frame(1, "\xc0\xaf"), 1007 },
			{ "UTF-16 surrogate", frame(1, "\xed\xa0\x80"), 1007 },
			{ "past U+10FFFF", frame(1, "\xf4\x90\x80\x80"), 1007 },
			{ "cut-off sequence", frame(1, "\xe2\x82"), 1007 },
			{ "UTF-8 split across fragments", frame(1, "\xe2", false) + frame(0, "\x82\xac"), 0 },
		};
		Server s;
		for (const Case& c : cases)
		{
			Client client;
			const int conn = s.open(client);
			CHECK(conn > 0 && client.sendAll(c.bytes), c.name);
			if (c.code == 0)
			{
				Incoming e;
				CHECK(s.nextIs(Incoming::Message, conn, &e) && e.text == "\xe2\x82\xac", c.name);
				continue;
			}
			CHECK(client.readCloseCode() == c.code, c.name);
			CHECK(s.nextIs(Incoming::Closed, conn), c.name);
		}
	}

	void test_send_to_closed_or_unknown()
	{
		printf("send_to_closed_or_unknown\n");
		Server s;
		CHECK(!s.server.send(42, "x"), "an unknown conn");
		CHECK(!s.server.send(0, "x"), "conn 0");
		int conn = 0;
		{
			Client client;
			conn = s.open(client);
			CHECK(s.server.send(conn, "x"), "an open conn");
		}	// the client goes away without a close frame
		CHECK(s.nextIs(Incoming::Closed, conn), "Closed when the peer goes away");
		CHECK(!s.server.send(conn, "x"), "a closed conn");

		Client other;
		const int conn2 = s.open(other);
		CHECK(conn2 > 0 && conn2 != conn, "a new connection gets a new conn");
	}

	void test_many_messages_in_order()
	{
		printf("many_messages_in_order\n");
		// a small maxMessage makes the server stop reading after a few
		// messages the host has not taken; poll() lets it go on. The burst
		// (about 280 KB) takes several of the server's reads.
		WebSocketServer::Options options;
		options.maxMessage = 1024;
		Server s(options);
		Client client;
		const int conn = s.open(client);
		const std::string dots(900, '.');
		std::string burst;
		for (int i = 0; i < 300; ++i)
			burst += frame(1, "message " + std::to_string(i) + dots);
		// sent from a thread of its own: the kernel may hold less than the
		// burst, and only polling here lets the server read on
		bool sent = false;
		std::thread sender([&] { sent = client.sendAll(burst); });
		bool inOrder = true;
		for (int i = 0; i < 300 && inOrder; ++i)
		{
			Incoming e;
			inOrder = s.nextIs(Incoming::Message, conn, &e) && e.text == "message " + std::to_string(i) + dots;
		}
		sender.join();
		CHECK(sent, "300 messages sent at once");
		CHECK(inOrder, "all of them arrive, in order");
	}

	void test_slow_reader_dropped()
	{
		printf("slow_reader_dropped\n");
		Server s;
		Client client;	// never reads
		const int conn = s.open(client);
		// send() counts what it queued and what the thread has not written,
		// so it refuses after kMaxBacklog bytes however far the thread got;
		// only what the kernel took (a few MiB) lets more through
		const std::string mb(1 << 20, 'z');
		const int limit = static_cast<int>(WebSocketServer::kMaxBacklog >> 20);
		int sent = 0;
		while (sent < 4 * limit && s.server.send(conn, mb))
			++sent;
		CHECK(sent >= limit, "send takes kMaxBacklog bytes");
		CHECK(sent < 2 * limit, "then turns false");
		CHECK(!s.server.send(conn, "x"), "and stays false");
		CHECK(s.nextIs(Incoming::Closed, conn), "the server drops the peer and the host hears Closed");
	}

	void test_pong_flood_dropped()
	{
		printf("pong_flood_dropped\n");
		// a client that pings and never reads: once the kernel's buffers
		// are full, the pongs pile up until kMaxControlBacklog
		Server s;
		Client client;
		const int conn = s.open(client);
		std::string batch;
		for (int i = 0; i < 1000; ++i)
			batch += frame(9, std::string(125, 'p'));
		// 400 batches are about 50 MB of pings, far more than the kernel
		// and the cap hold; the server's close ends the loop sooner
		bool dropped = false;
		for (int i = 0; i < 400 && !dropped; ++i)
		{
			if (!client.sendAll(batch))
				break;
			for (Incoming& e : s.server.poll())
			{
				dropped = dropped || (e.kind == Incoming::Closed && e.conn == conn);
				s.pending.push_back(std::move(e));
			}
		}
		CHECK(s.nextIs(Incoming::Closed, conn), "the server drops a peer that only pings");
		CHECK(!s.server.send(conn, "x"), "send to it is false");

		Client polite;
		const int conn2 = s.open(polite);
		std::string pings;
		for (int i = 0; i < 1000; ++i)
			pings += frame(9, std::string(125, 'q'));
		CHECK(polite.sendAll(pings), "a client that reads its pongs pings as much");
		int pongs = 0;
		int opcode = 0;
		std::string payload;
		while (pongs < 1000 && polite.readFrame(opcode, payload) && opcode == 10)
			++pongs;
		CHECK(pongs == 1000, "and gets every pong");
		CHECK(s.server.send(conn2, "open"), "and stays open");
	}

	void test_close_codes()
	{
		printf("close_codes\n");
		struct Case
		{
			const char* name;
			std::string body;
			int answer;
		};
		const Case cases[] = {
			{ "1000 echoed", closeBody(1000), 1000 },
			{ "1001 echoed", closeBody(1001), 1001 },
			{ "1003 echoed", closeBody(1003), 1003 },
			{ "1007 echoed", closeBody(1007), 1007 },
			{ "1014 echoed", closeBody(1014), 1014 },
			{ "3000 echoed", closeBody(3000), 3000 },
			{ "4999 echoed", closeBody(4999), 4999 },
			{ "a UTF-8 reason", closeBody(1000, "ok \xe2\x82\xac"), 1000 },
			{ "code 0", closeBody(0), 1002 },
			{ "code 999", closeBody(999), 1002 },
			{ "code 1004", closeBody(1004), 1002 },
			{ "code 1005", closeBody(1005), 1002 },
			{ "code 1006", closeBody(1006), 1002 },
			{ "code 1015", closeBody(1015), 1002 },
			{ "code 1016", closeBody(1016), 1002 },
			{ "code 2999", closeBody(2999), 1002 },
			{ "code 5000", closeBody(5000), 1002 },
			{ "a reason that is not UTF-8", closeBody(1000, "\xff"), 1007 },
		};
		Server s;
		for (const Case& c : cases)
		{
			Client client;
			const int conn = s.open(client);
			CHECK(conn > 0 && client.sendAll(frame(8, c.body)), c.name);
			CHECK(client.readCloseCode() == c.answer, c.name);
			CHECK(s.nextIs(Incoming::Closed, conn), c.name);
		}
	}

	void test_head_timeout()
	{
		printf("head_timeout\n");
		WebSocketServer::Options options;
		options.headTimeoutMs = 300;
		Server s(options);
		// a slowloris: one byte of the head at a time, never the end
		Client slow;
		CHECK(slow.connectTo(s.server.port()) && slow.sendAll("GET /0 HTTP/1.1\r\nHost: "), "half a head sent");
		const auto start = std::chrono::steady_clock::now();
		for (int i = 0; i < 40 && slow.sendAll("x"); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		CHECK(slow.endsSoon(), "the server closes it");
		CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(kTimeoutMs / 2),
			"soon after headTimeoutMs, however it trickles");
		Client ok;
		CHECK(s.open(ok) > 0, "a client that sends its head in time still opens");
	}

	void test_connection_cap()
	{
		printf("connection_cap\n");
		Server s;
		std::vector<std::unique_ptr<Client>> clients;
		std::vector<int> conns;
		for (size_t i = 0; i < WebSocketServer::kMaxConnections; ++i)
		{
			clients.push_back(std::make_unique<Client>());
			conns.push_back(s.open(*clients.back()));
		}
		CHECK(std::find(conns.begin(), conns.end(), 0) == conns.end(), "kMaxConnections clients open");

		Client extra;
		CHECK(extra.connectTo(s.server.port()), "one more connects at the TCP level");
		// the server may have closed it already, so the send may fail
		static_cast<void>(extra.sendAll(upgradeRequest("/0", s.host())));
		CHECK(extra.endsSoon(), "and the server closes it at once");
		CHECK(s.quiet(), "without an Opened");

		clients.front().reset();
		CHECK(s.nextIs(Incoming::Closed, conns.front()), "one client leaves");
		Client next;
		CHECK(s.open(next) > 0, "and a new one takes its place");
	}

	void test_header_names_ignore_case()
	{
		printf("header_names_ignore_case\n");
		Server s;
		const std::string port = std::to_string(s.server.port());
		Client client;
		CHECK(client.connectTo(s.server.port()) && client.sendAll(
			"GET /0 HTTP/1.1\r\nHOST: 127.0.0.1:" + port + "\r\nUPGRADE: WebSocket\r\nCONNECTION: UPGRADE\r\n"
			"SEC-WEBSOCKET-KEY: " + std::string(kKey) + "\r\nsec-websocket-version: 13\r\n\r\n"), "upgrade sent");
		CHECK(client.readResponse() == 101, "header names and the Upgrade tokens in any case upgrade");
		CHECK(s.status("GET /json/list HTTP/1.1\r\nhOsT: evil.com:" + port + "\r\n\r\n") == 403,
			"hOsT is still checked");
		CHECK(s.status("GET /json/list HTTP/1.1\r\nHOST: 127.0.0.1:" + port + "\r\nORIGIN: http://example.com\r\n\r\n") == 403,
			"ORIGIN is still checked");
	}

	// stop() sends what the host queued before it: a reply queued just
	// before the stop reaches the client whole (a client's GameGUI.exit
	// reply, for one). A peer that reads nothing holds stop() up for
	// kStopFlushMs at most.
	void test_stop_sends_what_was_queued()
	{
		printf("stop_sends_what_was_queued\n");
		Server s;
		Client client;
		const int conn = s.open(client);
		CHECK(conn > 0, "client opens");
		// more than the sockets hold, so the thread is still writing it when
		// stop() comes
		const std::string reply(8u << 20, 'r');
		int opcode = 0;
		std::string got;
		bool read = false;
		std::thread reader([&client, &opcode, &got, &read] { read = client.readFrame(opcode, got); });
		CHECK(s.server.send(conn, reply), "a reply is queued");
		s.server.stop();
		reader.join();
		if (!CHECK(read && opcode == 1 && got == reply, "stop: the reply queued before it reaches the client whole"))
			printf("  read %d, opcode %d, %zu of %zu bytes\n", read ? 1 : 0, opcode, got.size(), reply.size());
		CHECK(client.readEof(), "stop: then the connection closes");
		CHECK(s.nextIs(Incoming::Closed, conn), "stop: and the host hears Closed");

		Server deaf;
		Client never;	// reads nothing
		const int deafConn = deaf.open(never);
		const std::string mb(1 << 20, 'd');
		int queued = 0;
		while (queued < 16 && deaf.server.send(deafConn, mb))
			++queued;
		CHECK(queued == 16, "16 MiB queued to a peer that reads nothing");
		const auto start = std::chrono::steady_clock::now();
		deaf.server.stop();
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		if (!CHECK(seconds < WebSocketServer::kStopFlushMs / 1000.0 + 1.0, "stop: a peer that reads nothing holds it up kStopFlushMs at most"))
			printf("  stop took %.2f s\n", seconds);
	}

	void test_start_and_stop()
	{
		printf("start_and_stop\n");
		WebSocketServer idle;
		CHECK(!idle.running(), "running() is false before start");
		Server s;
		const int port = s.server.port();
		CHECK(s.server.running(), "running() once started");
		std::string error;
		CHECK(!s.server.start(WebSocketServer::Options(), error) && !error.empty() && s.server.running(),
			"a second start is refused, and the first run goes on");

		WebSocketServer taken;
		WebSocketServer::Options same;
		same.port = port;
		error.clear();
		CHECK(!taken.start(same, error) && !error.empty(), "a port in use is refused, with a reason");
		CHECK(taken.port() == 0 && !taken.running(), "and port() stays 0, running() false");

		WebSocketServer range;
		WebSocketServer::Options big;
		big.port = 70000;
		CHECK(!range.start(big, error), "a port out of range is refused");
		WebSocketServer::Options slash;
		slash.port = 0;
		slash.token = "a/b";
		CHECK(!range.start(slash, error), "a token that would change the path is refused");

		Client client;
		const int conn = s.open(client);
		CHECK(conn > 0, "client opens");
		s.server.stop();
		CHECK(client.readEof(), "stop closes the connection");
		CHECK(s.nextIs(Incoming::Closed, conn), "and reports Closed");
		CHECK(!s.server.send(conn, "x"), "send after stop is false");
		CHECK(s.server.port() == 0 && !s.server.running(), "port() is 0 and running() false after stop");
		s.server.stop();	// twice is harmless

		error.clear();
		CHECK(s.server.start(same, error), ("starts again on the same port: " + error).c_str());
		CHECK(s.server.port() == port && s.server.running(), "on that port, running");
		Client again;
		CHECK(s.open(again) > 0, "and takes connections");

		// events of a run that poll() never took do not reach the next one
		Client stale;
		CHECK(s.open(stale) > 0, "another client opens");
		s.server.stop();
		CHECK(s.server.start(same, error), "starts again");
		CHECK(s.server.poll().empty(), "with nothing left from the last run");
	}
}

int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	if (!net::startup())
	{
		printf("cannot start the socket library\n");
		return 1;
	}

	test_accept_key_rfc6455();
	test_echo_text();
	test_fragmented_message();
	test_ping_pong();
	test_close_handshake();
	test_oversize_closes_1009();
	test_oversize_fragments_1009();
	test_rejects_bad_host();
	test_json_list_rejects_bad_host();
	test_rejects_web_origin();
	test_get_rejects_web_origin();
	test_accepts_devtools_origin();
	test_hosted_frontend_opt_in();
	test_token_required();
	test_http_get_routes();
	test_bad_requests();
	test_oversized_head_closes();
	test_unmasked_frame_1002();
	test_binary_frame_1003();
	test_protocol_errors();
	test_send_to_closed_or_unknown();
	test_many_messages_in_order();
	test_slow_reader_dropped();
	test_pong_flood_dropped();
	test_close_codes();
	test_head_timeout();
	test_connection_cap();
	test_header_names_ignore_case();
	test_start_and_stop();
	test_stop_sends_what_was_queued();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	net::cleanup();
	return g_failures ? 1 : 0;
}
