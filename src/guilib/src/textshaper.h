#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// Skribidi types, kept out of every file that includes font.h
struct skb_font_collection_t;
struct skb_temp_alloc_t;

namespace gui
{
	/// A glyph placed on its line. x runs from the line's left edge; y is
	/// how far the glyph sits below the baseline (0 for most text). The
	/// glyph draws the characters from 'offset' on, in the text's own units
	/// (wchar_t), which is where a caret placed on it lands.
	struct ShapedGlyph
	{
		float x = 0.f;
		float y = 0.f;
		float advance = 0.f;
		uint32_t glyph = 0;		// glyph index in the font
		uint32_t offset = 0;
		bool space = false;		// a space or a tab: justified text widens it
	};

	/// One line of a shaped text: its glyphs in visual order, left to right.
	struct ShapedLine
	{
		uint32_t firstGlyph = 0;
		uint32_t glyphCount = 0;
		/// the characters [begin, end) of the text it shows; a line that
		/// wrapping ended leaves the whitespace it broke at out
		uint32_t begin = 0;
		uint32_t end = 0;
		/// from the left edge to where the pen stops after the last glyph
		float advance = 0.f;
	};

	/// A text laid out once and kept: every line and glyph of it.
	struct ShapedText
	{
		std::vector<ShapedGlyph> glyphs;
		std::vector<ShapedLine> lines;
		/// set by the font: the width with every glyph image's right edge,
		/// which can lie past the advance (an italic's overhang)
		mutable std::vector<float> inkWidths;
	};

	typedef std::shared_ptr<const ShapedText> ShapedTextPtr;

	/// Shapes and lays out text with Skribidi: HarfBuzz picks and places the
	/// glyphs (kerning, ligatures, marks, Arabic and Indic forms), SheenBidi
	/// orders right-to-left runs, and lines break where Unicode allows.
	/// Results are cached by text and width, so text drawn every frame is
	/// laid out once.
	class TextShaper
	{
	public:
		TextShaper();
		~TextShaper();
		TextShaper(const TextShaper&) = delete;
		TextShaper& operator=(const TextShaper&) = delete;

		/// Uses the font in 'data' (kept by the caller while the shaper
		/// lives) at 'size' GUI units per em. Returns false if Skribidi cannot
		/// read it; shape() then uses the fallback, or lays out nothing.
		bool setFont(const void* data, size_t size, float em_size);
		void clear();

		/// A character's glyph index (0 when the font has none) and its
		/// advance in GUI units
		typedef std::function<uint32_t(uint32_t codepoint, float& advance)> GlyphLookup;
		/// Lays text out with this lookup when Skribidi cannot read the font
		/// (FreeType reads formats HarfBuzz does not: PCF, BDF, Type 1, WOFF):
		/// a glyph per character, no shaping or reordering, lines broken at
		/// spaces. Set after setFont; clear() forgets it.
		void setFallback(GlyphLookup lookup) { m_fallback = std::move(lookup); }

		/// Lays out a paragraph (no line feeds). With wrap_width > 0, lines
		/// break to fit it; otherwise the text is one line.
		ShapedTextPtr shape(const wchar_t* text, size_t length, float wrap_width);

		size_t memoryUsage() const;

	private:
		ShapedTextPtr layout(const wchar_t* text, size_t length, float wrap_width);
		// the fallback layout; 'units' maps code points to wchar_t offsets
		// (empty when they are the same)
		void layoutSimple(const uint32_t* cps, int32_t count, const std::vector<uint32_t>& units,
			size_t length, float wrap_width, ShapedText& out) const;

		skb_font_collection_t* m_collection = nullptr;
		skb_temp_alloc_t* m_temp = nullptr;
		float m_emSize = 0.f;
		GlyphLookup m_fallback;

		// The cache, most recently used first. Entries are found by the hash
		// of their text and width, then compared, so that finding one needs
		// no copy of the text.
		struct Entry
		{
			std::wstring text;
			float width;
			size_t hash;
			ShapedTextPtr shaped;
		};
		typedef std::list<Entry> Entries;
		Entries m_entries;
		std::unordered_multimap<size_t, Entries::iterator> m_index;
		size_t m_bytes = 0;
	};
}
