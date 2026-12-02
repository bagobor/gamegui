#include "stdafx.h"
#include <stdexcept>
#include "font.h"

#include "renderer.h"
#include "utils.h"
#include "memorystats.h"

// amount of bits in a unsigned int
#define BITS_PER_UINT   (sizeof (unsigned int) * 8)
// must be a power of two
#define GLYPHS_PER_PAGE 256
#define MAX_FONT_SIZE 256

namespace gui
{
	// Rounds a GUI coordinate to the nearest device pixel.
	static inline float snapToPixel(float v, float pixel_scale)
	{
		return floorf(v * pixel_scale + 0.5f) / pixel_scale;
	}

	// DefaultWhitespace and DefaultWrapDelimiters, asked per character
	static inline bool isWhitespace(wchar_t c)
	{
		return c == L' ' || c == L'\n' || c == L'\t' || c == L'\r';
	}

	static inline bool isWrapDelimiter(wchar_t c)
	{
		switch (c)
		{
		case L',': case L'.': case L':': case L';': case L'!': case L'?': case L'-':
		case L' ': case L'\n': case L'\t': case L'\r':
			return true;
		default:
			return false;
		}
	}

	// The length of the word that starts at 'start': the delimiters before
	// it, the word, and the punctuation that follows it. 'open' is set when
	// the word runs to the end of the text with no delimiter after it; only
	// such a word is ever cut short to fit a line.
	static size_t wordLength(const wchar_t* text, size_t length, size_t start, bool& open)
	{
		open = false;
		size_t word_start = start;
		while (word_start < length && isWrapDelimiter(text[word_start]))
			++word_start;

		// only delimiters are left (text ending in a full stop): they are the
		// last word. Returning nothing here would stall the callers' loops.
		if (word_start >= length)
			return length - std::min(start, length);

		size_t word_end = word_start;
		while (word_end < length && !isWrapDelimiter(text[word_end]))
			++word_end;

		if (word_end == length)
		{
			open = true;
			return length - start;
		}

		// punctuation stays with the word it follows, so that a line never
		// starts with a comma or a full stop
		while (word_end < length && isWrapDelimiter(text[word_end]) && !isWhitespace(text[word_end]))
			++word_end;

		return word_end - start;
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
		m_maxCodepoint (0),
		m_glyphPageLoaded (0),
		m_render(render),
		m_spacing(1.f)
	{
		m_size = size;
		m_size = std::min<unsigned int>(MAX_FONT_SIZE, std::max<unsigned int>(1, m_size));
	}

	Font::~Font(void)
	{
		delete [] m_glyphPageLoaded;
	}

	size_t Font::memoryUsage() const
	{
		typedef std::pair<const utf32, float> KerningEntry;
		size_t bytes = sizeof(*this) + m_name.capacity() + m_fileName.capacity();
		for (const auto& glyph : m_cp_map)
		{
			bytes += sizeof(glyph) + kTreeNodeOverhead;
			bytes += glyph.second.kerningCount() * (sizeof(KerningEntry) + kTreeNodeOverhead);
		}
		bytes += m_cp_map_index.size() * (sizeof(CodepointMapIndex::value_type) + kHashNodeOverhead);
		bytes += m_cp_map_index.bucket_count() * sizeof(void*);
		bytes += m_fastGlyphs.capacity() * sizeof(const FontGlyph*);
		return bytes;
	}

	void Font::setMaxCodepoint (utf32 codepoint)
	{
		m_maxCodepoint = codepoint;

		delete [] m_glyphPageLoaded;

		unsigned int npages = (codepoint + GLYPHS_PER_PAGE) / GLYPHS_PER_PAGE;
		unsigned int size = (npages + BITS_PER_UINT - 1) / BITS_PER_UINT;
		m_glyphPageLoaded = new unsigned int [size];
		memset (m_glyphPageLoaded, 0, size * sizeof (unsigned int));

		m_fieldPageLoaded.assign(npages, false);

		// Text asks for a glyph per character per frame. The glyphs of the
		// low code points (Latin, Greek, Cyrillic, punctuation, up to the CJK
		// blocks) are found by index; the rest go through the hash index.
		// m_cp_map is a std::map, so the glyphs stay where they are.
		m_fastGlyphs.assign(std::min<size_t>((size_t)codepoint + 1, kFastGlyphs), nullptr);
		for (CodepointMap::const_iterator it = m_cp_map.begin(); it != m_cp_map.end() && it->first < m_fastGlyphs.size(); ++it)
			m_fastGlyphs[it->first] = &it->second;
	}

	const FontGlyph *Font::getGlyphData (utf32 codepoint)
	{
		if (codepoint > m_maxCodepoint)
			return 0;

		if (m_glyphPageLoaded)
		{
			// Check if glyph page has been rasterized
			unsigned int page = codepoint / GLYPHS_PER_PAGE;
			unsigned int mask = 1 << (page & (BITS_PER_UINT - 1));
			if (!(m_glyphPageLoaded [page / BITS_PER_UINT] & mask))
			{
				m_glyphPageLoaded [page / BITS_PER_UINT] |= mask;
				rasterize (codepoint & ~(GLYPHS_PER_PAGE - 1),
						   codepoint | (GLYPHS_PER_PAGE - 1));
			}
		}

		if (codepoint < m_fastGlyphs.size())
			return m_fastGlyphs[codepoint];

		CodepointMapIndex::const_iterator pos = m_cp_map_index.find (codepoint);
		return (pos != m_cp_map_index.end()) ? &pos->second->second : 0;
	}

	const FontGlyph* Font::getDistanceFieldGlyph(utf32 codepoint)
	{
		const FontGlyph* glyph = getGlyphData(codepoint);
		if (!glyph || glyph->getDistanceField())
			return glyph;

		// fields are made a page at a time, the first time an effect needs one
		const size_t page = codepoint / GLYPHS_PER_PAGE;
		if (page < m_fieldPageLoaded.size() && !m_fieldPageLoaded[page])
		{
			m_fieldPageLoaded[page] = true;
			rasterizeDistanceField(codepoint & ~(GLYPHS_PER_PAGE - 1), codepoint | (GLYPHS_PER_PAGE - 1));
		}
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

	void Font::extendExtent(LineExtent& extent, const wchar_t* text, size_t length, float x_scale)
	{
		for (size_t c = 0; c < length; ++c)
		{
	#ifdef GUI_KERNING_ENABLED
			if (extent.last)
				extent.advance += getKerning(extent.lastChar, *extent.last, text[c]) * x_scale;
	#endif
			const FontGlyph* glyph = getGlyphData(text[c]);
			extent.last = glyph;
			extent.lastChar = text[c];

			if (glyph)
			{
				const float width = glyph->getRenderedAdvance(x_scale);

				if (extent.advance + width > extent.reach)
					extent.reach = extent.advance + width;

				extent.advance += glyph->getAdvance(x_scale);
			}
		}
	}

	float Font::getTextExtent(const wchar_t* text, size_t length, float x_scale)
	{
		LineExtent extent;
		extendExtent(extent, text, length, x_scale);
		return extent.value();
	}

	float Font::getTextExtent(const std::wstring& text, float x_scale)
	{
		return getTextExtent(text.data(), text.length(), x_scale);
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
		const FontGlyph* glyph;
		float cur_extent = 0;

		// handle simple cases
		if ((pixel <= 0) || (char_count <= start_char))
			return start_char;

		for (size_t c = start_char; c < char_count; ++c)
		{
			glyph = getGlyphData(text[c]);

			if (glyph)
			{
				cur_extent += glyph->getAdvance(x_scale);
	#ifdef GUI_KERNING_ENABLED
				if (c < char_count - 1)
					cur_extent += getKerning(text[c], *glyph, text[c+1]) * x_scale;
	#endif
				if (pixel < cur_extent)
					return c;
			}
		}

		return char_count;
	}

	bool Font::nextWrappedLine(const wchar_t* text, size_t length, float wrap_width, float x_scale, WrapCursor& w)
	{
		if (w.last)
			return false;

		bool open;
		if (!w.started)
		{
			// the first word: it starts the line whatever its width
			w.started = true;
			size_t count = wordLength(text, length, 0, open);
			if (open)
				count = std::min(count, getCharAtPixel(text, length, 0, wrap_width, x_scale));
			w.pos = count;
			extendExtent(w.line, text, count, x_scale);
		}

		// while there are words left in the text...
		for (;;)
		{
			size_t rest = w.pos;
			while (rest < length && isWhitespace(text[rest]))
				++rest;
			if (rest >= length)
				break;

			const size_t word = w.pos;
			size_t count = wordLength(text, length, word, open);
			if (open)
			{
				// a last word too long for what is left of the line is cut there
				const size_t fits = getCharAtPixel(text, length, word, wrap_width - w.line.value(), x_scale) - word;
				count = std::min(count, std::max(fits, (size_t)1));
			}
			w.pos += count;

			// if the new word would make the line too long
			if ((w.line.value() + getTextExtent(text + word, count, x_scale)) > wrap_width)
			{
				w.begin = w.lineBegin;
				w.end = word;
				w.extent = w.line.value();

				// the next line starts with this word, without its whitespace
				size_t start = word;
				while (start < w.pos && isWhitespace(text[start]))
					++start;
				w.lineBegin = start;
				w.line = LineExtent();
				extendExtent(w.line, text + start, w.pos - start, x_scale);
				return true;
			}

			// add the word to the line
			extendExtent(w.line, text + word, count, x_scale);
		}

		w.begin = w.lineBegin;
		w.end = w.pos;
		w.extent = w.line.value();
		w.last = true;
		return true;
	}

	float Font::getTextExtent(const std::string& text, float x_scale) 
	{ 
		return getTextExtent(UTF8ToUTF16(text),x_scale); 
	}

	size_t Font::getFormattedLineCount(const std::string& text, const Rect& format_area, TextFormatting fmt, float x_scale)
	{
		return getFormattedLineCount(UTF8ToUTF16(text), format_area, fmt, x_scale);
	}

	size_t Font::getFormattedLineCount(const std::wstring& text, const Rect& format_area, TextFormatting fmt, float x_scale)
	{
		// handle simple non-wrapped cases.
		if ((fmt == LeftAligned) || (fmt == Centred) || (fmt == RightAligned) || (fmt == Justified))
		{
			return std::count(text.begin(), text.end(), '\n') + 1;
		}

		// handle wraping cases
		size_t lineStart = 0, lineEnd = 0;
		const float wrap_width = format_area.getWidth();
		size_t line_count = 0;

		while (lineEnd < text.length())
		{
			if ((lineEnd = text.find_first_of('\n', lineStart)) == std::wstring::npos)
			{
				lineEnd = text.length();
			}

			WrapCursor line;
			while (nextWrappedLine(text.data() + lineStart, lineEnd - lineStart, wrap_width, x_scale, line))
				line_count++;

			lineStart = lineEnd + 1;
		}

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

	void Font::drawLine(const wchar_t* text, size_t length, const float* extent, const Rect& draw_area, const vec3& pen, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale)
	{
		switch(fmt)
		{
		case LeftAligned:
			drawTextLine(text, length, draw_area, pen, clip_rect, colours, x_scale, y_scale);
			break;

		case RightAligned:
			{
				const float width = extent ? *extent : getTextExtent(text, length, x_scale);
				drawTextLine(text, length, draw_area, vec3(draw_area.m_right - width, pen.y, pen.z), clip_rect, colours, x_scale, y_scale);
			}
			break;

		case Centred:
			{
				const float width = extent ? *extent : getTextExtent(text, length, x_scale);
				drawTextLine(text, length, draw_area, vec3((draw_area.m_left + ((draw_area.getWidth() - width) / 2.0f)), pen.y, pen.z), clip_rect, colours, x_scale, y_scale);
			}
			break;

		case Justified:
			drawTextLineJustified(text, length, extent, draw_area, pen, clip_rect, colours, x_scale, y_scale);
			break;

		default:
			throw std::runtime_error("Font::drawText - Unknown or unsupported TextFormatting value specified.");
		}
	}

	size_t Font::drawLines(const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale)
	{
		size_t thisCount;
		size_t lineCount = 0;

		float	y_base = draw_area.m_top + getBaseline(y_scale);

		Rect tmpDrawArea = draw_area;

		size_t lineStart = 0, lineEnd = 0;

		while (lineEnd < text.length())
		{
			if ((lineEnd = text.find_first_of(L"\n", lineStart)) == std::wstring::npos)
				lineEnd = text.length();

			// the line is drawn where it lies in the text, not from a copy
			const wchar_t* currLine = text.data() + lineStart;
			const size_t currLength = lineEnd - lineStart;
			lineStart = lineEnd + 1;	// +1 to skip \n char

			switch(fmt)
			{
			case LeftAligned:
			case RightAligned:
			case Centred:
			case Justified:
				drawLine(currLine, currLength, nullptr, tmpDrawArea, vec3(tmpDrawArea.m_left, y_base, z), clip_rect, fmt, colours, x_scale, y_scale);
				thisCount = 1;
				y_base += getLineSpacing(y_scale);
				break;

			case WordWrapLeftAligned:
				thisCount = drawWrappedText(currLine, currLength, tmpDrawArea, z, clip_rect, LeftAligned, colours, x_scale, y_scale);
				tmpDrawArea.m_top += thisCount * getLineSpacing(y_scale);
				break;

			case WordWrapRightAligned:
				thisCount = drawWrappedText(currLine, currLength, tmpDrawArea, z, clip_rect, RightAligned, colours, x_scale, y_scale);
				tmpDrawArea.m_top += thisCount * getLineSpacing(y_scale);
				break;

			case WordWrapCentred:
				thisCount = drawWrappedText(currLine, currLength, tmpDrawArea, z, clip_rect, Centred, colours, x_scale, y_scale);
				tmpDrawArea.m_top += thisCount * getLineSpacing(y_scale);
				break;

			case WordWrapJustified:
				// no change needed
				thisCount = drawWrappedText(currLine, currLength, tmpDrawArea, z, clip_rect, Justified, colours, x_scale, y_scale);
				tmpDrawArea.m_top += thisCount * getLineSpacing(y_scale);
				break;

			default:
				throw std::runtime_error("Font::drawText - Unknown or unsupported TextFormatting value specified.");
			}

			lineCount += thisCount;

		}

		// should not return 0
		return std::max(lineCount, (size_t)1);
	}

	size_t Font::getNextWord(const std::wstring& in_string, size_t start_idx, size_t max_length, std::wstring& out_string) const
	{
		bool open;
		size_t count = wordLength(in_string.data(), in_string.length(), start_idx, open);
		if (open && count > max_length)
			count = max_length;

		out_string.assign(in_string, std::min(start_idx, in_string.length()), count);

		return out_string.length();
	}

	size_t Font::drawWrappedText(const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale)
	{
		return drawWrappedText(text.data(), text.length(), draw_area, z, clip_rect, fmt, colours, x_scale, y_scale);
	}

	size_t Font::drawWrappedText(const wchar_t* text, size_t length, const Rect& draw_area, float z, const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale)
	{
		if(Rect(draw_area).getIntersection(clip_rect).empty())
			return 0;

		size_t	line_count = 0;
		Rect	dest_area(draw_area);
		const float	wrap_width = draw_area.getWidth();

		// The lines are ranges of the text. A word is measured on its own,
		// and once more as it joins a line, never the line again from its
		// start; a line's width is known when it is drawn.
		WrapCursor line;
		while (nextWrappedLine(text, length, wrap_width, x_scale, line))
		{
			// Last line is left aligned
			const TextFormatting line_fmt = (line.last && fmt == Justified) ? LeftAligned : fmt;

			if (line.end > line.begin)
			{
				const vec3 pen(dest_area.m_left, dest_area.m_top + getBaseline(y_scale), z);
				drawLine(text + line.begin, line.end - line.begin, &line.extent, dest_area, pen, clip_rect, line_fmt, colours, x_scale, y_scale);
			}
			++line_count;

			// update y co-ordinate for next line
			if (!line.last)
				dest_area.m_top += getLineSpacing(y_scale);
		}

		return line_count;
	}

	//#define PixelAligned(x)	( ( (float)(int)(( x ) + (( x ) > 0.0f ? 0.5f : -0.5f)) ) )

	void Font::drawGlyph(utf32 codepoint, const FontGlyph& glyph, const vec3& pen, const Rect& clip_rect, const ColorRect& colours, float x_scale, float y_scale)
	{
		const float pixel_scale = m_render.getPixelScale();
		// glyph bitmaps map one to one onto device pixels: keep them on the pixel grid
		const float x = snapToPixel(pen.x + glyph.getOffsetX() * x_scale, pixel_scale);
		const float y = snapToPixel(pen.y + glyph.getOffsetY() * y_scale, pixel_scale);

		if (!m_layer.active)
		{
			Size size = glyph.getSize(x_scale, y_scale);
			Rect rec (x, y, x + size.width, y + size.height);
			m_render.draw(*glyph.getImage(), rec, pen.z, clip_rect, colours);
			return;
		}

		const FontGlyph* field = getDistanceFieldGlyph(codepoint);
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

	void Font::drawTextLine(const std::wstring& text,  const Rect& draw_area, const vec3& position, const Rect& clip_rect, const ColorRect& colours, float x_scale, float y_scale)
	{
		drawTextLine(text.data(), text.length(), draw_area, position, clip_rect, colours, x_scale, y_scale);
	}

	void Font::drawTextLine(const wchar_t* text, size_t length, const Rect& draw_area, const vec3& position, const Rect& clip_rect, const ColorRect& colours, float x_scale, float y_scale)
	{
		if(getCullArea(draw_area, x_scale, y_scale).getIntersection(clip_rect).empty())
			return;

		vec3 cur_pos(position);

		for (size_t c = 0; c < length; ++c)
		{ 
			if (const FontGlyph* glyph = getGlyphData(text[c]))
			{
				drawGlyph(text[c], *glyph, cur_pos, clip_rect, colours, x_scale, y_scale);

				cur_pos.x += glyph->getAdvance(x_scale);
	#ifdef GUI_KERNING_ENABLED
				if (c < length - 1)
					cur_pos.x += getKerning(text[c], *glyph, text[c+1]) * x_scale;
	#endif
			}
		}
	}

	void Font::drawTextLineJustified (const std::wstring& text, const Rect& draw_area, const vec3& position, const Rect& clip_rect, const ColorRect& colours, float x_scale, float y_scale)
	{
		drawTextLineJustified(text.data(), text.length(), nullptr, draw_area, position, clip_rect, colours, x_scale, y_scale);
	}

	void Font::drawTextLineJustified (const wchar_t* text, size_t char_count, const float* extent, const Rect& draw_area, const vec3& position, const Rect& clip_rect, const ColorRect& colours, float x_scale, float y_scale)
	{
		if(getCullArea(draw_area, x_scale, y_scale).getIntersection(clip_rect).empty())
			return;

		{
			vec3 cur_pos(position);

			const FontGlyph* glyph;

			// Calculate the length difference between the justified text and the same text, left aligned
			// This space has to be shared between the space characters of the line.
			// Justified, the line is as wide as the area, or as itself when it is wider.
			const float width = extent ? *extent : getTextExtent(text, char_count, x_scale);
			float lost_space = (char_count ? std::max(draw_area.getWidth(), width) : 0.f) - width;

			// The number of spaces and tabs in the current line
			unsigned int space_count = 0;
			size_t c;
			for (c = 0; c < char_count; ++c)
				if ((text[c] == ' ') || (text[c] == '\t'))
					++space_count;

			// The width that must be added to each space character in order to transform the left aligned text in justified text
			float shared_lost_space = 0.0;
			if (space_count > 0)
				shared_lost_space = lost_space / (float)space_count;

			for (c = 0; c < char_count; ++c)
			{
				glyph = getGlyphData(text[c]);

				if (glyph)
				{
					drawGlyph(text[c], *glyph, cur_pos, clip_rect, colours, x_scale, y_scale);

					cur_pos.x += glyph->getAdvance(x_scale);
	#ifdef GUI_KERNING_ENABLED
					if (c < char_count - 1)
						cur_pos.x += getKerning(text[c], *glyph, text[c+1]) * x_scale;
	#endif
					// That's where we adjust the size of each space character
					if ((text[c] == ' ') || (text[c] == '\t'))
						cur_pos.x += shared_lost_space;
				}
			}
		}
	}

	float Font::getFormattedTextExtent (const std::string& text, const Rect& format_area, TextFormatting fmt, float x_scale)
	{
		return getFormattedTextExtent(UTF8ToUTF16(text), format_area, fmt, x_scale);
	}

	float Font::getFormattedTextExtent(const std::wstring& text, const Rect& format_area, TextFormatting fmt, float x_scale)
	{
		float lineWidth;
		float widest = 0;

		size_t lineStart = 0, lineEnd = 0;
		std::wstring	currLine;

		while (lineEnd < text.length())
		{
			if ((lineEnd = text.find_first_of(L"\n", lineStart)) == std::wstring::npos)
			{
				lineEnd = text.length();
			}

			currLine = text.substr(lineStart, lineEnd - lineStart);
			lineStart = lineEnd + 1;	// +1 to skip \n char

			switch(fmt)
			{
			case Centred:
			case RightAligned:
			case LeftAligned:
				lineWidth = getTextExtent(currLine, x_scale);
				break;

			case Justified:
				// usually we use the width of the rect but we have to ensure the current line is not wider than that
				lineWidth = std::max(format_area.getWidth(), getTextExtent(currLine, x_scale));
				break;

			case WordWrapLeftAligned:
			case WordWrapRightAligned:
			case WordWrapCentred:
				lineWidth = getWrappedTextExtent(currLine, format_area.getWidth(), x_scale);
				break;

			case WordWrapJustified:
				// same as above
				lineWidth = std::max(format_area.getWidth(), getWrappedTextExtent(currLine, format_area.getWidth(), x_scale));
				break;

			default:
				throw std::runtime_error("Font::getFormattedTextExtent - Unknown or unsupported TextFormatting value specified.");
			}

			if (lineWidth > widest)
			{
				widest = lineWidth;
			}

		}

		return widest;
	}

	float Font::getWrappedTextExtent(const std::wstring& text, float wrapWidth, float x_scale)
	{
		std::wstring  whitespace = DefaultWhitespace;
		std::wstring	thisWord;
		size_t	currpos;
		float	lineWidth, wordWidth;
		float	widest = 0;

		// get first word.
		currpos = getNextWord (text, 0, UINT_MAX, thisWord);
		lineWidth = getTextExtent (thisWord, x_scale);

		// while there are words left in the string...
		while (std::wstring::npos != text.find_first_not_of (whitespace, currpos))
		{
			// get next word of the string...
			currpos += getNextWord(text, currpos, UINT_MAX, thisWord);
			wordWidth = getTextExtent (thisWord, x_scale);

			// if the new word would make the string too long
			if ((lineWidth + wordWidth) > wrapWidth)
			{
				if (lineWidth > widest)
					widest = lineWidth;

				// remove whitespace from next word - it will form start of next line
				thisWord = thisWord.substr (thisWord.find_first_not_of (whitespace));
				wordWidth = getTextExtent (thisWord, x_scale);

				// reset for a new line.
				lineWidth = 0;
			}

			// add the next word to the line
			lineWidth += wordWidth;
		}

		if (lineWidth > widest)
			widest = lineWidth;

		return widest;
	}


	void Font::rasterize (utf32 start_codepoint, utf32 end_codepoint)
	{
		// do nothing by default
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
