// Frame damage (Renderer::pendingDamage, RenderDevice::frameDamage) and the
// software device's kept frame (RenderDeviceSoftware::setKeepFrame): the
// control gallery driven by the same input, drawn whole every frame into a
// cleared buffer and drawn into a kept buffer that only the damage is
// repainted in, must give the same pixels, frame by frame; a still frame
// repaints nothing, and a blinking caret repaints only the tiles around it.
// Argument: the bin/data directory.

#include "guilib.h"
#include "test_support.h"

#include <guiplatform/renderer_software.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace test_support;
using gui::software_platform::RenderDeviceSoftware;

namespace
{
	std::string g_root;
	const unsigned int kWidth = 1024, kHeight = 768;
	const uint8_t kBackground[4] = { 82, 84, 89, 255 };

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
		gui::filesystem_ptr fs;
		RenderDeviceSoftware device;
		gui::Renderer renderer;
		gui::System system;
		std::vector<uint8_t> pixels;
		bool keep;
		// target pixels per GUI unit (a HiDPI framebuffer at 2)
		float density;
		unsigned int width, height;
		bool loaded = false;
		// pixels render() painted, over all frames
		size_t painted = 0;

		Fixture(bool keepFrame, gui::System::DrawCacheMode mode, float pixelsPerUnit = 1.f, float pixelScale = 1.f, const char* scheme = "default")
			: fs(std::make_shared<DiskFilesystem>(g_root))
			, device(fs)
			, renderer(device, fs)
			, system(renderer, scheme, nullptr, log)
			, pixels((size_t)(kWidth * pixelsPerUnit) * (size_t)(kHeight * pixelsPerUnit) * 4)
			, keep(keepFrame)
			, density(pixelsPerUnit)
			, width((unsigned int)(kWidth * pixelsPerUnit))
			, height((unsigned int)(kHeight * pixelsPerUnit))
		{
			log.quiet = true;
			// the GUI stays 1024 x 768 units, as the device's viewport
			renderer.setPixelScale(pixelScale);
			device.setThreadCount(2);
			device.setKeepFrame(keep, kBackground[0], kBackground[1], kBackground[2], kBackground[3]);
			system.setDrawCacheMode(mode);
			loaded = system.loadXml("guitest/test.xml") != nullptr;
			// drawn after render(), straight into the frame, as the sample does
			system.getCursor().setType("CursorNormal");
		}

		gui::WindowBase* find(const std::string& name) { return findAny(system.getRootWindow(), name); }

		void stillGallery()
		{
			system.getScriptSystem().ExecuteString("Gallery.showWindowNames = false", "frame_damage_test");
			if (gui::WindowBase* fx = find("FxScript"))
				fx->setVisible(false);
		}

		// pixels painted by this frame's render()
		size_t frame(float dt = 0.016f)
		{
			RenderDeviceSoftware::Target t;
			t.pixels = pixels.data();
			t.width = width;
			t.height = height;
			t.order = RenderDeviceSoftware::BGRA;
			if (!keep)
				RenderDeviceSoftware::clear(t, kBackground[0], kBackground[1], kBackground[2], kBackground[3]);
			device.beginFrame(t);
			system.tick(dt);
			system.draw();
			system.render();
			device.endFrame();
			size_t area = 0;
			for (const RenderDeviceSoftware::PixelRect& r : device.dirtyRects())
				area += (size_t)r.width * r.height;
			painted += area;
			return area;
		}
	};

	// Both fixtures go through the same frames; after each the pixels must
	// match. Returns the frames that differed.
	struct Pair
	{
		Fixture full, kept;
		size_t frames = 0, differ = 0;

		Pair(float density, float pixelScale, const char* scheme = "default")
			: full(false, gui::System::DrawCacheOff, density, pixelScale, scheme)
			, kept(true, gui::System::DrawCacheOn, density, pixelScale, scheme)
		{}

		bool loaded() const { return full.loaded && kept.loaded; }

		template <class F>
		void both(F&& f) { f(full); f(kept); }

		void frame(const char* what, float dt = 0.016f)
		{
			full.frame(dt);
			kept.frame(dt);
			++frames;
			if (full.pixels != kept.pixels)
			{
				size_t bad = 0, first = 0;
				for (size_t i = 0; i < full.pixels.size(); i += 4)
					if (memcmp(&full.pixels[i], &kept.pixels[i], 4) != 0)
					{
						if (!bad)
							first = i / 4;
						++bad;
					}
				if (differ < 5)
					printf("frame %zu (%s): %zu pixels differ, first at %zu,%zu\n", frames, what, bad, first % full.width, first / full.width);
				++differ;
			}
		}
	};

	// density: target pixels per GUI unit; pixelScale: the grid quads snap to
	void test_same_pixels(float density, float pixelScale)
	{
		printf("[same pixels] target %gx GUI units, pixel scale %g\n", density, pixelScale);
		Pair p(density, pixelScale);
		if (!CHECK(p.loaded(), "loads the gallery twice"))
			return;

		for (int i = 0; i < 3; ++i)
			p.frame("first");
		// the pointer sweeps the gallery, pressing here and there: hover
		// looks, pressed buttons, the cursor, the On_Draw overlay
		for (int y = 8; y < 768; y += 40)
		{
			for (int x = 8; x < 1024; x += 40)
				p.both([&](Fixture& f) {
					f.system.handle_event(mouseMove((float)x, (float)y));
					if ((x / 40 + y / 40) % 5 == 0)
					{
						f.system.handle_event(mouseButton(true));
						f.system.handle_event(mouseButton(false));
					}
				});
			p.frame("sweep");
		}
		p.both([](Fixture& f) {
			if (gui::Label* l = dynamic_cast<gui::Label*>(f.find("ButtonStatus")))
				l->setText("changed from code");
		});
		p.frame("label");
		p.both([](Fixture& f) {
			if (gui::WindowBase* w = f.find("TestWindow2"))
				w->setPosition(w->getPosition() + gui::point(13.f, 7.f));
		});
		p.frame("moved");
		// moved by parts of a unit, up and left: snapping to the pixel grid
		// moves edges up and left too, away from where they were
		for (int i = 0; i < 40; ++i)
		{
			p.both([](Fixture& f) {
				if (gui::WindowBase* w = f.find("TestWindow2"))
					w->setPosition(w->getPosition() - gui::point(0.37f, 0.29f));
			});
			p.frame("drift");
		}
		// render-only properties: a window that slides, shrinks and fades
		// repaints where it was and where it is
		for (int i = 0; i < 12; ++i)
		{
			p.both([i](Fixture& f) {
				if (gui::WindowBase* w = f.find("TestWindow2"))
					w->setTranslate(gui::point(-3.7f * (float)i, 2.3f * (float)i));
				if (gui::WindowBase* w = f.find("TestWindow"))
				{
					w->setScale(gui::point(1.f - 0.04f * (float)i, 1.f - 0.02f * (float)i));
					w->setOpacity(1.f - 0.05f * (float)i);
				}
			});
			p.frame("transformed");
		}
		p.both([](Fixture& f) {
			if (gui::WindowBase* w = f.find("TestWindow2"))
				w->setTranslate(gui::point(0.f, 0.f));
			if (gui::WindowBase* w = f.find("TestWindow"))
			{
				w->setScale(gui::point(1.f, 1.f));
				w->setOpacity(1.f);
			}
		});
		p.frame("plain again");
		p.both([](Fixture& f) {
			if (gui::WindowBase* w = f.find("TestWindow3"))
				w->setVisible(false);
		});
		p.frame("hidden");
		p.both([](Fixture& f) {
			if (gui::WindowBase* w = f.find("TestWindow3"))
				w->setVisible(true);
		});
		for (int i = 0; i < 10; ++i)
			p.frame("shown", 0.05f);

		// still: the overlay off, the pointer away
		p.both([](Fixture& f) {
			f.stillGallery();
			f.system.setShowCursor(false);
		});
		for (int i = 0; i < 3; ++i)
			p.frame("still");
		CHECK(p.kept.frame() == 0, "a still frame repaints nothing");
		p.full.frame();

		// a blinking caret, once the box's change of look on focus is over
		p.both([](Fixture& f) {
			if (gui::WindowBase* e = f.find("TestSubEditWindow"))
				e->setInputFocus(true);
		});
		gui::WindowBase* edit = p.kept.find("TestSubEditWindow");
		if (!CHECK(edit != nullptr, "finds the edit box"))
			return;
		for (int i = 0; i < 100 && (i < 2 || edit->isTransitioning()); ++i)
			p.frame("focus");
		p.frame("focused");
		p.both([](Fixture& f) {
			if (gui::Editbox* e = dynamic_cast<gui::Editbox*>(f.find("TestSubEditWindow")))
				e->setCaretBlink(0.5f);
		});
		size_t blinks = 0, most = 0, still = 0;
		for (int i = 0; i < 12; ++i)
		{
			const size_t before = p.kept.painted;
			p.frame("blink", 0.25f);
			const size_t area = p.kept.painted - before;
			if (getenv("DAMAGE_DEBUG"))
			{
				const gui::FrameDamage& d = p.kept.renderer.lastDamage();
				printf("blink %d: area %zu full %d v%u:", i, area, (int)d.full, d.version);
				for (const gui::Rect& r : d.rects)
					printf(" [%.1f %.1f %.1f %.1f]", r.m_left, r.m_top, r.m_right, r.m_bottom);
				for (const auto& r : p.kept.device.dirtyRects())
					printf(" <%u %u %u %u>", r.x, r.y, r.width, r.height);
				printf("\n");
			}
			if (area)
				++blinks;
			else
				++still;
			most = std::max(most, area);
		}
		// one tile row high, a tile or two wide: 32 x 64 pixels at most;
		// as many more as the target has pixels per unit
		CHECK(blinks >= 5 && still >= 5, "the caret blinks every other frame");
		CHECK(most > 0 && most <= (size_t)(2 * 32 * 32 * density * density), "a blink repaints only the tiles around the caret");
		printf("[caret] %zu blinks, at most %zu pixels each (%.2f%% of the frame)\n",
			blinks, most, 100.0 * most / ((double)p.kept.width * p.kept.height));

		CHECK(p.differ == 0, "the kept frame matches a full redraw, frame by frame");
		CHECK(p.full.log.errors.empty() && p.kept.log.errors.empty(), "no errors");
		printf("[same pixels] %zu frames, kept frame painted %.1f%% of what full redraws did\n",
			p.frames, 100.0 * p.kept.painted / (double)(p.full.painted ? p.full.painted : 1));
	}

	// what forces a full repaint
	void test_full_repaints()
	{
		Fixture f(true, gui::System::DrawCacheOn);
		if (!CHECK(f.loaded, "full: loads the gallery"))
			return;
		f.stillGallery();
		f.system.setShowCursor(false);
		const size_t whole = (size_t)kWidth * kHeight;
		CHECK(f.frame() == whole, "the first frame paints everything");
		f.frame();
		CHECK(f.frame() == 0, "then nothing");

		f.system.invalidateDrawCaches();
		CHECK(f.frame() == whole, "a new texture generation paints everything");
		CHECK(f.frame() == 0, "then nothing");

		gui::WindowBase* w3 = f.find("TestWindow3");
		if (!CHECK(w3 != nullptr, "full: finds a window"))
			return;
		const auto before = f.pixels;
		w3->setAfterRenderCallback([&f](gui::WindowBase*, const gui::Rect&, const gui::Rect&) {
			f.pixels[0] ^= 0xff;
		});
		CHECK(f.frame() == whole && f.pixels != before, "the callback draws outside the window");
		w3->setAfterRenderCallback(nullptr);
		CHECK(f.frame() == whole && f.pixels == before, "removing the callback restores every pixel");
		CHECK(f.frame() == 0, "then nothing");

		// a device render() the renderer did not set damage for
		f.device.setKeepFrame(false);
		f.device.setKeepFrame(true, kBackground[0], kBackground[1], kBackground[2], kBackground[3]);
		CHECK(f.frame() == whole, "turning keep on again paints everything");

		// the cursor drawn after render() is painted over the next frame
		f.system.setShowCursor(true);
		f.system.handle_event(mouseMove(600.f, 600.f));
		f.frame();
		f.system.handle_event(mouseMove(300.f, 300.f));
		const size_t moved = f.frame();
		printf("[cursor] moved: %zu pixels\n", moved);
		CHECK(moved > 0 && moved < whole / 10, "a moving cursor repaints around where it was");
	}

	// A stripe under the left bevel should appear closer to the edge.
	// Alpha blending alone cannot bring its colour to that pixel.
	void test_glass()
	{
		Fixture f(true, gui::System::DrawCacheOn, 1.f, 1.f, "glass");
		if (!CHECK(f.loaded, "glass: loads the gallery"))
			return;
		f.stillGallery();
		f.system.setShowCursor(false);
		f.frame();
		f.frame();
		const auto fallback = f.pixels;
		std::vector<uint8_t> stripe(kWidth * 4, 0);
		for (unsigned x = 0; x < kWidth; ++x)
		{
			stripe[4 * x] = x >= 32 && x < 41 ? 255 : 0;
			stripe[4 * x + 1] = x == 26 ? 255 : 0;
			stripe[4 * x + 3] = 255;
		}
		const auto scene = f.renderer.createTexture(stripe.data(), stripe.size(), kWidth, 1, gui::Texture::PF_RGBA8888);
		f.renderer.setGlassBackdrop(scene, true);
		const size_t whole = (size_t)kWidth * kHeight;
		CHECK(f.frame() == whole, "adding a backdrop repaints the whole frame");
		// The target stores BGRA. x=12 is two units inside the window.
		auto red = [&](unsigned x, unsigned y = 200) { return f.pixels[(y * kWidth + x) * 4 + 2]; };
		const int refracted = red(12);

		// Isolate refraction from the reflected backdrop and tint.
		f.renderer.setGlassReflection(0.f);
		// Halfway across the bevel, the lens picks up a thin green line six units away.
		f.renderer.setGlassSettings(0.f, 0.f, 1.f);
		f.frame();
		auto green = [&](unsigned x) { return f.pixels[(100 * kWidth + x) * 4 + 1]; };
		CHECK(green(20) > 230 && green(30) < 10, "the shoulder bends light while the centre stays flat");
		CHECK(red(150, 10) > red(339) + 40 && red(150, 439) > red(339) + 40, "highlights on opposing edges");
		f.renderer.setGlassSettings(0.f, 0.f, 0.f);
		f.frame();
		CHECK(green(20) < 15 && green(26) > 230, "zero refraction leaves the line in place");
		f.renderer.setGlassSettings(1.f, 1.f, 1.f);
		f.renderer.setGlassReflection(0.55f);
		f.renderer.setGlassBackdrop(scene);
		CHECK(f.frame() == whole && red(0) == kBackground[0], "the host can draw its own background");
		// The host background changes the blend. The stripe still adds
		// red to the otherwise neutral bevel.
		const int blue = f.pixels[(200 * kWidth + 12) * 4];
		CHECK(red(12) - blue > 75, "the lens still samples the scene");
		f.renderer.setGlassBackdrop(scene, true);
		f.frame();
		CHECK(f.frame() == 0, "a static glass scene needs no repaint");
		const auto original = f.pixels;
		f.renderer.setGlassReflection(0.55f);
		CHECK(f.frame() == 0, "unchanged reflection preserves the cached frame");
		f.renderer.setGlassReflection(1.f);
		CHECK(f.frame() == whole && f.pixels != original, "changing reflection updates the glass");
		f.renderer.setGlassReflection(0.55f);
		CHECK(f.frame() == whole && f.pixels == original, "restoring reflection reproduces the frame");

		auto* window = f.find("TestWindow");
		if (!CHECK(window != nullptr, "glass: finds the first window"))
			return;
		const gui::point start = window->getPosition();
		window->setPosition(start + gui::point(0.f, 45.f));
		const auto moved = f.frame();
		CHECK(moved > 0 && moved < whole, "moving glass damages only part of the scene");
		CHECK(red(12, 30) == 0 && red(36, 30) == 255, "the backdrop stays in screen space");
		window->setPosition(start);
		f.frame();
		CHECK(f.pixels == original, "returning the window restores its refraction");

		for (unsigned x = 32; x < 41; ++x)
			stripe[4 * x] = 0;
		f.renderer.updateTexture(scene, stripe.data(), stripe.size(), kWidth, 1, gui::Texture::PF_RGBA8888);
		CHECK(f.frame() == whole, "updating the scene repaints the whole frame");
		CHECK(refracted - red(12) > 75, "the bevel brings the red stripe to x=12");
		// The green bar starts at x=366. Only a displaced lookup can
		// bring it to x=352 on the front window's left edge.
		auto* bar = f.find("TestImageBar");
		if (!CHECK(bar != nullptr, "glass: finds the lower window's bar"))
			return;
		window->rise();
		window->setPosition(gui::point(350.f, 10.f));
		f.frame();
		const auto stacked = f.pixels;
		CHECK(f.frame() == 0, "a static overlap needs no repaint");

		f.renderer.setGlassSettings(0.f, 1.f, 1.f);
		CHECK(f.frame() == whole && f.pixels != stacked, "changing the tint updates cached windows");
		f.renderer.setGlassSettings(1.f, 0.f, 1.f);
		CHECK(f.frame() == whole && f.pixels != stacked, "zero blur sharpens the overlap");
		f.renderer.setGlassSettings(1.f, 1.f, 0.f);
		CHECK(f.frame() == whole && f.pixels != stacked, "zero refraction removes the bend");
		const auto noBend = f.pixels;
		f.renderer.setGlassSettings(1.f, 0.f, 0.f);
		CHECK(f.frame() == whole && f.pixels != noBend, "blur stays adjustable without refraction");
		f.renderer.setGlassSettings(1.f, 1.f, 1.f);
		CHECK(f.frame() == whole && f.pixels == stacked, "reset restores the original glass");
		f.renderer.setGlassSettings(1.f, 1.f, 1.f);
		CHECK(f.frame() == 0, "unchanged glass settings preserve the cached frame");
		bar->setVisible(false);
		f.frame();
		const size_t edge = (204 * kWidth + 352) * 4;
		CHECK(stacked[edge + 2] + 55 < f.pixels[edge + 2], "the front lens refracts the lower bar");
		bar->setVisible(true);
		f.frame();
		CHECK(f.pixels == stacked, "restoring the lower bar reproduces the overlap without feedback");
		window->setPosition(start);
		f.renderer.setGlassBackdrop(nullptr);
		f.frame();
		CHECK(f.pixels == fallback, "removing the backdrop restores the translucent skin");
	}

	// The backdrop is black. Draw stripes after the frame but before the
	// controls, so only a fresh snapshot of the UI can supply their red.
	void test_glass_controls()
	{
		Fixture f(true, gui::System::DrawCacheOn, 1.f, 1.f, "glass");
		auto* label = f.find("LabelRight");
		if (!CHECK(f.loaded && label, "glass controls: loads the gallery"))
			return;
		f.stillGallery();
		f.system.setShowCursor(false);
		const uint8_t black[] = { 0, 0, 0, 255 };
		f.renderer.setGlassBackdrop(f.renderer.createTexture(black, sizeof(black), 1, 1, gui::Texture::PF_RGBA8888), true);
		label->setAfterRenderCallback([&f](gui::WindowBase*, const gui::Rect&, const gui::Rect&) {
			const gui::Color red(1.f, 0.f, 0.f, 1.f);
			f.renderer.immediateFill(gui::Rect(37.f, 104.f, 47.f, 136.f), red);
			// A blue stripe outside the left edge can only enter by reflection.
			f.renderer.immediateFill(gui::Rect(21.f, 110.f, 25.f, 130.f), gui::Color(0.f, 0.f, 1.f, 1.f));
			f.renderer.immediateFill(gui::Rect(106.f, 280.f, 116.f, 304.f), red);
			f.renderer.immediateFill(gui::Rect(30.f, 166.f, 36.f, 184.f), red);
		});
		f.renderer.setGlassReflection(0.f);
		auto pixel = [&](unsigned x, unsigned y, unsigned channel) { return f.pixels[(y * kWidth + x) * 4 + channel]; };
		f.renderer.setGlassSettings(0.f, 0.f, 0.f);
		f.frame();
		const int edgeBlue = pixel(28, 120, 0);
		const int centreBlue = pixel(60, 120, 0);
		f.renderer.setGlassReflection(1.f);
		f.frame();
		CHECK(pixel(28, 120, 0) > edgeBlue + 80, "a glass button mirrors the blue stripe outside its edge");
		CHECK(pixel(60, 120, 0) == centreBlue, "the reflection leaves the flat centre clear");
		f.renderer.setGlassReflection(0.f);
		f.frame();
		CHECK(pixel(28, 120, 0) == edgeBlue, "zero reflection removes the mirrored stripe");
		const int button = pixel(28, 120, 2);
		const int edit = pixel(102, 292, 2);
		const int box = pixel(28, 175, 2);
		// Above the track, the thumb's top edge should bend blue upwards.
		const int thumb = pixel(474, 72, 0);
		f.renderer.setGlassSettings(0.f, 0.f, 1.f);
		f.frame();
		CHECK(pixel(28, 120, 2) > button + 100, "a button bends the stripe underneath it");
		CHECK(pixel(102, 292, 2) > edit + 100, "an edit box bends the stripe underneath it");
		CHECK(pixel(28, 175, 2) > box + 100, "a checkbox bends the stripe underneath it");
		CHECK(pixel(474, 72, 0) > thumb + 70, "a slider thumb refracts its own blue track");
		label->setAfterRenderCallback(nullptr);
		f.frame();
		CHECK(pixel(28, 120, 2) == button && pixel(102, 292, 2) == edit, "removing the stripes updates cached lenses");
	}

	// Hide the cursor and move it without triggering hover events, so
	// only the light can change the pixels on this flat backdrop.
	void test_glass_motion()
	{
		Pair p(2.f, 2.f, "glass");
		if (!CHECK(p.loaded() && p.full.find("TestWindow") && p.kept.find("TestWindow"), "glass motion: loads the first window"))
			return;
		p.both([](Fixture& f) {
			f.stillGallery();
			f.system.setShowCursor(false);
			for (const auto& child : f.system.getRootWindow().getChildren())
				if (child->getName() != "TestWindow")
					child->setVisible(false);
			const uint8_t scene[] = { 24, 24, 24, 255 };
			f.renderer.setGlassBackdrop(f.renderer.createTexture(scene, sizeof(scene), 1, 1, gui::Texture::PF_RGBA8888), true);
			f.renderer.setGlassReflection(1.f);
			f.renderer.setOriginalSize(f.renderer.getViewportSize());
			f.system.getCursor().setPosition(gui::point(60.f, 10.f));
		});
		p.frame("glass light at left");
		p.frame("glass at rest");
		auto& f = p.kept;
		const size_t painted = f.painted;
		p.frame("stationary light");
		CHECK(f.painted == painted, "stationary glass and pointer skip repaint");

		// Sample the top six GUI units of the rim in the 2x target.
		auto rim = [&](unsigned x) {
			int light = 0;
			for (unsigned y = 20; y < 32; ++y)
				light += f.pixels[(y * f.width + 2 * x) * 4 + 2];
			return light;
		};
		const int left = rim(60), right = rim(280);
		const size_t centre = (180 * f.width + 340) * 4;
		const auto centreRed = f.pixels[centre + 2];
		p.both([](Fixture& stage) { stage.system.getCursor().setPosition(gui::point(280.f, 10.f)); });
		p.frame("glass light at right");
		CHECK(f.system.lastDrawChanged() && f.painted > painted && f.painted - painted < (size_t)f.width * f.height,
			"a hidden pointer still updates the affected glass region");
		CHECK(rim(60) + 8 < left && rim(280) > right + 8, "the glint follows the pointer and clears its old location");
		CHECK(f.pixels[centre + 2] == centreRed, "the glint leaves the flat centre unchanged");

		// Move the window and pointer together over the same solid colour.
		// A screen-space light changes the rim even at the same grab point.
		std::vector<int> stationary;
		for (unsigned x = 40; x < 300; ++x)
			stationary.push_back(rim(x));
		p.both([](Fixture& stage) {
			stage.find("TestWindow")->setPosition(gui::point(280.f, 10.f));
			stage.system.getCursor().setPosition(gui::point(550.f, 10.f));
		});
		p.frame("glass moves under the light");
		bool shifted = false;
		for (unsigned x = 40; x < 300; ++x)
			shifted |= std::abs(rim(x + 270) - stationary[x - 40]) > 8;
		CHECK(shifted, "moving the glass changes the light along its rim");

		p.both([](Fixture& stage) { stage.renderer.setGlassReflection(0.f); });
		p.frame("glass light off");
		const auto off = f.pixels;
		p.both([](Fixture& stage) { stage.system.getCursor().setPosition(gui::point(330.f, 10.f)); });
		p.frame("pointer moves with reflections off");
		CHECK(f.pixels == off && !f.system.lastDrawChanged(), "zero reflection disables pointer lighting");
		CHECK(p.differ == 0, "moving glass lights match a full redraw at 2x");
	}

	void test_glass_damage()
	{
		Pair p(1.5f, 1.5f, "glass");
		if (!CHECK(p.loaded(), "glass damage: loads the gallery twice"))
			return;
		p.both([](Fixture& f) {
			f.stillGallery();
			f.system.setShowCursor(false);
			const uint8_t scene[] = { 16, 32, 60, 255, 180, 160, 70, 255 };
			f.renderer.setGlassBackdrop(f.renderer.createTexture(scene, sizeof(scene), 2, 1, gui::Texture::PF_RGBA8888), true);
		});
		p.frame("glass");
		for (int i = 0; i < 5; ++i)
		{
			p.both([i](Fixture& f) {
				auto* slider = dynamic_cast<gui::Slider*>(f.find("TestSlider"));
				if (CHECK(slider, "glass damage: finds the slider"))
					slider->setScrollPosition(i * 0.25f);
				if (auto* button = f.find("TestButton"))
					button->setTranslate(gui::point(i * 12.5f, i * 6.5f));
			});
			p.frame("moving thumb and button");
		}
		p.both([](Fixture& f) {
			if (auto* w = f.find("TestWindow2"))
				w->setPosition(gui::point(205.5f, 30.f));
		});
		p.frame("overlap");
		p.both([](Fixture& f) {
			if (auto* w = f.find("TestWindow2"))
				w->setVisible(false);
		});
		p.frame("uncover");
		CHECK(!p.differ, "glass regions match a full redraw after movement, clipping and overlap");
	}

	// A frame may be skipped (System::draw returns false) while no track
	// runs, and while the only track is on a hidden window.
	void test_hidden_track()
	{
		Fixture f(true, gui::System::DrawCacheOn);
		if (!CHECK(f.loaded, "track: loads the gallery"))
			return;
		f.stillGallery();
		f.system.setShowCursor(false);
		f.frame();
		f.frame();
		f.system.tick(0.016f);
		CHECK(!f.system.draw(), "with no track, a still frame is unchanged");
		f.system.render();

		// a gallery window that draws, hidden, with a track that would move it
		gui::WindowBase* w = f.find("TestWindow3");
		if (!CHECK(w != nullptr, "track: finds a window"))
			return;
		w->setVisible(false);
		f.frame();
		f.frame();

		gui::Animator& a = f.system.animator();
		gui::AnimOptions forever;
		forever.repeats = 0;
		const gui::PropId pos = gui::PropertyTable::instance().find(*w, "Pos");
		const gui::point from = w->getPosition();
		gui::AnimHandle h = a.animateTo(*w, pos, gui::StyleValue::of(gui::point(from.x + 40.f, from.y)), 1.f, gui::Easing::linear(), forever);
		if (!CHECK(a.isRunning(h), "track: the window's position animates"))
			return;
		f.system.tick(0.016f);
		CHECK(a.stats().paused == 1 && a.stats().writes == 0, "a track on a hidden window waits");
		CHECK(!f.system.draw(), "and keeps no frame from being skipped");
		f.system.render();

		w->setVisible(true);
		f.frame();
		f.system.tick(0.016f);
		CHECK(a.stats().writes == 1, "shown, the track writes");
		CHECK(f.system.draw(), "and the frame changes");
		f.system.render();
	}

	// Why the still gallery has the batches it has: each one starts where
	// the texture or the blend changes (or after a callback). The cache
	// gives the same batches as building every window, and a still frame
	// keeps them.
	void test_batches()
	{
		Fixture off(false, gui::System::DrawCacheOff), on(true, gui::System::DrawCacheOn);
		if (!CHECK(off.loaded && on.loaded, "batches: loads the gallery"))
			return;
		for (Fixture* f : { &off, &on })
		{
			f->stillGallery();
			f->system.setShowCursor(false);
			for (int i = 0; i < 3; ++i)
				f->frame();
		}
		const gui::Renderer& r = on.renderer;
		CHECK(r.batchCount() == off.renderer.batchCount() && r.quadCount() == off.renderer.quadCount(),
			"the cache gives the same batches and quads as building every window");

		size_t texture = 0, blend = 0, callback = 0, other = 0;
		// glyph pages are one byte of coverage; images are colour
		size_t kindChanges = 0;
		const auto glyphs = [](const gui::Texture* t) { return t && t->getPixelFormat() == gui::Texture::PF_A8; };
		std::set<const gui::Texture*> textures, glyphPages;
		const gui::Batches& b = r.batches();
		for (size_t i = 0; i < r.batchCount(); ++i)
		{
			textures.insert(b[i].texture);
			if (glyphs(b[i].texture))
				glyphPages.insert(b[i].texture);
			if (!i)
				continue;
			if (glyphs(b[i].texture) != glyphs(b[i - 1].texture))
				++kindChanges;
			if (b[i - 1].callbackInfo.afterRenderCallback)
				++callback;
			else if (b[i].texture != b[i - 1].texture)
				++texture;
			else if (b[i].isAdditiveBlend != b[i - 1].isAdditiveBlend)
				++blend;
			else
				++other;
		}
		CHECK(texture + blend + callback + other + 1 == r.batchCount(), "every batch break has a reason");
		CHECK(other == 0, "no batch breaks for any other reason");
		printf("[batches] %zu quads in %zu batches, %zu textures (%zu glyph pages): a new batch at %zu texture changes "
			"(%zu between images and glyphs), %zu blend changes, %zu callbacks, %zu other\n",
			r.quadCount(), r.batchCount(), textures.size(), glyphPages.size(), texture, kindChanges, blend, callback, other);

		const size_t batches = r.batchCount();
		CHECK(on.frame() == 0 && r.batchCount() == batches, "a still frame keeps its batches");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: frame_damage_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_same_pixels(1.f, 1.f);
	// more pixels than GUI units: snapping to whole units at 1.5 pixels
	// each, and a HiDPI framebuffer snapping to its own pixels
	test_same_pixels(1.5f, 1.f);
	test_same_pixels(2.f, 2.f);
	test_full_repaints();
	test_glass();
	test_glass_controls();
	test_glass_motion();
	test_glass_damage();
	test_hidden_track();
	test_batches();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
