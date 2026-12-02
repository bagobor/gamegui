#pragma once

#include "colorRect.h"
#include "textformatting.h"
#include "imagesetmanager.h"
#include "texteffects.h"

namespace gui
{
	class Image;
	class Imageset;
	class Renderer;

	typedef unsigned int utf32;

	class FontGlyph
	{
	public:
		FontGlyph () : m_image (0), m_advance (0.f), m_isLoaded(false), m_xoffset(0.f), m_yoffset(0.f), m_rect(0.f, 0.f, 0.f, 0.f), m_width(0.f), m_height(0.f) {}
		FontGlyph (float advance) : m_image (0), m_advance (advance), m_isLoaded(false), m_xoffset(0.f), m_yoffset(0.f), m_rect(0.f, 0.f, 0.f, 0.f), m_width(0.f), m_height(0.f) {}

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

		const bool isLoaded() const { return m_isLoaded; }

		void setAdvance (float advance) { m_advance = advance; }
		void setImage (const Image* image) { m_image = image; }

		/// The glyph's distance field, which text effects are drawn from, or
		/// null until an effect first needs it. Its area is where the field
		/// sits relative to the glyph's own image, in GUI units: it is larger
		/// by the field's reach on every side.
		const Image* getDistanceField() const { return m_field; }
		const Rect& getDistanceFieldArea() const { return m_fieldArea; }
		void setDistanceField(const Image* image, const Rect& area) { m_field = image; m_fieldArea = area; }
#ifdef GUI_KERNING_ENABLED
		// The pairs that start with this glyph. The font fills them in the
		// first time the glyph is followed by another (Font::getKerning), so
		// they can be added to a glyph the text code holds as const.
		void	addKerning(utf32 charcode, float kernvalue) const
		{
			m_kerning[charcode] = kernvalue;
		}

		float	getKerning(utf32 charcode) const
		{
			KerningMap::const_iterator kern_it = m_kerning.find(charcode);
			return kern_it == m_kerning.end() ? 0.0f : (*kern_it).second;
		}

		bool	isKerningLoaded() const { return m_kerningLoaded; }
		void	setKerningLoaded() const { m_kerningLoaded = true; }
#endif
		size_t	kerningCount() const
		{
#ifdef GUI_KERNING_ENABLED
			return m_kerning.size();
#else
			return 0;
#endif
		}
	private:
		const Image* m_image;
		float m_advance;
		float m_xoffset;
		float m_yoffset;
		Rect m_rect;
		bool m_isLoaded;

#ifdef GUI_KERNING_ENABLED
		typedef std::map<utf32, float> KerningMap;
		mutable KerningMap	m_kerning;
		mutable bool		m_kerningLoaded = false;
#endif
		// size in pixels
		float m_width, m_height;

		const Image* m_field = nullptr;
		Rect m_fieldArea = Rect(0.f, 0.f, 0.f, 0.f);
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

		bool isCodepointAvailable (utf32 cp) const
		{ 
			CodepointMapIndex::const_iterator it = m_cp_map_index.find(cp);
			return (it != m_cp_map_index.end()) ? it->second != m_cp_map.end() : false;
		}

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
		float getFormattedTextExtent (const std::wstring& text, const Rect& format_area, TextFormatting fmt, float x_scale = 1.0f);

		const std::string&	getName(void) const {return m_name;}

		/// How far text effects reach beyond a glyph's outline, in GUI units,
		/// at scale 1: the distance field holds no more. 0 when the font has
		/// no distance field, and draws no effects.
		float getEffectReach() const;

		// Estimated bytes this font holds: glyph and kerning tables here,
		// plus whatever the implementation adds (glyph textures, font data).
		virtual size_t memoryUsage() const;

	protected:
#ifdef GUI_KERNING_ENABLED
		/// Kerning between a character (and its glyph) and the one after it,
		/// in GUI units at scale 1. A glyph's pairs are looked up the first
		/// time text puts something after it: a font has thousands of glyphs
		/// and a GUI draws a few hundred of them.
		float getKerning(utf32 codepoint, const FontGlyph& glyph, utf32 next)
		{
			if (!glyph.isKerningLoaded())
			{
				loadKerning(codepoint, glyph);
				glyph.setKerningLoaded();
			}
			return glyph.getKerning(next);
		}

		/// Adds (FontGlyph::addKerning) every pair that starts with codepoint.
		virtual void loadKerning(utf32 /*codepoint*/, const FontGlyph& /*glyph*/) {}
#endif

		Font (const std::string& name, const std::string& fontname, unsigned int size, Renderer& render);
		Font& operator=(const Font&);

		virtual void updateFont () = 0;

		// drawText without effects: lays the text out line by line
		size_t drawLines (const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect, 
						  TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale);

		size_t drawWrappedText (const std::wstring& text, const Rect& draw_area, float z, const Rect& clip_rect, 
								TextFormatting fmt, const ColorRect& colours, float x_scale = 1.0f, float y_scale = 1.0f);

		size_t getNextWord (const std::wstring& in_string, size_t start_idx, size_t max_length, std::wstring& out_string) const;

		// The same on a run of characters that lies inside a longer text: the
		// lines of a text and the lines wrapping makes are drawn and measured
		// where they are, without a copy of each.
		float getTextExtent (const wchar_t* text, size_t length, float x_scale);
		size_t getCharAtPixel (const wchar_t* text, size_t length, size_t start_char, float pixel, float x_scale);
		size_t drawWrappedText (const wchar_t* text, size_t length, const Rect& draw_area, float z, const Rect& clip_rect,
								TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale);
		void drawTextLine (const wchar_t* text, size_t length, const Rect& draw_area, const vec3& position, const Rect& clip_rect,
							const ColorRect& colours, float x_scale, float y_scale);
		// 'extent' is the line's width where the caller knows it, or null
		void drawTextLineJustified (const wchar_t* text, size_t length, const float* extent, const Rect& draw_area, const vec3& position,
							const Rect& clip_rect, const ColorRect& colours, float x_scale, float y_scale);
		// one line, in one of the formats that do not wrap; 'pen' is the left
		// end of the area on the line's baseline
		void drawLine (const wchar_t* text, size_t length, const float* extent, const Rect& draw_area, const vec3& pen,
							const Rect& clip_rect, TextFormatting fmt, const ColorRect& colours, float x_scale, float y_scale);

		// The width getTextExtent gives for the characters added so far, so
		// that a line is measured once while words are added to it.
		struct LineExtent
		{
			float advance = 0.f;	// where the next character starts
			float reach = 0.f;		// the right edge of the widest glyph so far
			const FontGlyph* last = nullptr;
			utf32 lastChar = 0;		// the character of last, for its kerning
			// (std::max): windows.h may still define max as a macro here
			float value() const { return (std::max)(advance, reach); }
		};
		void extendExtent (LineExtent& extent, const wchar_t* text, size_t length, float x_scale);

		// Word wrap, a line per call: [begin, end) of the text and its width.
		// Returns false after the last line.
		struct WrapCursor
		{
			size_t begin = 0, end = 0;
			float extent = 0.f;
			bool last = false;

			// where the search stands
			size_t pos = 0, lineBegin = 0;
			LineExtent line;
			bool started = false;
		};
		bool nextWrappedLine (const wchar_t* text, size_t length, float wrap_width, float x_scale, WrapCursor& cursor);

		void drawTextLine (const std::wstring& text, const Rect& draw_area, const vec3& position, const Rect& clip_rect, 
							const ColorRect& colours, float x_scale = 1.0f, float y_scale = 1.0f);

		void drawTextLineJustified (const std::wstring& text, const Rect& draw_area, const vec3& position,
							const Rect& clip_rect, const ColorRect& colours, float x_scale = 1.0f, float y_scale = 1.0f);

		// draw_area, grown by as far as the effect layer being drawn reaches
		// past it: what has to meet the clip for a line to be drawn
		Rect getCullArea (const Rect& draw_area, float x_scale, float y_scale) const;

		float getWrappedTextExtent (const std::wstring& text, float wrapWidth, float x_scale = 1.0f);

		// draws one glyph whose pen position is 'pen', or its effect layer
		void drawGlyph (utf32 codepoint, const FontGlyph& glyph, const vec3& pen, const Rect& clip_rect,
						const ColorRect& colours, float x_scale, float y_scale);

		const FontGlyph* getGlyphData (utf32 codepoint);
		// getGlyphData, with the glyph's distance field made
		const FontGlyph* getDistanceFieldGlyph (utf32 codepoint);

		void setMaxCodepoint (utf32 codepoint);

		virtual void rasterize (utf32 start_codepoint, utf32 end_codepoint);
		// makes the distance fields of these glyphs, at least
		virtual void rasterizeDistanceField (utf32 start_codepoint, utf32 end_codepoint) {}

		// Sets what drawText draws next: one effect layer, covering the
		// field beyond 'distance' GUI units past the outline, blended over
		// 'softness' either side of that, and moved by 'offset'.
		void beginEffectLayer (const Color& colour, const point& offset, float distance, float softness, float scale);

	protected:
		typedef std::map<utf32, FontGlyph> CodepointMap;
		/// Contains mappings from code points to Image objects
		CodepointMap m_cp_map;
		typedef std::unordered_map<utf32, CodepointMap::const_iterator> CodepointMapIndex;
		CodepointMapIndex m_cp_map_index;
		/// The glyphs of the code points below kFastGlyphs by direct index,
		/// null where the font has none; filled by setMaxCodepoint.
		enum { kFastGlyphs = 0x3000 };
		std::vector<const FontGlyph*> m_fastGlyphs;

		std::string m_name;
		std::string m_fileName;

		/// maximal font ascender (pixels above the baseline)
		float m_ascender;
		/// maximal font descender (negative pixels below the baseline)
		float m_descender;
		/// (ascender - descender) + linegap
		float m_height;

		float m_spacing;

		/// Maximal codepoint for font glyphs
		utf32 m_maxCodepoint;

		unsigned int *m_glyphPageLoaded;
		/// pages whose distance fields have been made
		std::vector<bool> m_fieldPageLoaded;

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