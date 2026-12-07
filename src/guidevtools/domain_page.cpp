// The Page domain: the one frame, and screenshots through the host's frame
// capture.

#include "base64.h"
#include "core.h"
#include "domain_common.h"
#include "png_encode.h"
#include "session.h"

#include "guilib/src/renderer.h"
#include "guilib/src/system.h"

#include <cmath>
#include <cstddef>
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
}

}
