#include "stdafx.h"
#include <stdexcept>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H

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

unsigned int FreeTypeFont::getTextureSize (CodepointMap::const_iterator s, CodepointMap::const_iterator e, bool field)
{
    // a distance field is larger than the glyph by its spread on every side
    const unsigned int field_pad = field ? 2 * (unsigned int)m_fieldSpread : 0;
    unsigned int texsize = 32; // start with 32x32
    unsigned int max_texsize = m_render.getMaxTextureSize();
    unsigned int glyph_count = 0;

    // Compute approximatively the optimal texture size for font
    while (texsize < max_texsize)
    {
        unsigned int x = INTER_GLYPH_PAD_SPACE, y = INTER_GLYPH_PAD_SPACE;
        unsigned int yb = INTER_GLYPH_PAD_SPACE;
        for (CodepointMap::const_iterator c = s; c != e; ++c)
        {
            // skip glyphs that are already rendered
            if (field ? c->second.getDistanceField () != 0 : c->second.getImage () != 0)
                continue;

            // load glyph metrics (don't render)
            if (FT_Load_Char(m_fontFace, c->first,
                             FT_LOAD_DEFAULT | FT_LOAD_FORCE_AUTOHINT))
                continue;

            unsigned int glyph_w = int (ceil (m_fontFace->glyph->metrics.width * FT_POS_COEF)) +
                INTER_GLYPH_PAD_SPACE + field_pad;
            unsigned int glyph_h = int (ceil (m_fontFace->glyph->metrics.height * FT_POS_COEF)) +
                INTER_GLYPH_PAD_SPACE + field_pad;

            x += glyph_w;
            if (x > texsize)
            {
                x = INTER_GLYPH_PAD_SPACE;
                y = yb;
            }
            unsigned int yy = y + glyph_h;
            if (yy > texsize)
                goto too_small;

            if (yy > yb)
                yb = yy;

            ++glyph_count;
        }
        // Okay, the texture size is enough for holding our glyphs
        break;

too_small:
        texsize *= 2;
    }

    return glyph_count ? texsize : 0;
}

void FreeTypeFont::rasterize (utf32 start_codepoint, utf32 end_codepoint)
{
    rasterizeGlyphs (start_codepoint, end_codepoint, false);
}

void FreeTypeFont::rasterizeDistanceField (utf32 start_codepoint, utf32 end_codepoint)
{
    if (m_fieldSpread > 0.f)
        rasterizeGlyphs (start_codepoint, end_codepoint, true);
}

bool FreeTypeFont::renderGlyph (utf32 codepoint, bool field)
{
    const FT_Int32 target = m_antiAliased ? FT_LOAD_TARGET_NORMAL : FT_LOAD_TARGET_MONO;
    if (!field)
        return FT_Load_Char (m_fontFace, codepoint, FT_LOAD_RENDER | FT_LOAD_FORCE_AUTOHINT | target) == 0;

    // The field comes from the same hinted outline as the glyph image, so
    // the two line up. FreeType's spread is a library-wide setting: set it
    // for this font's field each time.
    FT_Int spread = (FT_Int)m_fieldSpread;
    FT_Property_Set (ft_lib, "sdf", "spread", &spread);
    FT_Property_Set (ft_lib, "bsdf", "spread", &spread);
    return FT_Load_Char (m_fontFace, codepoint, FT_LOAD_DEFAULT | FT_LOAD_FORCE_AUTOHINT | target) == 0
        && FT_Render_Glyph (m_fontFace->glyph, FT_RENDER_MODE_SDF) == 0
        && m_fontFace->glyph->bitmap.buffer != 0;
}

void FreeTypeFont::rasterizeGlyphs (utf32 start_codepoint, utf32 end_codepoint, bool field)
{
    CodepointMap::iterator s = m_cp_map.lower_bound(start_codepoint);
    if (s == m_cp_map.end ())
        return;

    CodepointMap::iterator orig_s = s;
    CodepointMap::iterator e = m_cp_map.upper_bound (end_codepoint);
    while (true)
    {
        // Create a new imageset for glyphs
        unsigned int texsize = getTextureSize (s, e, field);
        // If all glyphs were already rendered, do nothing
        if (!texsize)
            break;

		TexturePtr p = m_render.createTexture(texsize, texsize, Texture::PF_A8);
		Imageset *is = new Imageset(field ? "glyphfieldset" : "glyphimgset");
		size_t ordinal = is->AppendTexture(p);
        m_glyphImages.push_back(is);

        // Create a memory buffer where we will render our glyphs
		// one byte of coverage (or distance) per pixel
		const size_t membuffer_size = texsize * texsize;
        uint8_t *mem_buffer = new uint8_t[membuffer_size];
        memset (mem_buffer, 0, membuffer_size);

        // Go ahead, line by line, top-left to bottom-right
        unsigned int x = INTER_GLYPH_PAD_SPACE, y = INTER_GLYPH_PAD_SPACE;
        unsigned int yb = INTER_GLYPH_PAD_SPACE;

        // Set to true when we finish rendering all glyphs we were asked to
        bool finished = false;
        // Set to false when we reach m_cp_map.end() and we start going backward
        bool forward = true;

        /* To conserve texture space we will render more glyphs than asked,
         * but never less than asked. First we render all glyphs from s to e
         * and after that we render glyphs until we reach m_cp_map.end(),
         * and if there's still free texture space we will go backward
         * from s until we hit m_cp_map.begin().
         */
        while (s != m_cp_map.end())
        {
            // Check if we finished rendering all the required glyphs
            finished |= (s == e);
            // Distance fields are slow to make: make only the ones asked for,
            // not more to fill the texture.
            if (finished && field)
                break;

			FontGlyph &cur_glyph = s->second;

            // Check if glyph already rendered
            if (field ? !s->second.getDistanceField() : !s->second.getImage())
            {
                // Render the glyph
                if (!renderGlyph (s->first, field))
                {
                    // Create a 'null' image for this glyph so we do not seg later
                    Rect area(0, 0, 0, 0);
                    point offset(0, 0);
                    std::string name;
                    name += s->first;

					SubImage info;
					info.m_ordinal = ordinal;
					info.m_src = area;
					Image::SubImages data;
					data.push_back(info);
					is->DefineImage(name, area.getSize(), data);
					if (field)
					{
						cur_glyph.setDistanceField(is->GetImage(name), area);
					}
					else
					{
						s->second.setOffsetX(offset.x);
						s->second.setOffsetY(offset.y);
						cur_glyph.setImage(is->GetImage(name));
					}
                }
                else
                {
                    unsigned int glyph_w = m_fontFace->glyph->bitmap.width + INTER_GLYPH_PAD_SPACE;
                    unsigned int glyph_h = m_fontFace->glyph->bitmap.rows + INTER_GLYPH_PAD_SPACE;

                    // Check if glyph right margin does not exceed texture size
                    unsigned int x_next = x + glyph_w;
                    if (x_next > texsize)
                    {
                        x = INTER_GLYPH_PAD_SPACE;
                        x_next = x + glyph_w;
                        y = yb;
                    }

                    // Check if glyph bottom margine does not exceed texture size
                    unsigned int y_bot = y + glyph_h;
                    if (y_bot > texsize)
                        break;

                    // Copy rendered glyph to memory buffer
                    drawGlyphToBuffer (mem_buffer + (y * texsize) + x, texsize);

                    // Create a new image in the imageset

                    point offset (m_fontFace->glyph->metrics.horiBearingX * float(FT_POS_COEF),
                                  -m_fontFace->glyph->metrics.horiBearingY * float(FT_POS_COEF));

                    std::string name;
                    name += s->first;
					// the atlas holds device pixels, the glyph is measured in GUI units
					const float to_units = 1.0f / m_pixelScale;

					if (field)
					{
						// The glyph image is placed by its bearings; the field's
						// bitmap reaches past them by its spread.
						const float width = (float)(glyph_w - INTER_GLYPH_PAD_SPACE);
						const float height = (float)(glyph_h - INTER_GLYPH_PAD_SPACE);
						const float left = m_fontFace->glyph->bitmap_left - offset.x;
						const float top = -m_fontFace->glyph->bitmap_top - offset.y;

						Rect src (float(x), float(y), float(x + width), float(y + height));
						SubImage info;
						info.m_ordinal = ordinal;
						info.m_src = src;
						Image::SubImages data;
						data.push_back(info);
						is->DefineImage(name, src.getSize(), data);
						cur_glyph.setDistanceField(is->GetImage(name),
							Rect(left * to_units, top * to_units, (left + width) * to_units, (top + height) * to_units));
					}
					else
					{
						cur_glyph.setOffsetX(offset.x * to_units);
						cur_glyph.setOffsetY(offset.y * to_units);
						float width = (float)(glyph_w - INTER_GLYPH_PAD_SPACE);
						float height = (float)(glyph_h - INTER_GLYPH_PAD_SPACE);

						Rect area (float(x), float(y), float(x + width), float(y + height));

						SubImage info;
						info.m_ordinal = ordinal;
						info.m_src = area;
						Image::SubImages data;
						data.push_back(info);
						// the image keeps the size of its texels; the glyph carries the size in GUI units
						is->DefineImage(name, area.getSize(), data);
						const Image* img = is->GetImage(name);
						assert(img);
						cur_glyph.setImage(img);
						cur_glyph.SetSize(width * to_units, height * to_units);
					}
                    
                    // Advance to next position
                    x = x_next;
                    if (y_bot > yb)
                    {
                        yb = y_bot;
                    }
                }
            }

            // Go to next glyph, if we are going forward
            if (forward)
                if (++s == m_cp_map.end ())
                {
                    finished = true;
                    forward = false;
                    s = orig_s;
                }
            // Go to previous glyph, if we are going backward
            if (!forward)
                if (--s == m_cp_map.begin ())
                    break;
        }

        // Copy our memory buffer into the texture and free it
		auto texture = is->GetTexture(ordinal);
		m_render.updateTexture(texture, mem_buffer, membuffer_size, texsize, texsize, Texture::PF_A8);
        delete [] mem_buffer;

        if (finished)
            break;
    }
}

void FreeTypeFont::drawGlyphToBuffer (uint8_t *buffer, unsigned int buf_width)
{
    FT_Bitmap *glyph_bitmap = &m_fontFace->glyph->bitmap;

    for (int i = 0; i < glyph_bitmap->rows; ++i)
    {
        unsigned char *src = glyph_bitmap->buffer + (i * glyph_bitmap->pitch);
        switch (glyph_bitmap->pixel_mode)
        {
            case FT_PIXEL_MODE_GRAY:
                memcpy (buffer, src, glyph_bitmap->width);
                break;

            case FT_PIXEL_MODE_MONO:
                for (int j = 0; j < glyph_bitmap->width; ++j)
                    buffer [j] = (src [j / 8] & (0x80 >> (j & 7))) ? 0xFF : 0x00;
                break;

            default:
				throw std::runtime_error("Font::drawGlyphToBuffer - The glyph could not be drawn because the pixel mode is unsupported.");
                break;
        }

        buffer += buf_width;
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

	m_cp_map_index.clear();
    m_cp_map.clear();
	m_fastGlyphs.clear();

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

    // Create an empty FontGlyph structure for every glyph of the font
    FT_UInt gindex;
    FT_ULong codepoint = FT_Get_First_Char (m_fontFace, &gindex);
    FT_ULong max_codepoint = codepoint;
    while (gindex)
    {
        if (max_codepoint < codepoint)
            max_codepoint = codepoint;

        // load-up required glyph metrics (don't render)
        if (FT_Load_Char(m_fontFace, codepoint,
                         FT_LOAD_DEFAULT | FT_LOAD_FORCE_AUTOHINT))
        {
            // glyph error: skip it, but still advance to the next one
            codepoint = FT_Get_Next_Char (m_fontFace, codepoint, &gindex);
            continue;
        }

        float adv = std::max<float>(int(m_fontFace->glyph->metrics.horiAdvance * float(FT_POS_COEF)), 2.0f) * to_units;

        // create a new empty FontGlyph with given character code
        //m_cp_map[codepoint] = FontGlyph (adv);
		CodepointMap::iterator glyph_it = m_cp_map.insert(CodepointMap::value_type(codepoint, FontGlyph(adv))).first;
		m_cp_map_index.insert(std::make_pair(codepoint, glyph_it));

        // proceed to next glyph
        codepoint = FT_Get_Next_Char (m_fontFace, codepoint, &gindex);
    }

    setMaxCodepoint (max_codepoint);
}

#ifdef GUI_KERNING_ENABLED
// One glyph's row of the kerning table. Doing this for every glyph while the
// font loads meant a FreeType lookup for each pair of the font's glyphs,
// tens of millions for a font that covers a few scripts.
void FreeTypeFont::loadKerning(utf32 codepoint, const FontGlyph& glyph)
{
	if (!m_fontFace || !FT_HAS_KERNING(m_fontFace))
		return;

	const FT_UInt left = FT_Get_Char_Index(m_fontFace, codepoint);
	if (!left)
		return;

	const float to_units = 1.0f / m_pixelScale;
	FT_UInt  right;
	FT_ULong right_code = FT_Get_First_Char(m_fontFace, &right);
	for (;right; right_code = FT_Get_Next_Char(m_fontFace, right_code, &right))
	{
		FT_Vector kern_vect;
		FT_Get_Kerning(m_fontFace, left, right, FT_KERNING_DEFAULT, &kern_vect);
		if (!kern_vect.x)
			continue;
		glyph.addKerning(right_code, kern_vect.x * float(FT_POS_COEF) * to_units);
	}
}
#endif

}