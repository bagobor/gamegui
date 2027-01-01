// System and window tree fixes: a System keeps the lua_State its host gave
// it; a file loaded into a parent sends On_Load once; unsubscribing one named
// event leaves the sender's others; an empty window path finds nothing;
// isMouseInGui(x, y) is false over no window; log::msg writes a message;
// gui::data starts empty and copies the bytes it is given.
// Argument: the bin/data directory.

#include "guilib.h"
#include "test_support.h"

#include <lua.h>
#include <lualib.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

using namespace test_support;

namespace
{
	std::string g_root;

	// the data directory, with one layout of the test's own
	struct ProbeFilesystem : DiskFilesystem
	{
		using DiskFilesystem::DiskFilesystem;

		std::string load_text(const std::string& filename) override
		{
			if (filename == "probe/loaded.xml")
				return "<?xml version=\"1.0\" ?>\n"
					"<WindowBase name=\"Probe\">\n"
					"<Events><On_Load>loads = (loads or 0) + 1</On_Load></Events>\n"
					"</WindowBase>\n";
			if (filename == "probe/loaded.lua")
				return std::string();
			return DiskFilesystem::load_text(filename);
		}
	};

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;

		explicit Fixture(lua_State* host = nullptr)
			: fs(std::make_shared<ProbeFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", host, log)
		{
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		/// Runs a script that raises an error when what it checks is wrong.
		bool holds(const char* script, gui::WindowBase* self = nullptr)
		{
			gui::ScriptSystem& scripts = system.getScriptSystem();
			const bool ok = self ? scripts.ExecuteString(script, self, "check") : scripts.ExecuteString(script, "check");
			if (!ok)
				printf("  %s\n", scripts.GetLastError().c_str());
			return ok;
		}
	};

	void test_host_lua_state()
	{
		lua_State* L = luaL_newstate();
		luaL_openlibs(L);
		{
			Fixture fx(L);
			gui::ScriptSystem& scripts = fx.system.getScriptSystem();
			CHECK(scripts.getLuaState() == L, "host state: the system runs its scripts in the host's state");
			CHECK(!scripts.ownsState(), "host state: and does not own it");
			CHECK(fx.holds("assert(gui ~= nil and gui.root ~= nil)"), "host state: the bindings are in it");

			gui::WindowBase& root = fx.system.getRootWindow();
			CHECK(fx.holds("saved = {} eventArgs = saved"), "host state: set the host's eventArgs");
			root.addScriptEventHandler("On_Draw", "drawn = eventArgs.name");
			root.onLoad();
			fx.system.draw();
			CHECK(fx.holds("assert(drawn == 'On_Draw' and rawequal(eventArgs, saved))"),
				"host state: On_Draw restores the host's eventArgs");

			fx.system.reset();
			CHECK(scripts.getLuaState() == L && !scripts.ownsState(), "host state: kept by reset()");
			CHECK(fx.holds("assert(gui ~= nil and gui.root ~= nil)"), "host state: bound again after reset()");
		}
		// the system is gone; the state is still the host's to use and close
		lua_getglobal(L, "string");
		CHECK(lua_istable(L, -1), "host state: usable after the system is destroyed");
		lua_pop(L, 1);
		lua_close(L);
	}

	void test_display_scale_change()
	{
		Fixture fx;
		gui::WindowManager& manager = fx.system.getWindowManager();
		const auto normal = manager.loadFont("");
		const auto bold = manager.loadFontStyle(normal, true, false);
		if (!CHECK(normal && bold && normal != bold, "display scale: the regular and bold faces loaded"))
			return;

		const gui::Rect area(0.f, 0.f, 200.f, 50.f);
		auto draw = [&] {
			fx.renderer.beginBatching();
			normal->drawText("Sample", area, 0.f);
			bold->drawText("Sample", area, 0.f);
			fx.renderer.endBatching();
			CHECK(fx.renderer.quadCount() > 0, "display scale: the loaded fonts still draw");
		};
		draw();
		const size_t regularBytes = normal->memoryUsage();
		const size_t boldBytes = bold->memoryUsage();
		const auto generation = fx.renderer.drawCacheGeneration();
		manager.setPixelScale(2.f);
		CHECK(fx.device.getPixelScale() == 2.f && fx.renderer.drawCacheGeneration() != generation,
			"display scale: update the render device and invalidate cached draws");
		CHECK(normal->memoryUsage() < regularBytes && bold->memoryUsage() < boldBytes,
			"display scale: release the old glyph atlases for regular and styled fonts");
		draw();
		const auto current = fx.renderer.drawCacheGeneration();
		manager.setPixelScale(2.f);
		CHECK(fx.renderer.drawCacheGeneration() == current, "display scale: the same density keeps the caches");
		manager.setPixelScale(1.f);
		CHECK(manager.loadFont("") == normal && manager.loadFontStyle(normal, true, false) == bold,
			"display scale: the windows keep their font objects across the round trip");
		draw();
	}

	void test_on_load_once()
	{
		Fixture fx;
		gui::WindowBase* w = fx.system.loadXml(fx.system.getRootWindow(), "probe/loaded.xml");
		if (!CHECK(w != nullptr, "on load: the layout loads into a parent")) return;
		CHECK(fx.holds("if loads ~= 1 then error('On_Load ran ' .. tostring(loads) .. ' times') end"),
			"on load: the top window of the file gets On_Load once");
	}

	void test_named_event_unsubscribe()
	{
		Fixture fx;
		gui::WindowBase* w = fx.system.createWindow(&fx.system.getRootWindow(), "Listener", "WindowBase");
		if (!CHECK(w != nullptr, "named events: makes a window")) return;
		CHECK(fx.holds(
			"hitsA = 0 hitsB = 0\n"
			"this:subscribe('a', this, function() hitsA = hitsA + 1 end)\n"
			"this:subscribe('b', this, function() hitsB = hitsB + 1 end)\n"
			"this:unsubscribe('a', this)\n"
			"this:send('a') this:send('b')\n"
			"if hitsA ~= 0 or hitsB ~= 1 then error('hitsA=' .. hitsA .. ' hitsB=' .. hitsB) end\n", w),
			"named events: unsubscribing one name keeps the sender's other name");
		CHECK(fx.holds(
			"this:unsubscribe('b', this)\n"
			"this:send('b')\n"
			"if hitsB ~= 1 then error('hitsB=' .. hitsB) end\n", w),
			"named events: unsubscribing the last name stops the sender's events");
		CHECK(fx.holds(
			"first = 0 second = 0\n"
			"this:subscribe('c', this, function() first = first + 1 end)\n"
			"this:subscribe('c', this, function() second = second + 1 end)\n"
			"this:send('c')\n"
			"if first ~= 0 or second ~= 1 then error('first=' .. first .. ' second=' .. second) end\n", w),
			"named events: subscribing a name again replaces its handler");
	}

	void test_nested_event_args()
	{
		Fixture fx;
		auto* sender = fx.system.createWindow(&fx.system.getRootWindow(), "Sender", "WindowBase");
		auto* receiver = fx.system.createWindow(&fx.system.getRootWindow(), "Receiver", "WindowBase");
		if (!CHECK(sender && receiver, "nested events: created both windows"))
			return;

		receiver->addScriptEventHandler("On_Hide", R"lua(
			assert(this.name == "Receiver" and eventArgs.name == "On_Hide")
			eventArgs.handled = true
			hides += 1
		)lua");
		const char* const subscribe = R"lua(
			hides = 0
			local receiver = gui:find("Receiver")
			receiver:subscribe("hide", this, function()
				local named = eventArgs
				assert(named.name == "On_ScriptEvent")
				receiver.visible = false
				assert(rawequal(eventArgs, named) and not eventArgs.handled)
			end)
		)lua";
		CHECK(fx.holds(subscribe, sender), "nested events: subscribed the receiver");
		sender->addScriptEventHandler("On_MouseWheel", R"lua(
			local mouse = eventArgs
			this:send("hide")
			assert(rawequal(eventArgs, mouse) and this.name == "Sender")
			eventArgs.handled = eventArgs.wheelDelta == 42
		)lua");

		lua_State* L = fx.system.getScriptSystem().getLuaState();
		const int top = lua_gettop(L);
		for (int i = 0; i < 3; ++i)
		{
			receiver->setVisible(true);
			CHECK(sender->onMouseWheel(42), "nested events: the outer handler can still update the mouse event");
			CHECK(lua_gettop(L) == top, "nested events: the Lua stack stays balanced");
		}
		CHECK(fx.holds("assert(hides == 3 and eventArgs == 0)"), "nested events: the last handler clears its arguments");
	}

	void test_nested_event_error()
	{
		Fixture fx;
		auto* w = fx.system.createWindow(&fx.system.getRootWindow(), "Probe", "WindowBase");
		if (!CHECK(w != nullptr, "nested error: created a window"))
			return;
		fx.log.quietErrors = true;
		w->addScriptEventHandler("On_Hide", "error('expected inner error')");
		w->addScriptEventHandler("On_MouseWheel", R"lua(
			local mouse = eventArgs
			this.visible = false
			mouse.handled = rawequal(eventArgs, mouse)
		)lua");
		CHECK(w->onMouseWheel(1), "nested error: the caller gets its arguments back after an error");
		CHECK(fx.log.errors.size() == 2 && fx.log.errors.back().find("expected inner error") != std::string::npos,
			"nested error: the inner failure still reaches the log");
		fx.log.errors.clear();
		CHECK(fx.holds("assert(eventArgs == 0)"), "nested error: no handler arguments remain");
	}

	void test_mouse_in_gui()
	{
		Fixture fx;
		gui::WindowBase* w = fx.system.createWindow(&fx.system.getRootWindow(), "Box", "WindowBase");
		if (!CHECK(w != nullptr, "mouse in gui: makes a window")) return;
		w->setArea(gui::Rect(10.f, 10.f, 110.f, 110.f));
		CHECK(fx.system.isMouseInGui(20.f, 20.f), "mouse in gui: true over a window");
		CHECK(!fx.system.isMouseInGui(500.f, 500.f), "mouse in gui: false over the bare root");
		CHECK(!fx.system.isMouseInGui(5000.f, 5000.f), "mouse in gui: false outside the root");
	}

	void test_log_levels()
	{
		struct LevelLog : gui::log
		{
			level last = critical;
			void write(level l, const std::string&) override { last = l; }
		} l;
		l.msg("text");
		CHECK(l.last == gui::log::message, "log: msg() writes a message");
		l.wrn("text");
		CHECK(l.last == gui::log::warning, "log: wrn() writes a warning");
		l.err("text");
		CHECK(l.last == gui::log::error, "log: err() writes an error");
	}

	void test_data_buffer()
	{
		// made over memory that is not zero: a data object starts empty by
		// its own doing
		alignas(gui::data) unsigned char raw[sizeof(gui::data)];
		memset(raw, 0xAB, sizeof(raw));
		gui::data* made = new (raw) gui::data;
		const bool empty = made->ptr == nullptr && made->size == 0;
		CHECK(empty, "data: starts with no bytes");
		if (empty)
			made->~data();

		const char bytes[] = "abc";
		gui::data copy(bytes, 3);
		CHECK(copy.size == 3 && copy.ptr != bytes && copy.ptr && memcmp(copy.ptr, bytes, 3) == 0,
			"data: copies the bytes it is given");
		gui::data none(nullptr, 0);
		CHECK(none.ptr == nullptr && none.size == 0, "data: no bytes make an empty one");

		// a host that read the bytes into its own block hands the block over
		std::unique_ptr<char[]> block(new char[3]);
		memcpy(block.get(), bytes, 3);
		const char* const at = block.get();
		gui::data taken(std::move(block), 3);
		CHECK(taken.ptr == at && taken.size == 3 && !block, "data: takes a block over without a copy");
		gui::data taken_none(std::unique_ptr<char[]>(), 3);
		CHECK(taken_none.ptr == nullptr && taken_none.size == 0, "data: no block makes an empty one");

		// the bytes are the object's own: no one points it at other bytes
		CHECK(std::is_const<decltype(gui::data::ptr)>::value && std::is_const<decltype(gui::data::size)>::value,
			"data: ptr and size stay as they were made");
	}

	void test_find_empty_path()
	{
		Fixture fx;
		fx.system.createWindow(&fx.system.getRootWindow(), "Box", "WindowBase");
		CHECK(fx.system.find("Box") != nullptr, "find: a child by name");
		CHECK(fx.system.find("") == nullptr, "find: an empty path finds nothing");
		CHECK(fx.system.find(".") == nullptr, "find: a path of separators finds nothing");
		CHECK(fx.system.find("Box.Missing") == nullptr, "find: a missing grandchild finds nothing");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: system_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_host_lua_state();
	test_display_scale_change();
	test_on_load_once();
	test_named_event_unsubscribe();
	test_nested_event_args();
	test_nested_event_error();
	test_mouse_in_gui();
	test_log_levels();
	test_data_buffer();
	test_find_empty_path();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
