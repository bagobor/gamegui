#include <map>
#include "stdafx.h"
#include <stdexcept>
#include "font.h"

#include "renderer.h"
#include "utils.h"
#include "memorystats.h"

// glyphs made at a time; must be a power of two
#define GLYPHS_PER_PAGE 256
#define MAX_FONT_SIZE 256

namespace gui
{
	// Rounds a GUI coordinate to the nearest device pixel.
	static inline float snapToPixel(float v, float pixel_scale)
	{
		return floorf(v * pixel_scale + 0.5f) / pixel_scale;
	}

	// Calls f(begin, end) for each paragraph of the text: the parts between
	// line feeds, without the carriage return of a CR LF.
	template <class F>
	static void forEachParagraph(const std::wstring& text, F f)
	{
		size_t start = 0;
		for (;;)
		{
			size_t end = text.find(L'\n', start);
			const bool last = end == std::wstring::npos;
			if (last)
				end = text.length();
			size_t stop = end;
			if (stop > start && text[stop - 1] == L'\r')
				--stop;
			f(text.data() + start, stop - start);
			if (last)
				break;
			start = end + 1;
		}
	}

	const argb_t Font::DefaultColour = 0xFFFFFFFF;

	const std::wstring Font::DefaultWhitespace(L" \n\t\r");
	const std::wstring Font::DefaultAlphanumerical(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890");
	const std::wstring Font::DefaultWrapDelimiters(L",.:;!?- \n\t\r");

	Font::Font (const std::string& name, const std::string& fontname, unsigned int size, Renderer& render) :
		m_name (name),
		m_fileName (fontname),
		m_ascender (0),
		m_descender (0),
		m_height (0),   
		m_spacing(1.f),
		m_render(render)
	{
		m_size = size;
		m_size = std::min<unsigned int>(MAX_FONT_SIZE, std::max<unsigned int>(1, m_size));
	}

	Font::~Font(void)
	{
	}

	size_t Font::memoryUsage() const
	{
		size_t bytes = sizeof(*this) + m_name.capacity() + m_fileName.capacity();
		bytes += m_glyphs.capacity() * sizeof(FontGlyph);
		bytes += m_glyphPageLoaded.capacity() / 8;
		bytes += m_fallbackGlyphs.size() * (sizeof(FontGlyph) + 2 * sizeof(void*));
		bytes += m_shaper.memoryUsage();
		return bytes;
	}

	std::vector<std::string> Font::systemEmojiFonts ()
	{
		std::vector<std::string> files;
#if defined(__EMSCRIPTEN__)
		// a page has no system fonts to read
#elif defined(_WIN32)
		const char* windows = getenv ("WINDIR");
		files.push_back (std::string (windows && *windows ? windows : "C:\\Windows") + "\\Fonts\\seguiemj.ttf");
#elif defined(__APPLE__)
		files.push_back ("/System/Library/Fonts/Apple Color Emoji.ttc");
#else
		files.push_back ("/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf");
		files.push_back ("/usr/share/fonts/noto/NotoColorEmoji.ttf");
		files.push_back ("/usr/share/fonts/google-noto-color-emoji-fonts/Noto-COLRv1.ttf");
		files.push_back ("/usr/share/fonts/google-noto-color-emoji-fonts/NotoColorEmoji.ttf");
		files.push_back ("/usr/share/fonts/google-noto-emoji/NotoColorEmoji.ttf");
		files.push_back ("/usr/share/fonts/noto-color-emoji/NotoColorEmoji.ttf");
		files.push_back ("/usr/share/fonts/noto-cjk/NotoColorEmoji.ttf");
#endif
		return files;
	}

	std::vector<std::string> Font::systemFallbackFonts ()
	{
		std::vector<std::string> files;
#if defined(__EMSCRIPTEN__)
		// a page has no system fonts to read
#elif defined(_WIN32)
		const char* windows = getenv ("WINDIR");
		const std::string dir = std::string (windows && *windows ? windows : "C:\\Windows") + "\\Fonts\\";
		for (const char* name : { "msyh.ttc", "YuGothM.ttc", "msgothic.ttc", "malgun.ttf", "Nirmala.ttc", "Nirmala.ttf",
				"LeelawUI.ttf", "ebrima.ttf", "segoeui.ttf", "seguisym.ttf" })
			files.push_back (dir + name);
#elif defined(__APPLE__)
		for (const char* name : { "Hiragino Sans GB.ttc", "AppleSDGothicNeo.ttc", "ThonburiUI.ttc", "Kohinoor.ttc",
				"KohinoorBangla.ttc", "KohinoorGujarati.ttc", "KohinoorTelugu.ttc", "Supplemental/Arial Unicode.ttf" })
			files.push_back (std::string ("/System/Library/Fonts/") + name);
#else
		for (const char* dir : { "/usr/share/fonts/opentype/noto/", "/usr/share/fonts/noto-cjk/",
				"/usr/share/fonts/google-noto-cjk/" })
			files.push_back (std::string (dir) + "NotoSansCJK-Regular.ttc");
		for (const char* dir : { "/usr/share/fonts/truetype/noto/", "/usr/share/fonts/noto/" })
			for (const char* script : { "Thai", "Devanagari", "Bengali", "Tamil", "Telugu", "Gujarati", "Kannada",
					"Malayalam", "Khmer", "Myanmar", "Georgian", "Armenian", "Ethiopic" })
				files.push_back (std::string (dir) + "NotoSans" + script + "-Regular.ttf");
		files.push_back ("/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf");
#endif
		files.erase (std::remove_if (files.begin (), files.end (), [] (const std::string& file)
		{
			FILE* found = fopen (file.c_str (), "rb");
			if (found)
				fclose (found);
			return !found;
		}), files.end ());
		return files;
	}

	void Font::setGlyphCount (uint32_t glyph_count, uint32_t emoji_count)
	{
		if (!glyph_count)
			m_fallbackGlyphs.clear();
		m_emojiBase = emoji_count ? glyph_count : 0xFFFFFFFFu;
		m_emojiLoaded.assign(emoji_count, false);
		m_glyphs.assign((size_t)glyph_count + emoji_count, FontGlyph());
		// the pages cover the font's own glyphs
		const size_t pages = (glyph_count + GLYPHS_PER_PAGE - 1) / GLYPHS_PER_PAGE;
		m_glyphPageLoaded.assign(pages, false);
	}

	FontGlyph* Font::findGlyph (uint32_t glyph_index)
	{
		if (glyph_index < m_glyphs.size())
			return &m_glyphs[glyph_index];
		const auto found = m_fallbackGlyphs.find(glyph_index);
		return found == m_fallbackGlyphs.end() ? nullptr : &found->second;
	}

	void Font::prepareFallbackGlyphs(const ShapedText& shaped)
	{
		std::vector<uint32_t> missing;
		for (const ShapedGlyph& g : shaped.glyphs)
			if (g.glyph >= TextShaper::FallbackBase && m_fallbackGlyphs.emplace(g.glyph, FontGlyph()).second)
				missing.push_back(g.glyph);
		if (!missing.empty())
			rasterizeFallback(missing);
	}

	const FontGlyph *Font::getGlyphData (uint32_t glyph_index)
	{
		if (glyph_index >= TextShaper::FallbackBase)
		{
			const auto entry = m_fallbackGlyphs.emplace(glyph_index, FontGlyph());
			if (entry.second)
				rasterizeFallback(std::vector<uint32_t>(1, glyph_index));
			return &entry.first->second;
		}

		if (glyph_index >= m_glyphs.size())
			return nullptr;

		if (glyph_index >= m_emojiBase)
		{
			if (!m_emojiLoaded[glyph_index - m_emojiBase])
			{
				m_emojiLoaded[glyph_index - m_emojiBase] = true;
				rasterizeEmoji(std::vector<uint32_t>(1, glyph_index));
			}
			return &m_glyphs[glyph_index];
		}

		// glyph images are made a page at a time, the first time text uses one
		const size_t page = glyph_index / GLYPHS_PER_PAGE;
		if (!m_glyphPageLoaded[page])
		{
			m_glyphPageLoaded[page] = true;
			const uint32_t start = glyph_index & ~(uint32_t)(GLYPHS_PER_PAGE - 1);
			const uint32_t own = (uint32_t)std::min<size_t>(m_glyphs.size(), m_emojiBase);
			rasterize(start, std::min<uint32_t>(start + GLYPHS_PER_PAGE, own));
		}
		return &m_glyphs[glyph_index];
	}

	const FontGlyph* Font::getDistanceFieldGlyph(uint32_t glyph_index)
	{
		const FontGlyph* glyph = getGlyphData(glyph_index);
		if (!glyph || glyph->getDistanceField())
			return glyph;

		// Fields are slow to make: only the glyphs effects draw get one. Text
		// drawn with effects makes all of its glyphs' fields at once.
		rasterizeDistanceFields(std::vector<uint32_t>(1, glyph_index));
		return glyph;
	}

	float Font::getEffectReach() const
	{
		// the outermost texel of the field still has to read as "outside"
		return m_fieldSpread > 1.f ? (m_fieldSpread - 1.f) / m_fieldPixelScale : 0.f;
	}

	void Font::beginEffectLayer(const Color& colour, const point& offset, float distance, float softness, float scale)
	{
		// effect sizes are GUI units on screen; the field's texels are device
		// pixels of the glyph at scale 1
		const float texels_per_unit = m_fieldPixelScale / scale;
		// field value per texel of distance
		const float per_texel = 128.f / (m_fieldSpread * 255.f);
		// half a device pixel: the edge of a hard layer is antialiased over one
		const float aa = 0.5f * m_fieldPixelScale / (m_render.getPixelScale() * scale);
		const float max_texels = m_fieldSpread - 1.f;

		// at a tiny scale aa outgrows the field: keep the layer outside the glyph
		float d = std::max(std::min(std::max(distance, 0.f) * texels_per_unit, max_texels - aa), 0.f);
		float w = std::max(std::max(softness, 0.f) * texels_per_unit, aa);
		w = std::min(w, max_texels - d);

		m_layer.active = true;
		m_layer.colour = colour;
		m_layer.offset = offset;
		m_layer.edge = (128.f - d * 128.f / m_fieldSpread) / 255.f;
		m_layer.softness = w * per_texel;
	}

	ShapedTextPtr Font::shapeParagraph(const wchar_t* text, size_t length, float wrap_width)
	{
		return m_shaper.shape(text, length, wrap_width);
	}

	float Font::getInkWidth(const ShapedText& shaped, size_t line)
	{
		float& ink = shaped.inkWidths[line];
		if (ink >= 0.f)
			return ink;

		// Text is as wide as where its pen stops, or as the right edge of a
		// glyph that reaches past that: an italic's overhang.
		prepareFallbackGlyphs(shaped);
		const ShapedLine& l = shaped.lines[line];
		float width = l.advance;
		for (uint32_t i = 0; i < l.glyphCount; ++i)
		{
			const ShapedGlyph& g = shaped.glyphs[l.firstGlyph + i];
			// glyph 0 is not drawn (drawShapedLine), so it reaches nowhere
			if (!g.glyph)
				continue;
			if (const FontGlyph* glyph = getGlyphData(g.glyph))
				if (glyph->getImage())
					width = std::max(width, g.x + glyph->getRenderedAdvance(1.f));
		}
		ink = width;
		return width;
	}

	float Font::getTextExtent(const wchar_t* text, size_t length, float x_scale)
	{
		// the widest line, if the text has more than one
		float widest = 0.f;
		ShapedTextPtr shaped = shapeParagraph(text, length, 0.f);
		for (size_t i = 0; i < shaped->lines.size(); ++i)
			widest = std::max(widest, getInkWidth(*shaped, i));
		return widest * x_scale;
	}

	float Font::getTextExtent(const std::wstring& text, float x_scale)
	{
		float widest = 0.f;
		forEachParagraph(text, [&](const wchar_t* line, size_t length)
		{
			widest = std::max(widest, getTextExtent(line, length, x_scale));
		});
		return widest;
	}

	float Font::getTextExtent(const std::string& text, float x_scale) 
	{ 
		return getTextExtent(UTF8ToUTF16(text),x_scale); 
	}

	void Font::breakLines(const std::wstring& text, float wrap_width, std::vector<std::pair<size_t, size_t> >& lines)
	{
		lines.clear();
		size_t start = 0;
		for (;;)
		{
			const size_t feed = text.find(L'\n', start);
			const size_t end = feed == std::wstring::npos ? text.length() : feed;
			const size_t first = lines.size();
			if (end > start)
			{
				ShapedTextPtr shaped = shapeParagraph(text.data() + start, end - start, wrap_width > 0.f ? wrap_width : 0.f);
				for (const ShapedLine& line : shaped->lines)
					lines.push_back(std::make_pair(start + line.begin, start + line.end));
			}
			if (lines.size() == first)
				lines.push_back(std::make_pair(start, end));
			if (feed == std::wstring::npos)
				break;
			start = feed + 1;
		}
	}

	namespace
	{
		// the layout's character boxes, made once and kept with it
		const std::vector<CharBox>& charBoxes(const ShapedText& shaped, const std::wstring& text)
		{
			if (!shaped.charBoxes.empty() || shaped.glyphs.empty())
				return shaped.charBoxes;

			// each cluster's extent, by where its characters start
			struct Extent { float left, right; bool rtl; };
			std::map<uint32_t, Extent> clusters;
			for (const ShapedGlyph& g : shaped.glyphs)
			{
				const auto entry = clusters.emplace(g.offset, Extent{ g.x, g.x + g.advance, g.rtl });
				if (entry.second || g.advance == 0.f)
					continue;
				Extent& e = entry.first->second;
				// a mark with no width does not say where its cluster starts
				if (e.left == e.right)
					e = Extent{ g.x, g.x + g.advance, g.rtl };
				e.left = (std::min)(e.left, g.x);
				e.right = (std::max)(e.right, g.x + g.advance);
			}

			const std::vector<bool> bounds = graphemeBounds(text);
			std::vector<CharBox>& boxes = shaped.charBoxes;
			for (auto it = clusters.begin(); it != clusters.end(); ++it)
			{
				const auto after = std::next(it);
				const size_t end = after == clusters.end() ? text.length() : after->first;
				std::vector<size_t> starts(1, it->first);
				for (size_t i = it->first + 1; i < end; ++i)
					if (bounds[i])
						starts.push_back(i);
				const Extent& e = it->second;
				const float each = (e.right - e.left) / (float)starts.size();
				for (size_t k = 0; k < starts.size(); ++k)
				{
					const float left = e.rtl ? e.right - (float)(k + 1) * each : e.left + (float)k * each;
					boxes.push_back(CharBox{ starts[k], k + 1 < starts.size() ? starts[k + 1] : end, it->first, left, left + each, e.rtl });
				}
			}
			return boxes;
		}
	}

	float Font::getCaretX(const std::wstring& line, size_t pos)
	{
		const ShapedTextPtr shaped = shapeParagraph(line.data(), line.length(), 0.f);
		const std::vector<CharBox>& boxes = charBoxes(*shaped, line);
		for (const CharBox& box : boxes)
			if (box.begin < pos && pos <= box.end)
				return box.rtl ? box.left : box.right;
		if (boxes.empty())
			return 0.f;
		return boxes.front().rtl ? boxes.front().right : boxes.front().left;
	}

	void Font::getTextSpans(const std::wstring& line, size_t from, size_t to, std::vector<std::pair<float, float> >& spans)
	{
		spans.clear();
		const ShapedTextPtr shaped = shapeParagraph(line.data(), line.length(), 0.f);
		for (const CharBox& box : charBoxes(*shaped, line))
			if (box.begin < to && box.end > from && box.right > box.left)
				spans.push_back(std::make_pair(box.left, box.right));
		std::sort(spans.begin(), spans.end());
		size_t kept = 0;
		for (size_t i = 1; i < spans.size(); ++i)
		{
			// neighbours become one: kerning leaves a little between or over
			if (spans[i].first <= spans[kept].second + 0.5f)
				spans[kept].second = (std::max)(spans[kept].second, spans[i].second);
			else
				spans[++kept] = spans[i];
		}
		if (!spans.empty())
			spans.resize(kept + 1);
	}

	bool Font::isRightToLeft(const std::wstring& line)
	{
		ShapedTextPtr shaped = shapeParagraph(line.data(), line.length(), 0.f);
		return !shaped->lines.empty() && shaped->lines.front().rtl;
	}

	size_t Font::getCharAtPixel (const std::string& text, float pixel, float x_scale)
	{
		return getCharAtPixel(UTF8ToUTF16(text), pixel, x_scale);
	}

	size_t Font::getCharAtPixel(const std::wstring& text, size_t start_char, float pixel, float x_scale)
	{
		return getCharAtPixel(text.data(), text.length(), start_char, pixel, x_scale);
	}

	size_t Font::getCharAtPixel(const wchar_t* text, size_t char_count, size_t start_char, float pixel, float x_scale)
	{
		// handle simple cases
		if ((char_count <= start_char) || x_scale <= 0.f)
			return start_char;

		// The character under the pixel, from the left: in right-to-left
		// text that is one later in the text than the one after it. A pixel
		// on the edge between two belongs to the one whose caret stands
		// there: the right one, or the left one in right-to-left text.
		ShapedTextPtr shaped = shapeParagraph(text + start_char, char_count - start_char, 0.f);
		const float x = pixel / x_scale;
		// left of a right-to-left line lies its end
		const bool rtl = !shaped->lines.empty() && shaped->lines.front().rtl;
		if (x <= 0.f)
			return rtl ? char_count : start_char;
		float line_start = 0.f;
		for (const ShapedLine& line : shaped->lines)
		{
			for (uint32_t i = 0; i < line.glyphCount; ++i)
			{
				const ShapedGlyph& g = shaped->glyphs[line.firstGlyph + i];
				const float edge = g.rtl ? 0.01f : -0.01f;
				if (x < line_start + g.x + g.advance + edge)
				{
					// which of the characters the glyph's cluster draws
					const std::wstring part(text + start_char, char_count - start_char);
					for (const CharBox& box : charBoxes(*shaped, part))
						if (box.cluster == g.offset && (box.rtl
								? x - line_start > box.left + 0.01f : x - line_start < box.right - 0.01f))
							return start_char + box.begin;
					return start_char + g.offset;
				}
			}
			line_start += line.advance;
		}
		return rtl ? start_char : char_count;
	}

	size_t Font::getFormattedLineCount(const std::string& text, const Rect& format_area, TextFormatting fmt, float x_scale)
	{
		return getFormattedLineCount(UTF8ToUTF16(text), format_area, fmt, x_scale);
	}

	size_t Font::getFormattedLineCount(const std::wstring& text, const Rect& format_area, TextFormatting fmt, float x_scale)
	{
		// Lines end at line feeds and, wrapped, where they fill the area.
		// Skribidi also ends one at the other mandatory breaks (a lone CR,
		// U+2028), as drawText does: count the lines it lays out.
		const bool wrap = !((fmt == LeftAligned) || (fmt == Centred) || (fmt == RightAligned) || (fmt == Justified));
		const float wrap_width = !wrap ? 0.f
			: std::max(x_scale > 0.f ? format_area.getWidth() / x_scale : 0.f, 1e-3f);
		size_t line_count = 0;
		forEachParagraph(text, [&](const wchar_t* line, size_t length)
		{
			line_count += shapeParagraph(line, length, wrap_width)->lines.size();
		});
		return line_count;
	}

	size_t Font::drawText(const std::string& text, const Rect& draw_area, float z, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale, const TextEffects* effects)
	{
		return drawText(UTF8ToUTF16(text), draw_area, z, clip_rect, fmt, colours, x_scale, y_scale, effects);
	}

	size_t Font::drawText(const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale, const TextEffects* effects)
	{
		drawTextEffects(text, draw_area, z, clip_rect, fmt, colours, x_scale, y_scale, effects);
		return drawLines(text, draw_area, z, clip_rect, fmt, colours, x_scale, y_scale);
	}

	void Font::drawTextEffects(const std::string& text, const Rect& draw_area, float z, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale, const TextEffects* effects)
	{
		if (effects && effects->any())
			drawTextEffects(UTF8ToUTF16(text), draw_area, z, clip_rect, fmt, colours, x_scale, y_scale, effects);
	}

	void Font::drawTextEffects(const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale, const TextEffects* effects)
	{
		if (!effects || !effects->any() || getEffectReach() <= 0.f || x_scale <= 0.f || y_scale <= 0.f)
			return;

		// The layer is the font's state: end it however drawing ends, or a
		// throw would leave every later text drawn as this layer.
		struct LayerEnd
		{
			bool& active;
			~LayerEnd() { active = false; }
		} layerEnd = { m_layer.active };

		prepareDistanceFields(text, draw_area, fmt, x_scale);

		// Each layer is drawn for the whole text before the next, and all of
		// them before the glyphs, so that no layer covers a neighbouring glyph.
		const float scale = 0.5f * (x_scale + y_scale);
		const float reach = getEffectReach();
		const point none(0.f, 0.f);
		const float outline = effects->hasOutline() ? std::min(effects->outlineWidth, reach) : 0.f;

		if (effects->hasShadow())
		{
			// the shadow of the outlined text, half covered at its edge
			beginEffectLayer(effects->shadowColor, effects->shadowOffset, outline, effects->shadowSoftness, scale);
			drawLines(text, draw_area, z, clip_rect, fmt, colours, x_scale, y_scale);
		}
		if (effects->hasGlow())
		{
			// opaque at the outline, gone glowSize beyond it
			const float size = std::min(effects->glowSize, reach - outline);
			beginEffectLayer(effects->glowColor, none, outline + 0.5f * size, 0.5f * size, scale);
			drawLines(text, draw_area, z, clip_rect, fmt, colours, x_scale, y_scale);
		}
		if (effects->hasOutline())
		{
			beginEffectLayer(effects->outlineColor, none, outline, 0.f, scale);
			drawLines(text, draw_area, z, clip_rect, fmt, colours, x_scale, y_scale);
		}
	}

	size_t Font::drawLines(const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale)
	{
		bool wrap = false;
		TextFormatting line_fmt = fmt;
		switch (fmt)
		{
		case LeftAligned: case RightAligned: case Centred: case Justified:
			break;
		case WordWrapLeftAligned: wrap = true; line_fmt = LeftAligned; break;
		case WordWrapRightAligned: wrap = true; line_fmt = RightAligned; break;
		case WordWrapCentred: wrap = true; line_fmt = Centred; break;
		case WordWrapJustified: wrap = true; line_fmt = Justified; break;
		default:
			throw std::runtime_error("Font::drawText - Unknown or unsupported TextFormatting value specified.");
		}
		if (x_scale <= 0.f)
			return 1;

		// Lines wrap at the area's width; text is laid out at scale 1.
		// A width of 0 still wraps, a word (or a letter) to a line.
		const float wrap_width = wrap ? std::max(draw_area.getWidth() / x_scale, 1e-3f) : 0.f;
		size_t line_count = 0;
		Rect area = draw_area;

		forEachParagraph(text, [&](const wchar_t* paragraph, size_t length)
		{
			ShapedTextPtr shaped = shapeParagraph(paragraph, length, wrap_width);
			for (size_t i = 0; i < shaped->lines.size(); ++i)
			{
				// the last line of justified text is left aligned
				const bool last = i + 1 == shaped->lines.size();
				const TextFormatting this_fmt = (wrap && last && line_fmt == Justified) ? LeftAligned : line_fmt;
				const vec3 pen(area.m_left, area.m_top + getBaseline(y_scale), z);
				if (shaped->lines[i].glyphCount)
					drawAligned(*shaped, i, area, pen, clip_rect, this_fmt, colours, x_scale, y_scale);
				area.m_top += getLineSpacing(y_scale);
				++line_count;
			}
		});

		// should not return 0
		return std::max(line_count, (size_t)1);
	}

	void Font::drawAligned(const ShapedText& shaped, size_t line, const Rect& draw_area, const vec3& pen, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale)
	{
		const float width = getInkWidth(shaped, line) * x_scale;
		switch (fmt)
		{
		case RightAligned:
			drawShapedLine(shaped, line, draw_area, vec3(draw_area.m_right - width, pen.y, pen.z), clip_rect, colours, x_scale, y_scale, 0.f);
			break;

		case Centred:
			drawShapedLine(shaped, line, draw_area, vec3(draw_area.m_left + (draw_area.getWidth() - width) / 2.0f, pen.y, pen.z), clip_rect, colours, x_scale, y_scale, 0.f);
			break;

		case Justified:
			{
				// The room the line leaves in the area is shared by its spaces
				// and tabs; a line wider than the area is drawn as it is.
				const ShapedLine& l = shaped.lines[line];
				unsigned int spaces = 0;
				for (uint32_t i = 0; i < l.glyphCount; ++i)
					if (shaped.glyphs[l.firstGlyph + i].space)
						++spaces;
				const float room = std::max(draw_area.getWidth() - width, 0.f);
				drawShapedLine(shaped, line, draw_area, pen, clip_rect, colours, x_scale, y_scale, spaces ? room / spaces : 0.f);
			}
			break;

		default:
			drawShapedLine(shaped, line, draw_area, pen, clip_rect, colours, x_scale, y_scale, 0.f);
			break;
		}
	}

	void Font::drawShapedLine(const ShapedText& shaped, size_t line, const Rect& cull_area, const vec3& pen, const Rect& clip_rect, const ColorRect& colours, float x_scale, float y_scale, float per_space)
	{
		if (getCullArea(cull_area, x_scale, y_scale).getIntersection(clip_rect).empty())
			return;

		prepareFallbackGlyphs(shaped);
		const ShapedLine& l = shaped.lines[line];
		float extra = 0.f;
		for (uint32_t i = 0; i < l.glyphCount; ++i)
		{
			const ShapedGlyph& g = shaped.glyphs[l.firstGlyph + i];
			// glyph 0 is the font's "missing" box: such characters draw nothing
			if (g.glyph)
				if (const FontGlyph* glyph = getGlyphData(g.glyph))
					if (glyph->getImage())
						drawGlyph(g.glyph, *glyph, vec3(pen.x + g.x * x_scale + extra, pen.y + g.y * y_scale, pen.z),
							clip_rect, colours, x_scale, y_scale);
			if (g.space)
				extra += per_space;
		}
	}

	void Font::prepareDistanceFields(const std::wstring& text, const Rect& draw_area, TextFormatting fmt, float x_scale)
	{
		const bool wrap = fmt == WordWrapLeftAligned || fmt == WordWrapRightAligned || fmt == WordWrapCentred || fmt == WordWrapJustified;
		// laid out as drawLines lays it out, so the layout is found cached
		const float wrap_width = wrap ? std::max(draw_area.getWidth() / x_scale, 1e-3f) : 0.f;
		std::vector<uint32_t> missing;
		forEachParagraph(text, [&](const wchar_t* paragraph, size_t length)
		{
			ShapedTextPtr shaped = shapeParagraph(paragraph, length, wrap_width);
			for (const ShapedGlyph& g : shaped->glyphs)
				if (g.glyph)
					if (const FontGlyph* glyph = getGlyphData(g.glyph))
						if (glyph->getImage() && !glyph->getDistanceField())
							missing.push_back(g.glyph);
		});
		if (missing.empty())
			return;
		std::sort(missing.begin(), missing.end());
		missing.erase(std::unique(missing.begin(), missing.end()), missing.end());
		rasterizeDistanceFields(missing);
	}

	Rect Font::getCullArea(const Rect& draw_area, float x_scale, float y_scale) const
	{
		if (!m_layer.active || m_fieldPixelScale <= 0.f)
			return draw_area;
		// a field quad is larger than its glyph by the spread, then moved
		const float pad = m_fieldSpread / m_fieldPixelScale;
		const float rx = pad * x_scale + std::fabs(m_layer.offset.x);
		const float ry = pad * y_scale + std::fabs(m_layer.offset.y);
		return Rect(draw_area.m_left - rx, draw_area.m_top - ry, draw_area.m_right + rx, draw_area.m_bottom + ry);
	}

	void Font::drawGlyph(uint32_t glyph_index, const FontGlyph& glyph, const vec3& pen, const Rect& clip_rect, const ColorRect& colours, float x_scale, float y_scale)
	{
		const float pixel_scale = m_render.getPixelScale();
		// glyph bitmaps map one to one onto device pixels: keep them on the pixel grid
		const float x = snapToPixel(pen.x + glyph.getOffsetX() * x_scale, pixel_scale);
		const float y = snapToPixel(pen.y + glyph.getOffsetY() * y_scale, pixel_scale);

		if (!m_layer.active)
		{
			Size size = glyph.getSize(x_scale, y_scale);
			Rect rec (x, y, x + size.width, y + size.height);
			if (glyph.isColoured())
			{
				// a colour emoji keeps its colours and fades with the text
				Color tl(1.f, 1.f, 1.f, colours.m_top_left.getAlpha()), tr(1.f, 1.f, 1.f, colours.m_top_right.getAlpha());
				Color bl(1.f, 1.f, 1.f, colours.m_bottom_left.getAlpha()), br(1.f, 1.f, 1.f, colours.m_bottom_right.getAlpha());
				m_render.draw(*glyph.getImage(), rec, pen.z, clip_rect, ColorRect(tl, tr, bl, br));
				return;
			}
			m_render.draw(*glyph.getImage(), rec, pen.z, clip_rect, colours);
			return;
		}

		const FontGlyph* field = getDistanceFieldGlyph(glyph_index);
		if (!field || !field->getDistanceField())
			return;

		// the field is larger than the glyph image by whole device pixels
		const Rect& area = field->getDistanceFieldArea();
		Rect rec (x + area.m_left * x_scale, y + area.m_top * y_scale,
				  x + area.m_right * x_scale, y + area.m_bottom * y_scale);
		rec.offset(m_layer.offset);

		// the layer fades with the text
		Color tl(m_layer.colour), tr(m_layer.colour), bl(m_layer.colour), br(m_layer.colour);
		tl.setAlpha(tl.getAlpha() * colours.m_top_left.getAlpha());
		tr.setAlpha(tr.getAlpha() * colours.m_top_right.getAlpha());
		bl.setAlpha(bl.getAlpha() * colours.m_bottom_left.getAlpha());
		br.setAlpha(br.getAlpha() * colours.m_bottom_right.getAlpha());

		m_render.drawDistanceField(*field->getDistanceField(), rec, pen.z, clip_rect, ColorRect(tl, tr, bl, br),
			m_layer.edge, m_layer.softness);
	}

	float Font::getFormattedTextExtent (const std::string& text, const Rect& format_area, TextFormatting fmt, float x_scale)
	{
		return getFormattedTextExtent(UTF8ToUTF16(text), format_area, fmt, x_scale);
	}

	float Font::getFormattedTextExtent(const std::wstring& text, const Rect& format_area, TextFormatting fmt, float x_scale)
	{
		bool wrap = false, justify = false;
		switch(fmt)
		{
		case Centred: case RightAligned: case LeftAligned: break;
		case Justified: justify = true; break;
		case WordWrapLeftAligned: case WordWrapRightAligned: case WordWrapCentred: wrap = true; break;
		case WordWrapJustified: wrap = justify = true; break;
		default:
			throw std::runtime_error("Font::getFormattedTextExtent - Unknown or unsupported TextFormatting value specified.");
		}
		if (x_scale <= 0.f)
			return 0.f;

		const float wrap_width = wrap ? std::max(format_area.getWidth() / x_scale, 1e-3f) : 0.f;
		float widest = 0.f;
		forEachParagraph(text, [&](const wchar_t* paragraph, size_t length)
		{
			ShapedTextPtr shaped = shapeParagraph(paragraph, length, wrap_width);
			for (size_t i = 0; i < shaped->lines.size(); ++i)
				widest = std::max(widest, getInkWidth(*shaped, i) * x_scale);
		});
		// justified text fills the area, unless it is wider
		if (justify)
			widest = std::max(widest, format_area.getWidth());
		return widest;
	}

	TextFormatting StringToFormatType(const std::string& type)
	{
		if(type == "RightAligned") return RightAligned;
		else if(type == "Centred") return Centred;
		else if(type == "Justified") return Justified;
		else if(type == "WordWrapLeftAligned") return WordWrapLeftAligned;
		else if(type == "WordWrapRightAligned") return WordWrapRightAligned;
		else if(type == "WordWrapCentred") return WordWrapCentred;
		else if(type == "WordWrapJustified") return WordWrapJustified;
		return LeftAligned;
	}
}
