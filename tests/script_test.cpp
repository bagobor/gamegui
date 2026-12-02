// Headless check of the Luau script bindings: builds a gui::System on a
// render device that draws nothing, loads the sample layout with its scripts,
// drives a few frames and input events, and runs assertions written in Luau.
// Any error the library logs fails the test.

#include "guilib.h"
#include "src/menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	struct NullTexture : gui::Texture
	{
		explicit NullTexture(gui::RenderDevice& owner) : gui::Texture(owner)
		{
			m_size = gui::Size(256.f, 256.f);
			m_format = PF_RGBA8888;
		}

		void update(const void*, size_t, unsigned int width, unsigned int height, PixelFormat format) override
		{
			m_size = gui::Size((float)width, (float)height);
			m_format = format;
		}
	};

	struct NullDevice : gui::RenderDevice
	{
		NullDevice()
		{
			viewport.x = 0; viewport.y = 0; viewport.w = 1024; viewport.h = 768;
		}

		gui::TexturePtr createTexture(const void* data, size_t size, unsigned int width, unsigned int height, gui::Texture::PixelFormat format) override
		{
			gui::TexturePtr t = std::make_shared<NullTexture>(*this);
			t->update(data, size, width, height, format);
			return t;
		}

		gui::TexturePtr createTexture(const std::string&) override
		{
			return std::make_shared<NullTexture>(*this);
		}

		void renderImmediate(const gui::QuadInfo&, gui::Texture*, bool) override {}
		void render(const gui::Batches& batches, const gui::Quads& quads, size_t num_batches, gui::Size) override
		{
			drawn.clear();
			for (size_t b = 0; b < num_batches; ++b)
				for (size_t q = 0; q < batches[b].numQuads; ++q)
					drawn.push_back(quads[batches[b].startQuad + q]);
		}

		// the quads of the last frame
		std::vector<gui::QuadInfo> drawn;
	};

	struct DiskFilesystem : gui::filesystem
	{
		explicit DiskFilesystem(const std::string& root)
		{
			m_roots.push_back(root);
		}

		// The data files name each other with Windows separators.
		std::string resolve(std::string filename)
		{
			for (char& c : filename)
				if (c == '\\') c = '/';
			return get_root_dir(0) + filename;
		}

		bool read(const std::string& filename, std::string& out)
		{
			FILE* fp = fopen(resolve(filename).c_str(), "rb");
			if (!fp) return false;
			char buffer[4096];
			size_t n;
			while ((n = fread(buffer, 1, sizeof(buffer), fp)) > 0)
				out.append(buffer, n);
			fclose(fp);
			return true;
		}

		std::string load_text(const std::string& filename) override
		{
			std::string out;
			read(filename, out);
			return out;
		}

		gui::data_ptr load_binary(const std::string& filename) override
		{
			std::string bytes;
			if (!read(filename, bytes) || bytes.empty())
				return gui::data_ptr();

			gui::data_ptr out(new gui::data);
			out->ptr = new char[bytes.size()];
			out->size = bytes.size();
			memcpy(out->ptr, bytes.data(), bytes.size());
			return out;
		}
	};

	struct CollectingLog : gui::log
	{
		std::vector<std::string> errors;
		std::vector<std::string> messages;

		void write(level l, const std::string& msg) override
		{
			if (l >= error)
			{
				errors.push_back(msg);
				printf("[error] %s\n", msg.c_str());
			}
			else if (l != system)
			{
				messages.push_back(msg);
				printf("[log] %s\n", msg.c_str());
			}
		}
	};

	// Assertions on what scripts see. 'this' is the window the chunk runs for.
	const char* const s_checks = R"lua(
		assert(this ~= nil, "'this' is not set")
		assert(this.name == "TestWindow", "bound property on 'this'")
		assert(gui ~= nil and render ~= nil and log ~= nil, "globals")

		-- script-defined fields live on the window, next to the bound members
		assert(this.script_value == nil)
		this.script_value = 42
		this.script_table = { greeting = "hello" }
		assert(this.script_value == 42 and this.script_table.greeting == "hello")
		this.visible = false
		assert(this.visible == false, "bound property is still a property")
		this.visible = true

		-- windows come back as their real class, no cast needed
		local edit = this:find("TestSubWindow.TestSubEditWindow")
		assert(edit ~= nil, "find")
		assert(edit.password == true, "Editbox member through a BaseWindow pointer")
		edit.text = "typed by a script"
		assert(to_editbox(edit).text == "typed by a script")
		assert(edit.parent.name == "TestSubWindow")
		assert(edit.parent.parent.script_value == 42, "same window, same fields")

		-- value types and enumerators
		local r = Rect(1, 2, 30, 40)
		assert(r.width == 29 and r.height == 38)
		local p = Point(3, 4)
		assert(p.x == 3 and p.y == 4)
		assert(EventArgs.Up ~= nil and EventArgs.Down ~= nil and EventArgs.Up ~= EventArgs.Down)
		assert(EventArgs.Left ~= nil and Font.LeftAligned ~= nil and Button.Normal ~= nil)
		assert(Image.Stretch ~= nil)

		-- scripts may hang their own fields on value objects too
		r.note = "mine"
		assert(r.note == "mine" and Rect(0, 0, 1, 1).note == nil)
		render:drawText(gui:getWindowManager():getFont("default"), "text", r, r, Font.LeftAligned, Color(1, 0, 1, 1))

		-- text effects: none by default, set from XML or from scripts
		local plain = this:find("LabelLeft")
		assert(plain.textOutlineColor.a == 0 and plain.textGlowColor.a == 0 and plain.textShadowColor.a == 0, "no effects by default")
		local glow = gui:find("TextEffects.FxGlow")
		assert(glow ~= nil and glow.textGlowSize == 5 and glow.textGlowColor.b == 1, "glow from XML")
		local shadow = gui:find("TextEffects.FxShadow")
		assert(shadow.textShadowOffset.x == 3 and shadow.textShadowOffset.y == 3 and shadow.textShadowSoftness == 2, "shadow from XML")
		assert(gui:find("TextEffects.FxOutline").textOutlineWidth == 1.5, "outline from XML")
		plain.textOutlineColor = Color(0, 0, 0, 1)
		plain.textOutlineWidth = 2
		plain.textShadowColor = Color(0, 0, 0, 0.5)
		plain.textShadowOffset = Point(1.5, 2)
		plain.textShadowSoftness = 3
		assert(plain.textOutlineColor.a == 1 and plain.textOutlineWidth == 2, "outline from a script")
		assert(plain.textShadowOffset.x == 1.5 and plain.textShadowOffset.y == 2 and plain.textShadowSoftness == 3, "shadow from a script")

		-- text effects as a value, for render:drawText
		local fx = TextEffects()
		assert(not fx:any() and fx:extent() == 0, "a new TextEffects draws nothing")
		fx.outlineColor = Color(0, 0, 0, 1)
		fx.outlineWidth = 1.5
		fx.shadowColor = Color(0, 0, 0, 0.5)
		fx.shadowOffset = Point(2, -1)
		assert(fx:any() and fx.outlineWidth == 1.5 and fx.outlineColor.a == 1 and fx.shadowOffset.y == -1, "TextEffects fields")
		assert(fx:extent() == 1.5 + 1.5 + 2, "extent: outline, default softness, largest offset")
		local copy = TextEffects(fx)
		copy.outlineWidth = 3
		local colour = fx.outlineColor
		colour.a = 0.25
		assert(fx.outlineWidth == 1.5 and fx.outlineColor.a == 1, "copies and colours are separate values")

		-- a window's effects come back as a copy, and can be set all at once
		local all = gui:find("TextEffects.FxAll").textEffects
		assert(all.outlineWidth == 1 and all.glowSize == 4 and all.shadowSoftness == 2.5 and all.shadowOffset.y == 3, "a window's effects")
		all.glowSize = 2
		assert(gui:find("TextEffects.FxAll").textGlowSize == 4, "textEffects is a copy")
		local outlined = gui:find("TextEffects.FxOutline")
		local saved = outlined.textEffects
		outlined.textEffects = fx
		assert(outlined.textOutlineWidth == 1.5 and outlined.textShadowOffset.x == 2, "textEffects sets them all")
		outlined.textEffects = saved
		assert(outlined.textShadowColor.a == 0 and outlined.textOutlineWidth == 1.5, "and puts them back")

		-- render:drawText draws them: the first draw with effects makes the
		-- font's distance fields for those glyphs (nothing has drawn this font
		-- with effects yet); nil or effects that draw nothing make none
		local big = gui:getWindowManager():getFont("bigdefault")
		local wide = Rect(0, 0, 400, 40)
		local word = "Shield"
		render:drawText(big, word, wide, wide, Font.LeftAligned, Color(1, 1, 1, 1), nil)
		local plainBytes = gui:memoryStats().fonts.bytes
		render:drawText(big, word, wide, wide, Font.LeftAligned, Color(1, 1, 1, 1), TextEffects())
		render:drawText(big, word, wide, wide, Font.LeftAligned, Color(1, 1, 1, 1))
		assert(gui:memoryStats().fonts.bytes == plainBytes, "no fields without effects")
		render:drawText(big, word, wide, wide, Font.LeftAligned, Color(1, 1, 1, 1), fx)
		assert(gui:memoryStats().fonts.bytes > plainBytes, "render:drawText draws effects")

		-- memory statistics reach scripts
		local mem = gui:memoryStats()
		assert(mem.fonts.count > 0 and mem.fonts.bytes > 0, "font memory")
		assert(mem.imagesets.count > 0 and mem.imagesets.bytes > 0, "imageset memory")
		assert(mem.textures.count > 0 and mem.scriptBytes > 0)
		assert(mem.total == mem.textures.bytes + mem.cachedTextures.bytes + mem.fonts.bytes
			+ mem.imagesets.bytes + mem.scriptBytes, "total")

		log:msg("script checks passed")
	)lua";

	// What System::getMemoryStats() must report for the loaded sample.
	// The standard libraries and the bindings are locked; scripts share one
	// environment in which they may add globals but not replace built-in ones.
	int checkSandbox(gui::System& system)
	{
		int failures = 0;
		gui::ScriptSystem& scripts = system.getScriptSystem();
		if (!scripts.isSandboxed())
		{
			printf("FAIL: the GUI's own Lua state is not sandboxed\n");
			return 1;
		}

		// Each of these must fail, and must leave the built-in as it was.
		const char* const refused[] = {
			"string.upper = nil",
			"math = nil",
			"gui = nil",
			"FrameWindow = {}",
			"_G.print = nil",
			"rawset(_G, 'print', nil)",
			"setmetatable(_G, nil)",
			"getmetatable('').__index = {}",
			"rawset = nil",
			"_G = nil; _G.print = nil",
		};
		for (const char* chunk : refused)
		{
			if (scripts.ExecuteString(chunk, "sandbox_refused"))
			{
				printf("FAIL: the sandbox allowed: %s\n", chunk);
				++failures;
			}
		}

		// Clearing _G must not uncover anything that can hide a built-in.
		scripts.ExecuteString("_G = nil", "sandbox_clear_g");
		if (scripts.ExecuteString("rawset(_G, 'print', nil)", "sandbox_refused"))
		{
			printf("FAIL: rawset hid a built-in after _G was cleared\n");
			++failures;
		}
		{
			lua_State* S = scripts.getLuaState();
			gui::pushScriptEnvironment(S);
			lua_pushvalue(S, -1);
			lua_rawsetfield(S, -2, "_G");
			lua_pop(S, 1);
		}

		const char* const allowed =
			"assert(getfenv == nil and setfenv == nil, 'getfenv and setfenv are removed')\n"
			"assert(string.upper('a') == 'A' and type(math.max) == 'function' and gui ~= nil)\n"
			"assert(print ~= nil and getmetatable('').__index == string)\n"
			"assert(getmetatable(gui) == false and getmetatable(FrameWindow) == false, 'binding metatables are hidden')\n"
			"assert(getmetatable(gui:find('TestWindow')) == false, 'window metatables are hidden')\n"
			"SandboxProbe = { n = 1 }\n"
			"local t = {} rawset(t, 'a', 1) assert(t.a == 1)\n"
			"rawset(_G, 'SandboxRaw', 2)\n";
		if (!scripts.ExecuteString(allowed, "sandbox_allowed"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}

		// Globals a script adds are seen by every later script and handler.
		if (!scripts.ExecuteString("assert(SandboxProbe.n == 1 and SandboxRaw == 2)", "sandbox_shared"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}

		// A bound property is read when a function runs, not when it was loaded
		// (as an event handler defined once in a script file and called often).
		if (!scripts.ExecuteString("function SandboxReadCursor() return gui.cursor.position.x end", "sandbox_live"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}
		const std::string readCursor = "SandboxCursorX = SandboxReadCursor()";
		lua_State* L = scripts.getLuaState();
		for (int x : { 10, 20 })
		{
			system.getCursor().setPosition(gui::point(float(x), 5.f));
			if (!scripts.ExecuteString(readCursor, "sandbox_live"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
				break;
			}
			gui::pushScriptEnvironment(L);
			lua_getfield(L, -1, "SandboxCursorX");
			const double seen = lua_tonumber(L, -1);
			lua_pop(L, 2);
			const double expected = system.getCursor().getPosition().x;
			if (seen != expected)
			{
				printf("FAIL: gui.cursor.position.x read %g, the cursor is at %g\n", seen, expected);
				++failures;
			}
		}
		return failures;
	}

	int checkMemoryStats(gui::System& system)
	{
		int failures = 0;
		auto fail = [&](const char* what) { printf("FAIL: memory stats: %s\n", what); ++failures; };
		const gui::MemoryStats mem = system.getMemoryStats();
		printf("[memory] textures %zu (%zu bytes), cached %zu, fonts %zu (%zu bytes), imagesets %zu (%zu bytes), script %zu bytes, total %zu\n",
			mem.textures.count, mem.textures.bytes, mem.cachedTextures.count, mem.fonts.count, mem.fonts.bytes,
			mem.imagesets.count, mem.imagesets.bytes, mem.scriptBytes, mem.total());

		// NullDevice file textures are 256x256 RGBA
		if (mem.textures.count == 0 || mem.textures.bytes != mem.textures.count * 256 * 256 * 4)
			fail("file textures");
		// the sample uses default, smalldefault and bigdefault, each once
		if (mem.fonts.count < 3)
			fail("font count");
		// every font has at least one glyph atlas texture and its font file
		if (mem.fonts.bytes < mem.fonts.count * 64 * 1024)
			fail("font bytes");
		if (mem.imagesets.count == 0 || mem.imagesets.bytes == 0)
			fail("imagesets");
		if (mem.scriptBytes == 0)
			fail("script heap");
		if (mem.total() != mem.textures.bytes + mem.cachedTextures.bytes + mem.fonts.bytes + mem.imagesets.bytes + mem.scriptBytes)
			fail("total");

		// fonts are counted once each, however many names they are registered under
		gui::Font* font = system.getWindowManager().getFont("default");
		if (!font || font->memoryUsage() > mem.fonts.bytes)
			fail("default font");

		// Distance fields are made the first time text is drawn with effects,
		// once, and counted with the font. No window draws this font with any.
		gui::Font* small = system.getWindowManager().getFont("smalldefault");
		if (!small || small->getEffectReach() <= 0.f)
			fail("effect reach of a FreeType font");
		else
		{
			gui::TextEffects effects;
			effects.outlineColor = gui::Color(0.f, 0.f, 0.f, 1.f);
			const gui::Rect area(0.f, 0.f, 200.f, 40.f);
			const size_t before = small->memoryUsage();
			small->drawText("fields", area, 1.f, area, gui::LeftAligned, gui::ColorRect(gui::Color(1.f, 1.f, 1.f, 1.f)), 1.f, 1.f);
			if (small->memoryUsage() != before)
				fail("text without effects made fields");
			small->drawText("fields", area, 1.f, area, gui::LeftAligned, gui::ColorRect(gui::Color(1.f, 1.f, 1.f, 1.f)), 1.f, 1.f, &effects);
			const size_t with_fields = small->memoryUsage();
			if (with_fields <= before)
				fail("distance fields are not counted");
			small->drawText("fields", area, 1.f, area, gui::LeftAligned, gui::ColorRect(gui::Color(1.f, 1.f, 1.f, 1.f)), 1.f, 1.f, &effects);
			if (small->memoryUsage() != with_fields)
				fail("distance fields were made twice");
			printf("[memory] smalldefault %zu bytes, %zu with distance fields\n", before, with_fields);
		}
		return failures;
	}

	// The area the quads of one image cover, and where their edges fall.
	struct Drawn
	{
		size_t count = 0;
		float left = 1.e9f, top = 1.e9f, right = -1.e9f, bottom = -1.e9f;
		std::vector<float> xs, ys;

		static void note(std::vector<float>& edges, float v)
		{
			for (float e : edges)
				if (std::fabs(e - v) < 0.05f)
					return;
			edges.push_back(v);
		}
		bool hasX(float v) const { for (float e : xs) if (std::fabs(e - v) < 0.05f) return true; return false; }
		bool hasY(float v) const { for (float e : ys) if (std::fabs(e - v) < 0.05f) return true; return false; }
	};

	// the quads of the frame the device drew last
	Drawn collectDrawn(const NullDevice& device)
	{
		Drawn d;
		d.count = device.drawn.size();
		for (const gui::QuadInfo& q : device.drawn)
		{
			d.left = (std::min)(d.left, q.positions[0].x);
			d.top = (std::min)(d.top, q.positions[0].y);
			d.right = (std::max)(d.right, q.positions[3].x);
			d.bottom = (std::max)(d.bottom, q.positions[3].y);
			Drawn::note(d.xs, q.positions[0].x);
			Drawn::note(d.xs, q.positions[3].x);
			Drawn::note(d.ys, q.positions[0].y);
			Drawn::note(d.ys, q.positions[3].y);
		}
		return d;
	}

	Drawn drawImage(gui::Renderer& renderer, NullDevice& device, const gui::Image& image, const gui::Rect& dest, const gui::Rect& clip)
	{
		renderer.beginBatching();
		renderer.draw(image, dest, 1.f, clip, gui::ColorRect(gui::Color(1.f, 1.f, 1.f, 1.f)), gui::ImageOps::Stretch, gui::ImageOps::Stretch);
		renderer.endBatching();
		renderer.doRender();
		return collectDrawn(device);
	}

	// The default skin is made of distance field layers. A sliced layer keeps
	// its corners when the image is stretched, and an image with a bleed may
	// draw its shadow past the rect it is given, inside the bleed clip only.
	// true if one of the image's distance field layers has a shadow
	bool castsShadow(const gui::Image& image)
	{
		for (size_t i = 0; i < image.count(); ++i)
		{
			const gui::RenderImageInfo info = image.getRenderInfo(i);
			if (info.field && info.field->m_effects.hasShadow())
				return true;
		}
		return false;
	}

	int checkFieldSkin(gui::System& system, NullDevice& device)
	{
		int failures = 0;
		auto fail = [&](const char* what) { printf("FAIL: field skin: %s\n", what); ++failures; };
		gui::Renderer& renderer = system.getRenderer();
		const gui::Rect everything(-10000.f, -10000.f, 10000.f, 10000.f);

		gui::ImagesetPtr skin = system.getWindowManager().loadImageset("");
		if (!skin || skin->GetName() != "material")
		{
			fail("the default imageset is not 'material'");
			return failures;
		}

		// A button: a circle sliced at 24, so a pill at any height up to 48. In a rect 24
		// high its ends shrink to 12 units. It stands above its panel: the shape
		// is drawn twice, its shadow first, and the shadow bleeds 2 units to the
		// sides, 1 up and 3 down.
		const gui::Image* button = skin->GetImage("ButtonMiddleNormal");
		if (!button || !button->hasFieldLayers() || !button->hasBleed())
			fail("ButtonMiddleNormal is not a field image with a bleed");
		else
		{
			const gui::Rect saved = renderer.getBleedClip();
			renderer.setBleedClip(everything);
			const gui::Rect dest(100.f, 100.f, 210.f, 124.f);
			const Drawn narrow = drawImage(renderer, device, *button, dest, dest);
			// three columns; the row between the two ends has no height
			if (narrow.count != 12)
				fail("a raised pill is a shadow and a shape, each two rows of three quads");
			// the ends reach 12 units into the rect; outside it they run on
			// into the bleed
			if (!narrow.hasX(112.f) || !narrow.hasX(198.f))
				fail("pill ends are not 12 units wide");
			// the shape's rows meet half way down, the shadow's a unit lower
			if (!narrow.hasY(112.f) || !narrow.hasY(113.f))
				fail("pill rows");

			// twice as wide: the ends keep their size
			const gui::Rect wide_dest(100.f, 100.f, 320.f, 124.f);
			const Drawn wide = drawImage(renderer, device, *button, wide_dest, wide_dest);
			if (!wide.hasX(112.f) || !wide.hasX(308.f) || wide.hasX(198.f))
				fail("pill ends changed with the width");

			// the shadow falls below the button, inside the bleed
			if (narrow.bottom < 125.f)
				fail("a button at rest casts no shadow");
			if (narrow.left < 97.9f || narrow.top < 98.9f || narrow.right > 212.1f || narrow.bottom > 127.1f)
				fail("the button's shadow leaves the bleed");
			renderer.setBleedClip(saved);

			// Pressed, it is level with the panel: one shape, no shadow, no
			// bleed, so nothing leaves the rect.
			const gui::Image* pushed = skin->GetImage("ButtonMiddlePushed");
			if (!pushed || pushed->hasBleed())
				fail("ButtonMiddlePushed bleeds");
			else
			{
				const Drawn down = drawImage(renderer, device, *pushed, dest, everything);
				if (down.left < 99.9f || down.top < 99.9f || down.right > 210.1f || down.bottom > 124.1f)
					fail("an image without a bleed drew outside its rect");
			}
		}

		// Everything that is pressed casts a shadow at rest and none while it
		// is held down.
		struct Raised { const char* rest; const char* pushed; };
		const Raised raised[] = {
			{ "ButtonMiddleNormal", "ButtonMiddlePushed" },
			{ "CloseButton", "CloseButtonPushed" },
			{ "CheckboxUnchecked", "CheckboxUncheckedPushed" },
			{ "CheckboxChecked", "CheckboxCheckedPushed" },
			{ "VScrollThumbNormal", "VScrollThumbPushed" },
			{ "VScrollThumbFillNormal", "VScrollThumbFillPushed" },
			{ "VScrollUpNormal", "VScrollUpPushed" },
			{ "VScrollDownNormal", "VScrollDownPushed" } };
		for (const Raised& r : raised)
		{
			const gui::Image* rest = skin->GetImage(r.rest);
			const gui::Image* pushed = skin->GetImage(r.pushed);
			if (!rest || !pushed)
			{
				printf("FAIL: field skin: %s or %s is missing\n", r.rest, r.pushed);
				++failures;
				continue;
			}
			if (!castsShadow(*rest))
			{
				printf("FAIL: field skin: %s casts no shadow\n", r.rest);
				++failures;
			}
			if (castsShadow(*pushed))
			{
				printf("FAIL: field skin: %s casts a shadow\n", r.pushed);
				++failures;
			}
		}

		// A menu: its shadow bleeds 4 units to the sides, 2 up and 6 down.
		const gui::Image* menu = skin->GetImage("MenuFill");
		if (!menu || !menu->hasBleed())
			fail("MenuFill has no bleed");
		else
		{
			const gui::Rect saved = renderer.getBleedClip();
			const gui::Rect dest(100.f, 100.f, 200.f, 160.f);

			renderer.setBleedClip(everything);
			const Drawn open = drawImage(renderer, device, *menu, dest, dest);
			if (open.left > 98.f || open.right < 202.f || open.bottom < 164.f)
				fail("the shadow does not leave the rect");
			if (open.left < 95.9f || open.top < 97.9f || open.right > 204.1f || open.bottom > 166.1f)
				fail("the shadow leaves the bleed");

			// the parent's clip stops it
			renderer.setBleedClip(gui::Rect(98.f, 100.f, 500.f, 500.f));
			const Drawn fenced = drawImage(renderer, device, *menu, dest, dest);
			if (fenced.left < 97.9f || fenced.top < 99.9f || fenced.bottom < 164.f)
				fail("the bleed clip does not limit the shadow");

			// a side the clip cut inside the rect does not bleed
			renderer.setBleedClip(everything);
			const Drawn cut = drawImage(renderer, device, *menu, dest, gui::Rect(120.f, 100.f, 200.f, 160.f));
			if (cut.left < 119.9f || cut.right < 202.f)
				fail("a clipped side bled");

			renderer.setBleedClip(saved);
		}

		// what the controls' templates name on top of the bitmap skin's images
		const char* const parts[] = { "EditFrameFocused", "ProgressBarStop", "SliderActiveTrack",
			"SliderInactiveTrack", "SliderStop", "ListSelection", "DropdownFill" };
		for (const char* part : parts)
		{
			const gui::Image* image = skin->GetImage(part);
			if (!image || !image->hasFieldLayers())
			{
				printf("FAIL: field skin: %s is not a field image\n", part);
				++failures;
			}
		}

		// The scheme names the text colours that go with the skin; a name it
		// does not have gives the caller's own colour back.
		const gui::Color black(0.f, 0.f, 0.f);
		const gui::Color tip = system.getSchemeColor("tooltipText", black);
		if (tip.getRed() < 0.9f || tip.getGreen() < 0.9f || tip.getBlue() < 0.9f)
			fail("the scheme's tooltip text colour");
		// a frame window's title is white on the skin's primary caption
		const gui::Color title = system.getSchemeColor("captionText", black);
		if (title.getRed() < 0.9f || title.getGreen() < 0.9f || title.getBlue() < 0.9f)
			fail("the scheme's caption text colour");
		const gui::Color none = system.getSchemeColor("no such colour", gui::Color(0.25f, 0.5f, 0.75f));
		if (none.getRed() != 0.25f || none.getGreen() != 0.5f || none.getBlue() != 0.75f)
			fail("a colour the scheme does not have");

		// the bitmap skin is still there, under the same image names
		gui::ImagesetPtr classic = system.getWindowManager().loadImageset("skin");
		if (!classic || !classic->GetImage("ButtonMiddleNormal") || classic->GetImage("ButtonMiddleNormal")->hasFieldLayers())
			fail("the bitmap skin");
		return failures;
	}

	gui::event mouseMove(int x, int y)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_move;
		e.mouse.x = x;
		e.mouse.y = y;
		return e;
	}

	// What the controls of the sample layout do, where a picture would not
	// show it.
	int checkControls(gui::System& system, NullDevice& device)
	{
		int failures = 0;
		auto fail = [&](const char* what) { printf("FAIL: controls: %s\n", what); ++failures; };
		gui::Renderer& renderer = system.getRenderer();

		// A check box is pressed with the left mouse button only, as a button is.
		gui::Checkbox* check = dynamic_cast<gui::Checkbox*>(system.find("TestWindow.TestCheck"));
		if (!check)
			fail("TestWindow.TestCheck is missing");
		else
		{
			// the cursor over it: the cursor reads its place in units of the
			// layout, which here are the device's
			const gui::Size layout = renderer.getOriginalSize();
			renderer.setOriginalSize(renderer.getViewportSize());
			const gui::point at = check->transformToRootCoord(check->getArea().getPosition());
			system.getCursor().setPosition(gui::point(at.x + 4.f, at.y + 4.f));
			const bool was = check->isChecked();
			check->onMouseButton(gui::EventArgs::Right, gui::EventArgs::Down);
			if (system.getCaptureWindow() == check)
				fail("the right mouse button pressed a check box");
			check->onMouseButton(gui::EventArgs::Right, gui::EventArgs::Up);
			if (check->isChecked() != was)
				fail("the right mouse button toggled a check box");
			check->onMouseButton(gui::EventArgs::Left, gui::EventArgs::Down);
			check->onMouseButton(gui::EventArgs::Left, gui::EventArgs::Up);
			if (check->isChecked() == was)
				fail("the left mouse button did not toggle a check box");
			check->setChecked(was);
			renderer.setOriginalSize(layout);
		}

		// A menu is as wide as its own items, not as the widest it ever had.
		if (gui::Menu* menu = system.getMenu())
		{
			gui::MenuItem item;
			menu->clear();
			item.text = "An item a good deal longer than the one that follows it";
			menu->addItem(item);
			const float wide = menu->getArea().getWidth();
			menu->clear();
			item.text = "Cut";
			menu->addItem(item);
			if (!(menu->getArea().getWidth() < wide))
				fail("a menu kept the width of items it no longer has");
			menu->clear();
		}
		else
			fail("the system has no menu");

		// A progress bar that its parent cuts keeps its fraction: half of a
		// bar 200 wide ends 100 along it, so nothing of the fill is seen in its
		// right half, only the track, which starts its gap of 4 after the fill.
		gui::ProgressBar* bar = dynamic_cast<gui::ProgressBar*>(system.find("TestWindow2.TestProgress"));
		if (!bar)
			fail("TestWindow2.TestProgress is missing");
		else
		{
			const float was = bar->getProgress();
			bar->setProgress(0.5f);
			renderer.beginBatching();
			bar->render(gui::Rect(100.f, 100.f, 300.f, 116.f), gui::Rect(200.f, 100.f, 300.f, 116.f));
			renderer.endBatching();
			renderer.doRender();
			const Drawn half = collectDrawn(device);
			if (!half.count || std::fabs(half.left - 204.f) > 0.1f)
				fail("a clipped progress bar is measured from what is seen of it");
			bar->setProgress(was);
		}

		// Drawing the windows leaves the bleed clip as it was found.
		const gui::Rect saved = renderer.getBleedClip();
		const gui::Rect mark(-5.f, -6.f, 7.f, 8.f);
		renderer.setBleedClip(mark);
		system.draw();
		const gui::Rect& after = renderer.getBleedClip();
		if (after.m_left != mark.m_left || after.m_top != mark.m_top || after.m_right != mark.m_right || after.m_bottom != mark.m_bottom)
			fail("drawing the windows changed the bleed clip");
		renderer.setBleedClip(saved);
		system.render();

		return failures;
	}

	gui::event mouseButton(bool down)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_button | (down ? gui::event_key_down : gui::event_key_up);
		e.mouse.button = gui::button_left;
		return e;
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		fprintf(stderr, "usage: %s <data directory>\n", argv[0]);
		return 2;
	}

	setvbuf(stdout, nullptr, _IONBF, 0);

	std::string root = argv[1];
	if (root.empty() || root[root.size() - 1] != '/')
		root += '/';

	CollectingLog log;
	NullDevice device;
	gui::filesystem_ptr fs = std::make_shared<DiskFilesystem>(root);
	gui::Renderer renderer(device, fs);

	int failures = 0;
	{
		gui::System system(renderer, "default", nullptr, log);

		if (!system.loadXml("guitest/test.xml"))
		{
			printf("FAIL: guitest/test.xml did not load\n");
			return 1;
		}

		gui::WindowBase* window = system.find("TestWindow");
		if (!window)
		{
			printf("FAIL: TestWindow is missing\n");
			return 1;
		}

		gui::ScriptSystem& scripts = system.getScriptSystem();
		if (!scripts.ExecuteString(s_checks, window, "script_test"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}

		// A broken script must be reported, not swallowed or fatal.
		if (scripts.ExecuteString("this is not a script", window, "syntax_error")
			|| scripts.GetLastError().empty())
		{
			printf("FAIL: a syntax error was not reported\n");
			++failures;
		}
		if (scripts.ExecuteString("error('raised on purpose')", window, "runtime_error")
			|| scripts.GetLastError().find("raised on purpose") == std::string::npos)
		{
			printf("FAIL: a runtime error was not reported\n");
			++failures;
		}

		// An event argument arrives as its real class, as luabind delivered
		// it: handlers read 'eventArgs.mbutton' without a cast.
		{
			gui::MouseEventArgs mouse;
			mouse.name = "On_MouseButton";
			mouse.mbutton = gui::EventArgs::Right;
			mouse.mstate = gui::EventArgs::Down;
			mouse.mouseX = 12;

			gui::EventArgs* base = &mouse;
			gui::setScriptGlobal(scripts.getLuaState(), base, "eventArgs");
			if (!scripts.ExecuteString(
					"assert(eventArgs.name == 'On_MouseButton')\n"
					"assert(eventArgs.mbutton == EventArgs.Right, 'mbutton is ' .. tostring(eventArgs.mbutton) .. ', Right is ' .. tostring(EventArgs.Right))\n"
					"assert(eventArgs.mstate == EventArgs.Down, 'mstate is ' .. tostring(eventArgs.mstate) .. ', Down is ' .. tostring(EventArgs.Down))\n"
					"assert(to_mouseargs(eventArgs).mouseX == 12)\n"
					"eventArgs.handled = true\n"
					"eventArgs.mouseX = 99\n",
					window, "event_args"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
			}
			else if (!mouse.handled || mouse.mouseX != 99)
			{
				printf("FAIL: a script's writes to eventArgs did not reach C++\n");
				++failures;
			}
			gui::setScriptGlobal(scripts.getLuaState(), 0, "eventArgs");
		}

		// Frames and input: every handler in the sample layout that the
		// pointer reaches runs here, with 'eventArgs' set by the library.
		for (int frame = 0; frame < 3; ++frame)
		{
			system.tick(0.016f);
			system.draw();
			system.render();
		}

		for (int y = 8; y < 768; y += 12)
		{
			for (int x = 8; x < 1024; x += 12)
			{
				system.handle_event(mouseMove(x, y));
				system.handle_event(mouseButton(true));
				system.handle_event(mouseButton(false));
			}
			system.tick(0.016f);
			system.draw();
			system.render();
		}

		failures += checkMemoryStats(system);
		failures += checkFieldSkin(system, device);
		failures += checkControls(system, device);
		failures += checkSandbox(system);

		// A full reset closes the script state and opens a new one (the
		// sample does this to reload edited files); everything must bind again.
		system.reset();
		window = system.loadXml("guitest/test.xml") ? system.find("TestWindow") : nullptr;
		if (!window || !system.getScriptSystem().ExecuteString(s_checks, window, "script_test"))
		{
			printf("FAIL: after reset: %s\n", system.getScriptSystem().GetLastError().c_str());
			++failures;
		}
		system.tick(0.016f);
		system.draw();
		system.render();
	}

	int checksRan = 0;
	for (const std::string& m : log.messages)
		if (m == "script checks passed")
			++checksRan;

	if (checksRan != 2)
	{
		printf("FAIL: the script checks did not run to the end\n");
		++failures;
	}

	if (!log.errors.empty())
	{
		printf("FAIL: %d error(s) logged\n", (int)log.errors.size());
		++failures;
	}

	printf(failures ? "script_test FAILED\n" : "script_test passed\n");
	return failures ? 1 : 0;
}
