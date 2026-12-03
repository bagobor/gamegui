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

		void rasterize(uint32_t start_glyph, uint32_t end_glyph) override;
		void rasterizeDistanceFields(const std::vector<uint32_t>& glyphs) override;

		// adds the glyph atlas textures and the font file data
		size_t memoryUsage() const override;

	protected:
		// packs the images, or the distance fields, of these glyphs that have
		// none yet into new atlases
		void rasterizeGlyphs (const std::vector<uint32_t>& glyphs, bool field);
		// loads a glyph and renders its image or its distance field
		bool renderGlyph (uint32_t glyph_index, bool field);

		uint32_t getCodepointGlyph (utf32 codepoint) const override;

		virtual void updateFont();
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