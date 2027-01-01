#pragma once

#include "atlas_benchmark.h"

#include <charconv>
#include <string_view>

namespace region_test
{
	using atlas_bench::Atlas;
	using atlas_bench::Bytes;
	using atlas_bench::drawPage;
	using atlas_bench::require;
	using gui::Texture;
	using Stats = gui::RenderDevice::TextureUpdateStats;
	constexpr unsigned Width = 512;
	constexpr unsigned Height = 256;

	// Non-presenting GPU benchmarks can group a bounded number of passes.
	inline unsigned batchSize(int& argc, char**& argv, unsigned fallback)
	{
		if (argc < 2 || std::string_view(argv[1]) != "--batch")
			return fallback;
		require(argc >= 4, "--batch needs a count and a benchmark mode");
		const std::string_view arg(argv[2]);
		unsigned count = 0;
		const auto parsed = std::from_chars(arg.data(), arg.data() + arg.size(), count);
		require(parsed.ec == std::errc{} && parsed.ptr == arg.data() + arg.size() && count >= 1 && count <= 16,
			"--batch must be between 1 and 16");
		argv += 2;
		argc -= 2;
		return count;
	}

	// Compare every texel of two adjacent quads, including untouched padding.
	inline void verify(const Bytes& output, const Bytes& left, const Bytes& right, unsigned side, unsigned bpp)
	{
		require(output.size() == Width * Height * 4, "Missing readback");
		for (unsigned y = 0; y < side; ++y)
		{
			for (unsigned x = 0; x < 2 * side; ++x)
			{
				const auto* pixel = output.data() + (y * Width + x) * 4;
				const auto* expected = (x < side ? left : right).data() + (y * side + x % side) * bpp;
				for (unsigned c = 0; c < 3; ++c)
					require(pixel[c] == expected[bpp == 1 ? 0 : c], "Region readback differs from CPU page");
			}
		}
	}

	template <class Host>
	void test(Host& host, Texture::PixelFormat format)
	{
		auto& device = host.device();
		// An odd source stride, overlapping patches, and the bottom right edge.
		constexpr unsigned side = 13;
		Atlas page(device, format, side);
		auto before = device.textureUpdateStats();
		page.patch(3, 2, 5, 3, 17);
		page.patch(6, 4, 7, 9, 82);
		const auto updated = device.textureUpdateStats();
		require(updated.fullUpdates == before.fullUpdates && updated.regionUpdates - before.regionUpdates == 2,
			"A patch to an idle page replaced the texture");
		require(updated.regionBytes - before.regionBytes == (5 * 3 + 7 * 9) * page.bpp, "Unexpected patch byte count");

		Bytes invalid(page.pixels.size(), 0);
		page.texture->updateRegion(invalid.data(), invalid.size() - 1, side, side, format, 1, 1, 3, 2);
		page.texture->updateRegion(invalid.data(), invalid.size(), side, side, format, 12, 12, 2, 1);
		page.texture->updateRegion(invalid.data(), invalid.size(), side, side, format, 1, 1, 0, 1);
		const auto rejected = device.textureUpdateStats();
		require(rejected.regionUpdates == updated.regionUpdates && rejected.fullUpdates == updated.fullUpdates,
			"An invalid region changed the texture");

		// A single frame samples two versions of one texture. Overwrite the
		// caller's data before readback and verify both versions.
		Bytes output;
		const Bytes original = page.pixels;
		host.begin();
		drawPage(device, *page.texture, false, side);
		page.patch(2, 3, 4, 6, 66);
		drawPage(device, *page.texture, true, side);
		const Bytes edited = page.pixels;
		std::fill(page.pixels.begin(), page.pixels.end(), 0);
		host.end(&output);
		verify(output, original, edited, side, page.bpp);
		page.pixels = edited;

		// An older copy missed the 4x6 patch. Catch up on it and a distant
		// 2x2 patch without uploading the rectangle between them.
		before = device.textureUpdateStats();
		host.begin();
		drawPage(device, *page.texture, false, side);
		page.patch(11, 11, 2, 2, 123);
		drawPage(device, *page.texture, true, side);
		host.end(&output);
		verify(output, edited, page.pixels, side, page.bpp);
		const auto caughtUp = device.textureUpdateStats();
		require(caughtUp.fullUpdates == before.fullUpdates, "An idle copy should be reusable");
		require(caughtUp.regionBytes - before.regionBytes <= 28 * page.bpp, "Sparse edits copied the gap between glyphs");

		// Leave more disjoint edits than the spare can track individually.
		// An overflow may merge regions but must never drop any pixels.
		host.begin();
		drawPage(device, *page.texture, false, side);
		for (unsigned i = 0; i < 6; ++i)
			page.patch(2 * i, i % 2 ? 0 : 12, 1, 1, static_cast<uint8_t>(i + 12));
		host.end(nullptr);
		host.finish();
		host.begin();
		drawPage(device, *page.texture, false, side);
		const Bytes pending = page.pixels;
		before = device.textureUpdateStats();
		page.patch(6, 6, 1, 1, 222);
		drawPage(device, *page.texture, true, side);
		host.end(&output);
		verify(output, pending, page.pixels, side, page.bpp);
		const auto merged = device.textureUpdateStats();
		require(merged.fullUpdates == before.fullUpdates && merged.regionUpdates - before.regionUpdates <= 4,
			"Unbounded catch-up writes");

		// Reuse in-flight storage across frames. Every previous patch must
		// survive, including disjoint edits that a spare Metal texture missed.
		before = device.textureUpdateStats();
		for (unsigned i = 0; i < 12; ++i)
		{
			host.begin();
			page.patch(i, 0, 1, 2, static_cast<uint8_t>(i * 10));
			drawPage(device, *page.texture, false, side);
			drawPage(device, *page.texture, true, side);
			host.end(i == 11 ? &output : nullptr);
		}
		verify(output, page.pixels, page.pixels, side, page.bpp);
		require(device.textureUpdateStats().fullUpdates - before.fullUpdates <= 2, "Streaming edits keep replacing pages");

		// Resize and format changes still require complete initialization.
		const unsigned smaller = side - 1;
		const auto other = format == Texture::PF_A8 ? Texture::PF_RGBA8888 : Texture::PF_A8;
		Bytes resized(smaller * smaller * Texture::bytesPerPixel(other), 255);
		resized[0] = 57;
		page.texture->updateRegion(resized.data(), resized.size(), smaller, smaller, other, 5, 2, 2, 1);
		require(page.texture->getWidth() == smaller && page.texture->getPixelFormat() == other, "Texture format or size did not change");
		host.begin();
		drawPage(device, *page.texture, false, smaller);
		drawPage(device, *page.texture, true, smaller);
		host.end(&output);
		verify(output, resized, resized, smaller, Texture::bytesPerPixel(other));
	}

	// Use a 16x8 corner of each backend's readback target. The clip starts
	// inside a tile and the destination ends partway through another.
	template <class Host>
	void testTiling(Host& host)
	{
		static_assert(sizeof(gui::QuadInfo) == (sizeof(unsigned long) == 8 ? 104 : 80), "Tiling must preserve the CPU quad size");
		const auto limits = gui::QuadInfo::unpackTile(gui::QuadInfo::packTileAxis(16383, 1), gui::QuadInfo::packTileAxis(0, 16384));
		require(limits.x == 16383 && limits.y == 0 && limits.width == 1 && limits.height == 16384, "Lost bits in tile bounds");
		require(gui::QuadInfo::unpackTile(0.5f, 0.03f).width == 0, "Distance field mistaken for a tile");
		using gui::ImageOps;
		auto& device = host.device();
		gui::Renderer renderer(device, std::make_shared<test_support::DiskFilesystem>(""));
		Atlas page(device, Texture::PF_RGBA8888, 8);
		page.patch(0, 0, 8, 8, 13);
		gui::Imageset set("tiles");
		const auto texture = set.AppendTexture(page.texture);
		auto tile = [&](float left) {
			gui::Image::SubImages parts(1);
			parts[0].m_ordinal = texture;
			parts[0].m_src = gui::Rect(left, 1, left + 3, 3);
			return gui::Image(&set, "tile", gui::Size(3, 2), parts);
		};
		const auto a = tile(1), b = tile(4);
		const gui::ColorRect white(gui::Color(1.f, 1.f, 1.f, 1.f));
		const gui::Rect dest(-2, -2, 14, 8), clip(2, 1, 16, 7);
		for (auto xOp : { ImageOps::Tile, ImageOps::Stretch })
			for (auto yOp : { ImageOps::Tile, ImageOps::Stretch })
			{
				Bytes pixels;
				host.begin();
				renderer.beginBatching();
				renderer.draw(a, dest, 1.f, clip, white, xOp, yOp);
				renderer.endBatching();
				renderer.doRender();
				host.end(&pixels);
				require(renderer.quadCount() == 1, "Expected one quad for the clipped image");
				const unsigned stride = device.getViewport().w;
				require(stride >= 16 && pixels.size() >= stride * 8 * 4, "Missing tile readback");
				for (unsigned y = 0; y < 8; ++y)
					for (unsigned x = 0; x < 16; ++x)
					{
						// Sample at the pixel centre relative to the unclipped origin.
						const unsigned u = xOp == ImageOps::Tile ? (x + 2) % 3 : (2 * x + 5) * 3 / 32;
						const unsigned v = yOp == ImageOps::Tile ? (y + 2) % 2 : (2 * y + 5) * 2 / 20;
						const bool inside = x >= 2 && x < 14 && y >= 1 && y < 7;
						const auto expected = inside ? page.pixels[((1 + v) * page.side + 1 + u) * 4] : 0;
						require(pixels[(y * stride + x) * 4] == expected, "Wrong tile phase, stretch or atlas texel");
					}
			}

		gui::DrawCache cache;
		renderer.beginBatching();
		auto capture = [&](const gui::Image& img) {
			const auto previous = renderer.beginCapture(cache);
			renderer.draw(img, dest, 1.f, clip, white, ImageOps::Tile, ImageOps::Tile);
			return renderer.endCapture(previous);
		};
		require(capture(a) && !capture(a) && capture(b), "Switching atlas rectangles must invalidate a cached tile");
		renderer.appendCached(cache);
		renderer.draw(a, dest, 1.f, clip, white, ImageOps::Tile, ImageOps::Tile);
		renderer.draw(a, dest, 1.f, clip, white);
		renderer.endBatching();
		require(renderer.quadCount() == 3 && renderer.batchCount() == 1, "Cached, tiled and ordinary quads should share a batch");

		gui::ColorRect gradient = white;
		gradient.setLeftAlpha(0.f);
		renderer.beginBatching();
		renderer.draw(a, dest, 1.f, clip, gradient, ImageOps::Tile, ImageOps::Tile);
		renderer.endBatching();
		require(renderer.quadCount() == 5 * 4, "The colour gradient must restart on each visible tile");
	}

	template <class Host>
	void testUploadControl(Host& host)
	{
		auto& device = host.device();
		gui::Renderer renderer(device, std::make_shared<test_support::DiskFilesystem>(""));
		constexpr unsigned side = 13;
		Atlas page(device, Texture::PF_A8, side);
		const auto before = device.textureUpdateStats();
		renderer.setPartialTextureUpdates(false);
		page.pixels[side + 3] = 53;
		renderer.updateTextureRegion(page.texture, page.pixels.data(), page.pixels.size(), side, side, page.format, 3, 1, 1, 1);
		const auto full = device.textureUpdateStats();
		require(full.fullUpdates == before.fullUpdates + 1 && full.fullBytes - before.fullBytes == page.pixels.size() &&
				full.regionUpdates == before.regionUpdates,
			"Full-update control must replace the entire page");
		renderer.setPartialTextureUpdates(true);
		page.pixels[2 * side + 6] = 211;
		renderer.updateTextureRegion(page.texture, page.pixels.data(), page.pixels.size(), side, side, page.format, 6, 2, 1, 1);
		const auto partial = device.textureUpdateStats();
		require(partial.fullUpdates == full.fullUpdates && partial.regionBytes - full.regionBytes == 1,
			"Re-enabling partial updates must copy only the changed texel");
		Bytes output;
		host.begin();
		drawPage(device, *page.texture, false, side);
		drawPage(device, *page.texture, true, side);
		host.end(&output);
		verify(output, page.pixels, page.pixels, side, page.bpp);
	}

	template <class Host>
	struct BenchHost
	{
		Host& host;
		gui::RenderDevice& device() { return host.device(); }
		void begin() { host.begin(); }
		void end(Bytes* pixels) { host.end(pixels); }
		void finish() { host.finish(); }
		Stats updates()
		{
			host.resetSubmissionStats();
			return device().textureUpdateStats();
		}

		void reportUpdates(const Stats& before)
		{
			host.reportSubmissions();
			const auto after = device().textureUpdateStats();
			std::printf("full updates %llu full bytes %llu region updates %llu region bytes %llu\n",
				static_cast<unsigned long long>(after.fullUpdates - before.fullUpdates),
				static_cast<unsigned long long>(after.fullBytes - before.fullBytes),
				static_cast<unsigned long long>(after.regionUpdates - before.regionUpdates),
				static_cast<unsigned long long>(after.regionBytes - before.regionBytes));
		}
	};

	template <class Host>
	int run(Host& host, int argc, char** argv)
	{
		try
		{
			BenchHost<Host> bench{ host };
			const std::string_view mode = argc > 1 ? argv[1] : "";
			if (argc == 1)
			{
				test(host, Texture::PF_A8);
				test(host, Texture::PF_RGBA8888);
				testUploadControl(host);
				testTiling(host);
				std::puts("A8 and RGBA8 region updates passed");
			}
			else if (argc == 3 && (mode == "--bench-glyphs" || mode == "--bench-glyphs-full"))
				atlas_bench::benchmarkGlyphs(bench, argv[2], mode == "--bench-glyphs-full");
			else if (argc == 3 && (mode == "--bench-stream" || mode == "--bench-stream-full"))
				atlas_bench::benchmarkGlyphs(bench, argv[2], mode == "--bench-stream-full", true);
			else if (argc == 2 && (mode == "--bench" || mode == "--bench-full"))
				atlas_bench::benchmark(bench, mode == "--bench-full");
			else
			{
				std::fprintf(stderr, "Usage: %s [--bench[-full] | --bench-glyphs[-full] <bin/data> | --bench-stream[-full] <bin/data>]\n", argv[0]);
				return 2;
			}
		}
		catch (const std::exception& e)
		{
			std::fprintf(stderr, "%s: %s\n", argv[0], e.what());
			return 1;
		}
		return 0;
	}
}
