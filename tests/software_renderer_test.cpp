// Unit tests for the software render device (src/guiplatform/renderer_software.h).
// Plain executable: prints each failed check and exits 1 if any failed.

#include <guiplatform/renderer_software.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

#ifdef GAMEGUI_TEST_WORKER_FAILURE
#include <cerrno>
#include <pthread.h>

namespace
{
	struct WorkerCalls
	{
		int attempts = 0;
		int joined = 0;
	};

	// The linker redirects pthread calls in this test executable. Only the
	// thread drawing the test frames simulates a failed worker startup.
	thread_local WorkerCalls* observed = nullptr;
}

extern "C"
{
	using StartRoutine = void* (*)(void*);
	int __real_pthread_create(pthread_t*, const pthread_attr_t*, StartRoutine, void*);
	int __real_pthread_join(pthread_t, void**);
	decltype(__real_pthread_create) __wrap_pthread_create;
	decltype(__real_pthread_join) __wrap_pthread_join;

	int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attr, StartRoutine start, void* arg)
	{
		if (observed && ++observed->attempts == 2)
			return EAGAIN;
		return __real_pthread_create(thread, attr, start, arg);
	}

	int __wrap_pthread_join(pthread_t thread, void** result)
	{
		const int status = __real_pthread_join(thread, result);
		if (observed && status == 0)
			++observed->joined;
		return status;
	}
}
#endif

namespace
{
	int g_failures = 0;

#define CHECK(cond) \
	do { if (!(cond)) { ++g_failures; std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

	using gui::software_platform::RenderDeviceSoftware;

	// A small RGBA canvas whose GUI units are its pixels.
	struct Canvas
	{
		unsigned int w, h;
		std::vector<uint8_t> pixels;
		RenderDeviceSoftware::Target target;

		Canvas(unsigned int width, unsigned int height, size_t padding = 0,
			RenderDeviceSoftware::PixelOrder order = RenderDeviceSoftware::RGBA)
			: w(width), h(height)
		{
			const size_t stride = (size_t)w * 4 + padding;
			pixels.assign(stride * h, 0xEE);	// padding must stay untouched
			target.pixels = pixels.data();
			target.width = w;
			target.height = h;
			target.stride = stride;
			target.order = order;
			RenderDeviceSoftware::clear(target, 0, 0, 0, 255);
		}

		const uint8_t* at(unsigned int x, unsigned int y) const
		{
			return pixels.data() + y * target.stride + x * 4;
		}
	};

	gui::QuadInfo quad(float l, float t, float r, float b, unsigned long argb)
	{
		gui::QuadInfo q = {};
		q.positions[0] = { l, t };
		q.positions[1] = { r, t };
		q.positions[2] = { l, b };
		q.positions[3] = { r, b };
		q.texPosition = gui::Rect(0.f, 0.f, 1.f, 1.f);
		q.topLeftCol = q.topRightCol = q.bottomLeftCol = q.bottomRightCol = argb;
		return q;
	}

	// Draws quads through render(), the path gui::System takes.
	void draw(RenderDeviceSoftware& device, Canvas& canvas, const gui::Quads& quads,
		gui::Texture* texture, bool additive = false)
	{
		gui::RenderDevice::ViewPort vp = { 0, 0, canvas.w, canvas.h };
		device.setViewport(vp);
		gui::BatchInfo batch = {};
		batch.texture = texture;
		batch.startQuad = 0;
		batch.numQuads = quads.size();
		batch.isAdditiveBlend = additive;
		device.beginFrame(canvas.target);
		device.render(gui::Batches(1, batch), quads, 1, gui::Size(1.f, 1.f));
		device.endFrame();
	}

	gui::TexturePtr whiteTexture(RenderDeviceSoftware& device)
	{
		const uint8_t white[4] = { 255, 255, 255, 255 };
		return device.createTexture(white, sizeof(white), 1, 1, gui::Texture::PF_RGBA8888);
	}

	void testOpaqueQuadCoversItsPixels()
	{
		std::printf("opaque quad covers exactly its pixels\n");
		RenderDeviceSoftware device(nullptr);
		auto white = whiteTexture(device);
		Canvas c(6, 6);
		draw(device, c, { quad(1, 2, 4, 5, 0xFFFF0000) }, white.get());

		for (unsigned y = 0; y < c.h; ++y)
			for (unsigned x = 0; x < c.w; ++x) {
				const bool inside = x >= 1 && x < 4 && y >= 2 && y < 5;
				const uint8_t* p = c.at(x, y);
				CHECK(p[0] == (inside ? 255 : 0));
				CHECK(p[1] == 0 && p[2] == 0 && p[3] == 255);
			}
	}

	void testAlphaAndAdditiveBlending()
	{
		std::printf("alpha and additive blending\n");
		RenderDeviceSoftware device(nullptr);
		auto white = whiteTexture(device);

		// src * a + dst * (1 - a): 255 at alpha 128/255 over black.
		Canvas c(2, 2);
		draw(device, c, { quad(0, 0, 2, 2, 0x80FFFFFF) }, white.get());
		CHECK(c.at(0, 0)[0] == 128);
		CHECK(c.at(1, 1)[2] == 128);

		// src * a + dst: 100 + 50.
		Canvas d(2, 2);
		RenderDeviceSoftware::clear(d.target, 100, 100, 100, 255);
		draw(device, d, { quad(0, 0, 2, 2, 0xFF323232) }, white.get(), true);
		CHECK(d.at(0, 0)[0] == 150);
		CHECK(d.at(1, 0)[1] == 150);

		// Additive saturates.
		draw(device, d, { quad(0, 0, 2, 2, 0xFFFFFFFF) }, white.get(), true);
		CHECK(d.at(0, 1)[0] == 255);
	}

	void testSharedEdgesBlendOnce()
	{
		std::printf("shared edges are drawn once\n");
		RenderDeviceSoftware device(nullptr);
		auto white = whiteTexture(device);

		// Two half-transparent quads side by side: the edge between them lies
		// on pixel boundaries.
		Canvas c(8, 4);
		draw(device, c, { quad(0, 0, 4, 4, 0x80FFFFFF), quad(4, 0, 8, 4, 0x80FFFFFF) }, white.get());
		for (unsigned y = 0; y < c.h; ++y)
			for (unsigned x = 0; x < c.w; ++x)
				CHECK(c.at(x, y)[0] == 128);

		// A square's two triangles share the diagonal from (0,8) to (8,0),
		// which runs through the pixel centres with x + y = 8: the fill rule
		// gives each of them to one triangle only.
		Canvas d(8, 8);
		draw(device, d, { quad(0, 0, 8, 8, 0x80FFFFFF) }, white.get());
		for (unsigned y = 0; y < d.h; ++y)
			for (unsigned x = 0; x < d.w; ++x)
				CHECK(d.at(x, y)[0] == 128);

		// A diamond: every edge is diagonal; no pixel is blended twice and
		// its 32 units of area cover 32 pixel centres.
		Canvas e(8, 8);
		gui::QuadInfo diamond = quad(0, 0, 0, 0, 0x80FFFFFF);
		diamond.positions[0] = { 4, 0 };
		diamond.positions[1] = { 8, 4 };
		diamond.positions[2] = { 0, 4 };
		diamond.positions[3] = { 4, 8 };
		draw(device, e, { diamond }, white.get());
		int covered = 0;
		for (unsigned y = 0; y < e.h; ++y)
			for (unsigned x = 0; x < e.w; ++x) {
				const uint8_t v = e.at(x, y)[0];
				CHECK(v == 0 || v == 128);
				covered += v == 128;
			}
		CHECK(covered == 32);
	}

	void testNearestSampling()
	{
		std::printf("textures are sampled nearest-neighbour\n");
		RenderDeviceSoftware device(nullptr);
		const uint8_t texels[8] = { 255, 0, 0, 255,   0, 255, 0, 255 };
		auto tex = device.createTexture(texels, sizeof(texels), 2, 1, gui::Texture::PF_RGBA8888);
		CHECK(tex && tex->getWidth() == 2.f);

		Canvas c(4, 1);
		draw(device, c, { quad(0, 0, 4, 1, 0xFFFFFFFF) }, tex.get());
		CHECK(c.at(0, 0)[0] == 255 && c.at(1, 0)[0] == 255);
		CHECK(c.at(2, 0)[1] == 255 && c.at(3, 0)[1] == 255);
		CHECK(c.at(1, 0)[1] == 0 && c.at(2, 0)[0] == 0);

		// Vertex colour modulates the texel.
		Canvas d(4, 1);
		draw(device, d, { quad(0, 0, 4, 1, 0xFF808080) }, tex.get());
		CHECK(d.at(0, 0)[0] == 128 && d.at(3, 0)[1] == 128);
	}

	void testDistanceFieldQuads()
	{
		std::printf("distance field quads draw a sharp edge\n");
		RenderDeviceSoftware device(nullptr);
		// A field rising by 64 a texel: the outline (128) lies midway between
		// the centres of the second and third texels.
		const uint8_t texels[16] = { 255, 255, 255, 32,   255, 255, 255, 96,   255, 255, 255, 160,   255, 255, 255, 224 };
		auto tex = device.createTexture(texels, sizeof(texels), 4, 1, gui::Texture::PF_RGBA8888);

		// Four pixels a texel: the outline is at x = 8, and the field changes
		// by 16 a pixel. Half a pixel of softness either side of the edge.
		gui::QuadInfo q = quad(0, 0, 16, 1, 0xFFFF0000);
		q.sdfEdge = 128.f / 255.f;
		q.sdfSoftness = 8.f / 255.f;
		Canvas c(16, 1);
		draw(device, c, { q }, tex.get());
		for (unsigned x = 0; x < 7; ++x)
			CHECK(c.at(x, 0)[0] == 0);
		CHECK(c.at(7, 0)[0] <= 2 && c.at(8, 0)[0] >= 253);
		for (unsigned x = 9; x < c.w; ++x)
			CHECK(c.at(x, 0)[0] == 255 && c.at(x, 0)[1] == 0);

		// A lower edge value covers what lies within a distance of the
		// shape, as an outline does: 96 is half a texel out, at x = 6.
		q.sdfEdge = 96.f / 255.f;
		Canvas d(16, 1);
		draw(device, d, { q }, tex.get());
		for (unsigned x = 0; x < 5; ++x)
			CHECK(d.at(x, 0)[0] == 0);
		CHECK(d.at(5, 0)[0] <= 2 && d.at(6, 0)[0] >= 253);
		for (unsigned x = 7; x < d.w; ++x)
			CHECK(d.at(x, 0)[0] == 255);

		// A wide softness fades instead: half covered on the edge itself.
		q.sdfEdge = 128.f / 255.f;
		q.sdfSoftness = 32.f / 255.f;
		Canvas e(16, 1);
		draw(device, e, { q }, tex.get());
		CHECK(e.at(5, 0)[0] == 0 && e.at(10, 0)[0] == 255);
		CHECK(e.at(7, 0)[0] > 60 && e.at(7, 0)[0] < 128);
		CHECK(e.at(8, 0)[0] > 128 && e.at(8, 0)[0] < 195);
		CHECK(e.at(7, 0)[0] + e.at(8, 0)[0] >= 254 && e.at(7, 0)[0] + e.at(8, 0)[0] <= 256);

		// With no edge the same quad is an ordinary one: the texels' alpha.
		q.sdfEdge = q.sdfSoftness = 0.f;
		Canvas f(16, 1);
		draw(device, f, { q }, tex.get());
		CHECK(f.at(1, 0)[0] == 32 && f.at(5, 0)[0] == 96 && f.at(9, 0)[0] == 160 && f.at(14, 0)[0] == 224);
	}

	// Quads with a field past the edge everywhere under them draw a flat
	// colour without sampling the field (the device's solid fast path).
	// They must give the same bytes as the same quads drawn untextured.
	void testSaturatedFieldsMatchPlainQuads()
	{
		std::printf("saturated distance field quads match plain quads\n");
		uint32_t seed = 777;
		const auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };

		// Slanted quads, large and small, opaque, translucent and clear,
		// over a random background; the second batch adds.
		gui::Quads quads;
		for (int i = 0; i < 300; ++i) {
			const float x = (float)(next() % 200) - 20.f, y = (float)(next() % 150) - 20.f;
			const float w = (float)(next() % 120) + 0.5f, h = (float)(next() % 100) + 0.25f;
			const uint32_t alpha = i % 5 == 0 ? 0xFF : (i % 7 == 0 ? 0 : next() & 0xFF);
			gui::QuadInfo q = quad(x, y, x + w, y + h, (alpha << 24) | (next() & 0xFFFFFF));
			q.positions[3].x += (float)(next() % 16) / 3.f;
			quads.push_back(q);
		}
		std::vector<uint8_t> background(200 * 150 * 4);
		for (uint8_t& b : background)
			b = (uint8_t)next();

		// Alpha 0 on the left quarter, then full: UVs over the right half
		// keep a texel's distance from the empty texels, so their quads are
		// saturated; UVs over all of it are not, and must take the field.
		uint8_t texels[8 * 2 * 4];
		for (int i = 0; i < 16; ++i) {
			texels[i * 4 + 0] = texels[i * 4 + 1] = texels[i * 4 + 2] = 255;
			texels[i * 4 + 3] = (i % 8) < 2 ? 0 : 255;
		}

		enum Kind { Plain, Field, HalfField };
		const auto render = [&](Kind kind, unsigned threads, bool solid = true) {
			RenderDeviceSoftware device(nullptr);
			device.setThreadCount(threads);
			device.setSolidFills(solid);
			auto white = whiteTexture(device);
			auto field = device.createTexture(texels, sizeof(texels), 8, 2, gui::Texture::PF_RGBA8888);
			gui::Quads drawn = quads;
			for (gui::QuadInfo& q : drawn)
				if (kind != Plain) {
					q.sdfEdge = 128.f / 255.f;
					q.sdfSoftness = 8.f / 255.f;
					if (kind == Field)
						q.texPosition = gui::Rect(0.75f, 0.f, 1.f, 1.f);
				}
			Canvas c(200, 150);
			c.pixels = background;
			c.target.pixels = c.pixels.data();
			gui::RenderDevice::ViewPort vp = { 0, 0, c.w, c.h };
			device.setViewport(vp);
			gui::Batches batches(2);
			batches[0].texture = kind == Plain ? white.get() : field.get();
			batches[0].numQuads = 200;
			batches[1] = batches[0];
			batches[1].startQuad = 200;
			batches[1].numQuads = 100;
			batches[1].isAdditiveBlend = true;
			device.beginFrame(c.target);
			device.render(batches, drawn, 2, gui::Size(1.f, 1.f));
			device.endFrame();
			return c.pixels;
		};

		const std::vector<uint8_t> plain = render(Plain, 1);
		CHECK(plain != background);
		CHECK(render(Field, 1) == plain);
		CHECK(render(Field, 8) == plain);
		CHECK(render(Field, 1, false) == plain);
		// Fields that reach their edge keep their soft border.
		CHECK(render(HalfField, 1) != plain);
		CHECK(render(HalfField, 1) == render(HalfField, 8));
	}

	// Quads that sample one block of identical texels draw a flat colour
	// without sampling (the device's solid fast path); rows whose samples
	// could round into a neighbouring block are sampled per pixel. Either
	// way the bytes must be those of the per-pixel path.
	void testUniformTexelsMatchPerPixel()
	{
		std::printf("uniform texel quads match the per-pixel path\n");
		uint32_t seed = 4242;
		const auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };

		// 4x4 blocks of 4x4 texels: opaque, translucent and clear.
		uint8_t texels[16 * 16 * 4];
		uint8_t blocks[16][4];
		for (int i = 0; i < 16; ++i) {
			blocks[i][0] = (uint8_t)next(); blocks[i][1] = (uint8_t)next(); blocks[i][2] = (uint8_t)next();
			blocks[i][3] = i % 3 == 0 ? 255 : (i % 5 == 0 ? 0 : (uint8_t)next());
		}
		for (int y = 0; y < 16; ++y)
			for (int x = 0; x < 16; ++x)
				for (int ch = 0; ch < 4; ++ch)
					texels[(y * 16 + x) * 4 + ch] = blocks[(y / 4) * 4 + x / 4][ch];

		// UVs on block edges (and past the texture, which clamps), corners
		// on pixel centres, a subpixel either side of them, or anywhere.
		gui::Quads quads;
		const float offsets[4] = { 0.5f, 0.5f + 1.f / 256.f, 0.5f - 1.f / 256.f, 0.f };
		for (int i = 0; i < 400; ++i) {
			const auto pos = [&](unsigned range) {
				const unsigned o = next() % 5;
				return (float)(next() % range) + (o < 4 ? offsets[o] : (float)(next() % 256) / 256.f);
			};
			const float x = pos(200) - 20.f, y = pos(150) - 20.f;
			const float w = (float)(next() % 140) + pos(2), h = (float)(next() % 110) + pos(2);
			const uint32_t alpha = i % 3 == 0 ? 0xFF : next() & 0xFF;
			gui::QuadInfo q = quad(x, y, x + w, y + h, (alpha << 24) | (next() & 0xFFFFFF));
			const float u0 = (float)(next() % 5) / 4.f, v0 = (float)(next() % 5) / 4.f;
			const float du = i % 4 == 0 ? (float)(next() % 3) / 4.f : 0.25f;
			const float dv = i % 4 == 1 ? (float)(next() % 3) / 4.f : 0.25f;
			q.texPosition = gui::Rect(u0, v0, u0 + du, v0 + dv);
			if (i % 7 == 0)
				q.positions[3].x += (float)(next() % 16) / 3.f;	// not a rectangle
			quads.push_back(q);
		}
		std::vector<uint8_t> background(200 * 150 * 4);
		for (uint8_t& b : background)
			b = (uint8_t)next();

		const auto render = [&](bool solid, unsigned threads) {
			RenderDeviceSoftware device(nullptr);
			device.setThreadCount(threads);
			device.setSolidFills(solid);
			CHECK(device.solidFills() == solid);
			auto tex = device.createTexture(texels, sizeof(texels), 16, 16, gui::Texture::PF_RGBA8888);
			Canvas c(200, 150);
			c.pixels = background;
			c.target.pixels = c.pixels.data();
			gui::RenderDevice::ViewPort vp = { 0, 0, c.w, c.h };
			device.setViewport(vp);
			gui::Batches batches(2);
			batches[0].texture = tex.get();
			batches[0].numQuads = 300;
			batches[1] = batches[0];
			batches[1].startQuad = 300;
			batches[1].numQuads = 100;
			batches[1].isAdditiveBlend = true;
			device.beginFrame(c.target);
			device.render(batches, quads, 2, gui::Size(1.f, 1.f));
			device.endFrame();
			return c.pixels;
		};

		const std::vector<uint8_t> perPixel = render(false, 1);
		CHECK(perPixel != background);
		CHECK(render(true, 1) == perPixel);
		CHECK(render(true, 8) == perPixel);
	}

	// Renders quads in batches over a background, with the device's
	// shortcuts on or off. Each batch is { texture, first quad, count,
	// additive }. Frames after the first start again from the background.
	struct TestBatch
	{
		int texture;
		size_t first, count;
		bool additive;
	};

	std::vector<uint8_t> renderBatches(const std::vector<std::vector<uint8_t>>& textures,
		const std::vector<unsigned>& sizes, const gui::Quads& quads, const std::vector<TestBatch>& list,
		const std::vector<uint8_t>& background, unsigned w, unsigned h, bool solid, unsigned threads,
		RenderDeviceSoftware::PixelOrder order = RenderDeviceSoftware::RGBA, int frames = 1)
	{
		RenderDeviceSoftware device(nullptr);
		device.setThreadCount(threads);
		device.setSolidFills(solid);
		std::vector<gui::TexturePtr> made;
		for (size_t i = 0; i < textures.size(); ++i)
			made.push_back(device.createTexture(textures[i].data(), textures[i].size(),
				sizes[i * 2], sizes[i * 2 + 1], gui::Texture::PF_RGBA8888));
		Canvas c(w, h);
		c.pixels = background;
		c.target.pixels = c.pixels.data();
		c.target.order = order;
		gui::RenderDevice::ViewPort vp = { 0, 0, c.w, c.h };
		device.setViewport(vp);
		gui::Batches batches(list.size());
		for (size_t b = 0; b < list.size(); ++b) {
			batches[b].texture = made[(size_t)list[b].texture].get();
			batches[b].startQuad = list[b].first;
			batches[b].numQuads = list[b].count;
			batches[b].isAdditiveBlend = list[b].additive;
		}
		for (int frame = 0; frame < frames; ++frame) {
			c.pixels = background;
			device.beginFrame(c.target);
			device.render(batches, quads, list.size(), gui::Size(1.f, 1.f));
			device.endFrame();
		}
		return c.pixels;
	}

	// Distance field quads are judged in tiles: tiles before the soft edge
	// are skipped and tiles past it filled. The bytes must be those of the
	// per-pixel path, for fields magnified and minified, flat and blended
	// colours, both blend modes and coordinates past the texture.
	void testFieldTilesMatchPerPixel()
	{
		std::printf("distance field tiles match the per-pixel path\n");
		uint32_t seed = 9090;
		const auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };

		// A 64x48 field: two discs, empty around them and full inside,
		// with a ramp of 24 a texel across the left one's edge and 3 a
		// texel across the right one's; below them, 8x8 blocks of flat
		// values around 128, so whole tiles sit just either side of an edge.
		const int fw = 64, fh = 48;
		std::vector<uint8_t> field((size_t)(fw * fh * 4), 255);
		for (int y = 0; y < fh; ++y)
			for (int x = 0; x < fw; ++x) {
				float a = (float)(112 + 2 * ((y - 32) / 8 * 8 + x / 8));
				if (y < 32) {
					const float cx = x < 32 ? 15.5f : 47.5f, dx = (float)x - cx, dy = (float)y - 15.5f;
					a = 128.f + (10.f - std::sqrt(dx * dx + dy * dy)) * (x < 32 ? 24.f : 3.f);
				}
				field[(size_t)(y * fw + x) * 4 + 3] = (uint8_t)(a < 0.f ? 0.f : (a > 255.f ? 255.f : a));
			}

		gui::Quads quads;
		for (int i = 0; i < 300; ++i) {
			const float x = (float)(next() % 220) - 20.f + (float)(next() % 256) / 256.f;
			const float y = (float)(next() % 170) - 20.f + (float)(next() % 256) / 256.f;
			const float w = (float)(next() % 160) + 1.f, h = (float)(next() % 120) + 1.f;
			const uint32_t alpha = i % 3 == 0 ? 0xFF : next() & 0xFF;
			gui::QuadInfo q = quad(x, y, x + w, y + h, (alpha << 24) | (next() & 0xFFFFFF));
			if (i % 4 == 1)
				q.bottomRightCol = (alpha << 24) | (next() & 0xFFFFFF);	// blended colours
			const float u0 = (float)(next() % 100) / 100.f - 0.1f, v0 = (float)(next() % 100) / 100.f - 0.1f;
			q.texPosition = gui::Rect(u0, v0, u0 + (float)(next() % 60 + 1) / 100.f, v0 + (float)(next() % 60 + 1) / 100.f);
			q.sdfEdge = (float)(i % 2 ? next() % 200 + 30 : next() % 40 + 108) / 255.f;
			q.sdfSoftness = i % 9 == 0 ? 0.f : (float)(next() % (i % 2 ? 40 : 8) + 1) / 255.f;
			if (i % 7 == 0)
				q.positions[3].x += (float)(next() % 16) / 3.f;	// not a rectangle
			quads.push_back(q);
		}
		const unsigned w = 240, h = 180;
		std::vector<uint8_t> background(w * h * 4);
		for (uint8_t& b : background)
			b = (uint8_t)next();

		const std::vector<TestBatch> list = { { 0, 0, 220, false }, { 0, 220, 80, true } };
		const auto render = [&](bool solid, unsigned threads) {
			return renderBatches({ field }, { (unsigned)fw, (unsigned)fh }, quads, list, background, w, h, solid, threads);
		};
		const std::vector<uint8_t> perPixel = render(false, 1);
		CHECK(perPixel != background);
		CHECK(render(true, 1) == perPixel);
		CHECK(render(true, 8) == perPixel);
	}

	// The per-pixel loops take four pixels at a time where the CPU has
	// vectors (NEON), with the scalar loop's arithmetic. The bytes must be
	// the scalar loop's for textures and fields, opaque, translucent and
	// additive colours, solid fills, cached glyph coverage (the third
	// frame replays it) and both byte orders.
	void testVectorLoopsMatchScalar()
	{
		std::printf("vector loops match the scalar loop\n");
		uint32_t seed = 4242;
		const auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };

		// A 16x12 texture of random texels, a quarter of them clear; a
		// 32x32 field of random values, magnified so that most pixels
		// sample between texels near an edge; a uniform 4x4 texture.
		std::vector<uint8_t> texture(16 * 12 * 4);
		for (size_t i = 0; i < texture.size(); ++i)
			texture[i] = (uint8_t)next();
		for (size_t i = 3; i < texture.size(); i += 16)
			texture[i] = 0;
		std::vector<uint8_t> field(32 * 32 * 4, 255);
		for (size_t i = 3; i < field.size(); i += 4)
			field[i] = (uint8_t)next();
		for (size_t i = 0; i < 32 * 4; i += 4)
			field[(16 * 32) * 4 + i + 3] = 255;	// a saturated row
		std::vector<uint8_t> uniform(4 * 4 * 4);
		for (size_t i = 0; i < uniform.size(); i += 4) {
			uniform[i] = 200; uniform[i + 1] = 90; uniform[i + 2] = 40; uniform[i + 3] = 170;
		}

		gui::Quads quads;
		// Enough blended pixels that a rounding step done differently
		// (an unfused multiply-add, a reciprocal for a division) shows.
		for (int i = 0; i < 1440; ++i) {
			const int source = i / 40 % 3;
			const float x = (float)(next() % 1000) - 20.f + (float)(next() % 256) / 256.f;
			const float y = (float)(next() % 700) - 20.f + (float)(next() % 256) / 256.f;
			// Uniform texels mostly under 64x64 pixels, so solid fills
			// blend pixel by pixel, and some larger, which look the
			// blend up; textures and fields up to 240x240.
			const unsigned size = source == 2 && i % 8 ? 60 : 240;
			const float w = (float)(next() % size) + 1.5f, h = (float)(next() % size) + 1.5f;
			const uint32_t alpha = i % 3 == 0 ? 0xFF : next() & 0xFF;
			gui::QuadInfo q = quad(x, y, x + w, y + h, (alpha << 24) | (next() & 0xFFFFFF));
			if (i % 10 == 9)
				q.bottomRightCol = (alpha << 24) | (next() & 0xFFFFFF);	// blended colours
			const float u0 = (float)(next() % 100) / 100.f - 0.1f, v0 = (float)(next() % 100) / 100.f - 0.1f;
			q.texPosition = gui::Rect(u0, v0, u0 + (float)(next() % 80 + 1) / 100.f, v0 + (float)(next() % 80 + 1) / 100.f);
			if (source == 1) {
				q.sdfEdge = (float)(next() % 160 + 40) / 255.f;
				q.sdfSoftness = (float)(next() % 40 + 1) / 255.f;
				q.texPosition = gui::Rect(u0, v0, u0 + (float)(next() % 20 + 1) / 100.f, v0 + (float)(next() % 20 + 1) / 100.f);
				if (i % 5 == 0)	// the saturated row: a solid fill
					q.texPosition = gui::Rect(0.2f, 16.25f / 32.f, 0.8f, 16.75f / 32.f);
			}
			if (i % 7 == 0)
				q.positions[3].x += (float)(next() % 16) / 3.f;	// not a rectangle
			quads.push_back(q);
		}
		const unsigned w = 1000, h = 700;
		std::vector<uint8_t> background(w * h * 4);
		for (uint8_t& b : background)
			b = (uint8_t)next();

		std::vector<TestBatch> list;
		for (size_t first = 0; first < quads.size(); first += 20)
			list.push_back({ (int)(first / 40 % 3), first, 20, first / 20 % 4 == 3 });
		for (const auto order : { RenderDeviceSoftware::RGBA, RenderDeviceSoftware::BGRA }) {
			const auto render = [&](bool solid) {
				return renderBatches({ texture, field, uniform }, { 16, 12, 32, 32, 4, 4 }, quads, list,
					background, w, h, solid, 1, order, 3);
			};
			const std::vector<uint8_t> scalar = render(false);
			CHECK(scalar != background);
			CHECK(render(true) == scalar);
		}
	}

	// Opaque solid rectangles hide what was drawn before them in the same
	// frame, and the device skips those pixels. The bytes must be those of
	// drawing everything.
	void testHiddenPixelsMatchPerPixel()
	{
		std::printf("pixels under later opaque rectangles match the per-pixel path\n");
		uint32_t seed = 31337;
		const auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };

		// A field empty on its left quarter and full beyond (its right
		// half is saturated), and a one-texel white texture.
		std::vector<uint8_t> field(8 * 2 * 4, 255);
		for (int i = 0; i < 16; ++i)
			field[(size_t)i * 4 + 3] = (i % 8) < 2 ? 0 : 255;
		const std::vector<uint8_t> white = { 255, 255, 255, 255 };

		// Rectangles on whole pixels, pixel centres and in between,
		// mirrored, off the canvas, slanted; opaque or not.
		gui::Quads quads;
		const float offsets[4] = { 0.f, 0.5f, 0.5f + 1.f / 256.f, 0.5f - 1.f / 256.f };
		for (int i = 0; i < 400; ++i) {
			const auto pos = [&](unsigned range) {
				const unsigned o = next() % 5;
				return (float)(next() % range) + (o < 4 ? offsets[o] : (float)(next() % 256) / 256.f);
			};
			float l = pos(220) - 20.f, t = pos(170) - 20.f;
			float r = l + (float)(next() % 90) + pos(2), b = t + (float)(next() % 70) + pos(2);
			if (i % 6 == 0) std::swap(l, r);
			if (i % 10 == 0) std::swap(t, b);
			const uint32_t alpha = i % 3 == 2 ? next() & 0xFF : 0xFF;
			gui::QuadInfo q = quad(l, t, r, b, (alpha << 24) | (next() & 0xFFFFFF));
			if (i % 11 == 0)
				q.positions[3].y += 2.f;	// not a rectangle
			if (i % 13 == 0)
				q.bottomLeftCol = 0xFF000000 | (next() & 0xFFFFFF);	// two colours
			const unsigned kind = next() % 3;
			if (kind < 2) {	// the field: saturated, or with its edge
				q.sdfEdge = 128.f / 255.f;
				q.sdfSoftness = 8.f / 255.f;
				q.texPosition = kind == 0 ? gui::Rect(0.75f, 0.f, 1.f, 1.f) : gui::Rect(0.f, 0.f, 1.f, 1.f);
			}
			quads.push_back(q);
		}
		const unsigned w = 240, h = 180;
		std::vector<uint8_t> background(w * h * 4);
		for (uint8_t& b : background)
			b = (uint8_t)next();

		// Field and white batches in turn, one of them additive.
		std::vector<TestBatch> list;
		for (size_t first = 0, b = 0; first < quads.size(); first += 50, ++b)
			list.push_back({ (int)(b % 2), first, 50, b == 5 });
		// The white batches' quads take the white texture's coordinates.
		for (const TestBatch& b : list)
			if (b.texture == 1)
				for (size_t q = b.first; q < b.first + b.count; ++q) {
					quads[q].sdfEdge = quads[q].sdfSoftness = 0.f;
					quads[q].texPosition = gui::Rect(0.f, 0.f, 1.f, 1.f);
				}
		const auto render = [&](bool solid, unsigned threads) {
			return renderBatches({ field, white }, { 8, 2, 1, 1 }, quads, list, background, w, h, solid, threads);
		};
		const std::vector<uint8_t> perPixel = render(false, 1);
		CHECK(perPixel != background);
		CHECK(render(true, 1) == perPixel);
		CHECK(render(true, 3) == perPixel);
		CHECK(render(true, 8) == perPixel);
	}

	// Small flat-coloured field triangles (glyphs) record their coverage
	// the second time they are met and replay it after. Every frame must
	// get the per-pixel path's bytes: glyphs repeated, moved by whole
	// pixels and by fractions, recoloured, partly hidden, additive, and
	// drawn after their texture's contents change.
	void testCoverageCacheMatchesPerPixel()
	{
		std::printf("cached glyph coverage matches the per-pixel path\n");
		uint32_t seed = 4242;
		const auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };

		// Eight 16x16 "glyphs": rings of different radii with a ramp of
		// 32 a texel, so their edges hold many coverage values.
		const auto glyphs = [](float grow) {
			std::vector<uint8_t> field(128 * 16 * 4, 255);
			for (int y = 0; y < 16; ++y)
				for (int x = 0; x < 128; ++x) {
					const float dx = (float)(x % 16) - 7.5f, dy = (float)y - 7.5f;
					const float d = std::fabs(std::sqrt(dx * dx + dy * dy) - 2.f - (float)(x / 16) * 0.6f) - grow;
					const float a = 128.f - d * 32.f;
					field[(size_t)(y * 128 + x) * 4 + 3] = (uint8_t)(a < 0.f ? 0.f : (a > 255.f ? 255.f : a));
				}
			return field;
		};
		const std::vector<uint8_t> first = glyphs(1.f), second = glyphs(1.6f);
		const std::vector<uint8_t> white = { 255, 255, 255, 255 };

		// Lines of text, some glyphs repeated. Quads are snapped to whole
		// viewport units; the viewport is stretched 1.5x across and 1.25x
		// down, so glyphs land on halves and quarters of pixels too.
		struct Glyph { int index; float x, y, size; };
		std::vector<Glyph> text;
		for (int i = 0; i < 120; ++i)
			text.push_back({ (int)(next() % 8), (float)(i % 15) * 10.f + (float)(next() % 3) + 2.f,
				(float)(i / 15) * 19.f + (float)(next() % 4) + 2.f, i % 5 == 0 ? 17.f : 9.f });
		// Glyphs cut off by the right and bottom edges, each with a twin
		// at the same offset within the pixel fully inside.
		for (int index = 0; index < 2; ++index) {
			text.push_back({ index, 155.f, 30.f, 17.f });
			text.push_back({ index, 101.f, 30.f, 17.f });
			text.push_back({ index, 40.f, 150.f, 17.f });
			text.push_back({ index, 40.f, 70.f, 17.f });
		}

		const unsigned w = 240, h = 200;
		RenderDeviceSoftware cached(nullptr);
		cached.setThreadCount(3);
		gui::TexturePtr cachedField = cached.createTexture(first.data(), first.size(), 128, 16, gui::Texture::PF_RGBA8888);
		gui::TexturePtr cachedWhite = cached.createTexture(white.data(), white.size(), 1, 1, gui::Texture::PF_RGBA8888);

		// dx, dy move the text, in viewport units; colour picks its
		// colours; cover adds opaque rectangles over it; additive draws it
		// additively; update changes the field's contents first.
		struct Frame { float dx, dy; uint32_t colour; bool cover, additive, update; };
		const Frame frames[] = {
			{ 0.f, 0.f, 1, false, false, false },	// met once
			{ 0.f, 0.f, 1, false, false, false },	// recorded
			{ 0.f, 0.f, 2, false, false, false },	// replayed, other colours
			{ 2.f, -4.f, 3, true, false, false },	// moved by whole pixels (3, -5), partly hidden
			{ 2.f, -4.f, 4, false, true, false },	// additive
			{ 1.f, 1.f, 5, false, false, false },	// moved by fractions (1.5, 1.25): met once
			{ 1.f, 1.f, 6, true, false, false },	// recorded, partly hidden
			{ 1.f, 1.f, 7, false, false, false },	// replayed in full
			{ 1.f, 1.f, 6, false, false, true },	// new texture contents
			{ 1.f, 1.f, 6, false, false, false },
			{ 1.f, 1.f, 8, false, false, false },
		};
		bool updated = false;
		for (const Frame& f : frames) {
			if (f.update && !updated) {
				cachedField->update(second.data(), second.size(), 128, 16, gui::Texture::PF_RGBA8888);
				updated = true;
			}
			gui::Quads quads;
			uint32_t colourSeed = f.colour * 7919u;
			for (const Glyph& g : text) {
				colourSeed = colourSeed * 1664525u + 1013904223u;
				const uint32_t alpha = (colourSeed >> 24) % 3 == 0 ? 0xFF : (colourSeed >> 16) & 0xFF;
				gui::QuadInfo q = quad(g.x + f.dx, g.y + f.dy, g.x + f.dx + g.size, g.y + f.dy + g.size,
					(alpha << 24) | (colourSeed & 0xFFFFFF));
				q.texPosition = gui::Rect((float)g.index / 8.f, 0.f, (float)(g.index + 1) / 8.f, 1.f);
				q.sdfEdge = 0.5f;
				q.sdfSoftness = 0.08f;
				quads.push_back(q);
			}
			const size_t glyphCount = quads.size();
			if (f.cover)
				for (int i = 0; i < 6; ++i) {
					const float x = (float)(next() % 140), y = (float)(next() % 140);
					quads.push_back(quad(x, y, x + 20.f, y + 15.f, 0xFF000000 | (next() & 0xFFFFFF)));
				}
			std::vector<uint8_t> background(w * h * 4);
			for (uint8_t& b : background)
				b = (uint8_t)next();

			const auto render = [&](RenderDeviceSoftware& device, gui::Texture* field, gui::Texture* plain) {
				Canvas c(w, h);
				c.pixels = background;
				c.target.pixels = c.pixels.data();
				gui::RenderDevice::ViewPort vp = { 0, 0, 160, 160 };	// on 240x200
				device.setViewport(vp);
				gui::Batches batches(2);
				batches[0].texture = field;
				batches[0].startQuad = 0;
				batches[0].numQuads = glyphCount;
				batches[0].isAdditiveBlend = f.additive;
				batches[1].texture = plain;
				batches[1].startQuad = glyphCount;
				batches[1].numQuads = quads.size() - glyphCount;
				device.beginFrame(c.target);
				device.render(batches, quads, batches[1].numQuads ? 2 : 1, gui::Size(1.f, 1.f));
				device.endFrame();
				return c.pixels;
			};
			RenderDeviceSoftware perPixel(nullptr);
			perPixel.setThreadCount(1);
			perPixel.setSolidFills(false);
			const std::vector<uint8_t>& contents = updated ? second : first;
			gui::TexturePtr field = perPixel.createTexture(contents.data(), contents.size(), 128, 16, gui::Texture::PF_RGBA8888);
			gui::TexturePtr plain = perPixel.createTexture(white.data(), white.size(), 1, 1, gui::Texture::PF_RGBA8888);
			const std::vector<uint8_t> expected = render(perPixel, field.get(), plain.get());
			CHECK(expected != background);
			CHECK(render(cached, cachedField.get(), cachedWhite.get()) == expected);
		}
	}

	void testRegionInvalidatesFieldCaches()
	{
		std::printf("partial updates invalidate field tiles and cached glyph coverage\n");
		RenderDeviceSoftware device(nullptr);
		Canvas canvas(32, 16);
		gui::QuadInfo q = quad(0, 0, 32, 16, 0xFFFFFFFF);
		q.sdfEdge = 0.5f;
		q.sdfSoftness = 0.08f;
		for (auto format : { gui::Texture::PF_A8, gui::Texture::PF_RGBA8888 })
		{
			const size_t bpp = gui::Texture::bytesPerPixel(format);
			std::vector<uint8_t> pixels(canvas.w * canvas.h * bpp, 0);
			auto field = device.createTexture(pixels.data(), pixels.size(), canvas.w, canvas.h, format);
			// Build the alpha blocks, record an empty coverage mask and replay it.
			RenderDeviceSoftware::clear(canvas.target, 0, 0, 0, 255);
			for (int frame = 0; frame < 3; ++frame)
				draw(device, canvas, { q }, field.get());
			CHECK(canvas.at(9, 4)[0] == 0);

			for (unsigned y = 4; y < 9; ++y)
				for (unsigned x = 9; x < 12; ++x)
					pixels[(y * canvas.w + x + 1) * bpp - 1] = 255;
			field->updateRegion(pixels.data(), pixels.size(), canvas.w, canvas.h, format, 9, 4, 3, 5);
			draw(device, canvas, { q }, field.get());
			for (unsigned y = 0; y < canvas.h; ++y)
				for (unsigned x = 0; x < canvas.w; ++x)
					CHECK(canvas.at(x, y)[0] == (x >= 9 && x < 12 && y >= 4 && y < 9 ? 255 : 0));
		}
	}

	void testBgraOrderAndStride()
	{
		std::printf("BGRA targets with padded rows\n");
		RenderDeviceSoftware device(nullptr);
		auto white = whiteTexture(device);
		Canvas c(3, 3, 8, RenderDeviceSoftware::BGRA);
		draw(device, c, { quad(0, 0, 3, 3, 0xFFFF8000) }, white.get());
		for (unsigned y = 0; y < c.h; ++y) {
			const uint8_t* p = c.at(2, y);
			CHECK(p[0] == 0 && p[1] == 128 && p[2] == 255 && p[3] == 255);
			const uint8_t* pad = c.pixels.data() + y * c.target.stride + c.w * 4;
			for (int i = 0; i < 8; ++i)
				CHECK(pad[i] == 0xEE);
		}
	}

	void testViewportScalesToTarget()
	{
		std::printf("the viewport stretches over the target (HiDPI)\n");
		RenderDeviceSoftware device(nullptr);
		device.setPixelScale(2.f);
		auto white = whiteTexture(device);
		Canvas c(8, 8);
		gui::RenderDevice::ViewPort vp = { 0, 0, 4, 4 };
		device.setViewport(vp);
		gui::Quads quads = { quad(1, 1, 2.5f, 2, 0xFFFFFFFF) };
		gui::BatchInfo batch = {};
		batch.texture = white.get();
		batch.numQuads = 1;
		device.beginFrame(c.target);
		device.render(gui::Batches(1, batch), quads, 1, gui::Size(1.f, 1.f));
		device.endFrame();
		// GUI (1,1)-(2.5,2) is pixels (2,2)-(5,4).
		for (unsigned y = 0; y < c.h; ++y)
			for (unsigned x = 0; x < c.w; ++x)
				CHECK(c.at(x, y)[0] == ((x >= 2 && x < 5 && y >= 2 && y < 4) ? 255 : 0));
	}

	void testThreadLimit()
	{
		RenderDeviceSoftware device(nullptr);
		const unsigned int automatic = device.threadCount();
		CHECK(automatic >= 1 && automatic <= 8);
		device.setThreadCount((std::numeric_limits<unsigned int>::max)());
		CHECK(device.threadCount() == (std::max)(8u, std::thread::hardware_concurrency()));
		device.setThreadCount(0);
		CHECK(device.threadCount() == automatic);
	}

#ifdef GAMEGUI_TEST_WORKER_FAILURE
	void testPartialWorkerStartup()
	{
		std::printf("second worker fails, first joins, rendering falls back until retry\n");
		RenderDeviceSoftware device(nullptr);
		auto white = whiteTexture(device);
		const gui::Quads quads = { quad(0, 0, 32, 128, 0xFFFF0000), quad(4, 15, 22, 111, 0x8000FF00) };
		auto frame = [&] {
			Canvas canvas(32, 128);
			draw(device, canvas, quads, white.get());
			return canvas.pixels;
		};
		device.setThreadCount(1);
		const auto reference = frame();
		CHECK(reference.front() == 255);

		WorkerCalls calls;
		observed = &calls;
		device.setThreadCount(3);
		CHECK(frame() == reference);
		CHECK(calls.attempts == 2);
		CHECK(calls.joined == 1);
		CHECK(device.threadCount() == 1);

		CHECK(frame() == reference);
		CHECK(calls.attempts == 2);
		device.setThreadCount(3);
		CHECK(frame() == reference);
		CHECK(calls.attempts == 4);
		CHECK(device.threadCount() == 3);

		device.setThreadCount(1);
		CHECK(frame() == reference);
		CHECK(calls.joined == 3);
		observed = nullptr;
	}
#endif

	void testThreadsDrawTheSamePixels()
	{
		std::printf("bands drawn on threads match one thread\n");
		// Overlapping blended quads, slanted and textured, over many bands.
		uint8_t texels[16 * 16 * 4];
		uint32_t seed = 12345;
		const auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
		for (uint8_t& t : texels)
			t = (uint8_t)next();
		gui::Quads quads;
		for (int i = 0; i < 400; ++i) {
			const float x = (float)(next() % 300) - 20.f, y = (float)(next() % 260) - 20.f;
			const float w = (float)(next() % 80) + 0.5f, h = (float)(next() % 80) + 0.25f;
			gui::QuadInfo q = quad(x, y, x + w, y + h, 0x80000000u | (next() & 0xFFFFFF));
			q.positions[3].x += (float)(next() % 16) / 3.f;	// not a rectangle
			q.bottomRightCol = 0xFF000000u | (next() & 0xFFFFFF);
			quads.push_back(q);
		}

		std::vector<uint8_t> results[3];
		const unsigned threads[3] = { 1, 3, 8 };
		for (int r = 0; r < 3; ++r) {
			RenderDeviceSoftware device(nullptr);
			device.setThreadCount(threads[r]);
			CHECK(device.threadCount() == threads[r]);
			auto tex = device.createTexture(texels, sizeof(texels), 16, 16, gui::Texture::PF_RGBA8888);
			Canvas c(256, 230);
			gui::RenderDevice::ViewPort vp = { 0, 0, c.w, c.h };
			device.setViewport(vp);
			gui::Batches batches(2);
			batches[0].texture = tex.get();
			batches[0].numQuads = 200;
			batches[1].texture = tex.get();
			batches[1].startQuad = 200;
			batches[1].numQuads = 200;
			batches[1].isAdditiveBlend = true;
			device.beginFrame(c.target);
			device.render(batches, quads, 2, gui::Size(1.f, 1.f));
			device.endFrame();
			results[r] = c.pixels;
		}
		CHECK(results[0] == results[1]);
		CHECK(results[0] == results[2]);
	}

	void testNothingOutsideAFrame()
	{
		std::printf("nothing is drawn outside beginFrame/endFrame\n");
		RenderDeviceSoftware device(nullptr);
		auto white = whiteTexture(device);
		CHECK(device.currentTarget().pixels == nullptr);
		gui::BatchInfo batch = {};
		batch.texture = white.get();
		batch.numQuads = 1;
		device.render(gui::Batches(1, batch), { quad(0, 0, 4, 4, 0xFFFFFFFF) }, 1, gui::Size(1.f, 1.f));
		device.renderImmediate(quad(0, 0, 4, 4, 0xFFFFFFFF), white.get(), false);
	}
}

int main()
{
	testOpaqueQuadCoversItsPixels();
	testAlphaAndAdditiveBlending();
	testSharedEdgesBlendOnce();
	testNearestSampling();
	testDistanceFieldQuads();
	testSaturatedFieldsMatchPlainQuads();
	testUniformTexelsMatchPerPixel();
	testFieldTilesMatchPerPixel();
	testHiddenPixelsMatchPerPixel();
	testVectorLoopsMatchScalar();
	testCoverageCacheMatchesPerPixel();
	testRegionInvalidatesFieldCaches();
	testBgraOrderAndStride();
	testViewportScalesToTarget();
	testThreadLimit();
#ifdef GAMEGUI_TEST_WORKER_FAILURE
	testPartialWorkerStartup();
#endif
	testThreadsDrawTheSamePixels();
	testNothingOutsideAFrame();

	if (g_failures) {
		std::printf("%d check(s) failed\n", g_failures);
		return 1;
	}
	std::printf("all checks passed\n");
	return 0;
}
