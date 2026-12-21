// Text in other scripts: a font's fallback fonts draw the characters it
// lacks, and an edit box places its caret, selection and arrow keys by the
// shaped glyphs, right-to-left text included.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/editbox.h"
#include "src/font.h"
#include "src/textshaper.h"
#include "src/utils.h"
#include "test_support.h"

#include <guiplatform/renderer_software.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace test_support;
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

	const uint32_t kBase = 1u << 24;

	void test_shaper_fallback(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		const std::vector<char> cjk = readFile(root + "font/test/fallback-cjk.ttf");
		gui::TextShaper shaper;
		CHECK(!font.empty() && shaper.setFont(font.data(), font.size(), 32.f), "the font loads");
		CHECK(!shaper.addFallbackFont("not a font", 10, nullptr, kBase), "a file that is no font is turned down");
		CHECK(shaper.addFallbackFont(cjk.data(), cjk.size(), nullptr, kBase), "the fallback loads");

		const wchar_t text[] = { L'A', (wchar_t)0x65E5, (wchar_t)0x672C };
		gui::ShapedTextPtr shaped = shaper.shape(text, 3, 0.f);
		CHECK(shaped->glyphs.size() == 3, "three glyphs");
		if (shaped->glyphs.size() != 3)
			return;
		CHECK(shaped->glyphs[0].glyph > 0 && shaped->glyphs[0].glyph < kBase, "a letter the font has is its own, though the fallback has it too");
		CHECK(shaped->glyphs[1].glyph > kBase && shaped->glyphs[2].glyph > kBase, "the others are the fallback's");
		CHECK(shaped->glyphs[1].advance > 31.f && shaped->glyphs[1].advance < 33.f, "and advance by its width");
	}

	// a bold face keeps its own letters beside a regular fallback
	void test_bold_keeps_its_face(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans-Bold.ttf");
		const std::vector<char> cjk = readFile(root + "font/test/fallback-cjk.ttf");
		gui::TextShaper shaper;
		CHECK(!font.empty() && shaper.setFont(font.data(), font.size(), 32.f)
			&& shaper.addFallbackFont(cjk.data(), cjk.size(), nullptr, kBase), "the fonts load");
		const wchar_t text[] = { L'A', (wchar_t)0x65E5 };
		gui::ShapedTextPtr shaped = shaper.shape(text, 2, 0.f);
		CHECK(shaped->glyphs.size() == 2 && shaped->glyphs[0].glyph < kBase && shaped->glyphs[1].glyph > kBase,
			"A is the bold face's, the kanji the fallback's");
	}

	// after a character only the fallback has, the font draws its own again
	void test_back_to_the_font(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		const std::vector<char> cjk = readFile(root + "font/test/fallback-cjk.ttf");
		gui::TextShaper shaper;
		CHECK(!font.empty() && shaper.setFont(font.data(), font.size(), 32.f)
			&& shaper.addFallbackFont(cjk.data(), cjk.size(), nullptr, kBase), "the fonts load");
		// a fullwidth parenthesis between letters of one script
		const wchar_t text[] = { L'A', (wchar_t)0xFF08, L'A', L' ', L'A' };
		gui::ShapedTextPtr shaped = shaper.shape(text, 5, 0.f);
		CHECK(shaped->glyphs.size() == 5, "five glyphs");
		for (const gui::ShapedGlyph& g : shaped->glyphs)
			CHECK((g.glyph >= kBase) == (g.offset == 1), "only the parenthesis is the fallback's");
	}

	// a fallback changes nothing in text it draws no part of: a joined emoji
	// stays one sequence though the font has the character after the joiner
	void test_joined_emoji(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		const std::vector<char> emoji = readFile(root + "font/test/emoji-colr.ttf");
		const std::vector<char> cjk = readFile(root + "font/test/fallback-cjk.ttf");
		gui::TextShaper shaper;
		CHECK(!font.empty() && shaper.setFont(font.data(), font.size(), 32.f)
			&& shaper.setEmojiFont(emoji.data(), emoji.size(), nullptr, 100000), "the fonts load");
		// U+1F937 ZWJ U+2642 VS16: a man shrugging
		const std::wstring text = gui::UTF8ToUTF16("\xF0\x9F\xA4\xB7\xE2\x80\x8D\xE2\x99\x82\xEF\xB8\x8F");
		const gui::ShapedTextPtr before = shaper.shape(text.data(), text.size(), 0.f);
		CHECK(shaper.addFallbackFont(cjk.data(), cjk.size(), nullptr, kBase), "the fallback loads");
		const gui::ShapedTextPtr after = shaper.shape(text.data(), text.size(), 0.f);
		bool same = before->glyphs.size() == after->glyphs.size();
		for (size_t i = 0; same && i < before->glyphs.size(); ++i)
			same = before->glyphs[i].glyph == after->glyphs[i].glyph && before->glyphs[i].offset == after->glyphs[i].offset
				&& before->glyphs[i].x == after->glyphs[i].x;
		CHECK(same, "the sequence is shaped as without the fallback");
	}

	// the first fallback listed draws, whatever the weights
	void test_fallback_order(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		const std::vector<char> light = readFile(root + "font/test/fallback-cjk.ttf");
		const std::vector<char> regular = readFile(root + "font/test/fallback-second.ttf");
		gui::TextShaper shaper;
		CHECK(!font.empty() && shaper.setFont(font.data(), font.size(), 32.f)
			&& shaper.addFallbackFont(light.data(), light.size(), nullptr, kBase)
			&& shaper.addFallbackFont(regular.data(), regular.size(), nullptr, 2 * kBase), "the fonts load");
		const wchar_t text[] = { (wchar_t)0x65E5 };
		gui::ShapedTextPtr shaped = shaper.shape(text, 1, 0.f);
		CHECK(shaped->glyphs.size() == 1 && shaped->glyphs[0].glyph > kBase && shaped->glyphs[0].glyph < 2 * kBase,
			"the light one, listed first");
	}

	// the loader is asked for a character no font has, and only for one
	void test_lazy_fallback(const std::string& root)
	{
		const std::vector<char> font = readFile(root + "font/DejaVuSans.ttf");
		const std::vector<char> cjk = readFile(root + "font/test/fallback-cjk.ttf");
		gui::TextShaper shaper;
		CHECK(!font.empty() && shaper.setFont(font.data(), font.size(), 32.f), "the font loads");
		std::vector<uint32_t> asked;
		shaper.setFallbackLoader([&](uint32_t c)
		{
			asked.push_back(c);
			if (c == 0x65E5)
				shaper.addFallbackFont(cjk.data(), cjk.size(), nullptr, kBase);
		});
		shaper.shape(L"plain text, \x0416\n", 14, 0.f);
		CHECK(asked.empty(), "nothing is asked for text the font draws");
		const wchar_t text[] = { (wchar_t)0x65E5, (wchar_t)0x672C };
		gui::ShapedTextPtr shaped = shaper.shape(text, 2, 0.f);
		CHECK(asked.size() == 1 && asked[0] == 0x65E5, "asked for the first, and not for one the answer has");
		CHECK(shaped->glyphs.size() == 2 && shaped->glyphs[0].glyph > kBase, "and the text uses what was added");
		const wchar_t thai[] = { (wchar_t)0x0E01 };
		shaper.shape(thai, 1, 0.f);
		CHECK(asked.size() == 2 && asked[1] == 0x0E01, "asked again for another");
	}

	void test_character_box_cache()
	{
		gui::TextShaper shaper;
		shaper.setFallback([](uint32_t cp, float& advance) {
			advance = 1.f;
			return cp;
		});
		const std::wstring first(1024, L'a');
		const auto shaped = shaper.shape(first.data(), first.size(), 0.f);
		CHECK(shaped->charBoxes.empty(), "plain text layout keeps character boxes lazy");
		const size_t before = shaper.memoryUsage();
		const auto edited = shaper.shapeForEditing(first.data(), first.size());
		CHECK(shaped == edited && edited->charBoxes.size() == first.size(), "editing adds boxes to the cached line");
		CHECK(shaper.memoryUsage() == before + edited->charBoxes.capacity() * sizeof(gui::CharBox),
			"the cache charges the allocated boxes to the existing entry");

		// The glyphs fit on their own. The character boxes put these lines over 8 MiB.
		for (int i = 0; i < 160; ++i)
		{
			const std::wstring line = std::to_wstring(i) + std::wstring(1020, L'x');
			shaper.shapeForEditing(line.data(), line.size());
		}
		CHECK(shaper.shape(first.data(), first.size(), 0.f) != shaped, "the cache evicts old entries as character boxes fill it");
	}

	// Labels drawn by the software device: the fallback's glyphs reach the
	// screen in the text's colour, and effects follow them.
	void test_drawn(const std::string& root)
	{
		const unsigned int width = 1024, height = 768;
		CollectingLog log;
		log.quiet = true;
		gui::filesystem_ptr fs = std::make_shared<DiskFilesystem>(root);
		RenderDeviceSoftware device(fs);
		gui::Renderer renderer(device, fs);
		gui::System system(renderer, "default", nullptr, log);
		CHECK(system.loadXml("guitest/layout/fallback.xml") != nullptr, "the layout loads");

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
		CHECK(log.errors.empty(), "nothing logs an error");

		// the third label's font is a bold face; the fallback's squares
		// are thickened to match
		size_t bold = 0;
		for (unsigned int y = 220; y < 300; ++y)
			for (unsigned int x = 0; x < 340; ++x)
			{
				const uint8_t* p = &frame[((size_t)y * width + x) * 4];
				if (p[1] > 200 && p[0] < 60 && p[2] < 60)
					++bold;
			}

		size_t plain = 0, shadowed = 0, white = 0;
		for (unsigned int y = 0; y < 220; ++y)
			for (unsigned int x = 0; x < 340; ++x)
			{
				const uint8_t* p = &frame[((size_t)y * width + x) * 4];
				if (p[1] > 200 && p[0] < 60 && p[2] < 60)
					++(y < 100 ? plain : shadowed);
				if (p[0] > 240 && p[1] > 240 && p[2] > 240 && y >= 100)
					++white;
			}
		// two squares 0.8 em a side at 32 pixels an em, then one of them
		CHECK(plain > 1000 && plain < 1700, "two squares in the text's colour");
		CHECK(shadowed > 500 && shadowed < 850, "one with a shadow");
		CHECK(white > 100, "and its shadow shows");
		CHECK(bold > plain + 60 && bold < 2000, "two thicker squares in a bold face");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: international_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	std::string root = argv[1];
	if (root.empty() || root[root.size() - 1] != '/')
		root += '/';

	test_shaper_fallback(root);
	test_bold_keeps_its_face(root);
	test_back_to_the_font(root);
	test_joined_emoji(root);
	test_fallback_order(root);
	test_lazy_fallback(root);
	test_character_box_cache();
	test_drawn(root);

	printf("%d failure(s)\n", g_failures);
	return g_failures ? 1 : 0;
}
