#pragma once

#include "rect.h"
#include "colorRect.h"
#include "texture.h"
#include "texmanager.h"

#include "imageops.h"
#include "imagesetmanager.h"

#include <functional>

namespace gui
{
class WindowBase;
typedef std::function <void (WindowBase* wnd, const Rect& dest, const Rect& clip)> AfterRenderCallbackFunc;

struct filesystem;
typedef std::shared_ptr<filesystem> filesystem_ptr;

struct log;

struct RenderImageInfo;

class Font;
typedef std::shared_ptr<Font> FontPtr;

enum OrientationFlags
{
	FlipHorizontal		= 1,	//!< Horizontal flip the image
	FlipVertical		= 2,	//!< Vertical flip the image
	RotateRightAngle	= 4		//!< Rotate the image anticlockwise 90 degree
};

class Image;


struct QuadInfo
{
	struct vec2 { float x, y; };

	// order: 0 ---> 1
	//		  2 ---> 3
	vec2				positions[4];

	float				z;
	Rect				texPosition;
	unsigned long		topLeftCol;
	unsigned long		topRightCol;
	unsigned long		bottomLeftCol;
	unsigned long		bottomRightCol;
	bool				isAdditiveBlend;

	// A distance-field quad (text effects) reads the texture's alpha as the
	// distance to a glyph's outline: 0.5 on it, more inside. It covers the
	// distances above sdfEdge, blending over sdfSoftness either side, in its
	// colour. sdfEdge 0 marks an ordinary quad: colour times texture.
	float				sdfEdge;
	float				sdfSoftness;

	//todo: remove from quad structure
	//Texture*	texture;

	__inline bool operator<(const QuadInfo& other) const
	{
		// this is intentionally reversed.
		return z > other.z;
	}
};

struct RenderCallbackInfo
{
	AfterRenderCallbackFunc afterRenderCallback;
	WindowBase* window;
	Rect dest;
	Rect clip;
};

struct BatchInfo
{
	Texture* texture;
	std::size_t startQuad;
	std::size_t numQuads;
	//QuadInfo* quads;
	bool isAdditiveBlend;

	RenderCallbackInfo callbackInfo;
};

// The quads one window's render() made, kept so that the next frame can draw
// them again without calling render(): see WindowBase::draw. Each keeps the
// texture and blend it was drawn with, so the batches it makes match a fresh
// render() exactly.
struct DrawCache
{
	struct Entry
	{
		QuadInfo quad;
		Texture* texture;
		bool additive;
	};
	std::vector<Entry> quads;
	std::size_t count = 0;
	// set by the window once it has captured, cleared when it may be stale
	bool valid = false;

	// what the quads were made for: they are drawn again only while this is
	// all unchanged (see WindowBase::draw)
	struct Key
	{
		Rect dest, clip, bleed;
		int from = 0, to = 0;
		float weight = 0.f;
		unsigned generation = 0;
		bool operator==(const Key& k) const
		{
			return dest == k.dest && clip == k.clip && bleed == k.bleed
				&& from == k.from && to == k.to && weight == k.weight
				&& generation == k.generation;
		}
	} key;

	// forgets the quads; keeps the memory for the next capture
	void clear() { count = 0; valid = false; }
	// forgets the quads and gives the memory back
	void release() { std::vector<Entry>().swap(quads); count = 0; valid = false; }
	std::size_t bytes() const { return quads.capacity() * sizeof(Entry); }
};

typedef std::vector<QuadInfo> Quads;
typedef std::vector<BatchInfo> Batches;
typedef std::shared_ptr<Texture> TexturePtr;

struct RenderDevice {
	struct ViewPort {
		unsigned x, y, w, h;
	};

	struct RenderCommand {
		TexturePtr texture;
	};

	virtual ~RenderDevice() {}

	virtual TexturePtr createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) = 0;
	virtual TexturePtr createTexture(const std::string& filename) = 0;

	virtual void renderImmediate(const QuadInfo& q, Texture* texture, bool isAdditive = false) = 0;
	virtual void render(const Batches& batches, const Quads& quads, size_t num_batches, Size scale = Size(1.0f, 1.0f)) = 0;

	// device pixels per GUI unit: quads are aligned to this grid
	void setPixelScale(float scale) { m_pixelScale = scale > 0.f ? scale : 1.f; }
	float getPixelScale() const { return m_pixelScale; }
protected:
	float m_pixelScale = 1.f;
public:

	const ViewPort& getViewport() const { return viewport; }
	virtual void setViewport(const ViewPort& vp) { viewport = vp; }

protected:
	ViewPort viewport;
};

typedef std::shared_ptr<RenderDevice> RenderDevicePtr;

//TODO: rename to Canvas
class  Renderer
{
	friend TextureCache;
	Renderer& operator=(const Renderer&);
public:
	Renderer(RenderDevice& render_device, filesystem_ptr fs);
	virtual ~Renderer();

	void addCallback( AfterRenderCallbackFunc callback,WindowBase* window, const Rect& dest, const Rect& clip);

	void	drawLine(const Image& img, const vec2* p, size_t size, float z, const Rect& clip_rect, const Color& color, float width);
	
	void	draw(const Image& img, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors);
	void	draw(const Image& img, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors, ImageOps horz, ImageOps vert);
	// draws a distance field layer of an imageset image (SubImage::isField):
	// its shadow, glow and outline, then the shape in the layer's colour
	void	drawFieldLayer(const RenderImageInfo& info, const Size& img_size, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors);
	// Draws an image part way through a change to another: 'weight' is how
	// much of 'to' shows, 0 drawing 'from' alone and 1 'to' alone; either
	// may be null, which fades the other in or out. Distance field images
	// of one size blend layer by layer: matching layers take the colours,
	// effects and boxes in between, a layer only one of them has fades.
	// Other images cross-fade. See StateTransition.
	void	drawBlend(const Image* from, const Image* to, float weight, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors, ImageOps horz, ImageOps vert);
	// The size of an image part way through the same change: a missing
	// image counts as size 0, so what is laid out after it moves smoothly.
	static Size blendSize(const Image* from, const Image* to, float weight);
	// draws img, a distance field, as QuadInfo::sdfEdge describes
	void	drawDistanceField(const Image& img, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors, float edge, float softness);

	// How far an image with a bleed (a shadow or glow round its shape) may
	// draw past the rect it is given: WindowBase::draw sets this to the clip
	// of the window's parent before the window renders.
	void	setBleedClip(const Rect& clip) { m_bleedClip = clip; }
	// widens clipper, the clip of an image drawn at dest_rect, by the
	// image's bleed where the clip does not cut into the image itself
	Rect	applyBleed(const Rect& bleed, const Rect& dest_rect, Rect clipper) const;
	const Rect& getBleedClip() const { return m_bleedClip; }

	void	immediateDraw(const Image& img, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors);
	void	doRender();

	// Window draw caches (WindowBase::draw). While a capture is on, the
	// quads drawn go into 'cache' instead of the frame; endCapture() turns it
	// off again, back to the capture it interrupted, if any, and returns
	// whether the quads differ from what the cache held before. appendCached
	// adds a cache's quads to the frame, or to the capture that is on, as
	// drawing them afresh would.
	struct Capture
	{
		DrawCache* cache = nullptr;
		std::size_t oldCount = 0;
		bool changed = false;
	};
	Capture	beginCapture(DrawCache& cache);
	bool	endCapture(const Capture& previous);
	void	appendCached(const DrawCache& cache);

	// Whether the frame batched since beginBatching() may look different from
	// the one before it: false only when every quad came from a window cache
	// that did not change, in the same order as the last frame, no quad was
	// drawn outside a window's render() (On_Draw handlers, callbacks), and no
	// texture went away or changed meanwhile. See System::draw.
	bool	frameChanged() const;

	// Changes whenever a texture is destroyed or its pixels change through
	// updateTexture(), or invalidateDrawCaches() is called: the window
	// caches made before are drawn afresh.
	unsigned drawCacheGeneration() const { return Texture::generation(); }
	void	invalidateDrawCaches() { Texture::touchGeneration(); }

	virtual	void	clearRenderList();	
	
	virtual void	beginBatching();
	virtual void	endBatching();	
	
	virtual void	setQueueingEnabled(bool queueing)  { m_isQueueing = queueing; }
	bool			isQueueingEnabled(void) const { return m_isQueueing; }

	TexturePtr	createTexture(const std::string& filename);
	TexturePtr	createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format);
	TexturePtr	createTexture(unsigned int width, unsigned int height, Texture::PixelFormat format);

	// the file texture cache: reuse budget, default texture, statistics
	TextureCache& getTextureCache() { return m_texmanager; }
	TexturePtr	updateTexture(TexturePtr p, const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format);

	FontPtr	createFont(const std::string& name, const std::string& fontname, unsigned int size);	

	const Size&	getOriginalSize(void) const	{ return m_originalsize; }
	const Size	getSize(void);
	unsigned int getMaxTextureSize(void) const { return m_maxTextureSize; }
	unsigned int getHorzScreenDPI(void) const { return m_hdpi; }
	unsigned int getVertScreenDPI(void) const { return m_vdpi; }

	// Device pixels per GUI unit: 2 on a HiDPI display whose framebuffer is
	// twice the size of the window. Fonts rasterise their glyphs at this
	// scale, so set it before the fonts are loaded.
	float	getPixelScale(void) const { return m_pixelScale; }
	void	setPixelScale(float scale)
	{
		const float s = scale > 0.f ? scale : 1.f;
		if (s != m_pixelScale)
			invalidateDrawCaches();
		m_pixelScale = s;
		m_render_device.setPixelScale(m_pixelScale);
	}

	void	setOriginalSize(const Size& sz) { m_originalsize = sz; }

	void	resetZValue()				{m_current_z = GuiZInitialValue;}
	void	advanceZValue()				{m_current_z -= GuiZElementStep;}
	float	getCurrentZ() const			{return m_current_z;}
	float	getZLayer(unsigned int layer) const {return m_current_z - ((float)layer * GuiZLayerStep);}

	//bool isAutoScale() const { return m_autoScale; }
	Size getViewportSize() const;
	
	void cleanup(bool complete);

	filesystem_ptr filesystem() {return m_filesystem;}
	RenderDevice& renderDeivce() { return m_render_device; }
	const RenderDevice& renderDeivce() const { return m_render_device; }

protected:
	inline void addQuad(const Rect& r, const Rect& tr, float z, const RenderImageInfo& img, const ColorRect& colours) {
		vec2 p[4];
		p[0].x	= p[2].x = r.m_left;
		p[0].y	= p[1].y = r.m_top;
		p[1].x	= p[3].x = r.m_right;
		p[2].y	= p[3].y = r.m_bottom;

		addQuad(p[0], p[1], p[2], p[3], tr, z, img, colours);
	}

	void addQuad(const vec2& p0, const vec2& p1, const vec2& p2, const vec2& p3, const Rect& tex_rect, float z, const RenderImageInfo& img, const ColorRect& colours);
	// where every quad goes: drawn now when not queueing, into the capture
	// that is on, or batched into the frame
	void emitQuad(const QuadInfo& q, Texture* texture, bool additive);
	// adds a quad to the frame's batches
	void pushQuad(const QuadInfo& q, Texture* texture, bool additive);
	void renderQuadDirect(const QuadInfo& q, Texture* texture, bool isAdditive = false) {
		m_render_device.renderImmediate(q, texture, isAdditive);
	}

	void fillQuad(QuadInfo& quad, const Rect& rc, const Rect& uv, float z, const RenderImageInfo& img, const ColorRect& colors);
	void sortQuads();
	
	TexturePtr createTextureInstance(const std::string& filename);

protected:
	TextureCache m_texmanager; 

	Quads m_quads;
	Batches m_batches;

	size_t m_num_quads;
	size_t m_num_batches;
	
	Size m_originalsize;
	unsigned int m_hdpi;
	unsigned int m_vdpi;
	unsigned int m_maxTextureSize;
	float m_pixelScale;
	// what the next quads are: see drawDistanceField
	float m_sdfEdge = 0.f;
	float m_sdfSoftness = 0.f;
	Rect m_bleedClip = Rect(-1.0e9f, -1.0e9f, 1.0e9f, 1.0e9f);

	bool m_isQueueing;
	//bool m_autoScale;

	const float	GuiZInitialValue;
	const float	GuiZElementStep;
	const float	GuiZLayerStep;
	float	m_current_z;

	// the capture that is on: see beginCapture
	Capture m_capture;
	// what frameChanged() reports, gathered while batching: the caches the
	// frame appended, in order, against those of the frame before
	std::vector<const DrawCache*> m_frameCaches;
	std::size_t m_frameCacheIndex = 0;
	bool m_frameChanged = true;
	unsigned m_frameGeneration = 0;
	Size m_frameViewport;

	filesystem_ptr m_filesystem;
	RenderDevice& m_render_device;

	bool m_needToAddCallback = false;
	RenderCallbackInfo m_callbackInfo;
};

}