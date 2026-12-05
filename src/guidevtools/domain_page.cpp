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

	// A part of the frame in GUI units (Page.captureScreenshot's clip).
	struct Clip
	{
		bool set = false;
		double x = 0;
		double y = 0;
		double width = 0;
		double height = 0;
	};

	double clipNumber(const json& clip, const char* key)
	{
		const auto it = clip.find(key);
		if (it == clip.end() || it->is_null())
			throw invalid(std::string("clip.") + key + " is missing");
		if (!it->is_number())
			throw invalid(std::string("clip.") + key + " must be a number");
		const double n = it->get<double>();
		if (!std::isfinite(n) || std::fabs(n) > 1e9)
			throw invalid(std::string("clip.") + key + " is out of range");
		return n;
	}

	Clip clipParam(Command& cmd)
	{
		Clip clip;
		if (!cmd.has("clip"))
			return clip;
		const json& c = cmd.object("clip");
		clip.set = true;
		clip.x = clipNumber(c, "x");
		clip.y = clipNumber(c, "y");
		clip.width = clipNumber(c, "width");
		clip.height = clipNumber(c, "height");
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
	// clip's part of it, scale pixels to a GUI unit.
	void answerFrame(Core& core, const Later& later, const Clip& clip, double scale, bool ok, const std::vector<unsigned char>& rgba, int width, int height)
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
		core.answer(later, json{ { "data", base64Encode(png) } });
	}

	// Page.captureScreenshot {format = "png", clip}: the next frame the host
	// draws in full, as a base64 PNG. clip is in GUI units, as the DOM's
	// boxes are; its scale must be 1. quality, fromSurface,
	// captureBeyondViewport and optimizeForSpeed change nothing.
	json captureScreenshot(Command& cmd)
	{
		const std::string format = cmd.string("format", "png");
		if (format != "png")
			throw invalid("format must be png");
		const Clip clip = clipParam(cmd);

		Core* core = &cmd.core;
		const std::weak_ptr<void> alive = core->lifetime();
		const Later later = cmd.defer();
		// The frame comes in a later frame of the host's, or never: a
		// connection closed by then is sent nothing (Core::send drops it),
		// and a DevTools gone by then is not touched.
		const bool asked = core->automation().captureFrame(
			[core, alive, later, clip](bool ok, const std::vector<unsigned char>& rgba, int width, int height) {
				if (alive.expired())
					return;
				answerFrame(*core, later, clip, static_cast<double>(core->system().getRenderer().getPixelScale()), ok, rgba, width, height);
			});
		if (!asked)
			core->answerError(later, kServerError, "this host cannot capture frames");
		return json();
	}
}

void addPageMethods(Methods& m)
{
	// Page.enable and Page.disable are the stubs every domain has
	m["Page.getResourceTree"] = &getResourceTree;
	m["Page.captureScreenshot"] = &captureScreenshot;
}

}
