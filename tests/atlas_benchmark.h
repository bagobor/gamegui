#pragma once

// Shared atlas workload for offscreen renderer tests and measurements.
#include "test_support.h"
#include "src/utils.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace atlas_bench
{
	using gui::Texture;
	using Bytes = std::vector<uint8_t>;

	inline void require(bool ok, const char* message)
	{
		if (!ok)
			throw std::runtime_error(message);
	}

	// The alpha atlas uses one byte per pixel on the CPU even when the
	// device stores it as RGBA. All colour patches stay opaque for readback.
	struct Atlas
	{
		const uint32_t side;
		const Texture::PixelFormat format;
		const uint32_t bpp;
		Bytes pixels;
		gui::TexturePtr texture;

		Atlas(gui::RenderDevice& device, Texture::PixelFormat fmt, uint32_t size = 256)
			: side(size)
			, format(fmt)
			, bpp(Texture::bytesPerPixel(fmt))
			, pixels(side * side * bpp, 255)
			, texture(device.createTexture(pixels.data(), pixels.size(), side, side, format))
		{
			require(texture != nullptr, "Could not create atlas");
		}

		void patch(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t value, bool full = false)
		{
			for (uint32_t row = y; row < y + h; ++row)
				for (uint32_t col = x; col < x + w; ++col)
					pixels[(row * side + col) * bpp] = static_cast<uint8_t>(value + col + row * 7);
			if (!full)
			{
				texture->updateRegion(pixels.data(), pixels.size(), side, side, format, x, y, w, h);
				return;
			}
			texture->update(pixels.data(), pixels.size(), side, side, format);
		}
	};

	inline void drawPage(gui::RenderDevice& device, Texture& texture, bool right, unsigned int height = 256)
	{
		const float side = static_cast<float>(height);
		const float x = right ? side : 0.f;
		gui::QuadInfo quad{};
		quad.positions[0] = { x, 0.f };
		quad.positions[1] = { x + side, 0.f };
		quad.positions[2] = { x, side };
		quad.positions[3] = { x + side, side };
		quad.texPosition = gui::Rect(0.f, 0.f, 1.f, 1.f);
		quad.topLeftCol = quad.topRightCol = quad.bottomLeftCol = quad.bottomRightCol = 0xffffffffu;
		device.renderImmediate(quad, &texture, false);
	}

	using Clock = std::chrono::steady_clock;
	inline double elapsed(Clock::time_point start, Clock::time_point end = Clock::now())
	{
		return std::chrono::duration<double, std::micro>(end - start).count();
	}

	inline void report(const char* name, std::vector<double>& times)
	{
		std::sort(times.begin(), times.end());
		std::printf("%-26s p50 %8.2f  p95 %8.2f  p99 %8.2f us\n", name, times[times.size() / 2],
			times[times.size() * 95 / 100], times[times.size() * 99 / 100]);
	}

	template <class Host, class Draw>
	void measure(Host& host, const char* name, uint32_t frames, Draw draw)
	{
		std::vector<double> cpu(frames), wall(frames), edits(frames), begin(frames), end(frames);
		host.finish();
		const auto before = host.updates();
		const auto start = Clock::now();
		for (uint32_t i = 0; i < frames; ++i)
		{
			const auto frame = Clock::now();
			host.begin();
			const auto update = Clock::now();
			edits[i] = draw(i);
			const auto submit = Clock::now();
			host.end(nullptr);
			const auto done = Clock::now();
			begin[i] = elapsed(frame, update);
			end[i] = elapsed(submit, done);
			cpu[i] = elapsed(update, done);
			wall[i] = elapsed(frame, done);
		}
		const auto drain = Clock::now();
		host.finish();
		const auto done = Clock::now();
		const double total = elapsed(start, done);
		std::printf("%s, %u frames, %.2f us/frame including final drain\n", name, frames, total / frames);
		std::printf("final drain %.2f us\n", elapsed(drain, done));
		report("prepare and update", edits);
		report("update through submission", cpu);
		report("including frame slot wait", wall);
		report("begin incl. slot wait", begin);
		report("end and submit", end);
		host.reportUpdates(before);
	}

	template <class Host>
	void benchmark(Host& host, bool full)
	{
		Atlas alpha(host.device(), Texture::PF_A8);
		Atlas color(host.device(), Texture::PF_RGBA8888);
		const auto draw = [&](uint32_t i) {
			const auto start = Clock::now();
			const uint32_t x = (i % 16) * 16;
			const uint32_t y = (i / 16) * 16;
			alpha.patch(x, y, 16, 16, static_cast<uint8_t>(i), full);
			color.patch(x, y, 16, 16, static_cast<uint8_t>(i + 50), full);
			const double updated = elapsed(start);
			drawPage(host.device(), *alpha.texture, false);
			drawPage(host.device(), *color.texture, true);
			return updated;
		};
		for (uint32_t i = 0; i < 16; ++i)
		{
			host.begin();
			draw(i + 32);
			host.end(nullptr);
		}
		measure(host, full ? "full replacement" : "region update", 256, draw);
	}

	template <class Host>
	void benchmarkGlyphs(Host& host, const char* data, bool full = false, bool stream = false)
	{
		auto fs = std::make_shared<test_support::DiskFilesystem>(std::string(data) + "/");
		gui::Renderer renderer(host.device(), fs);
		if (full)
			renderer.setPartialTextureUpdates(false);
		const std::string face = "font/DejaVuSans.ttf";
		// Load the font files before timing. A separate font per pass
		// starts with empty glyph pages even when the GPU is warm.
		constexpr uint32_t passes = 16, lineCount = 32;
		std::vector<gui::FontPtr> fonts(stream ? passes + 1 : 1);
		for (auto& font : fonts)
			font = renderer.createFont("Stream", face, 18, face, gui::FontPlain, "test/fallback-cjk.ttf");
		const gui::Rect area(0.f, 0.f, 512.f, 256.f);
		const wchar_t fallback[] = { 0x65e5, 0x672c, 0x3042, 0xff08 };
		std::array<std::string, lineCount> lines;
		for (size_t i = 0; i < lines.size(); ++i)
			lines[i] = gui::UTF16ToUTF8({ fallback[i % 4], 0xd83d, static_cast<wchar_t>(0xde00 + i) });
		const auto draw = [&](uint32_t i) {
			const auto start = Clock::now();
			renderer.clearRenderList();
			renderer.beginBatching();
			fonts[stream ? i / lineCount : 0]->drawText(lines[i % lineCount], area, 0.f);
			renderer.endBatching();
			require(renderer.quadCount() >= 2, "Missing fallback or emoji glyph");
			const double updated = elapsed(start);
			renderer.doRender();
			return updated;
		};
		if (stream)
		{
			// Warm the pipeline using the final font. measure() drains those
			// frames and snapshots the counters before starting the clock.
			for (uint32_t i = 0; i < lineCount; ++i)
			{
				host.begin();
				draw(passes * lineCount + i);
				host.end(nullptr);
			}
			measure(host, full ? "stream glyphs full" : "stream glyphs", passes * lineCount, draw);
			return;
		}
		measure(host, full ? "cold glyphs full" : "cold glyphs", lineCount, draw);
		measure(host, full ? "warm glyphs full" : "warm glyphs", 1024, draw);
	}
}
