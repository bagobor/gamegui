#pragma once

#include <unordered_map>
#include <utility>
#include "colorRect.h"
#include "textformatting.h"
#include "imagesetmanager.h"
#include "texteffects.h"
#include "textshaper.h"

namespace gui
{
	class Image;
	class Imageset;
	class Renderer;

	typedef unsigned int utf32;

	/// What a font adds to the shapes in its file, as flags: a bolder
	/// outline, a slant. For a family with no bold or italic file.
	enum FontStyle
	{
		FontPlain = 0,
		FontSynthBold = 1,
		FontSynthItalic = 2
	};

	class FontGlyph
	{
	public:
		FontGlyph () : m_image (nullptr), m_advance (0.f), m_xoffset(0.f), m_yoffset(0.f), m_rect(0.f, 0.f, 0.f, 0.f), m_isLoaded(false), m_width(0.f), m_height(0.f) {}
		FontGlyph (float advance) : m_image (nullptr), m_advance (advance), m_xoffset(0.f), m_yoffset(0.f), m_rect(0.f, 0.f, 0.f, 0.f), m_isLoaded(false), m_width(0.f), m_height(0.f) {}

		const Image* getImage () const { return m_image; }
		//const imageset* getImageset () const { return m_image->getImageset (); }

		void SetSize(float w, float h) {m_width = w; m_height = h;}

		Size getSize (float x_scale, float y_scale) const
		{
			return Size(m_width*x_scale ,m_height*y_scale);
		}

		float getWidth (float x_scale) const { return m_width * x_scale; }
		float getHeight(float y_scale) const { return m_height * y_scale; }
		float getRenderedAdvance(float x_scale) const { return (m_width + getOffsetX()) * x_scale; }
		float getAdvance (float x_scale = 1.0) const { return m_advance * x_scale; }

		float getOffsetX() const { return m_xoffset; }
		float getOffsetY() const { return m_yoffset; }
		void setOffsetX(float x) { m_xoffset = x; }
		void setOffsetY(float y) { m_yoffset = y; }

		void setRect(Rect& rc) { m_rect = rc; }
		const Rect& getRect() const { return m_rect; }

		bool isLoaded() const { return m_isLoaded; }

		void setAdvance (float advance) { m_advance = advance; }
		void setImage (const Image* image) { m_image = image; }

		/// The glyph's distance field, which text effects are drawn from, or
		/// null until an effect first needs it. Its area is where the field
		/// sits relative to the glyph's own image, in GUI units: it is larger
		/// by the field's reach on every side.
		const Image* getDistanceField() const { return m_field; }
		const Rect& getDistanceFieldArea() const { return m_fieldArea; }
		void setDistanceField(const Image* image, const Rect& area) { m_field = image; m_fieldArea = area; }

		/// A glyph with colours of its own (a colour emoji): it is drawn as
		/// it is, and takes only the text's transparency.
		bool isColoured() const { return m_coloured; }
		void setColoured(bool coloured) { m_coloured = coloured; }
	private:
		const Image* m_image;
		float m_advance;
		float m_xoffset;
		float m_yoffset;
		Rect m_rect;
		bool m_isLoaded;

		// size in pixels
		float m_width, m_height;

		const Image* m_field = nullptr;
		Rect m_fieldArea = Rect(0.f, 0.f, 0.f, 0.f);
		bool m_coloured = false;
	};

	class  Font
	{
	public:
		/// Color value used whenever a color is not specified.
		static const argb_t DefaultColour;
		static const std::wstring	DefaultWhitespace;		//!< The default set of whitespace
		static const std::wstring	DefaultAlphanumerical;	//!< default set of alphanumerical.
		static const std::wstring	DefaultWrapDelimiters;	//!< The default set of word-wrap delimiters

		virtual ~Font ();

		/// Whether the font has a glyph for the character.
		bool isCodepointAvailable (utf32 cp) const { return getCodepointGlyph(cp) != 0; }

		/// The system's colour emoji font files to try, likeliest first.
		static std::vector<std::string> systemEmojiFonts ();
		/// The system's font files for scripts a GUI font often lacks (CJK,
		/// Thai, Indic and more), in the order to look through them. Only
		/// the files that exist.
		static std::vector<std::string> systemFallbackFonts ();

		/// The fallback files that were named and could not be read.
		const std::vector<std::string>& unreadFallbacks () const { return m_unreadFallbacks; }

		/// True when a second, colour font draws this font's emoji.
		bool hasEmojiFont () const { return m_emojiBase != 0xFFFFFFFFu; }

		/// Draws text; with effects, their layers go under all of its glyphs.
		size_t drawText (const std::string& text, const Rect& draw_area, float z, const Rect& clip_rect,
						TextFormatting fmt, const ColorRect& colours, float x_scale = 1.0f, float y_scale = 1.0f,
						const TextEffects* effects = nullptr);

		size_t drawText (const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect,
						 TextFormatting fmt, const ColorRect& colours, float x_scale = 1.0f, float y_scale = 1.0f,
						 const TextEffects* effects = nullptr);

		/// Draws only the effects' layers of the text, none of its glyphs;
		/// nothing when effects is null or draws nothing. For text drawn in
		/// parts, draw every part's effects first and then the parts with
		/// drawText and no effects, so that no part's effects cover another
		/// part's glyphs.
		void drawTextEffects (const std::string& text, const Rect& draw_area, float z, const Rect& clip_rect,
							  TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale,
							  const TextEffects* effects);

		void drawTextEffects (const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect,
							  TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale,
							  const TextEffects* effects);

		size_t drawText (const std::string& text, const Rect& draw_area, float z, const Rect& clip_rect,
							TextFormatting fmt, float x_scale = 1.0f, float y_scale = 1.0f)
		{
			return drawText (text, draw_area, z, clip_rect, fmt, ColorRect(DefaultColour), x_scale, y_scale);
		}

		void drawText (const std::string& text, const Rect& draw_area, float z, const Rect& clip_rect, float x_scale = 1.0f, float y_scale = 1.0f)
		{
			drawText (text, draw_area, z, clip_rect, LeftAligned, ColorRect(DefaultColour), x_scale, y_scale);
		}

		size_t drawText (const std::string& text, const Rect& draw_area, float z, TextFormatting fmt, const ColorRect& colours, float x_scale = 1.0f, float y_scale = 1.0f)
		{
			return drawText (text, draw_area, z, draw_area, fmt, colours, x_scale, y_scale);
		}

		size_t drawText (const std::string& text, const Rect& draw_area, float z, TextFormatting fmt, float x_scale = 1.0f, float y_scale = 1.0f)
		{
			return drawText (text, draw_area, z, draw_area, fmt, ColorRect(DefaultColour), x_scale, y_scale);
		}

		void drawText (const std::string& text, const Rect& draw_area, float z, float x_scale = 1.0f, float y_scale = 1.0f)
		{
			drawText (text, draw_area, z, draw_area, LeftAligned, ColorRect(DefaultColour), x_scale, y_scale);
		}

		void drawText (const std::string& text, const vec3& position, const Rect& clip_rect, const ColorRect& colours, float x_scale = 1.0f, float y_scale = 1.0f)
		{
			drawText (text, Rect (position.x, position.y, position.x, position.y), position.z, clip_rect, LeftAligned, colours, x_scale, y_scale);
		}

		void drawText (const std::string& text, const vec3& position, const Rect& clip_rect, float x_scale = 1.0f, float y_scale = 1.0f)
		{
			drawText (text, Rect (position.x, position.y, position.x, position.y), position.z, clip_rect, LeftAligned, ColorRect(DefaultColour), x_scale, y_scale);
		}

		void setSpacing(float spacing) { m_spacing = spacing; }
		float getSpacing() const { return m_spacing; }

		/// A black copy of each line under it, so many units down and to the
		/// right, as transparent as the text; 0 draws none. A colour emoji
		/// has none.
		void setShadow(float offset) { m_shadow = offset; }
		float getShadow() const { return m_shadow; }

		/// Where the parts of one line of text are on the screen, from its left
		/// edge, by its shaped glyphs: positions are offsets into the text.
		/// The caret before the character at 'pos': at the trailing edge of
		/// the one before it, which in right-to-left text is its left.
		float getCaretX (const std::wstring& line, size_t pos);
		/// The stretches, left to right, that the characters [from, to) cover:
		/// more than one where left-to-right and right-to-left text mix.
		void getTextSpans (const std::wstring& line, size_t from, size_t to, std::vector<std::pair<float, float> >& spans);
		/// True when the line reads right to left.
		bool isRightToLeft (const std::wstring& line);

		/// Sets the spacing for as long as it lives, then puts the old one
		/// back: a font is shared, so a window's own spacing lasts only
		/// while it measures or draws.
		class SpacingScope
		{
		public:
			SpacingScope(Font* font, float spacing) : m_font(font), m_old(font ? font->m_spacing : 1.f)
			{
				if (m_font) m_font->m_spacing = spacing;
			}
			~SpacingScope() { if (m_font) m_font->m_spacing = m_old; }
			SpacingScope(const SpacingScope&) = delete;
			SpacingScope& operator=(const SpacingScope&) = delete;
		private:
			Font* m_font;
			float m_old;
		};

		float getLineSpacing (float y_scale = 1.0f) const { return m_height * y_scale * getSpacing(); }
		float getFontHeight (float y_scale = 1.0f) const { return (m_ascender - m_descender) * y_scale; }
		float getBaseline (float y_scale = 1.0f) const { return m_ascender * y_scale; }
		float getTextExtent (const std::wstring& text, float x_scale = 1.0f);
		float getTextExtent (const std::string& text, float x_scale = 1.0f);

		size_t getCharAtPixel (const std::string& text, float pixel, float x_scale = 1.0f);
		size_t getCharAtPixel (const std::wstring& text, float pixel, float x_scale = 1.0f) { return getCharAtPixel(text, 0, pixel, x_scale); }

		size_t getCharAtPixel (const std::wstring& text, size_t start_char, float pixel, float x_scale = 1.0f);

		size_t getFormattedLineCount(const std::string& text, const Rect& format_area, TextFormatting fmt, float x_scale = 1.0f);
		size_t getFormattedLineCount (const std::wstring& text, const Rect& format_area, TextFormatting fmt, float x_scale = 1.0f);

		float getFormattedTextExtent (const std::string& text, const Rect& format_area, TextFormatting fmt, float x_scale = 1.0f);
		/// The lines a text takes when it wraps to wrap_width (one line a
		/// paragraph for 0 or less): each the characters [first, second) it
		/// shows. A line feed ends a paragraph; neither it nor the spaces a
		/// line wrapped at belong to a line. An empty text is one empty line.
		void breakLines (const std::wstring& text, float wrap_width, std::vector<std::pair<size_t, size_t> >& lines);
		float getFormattedTextExtent (const std::wstring& text, const Rect& format_area, TextFormatting fmt, float x_scale = 1.0f);

		const std::string&	getName(void) const {return m_name;}

		/// How far text effects reach beyond a glyph's outline, in GUI units,
		/// at scale 1: the distance field holds no more. 0 when the font has
		/// no distance field, and draws no effects.
		float getEffectReach() const;

		// Estimated bytes this font holds: the glyph table and laid out text here,
		// plus whatever the implementation adds (glyph textures, font data).
		virtual size_t memoryUsage() const;

	protected:
		Font (const std::string& name, const std::string& fontname, unsigned int size, Renderer& render);
		Font& operator=(const Font&);

		friend class WindowManager;
		virtual void updateFont () = 0;

		/// The font's glyph for a character, 0 when it has none.
		virtual uint32_t getCodepointGlyph (utf32 /*codepoint*/) const { return 0; }

		/// A paragraph (no line feed) laid out at scale 1, in GUI units: on
		/// one line, or broken into lines no wider than wrap_width when that
		/// is above 0.
		ShapedTextPtr shapeParagraph (const wchar_t* text, size_t length, float wrap_width);
		/// A line's width with the parts of glyphs that reach past their
		/// advance, at scale 1
		float getInkWidth (const ShapedText& shaped, size_t line);

		// The same on a run of characters that lies inside a longer text,
		// without a copy of it
		float getTextExtent (const wchar_t* text, size_t length, float x_scale);
		size_t getCharAtPixel (const wchar_t* text, size_t length, size_t start_char, float pixel, float x_scale);

		// drawText without effects: lays the text out line by line
		size_t drawLines (const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect,
						  TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale);

		// Draws one laid out line with its left end at 'pen' on the baseline;
		// 'per_space' widens every space and tab, for justified text.
		void drawShapedLine (const ShapedText& shaped, size_t line, const Rect& cull_area, const vec3& pen,
							 const Rect& clip_rect, const ColorRect& colours, float x_scale, float y_scale, float per_space);
		// draws one line of a paragraph in a format that does not wrap
		void drawAligned (const ShapedText& shaped, size_t line, const Rect& draw_area, const vec3& pen,
						  const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale);

		// draw_area, grown by as far as the effect layer being drawn reaches
		// past it: what has to meet the clip for a line to be drawn
		Rect getCullArea (const Rect& draw_area, float x_scale, float y_scale) const;

		// draws one glyph whose pen position is 'pen', or its effect layer
		void drawGlyph (uint32_t glyph_index, const FontGlyph& glyph, const vec3& pen, const Rect& clip_rect,
						const ColorRect& colours, float x_scale, float y_scale);

		/// The glyph with this index in the font, its image made, or null.
		const FontGlyph* getGlyphData (uint32_t glyph_index);
		// getGlyphData, with the glyph's distance field made
		const FontGlyph* getDistanceFieldGlyph (uint32_t glyph_index);

		/// Makes the table for a font of glyph_count glyphs, none made yet,
		/// followed by the emoji_count glyphs of its emoji font.
		void setGlyphCount (uint32_t glyph_count, uint32_t emoji_count = 0);

		// makes the images of the glyphs [start, end), at least
		virtual void rasterize (uint32_t /*start_glyph*/, uint32_t /*end_glyph*/) {}
		// makes the images of these glyphs of the emoji font (indices in the
		// glyph table), one at a time as text uses them
		virtual void rasterizeEmoji (const std::vector<uint32_t>& /*glyphs*/) {}
		// makes the images of these glyphs of fallback fonts, which have
		// entries in m_fallbackGlyphs
		virtual void rasterizeFallback (const std::vector<uint32_t>& /*glyphs*/) {}
		// makes those a laid out text still lacks, all at once
		void prepareFallbackGlyphs (const ShapedText& shaped);
		// the glyph's entry, made or not, or null for an index out of range
		FontGlyph* findGlyph (uint32_t glyph_index);
		// makes the distance fields of these glyphs, which have none
		virtual void rasterizeDistanceFields (const std::vector<uint32_t>& /*glyphs*/) {}
		// makes the fields of every glyph the text draws in one go, before
		// its effect layers are drawn
		void prepareDistanceFields (const std::wstring& text, const Rect& draw_area, TextFormatting fmt, float x_scale);

		// Sets what drawText draws next: one effect layer, covering the
		// field beyond 'distance' GUI units past the outline, blended over
		// 'softness' either side of that, and moved by 'offset'.
		void beginEffectLayer (const Color& colour, const point& offset, float distance, float softness, float scale);

	protected:
		/// Every glyph of the font, by glyph index; the images are made a
		/// page of glyphs at a time, the first time text uses one of them.
		std::vector<FontGlyph> m_glyphs;
		std::vector<bool> m_glyphPageLoaded;
		/// The emoji font's glyphs sit in m_glyphs from this index on: they
		/// are made one by one, not by the page (a picture each).
		uint32_t m_emojiBase = 0xFFFFFFFFu;
		std::vector<bool> m_emojiLoaded;
		/// The fallback fonts' glyphs that text has used, by glyph index
		/// (TextShaper::FallbackBase and up). A map: the fonts are large and
		/// few of their glyphs are drawn, and an entry stays where it is.
		std::unordered_map<uint32_t, FontGlyph> m_fallbackGlyphs;

		/// shapes and lays out text with the font's own data
		TextShaper m_shaper;

		std::string m_name;
		std::string m_fileName;
		std::vector<std::string> m_unreadFallbacks;

		/// maximal font ascender (pixels above the baseline)
		float m_ascender;
		/// maximal font descender (negative pixels below the baseline)
		float m_descender;
		/// (ascender - descender) + linegap
		float m_height;

		float m_spacing;
		float m_shadow = 0.f;

		/// The distance field: a value of 128/255 lies on the outline, and
		/// it changes by 128/255 over m_fieldSpread texels, which are device
		/// pixels at m_fieldPixelScale. Set by the implementation; a spread
		/// of 0 means it cannot make one.
		float m_fieldSpread = 0.f;
		float m_fieldPixelScale = 1.f;

		/// the effect layer drawText draws, when active
		struct EffectLayer
		{
			bool active = false;
			Color colour;
			point offset;
			float edge = 0.f;
			float softness = 0.f;
		};
		EffectLayer m_layer;

		Renderer& m_render;
		unsigned int m_size;
	};

	typedef std::shared_ptr<Font> FontPtr;

	TextFormatting StringToFormatType(const std::string& type);
}
