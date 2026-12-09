// The Page domain: the one frame, and screenshots through the host's frame
// capture.

#include "base64.h"
#include "core.h"
#include "domain_common.h"
#include "image_scale.h"
#include "png_encode.h"
#include "session.h"

#include "guilib/src/renderer.h"
#include "guilib/src/system.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace gui::devtools
{

namespace
{
	// Page.getResourceTree: the one frame, at gamegui://<title>, with no
	// resources (the frontend's Sources panel stays empty).
	json getResourceTree(Command& cmd)
	{
		const std::string url = cmd.core.pageUrl();
		const json frame = {
			{ "id", kFrameId },
			{ "loaderId", kFrameId },
			{ "url", url },
			{ "domainAndRegistry", "" },
			{ "securityOrigin", url },
			{ "mimeType", "text/html" },
			{ "secureContextType", "Secure" },
			{ "crossOriginIsolatedContextType", "NotIsolated" },
			{ "gatedAPIFeatures", json::array() },
		};
		return { { "frameTree", { { "frame", frame }, { "resources", json::array() } } } };
	}

	Clip clipParam(Command& cmd)
	{
		Clip clip;
		if (!cmd.has("clip"))
			return clip;
		const json& c = cmd.object("clip");
		clip.set = true;
		clip.x = numberField(c, "x", "clip.", true);
		clip.y = numberField(c, "y", "clip.", true);
		clip.width = numberField(c, "width", "clip.", true);
		clip.height = numberField(c, "height", "clip.", true);
		if (clip.width <= 0 || clip.height <= 0)
			throw invalid("clip.width and clip.height must be above 0");
		const auto scale = c.find("scale");
		if (scale != c.end() && !scale->is_null() && !(scale->is_number() && scale->get<double>() == 1.0))
			throw invalid("clip.scale must be 1: frames are captured at the renderer's pixel scale");
		return clip;
	}

	// v, a position in pixels, rounded and put in 0..limit.
	int pixel(double v, int limit)
	{
		const double r = std::round(v);
		if (r <= 0)
			return 0;
		if (r >= limit)
			return limit;
		return static_cast<int>(r);
	}

	// The reply for a frame the host handed back: a PNG of it, or of the
	// clip's part of it, scale pixels to a GUI unit; with its size when
	// sized.
	void answerFrame(Core& core, const Later& later, const Clip& clip, bool sized, double scale, bool ok, const std::vector<unsigned char>& rgba,
		int width, int height)
	{
		if (!ok)
		{
			core.answerError(later, kServerError, "the host could not read the frame back");
			return;
		}
		if (width < 1 || height < 1 || rgba.size() / 4u / static_cast<size_t>(width) < static_cast<size_t>(height))
		{
			core.answerError(later, kServerError,
				"the host handed back " + std::to_string(rgba.size()) + " bytes for a " + std::to_string(width) + "x" + std::to_string(height) + " frame");
			return;
		}
		int left = 0;
		int top = 0;
		int right = width;
		int bottom = height;
		if (clip.set)
		{
			left = pixel(clip.x * scale, width);
			top = pixel(clip.y * scale, height);
			right = pixel((clip.x + clip.width) * scale, width);
			bottom = pixel((clip.y + clip.height) * scale, height);
		}
		if (right <= left || bottom <= top)
		{
			core.answerError(later, kServerError,
				"the clip holds no pixel of the " + std::to_string(width) + "x" + std::to_string(height) + " frame");
			return;
		}
		const size_t stride = static_cast<size_t>(width) * 4u;
		const unsigned char* first = rgba.data() + static_cast<size_t>(top) * stride + static_cast<size_t>(left) * 4u;
		const std::string png = encodePng(first, right - left, bottom - top, stride);
		if (png.empty())
		{
			core.answerError(later, kServerError, "libpng could not encode the frame");
			return;
		}
		json result = { { "data", base64Encode(png) } };
		if (sized)
		{
			result["width"] = right - left;
			result["height"] = bottom - top;
		}
		core.answer(later, result);
	}

	// A screenshot's reply, held by the callback the host is handed. It
	// goes out once: with the frame, or, when the host lets go of every
	// copy of the callback without calling it (Automation allows that), as
	// -32000 "the host dropped the frame". Nothing goes out once the
	// DevTools is gone; a connection closed by then is sent nothing either
	// (Core::send drops it).
	class PendingShot
	{
	public:
		PendingShot(Core& core, const Later& later)
			: m_core(core)
			, m_alive(core.lifetime())
			, m_later(later)
		{
		}

		~PendingShot()
		{
			if (Core* to = answering())
				to->answerError(m_later, kServerError, "the host dropped the frame");
		}

		PendingShot(const PendingShot&) = delete;
		PendingShot& operator=(const PendingShot&) = delete;

		/// The Core to answer through: the first time it is asked, while
		/// the DevTools is there; null after.
		Core* answering()
		{
			if (m_answered || m_alive.expired())
				return nullptr;
			m_answered = true;
			return &m_core;
		}

		/// The reply goes another way (execute() sends what the host's
		/// capture threw): this one answers nothing.
		void drop() { m_answered = true; }

		const Later& later() const { return m_later; }

	private:
		Core& m_core;
		const std::weak_ptr<void> m_alive;
		const Later m_later;
		bool m_answered = false;
	};

	// Page.captureScreenshot {format = "png", clip}: the next frame the host
	// draws in full, as a base64 PNG. clip is in GUI units, as the DOM's
	// boxes are; its scale must be 1. quality, fromSurface,
	// captureBeyondViewport and optimizeForSpeed change nothing.
	json captureScreenshot(Command& cmd)
	{
		const std::string format = cmd.string("format", "png");
		if (format != "png")
			throw invalid("format must be png");
		replyWithFrame(cmd, clipParam(cmd), false);
		return json();
	}
}

namespace
{
	// Page.startScreencast {format, quality, maxWidth, maxHeight,
	// everyNthFrame}: frames of the GUI, with the overlay, as
	// Page.screencastFrame events, one at a time: the next goes once the
	// client acknowledged the last and the GUI drew something new. Frames
	// are PNG whatever the format (the frontend draws either); quality
	// changes nothing.
	json startScreencast(Command& cmd)
	{
		const std::string format = cmd.string("format", "png");
		if (format != "png" && format != "jpeg")
			throw invalid("format must be jpeg or png");
		Session& s = cmd.session;
		s.screencastMaxWidth = static_cast<int>(cmd.integer("maxWidth", 0, 0, 1 << 16));
		s.screencastMaxHeight = static_cast<int>(cmd.integer("maxHeight", 0, 0, 1 << 16));
		s.everyNthFrame = static_cast<int>(cmd.integer("everyNthFrame", 1, 1, 1000));
		if (!s.screencast)
		{
			s.screencast = true;
			s.frameSent = false;
			s.framesSkipped = 0;
			s.captureFailed = false;
			// a frame never acknowledged, or a capture still out, holds
			// nothing up now: a capture answered later is not used
			if (!s.encoding.valid())
			{
				s.frameInFlight = false;
				++s.screencastAsk;
			}
		}
		return json::object();
	}

	json stopScreencast(Command& cmd)
	{
		cmd.session.screencast = false;
		return json::object();
	}

	// Page.screencastFrameAck {sessionId}: the client took that frame; an
	// older id changes nothing.
	json screencastFrameAck(Command& cmd)
	{
		Session& s = cmd.session;
		if (cmd.integer("sessionId", 0, 0x7fffffff) == s.screencastFrameId && !s.encoding.valid())
			s.frameInFlight = false;
		return json::object();
	}

	double secondsSinceEpoch()
	{
		using namespace std::chrono;
		return duration_cast<duration<double>>(system_clock::now().time_since_epoch()).count();
	}

	// A capture that gave no frame: the session asks again once the GUI
	// changed.
	void captureFailed(Core& core, Session& s)
	{
		s.frameInFlight = false;
		s.captureFailed = true;
		s.failedVersion = core.system().frameVersion();
	}

	// A screencast capture the host was asked for. If the host lets go of
	// it unanswered (Automation allows that), the session may ask again.
	class PendingFrame
	{
	public:
		PendingFrame(Core& core, int conn, int ask)
			: m_core(core)
			, m_alive(core.lifetime())
			, m_conn(conn)
			, m_ask(ask)
		{
		}

		~PendingFrame()
		{
			if (Session* s = waiting())
				captureFailed(m_core, *s);
		}

		PendingFrame(const PendingFrame&) = delete;
		PendingFrame& operator=(const PendingFrame&) = delete;

		/// The session still waiting for this capture, the first time it is
		/// asked; null after, or once the session or the DevTools went.
		Session* waiting()
		{
			if (m_answered || m_alive.expired())
				return nullptr;
			m_answered = true;
			Session* s = m_core.findSession(m_conn);
			if (!s || !s->frameInFlight || s->encoding.valid() || s->screencastAsk != m_ask)
				return nullptr;
			return s;
		}

		Core& core() { return m_core; }

	private:
		Core& m_core;
		const std::weak_ptr<void> m_alive;
		const int m_conn;
		const int m_ask;
		bool m_answered = false;
	};

	// Asks the host for the session's next frame; false if it cannot.
	bool askForFrame(Core& core, Session& s)
	{
		s.frameInFlight = true;
		s.framesSkipped = 0;
		const auto pending = std::make_shared<PendingFrame>(core, s.conn, ++s.screencastAsk);
		return core.automation().captureFrame(
			[pending](bool ok, const std::vector<unsigned char>& rgba, int width, int height) {
				Session* session = pending->waiting();
				if (!session)
					return;
				Core& at = pending->core();
				if (!session->screencast)
				{
					session->frameInFlight = false;
					return;
				}
				if (!ok || width <= 0 || height <= 0 ||
					rgba.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u)
				{
					captureFailed(at, *session);
					return;
				}
				const auto size = at.system().getRenderer().getSize();
				const int maxWidth = session->screencastMaxWidth;
				const int maxHeight = session->screencastMaxHeight;
				try
				{
					session->encoding = std::async(std::launch::async, [rgba, width, height, maxWidth, maxHeight] {
						int w = 0;
						int h = 0;
						const std::vector<unsigned char> scaled = downscaleRgba(rgba.data(), width, height, maxWidth, maxHeight, w, h);
						return base64Encode(encodePng(scaled.data(), w, h, static_cast<size_t>(w) * 4u));
					});
				}
				catch (...)
				{
					// no thread for it: this frame is skipped
					captureFailed(at, *session);
					return;
				}
				session->sentVersion = at.system().frameVersion();
				session->frameSent = true;
				session->encodingMetadata = { { "offsetTop", 0 }, { "pageScaleFactor", 1 }, { "deviceWidth", size.width },
					{ "deviceHeight", size.height }, { "scrollOffsetX", 0 }, { "scrollOffsetY", 0 }, { "timestamp", secondsSinceEpoch() } };
			},
			true);
	}
}

void screencastUpdate(Core& core)
{
	const uint64_t version = core.system().frameVersion();
	core.forEachSession([&core, version](Session& s) {
		if (s.encoding.valid() && s.encoding.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
		{
			std::string data;
			try
			{
				data = s.encoding.get();
			}
			catch (...)
			{
				captureFailed(core, s);
				return;
			}
			if (!s.screencast)
			{
				s.frameInFlight = false;
				return;
			}
			core.event(s, "Page.screencastFrame",
				{ { "data", data }, { "metadata", s.encodingMetadata }, { "sessionId", ++s.screencastFrameId } });
			return;
		}
		if (!s.screencast || s.frameInFlight)
			return;
		if (s.captureFailed)
		{
			if (version == s.failedVersion)
				return;
			s.captureFailed = false;
		}
		if (s.frameSent)
		{
			if (version == s.sentVersion)
				return;
			// the changed frames drawn since the last update, however many
			if (version != s.countedVersion)
			{
				const uint64_t since = s.countedVersion < s.sentVersion ? version - s.sentVersion : version - s.countedVersion;
				s.countedVersion = version;
				s.framesSkipped = static_cast<int>(std::min<uint64_t>(static_cast<uint64_t>(s.framesSkipped) + since, 1u << 20));
			}
			if (s.framesSkipped < s.everyNthFrame)
				return;
		}
		// a host that cannot capture, or whose capture hook throws, ends
		// the screencast; the throw stays out of update()
		bool asked = false;
		try
		{
			asked = askForFrame(core, s);
		}
		catch (...)
		{
		}
		if (!asked)
		{
			s.frameInFlight = false;
			s.screencast = false;
		}
	});
}

void replyWithFrame(Command& cmd, const Clip& clip, bool sized)
{
	const auto shot = std::make_shared<PendingShot>(cmd.core, cmd.defer());
	bool asked = false;
	try
	{
		asked = cmd.core.automation().captureFrame([shot, clip, sized](bool ok, const std::vector<unsigned char>& rgba, int width, int height) {
			if (Core* to = shot->answering())
				answerFrame(*to, shot->later(), clip, sized, static_cast<double>(to->system().getRenderer().getPixelScale()), ok, rgba, width,
					height);
		});
	}
	catch (...)
	{
		// the hook threw, dropping the frame: the reply is what it threw
		shot->drop();
		throw;
	}
	if (!asked)
	{
		if (Core* to = shot->answering())
			to->answerError(shot->later(), kServerError, "this host cannot capture frames");
	}
}

void addPageMethods(Methods& m)
{
	// Page.enable and Page.disable are the stubs every domain has
	m["Page.getResourceTree"] = &getResourceTree;
	m["Page.captureScreenshot"] = &captureScreenshot;
	m["Page.startScreencast"] = &startScreencast;
	m["Page.stopScreencast"] = &stopScreencast;
	m["Page.screencastFrameAck"] = &screencastFrameAck;
}

}
