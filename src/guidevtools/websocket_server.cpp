#include "websocket_server.h"

#include "base64.h"
#include "sha1.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#endif

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>
#include <utility>

namespace gui::devtools
{

namespace
{
	using Clock = std::chrono::steady_clock;

	// The few socket calls that differ between Winsock and POSIX.
#ifdef _WIN32
	using Socket = SOCKET;
	using PollFd = WSAPOLLFD;
	const Socket kNoSocket = INVALID_SOCKET;

	int pollSockets(PollFd* fds, size_t count, int timeoutMs)
	{
		return WSAPoll(fds, static_cast<ULONG>(count), timeoutMs);
	}

	void closeSocket(Socket s)
	{
		closesocket(s);
	}

	int lastError()
	{
		return WSAGetLastError();
	}

	/// The call would block, or a signal broke it: try again later.
	bool transient(int error)
	{
		return error == WSAEWOULDBLOCK || error == WSAEINTR;
	}

	bool setNonBlocking(Socket s)
	{
		u_long on = 1;
		return ioctlsocket(s, static_cast<long>(FIONBIO), &on) == 0;
	}

	long long sendSome(Socket s, const char* data, size_t size)
	{
		return ::send(s, data, static_cast<int>(std::min<size_t>(size, INT_MAX)), 0);
	}

	long long recvSome(Socket s, char* data, size_t size)
	{
		return ::recv(s, data, static_cast<int>(std::min<size_t>(size, INT_MAX)), 0);
	}

	void shutdownWrite(Socket s)
	{
		shutdown(s, SD_SEND);
	}

	bool setOption(Socket s, int level, int name, int value)
	{
		return setsockopt(s, level, name, reinterpret_cast<const char*>(&value), static_cast<int>(sizeof(value))) == 0;
	}
#else
	using Socket = int;
	using PollFd = pollfd;
	const Socket kNoSocket = -1;

	int pollSockets(PollFd* fds, size_t count, int timeoutMs)
	{
		return ::poll(fds, static_cast<nfds_t>(count), timeoutMs);
	}

	void closeSocket(Socket s)
	{
		::close(s);
	}

	int lastError()
	{
		return errno;
	}

	/// The call would block, or a signal broke it: try again later.
	bool transient(int error)
	{
#if EAGAIN != EWOULDBLOCK
		if (error == EWOULDBLOCK)
			return true;
#endif
		return error == EAGAIN || error == EINTR;
	}

	bool setNonBlocking(Socket s)
	{
		const int flags = fcntl(s, F_GETFL, 0);
		return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
	}

	// A write to a peer that went away fails with EPIPE instead of raising
	// SIGPIPE, which would end the host: MSG_NOSIGNAL on Linux, the
	// SO_NOSIGPIPE socket option (configureConnection) on Apple platforms.
#if defined(MSG_NOSIGNAL)
	const int kSendFlags = MSG_NOSIGNAL;
#else
	const int kSendFlags = 0;
#endif

	long long sendSome(Socket s, const char* data, size_t size)
	{
		return ::send(s, data, size, kSendFlags);
	}

	long long recvSome(Socket s, char* data, size_t size)
	{
		return ::recv(s, data, size, 0);
	}

	void shutdownWrite(Socket s)
	{
		shutdown(s, SHUT_WR);
	}

	bool setOption(Socket s, int level, int name, int value)
	{
		return setsockopt(s, level, name, &value, static_cast<socklen_t>(sizeof(value))) == 0;
	}
#endif

	std::string errorText(int error)
	{
		return std::system_category().message(error);
	}

	sockaddr_in loopback(int port)
	{
		sockaddr_in addr{};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(static_cast<uint16_t>(port));
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		return addr;
	}

	bool configureConnection(Socket s)
	{
		if (!setNonBlocking(s))
			return false;
#if defined(SO_NOSIGPIPE)
		setOption(s, SOL_SOCKET, SO_NOSIGPIPE, 1);
#endif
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
	/// DevTools frontend's own.
	bool allowedOrigin(const std::string& origin)
	{
		return origin.empty() || origin == "devtools://devtools" || origin.compare(0, 18, "chrome-devtools://") == 0;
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
	// ends; the server thread only reads them.
	Options options;
	std::string wsPath;
	int port = 0;
	Socket listener = kNoSocket;
	std::thread thread;
#ifdef _WIN32
	bool wsaStarted = false;
#endif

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
	std::set<int> openConns;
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
	bool queueOut(Connection& c, std::string& bytes);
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
#ifdef _WIN32
	WSADATA wsa;
	if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
	{
		error = "WSAStartup failed";
		return false;
	}
	wsaStarted = true;
#endif
	listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (listener == kNoSocket)
		return failed(error, "cannot make a socket");
#ifdef _WIN32
	// Winsock's SO_REUSEADDR would let another socket take the port
	setOption(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
#else
	// listen again at once on a port whose old connections linger
	setOption(listener, SOL_SOCKET, SO_REUSEADDR, 1);
#endif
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
#ifdef _WIN32
	if (wsaStarted)
		WSACleanup();
	wsaStarted = false;
#endif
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
	for (;;)
	{
		bool paused = false;
		{
			std::lock_guard<std::mutex> lock(mutex);
			if (stopping)
				break;
			takeOutgoingLocked();
			paused = incomingBytes >= options.maxMessage;
			readPaused = paused;
		}

		// Read everything but WebSocket connections while the host lags
		// behind; write whatever waits; wake for the nearest deadline.
		const Clock::time_point now = Clock::now();
		int timeoutMs = -1;
		fds.clear();
		polled.clear();
		addPoll(fds, wakeSocket, POLLIN);
		const bool accepting = now >= acceptResumes;
		if (accepting)
			addPoll(fds, listener, POLLIN);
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

	// stopping: every connection the host knows open is Closed
	{
		std::lock_guard<std::mutex> lock(mutex);
		for (const auto& c : connections)
			leaveOpenLocked(*c, false);
		outgoing.clear();
	}
	for (const auto& c : connections)
		closeSocket(c->fd);
	connections.clear();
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
		connections.push_back(std::make_unique<Connection>(s, Clock::now() + std::chrono::milliseconds(kHeadTimeoutMs)));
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
	if (!allowedOrigin(origin))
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
	openConns.insert(c.conn);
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
			std::string pong = serverFrame(10, payload);
			if (!queueOut(c, pong))
				die(c);
		}
		else if (opcode == 8)
		{
			if (size == 1)
				closeWith(c, closeCode(1002));
			else
				closeWith(c, payload.substr(0, 2));	// echo the code, if any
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

bool WebSocketServer::Impl::queueOut(Connection& c, std::string& bytes)
{
	if (c.backlog() > kMaxBacklog)
		return false;
	if (c.out.empty())
	{
		c.out.swap(bytes);
		c.outSent = 0;
	}
	else
		c.out += bytes;
	return true;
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
	std::map<int, std::string> taken;
	taken.swap(outgoing);
	for (auto& entry : taken)
	{
		Connection* c = findOpen(entry.first);
		if (c && !queueOut(*c, entry.second))
		{
			// the peer reads nothing: drop it rather than hold its backlog
			leaveOpenLocked(*c, false);
			c->dead = true;
		}
	}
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
	if (options.maxMessage == 0)
	{
		error = "maxMessage must be at least 1";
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
		std::lock_guard<std::mutex> lock(m.mutex);
		m.stopping = false;
		m.incomingBytes = 0;
		m.readPaused = false;
		if (!m.openSockets(error))
			return false;
	}
	try
	{
		m.thread = std::thread([&m] { m.run(); });
	}
	catch (const std::system_error& e)
	{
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
	if (!m.openConns.count(conn))
		return false;
	// the thread takes every conn's bytes at once: one wake is enough
	const bool wake = m.outgoing.empty();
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
