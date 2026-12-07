#pragma once
// Private to guidevtools: the DevTools' insides. It owns the server, the
// sessions and the loopback, and the handlers of every domain reach the GUI
// and the other connections through it.

#include "devtools.h"
#include "session.h"
#include "websocket_server.h"

#include "guilib/src/properties.h"

#include <cstddef>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gui::devtools
{
	class Core;

	/// The DOM domain's side of the GUI's changes (domain_dom.cpp): it
	/// keeps each connection's copy of the tree (Session::document) in
	/// step. A window that joins, leaves or moves under a node whose
	/// children a copy holds is inserted or removed there
	/// (childNodeInserted, childNodeRemoved; a move is both); under a node
	/// it holds without its children, the count changes
	/// (childNodeCountUpdated); elsewhere nothing is sent. Attributes are
	/// compared with what each copy was told. When the document's child
	/// goes (System::reset drops the root window), every copy goes and
	/// the connections that enabled DOM hear documentUpdated.
	class DomEvents : public TreeObserver
	{
	public:
		explicit DomEvents(Core& core) : m_core(core) {}

		void childAdded(WindowBase& parent, WindowBase& child, size_t index) override;
		void childRemoved(WindowBase& parent, WindowBase& child) override;
		void childMoved(WindowBase& parent, WindowBase& child, size_t index) override;
		void destroyed(WindowBase& wnd) override;

		/// The attributes of every node a copy holds, compared with what
		/// it was told: attributeModified and attributeRemoved for what
		/// changed. Once per update(); the attributes of one window are
		/// read once however many copies hold it.
		void compareAttributes();
		/// The same for wnd alone, at once: after a property edit made
		/// through the protocol.
		void compareAttributes(WindowBase& wnd);

	private:
		Core& m_core;
	};

	/// wnd's node id, after the path from the document down to it went into
	/// session's copy of the tree (DOM.setChildNodes for each window on the
	/// way whose children the copy lacks), so that the frontend can find
	/// the node by its id. With no copy, or for a window out of the root
	/// window's tree, the id alone. (domain_dom.cpp)
	int pushNodePath(Core& core, Session& session, WindowBase& wnd);

	/// Sets wnd's properties from text, in order (a property named in any
	/// letter case): those whose text is already the value are left alone.
	/// When one is refused, those set before it are put back and it throws
	/// kServerError, "<Property> does not take "<value>": it stays
	/// "<text>""; a name wnd has no property for throws before anything is
	/// set. Once any changed, the connections hear of it: attributeModified
	/// (DOM) and styleSheetChanged (CSS). (domain_css.cpp)
	void setProperties(Core& core, WindowBase& wnd, const std::vector<std::pair<std::string, std::string>>& values);

	/// The properties of a window's class, the base classes' too, in the
	/// order a PropertyList shows them: by name, letter case aside.
	/// (domain_css.cpp)
	std::vector<const props::property*> propertiesOf(const props::object_ref& obj);

	/// A part of the frame in GUI units, as the DOM's boxes are: a
	/// screenshot's clip. Unset, the whole frame.
	struct Clip
	{
		bool set = false;
		double x = 0;
		double y = 0;
		double width = 0;
		double height = 0;
	};

	/// Defers cmd's reply and asks the host for the next frame it draws in
	/// full (Automation::captureFrame). The reply is a base64 PNG of the
	/// frame, or of the clip's part of it at the renderer's pixel scale
	/// read when the frame comes: {data}, and {data, width, height} (the
	/// PNG's pixels) when sized. It goes out once, else as -32000: "the
	/// host could not read the frame back", "the clip holds no pixel of
	/// the <w>x<h> frame", "the host dropped the frame" (it let go of the
	/// callback uncalled), "this host cannot capture frames"; a capture
	/// hook that throws has execute() send what it threw. Screenshots of
	/// the Page domain and the GameGUI domain alike. (domain_page.cpp)
	void replyWithFrame(Command& cmd, const Clip& clip, bool sized);

	/// A connection closed: the inspect mode it asked for ends unless
	/// another asked too, and the highlight it set goes. (domain_overlay.cpp)
	void overlayClosed(Core& core, Session& session);

	/// A connection closed: the fingers it holds down are taken away
	/// (touch_cancelled), so that the system hears them end and takes the
	/// next finger, and the keys it sent down go up, so that no modifier
	/// stays held for the user. In lockstep it all runs one step.
	/// (domain_input.cpp)
	void inputClosed(Core& core, Session& session);

	/// A connection that closed: the states it forced
	/// (CSS.forcePseudoState) go, and each window keeps the other
	/// connections' alone. (domain_css.cpp)
	void forcedStatesClosed(Core& core, Session& session);

	/// A connection that closed: the Luau values it held go.
	/// (domain_runtime.cpp)
	void objectsClosed(Core& core, Session& session);

	/// Each update: sends the screencast frames encoded since, and asks
	/// for the next where one is due. (domain_page.cpp)
	void screencastUpdate(Core& core);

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
		/// "gamegui://<title>": the target's URL in /json/list, the page's
		/// frame's, and the origin of its execution context.
		std::string pageUrl() const;
		std::string httpGet(const std::string& path) const;
		void update();

		int openLoopback();
		void sendLoopback(int conn, const std::string& message);
		std::vector<std::string> takeLoopback(int conn);
		void closeLoopback(int conn);

		/// Sends message to conn; dropped when conn is closed.
		void send(int conn, const json& message);
		/// Sends an event to session alone, whatever it enabled.
		void event(Session& session, const std::string& method, const json& params);
		/// Sends the event to every connection that enabled domain.
		void emit(const std::string& domain, const std::string& method, const json& params);
		/// The Console's lines kept for a connection that enables their
		/// domain later: the last of each domain's, at most this many and
		/// this many bytes of their events. A line over the bytes is not
		/// kept. The bytes stay well under what one connection may be sent
		/// unread (WebSocketServer::kMaxBacklog).
		static constexpr size_t kConsoleLines = 1000;
		static constexpr size_t kConsoleBytes = 8 * 1024 * 1024;
		/// Sends session the lines of domain's console events that came
		/// before, oldest first: Log.entryAdded for Log,
		/// Runtime.consoleAPICalled for Runtime.
		void replayConsole(Session& session, const std::string& domain);
		/// Forgets domain's console lines: the Console's clear button.
		void clearConsole(const std::string& domain);
		/// The reply a handler deferred: sent the first time only.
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

		/// wnd's node id, noted as handed out (highestNodeId). The one way
		/// an id goes into a reply or an event.
		int nodeId(WindowBase& wnd);
		/// The highest node id handed out (nodeId notes each).
		int highestNodeId() const { return m_highestNodeId; }
		void noteNodeId(int id);

		/// conn's session; null once it closed.
		Session* findSession(int conn)
		{
			const auto it = m_sessions.find(conn);
			return it == m_sessions.end() ? nullptr : it->second.get();
		}

		/// Calls f with each open connection's session, in the order of
		/// their ids. f must not open or close connections.
		template <class F>
		void forEachSession(F f)
		{
			for (auto& entry : m_sessions)
				f(*entry.second);
		}

		DomEvents& dom() { return m_dom; }

		/// Lives as long as this Core: a callback that may come after it is
		/// gone (a host's frame) holds this and does nothing once it
		/// expired.
		std::weak_ptr<void> lifetime() const { return m_alive; }

		/// GameGUI.exit asks the host to quit with code;
		/// DevTools::exitRequested reads it.
		void requestExit(int code);
		bool exitRequested(int& code) const;

	private:
		void open(int conn);
		void receive(int conn, std::string text);
		void close(int conn);
		void pump(Session& session);
		// A connection that closed: the steps it asked for that have not
		// run are taken back (Automation::withdrawSteps).
		void withdrawSteps(const Session& gone);
		void sendText(int conn, const std::string& text);
		// the log listener's and the print listener's (domain_log.cpp,
		// domain_runtime.cpp)
		void logged(log::level level, const std::string& message);
		void printed(const std::string& text);
		// emit, and keeps the line for replayConsole
		void emitConsole(const std::string& domain, const std::string& method, const json& params);

		System& m_system;
		const DevToolsOptions m_options;
		std::unique_ptr<Automation> m_ownAutomation;
		Automation* m_automation = nullptr;
		int m_logListener = 0;
		int m_printListener = 0;
		// start() started the server, and update() has not seen its
		// thread end on its own since
		bool m_serverRunning = false;
		const std::shared_ptr<void> m_alive = std::make_shared<int>(0);
		// a connection switched the time from real to lockstep, and it
		// has not been put back since
		bool m_lockstepBySessions = false;
		int m_highestNodeId = 0;
		bool m_exitRequested = false;
		int m_exitCode = 0;

		std::map<int, std::unique_ptr<Session>> m_sessions;
		// each domain's last console lines, as the text of their events, and
		// the bytes of that text
		struct ConsoleLines
		{
			std::deque<std::string> events;
			size_t bytes = 0;
		};
		std::map<std::string, ConsoleLines> m_console;
		// a tree listener of the automation's from the constructor to the
		// destructor
		DomEvents m_dom{ *this };
		std::vector<WebSocketServer::Incoming> m_loopbackIn;
		std::map<int, std::vector<std::string>> m_loopbackOut;
		int m_nextLoopback = -1;

		// last: stopped first, before what its httpGet reads goes
		WebSocketServer m_server;
	};
}
