#pragma once

#include "atlas_benchmark.h"

#include <cstring>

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

		// The first frame has finished. Metal can reuse its earlier image
		// now, but must include the edit that image missed.
		before = device.textureUpdateStats();
		host.begin();
		drawPage(device, *page.texture, false, side);
		page.patch(11, 11, 2, 2, 123);
		drawPage(device, *page.texture, true, side);
		host.end(&output);
		verify(output, edited, page.pixels, side, page.bpp);
		require(device.textureUpdateStats().fullUpdates == before.fullUpdates, "An idle copy should be reusable");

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

	template <class Host>
	struct BenchHost
	{
		Host& host;
		gui::RenderDevice& device() { return host.device(); }
		void begin() { host.begin(); }
		void end(Bytes* pixels) { host.end(pixels); }
		void finish() { host.finish(); }
		Stats updates() { return device().textureUpdateStats(); }

		void reportUpdates(const Stats& before)
		{
			const auto after = updates();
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
			if (argc == 1)
			{
				test(host, Texture::PF_A8);
				test(host, Texture::PF_RGBA8888);
				std::puts("A8 and RGBA8 region updates passed");
			}
			else if (argc == 3 && std::strcmp(argv[1], "--bench-glyphs") == 0)
				atlas_bench::benchmarkGlyphs(bench, argv[2]);
			else if (argc == 2 && (std::strcmp(argv[1], "--bench") == 0 || std::strcmp(argv[1], "--bench-full") == 0))
				atlas_bench::benchmark(bench, std::strcmp(argv[1], "--bench-full") == 0);
			else
			{
				std::fprintf(stderr, "Usage: %s [--bench | --bench-full | --bench-glyphs <bin/data>]\n", argv[0]);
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
