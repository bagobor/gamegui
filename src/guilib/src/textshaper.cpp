#include "stdafx.h"
#include "textshaper.h"

#include <skribidi/skb_common.h>
#include <skribidi/skb_attributes.h>
#include <skribidi/skb_font_collection.h>
#include <skribidi/skb_layout.h>

#include <algorithm>
#include <cfloat>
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
			return sizeof(ShapedText) + 64 + text.capacity() * sizeof(wchar_t)
				+ shaped.glyphs.capacity() * sizeof(ShapedGlyph)
				+ shaped.lines.capacity() * (sizeof(ShapedLine) + sizeof(float));
		}

		bool isSpace(uint32_t c)
		{
			return c == ' ' || c == '\t' || c == 0x3000;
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
		skb_temp_alloc_destroy(m_temp);
	}

	void TextShaper::clear()
	{
		m_entries.clear();
		m_index.clear();
		m_bytes = 0;
		m_fallback = nullptr;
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
		if (!skb_font_collection_add_font_from_data(m_collection, "font", data, size,
				nullptr, nullptr, SKB_FONT_FAMILY_DEFAULT, nullptr))
		{
			skb_font_collection_destroy(m_collection);
			m_collection = nullptr;
			return false;
		}
		// Skribidi gives emoji runs only to a font of the emoji family: the
		// same face serves them, with whatever emoji glyphs it has.
		skb_font_collection_add_font_from_data(m_collection, "font-emoji", data, size,
			nullptr, nullptr, SKB_FONT_FAMILY_EMOJI, nullptr);
		return true;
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

		const bool wrap = wrap_width > 0.f;
		skb_attribute_t attributes[3] = {
			skb_attribute_make_font_size(m_emSize),
			skb_attribute_make_horizontal_align(SKB_ALIGN_LEFT),
			skb_attribute_make_text_wrap(wrap ? SKB_WRAP_WORD_CHAR : SKB_WRAP_NONE),
		};
		skb_attribute_set_t layout_attributes = {};
		layout_attributes.attributes = attributes;
		layout_attributes.attributes_count = 3;

		skb_layout_params_t params = {};
		params.font_collection = m_collection;
		params.layout_width = wrap ? wrap_width : -1.f;
		params.layout_height = -1.f;
		params.layout_attributes = layout_attributes;

		skb_layout_t* layout = skb_layout_create_utf32(m_temp, &params, cps, count, skb_attribute_set_t{});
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
			shaped.end = toUnits(end);

			float left = FLT_MAX;
			for (int32_t ri = line.layout_run_range.start; ri < line.layout_run_range.end; ++ri)
			{
				const skb_layout_run_t& run = runs[ri];
				if (run.type != SKB_CONTENT_RUN_UTF8 && run.type != SKB_CONTENT_RUN_UTF32)
					continue;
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
					out.glyph = g.gid;
					out.offset = toUnits(offset);
					out.space = isSpace(cps[offset]);
					result->glyphs.push_back(out);
					// marks hang off their base and do not start the line
					if (g.advance_x != 0.f || left == FLT_MAX)
						left = std::min(left, g.offset_x);
				}
			}

			shaped.glyphCount = (uint32_t)result->glyphs.size() - shaped.firstGlyph;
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
