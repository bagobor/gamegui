// Headless check of the Luau script bindings: builds a gui::System on a
// render device that draws nothing, loads the sample layout with its scripts,
// drives a few frames and input events, and runs assertions written in Luau.
// Any error the library logs fails the test.

#include "guilib.h"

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
		void render(const gui::Batches& batches, const gui::Quads&, size_t num_batches, gui::Size) override
		{
			batchesDrawn = num_batches;
			batchesHeld = batches.size();
			quadsDrawn = 0;
			for (size_t i = 0; i < num_batches && i < batches.size(); ++i)
				quadsDrawn += batches[i].numQuads;
		}

		// the last frame handed to render()
		size_t batchesDrawn = 0;
		size_t batchesHeld = 0;
		size_t quadsDrawn = 0;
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

	gui::event mouseMove(int x, int y)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_move;
		e.mouse.x = x;
		e.mouse.y = y;
		return e;
	}

	gui::event mouseButton(bool down)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_button | (down ? gui::event_key_down : gui::event_key_up);
		e.mouse.button = gui::button_left;
		return e;
	}
}

// A state of the host's that the host made safe itself (luaL_sandbox). The
// scripts run in its globals, where Luau resolves a dotted global path when
// the bytecode is loaded, so a handler's loaded function must not be kept
// there: each run has to read the value of that run. And the state stays the
// host's, also in a script system that owned one before.
static int checkHostState(const gui::filesystem_ptr& fs)
{
	int failures = 0;

	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	lua_newtable(L);						// config
	lua_newtable(L);						// config.live
	lua_pushnumber(L, 3);
	lua_setfield(L, -2, "volume");
	lua_setfield(L, -2, "live");
	lua_setglobal(L, "config");
	luaL_sandbox(L);

	{
		gui::ScriptSystem scripts(fs, L);
		if (scripts.ownsState())
		{
			printf("FAIL: a script system given a state reports it as its own\n");
			++failures;
		}

		for (int run = 0; run < 4; ++run)
		{
			if (run == 3 && !scripts.ExecuteString("config.live.volume = 7", "set_volume"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
			}
			if (!scripts.ExecuteString("config.live.seen = config.live.volume", "read_volume"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
			}
		}

		lua_getglobal(L, "config");
		lua_getfield(L, -1, "live");
		lua_getfield(L, -1, "seen");
		const double seen = lua_tonumber(L, -1);
		lua_pop(L, 3);
		if (seen != 7)
		{
			printf("FAIL: a handler run again on a safe host state read %g, not the 7 set since\n", seen);
			++failures;
		}
	}

	{
		gui::ScriptSystem scripts(fs);
		const bool owned = scripts.ownsState();
		scripts.reset(L);
		if (!owned || scripts.ownsState())
		{
			printf("FAIL: after reset(state) the script system owns the host's state\n");
			++failures;
		}
	}

	// Both script systems are gone; the state must still be the host's to use.
	lua_getglobal(L, "config");
	if (!lua_istable(L, -1))
	{
		printf("FAIL: the host's state lost its globals\n");
		++failures;
	}
	lua_pop(L, 1);
	lua_close(L);

	return failures;
}

// A frame may need any number of batches: one starts at every texture or
// blend change and after every after-render callback, so a screen with a
// few thousand windows has a few thousand of them. The renderer used to
// keep room for 1000 and write past it.
static int checkManyBatches(gui::System& system, gui::Renderer& renderer, NullDevice& device, gui::WindowBase* window)
{
	gui::Font* font = system.getWindowManager().getFont("default");
	if (!font)
	{
		printf("FAIL: batches: the default font is missing\n");
		return 1;
	}

	const size_t count = 2500;
	const gui::Rect area(0.f, 0.f, 100.f, 30.f);
	const gui::ColorRect white(gui::Color(1.f, 1.f, 1.f, 1.f));

	renderer.beginBatching();
	for (size_t i = 0; i < count; ++i)
	{
		renderer.addCallback([](gui::WindowBase*, const gui::Rect&, const gui::Rect&) {}, window, area, area);
		font->drawText("A", area, 1.f, area, gui::LeftAligned, white, 1.f, 1.f);
	}
	renderer.endBatching();
	renderer.doRender();

	if (device.batchesDrawn != count || device.quadsDrawn != count || device.batchesHeld < count)
	{
		printf("FAIL: batches: %d batches with %d quads in a list of %d, expected %d of each\n",
			(int)device.batchesDrawn, (int)device.quadsDrawn, (int)device.batchesHeld, (int)count);
		return 1;
	}
	return 0;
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

		// A handler's loaded function is kept from its second run on and run
		// again. It still counts as one text under each name it runs as, and
		// each run sees the globals the one before it left.
		for (int run = 0; run < 4; ++run)
		{
			if (!scripts.ExecuteString("RepeatCount = (RepeatCount or 0) + 1", window, "repeat_count"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
			}
		}
		if (!scripts.ExecuteString("assert(RepeatCount == 4, 'ran ' .. tostring(RepeatCount) .. ' times')", window, "repeat_check"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}
		for (int run = 0; run < 3; ++run)
		{
			static const char* const names[] = { "first_name", "second_name" };
			for (size_t n = 0; n < 2; ++n)
			{
				if (scripts.ExecuteString("error('same text')", window, names[n])
					|| scripts.GetLastError().find(std::string(names[n]) + ":1:") == std::string::npos)
				{
					printf("FAIL: an error under the name %s reads: %s\n", names[n], scripts.GetLastError().c_str());
					++failures;
				}
			}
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
		failures += checkSandbox(system);
		failures += checkManyBatches(system, renderer, device, window);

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

	failures += checkHostState(fs);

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
