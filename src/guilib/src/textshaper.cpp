#include "stdafx.h"
#include "textshaper.h"
#include "utils.h"

#include <skribidi/skb_common.h>
#include <skribidi/skb_attributes.h>
#include <skribidi/skb_font_collection.h>
#include <skribidi/skb_layout.h>
#include <skribidi/skb_rasterizer.h>
// for the weight and style Skribidi matches a font by, see addFallbackFont
#include <skb_font_collection_internal.h>

#include <hb.h>
#include <hb-ot.h>
#include <png.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <map>
#include <string_view>

namespace gui
{
	namespace
	{
		// How many laid out texts a font keeps, and how many bytes of them
		const size_t kMaxEntries = 2048;
		const size_t kMaxBytes = 8u << 20;

		size_t entryBytes(const std::wstring& text, const ShapedText& shaped)
		{
			return sizeof(ShapedText) + 64 + text.capacity() * sizeof(wchar_t) + shaped.glyphs.capacity() * sizeof(ShapedGlyph) + shaped.charBoxes.capacity() * sizeof(CharBox) + shaped.lines.capacity() * (sizeof(ShapedLine) + sizeof(float));
		}

		bool isSpace(uint32_t c)
		{
			return c == ' ' || c == '\t' || c == 0x3000;
		}

		// Characters a font draws nothing for when it has no glyph for
		// them: joiners, variation selectors, tags. They never show up
		// as a missing glyph.
		bool isIgnorable(uint32_t c)
		{
			return (c >= 0x200B && c <= 0x200F) || (c >= 0x2060 && c <= 0x206F)
				|| (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || c == 0x034F || c == 0x061C
				|| (c >= 0xE0000 && c <= 0xE0FFF);
		}

		// No picture font has a size past this many pixels an em.
		const unsigned int kMaxPicturePpem = 512;

		// A PNG held in memory as RGBA, alpha not multiplied in.
		bool decodePng(const void* data, size_t size, std::vector<uint8_t>& rgba, int& width, int& height)
		{
			png_image image;
			memset(&image, 0, sizeof(image));
			image.version = PNG_IMAGE_VERSION;
			if (!png_image_begin_read_from_memory(&image, data, size))
				return false;
			image.format = PNG_FORMAT_RGBA;
			// an emoji picture is a few hundred pixels at most
			if (image.width == 0 || image.height == 0 || image.width > 2048 || image.height > 2048)
			{
				png_image_free(&image);
				return false;
			}
			rgba.resize(PNG_IMAGE_SIZE(image));
			width = (int)image.width;
			height = (int)image.height;
			if (!png_image_finish_read(&image, nullptr, rgba.data(), 0, nullptr))
			{
				png_image_free(&image);
				return false;
			}
			return true;
		}

		// How much of each source texel a destination texel covers, along
		// one axis: a box filter, exact for any ratio.
		struct Span { int first; std::vector<float> weights; };
		std::vector<Span> boxSpans(int src, int dst)
		{
			std::vector<Span> spans(dst);
			const float ratio = (float)src / (float)dst;
			for (int i = 0; i < dst; ++i)
			{
				const float a = i * ratio, b = (i + 1) * ratio;
				const int first = std::min((int)std::floor(a), src - 1);
				const int last = std::min(std::max((int)std::ceil(b) - 1, first), src - 1);
				Span& s = spans[i];
				s.first = first;
				float total = 0.f;
				for (int j = first; j <= last; ++j)
				{
					const float w = std::max(std::min(b, (float)(j + 1)) - std::max(a, (float)j), 0.f);
					s.weights.push_back(w);
					total += w;
				}
				if (total <= 0.f)
					s.weights.assign(1, 1.f), total = 1.f;
				for (float& w : s.weights)
					w /= total;
			}
			return spans;
		}

		// Scales RGBA with a box filter. Colours are averaged with their
		// alpha multiplied in, so that clear texels add no colour.
		void resizeRgba(const std::vector<uint8_t>& src, int sw, int sh, std::vector<uint8_t>& dst, int dw, int dh)
		{
			const std::vector<Span> xs = boxSpans(sw, dw), ys = boxSpans(sh, dh);
			std::vector<float> rows((size_t)sh * dw * 4, 0.f);
			for (int y = 0; y < sh; ++y)
				for (int x = 0; x < dw; ++x)
				{
					float acc[4] = { 0.f, 0.f, 0.f, 0.f };
					const Span& s = xs[x];
					for (size_t k = 0; k < s.weights.size(); ++k)
					{
						const uint8_t* p = &src[((size_t)y * sw + s.first + k) * 4];
						const float a = p[3] / 255.f * s.weights[k];
						acc[0] += p[0] * a; acc[1] += p[1] * a; acc[2] += p[2] * a; acc[3] += a;
					}
					memcpy(&rows[((size_t)y * dw + x) * 4], acc, sizeof(acc));
				}
			dst.assign((size_t)dw * dh * 4, 0);
			for (int y = 0; y < dh; ++y)
				for (int x = 0; x < dw; ++x)
				{
					float acc[4] = { 0.f, 0.f, 0.f, 0.f };
					const Span& s = ys[y];
					for (size_t k = 0; k < s.weights.size(); ++k)
					{
						const float* p = &rows[((size_t)(s.first + k) * dw + x) * 4];
						for (int c = 0; c < 4; ++c)
							acc[c] += p[c] * s.weights[k];
					}
					uint8_t* out = &dst[((size_t)y * dw + x) * 4];
					if (acc[3] > 1e-5f)
						for (int c = 0; c < 3; ++c)
							out[c] = (uint8_t)std::min(acc[c] / acc[3] + 0.5f, 255.f);
					out[3] = (uint8_t)std::min(acc[3] * 255.f + 0.5f, 255.f);
				}
		}

		size_t hashKey(std::wstring_view text, float width)
		{
			size_t h = std::hash<std::wstring_view>()(text);
			return h ^ (std::hash<float>()(width) + (size_t)0x9e3779b9u + (h << 6) + (h >> 2));
		}
	}

	TextShaper::TextShaper()
	{
		m_temp = skb_temp_alloc_create(64 * 1024);
	}

	TextShaper::~TextShaper()
	{
		clear();
		if (m_rasterizer)
			skb_rasterizer_destroy(m_rasterizer);
		skb_temp_alloc_destroy(m_temp);
	}

	void TextShaper::clear()
	{
		m_entries.clear();
		m_index.clear();
		m_bytes = 0;
		m_fallback = nullptr;
		m_fallbacks.clear();
		m_loadFallbacks = nullptr;
		m_mainFont = 0;
		m_selfEmoji = m_emojiFont = 0;
		m_emojiBase = m_emojiGlyphs = 0;
		if (m_collection)
		{
			skb_font_collection_destroy(m_collection);
			m_collection = nullptr;
		}
	}

	bool TextShaper::setFont(const void* data, size_t size, float em_size)
	{
		clear();
		m_emSize = em_size;
		if (!data || !size || em_size <= 0.f)
			return false;

		m_collection = skb_font_collection_create();
		if (!m_collection)
			return false;
		// the data stays the font's: nothing to free when Skribidi lets go
		m_mainFont = skb_font_collection_add_font_from_data(m_collection, "font", data, size,
			nullptr, nullptr, SKB_FONT_FAMILY_DEFAULT, nullptr);
		if (!m_mainFont)
		{
			skb_font_collection_destroy(m_collection);
			m_collection = nullptr;
			return false;
		}
		// Skribidi gives emoji runs only to a font of the emoji family: the
		// same face serves them, with whatever emoji glyphs it has.
		m_selfEmoji = skb_font_collection_add_font_from_data(m_collection, "font-emoji", data, size,
			nullptr, nullptr, SKB_FONT_FAMILY_EMOJI, nullptr);
		return true;
	}

	bool TextShaper::setEmojiFont(const void* data, size_t size, const char* file, uint32_t glyph_base)
	{
		if (!m_collection || m_emojiFont)
			return false;
		skb_font_handle_t handle = 0;
		if (data && size)
			handle = skb_font_collection_add_font_from_data(m_collection, "emoji", data, size,
				nullptr, nullptr, SKB_FONT_FAMILY_EMOJI, nullptr);
		else if (file && *file)
			handle = skb_font_collection_add_font(m_collection, file, SKB_FONT_FAMILY_EMOJI, nullptr);
		hb_font_t* font = handle ? skb_font_get_hb_font(m_collection, handle) : nullptr;
		if (!font)
			return false;

		// emoji runs are the emoji font's alone now
		if (m_selfEmoji)
			skb_font_collection_remove_font(m_collection, m_selfEmoji);
		m_selfEmoji = 0;
		m_emojiFont = handle;
		m_emojiBase = glyph_base;
		m_emojiGlyphs = hb_face_get_glyph_count(hb_font_get_face(font));
		// texts laid out before have the font's own emoji glyphs
		m_entries.clear();
		m_index.clear();
		m_bytes = 0;
		return true;
	}

	bool TextShaper::addFallbackFont(const void* data, size_t size, const char* file, uint32_t glyph_base)
	{
		if (!m_collection)
			return false;
		skb_font_handle_t handle = 0;
		if (data && size)
			handle = skb_font_collection_add_font_from_data(m_collection, "fallback", data, size,
				nullptr, nullptr, SKB_FONT_FAMILY_DEFAULT, nullptr);
		else if (file && *file)
			handle = skb_font_collection_add_font(m_collection, file, SKB_FONT_FAMILY_DEFAULT, nullptr);
		if (!handle)
			return false;
		// Among the fonts of a script Skribidi keeps those nearest in
		// stretch, style and weight before it looks at their order. Given
		// the font's own, a fallback never displaces it (a regular one
		// beside a bold face), and the order the fallbacks were added in
		// decides between them.
		const skb_font_t* main = skb_font_collection_get_font(m_collection, m_mainFont);
		if (skb_font_t* added = skb_font_collection_get_font(m_collection, handle))
		{
			added->stretch = main->stretch;
			added->style = main->style;
			added->weight = main->weight;
		}
		m_fallbacks.push_back(Fallback{ handle, glyph_base });
		// texts laid out before lack these glyphs
		m_entries.clear();
		m_index.clear();
		m_bytes = 0;
		return true;
	}

	void TextShaper::loadMissingFallbacks(const uint32_t* cps, int32_t count)
	{
		auto has = [&](uint32_t font, uint32_t c)
		{
			return font && skb_font_collection_font_has_codepoint(m_collection, font, c);
		};
		for (int32_t i = 0; i < count; ++i)
		{
			const uint32_t c = cps[i];
			// controls, spaces and the selectors of a sequence draw nothing
			if (c < 0x80 || isSpace(c) || isIgnorable(c) || has(m_mainFont, c) || has(m_emojiFont, c))
				continue;
			bool found = false;
			for (const Fallback& fallback : m_fallbacks)
				found = found || has(fallback.font, c);
			if (!found)
				m_loadFallbacks(c);
		}
	}

	// Skribidi stays with a font for as long as it has the next character:
	// one fullwidth bracket would draw the English after it in a CJK font.
	// A new content run makes it choose afresh, so one starts wherever the
	// text comes back to a character the font itself has.
	std::vector<int32_t> TextShaper::returnsToFont(const uint32_t* cps, int32_t count) const
	{
		std::vector<int32_t> starts(1, 0);
		hb_unicode_funcs_t* unicode = hb_unicode_funcs_get_default();
		bool away = false;
		for (int32_t i = 0; i < count; ++i)
		{
			const hb_unicode_general_category_t kind = hb_unicode_general_category(unicode, cps[i]);
			// marks and joiners stay with what they follow
			if (isIgnorable(cps[i]) || kind == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK
				|| kind == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK || kind == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK)
				continue;
			const bool own = skb_font_collection_font_has_codepoint(m_collection, m_mainFont, cps[i]);
			// what a joiner joins is one sequence with what came before
			if (own && i > 0 && cps[i - 1] == 0x200D)
				continue;
			if (own && away)
				starts.push_back(i);
			away = !own;
		}
		return starts;
	}

	bool TextShaper::drawEmojiGlyph(uint32_t glyph, float pixels_per_em, ColorGlyphImage& out)
	{
		out = ColorGlyphImage();
		hb_font_t* font = m_emojiFont ? skb_font_get_hb_font(m_collection, m_emojiFont) : nullptr;
		if (!font || glyph >= m_emojiGlyphs || !(pixels_per_em > 0.f))
			return false;
		hb_face_t* face = hb_font_get_face(font);

		// A picture font (sbix, CBDT) holds PNGs at a few sizes: take the
		// one HarfBuzz picks for this size and scale it to the glyph's box.
		// A font may leave a glyph out of some sizes (Apple Color Emoji
		// does, for a few hundred glyphs): then the nearest size that has
		// it, larger ones first.
		if (hb_ot_color_has_png(face))
		{
			hb_font_t* sized = hb_font_create(face);
			std::vector<uint8_t> picture;
			int pw = 0, ph = 0;
			auto read = [&](unsigned int size)
			{
				hb_font_set_ppem(sized, size, size);
				hb_blob_t* blob = hb_ot_color_glyph_reference_png(sized, glyph);
				unsigned int length = 0;
				const char* png = hb_blob_get_data(blob, &length);
				const bool ok = png && length && decodePng(png, length, picture, pw, ph);
				hb_blob_destroy(blob);
				return ok;
			};
			// HarfBuzz gives the smallest size that is no smaller than the
			// one asked for, or the largest: every size is met on the way
			const unsigned int ppem = std::min((unsigned int)std::ceil(pixels_per_em), kMaxPicturePpem);
			bool decoded = read(ppem);
			for (unsigned int size = ppem + 1; !decoded && size <= kMaxPicturePpem; ++size)
				decoded = read(size);
			for (unsigned int size = ppem; !decoded && size > 1; --size)
				decoded = read(size - 1);
			// the box of the picture that was read: 'sized' still asks for it
			hb_glyph_extents_t extents = {};
			const bool boxed = decoded && hb_font_get_glyph_extents(sized, glyph, &extents);
			hb_font_destroy(sized);
			if (boxed)
			{
				const float scale = pixels_per_em / (float)hb_face_get_upem(face);
				// Apple Color Emoji's pictures stand on the baseline as the
				// font describes them, and macOS draws them lower: a picture
				// that stands exactly on the baseline is centred between the
				// font's ascender and descender instead.
				float drop = 0.f;
				hb_font_extents_t line;
				if (extents.y_bearing + extents.height == 0 && hb_font_get_h_extents(font, &line))
					drop = std::max(extents.y_bearing * 0.5f - (line.ascender + line.descender) * 0.5f, 0.f);
				const int x0 = (int)std::floor(extents.x_bearing * scale);
				const int y0 = (int)std::floor((drop - extents.y_bearing) * scale);
				const int x1 = (int)std::ceil((extents.x_bearing + extents.width) * scale);
				const int y1 = y0 + (int)std::ceil(-extents.height * scale);
				if (x1 > x0 && y1 > y0 && x1 - x0 <= 4096 && y1 - y0 <= 4096)
				{
					out.left = x0;
					out.top = y0;
					out.width = x1 - x0;
					out.height = y1 - y0;
					resizeRgba(picture, pw, ph, out.rgba, out.width, out.height);
					return true;
				}
			}
		}

		// Everything else is drawn from outlines: COLR layers and gradients
		// in their colours, a plain glyph in white.
		const skb_font_t* sfont = skb_font_collection_get_font(m_collection, m_emojiFont);
		if (!sfont)
			return false;
		const skb_rect2i_t box = skb_rasterizer_get_glyph_dimensions(glyph, sfont, pixels_per_em, 1);
		if (box.width <= 0 || box.height <= 0 || box.width > 4096 || box.height > 4096)
			return false;
		if (!m_rasterizer)
			m_rasterizer = skb_rasterizer_create(nullptr);
		if (!m_rasterizer)
			return false;
		out.left = box.x;
		out.top = box.y;
		out.width = box.width;
		out.height = box.height;
		out.rgba.assign((size_t)box.width * box.height * 4, 0);
		out.coloured = hb_ot_color_glyph_has_paint(face, glyph)
			|| hb_ot_color_glyph_get_layers(face, glyph, 0, nullptr, nullptr) > 0;
		skb_image_t target;
		target.buffer = out.rgba.data();
		target.width = box.width;
		target.height = box.height;
		target.stride_bytes = box.width * 4;
		target.bpp = 4;
		const bool drawn = skb_rasterizer_draw_color_glyph(m_rasterizer, m_temp, glyph, sfont, pixels_per_em,
			SKB_RASTERIZE_ALPHA_MASK, -box.x, -box.y, &target);
		skb_temp_alloc_reset(m_temp);
		// Skribidi's picture has alpha multiplied in; the GUI's textures do not
		bool any = false;
		for (size_t i = 0; drawn && i < out.rgba.size(); i += 4)
		{
			const unsigned int a = out.rgba[i + 3];
			any = any || a;
			if (a && a < 255)
				for (int c = 0; c < 3; ++c)
					out.rgba[i + c] = (uint8_t)std::min((out.rgba[i + c] * 255u + a / 2) / a, 255u);
		}
		// a glyph with a box and nothing in it (a picture font's glyph that
		// has no picture) draws nothing
		if (!any)
			out = ColorGlyphImage();
		return any;
	}

	size_t TextShaper::memoryUsage() const
	{
		return sizeof(*this) + m_bytes + m_index.size() * (sizeof(std::pair<size_t, Entries::iterator>) + 16);
	}

	ShapedTextPtr TextShaper::shape(const wchar_t* text, size_t length, float wrap_width)
	{
		if (!(wrap_width > 0.f))
			wrap_width = 0.f;

		const std::wstring_view view(text, length);
		const size_t hash = hashKey(view, wrap_width);
		auto range = m_index.equal_range(hash);
		for (auto it = range.first; it != range.second; ++it)
		{
			const Entry& entry = *it->second;
			if (entry.width == wrap_width && entry.text == view)
			{
				// most recently used goes first
				m_entries.splice(m_entries.begin(), m_entries, it->second);
				return entry.shaped;
			}
		}

		ShapedTextPtr shaped = layout(text, length, wrap_width);

		m_entries.push_front(Entry{ std::wstring(view), wrap_width, hash, shaped });
		m_index.emplace(hash, m_entries.begin());
		m_bytes += entryBytes(m_entries.front().text, *shaped);
		trimCache();
		return shaped;
	}

	void TextShaper::trimCache()
	{
		while (m_entries.size() > 1 && (m_entries.size() > kMaxEntries || m_bytes > kMaxBytes))
		{
			Entries::iterator last = std::prev(m_entries.end());
			auto found = m_index.equal_range(last->hash);
			for (auto it = found.first; it != found.second; ++it)
				if (it->second == last)
				{
					m_index.erase(it);
					break;
				}
			m_bytes -= std::min(m_bytes, entryBytes(last->text, *last->shaped));
			m_entries.erase(last);
		}
	}

	namespace
	{
		void buildCharBoxes(const ShapedText& shaped, const std::wstring& text)
		{
			// each cluster's extent, by where its characters start
			struct Extent
			{
				float left, right;
				bool rtl;
			};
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
		}
	}

	ShapedTextPtr TextShaper::shapeForEditing(const wchar_t* text, size_t length)
	{
		const ShapedTextPtr shaped = shape(text, length, 0.f);
		if (shaped->charBoxes.empty() && !shaped->glyphs.empty())
		{
			// shape() puts this line first on both a cache hit and a miss.
			buildCharBoxes(*shaped, m_entries.front().text);
			m_bytes += shaped->charBoxes.capacity() * sizeof(CharBox);
			trimCache();
		}
		return shaped;
	}

	ShapedTextPtr TextShaper::layout(const wchar_t* text, size_t length, float wrap_width)
	{
		std::shared_ptr<ShapedText> result = std::make_shared<ShapedText>();

		// Skribidi reads UTF-32. The GUI's text is UTF-16 even where wchar_t
		// is 32-bit (UTF8ToUTF16 makes it), so surrogate pairs are joined
		// on every platform, and each code point remembers where it starts
		// in the text, so carets land in the caller's units.
		auto isSurrogate = [](wchar_t c) { return (uint32_t)c >= 0xD800 && (uint32_t)c < 0xE000; };
		std::vector<uint32_t> codepoints;
		std::vector<uint32_t> units;	// code point -> wchar_t offset; empty when they are the same
		const uint32_t* cps = nullptr;
		int32_t count = 0;
		if (sizeof(wchar_t) == 4 && std::none_of(text, text + length, isSurrogate))
		{
			cps = reinterpret_cast<const uint32_t*>(text);
			count = (int32_t)length;
		}
		else
		{
			codepoints.reserve(length);
			units.reserve(length + 1);
			for (size_t i = 0; i < length; ++i)
			{
				// a 32-bit wchar_t may already hold a whole code point
				uint32_t c = sizeof(wchar_t) == 4 ? (uint32_t)text[i] : (uint32_t)(uint16_t)text[i];
				units.push_back((uint32_t)i);
				if (c >= 0xD800 && c < 0xDC00 && i + 1 < length)
				{
					const uint32_t low = sizeof(wchar_t) == 4 ? (uint32_t)text[i + 1] : (uint32_t)(uint16_t)text[i + 1];
					if (low >= 0xDC00 && low < 0xE000)
					{
						c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
						++i;
					}
				}
				codepoints.push_back(c);
			}
			cps = codepoints.data();
			count = (int32_t)codepoints.size();
		}
		auto toUnits = [&](int32_t cp) -> uint32_t
		{
			if (units.empty())
				return (uint32_t)cp;
			return cp < (int32_t)units.size() ? units[cp] : (uint32_t)length;
		};

		if (!m_collection && m_fallback && count > 0)
		{
			layoutSimple(cps, count, units, length, wrap_width, *result);
			result->inkWidths.assign(result->lines.size(), -1.f);
			return result;
		}
		if (!m_collection || count == 0)
		{
			result->lines.push_back(ShapedLine());
			result->lines.back().end = (uint32_t)length;
			result->inkWidths.assign(1, -1.f);
			return result;
		}

		if (m_loadFallbacks)
			loadMissingFallbacks(cps, count);

		const bool wrap = wrap_width > 0.f;
		skb_attribute_t attributes[4] = {
			skb_attribute_make_font_size(m_emSize),
			skb_attribute_make_horizontal_align(SKB_ALIGN_LEFT),
			skb_attribute_make_text_wrap(wrap ? SKB_WRAP_WORD_CHAR : SKB_WRAP_NONE),
			skb_attribute_make_letter_spacing(m_letterSpacing),
		};
		skb_attribute_set_t layout_attributes = {};
		layout_attributes.attributes = attributes;
		layout_attributes.attributes_count = m_letterSpacing != 0.f ? 4 : 3;

		skb_layout_params_t params = {};
		params.font_collection = m_collection;
		params.layout_width = wrap ? wrap_width : -1.f;
		params.layout_height = -1.f;
		params.layout_attributes = layout_attributes;

		std::vector<skb_content_run_t> content;
		if (!m_fallbacks.empty())
		{
			const std::vector<int32_t> starts = returnsToFont(cps, count);
			for (size_t i = 0; i < starts.size(); ++i)
			{
				const int32_t end = i + 1 < starts.size() ? starts[i + 1] : count;
				content.push_back(skb_content_run_make_utf32(cps + starts[i], end - starts[i], skb_attribute_set_t{}, 0));
			}
		}
		skb_layout_t* layout = content.size() > 1
			? skb_layout_create_from_runs(m_temp, &params, content.data(), (int32_t)content.size())
			: skb_layout_create_utf32(m_temp, &params, cps, count, skb_attribute_set_t{});
		skb_temp_alloc_reset(m_temp);
		if (!layout)
		{
			result->lines.push_back(ShapedLine());
			result->lines.back().end = (uint32_t)length;
			result->inkWidths.assign(1, -1.f);
			return result;
		}

		const skb_layout_line_t* lines = skb_layout_get_lines(layout);
		const int32_t line_count = skb_layout_get_lines_count(layout);
		const skb_layout_run_t* runs = skb_layout_get_layout_runs(layout);
		const skb_glyph_t* glyphs = skb_layout_get_glyphs(layout);
		const skb_cluster_t* clusters = skb_layout_get_clusters(layout);
		const skb_text_property_t* props = skb_layout_get_text_properties(layout);

		result->glyphs.reserve(skb_layout_get_glyphs_count(layout));
		// the font itself stands in for emoji the emoji font lacks
		hb_font_t* main_font = m_emojiFont ? skb_font_get_hb_font(m_collection, m_mainFont) : nullptr;
		hb_font_t* emoji_font = main_font ? skb_font_get_hb_font(m_collection, m_emojiFont) : nullptr;
		const float main_scale = main_font ? m_emSize / (float)hb_face_get_upem(hb_font_get_face(main_font)) : 0.f;
		struct Replaced { size_t glyph; float x; float wider; };
		std::vector<Replaced> replaced;
		for (int32_t li = 0; li < line_count; ++li)
		{
			const skb_layout_line_t& line = lines[li];
			int32_t start = line.text_range.start;
			int32_t end = line.text_range.end;
			// A line that wrapping ended loses the whitespace it broke at:
			// it is not drawn, measured, or widened by justification.
			if (wrap && li + 1 < line_count)
				while (end > start && (props[end - 1].flags & SKB_TEXT_PROP_WHITESPACE))
					--end;

			ShapedLine shaped;
			shaped.firstGlyph = (uint32_t)result->glyphs.size();
			shaped.begin = toUnits(start);
			shaped.rtl = skb_is_rtl(skb_layout_get_resolved_direction(layout));
			shaped.end = toUnits(end);

			float left = FLT_MAX;
			for (int32_t ri = line.layout_run_range.start; ri < line.layout_run_range.end; ++ri)
			{
				const skb_layout_run_t& run = runs[ri];
				if (run.type != SKB_CONTENT_RUN_UTF8 && run.type != SKB_CONTENT_RUN_UTF32)
					continue;
				// the emoji font's glyphs follow the font's own in the glyph table
				const bool emoji_run = m_emojiFont && run.font_handle == m_emojiFont;
				uint32_t glyph_base = emoji_run ? m_emojiBase : 0;
				for (const Fallback& fallback : m_fallbacks)
					if (run.font_handle == fallback.font)
						glyph_base = fallback.glyphBase;
				const bool rtl = skb_is_rtl((skb_text_direction_t)run.direction);
				int32_t missing_cluster = -1, missing_next = 0;
				for (int32_t gi = run.glyph_range.start; gi < run.glyph_range.end; ++gi)
				{
					const skb_glyph_t& g = glyphs[gi];
					const int32_t offset = clusters[g.cluster_idx].text_offset;
					if (offset < start || offset >= end)
						continue;

					ShapedGlyph out;
					out.x = g.offset_x;
					out.y = g.offset_y - line.baseline;
					out.advance = g.advance_x;
					out.glyph = g.gid ? glyph_base + g.gid : 0;
					// An emoji the emoji font has no glyph for is drawn by
					// the font itself, where it has one: its glyph and its
					// width take the missing glyph's place. In a sequence
					// the missing glyphs stand for the characters the emoji
					// font lacks, in the order the run is drawn in.
					if (emoji_run && !g.gid && main_font && emoji_font)
					{
						if (g.cluster_idx != missing_cluster)
						{
							missing_cluster = g.cluster_idx;
							missing_next = 0;
						}
						// each missing glyph takes the next such character:
						// the cluster is read once, however many it has
						const skb_cluster_t& cluster = clusters[g.cluster_idx];
						uint32_t lacking = 0;
						while (!lacking && missing_next < cluster.text_count)
						{
							const int32_t k = missing_next++;
							const uint32_t c = cps[cluster.text_offset + (rtl ? cluster.text_count - 1 - k : k)];
							hb_codepoint_t has = 0;
							if (!isIgnorable(c) && !(hb_font_get_nominal_glyph(emoji_font, c, &has) && has))
								lacking = c;
						}
						hb_codepoint_t own = 0;
						if (lacking && hb_font_get_nominal_glyph(main_font, lacking, &own) && own)
						{
							out.glyph = own;
							out.advance = hb_font_get_glyph_h_advance(main_font, own) * main_scale;
							replaced.push_back(Replaced{ result->glyphs.size(), g.offset_x, out.advance - g.advance_x });
						}
					}
					out.offset = toUnits(offset);
					out.space = isSpace(cps[offset]);
					out.rtl = rtl;
					result->glyphs.push_back(out);
					// marks hang off their base and do not start the line
					if (g.advance_x != 0.f || left == FLT_MAX)
						left = std::min(left, g.offset_x);
				}
			}

			shaped.glyphCount = (uint32_t)result->glyphs.size() - shaped.firstGlyph;
			// What stands right of a replaced glyph moves by the difference
			// between the two widths. A missing glyph may have no width:
			// then what follows it in the line stands at the same place.
			if (!replaced.empty())
			{
				std::vector<float> at(shaped.glyphCount);
				for (uint32_t i = 0; i < shaped.glyphCount; ++i)
					at[i] = result->glyphs[shaped.firstGlyph + i].x;
				for (const Replaced& r : replaced)
					for (uint32_t i = 0; i < shaped.glyphCount; ++i)
						if (at[i] > r.x || (at[i] == r.x && shaped.firstGlyph + i > r.glyph))
							result->glyphs[shaped.firstGlyph + i].x += r.wider;
				replaced.clear();
			}
			float right = 0.f;
			if (left == FLT_MAX)
				left = 0.f;
			for (uint32_t i = 0; i < shaped.glyphCount; ++i)
			{
				ShapedGlyph& g = result->glyphs[shaped.firstGlyph + i];
				g.x -= left;
				right = std::max(right, g.x + g.advance);
			}
			shaped.advance = right;
			result->lines.push_back(shaped);
		}

		if (result->lines.empty())
		{
			ShapedLine empty;
			empty.end = (uint32_t)length;
			result->lines.push_back(empty);
		}
		result->inkWidths.assign(result->lines.size(), -1.f);

		skb_layout_destroy(layout);
		return result;
	}

	void TextShaper::layoutSimple(const uint32_t* cps, int32_t count, const std::vector<uint32_t>& units,
		size_t length, float wrap_width, ShapedText& out) const
	{
		auto toUnits = [&](size_t cp) -> uint32_t
		{
			if (units.empty())
				return (uint32_t)cp;
			return cp < units.size() ? units[cp] : (uint32_t)length;
		};

		std::vector<uint32_t> gids((size_t)count);
		std::vector<float> advances((size_t)count);
		for (int32_t i = 0; i < count; ++i)
			gids[i] = m_fallback(cps[i], advances[i]);

		auto addLine = [&](size_t begin, size_t end)
		{
			ShapedLine line;
			line.firstGlyph = (uint32_t)out.glyphs.size();
			line.begin = toUnits(begin);
			line.end = toUnits(end);
			float pen = 0.f;
			for (size_t i = begin; i < end; ++i)
			{
				ShapedGlyph g;
				g.x = pen;
				g.advance = advances[i];
				g.glyph = gids[i];
				g.offset = toUnits(i);
				g.space = isSpace(cps[i]);
				out.glyphs.push_back(g);
				pen += advances[i];
			}
			line.glyphCount = (uint32_t)(end - begin);
			line.advance = pen;
			out.lines.push_back(line);
		};

		// Greedy wrapping: a line breaks after the last space that fits, or
		// inside a word that is wider than the line. Spaces never break a
		// line by themselves: they hang past its end and are left out.
		const size_t n = (size_t)count;
		const bool wrap = wrap_width > 0.f;
		size_t line_start = 0, last_space = SIZE_MAX, i = 0;
		float width = 0.f;
		while (i < n)
		{
			if (wrap && i > line_start && !isSpace(cps[i]) && width + advances[i] > wrap_width)
			{
				size_t end = i, next = i;
				if (last_space != SIZE_MAX && last_space > line_start)
				{
					end = last_space;
					next = last_space + 1;
				}
				while (end > line_start && isSpace(cps[end - 1]))
					--end;
				while (next < n && isSpace(cps[next]))
					++next;
				addLine(line_start, end);
				line_start = i = next;
				last_space = SIZE_MAX;
				width = 0.f;
				continue;
			}
			if (isSpace(cps[i]))
				last_space = i;
			width += advances[i];
			++i;
		}
		addLine(line_start, n);
	}
}
