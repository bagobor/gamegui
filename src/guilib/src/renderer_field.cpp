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

	// One axis of a layer on screen: the shape's box, then the knots between
	// which the field is stretched. A plain layer has two knots, the box plus
	// the field's margin; a sliced one has four, its two corners keeping their
	// size while the stretch between them takes up the rest.
	struct FieldAxis
	{
		bool sliced = false;
		float e0 = 0.f, e1 = 0.f;	// the box, on the device pixel grid
		int count = 0;
		float pos[4];				// GUI units
		float tex[4];				// texels
		float upt = 0.f;			// GUI units per texel where the outline bends

		// d0..d1: the image on screen; size: its own size; b0..b1: the box in it
		bool setBox(float d0, float d1, float size, float b0, float b1, float corners, float ps)
		{
			sliced = corners > 0.f;
			if (sliced)
			{
				// the box keeps its distance from the image's edges
				e0 = roundToPixel(d0 + b0, ps);
				e1 = roundToPixel(d1 - (size - b1), ps);
			}
			else
			{
				const float s = (d1 - d0) / size;
				e0 = roundToPixel(d0 + b0 * s, ps);
				e1 = roundToPixel(d0 + b1 * s, ps);
			}
			return e1 > e0;
		}

		// src0..src1: the cell in the texture; c0, c1: the corners in GUI
		// units, t0, t1: in texels
		bool setKnots(float src0, float src1, float spread, float c0, float c1, float t0, float t1, float ps)
		{
			if (!sliced)
			{
				upt = (e1 - e0) / (src1 - src0 - 2.f * spread);
				count = 2;
				pos[0] = e0 - spread * upt;
				pos[1] = e1 + spread * upt;
				tex[0] = src0;
				tex[1] = src1;
				return upt > 0.f;
			}

			float k1 = t0 > 0.f ? roundToPixel(e0 + c0, ps) : e0;
			float k2 = t1 > 0.f ? roundToPixel(e1 - c1, ps) : e1;
			k1 = (std::min)(k1, e1);
			k2 = (std::max)((std::max)(k2, k1), e0);
			float upt0 = t0 > 0.f ? (k1 - e0) / t0 : 0.f;
			float upt1 = t1 > 0.f ? (e1 - k2) / t1 : 0.f;
			// a side without a corner takes its margin's scale from the other
			if (upt0 <= 0.f) upt0 = upt1;
			if (upt1 <= 0.f) upt1 = upt0;
			if (upt0 <= 0.f)
				return false;
			upt = (std::min)(upt0, upt1);
			count = 4;
			pos[0] = e0 - spread * upt0;
			pos[1] = k1;
			pos[2] = k2;
			pos[3] = e1 + spread * upt1;
			tex[0] = src0;
			tex[1] = src0 + spread + t0;
			tex[2] = src1 - spread - t1;
			tex[3] = src1;
			return true;
		}
	};
}

void Renderer::drawFieldLayer(const RenderImageInfo& info, const Size& img_size, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors)
{
	const SubImage& layer = *info.field;
	const float spread = layer.m_fieldSpread;
	const Rect& src = info.pixel_rect;
	if (src.getWidth() <= 2.f * spread || src.getHeight() <= 2.f * spread || img_size.width <= 0.f || img_size.height <= 0.f)
		return;

	// The shape's box on screen, on the device pixel grid so that straight
	// edges along it come out crisp.
	const float ps = getPixelScale();
	const Rect& slice = layer.m_slice;
	const Rect& slice_texels = layer.m_sliceTexels;
	FieldAxis ax, ay;
	if (!ax.setBox(dest_rect.m_left, dest_rect.m_right, img_size.width, layer.m_fieldBox.m_left, layer.m_fieldBox.m_right, slice.m_left + slice.m_right, ps) ||
		!ay.setBox(dest_rect.m_top, dest_rect.m_bottom, img_size.height, layer.m_fieldBox.m_top, layer.m_fieldBox.m_bottom, slice.m_top + slice.m_bottom, ps))
		return;

	// corners that do not fit the box shrink together, keeping their shape
	float fit = 1.f;
	if (ax.sliced)
		fit = (std::min)(fit, (ax.e1 - ax.e0) / (slice.m_left + slice.m_right));
	if (ay.sliced)
		fit = (std::min)(fit, (ay.e1 - ay.e0) / (slice.m_top + slice.m_bottom));
	if (!ax.setKnots(src.m_left, src.m_right, spread, slice.m_left * fit, slice.m_right * fit, slice_texels.m_left, slice_texels.m_right, ps) ||
		!ay.setKnots(src.m_top, src.m_bottom, spread, slice.m_top * fit, slice.m_bottom * fit, slice_texels.m_top, slice_texels.m_bottom, ps))
		return;

	// Effect sizes are in the image's units. They grow with a stretched image,
	// measured along its tighter axis, and stay as they are where the layer is
	// sliced: there the image grows and the shape's corners do not.
	const float sx = ax.sliced ? 1.f : dest_rect.getWidth() / img_size.width;
	const float sy = ay.sliced ? 1.f : dest_rect.getHeight() / img_size.height;
	const float scale = (std::min)(sx, sy);
	const float upt = (std::min)(ax.upt, ay.upt);
	// field value per texel of distance
	const float per_texel = 128.f / (spread * 255.f);
	// half a device pixel: a hard edge is antialiased over one
	const float aa = 0.5f / (upt * ps);
	// the outermost texel still has to read as "outside"
	const float max_texels = (std::max)(spread - 1.f, 0.5f * spread);
	// a hair inside the pixel, so that rounding in the device's own
	// truncation cannot move a corner to the pixel before
	const float nudge = 1.f / (64.f * ps);

	const float saved_edge = m_sdfEdge;
	const float saved_softness = m_sdfSoftness;

	const bool hasGlass = layer.m_glass > 0.f && m_frameBackdrop && slice.m_left > 0.f && slice_texels.m_left > 0.f && slice_texels.m_top > 0.f;
	enum class Pass
	{
		Field,
		Lens,
		Tint
	};

	// one pass over the field: covers what lies within 'distance' of the
	// shape, fading over 'softness' either side of that line
	auto pass = [&](const Color& colour, const point& offset, float distance, float softness, Pass kind = Pass::Field) {
		// when the shape is tiny aa outgrows the field: keep the edge inside it
		float d = (std::max)((std::min)((std::max)(distance, 0.f) / upt, max_texels - aa), 0.f);
		float w = (std::max)((std::max)(softness, 0.f) / upt, aa);
		w = (std::min)(w, (std::max)(max_texels - d, 0.25f));

		m_sdfEdge = (128.f - d * 128.f / spread) / 255.f;
		m_sdfSoftness = w * per_texel;
		RenderImageInfo source = info;
		const float radius = slice.m_left * fit;
		if (kind == Pass::Lens)
		{
			source.texture = m_frameBackdrop.get();
			m_sdfEdge = -radius;
			m_sdfSoftness = layer.m_refraction * fit * m_glassRefraction;
		}
		else if (kind == Pass::Tint && hasGlass)
		{
			// Fade the tint in from the rim, leaving the bevel clear.
			// Keep the clear edge narrow even on a large circular lens.
			const float bevel = (std::min)(0.13f, 2.25f * per_texel / upt) * layer.m_glass;
			m_sdfEdge += bevel;
			m_sdfSoftness = (std::max)(m_sdfSoftness, bevel);
		}
		const ColorRect tint(
			modulate(colour, colors.m_top_left), modulate(colour, colors.m_top_right),
			modulate(colour, colors.m_bottom_left), modulate(colour, colors.m_bottom_right));

		// whole device pixels, so that the cells of a sliced layer still meet
		const float ox = roundToPixel(offset.x * sx, ps);
		const float oy = roundToPixel(offset.y * sy, ps);

		for (int j = 0; j + 1 < ay.count; ++j)
		{
			for (int i = 0; i + 1 < ax.count; ++i)
			{
				const Rect dest(ax.pos[i] + ox, ay.pos[j] + oy, ax.pos[i + 1] + ox, ay.pos[j + 1] + oy);
				Rect final_rect(dest.getIntersection(clip_rect));
				if (final_rect.empty())
					continue;
				// The render devices truncate vertices to device pixels; do it
				// here (outwards) and take the texture coordinates of the moved
				// corners, or the shape would shift by up to a pixel. Edges
				// already on the grid stay: neighbouring cells must not overlap.
				final_rect.m_left = std::floor(final_rect.m_left * ps + 0.001f) / ps;
				final_rect.m_top = std::floor(final_rect.m_top * ps + 0.001f) / ps;
				final_rect.m_right = std::ceil(final_rect.m_right * ps - 0.001f) / ps;
				final_rect.m_bottom = std::ceil(final_rect.m_bottom * ps - 0.001f) / ps;

				// a cell between two corners may cover no texels at all: it
				// repeats the line through the middle of the shape
				const float tex_per_unit_x = (ax.tex[i + 1] - ax.tex[i]) / dest.getWidth();
				const float tex_per_unit_y = (ay.tex[j + 1] - ay.tex[j]) / dest.getHeight();
				Rect tex_rect(
					ax.tex[i] + (final_rect.m_left - dest.m_left) * tex_per_unit_x,
					ay.tex[j] + (final_rect.m_top - dest.m_top) * tex_per_unit_y,
					ax.tex[i + 1] + (final_rect.m_right - dest.m_right) * tex_per_unit_x,
					ay.tex[j + 1] + (final_rect.m_bottom - dest.m_bottom) * tex_per_unit_y);
				if (kind == Pass::Lens)
				{
					// The sliced circle repeats its centre along each flat
					// side. Relative to that centre the UV is the lens normal
					// times the distance from the flat part of the lens.
					const float cx = (src.m_left + src.m_right) * 0.5f;
					const float cy = (src.m_top + src.m_bottom) * 0.5f;
					tex_rect.offset(point(-cx, -cy));
					tex_rect.scale(Size(slice_texels.m_left, slice_texels.m_top));
					tex_rect *= radius;
				}
				else
					tex_rect *= info.texture->getSize();

				final_rect.m_left += nudge;
				final_rect.m_top += nudge;
				final_rect.m_right += nudge;
				final_rect.m_bottom += nudge;
				addQuad(final_rect, tex_rect, z, source, tint);
			}
		}
	};

	// The capture must precede even the first shadow quad. Save that
	// boundary in the draw cache so replay sees the same layer order.
	m_startsGlass = hasGlass;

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
	if (hasGlass)
		pass(Color(1.f, 1.f, 1.f, layer.m_glass), none, 0.f, 0.f, Pass::Lens);
	if (layer.m_color.getAlpha() > 0.f)
	{
		Color fill = layer.m_color;
		if (layer.m_glass > 0.f && m_glassTint != 1.f)
			fill.setAlpha((std::min)(1.f, fill.getAlpha() * m_glassTint));
		if (fill.getAlpha() > 0.f)
			pass(fill, none, 0.f, 0.f, Pass::Tint);
	}

	m_startsGlass = false;
	m_sdfEdge = saved_edge;
	m_sdfSoftness = saved_softness;
}

}
