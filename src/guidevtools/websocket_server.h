#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gui::devtools
{
	/// The Sec-WebSocket-Accept value for a client's Sec-WebSocket-Key
	/// (RFC 6455, section 4.2.2).
	std::string webSocketAccept(const std::string& key);

	/// A small HTTP/1.1 and WebSocket (RFC 6455) server for the DevTools
	/// target. It listens on 127.0.0.1 only and runs on one background
	/// thread; the host's thread takes what arrived with poll() and answers
	/// with send().
	///
	/// Every HTTP request must name this server in its Host header:
	/// localhost:<port>, 127.0.0.1:<port> or [::1]:<port>; any other Host,
	/// or none, gets 403 (a page that rebinds its DNS name to 127.0.0.1
	/// reads nothing). A request whose Origin header is present and not
	/// empty gets 403 unless the Origin is devtools://devtools or starts
	/// with chrome-devtools:// (a web page in the user's browser can neither
	/// connect nor read /json). An empty Origin counts as none: Chrome's
	/// chrome://inspect connects without one.
	///
	/// GET on the WebSocket path, "/0", or "/<token>/0" with a token,
	/// upgrades the connection. GET on any other path asks httpGet, which
	/// runs on the server thread: its text is the 200 response's JSON body;
	/// an empty text, or no httpGet, is a 404. The query string is not part
	/// of the path. Every plain HTTP response closes its connection.
	///
	/// Status codes: 400 a malformed request, or a GET on the WebSocket path
	/// that is not a valid upgrade; 403 Host or Origin; 404 no such path;
	/// 405 a method other than GET; 426 a Sec-WebSocket-Version other than
	/// 13; 431 a request head over kMaxRequestHead; 500 httpGet threw.
	///
	/// WebSocket: text messages, fragmented or not, ping (answered with
	/// pong) and close. A client's close gets a close back with the same
	/// code, or with no body when the client's had none. The server closes
	/// the connection with
	/// - 1002 for a frame the client did not mask, RSV bits set, an unknown
	///   opcode, a control frame over 125 bytes or fragmented, a
	///   continuation with no message begun, a new message inside a
	///   fragmented one, a 64-bit length with its top bit set, a close
	///   frame with a 1-byte body, or a close code a peer may not send
	///   (only 1000-1003, 1007-1014 and 3000-4999 may come);
	/// - 1003 for a binary message;
	/// - 1007 for a text message or a close reason that is not valid UTF-8;
	/// - 1009 for a message over Options::maxMessage, fragments counted
	///   together, found from the frame header before the payload is read.
	/// After its close frame or an HTTP response the server sends nothing
	/// more, reads and drops what still arrives until the peer closes or
	/// kCloseTimeoutMs passes, then closes the socket.
	///
	/// Limits against broken or hostile peers, besides maxMessage: request
	/// heads of kMaxRequestHead bytes, sent within Options::headTimeoutMs
	/// of connecting; at most kMaxConnections connections (more are closed
	/// as they come). A peer that reads nothing is dropped without a close
	/// frame, and the host hears Closed: once it holds over kMaxBacklog
	/// bytes unsent (send() then returns false), once it holds the most and
	/// all peers together hold over kMaxTotalBacklog, or once the pongs to
	/// its pings pass kMaxControlBacklog while its output waits. While the
	/// messages poll() has not taken add up to maxMessage bytes or more,
	/// the server stops reading WebSocket connections, so TCP holds the
	/// peers back until the host catches up. An open WebSocket may stay
	/// idle as long as it likes: a DevTools frontend does.
	///
	/// Should the listening or the wake-up socket fail, the server thread
	/// ends as stop() would end it: every open connection gets Closed and
	/// send() returns false. stop() still has to be called.
	///
	/// start, stop and poll belong to one thread (the host's); send may be
	/// called from any thread.
	class WebSocketServer
	{
	public:
		static constexpr size_t kMaxRequestHead = 16 * 1024;
		static constexpr int kHeadTimeoutMs = 10000;
		static constexpr int kCloseTimeoutMs = 5000;
		static constexpr int kStopFlushMs = 1000;
		static constexpr size_t kMaxConnections = 64;
		static constexpr size_t kMaxBacklog = 64 * 1024 * 1024;
		static constexpr size_t kMaxTotalBacklog = 256 * 1024 * 1024;
		static constexpr size_t kMaxControlBacklog = 1024 * 1024;

		struct Options
		{
			/// 0 lets the system pick a free port; port() tells which.
			int port = 9223;
			/// when set, the WebSocket path is "/<token>/0"
			std::string token;
			/// the largest message a client may send, in bytes
			size_t maxMessage = 16777216;
			/// the body for GET <path> (see above)
			std::function<std::string(const std::string& path)> httpGet;
			/// how long a new connection has for its request head
			int headTimeoutMs = kHeadTimeoutMs;
			/// accept the Origin https://chrome-devtools-frontend.appspot.com,
			/// the frontend Google hosts: off by default, as any page of that
			/// site could then reach the server
			bool allowHostedFrontend = false;
		};

		/// What happened on a WebSocket connection. Every Opened is followed
		/// by one Closed for the same conn, at the latest when stop() runs.
		struct Incoming
		{
			enum Kind { Opened, Message, Closed } kind = Message;
			int conn = 0;
			/// the message, for Message
			std::string text;
		};

		WebSocketServer();
		~WebSocketServer();
		WebSocketServer(const WebSocketServer&) = delete;
		WebSocketServer& operator=(const WebSocketServer&) = delete;

		/// Binds 127.0.0.1:<port> and starts the server thread. False, with
		/// the reason in error, when the port is taken or out of range, an
		/// option is out of range, or the server already runs. Events of an
		/// earlier run that poll() did not take are dropped.
		bool start(const Options& options, std::string& error);
		/// The port it listens on while it runs, else 0. A thread that
		/// ended on its own leaves it set until stop().
		int port() const;
		/// Whether the server thread runs: from a start() that succeeded
		/// until stop(), or until the thread ended on its own because its
		/// listening or wake-up socket broke. Then nobody can connect, and
		/// the connections it had are Closed.
		bool running() const;
		/// Stops taking connections, writes what the host queued (send)
		/// before the call, for kStopFlushMs at most in all, then closes
		/// every connection and the listening socket and joins the thread.
		/// A reply sent just before the stop reaches a peer that reads it;
		/// a peer that reads nothing holds the stop up kStopFlushMs. The
		/// destructor calls it.
		void stop();
		/// Queues text as one text message to conn. False when conn is not
		/// an open WebSocket connection (closed, closing or never opened),
		/// or holds over kMaxBacklog bytes its peer has not read: then the
		/// server drops it and poll() reports Closed.
		bool send(int conn, const std::string& text);
		/// Takes what arrived since the last call, in order.
		std::vector<Incoming> poll();

	private:
		struct Impl;
		std::unique_ptr<Impl> m_impl;
	};
}
