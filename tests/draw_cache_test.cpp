// Window draw caches (WindowBase::draw, System::setDrawCacheMode): the
// control gallery driven by the same input with the cache off and on must
// hand the device the same quads in the same batches, frame by frame; verify
// mode must find nothing stale; a frame where nothing changed renders no
// window and reports itself unchanged; a change renders only the windows it
// touches. Argument: the bin/data directory.

#include "guilib.h"
#include "test_support.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;

	// what a frame handed the device: its quads, and its batches without
	// their texture pointers, which differ from one system to the next
	struct Frame
	{
		std::vector<gui::QuadInfo> quads;
		std::vector<size_t> batchSizes;
		std::vector<bool> batchAdditive;
		std::vector<gui::Size> batchTexture;
	};

	struct RecordingDevice : NullDevice
	{
		Frame last;
		void render(const gui::Batches& batches, const gui::Quads& all, size_t num_batches, gui::Size scale) override
		{
			NullDevice::render(batches, all, num_batches, scale);
			last = Frame();
			last.quads = drawn;
			for (size_t i = 0; i < num_batches; ++i)
			{
				last.batchSizes.push_back(batches[i].numQuads);
				last.batchAdditive.push_back(batches[i].isAdditiveBlend);
				last.batchTexture.push_back(batches[i].texture ? batches[i].texture->getSize() : gui::Size(0.f, 0.f));
			}
		}
	};

	bool sameQuad(const gui::QuadInfo& a, const gui::QuadInfo& b)
	{
		for (int i = 0; i < 4; ++i)
			if (a.positions[i].x != b.positions[i].x || a.positions[i].y != b.positions[i].y)
				return false;
		return a.z == b.z && a.texPosition == b.texPosition
			&& a.topLeftCol == b.topLeftCol && a.topRightCol == b.topRightCol
			&& a.bottomLeftCol == b.bottomLeftCol && a.bottomRightCol == b.bottomRightCol
			&& a.sdfEdge == b.sdfEdge && a.sdfSoftness == b.sdfSoftness;
	}

	bool sameFrame(const Frame& a, const Frame& b)
	{
		if (a.quads.size() != b.quads.size() || a.batchSizes != b.batchSizes
			|| a.batchAdditive != b.batchAdditive || a.batchTexture != b.batchTexture)
			return false;
		for (size_t i = 0; i < a.quads.size(); ++i)
			if (!sameQuad(a.quads[i], b.quads[i]))
				return false;
		return true;
	}

	gui::event mouseMove(float x, float y)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_move;
		e.mouse.x = (int)x;
		e.mouse.y = (int)y;
		return e;
	}

	gui::event mouseButton(bool down)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_button | (down ? gui::event_key_down : gui::event_key_up);
		e.mouse.button = gui::button_left;
		return e;
	}

	// the first window called `name` anywhere under `w`
	gui::WindowBase* findAny(gui::WindowBase& w, const std::string& name)
	{
		if (w.getName() == name)
			return &w;
		for (const auto& child : w.getChildren())
			if (gui::WindowBase* found = findAny(*child, name))
				return found;
		return nullptr;
	}

	struct Fixture
	{
		CollectingLog log;
		RecordingDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;
		bool loaded = false;

		explicit Fixture(gui::System::DrawCacheMode mode)
			: fs(std::make_shared<DiskFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
			log.quiet = true;
			system.setDrawCacheMode(mode);
			loaded = system.loadXml("guitest/test.xml") != nullptr;
		}

		gui::WindowBase* find(const std::string& name) { return findAny(system.getRootWindow(), name); }

		// The gallery's debug overlay and its FxScript line draw from Lua
		// every frame (On_Draw), which no cache holds: a frame with them is
		// never still.
		void stillGallery()
		{
			system.getScriptSystem().ExecuteString("Gallery.showWindowNames = false", "draw_cache_test");
			if (gui::WindowBase* fx = find("FxScript"))
				fx->setVisible(false);
		}

		bool frame(float dt = 0.016f)
		{
			system.tick(dt);
			const bool changed = system.draw();
			system.render();
			return changed;
		}
	};

	// The pointer sweeps the gallery, pressing everywhere, then the pages
	// change from code: what a game does between frames.
	template <class F>
	void drive(Fixture& f, F&& onFrame)
	{
		for (int i = 0; i < 3; ++i)
			onFrame(f.frame());
		for (int y = 8; y < 768; y += 24)
		{
			for (int x = 8; x < 1024; x += 24)
			{
				f.system.handle_event(mouseMove((float)x, (float)y));
				if ((x / 24 + y / 24) % 5 == 0)
				{
					f.system.handle_event(mouseButton(true));
					f.system.handle_event(mouseButton(false));
				}
			}
			onFrame(f.frame());
		}
		if (gui::Label* l = dynamic_cast<gui::Label*>(f.find("ButtonStatus")))
			l->setText("changed from code");
		onFrame(f.frame());
		if (gui::WindowBase* w = f.find("TestWindow2"))
			w->setPosition(w->getPosition() + gui::point(13.f, 7.f));
		onFrame(f.frame());
		// render-only properties: a window drawn elsewhere, smaller, paler
		if (gui::WindowBase* w = f.find("TestWindow2"))
			w->setTranslate(gui::point(-9.f, 4.f));
		onFrame(f.frame());
		onFrame(f.frame());
		if (gui::WindowBase* w = f.find("TestWindow"))
		{
			w->setScale(gui::point(0.5f, 0.75f));
			w->setOpacity(0.5f);
		}
		onFrame(f.frame());
		if (gui::WindowBase* w = f.find("TestWindow3"))
			w->setVisible(false);
		onFrame(f.frame());
		if (gui::WindowBase* w = f.find("TestWindow3"))
			w->setVisible(true);
		for (int i = 0; i < 20; ++i)
			onFrame(f.frame(0.05f));
	}

	void test_same_output()
	{
		std::vector<Frame> reference;
		{
			Fixture off(gui::System::DrawCacheOff);
			if (!CHECK(off.loaded, "off: loads the gallery"))
				return;
			drive(off, [&](bool changed) {
				reference.push_back(off.device.last);
				CHECK(changed, "off: every frame counts as changed");
			});
			CHECK(off.log.errors.empty(), "off: no errors");
		}

		Fixture on(gui::System::DrawCacheOn);
		if (!CHECK(on.loaded, "on: loads the gallery"))
			return;
		size_t n = 0, differ = 0, reused = 0;
		drive(on, [&](bool) {
			if (n < reference.size() && !sameFrame(reference[n], on.device.last))
			{
				if (!differ)
					printf("first different frame: %zu (%zu quads off, %zu on)\n", n, reference[n].quads.size(), on.device.last.quads.size());
				++differ;
			}
			reused += on.system.getDrawCacheStats().reused;
			++n;
		});
		CHECK(n == reference.size(), "on: as many frames");
		CHECK(differ == 0, "the cache changes nothing the device is given");
		CHECK(reused > 0, "the cache was used");
		CHECK(on.log.errors.empty(), "on: no errors");
		printf("[same output] %zu frames, %zu window draws from the cache\n", n, reused);
	}

	void test_verify_finds_nothing()
	{
		Fixture f(gui::System::DrawCacheVerify);
		if (!CHECK(f.loaded, "verify: loads the gallery"))
			return;
		drive(f, [](bool) {});
		CHECK(f.system.getDrawCacheMismatchTotal() == 0, "verify: no stale cache in the gallery");
		for (const std::string& e : f.log.errors)
			printf("  %s\n", e.c_str());
	}

	void test_static_frames()
	{
		Fixture f(gui::System::DrawCacheOn);
		if (!CHECK(f.loaded, "static: loads the gallery"))
			return;
		// a window drawn by an On_Draw script changes every frame
		for (int i = 0; i < 3; ++i)
			f.frame();
		CHECK(f.frame() && f.frame(), "On_Draw drawing makes every frame changed");
		f.stillGallery();
		// the first frames render everything and settle the layout
		for (int i = 0; i < 3; ++i)
			f.frame();
		const size_t windows = f.system.getDrawCacheStats().reused + f.system.getDrawCacheStats().rendered;

		CHECK(!f.frame(), "a frame with no change reports none");
		CHECK(f.system.getDrawCacheStats().rendered == 0, "and renders no window");
		CHECK(f.system.getDrawCacheStats().reused == windows, "every window comes from its cache");
		CHECK(!f.system.lastDrawChanged(), "lastDrawChanged agrees");

		f.system.getScriptSystem().ExecuteString("Gallery.showWindowNames = true", "draw_cache_test");
		CHECK(f.frame(0.f), "drawing window names changes the frame");
		const auto overlayVersion = f.system.frameVersion();
		f.system.getScriptSystem().ExecuteString("Gallery.showWindowNames = false", "draw_cache_test");
		CHECK(f.frame(0.f) && f.system.frameVersion() != overlayVersion, "removing the last uncached quads changes the frame");
		CHECK(!f.frame(0.f), "the next frame is still");

		const gui::MemoryStats mem = f.system.getMemoryStats();
		CHECK(mem.drawCaches.count > 0 && mem.drawCaches.bytes > 0, "the caches are counted in memory stats");
		printf("[static] %zu windows, %zu caches, %zu bytes\n", windows, mem.drawCaches.count, mem.drawCaches.bytes);

		// one label's text: that label renders, and its parent, which may
		// draw from its children's rects; nothing else
		gui::Label* label = dynamic_cast<gui::Label*>(f.find("ButtonStatus"));
		if (!CHECK(label != nullptr, "finds a label"))
			return;
		label->setText("something else");
		CHECK(f.frame(), "a changed label changes the frame");
		CHECK(f.system.getDrawCacheStats().rendered >= 1 && f.system.getDrawCacheStats().rendered <= 2, "only the label and its parent render");
		CHECK(!f.frame(), "and the next frame is still again");

		// the same text again: rendered, but the frame is unchanged
		label->invalidate();
		CHECK(!f.frame(), "a window that renders the same quads changes nothing");
		CHECK(f.system.getDrawCacheStats().rendered >= 1, "though it rendered");

		// moving a window renders it and what is in it
		gui::WindowBase* w2 = f.find("TestWindow2");
		if (!CHECK(w2 != nullptr, "finds a window"))
			return;
		w2->setPosition(w2->getPosition() + gui::point(5.f, 0.f));
		CHECK(f.frame(), "a moved window changes the frame");
		const size_t moved = f.system.getDrawCacheStats().rendered;
		CHECK(moved > 2 && moved < windows, "it and its children render, not the rest");

		// Translate renders the window and what is in it, once, and asks
		// for no layout
		const size_t solves = f.system.layoutSolveCount();
		CHECK(!f.frame(), "the frame after the move is still");
		w2->setTranslate(gui::point(3.f, -2.f));
		CHECK(f.frame(), "a translated window changes the frame");
		// the windows a draw of it visits: the move above rendered them
		const size_t subtree = moved;
		CHECK(f.system.getDrawCacheStats().rendered == subtree, "it and every window in it render, as when it moved");
		CHECK(f.system.getDrawCacheStats().reused == windows - subtree, "the rest come from their caches");
		CHECK(!f.frame(), "and the frame after that is still");
		CHECK(f.system.getDrawCacheStats().rendered == 0 && f.system.getDrawCacheStats().reused == windows, "with every window from its cache");
		w2->setTranslate(gui::point(3.f, -2.f));
		CHECK(!f.frame() && f.system.getDrawCacheStats().rendered == 0, "the same Translate again renders nothing");
		w2->setOpacity(0.5f);
		CHECK(f.frame() && f.system.getDrawCacheStats().rendered == subtree, "Opacity renders the same windows");
		w2->setOpacity(1.f);
		w2->setTranslate(gui::point(0.f, 0.f));
		CHECK(f.frame() && f.system.getDrawCacheStats().rendered == subtree, "and so does taking both away");
		CHECK(!f.frame(), "after which the frame is still again");
		CHECK(f.system.layoutSolveCount() == solves, "none of it ran a layout solve");

		// the cursor moving over nothing changes the frame only when shown
		f.system.setShowCursor(false);
		f.frame();
		f.system.handle_event(mouseMove(1000.f, 760.f));
		f.frame();
		f.system.handle_event(mouseMove(1001.f, 761.f));
		CHECK(!f.frame(), "a hidden cursor moving changes nothing");
		f.system.setShowCursor(true);
		f.frame();
		f.system.handle_event(mouseMove(1000.f, 760.f));
		CHECK(f.frame(), "a shown cursor moving changes the frame");
		CHECK(f.system.getDrawCacheStats().rendered == 0, "and renders no window");

		// forgetting every cache renders everything again
		f.system.invalidateDrawCaches();
		CHECK(f.frame(), "invalidateDrawCaches changes the frame");
		CHECK(f.system.getDrawCacheStats().rendered == windows, "and renders every window");

		// a texture going away does the same
		f.frame();
		{
			gui::TexturePtr t = f.renderer.createTexture(4, 4, gui::Texture::PF_RGBA8888);
		}
		f.frame();
		CHECK(f.system.getDrawCacheStats().rendered == windows, "a destroyed texture renders every window");

		// a hidden window keeps no quads
		const size_t before = f.system.getMemoryStats().drawCaches.bytes;
		gui::WindowBase* w3 = f.find("TestWindow3");
		if (!CHECK(w3 != nullptr, "finds another window"))
			return;
		w3->setVisible(false);
		CHECK(f.frame(), "hiding a window changes the frame");
		CHECK(f.system.getMemoryStats().drawCaches.bytes < before, "hiding a window gives its caches back");
		w3->setVisible(true);
		CHECK(f.frame(), "showing it again changes the frame");

		// an after-render callback draws what nobody knows: always a change
		w3->setAfterRenderCallback([](gui::WindowBase*, const gui::Rect&, const gui::Rect&) {});
		f.frame();
		CHECK(f.frame(), "a frame with a callback counts as changed");
		w3->setAfterRenderCallback(nullptr);
		CHECK(f.frame(), "removing the last callback changes the frame");
		CHECK(!f.frame(), "and without it, still again");

		// a window that opts out renders every frame
		label->setCacheDraw(false);
		f.frame();
		CHECK(!f.frame(), "an uncached window drawing the same is no change");
		CHECK(f.system.getDrawCacheStats().rendered == 1, "but it renders");
		label->setCacheDraw(true);

		CHECK(f.log.errors.empty(), "static: no errors");
	}

	void test_transition_frames()
	{
		Fixture f(gui::System::DrawCacheOn);
		if (!CHECK(f.loaded, "transition: loads the gallery"))
			return;
		f.stillGallery();
		for (int i = 0; i < 3; ++i)
			f.frame();
		gui::WindowBase* button = f.find("TestButton");
		if (!CHECK(button != nullptr, "finds the button"))
			return;
		button->onMouseEnter();
		int animated = 0;
		for (int i = 0; i < 40 && button->isTransitioning() + (animated == 0); ++i)
		{
			f.frame(0.02f);
			if (f.system.getDrawCacheStats().rendered > 0)
				++animated;
		}
		CHECK(animated > 2, "a change of look renders frame after frame");
		f.frame(0.02f);
		CHECK(!button->isTransitioning() && !f.frame(0.02f) && f.system.getDrawCacheStats().rendered == 0,
			"and stops when it ends");
	}

	// A window whose render() reads state that changes without invalidate():
	// verify mode reports it and draws it right.
	struct Stale : gui::WindowBase
	{
		Stale(gui::System& sys, const gui::Image* img) : gui::WindowBase(sys, "Stale"), image(img) {}
		const gui::Image* image;
		float offset = 0.f;
		void render(const gui::Rect& dest, const gui::Rect& clip) override
		{
			gui::Rect r(dest);
			r.offset(gui::point(offset, 0.f));
			m_system.getRenderer().draw(*image, r, 1.f, clip, gui::ColorRect(gui::Color(1.f, 1.f, 1.f)), gui::ImageOps::Stretch, gui::ImageOps::Stretch);
		}
	};

	void test_verify_reports()
	{
		Fixture f(gui::System::DrawCacheVerify);
		if (!CHECK(f.loaded, "stale: loads the gallery"))
			return;
		gui::ImagesetPtr set = f.system.getWindowManager().loadImageset("Cursors");
		const gui::Image* img = set ? set->GetImageByIdx(0) : nullptr;
		if (!CHECK(img != nullptr, "stale: finds an image"))
			return;
		auto stale = std::make_shared<Stale>(f.system, img);
		stale->setArea(gui::Rect(500.f, 500.f, 540.f, 540.f));
		f.system.getRootWindow().addChildWindow(stale.get());
		f.frame();
		f.frame();
		CHECK(f.system.getDrawCacheMismatchTotal() == 0, "stale: nothing yet");
		stale->offset = 3.f;
		f.frame();
		CHECK(f.system.getDrawCacheMismatchTotal() == 1, "verify reports a change made without invalidate()");
		CHECK(f.log.errors.size() == 1 && f.log.errors[0].find("'Stale'") != std::string::npos, "naming the window");
		f.frame();
		CHECK(f.system.getDrawCacheMismatchTotal() == 1, "once: the cache then holds the right quads");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: draw_cache_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_same_output();
	test_verify_finds_nothing();
	test_static_frames();
	test_transition_frames();
	test_verify_reports();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
