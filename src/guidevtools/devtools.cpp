#include "devtools.h"

#include "core.h"
#include "domain_common.h"

#include "guilib/src/system.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <iterator>
#include <utility>

namespace gui
{

namespace devtools
{

namespace
{
	// gamegui sets no version number; /json/version names this one.
	const char* const kVersion = "dev";

	// True the first time a deferred reply is answered, which sends it; a
	// Later that no defer() made is not counted.
	bool firstAnswer(const Later& later)
	{
		if (!later.answered)
			return true;
		if (*later.answered)
			return false;
		*later.answered = true;
		return true;
	}
}

Core::Core(System& sys, const DevToolsOptions& opts)
	: m_system(sys)
	, m_options(opts)
	, m_automation(sys.automation())
{
	// one automation per system: the host's when it has one
	if (!m_automation)
	{
		m_ownAutomation = std::make_unique<Automation>(m_system);
		m_automation = m_ownAutomation.get();
	}
	m_logListener = m_automation->addLogListener([this](log::level level, const std::string& text) { logged(level, text); });
	// What a script prints reaches the Console. R20: a host that brings its
	// own Lua state (ScriptSystem's externalState) keeps that state's own
	// print, which never reaches the system, so its scripts' lines reach
	// no client; only the print the script system installs in a state it
	// made itself calls System::logPrint, and through it this listener.
	m_printListener = m_automation->addPrintListener([this](const std::string& text) { printed(text); });
	m_automation->addTreeListener(&m_dom);
}

Core::~Core()
{
	m_automation->removeTreeListener(&m_dom);
	// no more GETs on the server's thread, no more connections
	m_server.stop();
	// each session's waits dropped and its lockstep given back
	while (!m_sessions.empty())
		close(m_sessions.begin()->first);
	m_automation->removePrintListener(m_printListener);
	m_automation->removeLogListener(m_logListener);
}

bool Core::attached() const
{
	return m_system.automation() == m_automation;
}

int Core::nodeId(WindowBase& wnd)
{
	const int id = m_automation->nodeId(wnd);
	noteNodeId(id);
	return id;
}

void Core::noteNodeId(int id)
{
	if (id > m_highestNodeId)
		m_highestNodeId = id;
}

void Core::requestExit(int code)
{
	m_exitRequested = true;
	m_exitCode = code;
}

bool Core::exitRequested(int& code) const
{
	if (!m_exitRequested)
		return false;
	code = m_exitCode;
	return true;
}

bool Core::start(std::string& error)
{
	WebSocketServer::Options serverOptions;
	serverOptions.port = m_options.port;
	serverOptions.token = m_options.token;
	serverOptions.allowHostedFrontend = m_options.allowHostedFrontend;
	serverOptions.httpGet = [this](const std::string& path) { return httpGet(path); };
	m_serverRunning = m_server.start(serverOptions, error);
	return m_serverRunning;
}

int Core::port() const
{
	return m_server.port();
}

std::string Core::socketAddress() const
{
	std::string address = "127.0.0.1:" + std::to_string(port());
	if (!m_options.token.empty())
		address += "/" + m_options.token;
	return address + "/" + kFrameId;
}

std::string Core::frontendUrl() const
{
	return DevTools::kFrontendUrlPrefix + socketAddress();
}

std::string Core::pageUrl() const
{
	return "gamegui://" + m_options.title;
}

std::string Core::httpGet(const std::string& path) const
{
	// on the server's thread: it reads only what start() fixed
	const std::string base = m_options.token.empty() ? std::string() : "/" + m_options.token;
	if (path == base + "/json/version")
		return toText(json{ { "Browser", std::string("gamegui/") + kVersion }, { "Protocol-Version", "1.3" } });
	if (path == base + "/json/list" || path == base + "/json")
	{
		const json target = {
			{ "id", kFrameId },
			{ "type", "page" },
			{ "title", m_options.title },
			{ "url", pageUrl() },
			{ "webSocketDebuggerUrl", "ws://" + socketAddress() },
			{ "devtoolsFrontendUrl", frontendUrl() },
		};
		return toText(json::array({ target }));
	}
	return std::string();
}

void Core::update()
{
	// what the ticks since changed, before the replies those ticks free:
	// a client that steps sees the step's changes before its reply
	m_dom.compareAttributes();
	// steps that ran in the ticks since free the connections they held
	for (auto& entry : m_sessions)
		pump(*entry.second);

	std::vector<WebSocketServer::Incoming> incoming = m_server.poll();
	incoming.insert(incoming.end(), std::make_move_iterator(m_loopbackIn.begin()), std::make_move_iterator(m_loopbackIn.end()));
	m_loopbackIn.clear();
	for (WebSocketServer::Incoming& in : incoming)
	{
		switch (in.kind)
		{
		case WebSocketServer::Incoming::Opened:
			open(in.conn);
			break;
		case WebSocketServer::Incoming::Message:
			receive(in.conn, std::move(in.text));
			break;
		case WebSocketServer::Incoming::Closed:
			close(in.conn);
			break;
		}
	}

	// A server thread that ended on its own (its listening or wake-up
	// socket broke) takes no connection any more, and the host would not
	// know: port() still tells the old port. Said once.
	if (m_serverRunning && !m_server.running())
	{
		m_serverRunning = false;
		m_system.logEvent(log::error, "DevTools: the server on port " + std::to_string(m_server.port()) +
			" stopped: its socket broke, and no client can connect any more");
	}

	// what the commands changed
	m_dom.compareAttributes();
	screencastUpdate(*this);
}

void Core::open(int conn)
{
	if (!m_sessions.count(conn))
		m_sessions.emplace(conn, std::make_unique<Session>(conn));
}

void Core::receive(int conn, std::string text)
{
	const auto found = m_sessions.find(conn);
	if (found == m_sessions.end())
		return;
	Session& session = *found->second;
	if (session.blocked && session.queuedBytes + text.size() > kMaxQueuedBytes)
	{
		// refused at once, rather than held in memory without bound
		const json message = json::parse(text, nullptr, false);
		json id;
		if (message.is_object())
		{
			const auto named = message.find("id");
			if (named != message.end() && named->is_number_integer())
				id = *named;
		}
		send(conn, errorReply(id, kServerError, "too many commands wait on this connection behind one that waits for its steps"));
		return;
	}
	session.queuedBytes += text.size();
	session.queue.push_back(std::move(text));
	pump(session);
}

void Core::pump(Session& session)
{
	if (session.blocked)
	{
		// the count of steps run stays what it was after a detach
		const bool ran = m_automation->stepsRun() >= session.stepsTarget;
		const bool detached = !attached();
		if (!detached && !ran)
			return;
		session.blocked = false;
		json held = std::move(session.held);
		session.held = json();
		// the steps a detached automation was asked for and had not run
		// never will: the command did not do what it said
		if (!ran && held.is_object() && held.contains("result"))
			held = errorReply(held["id"], kServerError, "the automation was detached from its system before the steps ran");
		if (!held.is_null())
			send(session.conn, held);
	}
	while (!session.blocked && !session.queue.empty())
	{
		std::string text = std::move(session.queue.front());
		session.queue.pop_front();
		session.queuedBytes -= text.size();
		const uint64_t asked = m_automation->stepsAsked();
		json reply = execute(*this, session, text);
		if (m_automation->stepsAsked() != asked)
		{
			// the reply, and the next command, wait for the steps
			session.blocked = true;
			session.stepsTarget = m_automation->stepsAsked();
			session.stepsOwn = session.stepsTarget - asked;
			session.held = std::move(reply);
		}
		else if (!reply.is_null())
			send(session.conn, reply);
	}
}

void Core::close(int conn)
{
	const auto found = m_sessions.find(conn);
	if (found == m_sessions.end())
		return;
	const std::unique_ptr<Session> session = std::move(found->second);
	m_sessions.erase(found);
	m_loopbackOut.erase(conn);

	for (int id : session->waits)
		m_automation->cancelWait(id);
	withdrawSteps(*session);
	overlayClosed(*this, *session);
	inputClosed(*this, *session);
	forcedStatesClosed(*this, *session);
	objectsClosed(*this, *session);

	// Review Focus 2: a client that froze time and went leaves the GUI
	// running, unless another connection still holds lockstep
	if (session->lockstep && m_lockstepBySessions)
	{
		bool held = false;
		for (const auto& other : m_sessions)
			held = held || other.second->lockstep;
		if (!held)
		{
			m_lockstepBySessions = false;
			m_automation->setTimeMode(TimeMode::Real);
		}
	}
}

void Core::withdrawSteps(const Session& gone)
{
	// Its own steps not run yet (none for a connection not held): steps
	// run in the order they were asked for, so they are the last of those
	// up to its target that have not run.
	const uint64_t run = m_automation->stepsRun();
	if (!gone.blocked || !attached() || gone.stepsTarget <= run)
		return;
	const uint64_t left = std::min(gone.stepsOwn, gone.stepsTarget - run);
	const unsigned taken = m_automation->withdrawSteps(static_cast<unsigned>(std::min<uint64_t>(left, UINT_MAX)));
	// the steps asked for after them move up in line, and the connections
	// that wait for those wait for as many fewer
	for (auto& entry : m_sessions)
	{
		Session& other = *entry.second;
		if (other.blocked && other.stepsTarget > gone.stepsTarget)
			other.stepsTarget -= taken;
	}
}

int Core::openLoopback()
{
	const int conn = m_nextLoopback--;
	WebSocketServer::Incoming opened;
	opened.kind = WebSocketServer::Incoming::Opened;
	opened.conn = conn;
	m_loopbackIn.push_back(opened);
	return conn;
}

void Core::sendLoopback(int conn, const std::string& message)
{
	WebSocketServer::Incoming in;
	in.kind = WebSocketServer::Incoming::Message;
	in.conn = conn;
	in.text = message;
	m_loopbackIn.push_back(std::move(in));
}

std::vector<std::string> Core::takeLoopback(int conn)
{
	std::vector<std::string> taken;
	const auto found = m_loopbackOut.find(conn);
	if (found != m_loopbackOut.end())
	{
		taken.swap(found->second);
		m_loopbackOut.erase(found);
	}
	return taken;
}

void Core::closeLoopback(int conn)
{
	WebSocketServer::Incoming closed;
	closed.kind = WebSocketServer::Incoming::Closed;
	closed.conn = conn;
	m_loopbackIn.push_back(closed);
}

void Core::send(int conn, const json& message)
{
	sendText(conn, toText(message));
}

void Core::event(Session& session, const std::string& method, const json& params)
{
	send(session.conn, json{ { "method", method }, { "params", params } });
}

void Core::sendText(int conn, const std::string& text)
{
	if (conn > 0)
		m_server.send(conn, text);
	else if (m_sessions.count(conn))
		m_loopbackOut[conn].push_back(text);
}

void Core::emit(const std::string& domain, const std::string& method, const json& params)
{
	std::string text;
	for (const auto& entry : m_sessions)
	{
		if (!entry.second->domains.count(domain))
			continue;
		if (text.empty())
			text = toText(json{ { "method", method }, { "params", params } });
		sendText(entry.first, text);
	}
}

void Core::emitConsole(const std::string& domain, const std::string& method, const json& params)
{
	std::string text = toText(json{ { "method", method }, { "params", params } });
	for (const auto& entry : m_sessions)
		if (entry.second->domains.count(domain))
			sendText(entry.first, text);
	// a line too big to keep leaves those before it
	if (text.size() > kConsoleBytes)
		return;
	ConsoleLines& kept = m_console[domain];
	kept.bytes += text.size();
	kept.events.push_back(std::move(text));
	while (kept.events.size() > kConsoleLines || kept.bytes > kConsoleBytes)
	{
		kept.bytes -= kept.events.front().size();
		kept.events.pop_front();
	}
}

void Core::replayConsole(Session& session, const std::string& domain)
{
	const auto it = m_console.find(domain);
	if (it == m_console.end())
		return;
	for (const std::string& text : it->second.events)
		sendText(session.conn, text);
}

void Core::clearConsole(const std::string& domain)
{
	m_console.erase(domain);
}

void Core::answer(const Later& later, const json& result)
{
	if (firstAnswer(later))
		send(later.conn, json{ { "id", later.id }, { "result", result } });
}

void Core::answerError(const Later& later, int code, const std::string& message)
{
	if (firstAnswer(later))
		send(later.conn, errorReply(later.id, code, message));
}

int Core::wait(Session& session, const WaitCondition& cond, unsigned timeoutFrames, WaitDone done, std::string& why)
{
	const int conn = session.conn;
	// the wait's id, 0 until wait() returned: done called before then is
	// a refusal
	auto id = std::make_shared<int>(0);
	auto refusal = std::make_shared<std::string>();
	const int made = m_automation->wait(cond, timeoutFrames,
		[this, conn, id, refusal, then = std::move(done)](WaitOutcome outcome, const std::string& detail) {
			if (*id == 0)
			{
				*refusal = detail;
				return;
			}
			const auto found = m_sessions.find(conn);
			if (found != m_sessions.end())
				found->second->waits.erase(*id);
			// the wait ends in a tick: what that tick changed goes out
			// before the reply, as it does before a step's
			m_dom.compareAttributes();
			then(outcome, detail);
		});
	if (made == 0)
	{
		why = *refusal;
		return 0;
	}
	*id = made;
	session.waits.insert(made);
	return made;
}

void Core::setLockstep(Session& session, float step)
{
	if (m_automation->timeMode() == TimeMode::Real)
		m_lockstepBySessions = true;
	m_automation->setTimeMode(TimeMode::Lockstep, step);
	session.lockstep = true;
}

void Core::setRealTime()
{
	m_automation->setTimeMode(TimeMode::Real);
	m_lockstepBySessions = false;
	for (auto& entry : m_sessions)
		entry.second->lockstep = false;
}

}

DevTools::DevTools(System& system, DevToolsOptions options)
	: m_core(std::make_unique<devtools::Core>(system, options))
{
}

DevTools::~DevTools() = default;

bool DevTools::start(std::string& error)
{
	return m_core->start(error);
}

int DevTools::port() const
{
	return m_core->port();
}

std::string DevTools::listeningLine() const
{
	return "DevTools listening on ws://" + m_core->socketAddress();
}

std::string DevTools::frontendUrl() const
{
	return m_core->frontendUrl();
}

std::string DevTools::httpGet(const std::string& path) const
{
	return m_core->httpGet(path);
}

void DevTools::setFrameCapture(std::function<void(Automation::FramePixels)> host)
{
	m_core->automation().setFrameCapture(std::move(host));
}

void DevTools::update()
{
	m_core->update();
}

bool DevTools::exitRequested(int& code) const
{
	return m_core->exitRequested(code);
}

Automation& DevTools::automation()
{
	return m_core->automation();
}

int DevTools::openLoopback()
{
	return m_core->openLoopback();
}

void DevTools::sendLoopback(int conn, const std::string& message)
{
	m_core->sendLoopback(conn, message);
}

std::vector<std::string> DevTools::takeLoopback(int conn)
{
	return m_core->takeLoopback(conn);
}

void DevTools::closeLoopback(int conn)
{
	m_core->closeLoopback(conn);
}

}
