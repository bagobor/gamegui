#include "stdafx.h"

#include "renderer.h"
#include "imagesetmanager.h"
#include "texture.h"

#include <algorithm>
#include <cmath>

// Distance field layers of imageset images: skin shapes that stay sharp at
// any size. See SubImage in imagesetmanager.h.

namespace gui
{

namespace
{
	inline float roundToPixel(float v, float pixel_scale)
	{
		return std::floor(v * pixel_scale + 0.5f) / pixel_scale;
	}

	inline Color modulate(const Color& a, const Color& b)
	{
		return Color(a.getRed() * b.getRed(), a.getGreen() * b.getGreen(),
			a.getBlue() * b.getBlue(), a.getAlpha() * b.getAlpha());
	}
}

void Renderer::drawFieldLayer(const RenderImageInfo& info, const Size& img_size, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors)
{
	const SubImage& layer = *info.field;
	const float spread = layer.m_fieldSpread;
	const Rect& src = info.pixel_rect;
	const float inner_w = src.getWidth() - 2.f * spread;
	const float inner_h = src.getHeight() - 2.f * spread;
	if (inner_w <= 0.f || inner_h <= 0.f || img_size.width <= 0.f || img_size.height <= 0.f)
		return;

	// The shape's box on screen, on the device pixel grid so that straight
	// edges along it come out crisp.
	const float ps = getPixelScale();
	const float sx = dest_rect.getWidth() / img_size.width;
	const float sy = dest_rect.getHeight() / img_size.height;
	const Rect box(
		roundToPixel(dest_rect.m_left + layer.m_fieldBox.m_left * sx, ps),
		roundToPixel(dest_rect.m_top + layer.m_fieldBox.m_top * sy, ps),
		roundToPixel(dest_rect.m_left + layer.m_fieldBox.m_right * sx, ps),
		roundToPixel(dest_rect.m_top + layer.m_fieldBox.m_bottom * sy, ps));
	if (box.getWidth() <= 0.f || box.getHeight() <= 0.f)
		return;

	// GUI units per texel. The quad is the box plus the field's margin.
	const float upt_x = box.getWidth() / inner_w;
	const float upt_y = box.getHeight() / inner_h;
	const Rect quad(
		box.m_left - spread * upt_x, box.m_top - spread * upt_y,
		box.m_right + spread * upt_x, box.m_bottom + spread * upt_y);

	// Effect sizes are in the image's units and grow with it; a shape
	// stretched unevenly measures them along its tighter axis.
	const float scale = (std::min)(sx, sy);
	const float upt = (std::min)(upt_x, upt_y);
	// field value per texel of distance
	const float per_texel = 128.f / (spread * 255.f);
	// half a device pixel: a hard edge is antialiased over one
	const float aa = 0.5f / (upt * ps);
	// the outermost texel still has to read as "outside"
	const float max_texels = (std::max)(spread - 1.f, 0.5f * spread);

	const float tex_per_unit_x = 1.f / upt_x;
	const float tex_per_unit_y = 1.f / upt_y;

	const float saved_edge = m_sdfEdge;
	const float saved_softness = m_sdfSoftness;

	// one pass over the field: covers what lies within 'distance' of the
	// shape, fading over 'softness' either side of that line
	auto pass = [&](const Color& colour, const point& offset, float distance, float softness)
	{
		// when the shape is tiny aa outgrows the field: keep the edge inside it
		float d = (std::max)((std::min)((std::max)(distance, 0.f) / upt, max_texels - aa), 0.f);
		float w = (std::max)((std::max)(softness, 0.f) / upt, aa);
		w = (std::min)(w, (std::max)(max_texels - d, 0.25f));

		Rect dest(quad);
		dest.offset(point(offset.x * sx, offset.y * sy));

		Rect final_rect(dest.getIntersection(clip_rect));
		if (final_rect.empty())
			return;
		// The render devices truncate vertices to device pixels; do it here
		// (outwards) and take the texture coordinates of the moved corners,
		// or the shape would shift by up to a pixel.
		final_rect.m_left = std::floor(final_rect.m_left * ps) / ps;
		final_rect.m_top = std::floor(final_rect.m_top * ps) / ps;
		final_rect.m_right = std::ceil(final_rect.m_right * ps) / ps;
		final_rect.m_bottom = std::ceil(final_rect.m_bottom * ps) / ps;

		Rect tex_rect(
			src.m_left + (final_rect.m_left - dest.m_left) * tex_per_unit_x,
			src.m_top + (final_rect.m_top - dest.m_top) * tex_per_unit_y,
			src.m_right + (final_rect.m_right - dest.m_right) * tex_per_unit_x,
			src.m_bottom + (final_rect.m_bottom - dest.m_bottom) * tex_per_unit_y);
		tex_rect *= info.texture->getSize();

		// a hair inside the pixel, so that rounding in the device's own
		// truncation cannot move a corner to the pixel before
		const float nudge = 1.f / (64.f * ps);
		final_rect.m_left += nudge;
		final_rect.m_top += nudge;
		final_rect.m_right += nudge;
		final_rect.m_bottom += nudge;

		m_sdfEdge = (128.f - d * 128.f / spread) / 255.f;
		m_sdfSoftness = w * per_texel;
		addQuad(final_rect, tex_rect, z, info, ColorRect(
			modulate(colour, colors.m_top_left), modulate(colour, colors.m_top_right),
			modulate(colour, colors.m_bottom_left), modulate(colour, colors.m_bottom_right)));
	};

	// as text draws its effects: shadow, glow, outline, then the shape
	const TextEffects& fx = layer.m_effects;
	const point none(0.f, 0.f);
	const float reach = max_texels * upt;
	const float outline = fx.hasOutline() ? (std::min)(fx.outlineWidth * scale, reach) : 0.f;
	if (fx.hasShadow())
		pass(fx.shadowColor, fx.shadowOffset, outline, fx.shadowSoftness * scale);
	if (fx.hasGlow())
	{
		// opaque at the outline, gone glowSize beyond it
		const float size = (std::min)(fx.glowSize * scale, reach - outline);
		if (size > 0.f)
			pass(fx.glowColor, none, outline + 0.5f * size, 0.5f * size);
	}
	if (fx.hasOutline())
		pass(fx.outlineColor, none, outline, 0.f);
	if (layer.m_color.getAlpha() > 0.f)
		pass(layer.m_color, none, 0.f, 0.f);

	m_sdfEdge = saved_edge;
	m_sdfSoftness = saved_softness;
}

}
