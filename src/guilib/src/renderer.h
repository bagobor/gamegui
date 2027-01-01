#pragma once

#include "rect.h"
#include "colorRect.h"
#include "texture.h"
#include "texmanager.h"

#include "imageops.h"
#include "imagesetmanager.h"

#include <atomic>
#include <functional>

// Keeps a function out of line. For a rare path beside a hot one: inlined, its
// registers and its frame would be saved on every call of the hot function.
#if defined(_MSC_VER)
#	define GUI_NOINLINE __declspec(noinline)
#else
#	define GUI_NOINLINE __attribute__((noinline))
#endif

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
	// The first visible quad of a glass layer, before its shadow or outline.
	bool startsGlass = false;

	// A distance-field quad (text effects) reads the texture's alpha as the
	// distance to a glyph's outline: 0.5 on it, more inside. It covers the
	// distances above sdfEdge, blending over sdfSoftness either side, in its
	// colour. sdfEdge 0 marks an ordinary quad: colour times texture.
	// For glass, sdfEdge is the negative corner radius and sdfSoftness
	// the displacement in GUI units. texPosition gives the offset from
	// the nearest point on the inset rectangle. Bind the scene as the texture.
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

// What the render-only properties of a window and of the windows above it
// come to (WindowBase::setTranslate, setScale, setModulate): every quad
// queued while one is set is drawn at p * scale + offset, in its colours
// times modulate, and cut to clip. There is no rotation: a rectangle on the
// axes stays one.
struct RenderTransform
{
	vec2 scale = vec2(1.f, 1.f);	// final = p * scale + offset
	vec2 offset = vec2(0.f, 0.f);
	Color modulate = Color(1.f, 1.f, 1.f, 1.f);
	Rect clip;						// in final space
	// Names the transform in DrawCache::Key: a window's quads are kept
	// while it draws under the same id. 0: none.
	unsigned id = 0;

	vec2 map(const vec2& p) const { return vec2(p.x * scale.x + offset.x, p.y * scale.y + offset.y); }
	Rect map(const Rect& r) const
	{
		return Rect(r.m_left * scale.x + offset.x, r.m_top * scale.y + offset.y,
			r.m_right * scale.x + offset.x, r.m_bottom * scale.y + offset.y);
	}
	// the same drawing: id apart
	bool sameAs(const RenderTransform& t) const
	{
		return scale.x == t.scale.x && scale.y == t.scale.y && offset.x == t.offset.x && offset.y == t.offset.y
			&& modulate.getRed() == t.modulate.getRed() && modulate.getGreen() == t.modulate.getGreen()
			&& modulate.getBlue() == t.modulate.getBlue() && modulate.getAlpha() == t.modulate.getAlpha()
			&& clip == t.clip;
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
	// Capture this region of the colour target before drawing the surface.
	// Lens batches use that snapshot until the next capture.
	bool captureGlass = false;
	bool sampleGlass = false;
	Rect glassRegion;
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
	// where the quads are (empty with none): what a change of them damages
	Rect bounds = Rect(0.f, 0.f, 0.f, 0.f);
	// tells caches apart from frame to frame, even one made where a
	// destroyed one was
	const unsigned id = nextId();

	DrawCache() = default;
	DrawCache(const DrawCache&) = delete;
	DrawCache& operator=(const DrawCache&) = delete;

	static unsigned nextId() { static unsigned last = 0; return ++last; }

	// what the quads were made for: they are drawn again only while this is
	// all unchanged (see WindowBase::draw)
	struct Key
	{
		Rect dest, clip, bleed;
		int from = 0, to = 0;
		float weight = 0.f;
		float opacity = 1.f;
		unsigned generation = 0;
		// RenderTransform::id of the transform the quads were drawn under
		unsigned xform = 0;
		bool operator==(const Key& k) const
		{
			return dest == k.dest && clip == k.clip && bleed == k.bleed
				&& from == k.from && to == k.to && weight == k.weight
				&& opacity == k.opacity && generation == k.generation && xform == k.xform;
		}
	} key;

	// forgets the quads; keeps the memory for the next capture
	void clear() { count = 0; valid = false; bounds = Rect(0.f, 0.f, 0.f, 0.f); }
	// forgets the quads and gives the memory back
	void release() { std::vector<Entry>().swap(quads); clear(); }
	std::size_t bytes() const { return quads.capacity() * sizeof(Entry); }
};

// What may look different from the last frame the renderer handed the
// device: Renderer::doRender sets it on the device (RenderDevice::
// frameDamage) just before render(). A device may use it to draw less.
struct FrameDamage
{
	// The same while the frame's quads and batches stay the same, so a
	// device may keep what it made of them; 0 when not known.
	unsigned version = 0;
	// Anything anywhere may have changed; when false only what is inside
	// rects (GUI units, the viewport's space), and nothing with none.
	bool full = true;
	std::vector<Rect> rects;

	// past this many rects it counts as full
	static const std::size_t kMaxRects = 256;

	void add(const Rect& r)
	{
		if (full || r.getWidth() <= 0.f || r.getHeight() <= 0.f)
			return;
		if (rects.size() >= kMaxRects)
			setFull();
		else
			rects.push_back(r);
	}
	void setFull() { full = true; rects.clear(); }
	void reset() { full = false; rects.clear(); }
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
	float getGlassBlur() const { return m_glassBlur; }
	float getGlassReflection() const { return m_glassReflection; }
	point getGlassPointer() const { return m_glassPointer; }
	static constexpr float glassLightRadius = 168.f;

	// What changed since the last render(): set by the renderer just before
	// each render(). A device that uses it puts it back to "everything,
	// version unknown" once render() has used it, so a render() that comes
	// some other way draws everything.
	void setFrameDamage(const FrameDamage& damage) { m_frameDamage = damage; }
	const FrameDamage& frameDamage() const { return m_frameDamage; }

	// render() calls that drew last frame's vertices again instead of
	// filling and uploading them (a device that keeps them counts these)
	unsigned vertexReuses() const { return m_vertexReuses; }

	// OpenGL, Metal and software count source bytes, including initial
	// images. Vulkan reports submitted copies through uploadStats().
	struct TextureUpdateStats
	{
		uint64_t fullUpdates = 0;
		uint64_t fullBytes = 0;
		uint64_t regionUpdates = 0;
		uint64_t regionBytes = 0;
	};
	TextureUpdateStats textureUpdateStats() const
	{
		return { m_fullUpdates.count.load(std::memory_order_relaxed), m_fullUpdates.bytes.load(std::memory_order_relaxed),
			m_regionUpdates.count.load(std::memory_order_relaxed), m_regionUpdates.bytes.load(std::memory_order_relaxed) };
	}
	void recordTextureUpdate(bool region, size_t bytes)
	{
		auto& updates = region ? m_regionUpdates : m_fullUpdates;
		updates.count.fetch_add(1, std::memory_order_relaxed);
		updates.bytes.fetch_add(bytes, std::memory_order_relaxed);
	}

protected:
	// the frame version render() may use, and the damage put back
	unsigned takeFrameVersion()
	{
		const unsigned v = m_frameDamage.version;
		m_frameDamage = FrameDamage();
		return v;
	}

	float m_pixelScale = 1.f;
	FrameDamage m_frameDamage;
	unsigned m_vertexReuses = 0;

private:
	friend class Renderer;
	float m_glassBlur = 1.f;
	float m_glassReflection = 0.55f;
	point m_glassPointer = point(-glassLightRadius, -glassLightRadius);

	// The resource cache may create independent textures on different threads.
	struct UpdateCounter
	{
		std::atomic<uint64_t> count{ 0 };
		std::atomic<uint64_t> bytes{ 0 };

		UpdateCounter() = default;
		UpdateCounter(const UpdateCounter& other)
			: count(other.count.load(std::memory_order_relaxed))
			, bytes(other.bytes.load(std::memory_order_relaxed))
		{}
		UpdateCounter& operator=(const UpdateCounter& other)
		{
			count.store(other.count.load(std::memory_order_relaxed), std::memory_order_relaxed);
			bytes.store(other.bytes.load(std::memory_order_relaxed), std::memory_order_relaxed);
			return *this;
		}
	};
	UpdateCounter m_fullUpdates, m_regionUpdates;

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
	friend class WindowBase;
	void beginGlassWindow(const Rect& visible);
	void endGlassWindow() { m_glassWindow = m_captureGlass = m_sampleGlass = false; }
	void prepareGlass();
	Renderer& operator=(const Renderer&);
public:
	Renderer(RenderDevice& render_device, filesystem_ptr fs);
	virtual ~Renderer();

	void addCallback( AfterRenderCallbackFunc callback,WindowBase* window, const Rect& dest, const Rect& clip);

	/// Set before batching. Glass layers sample this top-left-origin scene
	/// texture across the viewport. Pass true to also draw it under the UI.
	/// With no texture, controls keep their translucent fills and effects.
	void setGlassBackdrop(const TexturePtr& scene, bool drawBackground = false);
	/// Multipliers for the skin's tint alpha, blur radius and edge shift.
	/// Use (1, 1, 1) to restore the imageset values.
	void setGlassSettings(float tint, float blur, float refraction);
	/// Strength of the mirrored scene along glass edges, from 0 to 1.
	void setGlassReflection(float strength);
	/// System calls this once per draw in GUI coordinates. The moving
	/// light changes pixels without changing the cached glass geometry.
	bool updateGlassPointer(point position);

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
	/// Every quad drawn from now on has its alpha multiplied by this: how
	/// a disabled window is drawn fainter. 1 draws as usual.
	void	setAlphaScale(float scale) { m_alphaScale = scale < 0.f ? 0.f : scale > 1.f ? 1.f : scale; }
	float	getAlphaScale() const { return m_alphaScale; }
	// widens clipper, the clip of an image drawn at dest_rect, by the
	// image's bleed where the clip does not cut into the image itself
	Rect	applyBleed(const Rect& bleed, const Rect& dest_rect, Rect clipper) const;
	const Rect& getBleedClip() const { return m_bleedClip; }

	// The transform every quad queued from here on is drawn under; null for
	// none. The renderer keeps the pointer: WindowBase::draw sets one for a
	// window with render-only properties and what is in it, and puts the
	// outer one back on its way out. Quads drawn at once (immediateDraw)
	// and quads replayed from a cache are not transformed.
	void	setRenderTransform(const RenderTransform* t) { m_transform = t; }
	const RenderTransform* getRenderTransform() const { return m_transform; }
	// an id no transform has had
	unsigned nextTransformId() { return ++m_lastTransformId; }

	void	immediateDraw(const Image& img, const Rect& dest_rect, float z, const Rect& clip_rect, const ColorRect& colors);
	// A rectangle of one colour, drawn at once as immediateDraw draws,
	// clipped to the viewport: a white texel, made the first time, tinted.
	// An empty one draws nothing.
	void	immediateFill(const Rect& dest, const Color& color);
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
		// where the quads that differ from the last capture were and are
		Rect damage = Rect(0.f, 0.f, 0.f, 0.f);
		bool damaged = false;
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

	// Where the frames batched since the last doRender() differ from the
	// frame that doRender() handed the device: the old and new places of
	// the windows whose quads changed, came, went or moved in the drawing
	// order, and of every quad drawn outside a window's render(). Full on
	// the first frame and after a texture, the viewport or an after-render
	// callback. doRender() gives it to the device and starts it again.
	const FrameDamage& pendingDamage() const { return m_damage; }
	// what doRender() last handed the device
	const FrameDamage& lastDamage() const { return m_lastDamage; }

	// The frame's batches so far (after doRender(), the ones it drew): the
	// first batchCount() of batches(). A new batch starts where the texture
	// or the blend changes, after an after-render callback, and when one
	// would outgrow the vertex buffer.
	const Batches& batches() const { return m_batches; }
	std::size_t batchCount() const { return m_num_batches; }
	std::size_t quadCount() const { return m_num_quads; }

	// Destroying a texture, updating any of its pixels or calling
	// invalidateDrawCaches() forces windows to rebuild older draw caches.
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
	/// Use full replacements to compare upload costs on the host's driver.
	void setPartialTextureUpdates(bool enabled) { m_partialTextureUpdates = enabled; }
	/// Full image data and the changed rectangle, as in Texture::updateRegion.
	void updateTextureRegion(const TexturePtr& texture, const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format,
		unsigned int x, unsigned int y, unsigned int regionWidth, unsigned int regionHeight);

	/// emoji: the colour font for emoji: a file, "system" for the system's
	/// emoji font, or nothing.
	/// style: FontStyle flags, the bold and slant the font makes itself
	/// fallback: fonts for the characters the font lacks: files and
	/// "system", separated by commas
	FontPtr	createFont(const std::string& name, const std::string& fontname, unsigned int size, const std::string& emoji = std::string(), unsigned int style = 0, const std::string& fallback = std::string());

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
	RenderDevice& renderDevice() { return m_render_device; }
	const RenderDevice& renderDevice() const { return m_render_device; }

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
	// Moves, tints and cuts a quad as the transform that is set says. False
	// when nothing of it is left inside the transform's clip.
	bool transformQuad(QuadInfo& q) const;
	// addQuad under a transform, as a call of its own: addQuad keeps the
	// frame it has without one
	void emitTransformedQuad(QuadInfo& q, Texture* texture, bool additive);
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
	TexturePtr m_glassBackdrop, m_frameBackdrop;
	float m_glassTint = 1.f;
	float m_glassRefraction = 1.f;
	bool m_drawBackground = false;
	bool m_glassWindow = false;
	bool m_glassOverlap = false;
	bool m_startsGlass = false;
	bool m_captureGlass = false;
	bool m_sampleGlass = false;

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
	float m_alphaScale = 1.f;
	float m_sdfEdge = 0.f;
	float m_sdfSoftness = 0.f;
	Rect m_bleedClip = Rect(-1.0e9f, -1.0e9f, 1.0e9f, 1.0e9f);
	const RenderTransform* m_transform = nullptr;
	unsigned m_lastTransformId = 0;

	bool m_isQueueing;
	bool m_partialTextureUpdates = true;
	//bool m_autoScale;

	const float	GuiZInitialValue;
	const float	GuiZElementStep;
	const float	GuiZLayerStep;
	float	m_current_z;

	// the capture that is on: see beginCapture
	Capture m_capture;
	// what frameChanged() reports, gathered while batching: the caches the
	// frame appended, in order, against those of the frame before
	// the caches the last frame drew, in order, and where their quads were
	struct FrameCache
	{
		unsigned id;
		Rect bounds;
	};
	std::vector<FrameCache> m_frameCaches;
	void	addLoose(const QuadInfo& quad);
	void	endLooseRun();
	FrameDamage m_damage;
	FrameDamage m_lastDamage;
	unsigned m_frameVersion = 1;
	// where quads were drawn outside any cache, this frame and the last
	std::vector<Rect> m_looseRects, m_lastLooseRects;
	Rect m_looseRun = Rect(0.f, 0.f, 0.f, 0.f);
	bool m_inLooseRun = false;
	std::size_t m_frameCacheIndex = 0;
	bool m_frameChanged = true;
	bool m_frameHasCallback = false;
	unsigned m_frameGeneration = 0;
	Size m_frameViewport;

	filesystem_ptr m_filesystem;
	RenderDevice& m_render_device;

	bool m_needToAddCallback = false;
	RenderCallbackInfo m_callbackInfo;

	// immediateFill's white texel, and the image that draws it
	std::unique_ptr<Imageset> m_fillImages;
	const Image* m_fillImage = nullptr;
};

}
