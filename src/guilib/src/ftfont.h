#pragma once

#include <guilib/src/system.h>
#include <guilib/src/font.h>

#include <memory>
#include <unordered_set>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H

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
			const std::string& emoji = std::string(), unsigned int style = FontPlain,
			const std::string& fallback = std::string());

		virtual ~FreeTypeFont();

		void rasterize(uint32_t start_glyph, uint32_t end_glyph) override;
		void rasterizeDistanceFields(const std::vector<uint32_t>& glyphs) override;
		void rasterizeEmoji(const std::vector<uint32_t>& glyphs) override;
		void rasterizeFallback(const std::vector<uint32_t>& glyphs) override;

		// adds the glyph atlas textures and the font file data
		size_t memoryUsage() const override;

	protected:
		// packs the images, or the distance fields, of these glyphs that have
		// none yet into new atlases
		void rasterizeGlyphs (const std::vector<uint32_t>& glyphs, bool field);
		// adds a fallback font: data of the GUI's, or a system font's file
		bool addFallback(const data_ptr& data, const std::string& file);
		void addFallbackFonts();
		// adds the system's fonts up to the first that has the character
		void addSystemFallbacks(uint32_t codepoint);
		// FreeType's size for this font's text, set on a face
		bool setFaceSize(FT_Face face) const;
		// the face a glyph index is of
		FT_Face faceOf(uint32_t glyph_index) const;
		// the bold and slant to make for a face, FontStyle flags
		unsigned int styleOf(FT_Face face) const;
		// loads a glyph and renders its image or its distance field
		bool renderGlyph (uint32_t glyph_index, bool field);

		uint32_t getCodepointGlyph (utf32 codepoint) const override;

		void updateFont() override;
		void free();

	protected:
		// the glyph atlases; a ShelfAtlas points at the one it fills
		using ImagesetVector = std::vector<std::unique_ptr<Imageset>>;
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
		// An atlas filled shelf by shelf; the fallback glyphs have one too,
		// of one byte a texel.
		struct ShelfAtlas
		{
			Imageset* images = nullptr;
			TexturePtr texture;
			unsigned int size = 0;
			unsigned int x = 0, y = 0, shelf = 0;
			// Changed texels since the last upload, with exclusive right and bottom.
			unsigned int left = 0, top = 0, right = 0, bottom = 0;
			std::vector<uint8_t> pixels;
		};
		ShelfAtlas m_emojiAtlas;
		ShelfAtlas m_fallbackAtlas;
		// Finds room for a w by h picture of 'pixels' (rows of w texels),
		// starting a new atlas when the current one is full, and defines its
		// image under 'name'. uploadShelf() sends what was added to the texture.
		const Image* addToShelf(ShelfAtlas& atlas, const uint8_t* pixels, unsigned int w, unsigned int h,
			Texture::PixelFormat format, const std::string& name);
		void uploadShelf(ShelfAtlas& atlas, Texture::PixelFormat format);

		// the fallback fonts asked for, and their faces in the order of
		// their glyph indices: FallbackBase times 1, 2, ...
		std::string m_fallbackList;
		struct FallbackFace
		{
			FT_Face face;
			data_ptr data;	// of a font of the GUI's
		};
		std::vector<FallbackFace> m_fallbackFaces;
		// the system's fonts not added yet, in order, with the faces opened
		// to see what they have; and the characters none of them has
		struct SystemFont
		{
			std::string file;
			FT_Face probe;
		};
		std::vector<SystemFont> m_systemFonts;
		std::unordered_set<uint32_t> m_nowhere;
	};
}
