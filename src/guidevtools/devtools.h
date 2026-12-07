#pragma once

#include "guilib/src/automation.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gui
{
	class System;

	namespace devtools
	{
		class Core;
	}

	struct DevToolsOptions
	{
		/// 9223 by default; 0 lets the system pick a free port, which
		/// DevTools::port() then tells.
		int port = 9223;
		/// The target's title in /json/list; its URL is gamegui://<title>.
		std::string title = "gamegui";
		/// When set, clients must name it: the WebSocket is
		/// ws://127.0.0.1:<port>/<token>/0 and discovery /<token>/json/list.
		/// Letters, digits and - . _ ~ only.
		std::string token;
		/// Lets the frontend Google hosts connect (Origin
		/// https://chrome-devtools-frontend.appspot.com), as chrome://inspect's
		/// "inspect fallback" opens it. Off by default: any page of that site
		/// could then reach the server. Set a token with it.
		bool allowHostedFrontend = false;
	};

	/// The DevTools server: Chrome's DevTools frontend and test clients
	/// inspect and drive the GUI over a subset of the Chrome DevTools
	/// Protocol, on a WebSocket on 127.0.0.1.
	///
	/// It must not outlive the system. It drives the automation attached to
	/// the system (System::automation) when there is one, which must then
	/// outlive it; with none it attaches its own, for its own lifetime. A
	/// host that makes its own automation makes it first.
	///
	/// Each connection is a session: the domains it enabled, the nodes it
	/// was given, the waits it started and whether it put the GUI in
	/// lockstep. Events of a domain go only to the connections that enabled
	/// it. When a connection closes, its waits are dropped, and time is put
	/// back to real if it set lockstep and no other connection holds it.
	///
	/// Discovery answers GET /json/version, /json/list and /json (each under
	/// /<token> when there is one); no GET changes anything.
	///
	/// Everything here runs on the host's thread, but the server answers
	/// GETs on its own thread through httpGet.
	class DevTools
	{
	public:
		/// What frontendUrl() starts with: Chrome's bundled frontend, which
		/// connects to the WebSocket that follows ws=.
		static constexpr const char* kFrontendUrlPrefix = "devtools://devtools/bundled/devtools_app.html?ws=";

		explicit DevTools(System& system, DevToolsOptions options = DevToolsOptions());
		/// Stops the server: what the clients were sent (a GameGUI.exit
		/// reply, say) is written out first, for 1 s at most, then every
		/// connection closes.
		~DevTools();
		DevTools(const DevTools&) = delete;
		DevTools& operator=(const DevTools&) = delete;

		/// Starts listening. False, with the reason in error, when the port
		/// is taken, the token holds other characters, or it already runs.
		bool start(std::string& error);
		/// The port it listens on, 0 until it started.
		int port() const;
		/// "DevTools listening on ws://127.0.0.1:<port>/0" (with a token,
		/// ".../<token>/0"): the host prints it on stdout, as Chrome does.
		std::string listeningLine() const;
		/// The frontend's URL for this server: kFrontendUrlPrefix, then
		/// "127.0.0.1:<port>/0" (or ".../<token>/0").
		std::string frontendUrl() const;
		/// The JSON body a GET of path gets (/json/version, /json/list,
		/// /json, under /<token> with a token), or an empty string for a
		/// 404. The server calls it on its own thread.
		std::string httpGet(const std::string& path) const;

		/// The host's readback, for screenshots: see
		/// Automation::setFrameCapture.
		void setFrameCapture(std::function<void(Automation::FramePixels)> host);

		/// Runs what the clients sent: call it once per frame on the host's
		/// thread, after System::tick. Commands of one connection run in the
		/// order they came. A command that asked for steps (an input action
		/// in lockstep, GameGUI.step) gets its reply, and lets its
		/// connection's next command run, once those steps ran; other
		/// connections go on meanwhile.
		void update();

		/// Whether a client asked the host to quit, and with what code.
		bool exitRequested(int& code) const;

		/// The automation it drives.
		Automation& automation();

		// The loopback: in-process connections for tests, which go through
		// the same sessions as the server's. Messages sent, and the close,
		// are run by the next update(); what the connection was sent waits
		// in takeLoopback. Loopback connections have ids below 0.

		int openLoopback();
		void sendLoopback(int conn, const std::string& message);
		std::vector<std::string> takeLoopback(int conn);
		void closeLoopback(int conn);

	private:
		std::unique_ptr<devtools::Core> m_core;
	};
}
