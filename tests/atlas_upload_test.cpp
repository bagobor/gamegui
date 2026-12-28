// Reconstruct the device's copy of each glyph atlas using only the bytes
// inside each upload rectangle. Compare it against the full CPU page.
#include "src/ftfont.h"
#include "test_support.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	using gui::Texture;

	struct Page : NullTexture
	{
		using NullTexture::NullTexture;
		std::vector<uint8_t> pixels;
		unsigned int regions = 0;

		void update(const void*, size_t, unsigned int, unsigned int, PixelFormat) override
		{
			CHECK(false, "glyph uploads never replace a whole existing page");
		}

		void updateRegion(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format,
			unsigned int x, unsigned int y, unsigned int w, unsigned int h) override
		{
			++regions;
			const size_t bpp = bytesPerPixel(format);
			if (!CHECK(data && format == getPixelFormat() && size == pixels.size() && size == width * bpp * height &&
						getSize() == gui::Size(static_cast<float>(width), static_cast<float>(height)),
					"region uses the original page and its full row stride"))
				return;
			if (!CHECK(w && h && x < width && y < height && w <= width - x && h <= height - y,
					"region fits in the page"))
				return;
			CHECK(w * bpp * h < size / 4, "appending one or two glyphs transfers a small part of the page");
			const auto* source = static_cast<const uint8_t*>(data);
			CHECK(std::memcmp(source, pixels.data(), size) != 0, "the new glyphs add pixels");
			for (unsigned int row = y; row < y + h; ++row)
			{
				const size_t offset = (static_cast<size_t>(row) * width + x) * bpp;
				std::memcpy(pixels.data() + offset, source + offset, w * bpp);
			}
			CHECK(std::memcmp(source, pixels.data(), size) == 0, "the region covers every changed pixel");
		}
	};

	struct Device : NullDevice
	{
		using NullDevice::createTexture;
		std::vector<std::shared_ptr<Page>> pages;

		gui::TexturePtr createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) override
		{
			auto page = std::make_shared<Page>(*this);
			pages.push_back(page);
			page->NullTexture::update(data, size, width, height, format);
			if (CHECK(data && size == static_cast<size_t>(width) * height * Texture::bytesPerPixel(format),
					"create the atlas with complete initial data"))
			{
				const auto* source = static_cast<const uint8_t*>(data);
				page->pixels.assign(source, source + size);
				CHECK(std::any_of(page->pixels.begin(), page->pixels.end(), [](uint8_t p) { return p != 0; }),
					"the first upload includes glyphs");
			}
			return page;
		}
	};

	const gui::Rect area(0.f, 0.f, 640.f, 120.f);
	const char* const face = "font/DejaVuSans.ttf";

	void test_static_pages(const gui::filesystem_ptr& fs)
	{
		Device device;
		gui::Renderer renderer(device, fs);
		gui::FreeTypeFont font("Static", face, 18, renderer);
		gui::TextEffects effects;
		effects.outlineColor = gui::Color(1.f, 1.f, 1.f, 1.f);
		for (int pass = 0; pass < 2; ++pass)
		{
			renderer.beginBatching();
			font.drawText("A", area, 0.f, area, gui::LeftAligned, gui::ColorRect(gui::Font::DefaultColour), 1.f, 1.f, &effects);
			renderer.endBatching();
			CHECK(device.pages.size() == 2 && renderer.quadCount() == 2, "one bitmap page and one distance-field page");
		}
		for (const auto& page : device.pages)
			CHECK(page->getPixelFormat() == Texture::PF_A8 && !page->regions, "static pages need no follow-up uploads");
	}

	void test_shelf(const gui::filesystem_ptr& fs, bool emoji)
	{
		Device device;
		gui::Renderer renderer(device, fs);
		// The bundled face has both smileys. Using it as the emoji font
		// exercises RGBA without depending on the platform's emoji coverage.
		gui::FreeTypeFont font("Shelf", face, 18, renderer, emoji ? face : "", gui::FontPlain, "test/fallback-cjk.ttf");
		const std::string first = emoji ? u8"\U0001F600" : u8"\u65E5";
		const std::string more = emoji ? u8"\U0001F602" : u8"\u672C\u3042";
		font.drawText(first, area, 0.f);
		if (!CHECK(device.pages.size() == 1, "the first glyph starts one page"))
			return;
		const Page& page = *device.pages.front();
		CHECK(page.getPixelFormat() == (emoji ? Texture::PF_RGBA8888 : Texture::PF_A8), "the glyph uses the expected shelf format");
		const auto initial = page.pixels;
		const unsigned int generation = Texture::generation();
		font.drawText(more, area, 0.f);
		CHECK(device.pages.size() == 1 && page.regions == 1, "batch new glyphs into one region on the same page");
		CHECK(Texture::generation() != generation, "region updates invalidate cached draws");
		CHECK(std::equal(initial.begin(), initial.end(), page.pixels.begin(), [](uint8_t a, uint8_t b) { return !a || a == b; }),
			"the original glyph survives the append");
		font.drawText(first + more, area, 0.f);
		CHECK(device.pages.size() == 1 && page.regions == 1, "warm glyphs need no further upload");
	}

	void test_page_rollover(const gui::filesystem_ptr& fs)
	{
		struct SmallRenderer : gui::Renderer
		{
			SmallRenderer(Device& device, const gui::filesystem_ptr& files)
				: gui::Renderer(device, files)
			{
				m_maxTextureSize = 64;
			}
		};
		Device device;
		SmallRenderer renderer(device, fs);
		gui::FreeTypeFont font("Rollover", face, 36, renderer, "", gui::FontPlain, "test/fallback-cjk.ttf");
		// At this size only one of the fallback's squares fits per page.
		font.drawText(u8"\u65E5\u672C", area, 0.f);
		CHECK(device.pages.size() == 2 && renderer.quadCount() == 2, "flush both pages when a batch crosses a page boundary");
	}

	void test_full_update_fallback(const gui::filesystem_ptr& fs)
	{
		struct LegacyTexture : NullTexture
		{
			using NullTexture::NullTexture;
			std::vector<uint8_t> pixels;
			void update(const void* data, size_t size, unsigned int, unsigned int, PixelFormat) override
			{
				const auto* source = static_cast<const uint8_t*>(data);
				pixels.assign(source, source + size);
			}
		};
		NullDevice device;
		gui::Renderer renderer(device, fs);
		auto texture = std::make_shared<LegacyTexture>(device);
		texture->NullTexture::update(nullptr, 0, 3, 2, Texture::PF_A8);
		const std::vector<uint8_t> image{ 1, 2, 3, 4, 5, 6 };
		const unsigned int generation = Texture::generation();
		renderer.updateTextureRegion(texture, image.data(), image.size(), 3, 2, Texture::PF_A8, 1, 1, 0, 1);
		renderer.updateTextureRegion(texture, image.data(), image.size(), 3, 2, Texture::PF_A8, 2, 1, 2, 1);
		CHECK(texture->pixels.empty() && Texture::generation() == generation, "empty and out-of-bounds rectangles leave the texture and caches intact");
		renderer.updateTextureRegion(texture, image.data(), image.size(), 3, 2, Texture::PF_A8, 2, 1, 1, 1);
		CHECK(texture->pixels == image, "a device without region support receives the complete backing image");
	}
}

int main(int argc, char** argv)
{
	if (argc != 2)
	{
		std::fprintf(stderr, "usage: atlas_upload_test <bin/data directory>\n");
		return 2;
	}
	const gui::filesystem_ptr fs = std::make_shared<DiskFilesystem>(std::string(argv[1]) + "/");
	test_static_pages(fs);
	test_shelf(fs, false);
	test_shelf(fs, true);
	test_page_rollover(fs);
	test_full_update_fallback(fs);
	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
