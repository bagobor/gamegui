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
		/// emoji: the colour font that draws emoji: a file like filename,
		/// "system" for the system's emoji font, or nothing (emoji then
		/// come from the font itself, in the text's colour).
		/// style: FontStyle flags, the bold and slant the font makes itself.
		FreeTypeFont (const std::string& name, const std::string& filename, unsigned int size, Renderer& r,
			const std::string& emoji = std::string(), unsigned int style = FontPlain);

		virtual ~FreeTypeFont();

		void rasterize(uint32_t start_glyph, uint32_t end_glyph) override;
		void rasterizeDistanceFields(const std::vector<uint32_t>& glyphs) override;
		void rasterizeEmoji(const std::vector<uint32_t>& glyphs) override;

		// adds the glyph atlas textures and the font file data
		size_t memoryUsage() const override;

	protected:
		// packs the images, or the distance fields, of these glyphs that have
		// none yet into new atlases
		void rasterizeGlyphs (const std::vector<uint32_t>& glyphs, bool field);
		// loads a glyph and renders its image or its distance field
		bool renderGlyph (uint32_t glyph_index, bool field);

		uint32_t getCodepointGlyph (utf32 codepoint) const override;

		void updateFont() override;
		void free();

	protected:
		typedef std::vector<Imageset*> ImagesetVector;
		ImagesetVector m_glyphImages;

		float m_ptSize;
		unsigned int m_style;	// FontStyle flags
		bool m_antiAliased;
		// device pixels per GUI unit the glyphs were rasterised at
		float m_pixelScale;

		FT_Face m_fontFace;
		data_ptr m_font_data;

		// the emoji font: what was asked for, and its data when it is a file
		// of the GUI's (a system font is mapped by the shaper)
		std::string m_emoji;
		data_ptr m_emoji_data;
		// device pixels per em of the emoji font
		float m_emojiPixels = 0.f;
		// The atlas colour glyphs are being added to: RGBA, filled shelf by
		// shelf as text uses new emoji, and followed by another when full.
		struct EmojiAtlas
		{
			Imageset* images = nullptr;
			TexturePtr texture;
			size_t ordinal = 0;
			unsigned int size = 0;
			unsigned int x = 0, y = 0, shelf = 0;
			std::vector<uint8_t> pixels;
		};
		EmojiAtlas m_emojiAtlas;
	};
}