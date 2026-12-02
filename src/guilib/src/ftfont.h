#pragma once

#include <guilib/src/system.h>
#include <guilib/src/font.h>

#include <vector>

namespace gui
{
	// Forward declarations for font properties
	namespace FontProperties
	{
		class FreeTypePointSize;
		class FreeTypeAntialiased;
	}

	class Renderer;

	class FreeTypeFont : public Font
	{
	public:
		FreeTypeFont (const std::string& name, const std::string& filename, unsigned int size, Renderer& r);
		virtual ~FreeTypeFont();

		virtual void rasterize(utf32 start_codepoint, utf32 end_codepoint);
		void rasterizeDistanceField(utf32 start_codepoint, utf32 end_codepoint) override;

		// adds the glyph atlas textures and the font file data
		size_t memoryUsage() const override;

	protected:
		// packs glyph images, or their distance fields, into new atlases
		void rasterizeGlyphs (utf32 start_codepoint, utf32 end_codepoint, bool field);
		// loads a glyph and renders its image or its distance field
		bool renderGlyph (utf32 codepoint, bool field);
		/// Copies the rendered glyph into an A8 buffer.
		void drawGlyphToBuffer (uint8_t* buffer, unsigned int buf_width);
		unsigned int getTextureSize (CodepointMap::const_iterator s, CodepointMap::const_iterator e, bool field);

		virtual void updateFont();
#ifdef GUI_KERNING_ENABLED
		void loadKerning(utf32 codepoint, const FontGlyph& glyph) override;
#endif
		void free();

	protected:
		typedef std::vector<Imageset*> ImagesetVector;
		ImagesetVector m_glyphImages;

		float m_ptSize;
		bool m_antiAliased;
		// device pixels per GUI unit the glyphs were rasterised at
		float m_pixelScale;

		FT_Face m_fontFace;
		data_ptr m_font_data;
	};
}