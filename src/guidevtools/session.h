#pragma once
// Private to guidevtools: a connection's state, what a method's handler is
// given, the table of methods, and the DevTools' insides (Core).

#include "devtools.h"
#include "websocket_server.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gui
{
	class WindowBase;
}

namespace gui::devtools
{
	using json = nlohmann::json;

	/// JSON-RPC error codes, as Chrome's backends use them.
	enum ErrorCode
	{
		kParseError = -32700,
		kInvalidRequest = -32600,
		kMethodNotFound = -32601,
		kInvalidParams = -32602,
		kInternalError = -32603,
		kServerError = -32000
	};

	/// Thrown by a handler: the command's reply is this error.
	struct ProtocolError
	{
		int code = kServerError;
		std::string message;
	};

	/// The text of a message or an HTTP body: compact JSON in which every
	/// byte that is not UTF-8 has become U+FFFD. It never throws on bytes,
	/// so text from the GUI (window names, log lines) goes in unchecked.
	/// Every message and every body is written here.
	std::string toText(const json& value);
	/// A reply carrying an error; with no id when id is null (a message
	/// that named none).
	json errorReply(const json& id, int code, const std::string& message);

	/// A connection: what it enabled and was given, and the commands it
	/// sent that have not run yet.
	struct Session
	{
		explicit Session(int connection) : conn(connection) {}

		const int conn;
		/// the domains it enabled ("Log", "DOM"): their events reach it
		std::set<std::string> domains;
		/// the node ids it was given (Command::nodeId)
		std::unordered_set<int> nodesSent;
		/// the automation's ids of the waits it started (Core::wait)
		std::set<int> waits;
		/// it asked for lockstep, and nobody asked for real time since
		bool lockstep = false;

		/// messages not run yet, and their bytes
		std::deque<std::string> queue;
		size_t queuedBytes = 0;
		/// A command asked for steps: its reply, held (null for one that
		/// answers later), goes out and the queue moves on once
		/// Automation::stepsRun() reaches stepsTarget.
		bool blocked = false;
		uint64_t stepsTarget = 0;
		json held;
	};

	class Core;

	/// A reply a handler sends later (Command::defer), through
	/// Core::answer or Core::answerError: to its connection, if it is
	/// still open.
	struct Later
	{
		int conn = 0;
		json id;
	};

	/// What a method's handler is given. A handler returns the command's
	/// result (null for {}), throws ProtocolError, or calls defer() and
	/// answers once through the Later it got; then what it returns is not
	/// used.
	///
	/// The params helpers read params checked: one of another type, or
	/// out of range, throws kInvalidParams naming the key. A key that is
	/// absent or null takes the fallback, or is an error where there is
	/// none.
	class Command
	{
	public:
		Command(Core& c, Session& s, const std::string& name, const json& id, const json& p);

		Core& core;
		Session& session;
		const std::string& method;
		const json& params;

		/// The domain of the method: "Log" for "Log.enable".
		std::string domain() const;

		bool has(const char* key) const;
		std::string string(const char* key) const;
		std::string string(const char* key, const std::string& fallback) const;
		long long integer(const char* key, long long min, long long max) const;
		long long integer(const char* key, long long fallback, long long min, long long max) const;
		double number(const char* key, double fallback, double min, double max) const;

		/// The live window the node id params[key] names. Throws
		/// kInvalidParams when it is not an int, and kServerError "node <id>
		/// no longer exists" for a window since destroyed, "no node with id
		/// <id>" for an id never handed out, and "node 1 is the document,
		/// not a window" for the document: a method that takes the document
		/// checks for it first. Input never goes to a Target built from
		/// anything else.
		WindowBase& window(const char* key = "nodeId") const;
		/// wnd's node id, noted as sent to this connection. The one way an
		/// id goes into a reply.
		int nodeId(WindowBase& wnd);

		/// The reply will come later: answer it through what this returns.
		Later defer();
		bool deferred() const { return m_deferred; }

	private:
		const json* find(const char* key) const;

		const json& m_id;
		bool m_deferred = false;
	};

	using Handler = json (*)(Command&);
	using Methods = std::unordered_map<std::string, Handler>;
	/// Every method gamegui answers, by its name ("Domain.method").
	const Methods& methods();

	/// Runs one message a connection sent: the reply to send, or null when
	/// the handler answers later. Never throws for anything the client
	/// sent: a message that does not parse gets -32700, one that is not a
	/// command -32600, an unknown method -32601.
	json execute(Core& core, Session& session, const std::string& text);

	/// The DevTools' insides. The handlers of every domain reach the GUI and
	/// the other connections through it.
	class Core
	{
	public:
		/// A connection's commands that wait while one it sent before is
		/// held may add up to this many bytes; more are refused at once.
		static constexpr size_t kMaxQueuedBytes = 64u * 1024u * 1024u;

		Core(System& sys, const DevToolsOptions& opts);
		~Core();
		Core(const Core&) = delete;
		Core& operator=(const Core&) = delete;

		System& system() { return m_system; }
		Automation& automation() { return *m_automation; }
		const DevToolsOptions& options() const { return m_options; }

		bool start(std::string& error);
		int port() const;
		/// "127.0.0.1:<port>/0", or "127.0.0.1:<port>/<token>/0"
		std::string socketAddress() const;
		std::string frontendUrl() const;
		std::string httpGet(const std::string& path) const;
		void update();

		int openLoopback();
		void sendLoopback(int conn, const std::string& message);
		std::vector<std::string> takeLoopback(int conn);
		void closeLoopback(int conn);

		/// Sends message to conn; dropped when conn is closed.
		void send(int conn, const json& message);
		/// Sends the event to every connection that enabled domain.
		void emit(const std::string& domain, const std::string& method, const json& params);
		/// The reply a handler deferred.
		void answer(const Later& later, const json& result);
		void answerError(const Later& later, int code, const std::string& message);

		/// Starts a wait the session owns: it is dropped, done uncalled,
		/// when the session closes. done is called once, when the wait
		/// ends. Returns the wait's id; 0, with the reason in why and done
		/// never called, for a wait the automation refuses (detached).
		int wait(Session& session, const WaitCondition& cond, unsigned timeoutFrames, WaitDone done, std::string& why);

		/// Lockstep, asked for by session: it holds the time until it closes
		/// or anyone asks for real time. Lockstep that the host set before
		/// is the host's, and stays when the session closes.
		void setLockstep(Session& session, float step);
		void setRealTime();

		/// The highest node id handed out (Command::nodeId).
		int highestNodeId = 0;
		/// GameGUI.exit
		bool exitRequested = false;
		int exitCode = 0;

	private:
		void open(int conn);
		void receive(int conn, std::string text);
		void close(int conn);
		void pump(Session& session);
		void sendText(int conn, const std::string& text);
		void logged(log::level level, const std::string& message);

		System& m_system;
		const DevToolsOptions m_options;
		std::unique_ptr<Automation> m_ownAutomation;
		Automation* m_automation = nullptr;
		int m_logListener = 0;
		// a connection switched the time from real to lockstep, and it
		// has not been put back since
		bool m_lockstepBySessions = false;

		std::map<int, std::unique_ptr<Session>> m_sessions;
		std::vector<WebSocketServer::Incoming> m_loopbackIn;
		std::map<int, std::vector<std::string>> m_loopbackOut;
		int m_nextLoopback = -1;

		// last: stopped first, before what its httpGet reads goes
		WebSocketServer m_server;
	};
}
