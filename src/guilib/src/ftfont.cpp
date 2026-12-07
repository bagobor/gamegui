#include "stdafx.h"
#include <stdexcept>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_ADVANCES_H
#include FT_SYNTHESIS_H
#include FT_OUTLINE_H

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

namespace
{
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
}

namespace gui
{

FreeTypeFont::FreeTypeFont (const std::string& name, const std::string& filename, unsigned int size, Renderer& r,
        const std::string& emoji, unsigned int style, const std::string& fallback) :
    Font (name, filename, size, r),
    m_style (style),
    m_antiAliased (true),
    m_fontFace (nullptr),
    m_emoji (emoji),
    m_fallbackList (fallback)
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

void FreeTypeFont::uploadShelf (ShelfAtlas& atlas, Texture::PixelFormat format, bool& changed)
{
    if (changed)
        m_render.updateTexture (atlas.texture, atlas.pixels.data (), atlas.pixels.size (), atlas.size, atlas.size, format);
    changed = false;
}

const Image* FreeTypeFont::addToShelf (ShelfAtlas& atlas, const uint8_t* pixels, unsigned int w, unsigned int h,
    Texture::PixelFormat format, const std::string& name, bool& changed)
{
    const unsigned int max_size = std::max (64u, m_render.getMaxTextureSize ());
    const unsigned int pad = INTER_GLYPH_PAD_SPACE;
    const size_t texel = format == Texture::PF_A8 ? 1 : 4;
    if (w + 2 * pad > max_size || h + 2 * pad > max_size)
        return nullptr;

    // its place on the current shelf, the next shelf, or a new atlas
    if (atlas.images && atlas.x + w + pad > atlas.size)
    {
        atlas.x = pad;
        atlas.y = atlas.shelf;
    }
    if (!atlas.images || atlas.y + h + pad > atlas.size || w + 2 * pad > atlas.size)
    {
        uploadShelf (atlas, format, changed);
        // room for some sixty glyphs of this size
        unsigned int size = 256;
        while (size < max_size && size < 8 * (std::max (w, h) + pad))
            size *= 2;
        size = std::min (size, max_size);
        atlas = ShelfAtlas ();
        atlas.size = size;
        atlas.texture = m_render.createTexture (size, size, format);
        atlas.images = new Imageset (format == Texture::PF_A8 ? "glyphfallbackset" : "glyphcolourset");
        atlas.ordinal = atlas.images->AppendTexture (atlas.texture);
        m_glyphImages.push_back (atlas.images);
        atlas.pixels.assign ((size_t)size * size * texel, 0);
        atlas.x = atlas.y = atlas.shelf = pad;
    }

    for (unsigned int row = 0; row < h; ++row)
        memcpy (&atlas.pixels [((size_t)(atlas.y + row) * atlas.size + atlas.x) * texel],
            pixels + (size_t)row * w * texel, (size_t)w * texel);
    changed = true;

    const Rect src ((float)atlas.x, (float)atlas.y, (float)(atlas.x + w), (float)(atlas.y + h));
    SubImage info;
    info.m_ordinal = atlas.ordinal;
    info.m_src = src;
    Image::SubImages data;
    data.push_back (info);
    atlas.images->DefineImage (name, src.getSize (), data);

    atlas.x += w + pad;
    atlas.shelf = std::max (atlas.shelf, atlas.y + h + pad);
    return atlas.images->GetImage (name);
}

void FreeTypeFont::rasterizeEmoji (const std::vector<uint32_t>& glyphs)
{
    const float to_units = 1.0f / m_pixelScale;
    bool changed = false;
    for (uint32_t index : glyphs)
    {
        if (index < m_emojiBase || index >= m_glyphs.size ())
            continue;
        ColorGlyphImage picture;
        if (!m_shaper.drawEmojiGlyph (index - m_emojiBase, m_emojiPixels, picture))
            continue;
        const unsigned int w = (unsigned int)picture.width, h = (unsigned int)picture.height;
        const Image* image = addToShelf (m_emojiAtlas, picture.rgba.data (), w, h, Texture::PF_RGBA8888,
            std::to_string (index), changed);
        if (!image)
            continue;

        FontGlyph& glyph = m_glyphs [index];
        glyph.setOffsetX (picture.left * to_units);
        glyph.setOffsetY (picture.top * to_units);
        glyph.setImage (image);
        glyph.SetSize (w * to_units, h * to_units);
        glyph.setColoured (picture.coloured);
    }
    uploadShelf (m_emojiAtlas, Texture::PF_RGBA8888, changed);
}

void FreeTypeFont::rasterizeFallback (const std::vector<uint32_t>& glyphs)
{
    const float to_units = 1.0f / m_pixelScale;
    bool changed = false;
    for (uint32_t index : glyphs)
    {
        FontGlyph* glyph = findGlyph (index);
        if (!glyph || !renderGlyph (index, false))
            continue;
        const FT_GlyphSlot slot = faceOf (index)->glyph;
        const unsigned int w = slot->bitmap.width, h = slot->bitmap.rows;
        std::vector<uint8_t> pixels ((size_t)w * h);
        if (!pixels.empty ())
            copyBitmap (slot->bitmap, pixels.data ());
        const Image* image = addToShelf (m_fallbackAtlas, pixels.data (), w, h, Texture::PF_A8,
            std::to_string (index), changed);
        if (!image)
            continue;

        // A glyph thickened here takes no more room than before (a bold the
        // font makes itself is spaced for it): keep it in the middle.
        float thicker = 0.f;
        if ((styleOf (faceOf (index)) & FontSynthBold) && !(m_style & FontSynthBold))
            thicker = faceOf (index)->size->metrics.y_ppem / 24.f;
        glyph->setOffsetX ((slot->metrics.horiBearingX * float(FT_POS_COEF) - thicker / 2.f) * to_units);
        glyph->setOffsetY (-slot->metrics.horiBearingY * float(FT_POS_COEF) * to_units);
        glyph->setAdvance (slot->metrics.horiAdvance * float(FT_POS_COEF) * to_units);
        glyph->setImage (image);
        glyph->SetSize (w * to_units, h * to_units);
    }
    uploadShelf (m_fallbackAtlas, Texture::PF_A8, changed);
}

FT_Face FreeTypeFont::faceOf (uint32_t glyph_index) const
{
    const uint32_t font = glyph_index / TextShaper::FallbackBase;
    if (!font)
        return m_fontFace;
    return font <= m_fallbackFaces.size () ? m_fallbackFaces [font - 1].face : nullptr;
}

// The font's own faces are made bold and slanted as it was asked to. A
// fallback is made what this font is, its file's bold or italic too, as far
// as its own file is not.
unsigned int FreeTypeFont::styleOf (FT_Face face) const
{
    if (face == m_fontFace)
        return m_style;
    unsigned int style = m_style;
    if (m_fontFace->style_flags & FT_STYLE_FLAG_BOLD)
        style |= FontSynthBold;
    if (m_fontFace->style_flags & FT_STYLE_FLAG_ITALIC)
        style |= FontSynthItalic;
    if (face->style_flags & FT_STYLE_FLAG_BOLD)
        style &= ~(unsigned int)FontSynthBold;
    if (face->style_flags & FT_STYLE_FLAG_ITALIC)
        style &= ~(unsigned int)FontSynthItalic;
    return style;
}

bool FreeTypeFont::addFallback (const data_ptr& data, const std::string& file)
{
    FT_Face face = nullptr;
    const FT_Error error = data
        ? FT_New_Memory_Face (ft_lib, (const FT_Byte*)data->ptr, static_cast<FT_Long>(data->size), 0, &face)
        : FT_New_Face (ft_lib, file.c_str (), 0, &face);
    if (error)
        return false;
    const uint32_t base = ((uint32_t)m_fallbackFaces.size () + 1) * TextShaper::FallbackBase;
    // glyph indices have room for 255 fonts
    if (m_fallbackFaces.size () >= 255 || !face->charmap || !setFaceSize (face)
        || !m_shaper.addFallbackFont (data ? data->ptr : nullptr, data ? data->size : 0,
            data ? nullptr : file.c_str (), base))
    {
        FT_Done_Face (face);
        return false;
    }
    m_fallbackFaces.push_back (FallbackFace{ face, data });
    return true;
}

// The Fallback list: font files of the GUI's, and "system", in the order a
// character is looked for in them.
void FreeTypeFont::addFallbackFonts ()
{
    bool system = false;
    m_unreadFallbacks.clear ();
    size_t start = 0;
    while (start < m_fallbackList.size ())
    {
        size_t end = m_fallbackList.find (',', start);
        if (end == std::string::npos)
            end = m_fallbackList.size ();
        std::string name = m_fallbackList.substr (start, end - start);
        start = end + 1;
        name.erase (0, name.find_first_not_of (" \t"));
        name.erase (name.find_last_not_of (" \t") + 1);
        if (name.empty ())
            continue;
        // the system's fonts are looked at after every file named
        if (name == "system")
        {
            system = true;
            continue;
        }
        const data_ptr data = m_render.filesystem ()->load_binary ("font\\" + name);
        if (!data || !addFallback (data, name))
            m_unreadFallbacks.push_back (name);
    }
    // they are large: mapped when a text first needs one
    if (system)
    {
        for (const std::string& file : systemFallbackFonts ())
            m_systemFonts.push_back (SystemFont{ file, nullptr });
        m_shaper.setFallbackLoader ([this] (uint32_t codepoint) { addSystemFallbacks (codepoint); });
    }
}

// The fonts are added in the list's order, which is the order they are asked
// in: so every one before the first that has the character is added with it.
void FreeTypeFont::addSystemFallbacks (uint32_t codepoint)
{
    if (m_nowhere.count (codepoint))
        return;
    size_t needed = 0;
    for (size_t i = 0; i < m_systemFonts.size () && !needed; ++i)
    {
        SystemFont& font = m_systemFonts [i];
        if (!font.probe && FT_New_Face (ft_lib, font.file.c_str (), 0, &font.probe) != 0)
            font.probe = nullptr;
        if (font.probe && FT_Get_Char_Index (font.probe, codepoint))
            needed = i + 1;
    }
    if (!needed)
    {
        m_nowhere.insert (codepoint);
        return;
    }
    for (size_t i = 0; i < needed; ++i)
    {
        if (m_systemFonts [i].probe)
            FT_Done_Face (m_systemFonts [i].probe);
        addFallback (data_ptr (), m_systemFonts [i].file);
    }
    m_systemFonts.erase (m_systemFonts.begin (), m_systemFonts.begin () + (std::ptrdiff_t)needed);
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
    const FT_Face face = faceOf (glyph_index);
    if (!face)
        return false;
    glyph_index %= TextShaper::FallbackBase;
    const unsigned int style = styleOf (face);
    if (style != FontPlain)
    {
        // A bold or a slant the file does not have: the outline is slanted
        // by FreeType's 12 degrees and thickened by a 24th of an em before
        // it is drawn, image and field alike. The shaper spaces the
        // characters of a bold by as much (updateFont).
        const FT_Int32 outlines = (face->face_flags & FT_FACE_FLAG_SCALABLE) ? FT_LOAD_NO_BITMAP : 0;
        if (FT_Load_Glyph (face, glyph_index, FT_LOAD_DEFAULT | target | outlines) != 0)
            return false;
        FT_GlyphSlot slot = face->glyph;
        if (style & FontSynthItalic)
            FT_GlyphSlot_Oblique (slot);
        if (style & FontSynthBold)
            FT_GlyphSlot_Embolden (slot);
        // The slant moves the outline and leaves the metrics as they were:
        // the bearings the glyph is placed by are read off the new outline.
        if (slot->format == FT_GLYPH_FORMAT_OUTLINE)
        {
            FT_BBox box;
            FT_Outline_Get_CBox (&slot->outline, &box);
            slot->metrics.horiBearingX = box.xMin & ~63;
            slot->metrics.horiBearingY = (box.yMax + 63) & ~63;
        }
        if (field)
        {
            FT_Int spread = (FT_Int)m_fieldSpread;
            FT_Property_Set (ft_lib, "sdf", "spread", &spread);
            FT_Property_Set (ft_lib, "bsdf", "spread", &spread);
            return FT_Render_Glyph (slot, FT_RENDER_MODE_SDF) == 0 && slot->bitmap.buffer != nullptr;
        }
        return slot->format == FT_GLYPH_FORMAT_BITMAP
            || FT_Render_Glyph (slot, FT_LOAD_TARGET_MODE (target)) == 0;
    }
    if (!field)
        return FT_Load_Glyph (face, glyph_index, FT_LOAD_RENDER | target) == 0;

    // The field comes from the same hinted outline as the glyph image, so
    // the two line up. FreeType's spread is a library-wide setting: set it
    // for this font's field each time.
    FT_Int spread = (FT_Int)m_fieldSpread;
    FT_Property_Set (ft_lib, "sdf", "spread", &spread);
    FT_Property_Set (ft_lib, "bsdf", "spread", &spread);
    return FT_Load_Glyph (face, glyph_index, FT_LOAD_DEFAULT | target) == 0
        && FT_Render_Glyph (face->glyph, FT_RENDER_MODE_SDF) == 0
        && face->glyph->bitmap.buffer != nullptr;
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

    // The distance field of a picture, from its alpha: 128 on the outline,
    // changing by 128 over 'spread' texels, more inside. The field is
    // larger than the picture by the spread on every side.
    void alphaToField (const std::vector<uint8_t>& rgba, int w, int h, int spread, std::vector<uint8_t>& field)
    {
        const int fw = w + 2 * spread, fh = h + 2 * spread;
        // further than the search for the outline reaches
        const int limit = spread + 1;

        // Which texels of the field are inside the shape, and how far along
        // its row each one is from the nearest texel inside and the nearest
        // outside. Everything beyond the field is outside.
        std::vector<uint8_t> in ((size_t)fw * fh, 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                in [(size_t)(y + spread) * fw + x + spread] = rgba [((size_t)y * w + x) * 4 + 3] >= 128;
        std::vector<int> to_in ((size_t)fw * fh), to_out ((size_t)fw * fh);
        for (int y = 0; y < fh; ++y)
        {
            const uint8_t* row = &in [(size_t)y * fw];
            int* ri = &to_in [(size_t)y * fw];
            int* ro = &to_out [(size_t)y * fw];
            int li = limit, lo = 0;
            for (int x = 0; x < fw; ++x)
            {
                li = std::min (li + 1, limit);
                lo = std::min (lo + 1, limit);
                (row [x] ? li : lo) = 0;
                ri [x] = li;
                ro [x] = lo;
            }
            li = limit; lo = 0;
            for (int x = fw - 1; x >= 0; --x)
            {
                li = std::min (li + 1, limit);
                lo = std::min (lo + 1, limit);
                (row [x] ? li : lo) = 0;
                ri [x] = std::min (ri [x], li);
                ro [x] = std::min (ro [x], lo);
            }
        }

        field.assign ((size_t)fw * fh, 0);
        for (int y = 0; y < fh; ++y)
            for (int x = 0; x < fw; ++x)
            {
                // the nearest texel on the other side of the outline: the
                // nearest of each row above and below, no further than the spread
                const bool inside = in [(size_t)y * fw + x] != 0;
                const std::vector<int>& other = inside ? to_out : to_in;
                int best = limit * limit;
                for (int dy = -spread; dy <= spread; ++dy)
                {
                    if (dy * dy >= best)
                        continue;
                    const int yy = y + dy;
                    const int along = (yy < 0 || yy >= fh) ? (inside ? 0 : limit) : other [(size_t)yy * fw + x];
                    if (along > spread)
                        continue;
                    best = std::min (best, dy * dy + along * along);
                }
                // the outline runs half a texel before that texel's centre
                const float dist = std::min (sqrtf ((float)best) - 0.5f, (float)spread);
                const float value = 128.f + (inside ? dist : -dist) * 128.f / (float)spread;
                field [(size_t)y * fw + x] = (uint8_t)std::max (0.f, std::min (255.f, value + 0.5f));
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
        FontGlyph* entry = findGlyph (index);
        if (!entry)
            continue;
        FontGlyph& glyph = *entry;
        if (field ? glyph.getDistanceField () != nullptr : glyph.getImage () != nullptr)
            continue;

        RenderedGlyph g;
        g.index = index;
        if (index >= m_emojiBase && index < TextShaper::FallbackBase)
        {
            // an emoji's image is made by rasterizeEmoji; its field comes
            // from the picture, and reaches the spread past it
            ColorGlyphImage picture;
            if (!field || !m_shaper.drawEmojiGlyph (index - m_emojiBase, m_emojiPixels, picture))
                continue;
            const int spread = (int)m_fieldSpread;
            g.width = (unsigned int)(picture.width + 2 * spread);
            g.height = (unsigned int)(picture.height + 2 * spread);
            g.left = -spread;
            g.top = spread;
            alphaToField (picture.rgba, picture.width, picture.height, spread, g.pixels);
        }
        else if (renderGlyph (index, field))
        {
            const FT_GlyphSlot slot = faceOf (index)->glyph;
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

            FontGlyph& glyph = *findGlyph (g.index);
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
	if (m_emoji_data)
		bytes += m_emoji_data->size;
	bytes += m_emojiAtlas.pixels.capacity() + m_fallbackAtlas.pixels.capacity();
	for (const FallbackFace& fallback : m_fallbackFaces)
		if (fallback.data)
			bytes += fallback.data->size;
	return bytes;
}

void FreeTypeFont::free ()
{
	if (!m_fontFace)
		return;

	// the shaper reads the font data: let go of it first
	m_shaper.clear();
	setGlyphCount(0);
	m_emojiAtlas = ShelfAtlas();
	m_fallbackAtlas = ShelfAtlas();
	m_emoji_data.reset();
	for (const FallbackFace& fallback : m_fallbackFaces)
		FT_Done_Face (fallback.face);
	m_fallbackFaces.clear();
	for (const SystemFont& font : m_systemFonts)
		if (font.probe)
			FT_Done_Face (font.probe);
	m_systemFonts.clear();
	m_nowhere.clear();

	ImagesetVector::iterator i = m_glyphImages.begin();
	ImagesetVector::iterator end = m_glyphImages.end();
	while(i!=end)
	{
		delete (*i);
		++i;
	}		
    m_glyphImages.clear();

    FT_Done_Face (m_fontFace);
    m_fontFace = nullptr;
	
	m_font_data.reset();	
}


bool FreeTypeFont::setFaceSize (FT_Face face) const
{
    unsigned int horzdpi = (unsigned int)(m_render.getHorzScreenDPI () * m_pixelScale + 0.5f);
    unsigned int vertdpi = (unsigned int)(m_render.getVertScreenDPI () * m_pixelScale + 0.5f);

    float hps = (float)(m_size * 64);
    float vps = (float)(m_size * 64);

    if (!FT_Set_Char_Size (face, FT_F26Dot6 (hps), FT_F26Dot6 (vps), horzdpi, vertdpi))
        return true;
    // For bitmap fonts we can render only at specific point sizes.
    // Try to find nearest point size and use it, if that is possible
    float ptSize_72 = (m_size * 72.0f) / vertdpi;
    float best_delta = 99999;
    float best_size = 0;
    for (int i = 0; i < face->num_fixed_sizes; i++)
    {
        float size = face->available_sizes [i].size * float(FT_POS_COEF);
        float delta = fabs (size - ptSize_72);
        if (delta < best_delta)
        {
            best_delta = delta;
            best_size = size;
        }
    }
    return best_size > 0 && !FT_Set_Char_Size (face, 0, FT_F26Dot6 (best_size * 64), 0, 0);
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
    if (FT_New_Memory_Face (ft_lib, (const FT_Byte*)m_font_data->ptr, static_cast<FT_Long>(m_font_data->size), 0, &m_fontFace) != 0)
		throw std::runtime_error("FreeTypeFont::load - The source font file does not contain a valid FreeType font.");

    // check that default Unicode character map is available
    if (!m_fontFace->charmap)
    {
        FT_Done_Face (m_fontFace);
        m_fontFace = nullptr;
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

    if (!setFaceSize (m_fontFace))
		throw std::runtime_error("FreeTypeFont::load - The font cannot be rasterized at a size of points, and cannot be used.");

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
    const float em_units = m_size * m_render.getVertScreenDPI () / 72.0f;
    // a bold the font makes itself is wider by what FreeType adds to it
    m_shaper.setLetterSpacing ((m_style & FontSynthBold) ? em_units / 24.f : 0.f);
    if (m_shaper.setFont (m_font_data->ptr, m_font_data->size, em_units))
    {
        // A colour font for the emoji, its glyphs after the font's own.
        // Without one, or when it cannot be read, emoji stay the font's.
        const uint32_t own = (uint32_t)m_glyphs.size ();
        bool emoji = false;
        if (m_emoji == "system")
        {
            for (const std::string& file : systemEmojiFonts ())
                if ((emoji = m_shaper.setEmojiFont (nullptr, 0, file.c_str (), own)))
                    break;
        }
        else if (!m_emoji.empty ())
        {
            m_emoji_data = m_render.filesystem ()->load_binary (m_emoji);
            emoji = m_emoji_data && m_shaper.setEmojiFont (m_emoji_data->ptr, m_emoji_data->size, nullptr, own);
            if (!emoji)
                m_emoji_data.reset ();
        }
        if (emoji)
        {
            setGlyphCount (own, m_shaper.emojiGlyphCount ());
            m_emojiPixels = em_units * m_pixelScale;
        }
        addFallbackFonts ();
    }
    else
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
