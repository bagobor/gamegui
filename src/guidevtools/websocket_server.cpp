#include "websocket_server.h"

#include "base64.h"
#include "sha1.h"
#include "socket_shim.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdint>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace gui::devtools
{

namespace
{
	using namespace net;
	using Clock = std::chrono::steady_clock;

	bool configureConnection(Socket s)
	{
		if (!setNonBlocking(s))
			return false;
		noSigPipe(s);
		// replies are small and come one by one: no waiting to fill a segment
		setOption(s, IPPROTO_TCP, TCP_NODELAY, 1);
		return true;
	}

	void addPoll(std::vector<PollFd>& fds, Socket s, short events)
	{
		PollFd entry{};
		entry.fd = s;
		entry.events = events;
		fds.push_back(entry);
	}

	/// Milliseconds from now to t for poll's timeout: at least 0, at most
	/// a minute.
	int untilMs(Clock::time_point now, Clock::time_point t)
	{
		if (t <= now)
			return 0;
		const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(t - now).count() + 1;
		return static_cast<int>(std::min<long long>(ms, 60000));
	}

	/// The sooner of two poll timeouts, where -1 is none.
	int sooner(int a, int b)
	{
		return a < 0 ? b : std::min(a, b);
	}

	/// Drops the memory a string kept from a large message once most of it
	/// is unused.
	void shrink(std::string& s)
	{
		if (s.capacity() > (1u << 20) && s.size() < s.capacity() / 4)
			s.shrink_to_fit();
	}

	// --- HTTP ----------------------------------------------------------------

	std::string lower(std::string s)
	{
		for (char& c : s)
			if (c >= 'A' && c <= 'Z')
				c = static_cast<char>(c - 'A' + 'a');
		return s;
	}

	std::string trim(const std::string& s)
	{
		size_t begin = 0;
		size_t end = s.size();
		while (begin < end && (s[begin] == ' ' || s[begin] == '\t'))
			++begin;
		while (end > begin && (s[end - 1] == ' ' || s[end - 1] == '\t'))
			--end;
		return s.substr(begin, end - begin);
	}

	/// Whether a comma-separated header value lists token, case ignored.
	bool listsToken(const std::string& value, const std::string& token)
	{
		size_t start = 0;
		for (;;)
		{
			const size_t comma = value.find(',', start);
			if (lower(trim(value.substr(start, comma == std::string::npos ? std::string::npos : comma - start))) == token)
				return true;
			if (comma == std::string::npos)
				return false;
			start = comma + 1;
		}
	}

	struct HttpRequest
	{
		std::string method;
		std::string target;
		/// names in lower case, values without the spaces around them
		std::vector<std::pair<std::string, std::string>> headers;

		/// How many times the header is there; value gets the last one.
		int find(const char* name, std::string& value) const
		{
			int count = 0;
			for (const auto& header : headers)
				if (header.first == name)
				{
					value = header.second;
					++count;
				}
			return count;
		}
	};

	/// Parses a request head without its closing blank line. False when it
	/// is not "METHOD /target HTTP/1.x" and "Name: value" lines.
	bool parseRequest(const std::string& head, HttpRequest& request)
	{
		size_t lineEnd = head.find("\r\n");
		const std::string line = head.substr(0, lineEnd);
		const size_t space1 = line.find(' ');
		if (space1 == std::string::npos || space1 == 0)
			return false;
		const size_t space2 = line.find(' ', space1 + 1);
		if (space2 == std::string::npos || line.find(' ', space2 + 1) != std::string::npos)
			return false;
		request.method = line.substr(0, space1);
		request.target = line.substr(space1 + 1, space2 - space1 - 1);
		const std::string version = line.substr(space2 + 1);
		if (request.target.empty() || request.target[0] != '/' || (version != "HTTP/1.1" && version != "HTTP/1.0"))
			return false;

		while (lineEnd != std::string::npos)
		{
			const size_t start = lineEnd + 2;
			lineEnd = head.find("\r\n", start);
			const std::string header = head.substr(start, lineEnd == std::string::npos ? std::string::npos : lineEnd - start);
			const size_t colon = header.find(':');
			if (colon == std::string::npos || colon == 0)
				return false;
			const std::string name = header.substr(0, colon);
			// no space before the colon; a line that starts with one would
			// continue the previous header (obsolete line folding)
			if (name.find_first_of(" \t") != std::string::npos)
				return false;
			request.headers.emplace_back(lower(name), trim(header.substr(colon + 1)));
		}
		return true;
	}

	bool allowedHost(const std::string& host, int port)
	{
		const std::string suffix = ":" + std::to_string(port);
		const std::string h = lower(host);
		return h == "localhost" + suffix || h == "127.0.0.1" + suffix || h == "[::1]" + suffix;
	}

	/// No Origin (or an empty one, as chrome://inspect sends), or the
	/// DevTools frontend's own: the one Chrome bundles, and, when hosted is
	/// set, the one Google hosts (chrome://inspect's "inspect fallback").
	bool allowedOrigin(const std::string& origin, bool hosted)
	{
		return origin.empty() || origin == "devtools://devtools" || origin.compare(0, 18, "chrome-devtools://") == 0 ||
			(hosted && origin == "https://chrome-devtools-frontend.appspot.com");
	}

	/// 16 bytes in base64: 22 characters of the alphabet and "==".
	bool validKey(const std::string& key)
	{
		if (key.size() != 24 || key[22] != '=' || key[23] != '=')
			return false;
		for (size_t i = 0; i < 22; ++i)
		{
			const char c = key[i];
			const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/';
			if (!ok)
				return false;
		}
		return true;
	}

	bool validToken(const std::string& token)
	{
		for (char c : token)
		{
			const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
				c == '-' || c == '.' || c == '_' || c == '~';
			if (!ok)
				return false;
		}
		return true;
	}

	const char* reasonPhrase(int status)
	{
		switch (status)
		{
		case 101: return "Switching Protocols";
		case 200: return "OK";
		case 400: return "Bad Request";
		case 403: return "Forbidden";
		case 404: return "Not Found";
		case 405: return "Method Not Allowed";
		case 426: return "Upgrade Required";
		case 431: return "Request Header Fields Too Large";
		default: return "Internal Server Error";
		}
	}

	// --- WebSocket ------------------------------------------------------------

	/// A frame the server sends: FIN set, not masked.
	std::string serverFrame(int opcode, const std::string& payload)
	{
		std::string frame;
		frame.reserve(payload.size() + 10);
		frame += static_cast<char>(0x80 | opcode);
		const size_t n = payload.size();
		if (n < 126)
			frame += static_cast<char>(n);
		else if (n <= 0xffff)
		{
			frame += static_cast<char>(126);
			frame += static_cast<char>((n >> 8) & 0xff);
			frame += static_cast<char>(n & 0xff);
		}
		else
		{
			frame += static_cast<char>(127);
			for (int i = 7; i >= 0; --i)
				frame += static_cast<char>((static_cast<uint64_t>(n) >> (8 * i)) & 0xff);
		}
		frame += payload;
		return frame;
	}

	/// A close code a peer may send (RFC 6455, section 7.4, and the codes
	/// IANA registered since): 1000-1003, 1007-1014, 3000-4999.
	bool validCloseCode(int code)
	{
		return (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1014) || (code >= 3000 && code <= 4999);
	}

	std::string closeCode(int code)
	{
		std::string body;
		body += static_cast<char>((code >> 8) & 0xff);
		body += static_cast<char>(code & 0xff);
		return body;
	}

	/// Whether s is UTF-8 as RFC 3629 has it: no overlong forms, no
	/// surrogates, nothing past U+10FFFF.
	bool validUtf8(const std::string& s)
	{
		const unsigned char* p = reinterpret_cast<const unsigned char*>(s.data());
		const size_t n = s.size();
		size_t i = 0;
		while (i < n)
		{
			const unsigned char c = p[i];
			if (c < 0x80)
			{
				++i;
				continue;
			}
			size_t length;
			uint32_t code;
			if (c >= 0xc2 && c <= 0xdf)
			{
				length = 2;
				code = c & 0x1fu;
			}
			else if (c >= 0xe0 && c <= 0xef)
			{
				length = 3;
				code = c & 0x0fu;
			}
			else if (c >= 0xf0 && c <= 0xf4)
			{
				length = 4;
				code = c & 0x07u;
			}
			else
				return false;
			if (n - i < length)
				return false;
			for (size_t k = 1; k < length; ++k)
			{
				if ((p[i + k] & 0xc0) != 0x80)
					return false;
				code = (code << 6) | (p[i + k] & 0x3fu);
			}
			if ((length == 3 && code < 0x800) || (length == 4 && code < 0x10000) || code > 0x10ffff ||
				(code >= 0xd800 && code <= 0xdfff))
				return false;
			i += length;
		}
		return true;
	}

	const size_t kReadChunk = 64 * 1024;

	struct Connection
	{
		enum State
		{
			Handshake,	///< reading the HTTP request head
			Open,		///< a WebSocket
			Closing		///< writing the last bytes, then dropping what comes
		};

		Connection(Socket s, Clock::time_point due) : fd(s), deadline(due) {}

		Socket fd;
		State state = Handshake;
		/// the host's id while the host thinks it open, else 0
		int conn = 0;
		/// read and not handled yet
		std::string in;
		/// to write, from outSent on
		std::string out;
		size_t outSent = 0;
		/// pong bytes queued since out was last empty
		size_t controlQueued = 0;
		/// a fragmented text message so far
		std::string message;
		bool inMessage = false;
		bool writeShut = false;
		/// closed at the end of this round
		bool dead = false;
		/// Handshake: when the head must be in; Closing: when to give up
		/// waiting for the peer to close
		Clock::time_point deadline;

		size_t backlog() const { return out.size() - outSent; }
	};
}

std::string webSocketAccept(const std::string& key)
{
	return base64Encode(sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
}

struct WebSocketServer::Impl
{
	// Set by start before the thread runs and cleared by stop after it
	// ends. The server thread reads them, and as it ends it closes
	// listener and sets it to kNoSocket: stop() reads listener only after
	// the join.
	Options options;
	std::string wsPath;
	int port = 0;
	Socket listener = kNoSocket;
	std::thread thread;
	bool netStarted = false;
	/// set by start before the thread runs; the thread clears it as it
	/// ends, by stop() or on its own (running())
	std::atomic<bool> running{ false };

	// The server thread's own.
	std::vector<std::unique_ptr<Connection>> connections;
	std::vector<char> readBuffer;
	int nextConn = 1;
	Clock::time_point acceptResumes;

	// Shared, under mutex. The wake socket is a UDP socket connected to
	// itself: a byte sent to it ends the server thread's poll.
	std::mutex mutex;
	Socket wakeSocket = kNoSocket;
	bool stopping = false;
	/// the conns send() may use, each with the bytes it holds unsent: the
	/// thread's backlog at its last round and what send added since
	std::map<int, size_t> openConns;
	/// conns send() gave up on; the thread drops them
	std::vector<int> dropping;
	/// framed bytes the host sent, per conn, not yet taken by the thread
	std::map<int, std::string> outgoing;
	std::vector<Incoming> incoming;
	/// what incoming holds, in bytes, Incoming's own size counted
	size_t incomingBytes = 0;
	/// the thread stopped reading WebSocket connections for incomingBytes
	bool readPaused = false;

	bool openSockets(std::string& error);
	bool failed(std::string& error, const char* what);
	void closeSockets();
	void wakeLocked();
	void drainWake();
	void run();
	void acceptAll();
	void writeSome(Connection& c);
	void readSome(Connection& c);
	void handleHandshake(Connection& c, size_t got);
	void serveGet(Connection& c, const std::string& path);
	void respond(Connection& c, int status, const std::string& body,
		const char* contentType = "text/plain; charset=UTF-8", const std::string& extraHeaders = std::string());
	void handleFrames(Connection& c);
	void finishMessage(Connection& c);
	void closeWith(Connection& c, const std::string& body);
	void enterClosing(Connection& c);
	void queueOut(Connection& c, std::string& bytes);
	void die(Connection& c);
	void takeOutgoingLocked();
	void pushLocked(Incoming::Kind kind, int conn, std::string text);
	void leaveOpenLocked(Connection& c, bool keepPending);
	Connection* findOpen(int conn);
};

bool WebSocketServer::Impl::failed(std::string& error, const char* what)
{
	const int code = lastError();	// before anything else can change it
	error = std::string(what) + " (127.0.0.1:" + std::to_string(options.port) + "): " + errorText(code);
	closeSockets();
	return false;
}

bool WebSocketServer::Impl::openSockets(std::string& error)
{
	if (!startup())
	{
		error = "cannot start the socket library";
		return false;
	}
	netStarted = true;
	listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (listener == kNoSocket)
		return failed(error, "cannot make a socket");
	reuseListenAddress(listener);
	sockaddr_in addr = loopback(options.port);
	if (::bind(listener, reinterpret_cast<const sockaddr*>(&addr), static_cast<socklen_t>(sizeof(addr))) != 0)
		return failed(error, "cannot listen");
	if (::listen(listener, 16) != 0 || !setNonBlocking(listener))
		return failed(error, "cannot listen");
	socklen_t length = static_cast<socklen_t>(sizeof(addr));
	if (getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &length) != 0)
		return failed(error, "cannot read the port");
	port = ntohs(addr.sin_port);

	wakeSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (wakeSocket == kNoSocket)
		return failed(error, "cannot make the wake-up socket");
	sockaddr_in wake = loopback(0);
	length = static_cast<socklen_t>(sizeof(wake));
	if (::bind(wakeSocket, reinterpret_cast<const sockaddr*>(&wake), length) != 0 ||
		getsockname(wakeSocket, reinterpret_cast<sockaddr*>(&wake), &length) != 0 ||
		::connect(wakeSocket, reinterpret_cast<const sockaddr*>(&wake), length) != 0 ||
		!setNonBlocking(wakeSocket))
		return failed(error, "cannot set up the wake-up socket");
	return true;
}

void WebSocketServer::Impl::closeSockets()
{
	if (listener != kNoSocket)
		closeSocket(listener);
	listener = kNoSocket;
	if (wakeSocket != kNoSocket)
		closeSocket(wakeSocket);
	wakeSocket = kNoSocket;
	port = 0;
	if (netStarted)
		cleanup();
	netStarted = false;
}

void WebSocketServer::Impl::wakeLocked()
{
	if (wakeSocket == kNoSocket)
		return;
	const char byte = 1;
	sendSome(wakeSocket, &byte, 1);
}

void WebSocketServer::Impl::drainWake()
{
	char bytes[64];
	while (recvSome(wakeSocket, bytes, sizeof(bytes)) > 0)
	{
	}
}

void WebSocketServer::Impl::run()
{
	std::vector<PollFd> fds;
	std::vector<Connection*> polled;
	// stop() was called: what the host queued before it goes out first,
	// until flushEnds at the latest, and no connection is taken
	bool flushing = false;
	Clock::time_point flushEnds;
	for (;;)
	{
		bool paused = false;
		{
			std::lock_guard<std::mutex> lock(mutex);
			takeOutgoingLocked();
			if (stopping && !flushing)
			{
				flushing = true;
				flushEnds = Clock::now() + std::chrono::milliseconds(kStopFlushMs);
			}
			paused = incomingBytes >= options.maxMessage;
			readPaused = paused;
		}
		if (flushing)
		{
			const bool waiting = std::any_of(connections.begin(), connections.end(),
				[](const std::unique_ptr<Connection>& c) { return !c->dead && c->backlog() > 0; });
			if (!waiting || Clock::now() >= flushEnds)
				break;
		}

		// Read everything but WebSocket connections while the host lags
		// behind; write whatever waits; wake for the nearest deadline.
		const Clock::time_point now = Clock::now();
		int timeoutMs = -1;
		fds.clear();
		polled.clear();
		addPoll(fds, wakeSocket, POLLIN);
		const bool accepting = !flushing && now >= acceptResumes;
		if (accepting)
			addPoll(fds, listener, POLLIN);
		else if (flushing)
			timeoutMs = untilMs(now, flushEnds);
		else
			timeoutMs = untilMs(now, acceptResumes);
		for (const auto& c : connections)
		{
			if (c->dead)
				continue;
			if (c->state != Connection::Open)
				timeoutMs = sooner(timeoutMs, untilMs(now, c->deadline));
			short events = 0;
			if (!paused || c->state != Connection::Open)
				events = static_cast<short>(events | POLLIN);
			if (c->backlog())
				events = static_cast<short>(events | POLLOUT);
			if (!events)
				continue;
			addPoll(fds, c->fd, events);
			polled.push_back(c.get());
		}

		if (pollSockets(fds.data(), fds.size(), timeoutMs) < 0)
		{
			// a broken poll must not spin
			if (!transient(lastError()))
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			continue;
		}

		// A broken wake-up or listening socket would report itself on
		// every poll and spin a core; nothing could reach the thread or
		// connect any more. The thread ends as stop() would end it.
		const int broken = POLLERR | POLLHUP | POLLNVAL;
		if ((fds[0].revents & broken) || (accepting && (fds[1].revents & broken)))
			break;
		if (fds[0].revents & POLLIN)
			drainWake();
		const size_t first = accepting ? 2 : 1;
		if (accepting && (fds[1].revents & POLLIN))
			acceptAll();
		for (size_t i = 0; i < polled.size(); ++i)
		{
			Connection& c = *polled[i];
			const short revents = fds[first + i].revents;
			if (!c.dead && (revents & POLLOUT))
				writeSome(c);
			if (!c.dead && (revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)))
				readSome(c);
		}

		const Clock::time_point after = Clock::now();
		for (const auto& c : connections)
		{
			if (c->dead)
				continue;
			if (c->state == Connection::Closing && !c->backlog() && !c->writeShut)
			{
				shutdownWrite(c->fd);
				c->writeShut = true;
			}
			if (c->state != Connection::Open && after >= c->deadline)
				c->dead = true;
		}
		for (size_t i = 0; i < connections.size();)
		{
			if (connections[i]->dead)
			{
				closeSocket(connections[i]->fd);
				connections.erase(connections.begin() + static_cast<std::ptrdiff_t>(i));
			}
			else
				++i;
		}
	}

	// stopping, or broken: every connection the host knows open is
	// Closed, and nothing waits in the listener's queue for no one
	{
		std::lock_guard<std::mutex> lock(mutex);
		for (const auto& c : connections)
			leaveOpenLocked(*c, false);
		openConns.clear();
		outgoing.clear();
		dropping.clear();
	}
	for (const auto& c : connections)
		closeSocket(c->fd);
	connections.clear();
	closeSocket(listener);
	listener = kNoSocket;
	running = false;
}

void WebSocketServer::Impl::acceptAll()
{
	// a bounded number per round, so a flood of connections cannot keep
	// the thread from the ones it has
	for (size_t i = 0; i < kMaxConnections; ++i)
	{
		const Socket s = ::accept(listener, nullptr, nullptr);
		if (s == kNoSocket)
		{
			// out of descriptors and the like: the connection stays queued,
			// so stop polling the listener for a while instead of spinning
			if (!transient(lastError()))
				acceptResumes = Clock::now() + std::chrono::milliseconds(100);
			return;
		}
		if (connections.size() >= kMaxConnections || !configureConnection(s))
		{
			closeSocket(s);
			continue;
		}
		connections.push_back(std::make_unique<Connection>(s, Clock::now() + std::chrono::milliseconds(options.headTimeoutMs)));
	}
}

void WebSocketServer::Impl::writeSome(Connection& c)
{
	const long long n = sendSome(c.fd, c.out.data() + c.outSent, c.backlog());
	if (n < 0)
	{
		if (!transient(lastError()))
			die(c);
		return;
	}
	c.outSent += static_cast<size_t>(n);
	if (!c.backlog())
	{
		c.out.clear();
		c.outSent = 0;
		c.controlQueued = 0;
		shrink(c.out);
	}
	else if (c.outSent >= kReadChunk && c.outSent >= c.backlog())
	{
		c.out.erase(0, c.outSent);
		c.outSent = 0;
	}
}

void WebSocketServer::Impl::readSome(Connection& c)
{
	const long long n = recvSome(c.fd, readBuffer.data(), readBuffer.size());
	if (n == 0)
	{
		die(c);
		return;
	}
	if (n < 0)
	{
		if (!transient(lastError()))
			die(c);
		return;
	}
	if (c.state == Connection::Closing)
		return;
	const size_t got = static_cast<size_t>(n);
	c.in.append(readBuffer.data(), got);
	if (c.state == Connection::Handshake)
		handleHandshake(c, got);
	if (c.state == Connection::Open)
		handleFrames(c);
}

void WebSocketServer::Impl::handleHandshake(Connection& c, size_t got)
{
	// only the new bytes and the three before them can complete the end
	const size_t from = c.in.size() > got + 3 ? c.in.size() - got - 3 : 0;
	const size_t end = c.in.find("\r\n\r\n", from);
	if (end == std::string::npos ? c.in.size() > kMaxRequestHead : end + 4 > kMaxRequestHead)
	{
		respond(c, 431, "The request head is over " + std::to_string(kMaxRequestHead) + " bytes.\n");
		return;
	}
	if (end == std::string::npos)
		return;

	HttpRequest request;
	if (!parseRequest(c.in.substr(0, end), request))
	{
		respond(c, 400, "Malformed request.\n");
		return;
	}
	std::string host;
	std::string origin;
	const int hosts = request.find("host", host);
	const int origins = request.find("origin", origin);
	if (hosts > 1 || origins > 1)
	{
		respond(c, 400, "More than one Host or Origin header.\n");
		return;
	}
	if (hosts == 0 || !allowedHost(host, port))
	{
		const std::string p = std::to_string(port);
		respond(c, 403, "Host must be localhost:" + p + ", 127.0.0.1:" + p + " or [::1]:" + p + ".\n");
		return;
	}
	if (!allowedOrigin(origin, options.allowHostedFrontend))
	{
		respond(c, 403, "Only the DevTools frontend may connect from a browser.\n");
		return;
	}
	if (request.method != "GET")
	{
		respond(c, 405, "Only GET.\n", "text/plain; charset=UTF-8", "Allow: GET\r\n");
		return;
	}
	const std::string path = request.target.substr(0, request.target.find('?'));
	if (path != wsPath)
	{
		serveGet(c, path);
		return;
	}

	std::string upgrade;
	std::string connection;
	std::string version;
	std::string key;
	if (request.find("upgrade", upgrade) != 1 || !listsToken(upgrade, "websocket") ||
		request.find("connection", connection) != 1 || !listsToken(connection, "upgrade"))
	{
		respond(c, 400, "Not a WebSocket upgrade.\n");
		return;
	}
	if (request.find("sec-websocket-version", version) != 1 || version != "13")
	{
		respond(c, 426, "WebSocket version 13 only.\n", "text/plain; charset=UTF-8", "Sec-WebSocket-Version: 13\r\n");
		return;
	}
	if (request.find("sec-websocket-key", key) != 1 || !validKey(key))
	{
		respond(c, 400, "Missing or malformed Sec-WebSocket-Key.\n");
		return;
	}

	// what follows the head may already be the first frames
	c.in.erase(0, end + 4);
	c.out += "HTTP/1.1 101 Switching Protocols\r\n"
		"Upgrade: websocket\r\n"
		"Connection: Upgrade\r\n"
		"Sec-WebSocket-Accept: " + webSocketAccept(key) + "\r\n\r\n";
	c.state = Connection::Open;
	std::lock_guard<std::mutex> lock(mutex);
	do
	{
		c.conn = nextConn;
		nextConn = nextConn == INT_MAX ? 1 : nextConn + 1;
	} while (openConns.count(c.conn));
	openConns.emplace(c.conn, c.backlog());
	pushLocked(Incoming::Opened, c.conn, std::string());
}

void WebSocketServer::Impl::serveGet(Connection& c, const std::string& path)
{
	std::string body;
	try
	{
		if (options.httpGet)
			body = options.httpGet(path);
	}
	catch (...)
	{
		respond(c, 500, "httpGet failed.\n");
		return;
	}
	if (body.empty())
		respond(c, 404, "Not found.\n");
	else
		respond(c, 200, body, "application/json; charset=UTF-8");
}

void WebSocketServer::Impl::respond(Connection& c, int status, const std::string& body,
	const char* contentType, const std::string& extraHeaders)
{
	c.out += "HTTP/1.1 " + std::to_string(status) + " " + reasonPhrase(status) + "\r\n"
		"Content-Type: " + contentType + "\r\n"
		"Content-Length: " + std::to_string(body.size()) + "\r\n"
		"Connection: close\r\n" + extraHeaders + "\r\n" + body;
	enterClosing(c);
}

void WebSocketServer::Impl::handleFrames(Connection& c)
{
	size_t pos = 0;
	while (c.state == Connection::Open && !c.dead && c.in.size() - pos >= 2)
	{
		const unsigned char* p = reinterpret_cast<const unsigned char*>(c.in.data()) + pos;
		const size_t available = c.in.size() - pos;
		const bool fin = (p[0] & 0x80) != 0;
		const int opcode = p[0] & 0x0f;
		const bool control = (opcode & 0x08) != 0;
		uint64_t length = p[1] & 0x7fu;

		// what the first two bytes already show
		if ((p[0] & 0x70) || !(p[1] & 0x80))
		{
			closeWith(c, closeCode(1002));	// RSV bits without an extension; not masked
			break;
		}
		if (control && (opcode > 10 || !fin || length > 125))
		{
			closeWith(c, closeCode(1002));
			break;
		}
		if (!control && opcode == 2)
		{
			closeWith(c, closeCode(1003));
			break;
		}
		// opcode 0 continues a message, 1 begins one
		if (!control && (opcode > 2 || (opcode == 0) != c.inMessage))
		{
			closeWith(c, closeCode(1002));
			break;
		}

		size_t header = 2;
		if (length == 126)
		{
			if (available < 4)
				break;
			length = (static_cast<uint64_t>(p[2]) << 8) | p[3];
			header = 4;
		}
		else if (length == 127)
		{
			if (available < 10)
				break;
			length = 0;
			for (size_t i = 2; i < 10; ++i)
				length = (length << 8) | p[i];
			header = 10;
			if (length >> 63)
			{
				closeWith(c, closeCode(1002));
				break;
			}
		}
		// the message's size, fragments together, before the payload is read
		if (!control && length > options.maxMessage - c.message.size())
		{
			closeWith(c, closeCode(1009));
			break;
		}
		header += 4;	// the mask
		if (available < header || available - header < length)
			break;

		const size_t size = static_cast<size_t>(length);
		const unsigned char* mask = p + header - 4;
		const unsigned char* data = p + header;
		pos += header + size;
		if (!control)
		{
			const size_t old = c.message.size();
			c.message.resize(old + size);
			for (size_t i = 0; i < size; ++i)
				c.message[old + i] = static_cast<char>(data[i] ^ mask[i & 3]);
			c.inMessage = !fin;
			if (fin)
				finishMessage(c);
			continue;
		}

		std::string payload(size, '\0');
		for (size_t i = 0; i < size; ++i)
			payload[i] = static_cast<char>(data[i] ^ mask[i & 3]);
		if (opcode == 9)
		{
			// a peer that pings and reads nothing is dropped
			std::string pong = serverFrame(10, payload);
			c.controlQueued += pong.size();
			if (c.controlQueued > kMaxControlBacklog)
				die(c);
			else
				queueOut(c, pong);
		}
		else if (opcode == 8)
		{
			// echo a valid code (none for an empty body); 1002 for a code
			// a peer may not send, 1007 for a reason that is not UTF-8
			const int code = size >= 2 ? ((payload[0] & 0xff) << 8) | (payload[1] & 0xff) : 0;
			if (size == 0)
				closeWith(c, std::string());
			else if (size == 1 || !validCloseCode(code))
				closeWith(c, closeCode(1002));
			else if (!validUtf8(payload.substr(2)))
				closeWith(c, closeCode(1007));
			else
				closeWith(c, payload.substr(0, 2));
		}
		// a pong (10) answers nothing
	}
	if (c.state == Connection::Open && !c.dead)
	{
		c.in.erase(0, pos);
		shrink(c.in);
	}
}

void WebSocketServer::Impl::finishMessage(Connection& c)
{
	if (!validUtf8(c.message))
	{
		closeWith(c, closeCode(1007));
		return;
	}
	std::string text;
	text.swap(c.message);
	std::lock_guard<std::mutex> lock(mutex);
	pushLocked(Incoming::Message, c.conn, std::move(text));
}

void WebSocketServer::Impl::closeWith(Connection& c, const std::string& body)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		leaveOpenLocked(c, true);
	}
	c.out += serverFrame(8, body);
	enterClosing(c);
}

void WebSocketServer::Impl::enterClosing(Connection& c)
{
	c.state = Connection::Closing;
	c.in.clear();
	shrink(c.in);
	std::string().swap(c.message);
	c.inMessage = false;
	c.deadline = Clock::now() + std::chrono::milliseconds(kCloseTimeoutMs);
}

void WebSocketServer::Impl::queueOut(Connection& c, std::string& bytes)
{
	if (c.out.empty())
	{
		c.out.swap(bytes);
		c.outSent = 0;
	}
	else
		c.out += bytes;
}

void WebSocketServer::Impl::die(Connection& c)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		leaveOpenLocked(c, false);
	}
	c.dead = true;
}

void WebSocketServer::Impl::takeOutgoingLocked()
{
	// send() found these holding too much the peer has not read
	for (int conn : dropping)
		if (Connection* c = findOpen(conn))
		{
			leaveOpenLocked(*c, false);
			c->dead = true;
		}
	dropping.clear();

	for (const auto& c : connections)
	{
		if (c->dead || !c->conn)
			continue;
		const auto pending = outgoing.find(c->conn);
		if (pending != outgoing.end())
		{
			queueOut(*c, pending->second);
			outgoing.erase(pending);
		}
		// what send() counts against kMaxBacklog from now on
		const auto account = openConns.find(c->conn);
		if (account != openConns.end())
			account->second = c->backlog();
	}
	outgoing.clear();	// none of it has an open connection left
}

void WebSocketServer::Impl::pushLocked(Incoming::Kind kind, int conn, std::string text)
{
	incomingBytes += text.size() + sizeof(Incoming);
	Incoming event;
	event.kind = kind;
	event.conn = conn;
	event.text = std::move(text);
	incoming.push_back(std::move(event));
}

void WebSocketServer::Impl::leaveOpenLocked(Connection& c, bool keepPending)
{
	if (c.conn == 0)
		return;
	const auto pending = outgoing.find(c.conn);
	if (pending != outgoing.end())
	{
		// what the host sent before the close goes out before it
		if (keepPending)
			c.out += pending->second;
		outgoing.erase(pending);
	}
	openConns.erase(c.conn);
	pushLocked(Incoming::Closed, c.conn, std::string());
	c.conn = 0;
}

Connection* WebSocketServer::Impl::findOpen(int conn)
{
	for (const auto& c : connections)
		if (c->conn == conn && !c->dead)
			return c.get();
	return nullptr;
}

WebSocketServer::WebSocketServer()
	: m_impl(std::make_unique<Impl>())
{
}

WebSocketServer::~WebSocketServer()
{
	stop();
}

bool WebSocketServer::start(const Options& options, std::string& error)
{
	Impl& m = *m_impl;
	if (m.thread.joinable())
	{
		error = "the server already runs, on port " + std::to_string(m.port);
		return false;
	}
	if (options.port < 0 || options.port > 65535)
	{
		error = "port " + std::to_string(options.port) + " is out of range";
		return false;
	}
	if (options.maxMessage == 0 || options.headTimeoutMs <= 0)
	{
		error = "maxMessage and headTimeoutMs must be at least 1";
		return false;
	}
	if (!validToken(options.token))
	{
		error = "the token may hold only letters, digits and - . _ ~";
		return false;
	}

	m.options = options;
	m.wsPath = options.token.empty() ? "/0" : "/" + options.token + "/0";
	m.acceptResumes = Clock::time_point();
	m.readBuffer.resize(kReadChunk);
	{
		// a new run: nothing of the last one is left to poll
		std::lock_guard<std::mutex> lock(m.mutex);
		m.stopping = false;
		m.incoming.clear();
		m.incomingBytes = 0;
		m.readPaused = false;
		m.openConns.clear();
		m.outgoing.clear();
		m.dropping.clear();
		if (!m.openSockets(error))
			return false;
	}
	m.running = true;
	try
	{
		m.thread = std::thread([&m] { m.run(); });
	}
	catch (const std::system_error& e)
	{
		m.running = false;
		error = std::string("cannot start the server thread: ") + e.what();
		std::lock_guard<std::mutex> lock(m.mutex);
		m.closeSockets();
		return false;
	}
	return true;
}

int WebSocketServer::port() const
{
	return m_impl->port;
}

bool WebSocketServer::running() const
{
	return m_impl->running;
}

void WebSocketServer::stop()
{
	Impl& m = *m_impl;
	if (!m.thread.joinable())
		return;
	{
		std::lock_guard<std::mutex> lock(m.mutex);
		m.stopping = true;
		m.wakeLocked();
	}
	m.thread.join();
	std::lock_guard<std::mutex> lock(m.mutex);
	m.closeSockets();
}

bool WebSocketServer::send(int conn, const std::string& text)
{
	Impl& m = *m_impl;
	{
		std::lock_guard<std::mutex> lock(m.mutex);
		if (!m.openConns.count(conn))
			return false;
	}
	std::string bytes = serverFrame(1, text);	// outside the lock
	std::lock_guard<std::mutex> lock(m.mutex);
	auto account = m.openConns.find(conn);
	if (account == m.openConns.end())
		return false;

	// A peer that reads nothing is dropped, rather than held in memory:
	// this conn past kMaxBacklog, or whichever conn holds the most when
	// all of them together pass kMaxTotalBacklog.
	auto drop = m.openConns.end();
	if (account->second > kMaxBacklog)
		drop = account;
	else
	{
		size_t total = 0;
		for (auto it = m.openConns.begin(); it != m.openConns.end(); ++it)
		{
			total += it->second;
			if (drop == m.openConns.end() || it->second > drop->second)
				drop = it;
		}
		if (total <= kMaxTotalBacklog)
			drop = m.openConns.end();
	}
	if (drop != m.openConns.end())
	{
		const bool self = drop == account;
		m.dropping.push_back(drop->first);
		m.openConns.erase(drop);
		m.wakeLocked();
		if (self)
			return false;
	}

	// the thread takes every conn's bytes at once: one wake is enough
	const bool wake = m.outgoing.empty();
	account->second += bytes.size();
	std::string& queued = m.outgoing[conn];
	if (queued.empty())
		queued.swap(bytes);
	else
		queued += bytes;
	if (wake)
		m.wakeLocked();
	return true;
}

std::vector<WebSocketServer::Incoming> WebSocketServer::poll()
{
	Impl& m = *m_impl;
	std::vector<Incoming> taken;
	std::lock_guard<std::mutex> lock(m.mutex);
	taken.swap(m.incoming);
	m.incomingBytes = 0;
	if (m.readPaused)
	{
		m.readPaused = false;
		m.wakeLocked();
	}
	return taken;
}

}
