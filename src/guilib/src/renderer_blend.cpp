#include "stdafx.h"

#include "renderer.h"
#include "imagesetmanager.h"

#include <algorithm>

// An image part way through a change to another: what a control draws while
// it moves between two visual states. See Renderer::drawBlend.

namespace gui
{

namespace
{
	float lerp(float a, float b, float t)
	{
		return a + (b - a) * t;
	}

	Color lerp(const Color& a, const Color& b, float t)
	{
		return Color(lerp(a.getRed(), b.getRed(), t), lerp(a.getGreen(), b.getGreen(), t),
			lerp(a.getBlue(), b.getBlue(), t), lerp(a.getAlpha(), b.getAlpha(), t));
	}

	point lerp(const point& a, const point& b, float t)
	{
		return point(lerp(a.x, b.x, t), lerp(a.y, b.y, t));
	}

	Rect lerp(const Rect& a, const Rect& b, float t)
	{
		return Rect(lerp(a.m_left, b.m_left, t), lerp(a.m_top, b.m_top, t),
			lerp(a.m_right, b.m_right, t), lerp(a.m_bottom, b.m_bottom, t));
	}

	Color faded(const Color& c, float k)
	{
		return Color(c.getRed(), c.getGreen(), c.getBlue(), c.getAlpha() * k);
	}

	// One effect of two layers (a shadow, a glow, an outline): when only one
	// of them has it, it fades in or out in that layer's colour and shape,
	// rather than passing through the other's unused settings.
	template <class T>
	void blendEffect(bool hasA, bool hasB, const Color& ca, const Color& cb, const T& pa, const T& pb, float t, Color& colour, T& param)
	{
		colour = lerp(hasA ? ca : faded(cb, 0.f), hasB ? cb : faded(ca, 0.f), t);
		param = lerp(hasA ? pa : pb, hasB ? pb : pa, t);
	}

	// Two layers drawn from the same part of the same texture, in the same
	// way: one shape in two looks, which can be blended.
	bool sameShape(const RenderImageInfo& a, const RenderImageInfo& b)
	{
		const SubImage& la = *a.field;
		const SubImage& lb = *b.field;
		return a.texture == b.texture && a.pixel_rect == b.pixel_rect
			&& la.m_fieldSpread == lb.m_fieldSpread
			&& la.m_slice == lb.m_slice && la.m_sliceTexels == lb.m_sliceTexels;
	}

	SubImage blendLayers(const SubImage& a, const SubImage& b, float t)
	{
		SubImage r = b;
		r.m_fieldBox = lerp(a.m_fieldBox, b.m_fieldBox, t);
		r.m_color = lerp(a.m_color, b.m_color, t);
		r.m_glass = lerp(a.m_glass, b.m_glass, t);
		r.m_refraction = lerp(a.m_refraction, b.m_refraction, t);

		const TextEffects& ea = a.m_effects;
		const TextEffects& eb = b.m_effects;
		TextEffects& e = r.m_effects;
		blendEffect(ea.hasShadow(), eb.hasShadow(), ea.shadowColor, eb.shadowColor, ea.shadowOffset, eb.shadowOffset, t, e.shadowColor, e.shadowOffset);
		e.shadowSoftness = lerp(ea.hasShadow() ? ea.shadowSoftness : eb.shadowSoftness, eb.hasShadow() ? eb.shadowSoftness : ea.shadowSoftness, t);
		blendEffect(ea.hasGlow(), eb.hasGlow(), ea.glowColor, eb.glowColor, ea.glowSize, eb.glowSize, t, e.glowColor, e.glowSize);
		blendEffect(ea.hasOutline(), eb.hasOutline(), ea.outlineColor, eb.outlineColor, ea.outlineWidth, eb.outlineWidth, t, e.outlineColor, e.outlineWidth);
		return r;
	}

	// a layer, every colour of it k times as opaque
	SubImage fadeLayer(const SubImage& a, float k)
	{
		SubImage r = a;
		r.m_color = faded(a.m_color, k);
		r.m_glass *= k;
		r.m_effects.shadowColor = faded(a.m_effects.shadowColor, k);
		r.m_effects.glowColor = faded(a.m_effects.glowColor, k);
		r.m_effects.outlineColor = faded(a.m_effects.outlineColor, k);
		return r;
	}

	// true when each of img's sub-images is a distance field layer
	bool allFieldLayers(const Image& img)
	{
		if (!img.hasFieldLayers())
			return false;
		for (size_t i = 0; i < img.count(); ++i)
		{
			const RenderImageInfo info = img.getRenderInfo(i);
			if (!info.texture || !info.field)
				return false;
		}
		return true;
	}

	Rect widest(const Rect& a, const Rect& b)
	{
		return Rect((std::max)(a.m_left, b.m_left), (std::max)(a.m_top, b.m_top),
			(std::max)(a.m_right, b.m_right), (std::max)(a.m_bottom, b.m_bottom));
	}
}

Size Renderer::blendSize(const Image* from, const Image* to, float weight)
{
	const Size a = from ? from->size() : Size(0.f, 0.f);
	const Size b = to ? to->size() : Size(0.f, 0.f);
	return Size(lerp(a.width, b.width, weight), lerp(a.height, b.height, weight));
}

void Renderer::drawBlend(const Image* from, const Image* to, float weight, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors, ImageOps horz, ImageOps vert)
{
	// NaN draws 'to'
	if (!(weight < 1.f) || from == to)
	{
		if (to)
			draw(*to, dest_rect, z, clip_rect, colors, horz, vert);
		return;
	}
	if (weight <= 0.f)
	{
		if (from)
			draw(*from, dest_rect, z, clip_rect, colors, horz, vert);
		return;
	}

	// one of them alone fades in or out
	if (!from || !to)
	{
		ColorRect c(colors);
		c.modulateAlpha(from ? 1.f - weight : weight);
		draw(from ? *from : *to, dest_rect, z, clip_rect, c, horz, vert);
		return;
	}

	if (m_sdfEdge == 0.f && allFieldLayers(*from) && allFieldLayers(*to) && from->size() == to->size())
	{
		// As draw() does for a distance field image: stretched over the
		// rect, its shadow free to leave it as far as either image's bleed.
		Rect clipper(clip_rect.getIntersection(dest_rect));
		if (clipper.empty())
			return;
		clipper = applyBleed(widest(from->bleed(), to->bleed()), dest_rect, clipper);

		const Size& sz = to->size();
		const size_t na = from->count();
		const size_t nb = to->count();
		auto drawLayer = [&](RenderImageInfo info, const SubImage& layer)
		{
			info.field = &layer;
			drawFieldLayer(info, sz, dest_rect, z, clipper, colors);
		};
		for (size_t i = 0; i < (std::max)(na, nb); ++i)
		{
			const bool hasA = i < na;
			const bool hasB = i < nb;
			const RenderImageInfo a = hasA ? from->getRenderInfo(i) : RenderImageInfo();
			const RenderImageInfo b = hasB ? to->getRenderInfo(i) : RenderImageInfo();
			if (hasA && hasB && sameShape(a, b))
			{
				drawLayer(b, blendLayers(*a.field, *b.field, weight));
				continue;
			}
			// A layer only one image has fades with the weight. Two different
			// shapes in one place cross-fade, each opaque past halfway, so
			// that what lies under them does not show through.
			const bool both = hasA && hasB;
			if (hasA)
				drawLayer(a, fadeLayer(*a.field, both ? (std::min)(1.f, 2.f * (1.f - weight)) : 1.f - weight));
			if (hasB)
				drawLayer(b, fadeLayer(*b.field, both ? (std::min)(1.f, 2.f * weight) : weight));
		}
		return;
	}

	// Anything else cross-fades, each image opaque for its half of the way.
	ColorRect ca(colors), cb(colors);
	ca.modulateAlpha((std::min)(1.f, 2.f * (1.f - weight)));
	cb.modulateAlpha((std::min)(1.f, 2.f * weight));
	draw(*from, dest_rect, z, clip_rect, ca, horz, vert);
	draw(*to, dest_rect, z, clip_rect, cb, horz, vert);
}

}
