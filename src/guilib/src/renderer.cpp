#include "stdafx.h"
#include "renderer.h"

#include "imagesetmanager.h"

#include <algorithm>
#include <cmath>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "ftfont.h"

enum
{
	VERTEX_PER_QUAD = 4,
	VERTEX_PER_TRIANGLE = 3,
	QUADS_BUFFER = 8000,
	VERTEXBUFFER_CAPACITY = QUADS_BUFFER * VERTEX_PER_QUAD,
	INDEXBUFFER_CAPACITY = QUADS_BUFFER * 6,
};

namespace gui
{

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4355)
#endif

Renderer::Renderer(RenderDevice& render_device, filesystem_ptr fs) :
	m_texmanager(*this),
	m_num_quads(0),
	m_num_batches(0),
	m_originalsize(1.f, 1.f),
	m_hdpi(96),
	m_vdpi(96),
	m_maxTextureSize(4096),
	m_pixelScale(1.f),
	m_isQueueing(true),
	GuiZInitialValue(1.0f),
	GuiZElementStep(0.001f),
	GuiZLayerStep(0.0001f),
	m_filesystem(fs),
	m_render_device(render_device)
{
	assert (fs && "Filesystem must be provided!");

	m_quads.resize(10000);
	m_batches.resize(1000);
	resetZValue();
}

#ifdef _MSC_VER
#pragma warning(pop)
#endif

Renderer::~Renderer(void)
{

}

void Renderer::addCallback(AfterRenderCallbackFunc callback, WindowBase* window, const Rect& dest, const Rect& clip)
{
	// Not queueing: draw now, so run the callback right away
	if (!m_isQueueing)
	{
		if (window && callback)
			callback(window, dest, clip);
		return;
	}

	// what a callback draws is not known: the frame counts as changed,
	// everywhere
	m_frameChanged = true;
	m_damage.setFull();
	m_frameHasCallback = true;
	m_needToAddCallback = true;
	m_callbackInfo.afterRenderCallback = callback;
	m_callbackInfo.window = window;
	m_callbackInfo.dest = dest;
	m_callbackInfo.clip = clip;
}



FontPtr	Renderer::createFont(const std::string& name, const std::string& fontname, unsigned int size, const std::string& emoji, unsigned int style, const std::string& fallback) {
	return FontPtr(new FreeTypeFont(name, fontname, size, *this, emoji, style, fallback));
}

void Renderer::doRender() {
	Size scale (1.f, 1.f);
	/*if (m_autoScale)
	{
		Size& viewport = getViewportSize();
		scale.width = viewport.width / m_originalsize.width;
		scale.height = viewport.height / m_originalsize.height;
	}*/

	m_damage.version = m_frameVersion;
	m_render_device.setFrameDamage(m_damage);
	m_lastDamage = m_damage;
	m_render_device.render(m_batches, m_quads, m_num_batches, scale);
	m_damage.reset();
}

void Renderer::immediateDraw(const Image& img, const Rect& dest_rect, float z, const Rect& clip_rect,const ColorRect& colors)
{
	// get the rect area that we will actually draw to (i.e. perform clipping)
	Rect final_rect(dest_rect.getIntersection(clip_rect));

	// check if rect was totally clipped
	if (final_rect.getWidth() != 0)
	{
		size_t images = img.count();
		for(size_t i = 0; i < images; ++i)
		{
			RenderImageInfo info = img.getRenderInfo(i);
			if(!info.texture)
				continue;
			const Rect& source_rect = info.pixel_rect;

			const float x_scale = 1.f;
			const float y_scale = 1.f;

			float tex_per_pix_x = source_rect.getWidth() / dest_rect.getWidth();
			float tex_per_pix_y = source_rect.getHeight() / dest_rect.getHeight();

			// calculate final, clipped, texture co-ordinates
			Rect  tex_rect((source_rect.m_left + ((final_rect.m_left - dest_rect.m_left) * tex_per_pix_x)) * x_scale,
				(source_rect.m_top + ((final_rect.m_top - dest_rect.m_top) * tex_per_pix_y)) * y_scale,
				(source_rect.m_right + ((final_rect.m_right - dest_rect.m_right) * tex_per_pix_x)) * x_scale,
				(source_rect.m_bottom + ((final_rect.m_bottom - dest_rect.m_bottom) * tex_per_pix_y)) * y_scale);

			tex_rect *= info.texture->getSize();

			// queue a quad to be rendered
			Rect rc(final_rect);
			rc.m_left += info.offset.x;
			rc.m_top += info.offset.y;

			QuadInfo quad;
			fillQuad(quad, rc, tex_rect, z, info, colors);
			m_render_device.renderImmediate(quad, info.texture, info.isAdditiveBlend);
		}
	}
}

void Renderer::immediateFill(const Rect& dest, const Color& color)
{
	// immediateDraw divides by the size of what it draws
	if (dest.empty())
		return;
	if (!m_fillImage)
	{
		const unsigned char white[4] = { 255, 255, 255, 255 };
		TexturePtr texel = createTexture(white, sizeof(white), 1, 1, Texture::PF_RGBA8888);
		if (!texel)
			return;
		m_fillImages.reset(new Imageset("immediatefill"));
		SubImage sub;
		sub.m_ordinal = m_fillImages->AppendTexture(texel);
		sub.m_src = Rect(0.f, 0.f, 1.f, 1.f);
		Image::SubImages subs(1, sub);
		m_fillImages->DefineImage("white", Size(1.f, 1.f), subs);
		m_fillImage = m_fillImages->GetImage("white");
		if (!m_fillImage)
			return;
	}
	immediateDraw(*m_fillImage, dest, 0.f, Rect(point(0.f, 0.f), getViewportSize()), ColorRect(color));
}

void Renderer::draw(const Image& img, const Rect& dest_rect, float z, const Rect& clip_rect,const ColorRect& colors, ImageOps horz, ImageOps vert)
{
	Size imgSz = img.size();

	// a distance field shape is made to be stretched: tiles of it would
	// repeat its corners
	if (img.hasFieldLayers())
		horz = vert = ImageOps::Stretch;

	unsigned int horzTiles = 1;
	unsigned int vertTiles = 1;

	float xpos = dest_rect.m_left;
	float ypos = dest_rect.m_top;

	switch (horz)
    {
	case ImageOps::Tile:
		// an image without a width has no tiles to count
		if(dest_rect.getWidth() <= 0.f || !(imgSz.width > 0.f))
			return;
		horzTiles = (unsigned int)((dest_rect.getWidth() + (imgSz.width - 1)) / imgSz.width);
		break;
	case ImageOps::Stretch:
	default:
		imgSz.width = dest_rect.getWidth();
		break;
	}

	switch (vert)
    {
	case ImageOps::Tile:
		if(dest_rect.getHeight() <= 0.f || !(imgSz.height > 0.f))
			return;
		vertTiles = (unsigned int)((dest_rect.getHeight() + (imgSz.height - 1)) / imgSz.height);
		break;
	case ImageOps::Stretch:
	default:
		imgSz.height = dest_rect.getHeight();
		break;
	}

	// perform final rendering (actually is now a caching of the images which will be drawn)
    Rect finalRect;
    Rect finalClipper(clip_rect.getIntersection(dest_rect));
	// nothing drawn lies inside an empty clip
	if (finalClipper.empty())
        return;

	if (img.hasBleed())
		finalClipper = applyBleed(img.bleed(), dest_rect, finalClipper);

    // Tiled over an area far larger than its clip (the background of a long
    // list), most tiles would be clipped away one at a time: step over the
    // tiles that cannot reach the clip. 'pad' is how far a tile may draw
    // outside its own rectangle: what its sub-images overhang, and an
    // allowance for rounding. A tile nearer to the clip than that is drawn,
    // and clipped, as before.
    const Size& fullSz = img.size();
    bool cull = (horzTiles > 1 || vertTiles > 1) && imgSz.width > 0.f && imgSz.height > 0.f
        && fullSz.width > 0.f && fullSz.height > 0.f;
    float pad = 1.f;
    if (cull)
    {
        const float sx = imgSz.width / fullSz.width;
        const float sy = imgSz.height / fullSz.height;
        const size_t images = img.count();
        for (size_t i = 0; i < images; ++i)
        {
            const RenderImageInfo info = img.getRenderInfo(i);
            if (!info.texture)
                continue;
            const Rect sub(info.offset + info.crop, info.pixel_rect.getSize());
            const float reach[] = { 1.f - sub.m_left * sx, 1.f - sub.m_top * sy,
                1.f + sub.m_right * sx - imgSz.width, 1.f + sub.m_bottom * sy - imgSz.height };
            for (float r : reach)
            {
                if (!(r <= pad))
                    pad = r;
            }
        }
        // Rounding: a unit, and more far from the origin, where a tile's
        // size, the difference of two positions added up tile by tile, is a
        // few float steps off and the overhang multiplies that.
        const float edges[4] = { dest_rect.m_left, dest_rect.m_top, dest_rect.m_right, dest_rect.m_bottom };
        float reach = 0.f;
        for (int i = 0; i < 4; ++i)
        {
            if (!(fabsf(edges[i]) <= reach))
                reach = fabsf(edges[i]);
        }
        const float tile = imgSz.width < imgSz.height ? imgSz.width : imgSz.height;
        pad += (pad / tile + 2.f) * reach * 1.0e-6f;

        // an image or an area whose numbers make no sense: draw every tile
        cull = pad < 1.0e6f;
    }

    finalRect.m_top = ypos;
    finalRect.m_bottom = ypos + imgSz.height;

    for (unsigned int row = 0; row < vertTiles; ++row)
    {
        if (cull)
        {
            // the rows run downwards: no later one reaches the clip either
            if (finalRect.m_top - pad >= finalClipper.m_bottom)
                break;
            if (finalRect.m_bottom + pad <= finalClipper.m_top)
            {
                finalRect.m_top += imgSz.height;
                finalRect.m_bottom += imgSz.height;
                continue;
            }
        }

        finalRect.m_left = xpos;
        finalRect.m_right = xpos + imgSz.width;

        for (unsigned int col = 0; col < horzTiles; ++col)
        {
            if (cull && finalRect.m_left - pad >= finalClipper.m_right)
                break;

            // add image to the rendering cache for the target window.
            if (!cull || finalRect.m_right + pad > finalClipper.m_left)
                draw(img, finalRect, z, finalClipper, colors/*,  quad_split_mode*/);

            finalRect.m_left += imgSz.width;
            finalRect.m_right += imgSz.width;
        }

        finalRect.m_top += imgSz.height;
        finalRect.m_bottom += imgSz.height;
    }
}

Rect Renderer::applyBleed(const Rect& bleed, const Rect& dest_rect, Rect clipper) const
{
	// The image's shadow or glow may leave its rect, on the sides where
	// the clip did not cut into the image itself.
	if (bleed.m_left > 0.f && clipper.m_left <= dest_rect.m_left)
		clipper.m_left = (std::max)(dest_rect.m_left - bleed.m_left, m_bleedClip.m_left);
	if (bleed.m_top > 0.f && clipper.m_top <= dest_rect.m_top)
		clipper.m_top = (std::max)(dest_rect.m_top - bleed.m_top, m_bleedClip.m_top);
	if (bleed.m_right > 0.f && clipper.m_right >= dest_rect.m_right)
		clipper.m_right = (std::min)(dest_rect.m_right + bleed.m_right, m_bleedClip.m_right);
	if (bleed.m_bottom > 0.f && clipper.m_bottom >= dest_rect.m_bottom)
		clipper.m_bottom = (std::min)(dest_rect.m_bottom + bleed.m_bottom, m_bleedClip.m_bottom);
	return clipper;
}

void Renderer::drawLine(const Image& img, const vec2* p, size_t size, float z, const Rect& /*clip_rect*/, const Color& color, float width)
{
	ColorRect color_rect(color);

	vec2 p0, p1, p2, p3;

	const size_t images = img.count();
	for(size_t img_idx = 0; img_idx < images; ++img_idx)
	{
		RenderImageInfo info = img.getRenderInfo(img_idx);
		if(!info.texture)
			continue;

		Rect source_rect = info.pixel_rect;
		source_rect *= info.texture->getSize();

		const vec2* arr = p;

		for(size_t i = 0; i < size - 1; ++i)
		{
			const vec2& v1 = *arr; ++arr;
			const vec2& v2 = *arr; ++arr;

			vec2 dir = make_normal(v2-v1);

			vec2 nv(-dir.y, dir.x);
			nv *= width*0.5f;

			p0 = v1 + nv;
			p1 = v2 + nv;

			p2 = v1 - nv;
			p3 = v2 - nv;

			p0.x += info.offset.x;
			p2.x += info.offset.x;
			p0.y += info.offset.y;
			p1.y += info.offset.y;

			addQuad(p0, p1, p2, p3, source_rect, z, info, color_rect);
		}
	}
}

void Renderer::draw(const Image& img, const Rect& dest_rect, float z, const Rect& clip_rect,const ColorRect& colors)
{
	const Size& sz = img.size();
	size_t images = img.count();
	for(size_t i = 0; i < images; ++i)
	{
		RenderImageInfo info = img.getRenderInfo(i);
		if(!info.texture)
			continue;

		if (info.field && m_sdfEdge == 0.f)
		{
			drawFieldLayer(info, sz, dest_rect, z, clip_rect, colors);
			continue;
		}

		float orig_scale_x = dest_rect.getWidth() / sz.width;
		float orig_scale_y = dest_rect.getHeight() / sz.height;

		Rect sub(info.offset + info.crop, info.pixel_rect.getSize());

		Rect dest(
			sub.m_left * orig_scale_x,
			sub.m_top * orig_scale_y,
			sub.m_right * orig_scale_x,
			sub.m_bottom * orig_scale_y);
		dest.offset(dest_rect.getPosition());

		// get the rect area that we will actually draw to (i.e. perform clipping)
		Rect final_rect(dest.getIntersection(clip_rect));
		if (final_rect.empty())
			continue;

		const Rect& source_rect = info.pixel_rect;

		float tex_per_pix_x = source_rect.getWidth() / dest.getWidth();
		float tex_per_pix_y = source_rect.getHeight() / dest.getHeight();

		// calculate final, clipped, texture co-ordinates
		Rect  tex_rect(
			(source_rect.m_left + ((final_rect.m_left - dest.m_left) * tex_per_pix_x)),
			(source_rect.m_top + ((final_rect.m_top - dest.m_top) * tex_per_pix_y)),
			(source_rect.m_right + ((final_rect.m_right - dest.m_right) * tex_per_pix_x)),
			(source_rect.m_bottom + ((final_rect.m_bottom - dest.m_bottom) * tex_per_pix_y))
			);

		tex_rect *= info.texture->getSize();

		// queue a quad to be rendered
		addQuad(final_rect, tex_rect, z, info, colors);
	}
}

void Renderer::drawDistanceField(const Image& img, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors, float edge, float softness)
{
	m_sdfEdge = edge;
	m_sdfSoftness = softness;
	draw(img, dest_rect, z, clip_rect, colors);
	m_sdfEdge = 0.f;
	m_sdfSoftness = 0.f;
}

namespace
{
	Rect quadBounds(const QuadInfo& q)
	{
		Rect r(q.positions[0].x, q.positions[0].y, q.positions[0].x, q.positions[0].y);
		for (int i = 1; i < 4; ++i)
		{
			r.m_left = (std::min)(r.m_left, q.positions[i].x);
			r.m_top = (std::min)(r.m_top, q.positions[i].y);
			r.m_right = (std::max)(r.m_right, q.positions[i].x);
			r.m_bottom = (std::max)(r.m_bottom, q.positions[i].y);
		}
		return r;
	}

	void unite(Rect& r, const Rect& other, bool& any)
	{
		if (!any)
		{
			r = other;
			any = true;
			return;
		}
		r.m_left = (std::min)(r.m_left, other.m_left);
		r.m_top = (std::min)(r.m_top, other.m_top);
		r.m_right = (std::max)(r.m_right, other.m_right);
		r.m_bottom = (std::max)(r.m_bottom, other.m_bottom);
	}

	// QuadInfo has padding: compared field by field, never with memcmp
	bool sameQuad(const QuadInfo& a, const QuadInfo& b)
	{
		for (int i = 0; i < 4; ++i)
			if (a.positions[i].x != b.positions[i].x || a.positions[i].y != b.positions[i].y)
				return false;
		return a.z == b.z && a.texPosition == b.texPosition && a.topLeftCol == b.topLeftCol && a.topRightCol == b.topRightCol && a.bottomLeftCol == b.bottomLeftCol && a.bottomRightCol == b.bottomRightCol && a.sdfEdge == b.sdfEdge && a.sdfSoftness == b.sdfSoftness && a.startsGlass == b.startsGlass;
	}
}

Renderer::Capture Renderer::beginCapture(DrawCache& cache)
{
	const Capture previous = m_capture;
	m_capture.cache = &cache;
	m_capture.oldCount = cache.valid ? cache.count : 0;
	// a cache that held nothing usable counts as changed
	m_capture.changed = !cache.valid;
	cache.count = 0;
	return previous;
}

bool Renderer::endCapture(const Capture& previous)
{
	assert(m_capture.cache);
	const bool changed = m_capture.changed || m_capture.cache->count != m_capture.oldCount;
	DrawCache& cache = *m_capture.cache;
	cache.valid = true;
	if (changed)
	{
		m_frameChanged = true;
		// quads that went: where they were
		for (std::size_t i = cache.count; i < m_capture.oldCount; ++i)
			unite(m_capture.damage, quadBounds(cache.quads[i].quad), m_capture.damaged);
		if (m_capture.damaged)
			m_damage.add(m_capture.damage);
		Rect bounds(0.f, 0.f, 0.f, 0.f);
		bool any = false;
		for (std::size_t i = 0; i < cache.count; ++i)
			unite(bounds, quadBounds(cache.quads[i].quad), any);
		cache.bounds = bounds;
	}
	m_capture = previous;
	return changed;
}

void Renderer::appendCached(const DrawCache& cache)
{
	if (!m_capture.cache)
	{
		// the frame is the last one again only while the same caches come
		// in the same order: a window that came, went or moved in the
		// order changes what is drawn over what, where it is and where
		// every window drawn after it is
		endLooseRun();
		if (m_frameCacheIndex < m_frameCaches.size())
		{
			FrameCache& last = m_frameCaches[m_frameCacheIndex];
			if (last.id != cache.id)
			{
				m_damage.add(last.bounds);
				m_damage.add(cache.bounds);
				last.id = cache.id;
				m_frameChanged = true;
			}
			else if (!(last.bounds == cache.bounds))
			{
				// its quads were dropped and drawn again elsewhere
				m_damage.add(last.bounds);
				m_damage.add(cache.bounds);
			}
			last.bounds = cache.bounds;
		}
		else
		{
			m_frameCaches.push_back(FrameCache{ cache.id, cache.bounds });
			m_damage.add(cache.bounds);
			m_frameChanged = true;
		}
		++m_frameCacheIndex;
	}

	const DrawCache::Entry* e = cache.quads.data();
	for (std::size_t i = 0; i < cache.count; ++i)
	{
		if (m_capture.cache)
			emitQuad(e[i].quad, e[i].texture, e[i].additive);
		else
			pushQuad(e[i].quad, e[i].texture, e[i].additive);
	}
}

bool Renderer::frameChanged() const
{
	return m_frameChanged;
}

void Renderer::addLoose(const QuadInfo& quad)
{
	unite(m_looseRun, quadBounds(quad), m_inLooseRun);
}

void Renderer::endLooseRun()
{
	if (!m_inLooseRun)
		return;
	m_looseRects.push_back(m_looseRun);
	m_inLooseRun = false;
}

void Renderer::clearRenderList(void)
{
	//m_quadlist.clear();
	m_num_quads = 0;
	m_num_batches = 0;
}

void Renderer::setGlassBackdrop(const TexturePtr& scene, bool drawBackground)
{
	if (scene && &scene->getRenderer() != &m_render_device)
		return;
	if (m_glassBackdrop == scene && m_drawBackground == drawBackground)
		return;
	m_glassBackdrop = scene;
	m_drawBackground = drawBackground;
	invalidateDrawCaches();
}

void Renderer::setGlassSettings(float tint, float blur, float refraction)
{
	if (!std::isfinite(tint) || !std::isfinite(blur) || !std::isfinite(refraction))
		return;
	tint = std::clamp(tint, 0.f, 2.f);
	blur = std::clamp(blur, 0.f, 3.f);
	refraction = std::clamp(refraction, 0.f, 2.f);
	if (m_glassTint == tint && m_render_device.getGlassBlur() == blur && m_glassRefraction == refraction)
		return;
	m_glassTint = tint;
	m_render_device.m_glassBlur = blur;
	m_glassRefraction = refraction;
	invalidateDrawCaches();
}

void Renderer::setGlassReflection(float strength)
{
	if (!std::isfinite(strength))
		return;
	strength = std::clamp(strength, 0.f, 1.f);
	if (m_render_device.getGlassReflection() == strength)
		return;
	m_render_device.m_glassReflection = strength;
	invalidateDrawCaches();
}

bool Renderer::updateGlassPointer(point position)
{
	if (!m_frameBackdrop || m_render_device.getGlassReflection() <= 0.f)
		return false;
	const Size viewport = getViewportSize();
	constexpr float radius = RenderDevice::glassLightRadius;
	if (!(position.x >= 0.f && position.y >= 0.f && position.x < viewport.width && position.y < viewport.height))
		position = point(-radius, -radius);

	point& previous = m_render_device.m_glassPointer;
	if (position == previous)
		return false;

	// Both footprints need repainting, even if the pointer jumped
	// straight from one control to another between frames.
	const Rect screen(point(0.f, 0.f), viewport);
	auto damage = [&](point p) {
		m_damage.add(screen.getIntersection(Rect(p.x - radius, p.y - radius, p.x + radius, p.y + radius)));
	};
	damage(previous);
	damage(position);
	previous = position;
	return true;
}

// The shaders sample half the inset distance outside the rim, with
// two more taps one unit either way along the tangent.
static constexpr float reflectionBand = 6.f;

void Renderer::beginGlassWindow(const Rect& visible)
{
	m_glassWindow = true;
	const Rect bounds = m_transform ? m_transform->map(visible).getIntersection(m_transform->clip) : visible;
	if (bounds.empty())
		return;
	// A neighbour can reflect in the edge without lying behind the
	// window. Keep the denser blur for actual overlap.
	const float outside = 0.5f * reflectionBand;
	// A scaled or clipped pane can use the entire sampling offset.
	const float reach = m_transform ? 1.5f * reflectionBand + 1.f : std::sqrt(outside * outside + 1.f);
	const float pad = m_render_device.getGlassReflection() > 0.f ? reach + 0.5f / m_pixelScale : 0.f;
	const Rect nearby(bounds.m_left - pad, bounds.m_top - pad, bounds.m_right + pad, bounds.m_bottom + pad);
	const size_t sceneQuads = m_drawBackground ? 1 : 0;
	m_glassOverlap = m_frameHasCallback;
	for (size_t i = m_num_quads; !m_glassOverlap && i > sceneQuads; --i)
	{
		const Rect behind = quadBounds(m_quads[i - 1]);
		m_glassOverlap = !bounds.getIntersection(behind).empty();
		if (!m_sampleGlass && !nearby.getIntersection(behind).empty())
			m_sampleGlass = true;
	}
	m_sampleGlass = m_sampleGlass || m_glassOverlap;
	m_captureGlass = m_sampleGlass;
}

void Renderer::beginBatching()
{
	m_needToAddCallback = false;
	clearRenderList();

	// Keep the texture alive until the batches that reference it are gone.
	m_frameBackdrop = m_glassBackdrop;
	endGlassWindow();

	// Paint over last frame's uncached draws even when none follow.
	// A callback could have drawn anywhere.
	m_frameChanged = !m_lastLooseRects.empty() || m_frameHasCallback;
	if (m_frameHasCallback)
		m_damage.setFull();
	m_frameHasCallback = false;
	m_frameCacheIndex = 0;
	if (m_frameGeneration != drawCacheGeneration())
	{
		m_frameGeneration = drawCacheGeneration();
		m_frameChanged = true;
		m_damage.setFull();
	}
	const Size viewport = getViewportSize();
	if (viewport != m_frameViewport)
	{
		m_frameViewport = viewport;
		m_frameChanged = true;
		m_damage.setFull();
	}
	m_inLooseRun = false;
	if (m_drawBackground && m_frameBackdrop && viewport.width > 0.f && viewport.height > 0.f)
	{
		// A change to the scene or viewport already damages the whole frame.
		RenderImageInfo scene{};
		scene.texture = m_frameBackdrop.get();
		QuadInfo quad;
		fillQuad(quad, Rect(point(0.f, 0.f), viewport), Rect(0.f, 0.f, 1.f, 1.f),
			GuiZInitialValue, scene, ColorRect(Color(1.f, 1.f, 1.f, 1.f)));
		pushQuad(quad, scene.texture, false);
	}
}

void Renderer::endBatching()
{
	// fewer caches than the last frame had
	if (m_frameCacheIndex != m_frameCaches.size())
	{
		for (std::size_t i = m_frameCacheIndex; i < m_frameCaches.size(); ++i)
			m_damage.add(m_frameCaches[i].bounds);
		m_frameCaches.resize(m_frameCacheIndex);
		m_frameChanged = true;
	}

	// quads drawn outside the caches are never known to be the same: where
	// they were and where they are now
	endLooseRun();
	for (const Rect& r : m_lastLooseRects)
		m_damage.add(r);
	for (const Rect& r : m_looseRects)
		m_damage.add(r);
	m_lastLooseRects.swap(m_looseRects);
	m_looseRects.clear();

	if (m_frameChanged && ++m_frameVersion == 0)
		m_frameVersion = 1;

	if (!m_num_batches) return;
	// Close the last batch
	m_batches[m_num_batches - 1].numQuads = m_num_quads - m_batches[m_num_batches - 1].startQuad;

	if (!m_needToAddCallback)
	{
		m_callbackInfo.window = nullptr;
		m_callbackInfo.afterRenderCallback = nullptr;
	}
	m_needToAddCallback = false;
	m_batches[m_num_batches - 1].callbackInfo = m_callbackInfo;
	if (m_frameBackdrop)
		prepareGlass();
}

// Resolve captures after batching, when the device-space transforms and
// clips are known. A frame's caption and body share one pre-shadow image.
void Renderer::prepareGlass()
{
	BatchInfo* capture = nullptr;
	bool any = false;
	for (size_t i = 0; i < m_num_batches; ++i)
	{
		BatchInfo& batch = m_batches[i];
		if (batch.captureGlass)
		{
			capture = &batch;
			any = false;
		}
		if (!capture || !batch.sampleGlass)
			continue;
		for (size_t j = 0; j < batch.numQuads; ++j)
		{
			const QuadInfo& q = m_quads[batch.startQuad + j];
			const float shift = std::abs(q.sdfSoftness);
			// The rotated overlap filter reaches 2.25 * (2 + .87)
			// units per blur step. The smaller kernel uses four diagonals.
			const float blur = q.sdfSoftness < 0.f ? 6.5f : (std::min)(3.f, -q.sdfEdge * 0.25f);
			// Include the full mirror offset and the tap along the tangent,
			// even if the control is clipped or scaled.
			const float mirror = m_render_device.getGlassReflection() > 0.f ? 1.5f * (std::min)(reflectionBand, -q.sdfEdge) + 1.f : 0.f;
			const float pad = (std::max)(blur * m_render_device.getGlassBlur(), mirror) + 1.f / m_pixelScale;
			Rect area = quadBounds(q);
			const Rect& uv = q.texPosition;
			area.m_left -= pad + (uv.m_right > 0.f ? shift : 0.f);
			area.m_top -= pad + (uv.m_bottom > 0.f ? shift : 0.f);
			area.m_right += pad + (uv.m_left < 0.f ? shift : 0.f);
			area.m_bottom += pad + (uv.m_top < 0.f ? shift : 0.f);
			unite(capture->glassRegion, area, any);
		}
	}

	// Neighbouring controls can reuse a capture if no intervening draw
	// touched the pixels the next lens needs. Keep the copied area local.
	BatchInfo* previous = nullptr;
	for (size_t i = 0; i < m_num_batches; ++i)
	{
		BatchInfo& batch = m_batches[i];
		if (batch.captureGlass && batch.glassRegion.empty())
			batch.captureGlass = false;
		if (batch.captureGlass)
		{
			if (previous && batch.startQuad - previous->startQuad < 256)
			{
				const Rect& area = batch.glassRegion;
				Rect combined = previous->glassRegion;
				bool valid = true;
				unite(combined, area, valid);
				auto pixels = [](const Rect& r) { return r.getWidth() * r.getHeight(); };
				bool share = pixels(combined) <= 1.5f * (pixels(previous->glassRegion) + pixels(area));
				for (size_t j = previous->startQuad; share && j < batch.startQuad; ++j)
					share = quadBounds(m_quads[j]).getIntersection(area).empty();
				if (share)
				{
					previous->glassRegion = combined;
					batch.captureGlass = false;
				}
			}
			if (batch.captureGlass)
				previous = &batch;
		}
		if (batch.callbackInfo.afterRenderCallback)
			previous = nullptr;
	}
}


void Renderer::sortQuads(void)
{
}

const Size Renderer::getSize(void)
{
	//if(m_autoScale)
	//	return getOriginalSize();
	//else
		return getViewportSize();
}

TexturePtr Renderer::createTextureInstance(const std::string& filename)
{
	return m_render_device.createTexture(filename);
}


TexturePtr	Renderer::createTexture(const std::string& filename) {
	return m_texmanager.createTexture(filename);
}

TexturePtr	Renderer::createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) {
	return m_render_device.createTexture(data, size, width, height, format);
}

TexturePtr	Renderer::createTexture(unsigned int width, unsigned int height, Texture::PixelFormat format) {
	return createTexture(nullptr, 0, width, height, format);
}

TexturePtr	Renderer::updateTexture(TexturePtr p, const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) {
	if (p)
	{
		p->update(data, size, width, height, format);
		// cached quads may point at what it held before
		invalidateDrawCaches();
	}
	return p;
}

void Renderer::updateTextureRegion(const TexturePtr& texture, const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format,
	unsigned int x, unsigned int y, unsigned int regionWidth, unsigned int regionHeight)
{
	if (!texture || !Texture::validRegion(data, size, width, height, format, x, y, regionWidth, regionHeight))
		return;
	if (m_partialTextureUpdates)
		texture->updateRegion(data, size, width, height, format, x, y, regionWidth, regionHeight);
	else
		texture->update(data, size, width, height, format);
	invalidateDrawCaches();
}

void Renderer::cleanup(bool complete)
{
	m_num_quads = 0;
	m_num_batches = 0;
	m_frameCaches.clear();
	invalidateDrawCaches();
	if(complete)
	{
		m_texmanager.cleanup();
		m_fillImage = nullptr;
		m_fillImages.reset();
	}
}

Size Renderer::getViewportSize() const
{
	const RenderDevice::ViewPort& vp = m_render_device.getViewport();
	return Size((float)vp.w, (float)vp.h);
}

void Renderer::fillQuad(QuadInfo& quad, const Rect& rc, const Rect& uv, float z, const RenderImageInfo& img, const ColorRect& colors)
{
	quad.positions[0].x	= quad.positions[2].x = rc.m_left;
	quad.positions[0].y	= quad.positions[1].y = rc.m_top;
	quad.positions[1].x	= quad.positions[3].x = rc.m_right;
	quad.positions[2].y	= quad.positions[3].y = rc.m_bottom;

	assert(img.texture);
	quad.z				= z;
	quad.texPosition	= uv;
	quad.topLeftCol		= colors.m_top_left.getARGB();
	quad.topRightCol	= colors.m_top_right.getARGB();
	quad.bottomLeftCol	= colors.m_bottom_left.getARGB();
	quad.bottomRightCol	= colors.m_bottom_right.getARGB();
	quad.isAdditiveBlend = img.isAdditiveBlend;
	quad.sdfEdge		= m_sdfEdge;
	quad.sdfSoftness	= m_sdfSoftness;
}

void Renderer::addQuad(const vec2& p0, const vec2& p1, const vec2& p2, const vec2& p3, const Rect& tex_rect, float z, const RenderImageInfo& img, const ColorRect& colors) {
	QuadInfo quad;

	quad.positions[0].x = p0.x;
	quad.positions[0].y = p0.y;

	quad.positions[1].x = p1.x;
	quad.positions[1].y = p1.y;

	quad.positions[2].x = p2.x;
	quad.positions[2].y = p2.y;

	quad.positions[3].x = p3.x;
	quad.positions[3].y = p3.y;

	quad.z = z;
	quad.texPosition = tex_rect;
	quad.topLeftCol = colors.m_top_left.getARGB();
	quad.topRightCol = colors.m_top_right.getARGB();
	quad.bottomLeftCol = colors.m_bottom_left.getARGB();
	quad.bottomRightCol = colors.m_bottom_right.getARGB();
	if (m_alphaScale < 1.f)
	{
		// ARGB: the alpha is the top byte
		unsigned long* corners[] = { &quad.topLeftCol, &quad.topRightCol, &quad.bottomLeftCol, &quad.bottomRightCol };
		for (unsigned long* c : corners)
		{
			const unsigned long alpha = (unsigned long)((float)((*c >> 24) & 0xFF) * m_alphaScale + 0.5f);
			*c = (*c & 0x00FFFFFFul) | (alpha << 24);
		}
	}
	quad.isAdditiveBlend = img.isAdditiveBlend;
	quad.sdfEdge = m_sdfEdge;
	quad.sdfSoftness = m_sdfSoftness;
	quad.startsGlass = m_startsGlass;

	if (m_transform)
	{
		emitTransformedQuad(quad, img.texture, img.isAdditiveBlend);
		return;
	}
	emitQuad(quad, img.texture, img.isAdditiveBlend);
}

GUI_NOINLINE void Renderer::emitTransformedQuad(QuadInfo& quad, Texture* texture, bool additive)
{
	if (transformQuad(quad))
		emitQuad(quad, texture, additive);
}

namespace
{
	struct Channels { float a, r, g, b; };

	Channels channelsOf(unsigned long argb)
	{
		Channels c;
		c.a = (float)((argb >> 24) & 0xFF);
		c.r = (float)((argb >> 16) & 0xFF);
		c.g = (float)((argb >> 8) & 0xFF);
		c.b = (float)(argb & 0xFF);
		return c;
	}

	unsigned long byteOf(float v)
	{
		return v <= 0.f ? 0ul : v >= 255.f ? 255ul : (unsigned long)(v + 0.5f);
	}

	unsigned long argbOf(const Channels& c)
	{
		return (byteOf(c.a) << 24) | (byteOf(c.r) << 16) | (byteOf(c.g) << 8) | byteOf(c.b);
	}

	unsigned long modulated(unsigned long argb, const Color& m)
	{
		Channels c = channelsOf(argb);
		c.a *= m.getAlpha();
		c.r *= m.getRed();
		c.g *= m.getGreen();
		c.b *= m.getBlue();
		return argbOf(c);
	}

	Channels mix(const Channels& a, const Channels& b, float t)
	{
		Channels c;
		c.a = a.a + (b.a - a.a) * t;
		c.r = a.r + (b.r - a.r) * t;
		c.g = a.g + (b.g - a.g) * t;
		c.b = a.b + (b.b - a.b) * t;
		return c;
	}

	float clamped(float v, float low, float high) { return v < low ? low : v > high ? high : v; }
}

bool Renderer::transformQuad(QuadInfo& q) const
{
	const RenderTransform& t = *m_transform;
	for (int i = 0; i < 4; ++i)
	{
		q.positions[i].x = q.positions[i].x * t.scale.x + t.offset.x;
		q.positions[i].y = q.positions[i].y * t.scale.y + t.offset.y;
	}

	const Color& m = t.modulate;
	if (m.getAlpha() != 1.f || m.getRed() != 1.f || m.getGreen() != 1.f || m.getBlue() != 1.f)
	{
		const bool oneColour = q.topLeftCol == q.topRightCol && q.topLeftCol == q.bottomLeftCol && q.topLeftCol == q.bottomRightCol;
		q.topLeftCol = modulated(q.topLeftCol, m);
		if (oneColour)
			q.topRightCol = q.bottomLeftCol = q.bottomRightCol = q.topLeftCol;
		else
		{
			q.topRightCol = modulated(q.topRightCol, m);
			q.bottomLeftCol = modulated(q.bottomLeftCol, m);
			q.bottomRightCol = modulated(q.bottomRightCol, m);
		}
	}

	// the clip: most quads lie inside it
	float l = q.positions[0].x, r = l, top = q.positions[0].y, bottom = top;
	for (int i = 1; i < 4; ++i)
	{
		if (q.positions[i].x < l) l = q.positions[i].x;
		if (q.positions[i].x > r) r = q.positions[i].x;
		if (q.positions[i].y < top) top = q.positions[i].y;
		if (q.positions[i].y > bottom) bottom = q.positions[i].y;
	}
	const Rect& clip = t.clip;
	if (l >= clip.m_left && r <= clip.m_right && top >= clip.m_top && bottom <= clip.m_bottom)
		return true;
	if (r <= clip.m_left || l >= clip.m_right || bottom <= clip.m_top || top >= clip.m_bottom)
		return false;

	// A quad with its sides on the axes is cut, its texture rectangle and
	// its colours in proportion. Any other (a line's) is kept whole.
	QuadInfo::vec2* p = q.positions;
	if (p[0].y != p[1].y || p[2].y != p[3].y || p[0].x != p[2].x || p[1].x != p[3].x)
		return true;
	const float x0 = p[0].x, x1 = p[1].x, y0 = p[0].y, y1 = p[2].y;
	const float w = x1 - x0, h = y1 - y0;
	if (w == 0.f || h == 0.f)
		return false;
	const float cx0 = clamped(x0, clip.m_left, clip.m_right), cx1 = clamped(x1, clip.m_left, clip.m_right);
	const float cy0 = clamped(y0, clip.m_top, clip.m_bottom), cy1 = clamped(y1, clip.m_top, clip.m_bottom);
	if (cx0 == cx1 || cy0 == cy1)
		return false;
	// the shares of the quad the cut sides lie at
	const float fx0 = (cx0 - x0) / w, fx1 = (cx1 - x0) / w, fy0 = (cy0 - y0) / h, fy1 = (cy1 - y0) / h;

	p[0].x = p[2].x = cx0;
	p[1].x = p[3].x = cx1;
	p[0].y = p[1].y = cy0;
	p[2].y = p[3].y = cy1;

	const Rect tex = q.texPosition;
	const float tw = tex.m_right - tex.m_left, th = tex.m_bottom - tex.m_top;
	q.texPosition = Rect(tex.m_left + tw * fx0, tex.m_top + th * fy0, tex.m_left + tw * fx1, tex.m_top + th * fy1);

	if (q.topLeftCol != q.topRightCol || q.topLeftCol != q.bottomLeftCol || q.topLeftCol != q.bottomRightCol)
	{
		const Channels tl = channelsOf(q.topLeftCol), tr = channelsOf(q.topRightCol);
		const Channels bl = channelsOf(q.bottomLeftCol), br = channelsOf(q.bottomRightCol);
		const Channels topAt0 = mix(tl, tr, fx0), topAt1 = mix(tl, tr, fx1);
		const Channels bottomAt0 = mix(bl, br, fx0), bottomAt1 = mix(bl, br, fx1);
		q.topLeftCol = argbOf(mix(topAt0, bottomAt0, fy0));
		q.topRightCol = argbOf(mix(topAt1, bottomAt1, fy0));
		q.bottomLeftCol = argbOf(mix(topAt0, bottomAt0, fy1));
		q.bottomRightCol = argbOf(mix(topAt1, bottomAt1, fy1));
	}
	return true;
}

void Renderer::emitQuad(const QuadInfo& quad, Texture* texture, bool additive)
{
	m_startsGlass = false;
	// if not queering, render directly (as in, right now!)
	if (!m_isQueueing)
	{
		// drawn outside the frame, where nothing keeps track of it
		m_damage.setFull();
		m_render_device.renderImmediate(quad, texture, additive);
		return;
	}

	if (DrawCache* cache = m_capture.cache)
	{
		// overwrites the cache in place, noting what differs: where the
		// quad was and where it is
		const std::size_t i = cache->count++;
		if (i < m_capture.oldCount)
		{
			DrawCache::Entry& e = cache->quads[i];
			if (e.texture != texture || e.additive != additive || !sameQuad(e.quad, quad))
			{
				m_capture.changed = true;
				unite(m_capture.damage, quadBounds(e.quad), m_capture.damaged);
				unite(m_capture.damage, quadBounds(quad), m_capture.damaged);
				e = DrawCache::Entry{ quad, texture, additive };
			}
			return;
		}
		m_capture.changed = true;
		unite(m_capture.damage, quadBounds(quad), m_capture.damaged);
		if (i < cache->quads.size())
			cache->quads[i] = DrawCache::Entry{ quad, texture, additive };
		else
			cache->quads.push_back(DrawCache::Entry{ quad, texture, additive });
		return;
	}

	// drawn outside any window's render(): an On_Draw handler, say
	m_frameChanged = true;
	addLoose(quad);
	pushQuad(quad, texture, additive);
}

void Renderer::pushQuad(const QuadInfo& quad, Texture* texture, bool additive)
{
	if (m_num_quads >= m_quads.size())
	{
		m_quads.resize(m_num_quads * 2);
	}

	m_quads[m_num_quads] = quad;

	// A frame has as many batches as it has texture and blend changes: one
	// per window or more on a busy screen, with no upper limit.
	if (m_num_batches >= m_batches.size())
		m_batches.resize(m_batches.size() * 2);

	BatchInfo* batches = &m_batches[0];

	const bool isFirstBatch = m_num_quads == 0;

	if (!m_glassWindow && quad.startsGlass)
		m_captureGlass = true;
	const bool sampleGlass = quad.sdfEdge < 0.f && (!m_glassWindow || m_sampleGlass);
	// A negative shift selects the denser filter for overlapping text.
	// Change the frame copy, leaving the window's cached quads untouched.
	if (sampleGlass && m_glassWindow && m_glassOverlap)
		m_quads[m_num_quads].sdfSoftness = -(std::max)(quad.sdfSoftness, 1e-6f);
	bool needNewBatch = isFirstBatch || m_needToAddCallback || m_captureGlass;

	if (!isFirstBatch) {
		needNewBatch |= ((m_num_quads - batches[m_num_batches - 1].startQuad + 1)*VERTEX_PER_QUAD >= VERTEXBUFFER_CAPACITY);
		needNewBatch |= batches[m_num_batches - 1].texture != texture;
		needNewBatch |= batches[m_num_batches - 1].sampleGlass != sampleGlass;
		needNewBatch |= batches[m_num_batches - 1].isAdditiveBlend != additive;
	}

	if (needNewBatch) {
		// finalize prev batch if one
		if (m_num_batches)
		{
			batches[m_num_batches - 1].numQuads = m_num_quads - batches[m_num_batches - 1].startQuad;

			if (!m_needToAddCallback)
			{
				m_callbackInfo.window = nullptr;
				m_callbackInfo.afterRenderCallback = nullptr;
			}
			m_needToAddCallback = false;
			batches[m_num_batches - 1].callbackInfo = m_callbackInfo;
		}

		// start new batch
		batches[m_num_batches].texture = texture;
		batches[m_num_batches].startQuad = m_num_quads;
		batches[m_num_batches].numQuads = 0;
		batches[m_num_batches].isAdditiveBlend = additive;
		if (m_captureGlass)
			batches[m_num_batches].glassRegion = Rect();
		batches[m_num_batches].captureGlass = m_captureGlass;
		batches[m_num_batches].sampleGlass = sampleGlass;
		m_captureGlass = false;

		++m_num_batches;
	}

	++m_num_quads;
	assert(m_num_batches);
	++batches[m_num_batches - 1].numQuads;
}

}
