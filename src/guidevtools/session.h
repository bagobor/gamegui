#pragma once
// Private to guidevtools: a connection's state, what a method's handler is
// given, and the table of methods. The DevTools' insides are in core.h.

#include "guilib/src/color.h"
#include "guilib/src/vector.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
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
		/// the automation's ids of the waits it started (Core::wait)
		std::set<int> waits;
		/// it asked for lockstep, and nobody asked for real time since
		bool lockstep = false;

		// DOM (domain_dom.cpp). The connection's copy of the tree, as
		// Chrome's frontend keeps one: the tree and attribute events keep
		// it in step, and only nodes in it are named in events.

		/// it asked for the document (DOM.getDocument) and has not
		/// disabled DOM since, nor lost the document to System::reset
		/// (DOM.documentUpdated)
		bool document = false;
		/// the nodes its copy holds, each with the attributes it was last
		/// told: name and value in turn
		std::unordered_map<int, std::vector<std::string>> domNodes;
		/// the nodes whose children its copy holds; 1, the document, once
		/// it holds the root window
		std::unordered_set<int> domChildren;
		/// DOM.performSearch's results, node ids by search id: the last
		/// kMaxSearches only, so that a client that never discards them
		/// cannot hold the GUI's memory without bound
		static constexpr size_t kMaxSearches = 16;
		std::map<int, std::vector<int>> searches;
		int nextSearch = 1;

		// Overlay (domain_overlay.cpp)

		/// it asked for inspect mode (Overlay.setInspectMode searchForNode)
		/// and no node was picked since
		bool inspecting = false;
		/// the node it highlighted last (Overlay.highlightNode), 0 for none
		/// or once hidden, and the colours it asked for: put back when pick
		/// mode, which clears the highlight, ends
		int highlighted = 0;
		Color highlightFill, highlightBorder;

		// CSS (domain_css.cpp)

		/// the states it forced (CSS.forcePseudoState), State bits by node
		/// id; a window shows every connection's together
		std::map<int, unsigned short> forcedStates;

		// Runtime (domain_runtime.cpp)

		/// the id of the next exceptionDetails it is sent: each connection
		/// counts its own, from 1
		int nextException = 1;
		/// The values it holds, keyed by a session ID that is never reused.
		/// The group and registry ref let the session release a value.
		struct HeldObject
		{
			int ref;
			std::string group;
		};
		static constexpr size_t kMaxObjects = 10000;
		std::map<uint64_t, HeldObject> objects;
		uint64_t nextObjectId = 1;
		/// the ScriptSystem::generation the refs above belong to: after a
		/// reset they name nothing of this connection's
		unsigned objectGeneration = 0;

		// Page.startScreencast (domain_page.cpp)

		/// it asked for frames, and the limits of their size (0: none)
		bool screencast = false;
		int screencastMaxWidth = 0;
		int screencastMaxHeight = 0;
		int everyNthFrame = 1;
		/// frames it could have had since the last it got (everyNthFrame)
		int framesSkipped = 0;
		uint64_t countedVersion = 0;
		/// a frame was asked for and the host has not answered
		bool capturePending = false;
		/// the client has not acknowledged the last frame sent
		bool awaitingFrameAck = false;
		/// it got a frame, and the System::frameVersion of the last
		bool frameSent = false;
		uint64_t sentVersion = 0;
		/// a capture failed (answered not ok, dropped, or its encode threw)
		/// while the GUI showed this System::frameVersion: no next ask until
		/// the version moves, so a host that cannot capture is not asked
		/// every frame
		bool captureFailed = false;
		uint64_t failedVersion = 0;
		/// counts the captures asked for: an answer to an older one is not
		/// the frame waited for
		int screencastAsk = 0;
		/// the sessionId of the last frame sent
		int screencastFrameId = 0;
		/// the frame being encoded off the main thread, and its metadata;
		/// a session that goes waits for it
		std::future<std::string> encoding;
		uint64_t encodingVersion = 0;
		/// stop lets the old encode finish but drops its result
		bool discardEncoding = false;
		json encodingMetadata;

		// Input (domain_input.cpp, and GameGUI.touch in domain_gamegui.cpp)

		/// its fingers down, by their id, where each touched last (GUI
		/// units): taken away when it closes
		std::map<int, point> touches;
		/// the keys it sent down (Input.dispatchKeyEvent) and not up yet:
		/// up when it closes
		std::set<int> keysDown;
		/// Capture or drag started by a mouse press from this connection.
		uint64_t pointerGesture = 0;
		int pointerButton = -1;

		/// messages not run yet, and their bytes
		std::deque<std::string> queue;
		size_t queuedBytes = 0;
		/// A command asked for steps: its reply, held (null for one that
		/// answers later), goes out and the queue moves on once
		/// Automation::stepsRun() reaches stepsTarget. The command asked for
		/// the last stepsOwn of the steps up to stepsTarget: those not run
		/// when the connection closes are taken back (Core::close).
		bool blocked = false;
		uint64_t stepsTarget = 0;
		uint64_t stepsOwn = 0;
		json held;
	};

	class Core;

	/// A reply a handler sends later (Command::defer), through
	/// Core::answer or Core::answerError: to its connection, if it is
	/// still open. It goes once: an answer after the first is dropped.
	struct Later
	{
		int conn = 0;
		json id;
		/// set once it was answered, shared by its copies
		std::shared_ptr<bool> answered;
	};

	/// What a method's handler is given. A handler returns the command's
	/// result (null for {}), throws ProtocolError, or calls defer() and
	/// answers once through the Later it got; then what it returns is not
	/// used. A handler that throws after defer() has its error sent through
	/// the Later, unless the reply went already: every command gets one
	/// reply.
	///
	/// The params helpers read params checked: one of another type, or
	/// out of range, throws kInvalidParams naming the key. A key that is
	/// absent or null takes the fallback, or is an error where there is
	/// none. Read params through them: a json exception a handler lets
	/// out is taken for a bug of its own, -32603.
	///
	/// A Command keeps the method's name and the id; params, which may be
	/// large, it reads where they lie, so they must outlive it.
	class Command
	{
	public:
		Command(Core& c, Session& s, std::string name, json id, const json& p);
		Command(Core& c, Session& s, std::string name, json id, const json&& p) = delete;

		Core& core;
		Session& session;
		const std::string method;
		const json& params;

		/// The domain of the method: "Log" for "Log.enable".
		std::string domain() const;
		/// The method's domain's events reach this connection from now on,
		/// or no more: what every <Domain>.enable and .disable does, besides
		/// what else it sends.
		void enableDomain();
		void disableDomain();

		bool has(const char* key) const;
		std::string string(const char* key) const;
		std::string string(const char* key, const std::string& fallback) const;
		long long integer(const char* key, long long min, long long max) const;
		long long integer(const char* key, long long fallback, long long min, long long max) const;
		double number(const char* key, double fallback, double min, double max) const;
		bool boolean(const char* key, bool fallback) const;
		/// An object or an array: a key that is absent or null gives an
		/// empty one.
		const json& object(const char* key) const;
		const json& array(const char* key) const;

		/// The live window the node id params[key] names. Throws
		/// kInvalidParams when it is not an int, and kServerError "node <id>
		/// no longer exists" for a window since destroyed, "no node with id
		/// <id>" for an id never handed out, and "node 1 is the document,
		/// not a window" for the document (Automation::kDocumentId): a
		/// method that takes the document checks for it first. Input never
		/// goes to a Target built from anything else.
		WindowBase& window(const char* key = "nodeId") const;
		/// window() of "nodeId", else of "backendNodeId" (the same ids), as
		/// the methods that take either read them; kServerError when
		/// neither is given.
		WindowBase& node() const;
		/// node(), but the document's id (Automation::kDocumentId) names the
		/// root window, as the methods that take the document read it.
		WindowBase& nodeOrDocument() const;
		/// wnd's node id (Core::nodeId). The one way an id goes into a
		/// reply.
		int nodeId(WindowBase& wnd);

		/// The reply will come later: answer it through what this returns
		/// (the same Later each time it is called).
		Later defer();
		bool deferred() const { return m_later.answered != nullptr; }
		/// What defer() returned; a Later with no connection before.
		const Later& later() const { return m_later; }

	private:
		const json* find(const char* key) const;

		const json m_id;
		Later m_later;
	};

	using Handler = json (*)(Command&);
	using Methods = std::unordered_map<std::string, Handler>;
	/// Every method gamegui answers, by its name ("Domain.method"). A
	/// domain's methods go in with m[name] = handler, and take the place
	/// of a stub of the same name whatever the order (the stubs go in
	/// only where no handler is).
	const Methods& methods();

	/// Each domain puts its methods in the table (domain_<name>.cpp).
	void addDomMethods(Methods& m);
	void addCssMethods(Methods& m);
	void addOverlayMethods(Methods& m);
	void addPageMethods(Methods& m);
	void addRuntimeMethods(Methods& m);
	void addLogMethods(Methods& m);
	void addInputMethods(Methods& m);
	void addGameGuiMethods(Methods& m);

	/// Runs one message a connection sent: the reply to send, or null when
	/// the handler answers later. Never throws for anything the client
	/// sent: a message that does not parse gets -32700, one that is not a
	/// command -32600, an unknown method -32601. Nor for what a handler or
	/// a host's hook throws: -32603 with its what(), or "unknown
	/// exception" for something that is no std::exception.
	json execute(Core& core, Session& session, const std::string& text);
}
