#include "stdafx.h"
#include <stdexcept>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_ADVANCES_H

#include "ftfont.h"

#include "renderer.h"
#include "imagesetmanager.h"

#include "system.h"

// Pixels to put between glyphs
#define INTER_GLYPH_PAD_SPACE 2
// A multiplication coefficient to convert FT_Pos values into normal floats
#define FT_POS_COEF  (1.0/64.0)
// How far, in GUI units, glyph distance fields reach past the outline: the
// most a text effect can cover
#define FIELD_REACH 6.0f

namespace
{
	// Font objects usage count
	static int ft_usage_count = 0;
}

// A handle to the FreeType library
static FT_Library ft_lib;

namespace gui
{

FreeTypeFont::FreeTypeFont (const std::string& name, const std::string& filename, unsigned int size, Renderer& r) :
    Font (name, filename, size, r),
    m_antiAliased (true),
    m_fontFace (0)
	//,m_fontData(0),
	//m_fontSize(0)
{
    if (!ft_usage_count++)
        FT_Init_FreeType (&ft_lib);

	updateFont();
}

FreeTypeFont::~FreeTypeFont ()
{
    free ();

    if (!--ft_usage_count)
        FT_Done_FreeType (ft_lib);
}

void FreeTypeFont::rasterize (uint32_t start_glyph, uint32_t end_glyph)
{
    std::vector<uint32_t> glyphs;
    for (uint32_t index = start_glyph; index < end_glyph; ++index)
        glyphs.push_back (index);
    rasterizeGlyphs (glyphs, false);
}

void FreeTypeFont::rasterizeDistanceFields (const std::vector<uint32_t>& glyphs)
{
    if (m_fieldSpread > 0.f)
        rasterizeGlyphs (glyphs, true);
}

uint32_t FreeTypeFont::getCodepointGlyph (utf32 codepoint) const
{
    return m_fontFace ? (uint32_t)FT_Get_Char_Index (m_fontFace, codepoint) : 0;
}

// Glyph images are rendered without hinting across the line: HarfBuzz places
// glyphs at their unhinted advances, and light hinting keeps the shapes to
// those widths while it still sharpens the horizontal stems.
static FT_Int32 glyphLoadFlags (bool antialiased)
{
    return antialiased ? FT_LOAD_TARGET_LIGHT : FT_LOAD_TARGET_MONO;
}

bool FreeTypeFont::renderGlyph (uint32_t glyph_index, bool field)
{
    const FT_Int32 target = glyphLoadFlags (m_antiAliased);
    if (!field)
        return FT_Load_Glyph (m_fontFace, glyph_index, FT_LOAD_RENDER | target) == 0;

    // The field comes from the same hinted outline as the glyph image, so
    // the two line up. FreeType's spread is a library-wide setting: set it
    // for this font's field each time.
    FT_Int spread = (FT_Int)m_fieldSpread;
    FT_Property_Set (ft_lib, "sdf", "spread", &spread);
    FT_Property_Set (ft_lib, "bsdf", "spread", &spread);
    return FT_Load_Glyph (m_fontFace, glyph_index, FT_LOAD_DEFAULT | target) == 0
        && FT_Render_Glyph (m_fontFace->glyph, FT_RENDER_MODE_SDF) == 0
        && m_fontFace->glyph->bitmap.buffer != 0;
}

namespace
{
    // A glyph rendered and waiting for its place in an atlas
    struct RenderedGlyph
    {
        uint32_t index = 0;
        unsigned int width = 0, height = 0;
        float bearingX = 0.f, bearingY = 0.f;	// device pixels
        float advance = 0.f;					// device pixels
        int left = 0, top = 0;					// FreeType's bitmap_left and bitmap_top
        std::vector<uint8_t> pixels;			// width * height, one byte each
        unsigned int x = 0, y = 0;				// its place in the atlas
    };

    // Copies a rendered FreeType bitmap into an A8 buffer of the same width.
    void copyBitmap (const FT_Bitmap& bitmap, uint8_t* out)
    {
        for (unsigned int i = 0; i < bitmap.rows; ++i)
        {
            const unsigned char* src = bitmap.buffer + (ptrdiff_t)i * bitmap.pitch;
            uint8_t* dst = out + (size_t)i * bitmap.width;
            switch (bitmap.pixel_mode)
            {
            case FT_PIXEL_MODE_GRAY:
                memcpy (dst, src, bitmap.width);
                break;
            case FT_PIXEL_MODE_MONO:
                for (unsigned int j = 0; j < bitmap.width; ++j)
                    dst [j] = (src [j / 8] & (0x80 >> (j & 7))) ? 0xFF : 0x00;
                break;
            default:
                throw std::runtime_error("Font::drawGlyphToBuffer - The glyph could not be drawn because the pixel mode is unsupported.");
            }
        }
    }

    // Shelf-packs glyphs, from 'first' on, into a square of 'size' texels,
    // as many as fit. Returns how many.
    size_t packGlyphs (std::vector<RenderedGlyph>& glyphs, size_t first, unsigned int size)
    {
        unsigned int x = INTER_GLYPH_PAD_SPACE, y = INTER_GLYPH_PAD_SPACE, yb = INTER_GLYPH_PAD_SPACE;
        size_t i = first;
        for (; i < glyphs.size(); ++i)
        {
            RenderedGlyph& g = glyphs [i];
            if (x + g.width + INTER_GLYPH_PAD_SPACE > size)
            {
                x = INTER_GLYPH_PAD_SPACE;
                y = yb;
            }
            if (x + g.width + INTER_GLYPH_PAD_SPACE > size || y + g.height + INTER_GLYPH_PAD_SPACE > size)
                break;
            g.x = x;
            g.y = y;
            x += g.width + INTER_GLYPH_PAD_SPACE;
            yb = std::max (yb, y + g.height + INTER_GLYPH_PAD_SPACE);
        }
        return i - first;
    }
}

void FreeTypeFont::rasterizeGlyphs (const std::vector<uint32_t>& glyphs, bool field)
{
    if (!m_fontFace)
        return;

    // Render every glyph asked for that has nothing yet. Glyphs that draw
    // nothing (spaces, and glyphs FreeType cannot render) get an empty image,
    // so that they are not asked for again.
    const float to_units = 1.0f / m_pixelScale;
    std::vector<RenderedGlyph> rendered;
    for (uint32_t index : glyphs)
    {
        if (index >= m_glyphs.size ())
            continue;
        FontGlyph& glyph = m_glyphs [index];
        if (field ? glyph.getDistanceField () != 0 : glyph.getImage () != 0)
            continue;

        RenderedGlyph g;
        g.index = index;
        if (renderGlyph (index, field))
        {
            const FT_GlyphSlot slot = m_fontFace->glyph;
            g.width = slot->bitmap.width;
            g.height = slot->bitmap.rows;
            g.bearingX = slot->metrics.horiBearingX * float(FT_POS_COEF);
            g.bearingY = slot->metrics.horiBearingY * float(FT_POS_COEF);
            g.advance = slot->metrics.horiAdvance * float(FT_POS_COEF);
            g.left = slot->bitmap_left;
            g.top = slot->bitmap_top;
            g.pixels.resize ((size_t)g.width * g.height);
            if (!g.pixels.empty ())
                copyBitmap (slot->bitmap, g.pixels.data ());
        }
        rendered.push_back (std::move (g));
    }
    if (rendered.empty ())
        return;

    // Tall glyphs first: the shelves waste less of the atlas.
    std::stable_sort (rendered.begin (), rendered.end (),
        [] (const RenderedGlyph& a, const RenderedGlyph& b) { return a.height > b.height; });

    const unsigned int max_size = std::max (64u, m_render.getMaxTextureSize ());
    size_t first = 0;
    while (first < rendered.size ())
    {
        // the smallest atlas that holds every glyph left, or the largest one
        unsigned int size = 32;
        size_t count = packGlyphs (rendered, first, size);
        while (first + count < rendered.size () && size < max_size)
        {
            size *= 2;
            count = packGlyphs (rendered, first, size);
        }
        // a glyph larger than any texture: it draws nothing
        if (!count)
        {
            rendered [first].width = rendered [first].height = 0;
            rendered [first].pixels.clear ();
            continue;
        }

        TexturePtr p = m_render.createTexture (size, size, Texture::PF_A8);
        Imageset* is = new Imageset (field ? "glyphfieldset" : "glyphimgset");
        const size_t ordinal = is->AppendTexture (p);
        m_glyphImages.push_back (is);

        std::vector<uint8_t> atlas ((size_t)size * size, 0);
        for (size_t i = first; i < first + count; ++i)
        {
            const RenderedGlyph& g = rendered [i];
            for (unsigned int row = 0; row < g.height; ++row)
                memcpy (&atlas [(size_t)(g.y + row) * size + g.x], &g.pixels [(size_t)row * g.width], g.width);

            const Rect src ((float)g.x, (float)g.y, (float)(g.x + g.width), (float)(g.y + g.height));
            SubImage info;
            info.m_ordinal = ordinal;
            info.m_src = src;
            Image::SubImages data;
            data.push_back (info);
            const std::string name = std::to_string (g.index);
            is->DefineImage (name, src.getSize (), data);
            const Image* img = is->GetImage (name);
            assert (img);

            FontGlyph& glyph = m_glyphs [g.index];
            if (field)
            {
                // The glyph image is placed by its bearings; the field's
                // bitmap reaches past them by its spread.
                const float left = g.left - g.bearingX;
                const float top = -g.top + g.bearingY;
                glyph.setDistanceField (img, Rect (left * to_units, top * to_units,
                    (left + g.width) * to_units, (top + g.height) * to_units));
            }
            else
            {
                glyph.setOffsetX (g.bearingX * to_units);
                glyph.setOffsetY (-g.bearingY * to_units);
                glyph.setAdvance (g.advance * to_units);
                // the image keeps the size of its texels; the glyph carries the size in GUI units
                glyph.setImage (img);
                glyph.SetSize (g.width * to_units, g.height * to_units);
            }
        }
        m_render.updateTexture (p, atlas.data (), atlas.size (), size, size, Texture::PF_A8);
        first += count;
    }
}

size_t FreeTypeFont::memoryUsage() const
{
	size_t bytes = Font::memoryUsage() + sizeof(FreeTypeFont) - sizeof(Font);
	for (const Imageset* is : m_glyphImages)
	{
		bytes += is->memoryUsage();
		// glyph atlases are made directly, so the texture cache never sees them
		for (size_t i = 0; i < is->GetTextureCount(); ++i)
			if (TexturePtr tex = is->GetTexture(i))
				bytes += textureMemoryBytes(*tex);
	}
	if (m_font_data)
		bytes += m_font_data->size;
	return bytes;
}

void FreeTypeFont::free ()
{
    if (!m_fontFace)
        return;

	// the shaper reads the font data: let go of it first
	m_shaper.clear();
	setGlyphCount(0);

	ImagesetVector::iterator i = m_glyphImages.begin();
	ImagesetVector::iterator end = m_glyphImages.end();
	while(i!=end)
	{
		delete (*i);
		++i;
	}		
    m_glyphImages.clear();

    FT_Done_Face (m_fontFace);
    m_fontFace = 0;
	
	m_font_data.reset();	
}


void FreeTypeFont::updateFont()
{
    free ();

	if(!m_fileName.empty())
	{
		m_font_data = m_render.filesystem()->load_binary(m_fileName);
	}

	if (!m_font_data) return;

    // create face using input font
    if (FT_New_Memory_Face (ft_lib, (const FT_Byte*)m_font_data->ptr, m_font_data->size, 0, &m_fontFace) != 0)
		throw std::runtime_error("FreeTypeFont::load - The source font file does not contain a valid FreeType font.");

    // check that default Unicode character map is available
    if (!m_fontFace->charmap)
    {
        FT_Done_Face (m_fontFace);
        m_fontFace = 0;
        throw std::runtime_error("FreeTypeFont::load - The font does not have a Unicode charmap, and cannot be used.");
    }

    // Glyphs are rasterised at the display's pixel density and every metric
    // is converted back to GUI units, so text is sharp on a HiDPI display and
    // takes the same room as on a plain one.
    m_pixelScale = m_render.getPixelScale ();
    const float to_units = 1.0f / m_pixelScale;

    // FreeType makes distance fields from outlines, reaching 2 to 32 pixels
    m_fieldPixelScale = m_pixelScale;
    m_fieldSpread = (m_fontFace->face_flags & FT_FACE_FLAG_SCALABLE)
        ? std::min (32.f, std::max (2.f, ceilf (FIELD_REACH * m_pixelScale) + 1.f))
        : 0.f;

    unsigned int horzdpi = (unsigned int)(m_render.getHorzScreenDPI () * m_pixelScale + 0.5f);
    unsigned int vertdpi = (unsigned int)(m_render.getVertScreenDPI () * m_pixelScale + 0.5f);

    float hps = (float)(m_size * 64);
    float vps = (float)(m_size * 64);

    if (FT_Set_Char_Size (m_fontFace, FT_F26Dot6 (hps), FT_F26Dot6 (vps), horzdpi, vertdpi))
    {
        // For bitmap fonts we can render only at specific point sizes.
        // Try to find nearest point size and use it, if that is possible
        float ptSize_72 = (m_size * 72.0f) / vertdpi;
        float best_delta = 99999;
        float best_size = 0;
        for (int i = 0; i < m_fontFace->num_fixed_sizes; i++)
        {
            float size = m_fontFace->available_sizes [i].size * float(FT_POS_COEF);
            float delta = fabs (size - ptSize_72);
            if (delta < best_delta)
            {
                best_delta = delta;
                best_size = size;
            }
        }

        if ((best_size <= 0) ||
            FT_Set_Char_Size (m_fontFace, 0, FT_F26Dot6 (best_size * 64), 0, 0))
        {
			throw std::runtime_error("FreeTypeFont::load - The font cannot be rasterized at a size of points, and cannot be used.");
        }
    }

    if (m_fontFace->face_flags & FT_FACE_FLAG_SCALABLE)
    {
        //float x_scale = m_fontFace->size->metrics.x_scale * FT_POS_COEF * (1.0/65536.0);
        float y_scale = m_fontFace->size->metrics.y_scale * float(FT_POS_COEF) * (1.0f/65536.0f);
        m_ascender = m_fontFace->ascender * y_scale;
        m_descender = m_fontFace->descender * y_scale;
        m_height = m_fontFace->height * y_scale;
    }
    else
    {
        m_ascender = m_fontFace->size->metrics.ascender * float(FT_POS_COEF);
        m_descender = m_fontFace->size->metrics.descender * float(FT_POS_COEF);
        m_height = m_fontFace->size->metrics.height * float(FT_POS_COEF);
    }

    m_ascender *= to_units;
    m_descender *= to_units;
    m_height *= to_units;

    // An empty glyph for each of the font's glyphs: their images are made
    // the first time text uses them.
    setGlyphCount ((uint32_t)std::max<FT_Long> (m_fontFace->num_glyphs, 0));

    // Skribidi lays text out in GUI units: an em is the point size at the
    // screen's resolution, as FreeType was set above.
    if (!m_shaper.setFont (m_font_data->ptr, m_font_data->size, m_size * m_render.getVertScreenDPI () / 72.0f))
    {
        // HarfBuzz reads only OpenType and TrueType: lay other fonts out
        // with FreeType's character map and advances, a glyph per character
        m_shaper.setFallback ([this] (uint32_t codepoint, float& advance) -> uint32_t
        {
            const FT_UInt index = FT_Get_Char_Index (m_fontFace, codepoint);
            FT_Fixed adv = 0;
            if (FT_Get_Advance (m_fontFace, index, glyphLoadFlags (m_antiAliased), &adv) != 0)
                adv = 0;
            advance = adv / 65536.0f / m_pixelScale;
            return (uint32_t)index;
        });
    }
}

}
