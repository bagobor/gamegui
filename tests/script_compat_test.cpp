// What a host needs to run scripts written for the library this one grew
// from: a window's area is a value a script can change and assign back; tag
// takes negative numbers; a slider keeps a uservalue; a host can add names to
// the bound classes, let scripts replace chosen built-in names, and have a
// layout's script file run before the layout's windows, once. A scheme can
// have text drawn as that library drew it.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/list.h"
#include "src/scriptbridge.h"
#include "src/slider.h"
#include "src/windowmanager.h"
#include "test_support.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;

	// the data directory, with layouts and scripts of the test's own
	struct ProbeFilesystem : DiskFilesystem
	{
		using DiskFilesystem::DiskFilesystem;

		std::string load_text(const std::string& filename) override
		{
			static const std::map<std::string, std::string> files = {
				// the order of the scripts of a layout, its child's template and
				// a child's On_Load; the template is used twice
				{ "probe/order.xml",
					"<root><Children>\n"
					"<WindowBase name=\"A\" file=\"probe\\part.xml\" />\n"
					"<WindowBase name=\"B\" file=\"probe/part.xml\" />\n"
					"</Children></root>\n" },
				{ "probe/order.lua", "trace('order', this or 0)" },
				{ "probe/part.xml", "<WindowBase name=\"Part\"><Events><On_Load>trace('load ' .. this.name)</On_Load>"
									"</Events></WindowBase>\n" },
				{ "probe/part.lua", "trace('part', this or 0)" },
				// another layout that uses the template
				{ "probe/more.xml", "<root><Children><WindowBase name=\"C\" file=\"probe\\part.xml\" /></Children></root>\n" },
				// a window of each kind that draws text of its own
				{ "probe/text.xml",
					"<root><Children>\n"
					"<Label name=\"Label\" file=\"base\\label.xml\"><Properties><Area>10 10 200 40</Area><Text>Word</Text></Properties></Label>\n"
					"<Button name=\"Button\" file=\"base\\button.xml\"><Properties><Area>10 10 200 40</Area><Text>Word</Text></Properties></Button>\n"
					"<Editbox name=\"Edit\" file=\"base\\editbox.xml\"><Properties><Area>10 10 200 40</Area><Text>Word</Text></Properties></Editbox>\n"
					"<Editbox name=\"Lines\" file=\"base\\editbox.xml\"><Properties><Area>10 10 200 80</Area><MultiLine>true</MultiLine><Text>Word</Text></Properties></Editbox>\n"
					"<KeyBinder name=\"Key\" file=\"base\\keybinder.xml\"><Properties><Area>10 10 200 40</Area><Text>Word</Text></Properties></KeyBinder>\n"
					"<CategorizedList name=\"Groups\" file=\"base\\categorizedlist.xml\"><Properties><Area>10 10 200 80</Area></Properties></CategorizedList>\n"
					"</Children></root>\n" },
				// a label with a shadow of its own
				{ "probe/shadow.xml",
					"<root><Children>\n"
					"<Label name=\"Label\" file=\"base\\label.xml\"><Properties><Area>10 10 200 40</Area><Text>Word</Text>"
					"<Font shadow=\"1\" shadow_scale=\"1 1\" shadow_offset=\"1 1\" /></Properties></Label>\n"
					"</Children></root>\n" },
				// a script that loads the layout it belongs to
				{ "probe/self.xml", "<root />\n" },
				{ "probe/self.lua", "selfRuns = (selfRuns or 0) + 1\nif selfRuns < 3 then gui:loadXml('probe/self.xml') end" },
			};
			asked.push_back(filename);
			std::string name = filename;
			std::replace(name.begin(), name.end(), '\\', '/');
			// the default scheme with a rule for text added
			const std::string prefix = "scheme/text-";
			if (name.compare(0, prefix.size(), prefix) == 0)
			{
				static const std::map<std::string, std::string> rules = {
					{ "scheme/text-back.scheme", "<Text color=\"backcolor\" offset=\"-2\" />" },
					{ "scheme/text-fore.scheme", "<Text color=\"forecolor\" />" },
					{ "scheme/text-shadow.scheme", "<Text shadow=\"1\" />" },
					{ "scheme/text-bad.scheme", "<Text color=\"sideways\" offset=\"up\" shadow=\"dark\" />" },
				};
				std::string scheme = DiskFilesystem::load_text("scheme/default.scheme");
				const size_t end = scheme.rfind("</Scheme>");
				return end == std::string::npos ? scheme : scheme.insert(end, rules.at(name));
			}
			const auto file = files.find(name);
			return file != files.end() ? file->second : DiskFilesystem::load_text(filename);
		}

		std::vector<std::string> asked; // the text files asked for, as they were named
	};

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;

		explicit Fixture(const char* scheme = "default")
			: fs(std::make_shared<ProbeFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, scheme, nullptr, log)
		{
		}

		~Fixture()
		{
			CHECK(log.errors.empty(), "no errors logged");
		}

		/// Runs a script; says why when it fails and must not.
		bool runs(const char* script)
		{
			const bool ok = system.getScriptSystem().ExecuteString(script, "check");
			if (!ok)
				printf("  %s\n", system.getScriptSystem().GetLastError().c_str());
			return ok;
		}

		/// Whether a script fails with an error that has text in it.
		bool refuses(const char* script, const char* text)
		{
			const bool ok = system.getScriptSystem().ExecuteString(script, "check");
			return !ok && system.getScriptSystem().GetLastError().find(text) != std::string::npos;
		}

		template <class T>
		T* add(const char* name)
		{
			auto wnd = std::make_shared<T>(system, name);
			system.getRootPtr()->add(wnd);
			return wnd.get();
		}
	};

	void test_area_is_a_value()
	{
		Fixture f;
		gui::WindowBase* w = f.add<gui::WindowBase>("Box");
		w->setArea(gui::Rect(10.f, 20.f, 110.f, 70.f));

		CHECK(f.runs("local box = gui:find('Box')\n"
					 "local area = box.area\n"
					 "area.position = Point(5, 6)\n"
					 "area.size = Size(area.width, 30)\n"
					 "assert(box.area.position.x == 10 and box.area.height == 50, 'the window moved with the value')\n"
					 "box.area = area\n"),
			"a script changes an area it read and assigns it back");
		CHECK(w->getArea() == gui::Rect(5.f, 6.f, 105.f, 36.f), "the window has the assigned area");

		CHECK(f.runs("local box = gui:find('Box')\n"
					 "local before, called = box.area, box:getArea()\n"
					 "box.area = Rect(0, 0, 1, 1)\n"
					 "assert(before.width == 100 and called.width == 100)"),
			"an area read earlier keeps its numbers");
	}

	void test_tag_is_signed()
	{
		Fixture f;
		gui::WindowBase* w = f.add<gui::WindowBase>("Box");
		CHECK(f.runs("local box = gui:find('Box')\n"
					 "assert(box.tag == 0)\n"
					 "box.tag = -1\n"
					 "assert(box.tag == -1 and box:getUserData() == -1)\n"
					 "box:setUserData(-7)\n"
					 "assert(box.tag == -7)"),
			"tag holds a negative number");
		CHECK(f.runs("gui:find('Box').tag = 42") && w->getUserData() == 42, "the host reads a tag as before");
		CHECK(f.refuses("gui:find('Box').tag = 1.5", "tag") || f.refuses("gui:find('Box').tag = 1.5", "nteger"),
			"tag refuses a fraction");
	}

	void test_slider_uservalue()
	{
		Fixture f;
		gui::Slider* s = f.add<gui::Slider>("Volume");
		CHECK(f.runs("local s = to_slider(gui:find('Volume'))\n"
					 "assert(s.uservalue == 0)\n"
					 "s.uservalue = 2.5\n"
					 "assert(s.uservalue == 2.5 and s:getUserValue() == 2.5)\n"
					 "s:setUserValue(-3)\n"
					 "assert(s.uservalue == -3 and s.scroll == 0)"),
			"a slider keeps a number for the script");
		CHECK(s->getUserValue() == -3.f, "the host reads it");
	}

	// The names a host adds are its own: nothing in the library knows them.
	void addNames(gui::System& system)
	{
		luabridge::getGlobalNamespace(system.getScriptSystem().getLuaState())
			.beginClass<gui::BaseList>("BaseList")
			.addFunction("Clear", &gui::BaseList::clear)
			.endClass()
			.beginClass<gui::CategorizedList>("CategorizedList")
			.addFunction("AddCategory", &gui::CategorizedList::addCategory)
			.addFunction("GetCategoryCount", &gui::CategorizedList::getCategoryCount)
			.endClass();
	}

	void test_host_adds_names()
	{
		Fixture f;
		f.add<gui::CategorizedList>("List");
		addNames(f.system);
		CHECK(f.runs("local list = gui:find('List')\n"
					 "list:AddCategory('One')\n"
					 "assert(list:GetCategoryCount() == 1 and list:getCategoryCount() == 1)\n"
					 "list:Clear()\n"
					 "assert(list:GetCategoryCount() == 0)"),
			"a host adds methods to a bound class and to its base");
		CHECK(f.refuses("CategorizedList.AddCategory = nil", ""), "the sandbox still holds the class");

		f.system.reset();
		f.add<gui::CategorizedList>("List");
		CHECK(f.runs("assert(gui:find('List').AddCategory == nil)"), "a reset forgets the names");
		addNames(f.system);
		CHECK(f.runs("gui:find('List'):AddCategory('One')"), "and the host can add them again");
	}

	void test_replaceable_names()
	{
		Fixture f;
		gui::ScriptSystem& scripts = f.system.getScriptSystem();
		CHECK(f.refuses("Tooltip = {}", "built in"), "a built-in name is refused by default");

		scripts.allowReplacing("Tooltip");
		CHECK(f.runs("function readMine() return Tooltip.mine end\nassert(readMine() == nil)"), "a script reads the built-in");
		CHECK(f.runs("Tooltip = { mine = true }\nassert(Tooltip.mine and readMine())") && f.runs("assert(Tooltip.mine and _G.Tooltip.mine)"),
			"scripts replace a name the host allows, and share it");
		CHECK(f.runs("rawset(_G, 'Tooltip', { raw = true })\nassert(Tooltip.raw)"), "rawset may too");
		CHECK(f.runs("assert(gui.tooltip ~= nil and gui.tooltip.type == 'Tooltip')"), "the library's tooltip stays");
		CHECK(f.refuses("Button = {}", "built in") && f.refuses("rawset(_G, 'Button', {})", "built in"),
			"other names are still refused");

		f.system.reset();
		CHECK(f.runs("assert(Tooltip.mine == nil and Tooltip.raw == nil)"), "a reset brings the built-in back");
		CHECK(f.runs("Tooltip = { again = true }\nassert(Tooltip.again)"), "and keeps the name replaceable");
	}

	// Notes who ran, with the name of its this, or - when it has none (this is
	// nil or 0 then).
	const char* const s_trace = "seen = {}\n"
								"function trace(what, self)\n"
								"	local name = type(self) == 'userdata' and self.name or '-'\n"
								"	table.insert(seen, self == nil and what or what .. ':' .. name)\n"
								"end\n"
								"function expect(text)\n"
								"	local got = table.concat(seen, ' ')\n"
								"	assert(got == text, got)\n"
								"	seen = {}\n"
								"end\n";

	void test_scripts_after_windows()
	{
		Fixture f;
		CHECK(!f.system.getWindowManager().getScriptsBeforeWindows(), "off by default");
		CHECK(f.runs(s_trace) && f.system.loadXml("probe/order.xml"), "the layout loads");
		CHECK(f.runs("expect('part:Part part:Part order:systemroot load B load A')"),
			"by default a script runs after its windows, for each load");
	}

	void test_scripts_before_windows()
	{
		Fixture f;
		f.system.getWindowManager().setScriptsBeforeWindows(true);
		CHECK(f.runs(s_trace) && f.system.loadXml("probe/order.xml"), "the layout loads");
		CHECK(f.runs("expect('order:- part:- load B load A')"),
			"a layout's script runs before its windows, a template's once, whatever the slashes");
		const std::vector<std::string>& asked = static_cast<ProbeFilesystem&>(*f.fs).asked;
		CHECK(std::count(asked.begin(), asked.end(), "probe\\part.lua") == 1 &&
				std::count(asked.begin(), asked.end(), "probe/part.lua") == 0,
			"the filesystem is asked for the script by the name the layout gives");
		CHECK(f.system.loadXml("probe/more.xml") && f.runs("expect('load C')"),
			"a layout loaded later does not run the template's script again");

		CHECK(f.system.loadXml("probe/self.xml") && f.runs("assert(selfRuns == 1, selfRuns)"),
			"a script may load its own layout");

		f.system.reset();
		CHECK(f.runs(s_trace) && f.system.loadXml("probe/order.xml"), "the layout loads after a reset");
		CHECK(f.runs("expect('order:- part:- load B load A')"), "a reset keeps the order and runs the scripts afresh");
	}

	// Before the windows also when a window that exists takes a file (the way
	// the system menu is loaded).
	void test_leaf_script_before_windows()
	{
		Fixture f;
		gui::WindowBase* w = f.add<gui::WindowBase>("Leaf");
		const gui::window_ptr leaf = f.system.getRootPtr()->child("Leaf");
		CHECK(f.runs(s_trace), "the trace is set up");
		f.system.getWindowManager().loadLeafWindow(leaf, "probe/part.xml");
		CHECK(f.runs("expect('part:Leaf')"), "by default the script has the window as this");
		f.system.getWindowManager().setScriptsBeforeWindows(true);
		f.system.getWindowManager().loadLeafWindow(leaf, "probe/part.xml");
		f.system.getWindowManager().loadLeafWindow(leaf, "probe/part.xml");
		CHECK(f.runs("expect('part:-')"), "switched on it runs once, on its own");
		CHECK(w->getName() == "Leaf", "the window is the one it was");
	}

	// The quads of a frame in one colour: how many, which are the first and
	// the last, and where the highest is.
	struct Drawn
	{
		int count = 0;
		int first = 0, last = 0;
		float top = 1e9f;
	};

	Drawn drawnIn(const NullDevice& device, const gui::Color& color)
	{
		Drawn found;
		int index = -1;
		for (const gui::QuadInfo& q : device.drawn)
		{
			++index;
			if (q.topLeftCol != color.getARGB())
				continue;
			if (!found.count++)
				found.first = index;
			found.last = index;
			found.top = (std::min)(found.top, (std::min)(q.positions[0].y, q.positions[2].y));
		}
		return found;
	}

	const gui::Color s_back(1.f, 0.f, 0.f), s_fore(0.f, 0.f, 1.f);

	void drawOnly(Fixture& f, const std::string& name)
	{
		for (const char* other : { "Label", "Button", "Edit", "Lines", "Key", "Groups" })
		{
			gui::WindowBase* w = f.system.getRootPtr()->child(other).get();
			w->setVisible(name == other);
			w->setBackColor(s_back);
			w->setForeColor(s_fore);
		}
		f.system.tick(1.f);
		f.system.draw();
		f.system.render();
	}

	// The library this one grew from drew a window's text in its backcolor and
	// centred a label 2 units higher. A scheme can ask for both.
	void test_scheme_text_rule()
	{
		Fixture plain, fore("text-fore"), back("text-back");
		for (Fixture* f : { &plain, &fore, &back })
		{
			if (!CHECK(f->system.loadXml("probe/text.xml"), "the layout loads"))
				return;
			auto* groups = dynamic_cast<gui::CategorizedList*>(f->system.getRootPtr()->child("Groups").get());
			if (!CHECK(groups != nullptr, "the list is there"))
				return;
			groups->addCategory("Group");
		}

		for (const char* name : { "Label", "Button", "Edit", "Lines", "Key", "Groups" })
		{
			const std::string who = name;
			drawOnly(plain, who);
			CHECK(drawnIn(plain.device, s_fore).count > 0, (who + ": text is drawn in the forecolor").c_str());
			drawOnly(fore, who);
			CHECK(drawnIn(fore.device, s_fore).count == drawnIn(plain.device, s_fore).count,
				(who + ": asking for the forecolor changes nothing").c_str());
			drawOnly(back, who);
			CHECK(drawnIn(back.device, s_fore).count == 0 && drawnIn(back.device, s_back).count > 0,
				(who + ": the scheme has text drawn in the backcolor").c_str());
		}

		drawOnly(plain, "Label");
		drawOnly(back, "Label");
		const float moved = drawnIn(back.device, s_back).top - drawnIn(plain.device, s_fore).top;
		CHECK(moved == -2.f, "the scheme moves a centred label");
	}

	// It drew a black copy of every line under the text too.
	void test_scheme_text_shadow()
	{
		const gui::Color black(0.f, 0.f, 0.f);
		Fixture plain, shadow("text-shadow");
		for (Fixture* f : { &plain, &shadow })
			if (!CHECK(f->system.loadXml("probe/text.xml"), "the layout loads"))
				return;

		for (const char* name : { "Label", "Button", "Edit", "Lines", "Key" })
		{
			const std::string who = name;
			drawOnly(plain, who);
			drawOnly(shadow, who);
			const Drawn text = drawnIn(shadow.device, s_fore), under = drawnIn(shadow.device, black);
			CHECK(drawnIn(plain.device, black).count == 0, (who + ": no shadow unless the scheme asks").c_str());
			CHECK(text.count > 0 && under.count == text.count, (who + ": each glyph has a shadow").c_str());
			CHECK(under.top - text.top == 1.f, (who + ": the shadow is as far down as the scheme says").c_str());
			CHECK(under.last < text.first, (who + ": the shadow is under the whole line").c_str());
		}

		// a font loaded later than the scheme has it as well
		auto* label = dynamic_cast<gui::Label*>(shadow.system.getRootPtr()->child("Label").get());
		label->setFont("bigdefault");
		drawOnly(shadow, "Label");
		CHECK(drawnIn(shadow.device, black).count > 0, "a font loaded later has the shadow");
	}

	// A label's own shadow has the colour its text does not.
	void test_label_shadow_color()
	{
		Fixture plain, back("text-back");
		for (Fixture* f : { &plain, &back })
		{
			if (!CHECK(f->system.loadXml("probe/shadow.xml"), "the layout loads"))
				return;
			gui::WindowBase* label = f->system.getRootPtr()->child("Label").get();
			label->setBackColor(s_back);
			label->setForeColor(s_fore);
			f->system.tick(1.f);
			f->system.draw();
			f->system.render();
		}

		const Drawn text = drawnIn(plain.device, s_fore), under = drawnIn(plain.device, s_back);
		CHECK(text.count > 0 && under.count == text.count && under.last < text.first,
			"the shadow is in the backcolor, under the text");
		const Drawn backText = drawnIn(back.device, s_back), backUnder = drawnIn(back.device, s_fore);
		CHECK(backText.count == text.count && backUnder.count == text.count && backUnder.last < backText.first,
			"with text in the backcolor the shadow is in the forecolor");
	}

	void test_scheme_text_rule_unread()
	{
		Fixture f("text-bad");
		CHECK(f.log.warnings.size() == 3, "a colour, an offset and a shadow the scheme cannot read are logged");
		if (!CHECK(f.system.loadXml("probe/text.xml"), "the layout loads"))
			return;
		drawOnly(f, "Label");
		CHECK(drawnIn(f.device, s_fore).count > 0, "and text keeps its forecolor");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: script_compat_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_area_is_a_value();
	test_tag_is_signed();
	test_slider_uservalue();
	test_host_adds_names();
	test_replaceable_names();
	test_scripts_after_windows();
	test_scripts_before_windows();
	test_leaf_script_before_windows();
	test_scheme_text_rule();
	test_scheme_text_shadow();
	test_label_shadow_color();
	test_scheme_text_rule_unread();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
