#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Skribidi types, kept out of every file that includes font.h
struct skb_font_collection_t;
struct skb_temp_alloc_t;
struct skb_rasterizer_t;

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
		bool rtl = false;		// of a right-to-left run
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
		/// the paragraph reads right to left
		bool rtl = false;
	};

	/// A text laid out once and kept: every line and glyph of it.
	/// A character's place on its line, from the line's left edge.
	/// Characters drawn by one glyph (a ligature, a cluster) share its
	/// width evenly.
	struct CharBox
	{
		size_t begin, end;		// offsets into the text
		uint32_t cluster;		// the 'offset' of the glyphs that draw it
		float left, right;
		bool rtl;
	};

	struct ShapedText
	{
		std::vector<ShapedGlyph> glyphs;
		std::vector<ShapedLine> lines;
		/// set by the font: the width with every glyph image's right edge,
		/// which can lie past the advance (an italic's overhang)
		mutable std::vector<float> inkWidths;
		/// Computed on first use by shapeForEditing().
		mutable std::vector<CharBox> charBoxes;
	};

	typedef std::shared_ptr<const ShapedText> ShapedTextPtr;

	/// The picture of one glyph of the emoji font.
	struct ColorGlyphImage
	{
		int width = 0, height = 0;
		/// where the picture's top left corner sits from the pen on the
		/// baseline, in pixels, y down
		int left = 0, top = 0;
		/// width * height pixels of RGBA, rows top first, alpha not multiplied in
		std::vector<uint8_t> rgba;
		/// true for a glyph with colours of its own; false for a plain
		/// outline, which is white here and takes the text's colour
		bool coloured = true;
	};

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
		/// Room added after every character, in GUI units: a font made
		/// bolder than its file takes that much more. Set before any text
		/// is laid out.
		void setLetterSpacing(float units) { m_letterSpacing = units; }
		void clear();

		/// Draws emoji with a second font, a colour one (COLR layers and
		/// gradients, or PNG pictures: sbix, CBDT): the font in 'data', which
		/// the caller keeps while the shaper lives, or, with no data, the
		/// font file 'file' (mapped, not read: system emoji fonts are large).
		/// Call after setFont. Its glyphs come back from shape() with
		/// glyph_base added to their index; an emoji it has no glyph for comes
		/// back as the font's own glyph, where the font has one. Returns false
		/// if it cannot be read.
		bool setEmojiFont(const void* data, size_t size, const char* file, uint32_t glyph_base);
		/// How many glyphs the emoji font has: 0 without one.
		uint32_t emojiGlyphCount() const { return m_emojiGlyphs; }
		/// Draws a glyph of the emoji font (its own index, without the base)
		/// at pixels_per_em. False for a glyph that draws nothing.
		bool drawEmojiGlyph(uint32_t glyph, float pixels_per_em, ColorGlyphImage& out);

		/// The glyph indices of fallback fonts start here, each font's
		/// 'glyph_base' a multiple of it: above every glyph of the font
		/// and of the emoji font.
		static const uint32_t FallbackBase = 1u << 24;

		/// Draws the characters the font lacks with another one: the font in
		/// 'data', which the caller keeps while the shaper lives, or, with no
		/// data, the font file 'file' (mapped, not read). Fonts are asked in
		/// the order they were added. Its glyphs come back from shape() with
		/// glyph_base added to their index. Call after setFont. Returns false
		/// if it cannot be read.
		bool addFallbackFont(const void* data, size_t size, const char* file, uint32_t glyph_base);
		/// Calls 'load', before laying a text out, with each of its characters
		/// neither the font nor a fallback has: it adds fallbacks that do.
		void setFallbackLoader(std::function<void(uint32_t codepoint)> load) { m_loadFallbacks = std::move(load); }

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
		/// Lay out a single line with character boxes for caret placement and hit testing.
		ShapedTextPtr shapeForEditing(const wchar_t* text, size_t length);

		size_t memoryUsage() const;

	private:
		void trimCache();
		ShapedTextPtr layout(const wchar_t* text, size_t length, float wrap_width);
		// the fallback layout; 'units' maps code points to wchar_t offsets
		// (empty when they are the same)
		void loadMissingFallbacks(const uint32_t* cps, int32_t count);
		// where in the text the choice of font has to start again
		std::vector<int32_t> returnsToFont(const uint32_t* cps, int32_t count) const;
		void layoutSimple(const uint32_t* cps, int32_t count, const std::vector<uint32_t>& units,
			size_t length, float wrap_width, ShapedText& out) const;

		skb_font_collection_t* m_collection = nullptr;
		skb_temp_alloc_t* m_temp = nullptr;
		skb_rasterizer_t* m_rasterizer = nullptr;	// made when a colour glyph is first drawn
		uint32_t m_mainFont = 0;	// the font's handle
		uint32_t m_selfEmoji = 0;	// the font itself, registered for emoji runs
		uint32_t m_emojiFont = 0;	// the emoji font's handle, 0 without one
		uint32_t m_emojiBase = 0;
		uint32_t m_emojiGlyphs = 0;
		float m_emSize = 0.f;
		float m_letterSpacing = 0.f;
		struct Fallback { uint32_t font; uint32_t glyphBase; };
		std::vector<Fallback> m_fallbacks;
		std::function<void(uint32_t)> m_loadFallbacks;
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
