// Colour emoji: a font file names a second, colour font for its emoji
// (<Font Emoji="...">). The test fonts' U+1F600 is a square, red on the left
// and blue on the right: once as COLR outline layers, once as an sbix PNG.
// Checks the shaper (which font a glyph comes from, its picture) and labels
// drawn by the software device (the colours reach the screen, the text's
// colour does not tint them, effects follow the picture's shape).
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/textshaper.h"
#include "test_support.h"

#include <guiplatform/renderer_software.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <malloc/malloc.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif

#if defined(__SANITIZE_ADDRESS__)
#define EMOJI_TEST_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define EMOJI_TEST_ASAN 1
#endif
#endif

using namespace test_support;

// test_system_font_mapped's probe block escapes through it
char* volatile g_heapProbe = nullptr;
using gui::software_platform::RenderDeviceSoftware;

namespace
{
	std::vector<char> readFile(const std::string& name)
	{
		std::vector<char> data;
		if (FILE* f = fopen(name.c_str(), "rb"))
		{
			char buf[65536];
			for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;)
				data.insert(data.end(), buf, buf + n);
			fclose(f);
		}
		return data;
	}

	const uint8_t* at(const gui::ColorGlyphImage& image, int x, int y)
	{
		return &image.rgba[((size_t)y * image.width + x) * 4];
	}
	bool isRed(const uint8_t* p) { return p[0] > 200 && p[1] < 60 && p[2] < 60; }
	bool isBlue(const uint8_t* p) { return p[0] < 60 && p[1] < 60 && p[2] > 200; }

	const uint32_t kBase = 50000;

	// The heap's bytes in use, or 0 where this test can't tell: ASan keeps a
	// heap of its own, and only macOS and glibc report it.
	size_t heapInUse()
	{
#if defined(EMOJI_TEST_ASAN)
		return 0;
#elif defined(__APPLE__)
		malloc_statistics_t stats;
		malloc_zone_statistics(nullptr, &stats);
		return stats.size_in_use;
#elif defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
		const struct mallinfo2 info = mallinfo2();
		return info.uordblks + info.hblkhd;
#else
		return 0;
#endif
	}

	// The shaper sends emoji to the emoji font and draws their pictures.
	void test_shaper(const std::string& root, const char* emoji_file, bool by_name)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		const std::string emoji_name = root + "font/test/" + emoji_file;
		const std::vector<char> emoji = readFile(emoji_name);
		gui::TextShaper shaper;
		check(!font.empty() && shaper.setFont(font.data(), font.size(), 32.f), "the font loads");
		check(!shaper.setEmojiFont("not a font", 10, nullptr, kBase), "a file that is no font is turned down");
		check(shaper.emojiGlyphCount() == 0, "no emoji font yet");
		const bool set = by_name
			? shaper.setEmojiFont(nullptr, 0, emoji_name.c_str(), kBase)
			: shaper.setEmojiFont(emoji.data(), emoji.size(), nullptr, kBase);
		check(set && shaper.emojiGlyphCount() > 0, "the emoji font loads");
		if (!set)
			return;

		const wchar_t text[] = { L'a', (wchar_t)0xD83D, (wchar_t)0xDE00 };
		gui::ShapedTextPtr shaped = shaper.shape(text, 3, 0.f);
		check(shaped->glyphs.size() == 2, "a letter and an emoji are two glyphs");
		if (shaped->glyphs.size() != 2)
			return;
		check(shaped->glyphs[0].glyph > 0 && shaped->glyphs[0].glyph < kBase, "the letter is the font's own glyph");
		const uint32_t glyph = shaped->glyphs[1].glyph;
		check(glyph > kBase && glyph < kBase + shaper.emojiGlyphCount(), "the emoji is a glyph of the emoji font");
		check(shaped->glyphs[1].advance > 16.f, "the emoji advances by the emoji font's width");

		gui::ColorGlyphImage image;
		check(shaper.drawEmojiGlyph(glyph - kBase, 32.f, image), "the emoji draws");
		check(image.coloured, "it has colours of its own");
		printf("%s%s: %dx%d at %d,%d\n", emoji_file, by_name ? " (file)" : "", image.width, image.height, image.left, image.top);
		// 800 of 1000 units at 32 pixels an em, and a pixel around it at most
		check(image.width >= 25 && image.width <= 28 && image.height >= 25 && image.height <= 28, "it is 0.8 em wide and tall");
		check(image.rgba.size() == (size_t)image.width * image.height * 4, "it has four bytes a pixel");
		if (image.width < 8 || image.height < 8 || image.rgba.size() != (size_t)image.width * image.height * 4)
			return;
		const int mid = image.height / 2;
		check(isRed(at(image, image.width / 4, mid)) && at(image, image.width / 4, mid)[3] == 255, "its left half is red");
		check(isBlue(at(image, image.width * 3 / 4, mid)) && at(image, image.width * 3 / 4, mid)[3] == 255, "its right half is blue");
		// the picture reaches from about 0.1 em right of the pen
		check(image.left >= 1 && image.left <= 4, "it starts 0.1 em from the pen");
		check(image.top < 0 && image.top + image.height <= 8, "it sits on the line");

		check(!shaper.drawEmojiGlyph(0, 32.f, image), "the empty glyph draws nothing");
		check(!shaper.drawEmojiGlyph(shaper.emojiGlyphCount(), 32.f, image), "a glyph past the font's last draws nothing");
	}

	// A plain outline of the emoji font is white, for the text's colour.
	void test_plain_glyph(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		const std::vector<char> emoji = readFile(root + "font/test/emoji-colr.ttf");
		gui::TextShaper shaper;
		if (font.empty() || !shaper.setFont(font.data(), font.size(), 32.f)
			|| !shaper.setEmojiFont(emoji.data(), emoji.size(), nullptr, kBase))
		{
			check(false, "the fonts load");
			return;
		}
		// glyph 1 is the letter A of the test font: a box with no colours
		gui::ColorGlyphImage image;
		check(shaper.drawEmojiGlyph(1, 32.f, image), "a plain glyph draws");
		check(!image.coloured, "it has no colours of its own");
		if (image.width > 4 && image.height > 4)
		{
			const uint8_t* p = at(image, image.width / 2, image.height / 2);
			check(p[0] == 255 && p[1] == 255 && p[2] == 255 && p[3] == 255, "it is white");
		}
	}

	std::vector<wchar_t> utf16(const std::vector<uint32_t>& cps)
	{
		std::vector<wchar_t> text;
		for (uint32_t c : cps)
			if (c >= 0x10000)
			{
				c -= 0x10000;
				text.push_back((wchar_t)(0xD800 + (c >> 10)));
				text.push_back((wchar_t)(0xDC00 + (c & 0x3FF)));
			}
			else
				text.push_back((wchar_t)c);
		return text;
	}

	// An emoji the emoji font has no glyph for stays the font's own: the
	// test font has U+1F600 alone, DejaVu Sans has U+1F602 as well.
	void test_fallback(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		const std::vector<char> emoji = readFile(root + "font/test/emoji-colr.ttf");
		gui::TextShaper shaper;
		if (font.empty() || !shaper.setFont(font.data(), font.size(), 32.f))
		{
			check(false, "the font loads");
			return;
		}
		const std::vector<wchar_t> text = utf16({ 0x1F600, 0x1F602, 0x1F600 });
		const uint32_t own = shaper.shape(text.data(), text.size(), 0.f)->glyphs.size() == 3
			? shaper.shape(text.data(), text.size(), 0.f)->glyphs[1].glyph : 0;
		check(own != 0, "the font has a glyph for U+1F602");
		check(shaper.setEmojiFont(emoji.data(), emoji.size(), nullptr, kBase), "the emoji font loads");
		gui::ShapedTextPtr shaped = shaper.shape(text.data(), text.size(), 0.f);
		check(shaped->glyphs.size() == 3, "three emoji are three glyphs");
		if (shaped->glyphs.size() != 3)
			return;
		const gui::ShapedGlyph* g = shaped->glyphs.data();
		check(g[0].glyph > kBase && g[2].glyph > kBase, "the emoji font draws the emoji it has");
		check(g[1].glyph == own, "the font itself draws the one the emoji font lacks");
		check(g[0].offset == 0 && g[1].offset == 2 && g[2].offset == 4, "each glyph keeps its place in the text");
		// the font's glyph takes the room of its own width, and the next emoji follows it
		check(g[1].advance > 16.f && g[1].x > g[0].x + 16.f, "the font's glyph stands after the first emoji");
		check(g[2].x > g[1].x + g[1].advance - 0.01f && g[2].x < g[1].x + g[1].advance + 0.01f, "the next emoji stands right after it");
		check(shaped->lines.size() == 1 && shaped->lines[0].advance > g[2].x + g[2].advance - 0.01f, "the line is as wide as its three glyphs");
		// an emoji neither font has is still nothing
		const std::vector<wchar_t> none = utf16({ 0x1F600, 0x1FAE8 });
		gui::ShapedTextPtr two = shaper.shape(none.data(), none.size(), 0.f);
		check(two->glyphs.size() == 2 && two->glyphs[1].glyph == 0, "an emoji no font has is no glyph");
		// In a sequence each missing part is looked up by its own
		// character, not by the one the sequence starts with: the skin
		// tone no font has does not become a second U+1F600, and the
		// joined U+1F602 is the font's U+1F602.
		const std::vector<wchar_t> toned = utf16({ 0x1F600, 0x1F3FD });
		gui::ShapedTextPtr tone = shaper.shape(toned.data(), toned.size(), 0.f);
		size_t fromFont = 0, fromEmoji = 0;
		for (const gui::ShapedGlyph& sg : tone->glyphs)
		{
			if (sg.glyph && sg.glyph < kBase) ++fromFont;
			if (sg.glyph > kBase) ++fromEmoji;
		}
		printf("a skin tone no font has: %zu glyphs, %zu of the emoji font, %zu of the font\n", tone->glyphs.size(), fromEmoji, fromFont);
		check(fromEmoji == 1 && fromFont == 0, "a skin tone no font has adds no glyph of the font");
		const std::vector<wchar_t> joined = utf16({ 0x1F600, 0x200D, 0x1F602 });
		gui::ShapedTextPtr pair = shaper.shape(joined.data(), joined.size(), 0.f);
		size_t right = 0, wrong = 0;
		for (const gui::ShapedGlyph& sg : pair->glyphs)
		{
			if (sg.glyph == own) ++right;
			else if (sg.glyph && sg.glyph < kBase) ++wrong;
		}
		printf("a joined pair with a missing half: %zu glyphs, %zu the font's U+1F602, %zu other glyphs of the font\n", pair->glyphs.size(), right, wrong);
		check(right == 1 && wrong == 0, "the missing half of a joined pair is the font's glyph for that half");

		// The sbix test font's missing glyph has no width: the letter
		// after the font's own emoji still stands after it, not on it.
		const std::vector<char> narrow = readFile(root + "font/test/emoji-sbix.ttf");
		gui::TextShaper other;
		if (!other.setFont(font.data(), font.size(), 32.f) || !other.setEmojiFont(narrow.data(), narrow.size(), nullptr, kBase))
		{
			check(false, "the fonts load");
			return;
		}
		const std::vector<wchar_t> before = utf16({ 0x1F602, 'A' });
		gui::ShapedTextPtr letter = other.shape(before.data(), before.size(), 0.f);
		check(letter->glyphs.size() == 2 && letter->glyphs[0].glyph == own, "the font draws the emoji");
		if (letter->glyphs.size() == 2)
		{
			const gui::ShapedGlyph* l = letter->glyphs.data();
			check(l[0].advance > 16.f && l[1].x > l[0].x + l[0].advance - 0.01f && l[1].x < l[0].x + l[0].advance + 0.01f,
				"the letter stands right after an emoji whose missing glyph had no width");
		}
	}

	// With the system's emoji font, where there is one: sequences stay
	// whole, and the font itself takes none of their parts.
	void test_system_sequences(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		gui::TextShaper shaper;
		if (font.empty() || !shaper.setFont(font.data(), font.size(), 32.f))
			return;
		bool found = false;
		for (const std::string& file : gui::Font::systemEmojiFonts())
			if ((found = shaper.setEmojiFont(nullptr, 0, file.c_str(), kBase)))
			{
				printf("system emoji font: %s\n", file.c_str());
				break;
			}
		if (!found)
		{
			printf("no system emoji font: sequences not checked\n");
			return;
		}
		struct { const char* name; std::vector<uint32_t> cps; } cases[] = {
			{ "a skin tone", { 0x1F44D, 0x1F3FD } },
			{ "a heart with its emoji selector", { 0x2764, 0xFE0F } },
			{ "a joined pair", { 0x1F468, 0x200D, 0x1F4BB } },
		};
		for (const auto& c : cases)
		{
			const std::vector<wchar_t> text = utf16(c.cps);
			gui::ShapedTextPtr shaped = shaper.shape(text.data(), text.size(), 0.f);
			size_t drawn = 0, ownGlyphs = 0;
			for (const gui::ShapedGlyph& g : shaped->glyphs)
			{
				if (g.glyph && g.glyph < kBase) ++ownGlyphs;
				if (g.glyph > kBase && g.advance > 0.f) ++drawn;
			}
			printf("%s: %zu glyphs, %zu wide ones of the emoji font, %zu of the font\n", c.name, shaped->glyphs.size(), drawn, ownGlyphs);
			check(ownGlyphs == 0, "no part of a sequence goes to the font itself");
			check(drawn == 1, "a sequence is one emoji");
		}
	}

	// The system emoji font, opened by its file name, is mapped (see
	// gamegui_harfbuzz in CMakeLists.txt). Read into the heap instead, it
	// would cost its whole size for every font that uses it.
	void test_system_font_mapped(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		gui::TextShaper shaper;
		if (font.empty() || !shaper.setFont(font.data(), font.size(), 32.f))
			return;
		if (!heapInUse())
		{
			printf("the heap can't be measured here: mapping not checked\n");
			return;
		}
		// the first file that loads, as Font takes it
		std::string file;
		size_t grown = 0;
		for (const std::string& name : gui::Font::systemEmojiFonts())
		{
			const size_t before = heapInUse();
			if (!shaper.setEmojiFont(nullptr, 0, name.c_str(), kBase))
				continue;
			const size_t after = heapInUse();
			grown = after > before ? after - before : 0;
			file = name;
			break;
		}
		if (file.empty())
		{
			printf("no system emoji font: mapping not checked\n");
			return;
		}
		long fileSize = 0;
		if (FILE* f = fopen(file.c_str(), "rb"))
		{
			fseek(f, 0, SEEK_END);
			fileSize = ftell(f);
			fclose(f);
		}
		if (fileSize <= 0)
			return;
		const size_t limit = (size_t)fileSize / 4 * 3;
		printf("%s: %ld bytes, the heap grew by %zu\n", file.c_str(), fileSize, grown);

		// The measure must see a block as big as the file, as HarfBuzz would
		// allocate to read it, or a small growth proves nothing.
		const size_t before = heapInUse();
		std::vector<char> block((size_t)fileSize, 1);
		// the block escapes, so the compiler can't leave the allocation out
		g_heapProbe = block.data();
		const size_t after = heapInUse();
		const size_t seen = after > before ? after - before : 0;
		if (seen < limit)
		{
			printf("the heap measure missed a %ld-byte block (saw %zu): mapping not checked\n", fileSize, seen);
			return;
		}
		// a copy grows the heap by the file's size at least
		check(grown < limit, "the font file is mapped, not read into the heap");
	}

	// The sbix test font has a second, smaller size without the emoji, as
	// Apple Color Emoji leaves glyphs out of some sizes: small text takes
	// the picture of the size that has it.
	void test_missing_size(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		const std::vector<char> emoji = readFile(root + "font/test/emoji-sbix.ttf");
		gui::TextShaper shaper;
		if (font.empty() || !shaper.setFont(font.data(), font.size(), 16.f)
			|| !shaper.setEmojiFont(emoji.data(), emoji.size(), nullptr, kBase))
		{
			check(false, "the fonts load");
			return;
		}
		const wchar_t text[] = { (wchar_t)0xD83D, (wchar_t)0xDE00 };
		gui::ShapedTextPtr shaped = shaper.shape(text, 2, 0.f);
		check(shaped->glyphs.size() == 1 && shaped->glyphs[0].glyph > kBase, "the emoji is a glyph of the emoji font");
		if (shaped->glyphs.size() != 1 || shaped->glyphs[0].glyph <= kBase)
			return;
		const uint32_t glyph = shaped->glyphs[0].glyph - kBase;
		// 16 pixels an em asks for the 20 pixel size, which has no picture
		for (float pixels : { 16.f, 20.f })
		{
			gui::ColorGlyphImage image;
			check(shaper.drawEmojiGlyph(glyph, pixels, image), "an emoji missing from the nearest size still draws");
			printf("sbix at %.0f pixels an em: %dx%d\n", pixels, image.width, image.height);
			const int side = (int)(0.8f * pixels);
			check(image.coloured && image.width >= side && image.width <= side + 3
				&& image.height >= side && image.height <= side + 3, "it is 0.8 em of the size asked for");
			if (image.width < 8 || image.height < 8)
				continue;
			const int mid = image.height / 2;
			check(isRed(at(image, image.width / 4, mid)) && isBlue(at(image, image.width * 3 / 4, mid)),
				"it is the picture of the other size");
		}
	}

	// A font file that names an emoji font which is not there: the font
	// works, draws emoji itself, and the log says so once.
	void test_missing_file(const std::string& root)
	{
		CollectingLog log;
		log.quiet = true;
		gui::filesystem_ptr fs = std::make_shared<DiskFilesystem>(root);
		RenderDeviceSoftware device(fs);
		gui::Renderer renderer(device, fs);
		gui::System system(renderer, "default", nullptr, log);
		auto warned = [&]
		{
			size_t n = 0;
			for (const std::string& w : log.warnings)
				if (w.find("could not be read") != std::string::npos)
					++n;
			return n;
		};
		gui::Font* with = system.getWindowManager().getFont("emojitest");
		check(with && with->hasEmojiFont(), "a font with an emoji font says so");
		check(warned() == 0, "an emoji font that loads is not warned about");
		gui::Font* without = system.getWindowManager().getFont("emojitestmissing");
		check(without && !without->hasEmojiFont(), "a font whose emoji font is missing still loads");
		check(warned() == 1, "the missing emoji font is warned about");
		check(log.errors.empty(), "and is not an error");
	}

	struct Counts
	{
		size_t red = 0, blue = 0, green = 0, white = 0;
		int redRight = -1, blueLeft = 1 << 30;
		int top = 1 << 30, bottom = -1;	// of the red and blue pixels
		int whiteBottom = -1, whiteRight = -1;
	};

	// What lies in the pixels [x0, x1) x [y0, y1) of a BGRA frame.
	Counts count(const std::vector<uint8_t>& frame, unsigned int width, int x0, int y0, int x1, int y1)
	{
		Counts c;
		for (int y = y0; y < y1; ++y)
			for (int x = x0; x < x1; ++x)
			{
				const uint8_t* p = &frame[((size_t)y * width + x) * 4];
				const int b = p[0], g = p[1], r = p[2];
				if (r > 200 && g < 60 && b < 60) { ++c.red; c.redRight = std::max(c.redRight, x); }
				else if (b > 200 && g < 60 && r < 60) { ++c.blue; c.blueLeft = std::min(c.blueLeft, x); }
				else if (g > 200 && r < 60 && b < 60) ++c.green;
				else if (r > 240 && g > 240 && b > 240)
				{
					++c.white;
					c.whiteBottom = std::max(c.whiteBottom, y);
					c.whiteRight = std::max(c.whiteRight, x);
				}
				else continue;
				if (r < 60 || b < 60)
					if (!(g > 200)) { c.top = std::min(c.top, y); c.bottom = std::max(c.bottom, y); }
			}
		return c;
	}

	// Labels drawn by the software device, at 1 and at 2 pixels a unit.
	void test_drawn(const std::string& root, float scale)
	{
		// the GUI is 1024 x 768 units, whatever the frame's size
		const unsigned int width = (unsigned int)(1024 * scale), height = (unsigned int)(768 * scale);
		CollectingLog log;
		log.quiet = true;
		gui::filesystem_ptr fs = std::make_shared<DiskFilesystem>(root);
		RenderDeviceSoftware device(fs);
		gui::Renderer renderer(device, fs);
		renderer.setPixelScale(scale);
		gui::System system(renderer, "default", nullptr, log);
		check(system.loadXml("guitest/layout/emoji.xml") != nullptr, "the layout loads");

		std::vector<uint8_t> frame((size_t)width * height * 4);
		for (int i = 0; i < 3; ++i)
		{
			RenderDeviceSoftware::Target t;
			t.pixels = frame.data();
			t.width = width;
			t.height = height;
			t.order = RenderDeviceSoftware::BGRA;
			RenderDeviceSoftware::clear(t, 40, 40, 40, 255);
			device.beginFrame(t);
			system.tick(0.016f);
			system.draw();
			system.render();
			device.endFrame();
		}
		for (const std::string& e : log.errors) printf("log: %s\n", e.c_str());
		check(log.errors.empty(), "nothing logs an error");

		auto band = [&](int y0, int y1) { return count(frame, width, 0, (int)(y0 * scale), (int)width, (int)(y1 * scale)); };
		// an emoji is 0.8 em of 32 units: about 26 units a side
		const size_t half = (size_t)(26 * scale) * (size_t)(13 * scale);

		for (int i = 0; i < 2; ++i)
		{
			const Counts c = i == 0 ? band(10, 90) : band(110, 190);
			const char* font = i == 0 ? "COLR" : "PNG";
			printf("%s at %.0fx: %zu red, %zu blue, %zu green\n", font, scale, c.red, c.blue, c.green);
			check(c.green > 20, "the letter beside the emoji is in the text's colour");
			check(c.red > half * 7 / 10 && c.red < half * 13 / 10, "half the emoji is red");
			check(c.blue > half * 7 / 10 && c.blue < half * 13 / 10, "half the emoji is blue");
			check(c.redRight < c.blueLeft, "red is left of blue");
			check(c.bottom - c.top + 1 >= (int)(24 * scale) && c.bottom - c.top + 1 <= (int)(28 * scale), "the emoji is 0.8 em tall");
		}

		// text at half opacity: the emoji fades, its colours stay its own
		{
			const Counts c = band(210, 290);
			check(c.red == 0 && c.blue == 0 && c.green == 0, "a faded emoji has no full colour");
			size_t reddish = 0, bluish = 0;
			for (int y = (int)(210 * scale); y < (int)(290 * scale); ++y)
				for (unsigned int x = 0; x < width; ++x)
				{
					const uint8_t* p = &frame[((size_t)y * width + x) * 4];
					// half red over the grey background, and half blue
					if (p[2] > 130 && p[2] < 165 && p[1] < 40 && p[0] < 40) ++reddish;
					if (p[0] > 130 && p[0] < 165 && p[1] < 40 && p[2] < 40) ++bluish;
				}
			check(reddish > half / 2 && bluish > half / 2, "it is half as strong as the text's alpha says");
		}

		// a hard white shadow 4 units down and right: the picture's shape,
		// moved, shows past the emoji's bottom and right edges
		{
			const Counts c = band(310, 410);
			check(c.red > half / 2 && c.blue > half / 2, "the emoji is drawn over its shadow");
			check(c.white > (size_t)(26 * scale * 3 * scale), "the shadow shows");
			check(c.whiteBottom > c.bottom + (int)(2 * scale) && c.whiteBottom <= c.bottom + (int)(6 * scale), "the shadow reaches 4 units below");
			check(c.whiteRight > c.blueLeft, "the shadow reaches past the right edge");
		}
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: emoji_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	std::string root = argv[1];
	if (root.empty() || root[root.size() - 1] != '/')
		root += '/';

	test_shaper(root, "emoji-colr.ttf", false);
	test_shaper(root, "emoji-colr.ttf", true);
	test_shaper(root, "emoji-sbix.ttf", false);
	test_shaper(root, "emoji-sbix.ttf", true);
	test_plain_glyph(root);
	test_fallback(root);
	test_system_sequences(root);
	test_system_font_mapped(root);
	test_missing_size(root);
	test_missing_file(root);
	test_drawn(root, 1.f);
	test_drawn(root, 2.f);

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
