#pragma once
// Private to guidevtools: the DevTools' insides. It owns the server, the
// sessions and the loopback, and the handlers of every domain reach the GUI
// and the other connections through it.

#include "devtools.h"
#include "session.h"
#include "websocket_server.h"

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace gui::devtools
{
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
		/// Whether the automation is the system's still: a detached one
		/// runs no steps and checks no waits.
		bool attached() const;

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

		/// The highest node id handed out (Command::nodeId notes each).
		int highestNodeId() const { return m_highestNodeId; }
		void noteNodeId(int id);

		/// GameGUI.exit asks the host to quit with code;
		/// DevTools::exitRequested reads it.
		void requestExit(int code);
		bool exitRequested(int& code) const;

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
		int m_highestNodeId = 0;
		bool m_exitRequested = false;
		int m_exitCode = 0;

		std::map<int, std::unique_ptr<Session>> m_sessions;
		std::vector<WebSocketServer::Incoming> m_loopbackIn;
		std::map<int, std::vector<std::string>> m_loopbackOut;
		int m_nextLoopback = -1;

		// last: stopped first, before what its httpGet reads goes
		WebSocketServer m_server;
	};
}
