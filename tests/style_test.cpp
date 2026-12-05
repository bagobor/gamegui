// Cascading styles: selectors, sheets, the engine's cascade, own values,
// transitions, variables, reset and reload.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/selector.h"
#include "src/propertytable.h"
#include "src/styleengine.h"
#include "src/stylesheet.h"
#include "test_support.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;

		Fixture()
			: fs(std::make_shared<DiskFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
			log.quiet = true;
			renderer.setOriginalSize(gui::Size(1024.f, 768.f));
		}

		/// A sheet from text, as if read from a file named source.
		std::shared_ptr<gui::StyleSheet> sheet(const std::string& text, const std::string& source = "inline")
		{
			return gui::StyleSheet::parseText(system, text, source);
		}

		/// Adds a sheet of the given rules to a layer.
		std::shared_ptr<gui::StyleSheet> add(const std::string& rules, const std::string& layer = "app", const std::string& source = "inline")
		{
			std::shared_ptr<gui::StyleSheet> s = sheet("<Styles>" + rules + "</Styles>", source);
			if (s) system.styles().addSheet(s, layer);
			return s;
		}

		gui::WindowBase* make(const char* type, const char* name = "", gui::WindowBase* parent = nullptr)
		{
			gui::WindowBase* w = system.createWindow(parent ? parent : &system.getRootWindow(), name, type);
			CHECK(w != nullptr, "makes a window by type");
			return w;
		}

		ProbeWindow* probe(const char* name = "probe")
		{
			std::shared_ptr<ProbeWindow> w = std::make_shared<ProbeWindow>(system, name);
			system.getRootWindow().add(w);
			return w.get();
		}

		/// True when the window's property reads as text would.
		bool shows(gui::WindowBase& w, const char* prop, const char* text)
		{
			gui::PropertyTable& t = gui::PropertyTable::instance();
			const gui::PropId id = t.find(w, prop);
			gui::StyleValue want, got;
			if (id == gui::InvalidProp || !t.parse(id, text, want) || !t.get(t.bind(id, w), got))
				return false;
			return got == want;
		}

		std::size_t warningsWith(const std::string& part) const
		{
			return (std::size_t)std::count_if(log.warnings.begin(), log.warnings.end(),
				[&](const std::string& w) { return w.find(part) != std::string::npos; });
		}
	};

	/// The selector texts of rules, in order.
	std::vector<std::string> selectors(const std::vector<const gui::StyleRule*>& rules)
	{
		std::vector<std::string> out;
		for (const gui::StyleRule* r : rules)
			out.push_back(r->text);
		return out;
	}

	void test_selectors()
	{
		using gui::Selector;
		namespace State = gui::State;
		Selector s;
		std::string error;

		CHECK(Selector::parse("Button.danger:hovered", s, error), "a compound with type, class and state parses");
		CHECK(s.type == "Button" && s.classes == std::vector<std::string>{ "danger" } && s.states == State::Hovered
			&& s.name.empty() && s.part.empty(), "its parts");
		CHECK(s.weight() == 0x101, "type and one class weigh 0x101");

		CHECK(Selector::parse("#OkButton", s, error) && s.name == "OkButton" && s.type.empty(), "a name parses");
		CHECK(s.weight() == 0x10000, "a name weighs 0x10000");
		CHECK(Selector::parse(".b.a.b", s, error) && s.classes == (std::vector<std::string>{ "a", "b" }), "classes come sorted, once each");
		CHECK(Selector::parse(".a.b", s, error) && s.weight() == 0x200, "two classes weigh 0x200");
		CHECK(Selector::parse("Button:pressed:focused", s, error) && s.states == (State::Pressed | State::Focused), "several states");
		CHECK(Selector::parse("Button:Hovered", s, error) && s.states == State::Hovered, "a state name in any case");
		CHECK(Selector::parse("Slider::track", s, error) && s.type == "Slider" && s.part == "track", "a part");
		CHECK(Selector::parse(" Button ", s, error) && s.type == "Button", "space around the compound");

		const char* bad[] = { "", "   ", "Button Label", "Panel > Button", "Button:glowing", "..a", "#", "Button::",
			"#a#b", "Slider::track:hovered", "Button!", ".", ":" };
		for (const char* text : bad)
		{
			error.clear();
			const bool ok = Selector::parse(text, s, error);
			if (!CHECK(!ok && !error.empty(), "a broken selector is refused with a message"))
				printf("    selector '%s'\n", text);
		}
		Selector::parse("Button Label", s, error);
		CHECK(error.find("combinators are not supported") != std::string::npos, "a space names combinators");
		Selector::parse("Panel > Button", s, error);
		CHECK(error.find("combinators are not supported") != std::string::npos, "so does '>'");

		const std::vector<std::string> imageButton{ "ImageButton", "Button", "Label", "WindowBase" };
		const std::vector<std::string> label{ "Label", "WindowBase" };
		const std::vector<std::string> none;
		Selector::parse("Button", s, error);
		CHECK(s.matches(imageButton, none, "x"), "a type matches a derived class");
		CHECK(!s.matches(label, none, "x"), "and not a base");
		Selector::parse(".a.b", s, error);
		CHECK(s.matches(label, { "a", "b", "c" }, ""), "classes match a superset");
		CHECK(!s.matches(label, { "a" }, ""), "and not a subset");
		Selector::parse("#Ok", s, error);
		CHECK(s.matches(label, none, "Ok") && !s.matches(label, none, "Cancel"), "a name matches exactly");
		Selector::parse("Button:hovered", s, error);
		CHECK(s.matches(imageButton, none, ""), "states are not looked at");
	}
}

namespace
{
	void test_sheets()
	{
		Fixture f;
		std::shared_ptr<gui::StyleSheet> spec = gui::StyleSheet::load(f.system, "guitest/styles/spec.styles");
		if (!CHECK(spec != nullptr, "the spec's example sheet loads")) return;
		CHECK(spec->source() == "guitest/styles/spec.styles", "a sheet knows its file");
		CHECK(spec->rules().size() == 4, "four rules");
		const gui::StyleRule& first = spec->rules()[0];
		CHECK(first.selector.type == "Button" && first.declarations.size() == 1 && first.declarations[0].property == "Forecolor"
			&& first.declarations[0].text == "$text", "a declaration keeps its text, a variable too");
		CHECK(first.transitions.size() == 1 && first.transitions[0].properties == (std::vector<std::string>{ "Backcolor", "Forecolor" })
			&& first.transitions[0].duration == 0.15f && first.transitions[0].easing == gui::Easing::standard(), "a <Transitions> declaration");
		CHECK(spec->rules()[2].order == 2 && spec->rules()[3].selector.classes == std::vector<std::string>{ "title" }, "rules keep their order");
		CHECK(spec->usesVariable("text") && !spec->usesVariable("primary"), "a sheet knows the variables it uses");
		CHECK(f.log.warnings.empty() && f.log.errors.empty(), "the example loads with nothing to say");

		std::vector<const gui::StyleRule*> found;
		spec->candidates({ "Button", "Label", "WindowBase" }, { "danger" }, "Delete", found);
		CHECK(selectors(found) == (std::vector<std::string>{ "Button", "Button:hovered", "Button.danger:pressed" }),
			"candidates for a Button with class danger, in sheet order");
		found.clear();
		spec->candidates({ "Label", "WindowBase" }, { "title" }, "", found);
		CHECK(selectors(found) == std::vector<std::string>{ ".title" }, "candidates for a Label with class title");

		// bad sheet input: two warnings at load, the good rules all kept
		const std::size_t warnings = f.log.warnings.size();
		std::shared_ptr<gui::StyleSheet> bad = gui::StyleSheet::load(f.system, "guitest/styles/bad.styles");
		if (CHECK(bad != nullptr, "a sheet with bad input loads"))
		{
			CHECK(f.log.warnings.size() == warnings + 2, "two warnings at load");
			CHECK(f.warningsWith("guitest/styles/bad.styles: Button Label: combinators") == 1, "the broken selector, with its file");
			CHECK(f.warningsWith("NoSuchProp") == 1, "the unknown property");
			CHECK(bad->rules().size() == 3, "the three rules with a good selector stay");
			CHECK(bad->rules()[0].declarations.size() == 1 && bad->rules()[0].declarations[0].property == "Forecolor",
				"the unknown property is left out of its rule, the rest stays");
		}

		// a missing file: null, with one error
		const std::size_t errors = f.log.errors.size();
		CHECK(gui::StyleSheet::load(f.system, "guitest/styles/no-such.styles") == nullptr && f.log.errors.size() == errors + 1,
			"a missing file gives no sheet and one error");
		CHECK(f.sheet("<Nothing/>") == nullptr && f.log.errors.size() == errors + 2, "a file with no <Styles> root gives none");
		CHECK(f.sheet("<Styles><Style") == nullptr && f.log.errors.size() == errors + 3, "text that is not XML gives none");

		// a hover that moves the window may lose the hover: warned, kept
		std::shared_ptr<gui::StyleSheet> loop = f.sheet(
			"<Styles><Style select='Button:hovered'><Pos>0 4</Pos></Style><Style select='Button:pressed'><Size>10 10</Size></Style>"
			"<Style select='Button'><Pos>0 4</Pos></Style></Styles>", "loop");
		CHECK(loop && loop->rules().size() == 3 && f.warningsWith("loop: Button:hovered") == 1 && f.warningsWith("loop: Button:pressed") == 1
			&& f.warningsWith("loop: Button:") == 2, "a :hovered or :pressed rule that sets Pos or Size warns and stays");
		// a rule that names a part has no part to reach yet: it never matches
		std::shared_ptr<gui::StyleSheet> parts = f.sheet("<Styles><Style select='Slider::track'><Backcolor>1 0 0 1</Backcolor></Style></Styles>");
		found.clear();
		if (parts) parts->candidates({ "Slider", "WindowBase" }, {}, "", found);
		CHECK(parts && found.empty(), "a part rule is no candidate for the window");
	}
}

namespace
{
	std::string rule(const char* select, const char* body)
	{
		return std::string("<Style select='") + select + "'>" + body + "</Style>";
	}

	const char* const red = "1 0 0 1";
	const char* const green = "0 1 0 1";
	const char* const blue = "0 0 1 1";
	const char* const white = "1 1 1 1";

	void test_cascade()
	{
		namespace State = gui::State;
		{
			Fixture f;
			CHECK(f.system.loadXml("guitest/test.xml") != nullptr, "the gallery loads");
			f.system.updateStyles();
			std::size_t styled = 0, all = 0;
			std::vector<gui::WindowBase*> stack{ &f.system.getRootWindow() };
			while (!stack.empty())
			{
				gui::WindowBase* w = stack.back();
				stack.pop_back();
				++all;
				if (w->hasStyleData()) ++styled;
				for (const gui::window_ptr& c : w->getChildren())
					stack.push_back(c.get());
			}
			CHECK(all > 50 && styled == 0 && f.system.styles().pending() == 0, "with no sheet no window has style data");
		}
		{
			Fixture f;
			f.add(rule("Button", "<Forecolor>1 0 0 1</Forecolor>"));
			gui::WindowBase* button = f.make("Button");
			gui::WindowBase* image = f.make("ImageButton");
			gui::WindowBase* label = f.make("Label");
			gui::StyleValue before;
			f.system.updateStyles();
			CHECK(f.shows(*button, "Forecolor", red) && f.shows(*image, "Forecolor", red), "a type rule colours a Button and an ImageButton");
			CHECK(!f.shows(*label, "Forecolor", red), "and not a Label");
		}
		{
			Fixture f;
			f.add(rule("Button:hovered", "<Backcolor>1 0 0 1</Backcolor>"), "scheme");
			f.add(rule("Button", "<Backcolor>0 1 0 1</Backcolor>"));
			gui::WindowBase* b = f.make("Button");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", green), "the app rule at rest");
			b->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", red), "a state rule in the scheme beats a stateless one in the app");
			b->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", green), "leave: the hover gone, the earlier colour is back");
		}
		{
			Fixture f;
			f.add(rule("Button:hovered", "<Backcolor>1 0 0 1</Backcolor>") + rule("Button:pressed", "<Backcolor>0 1 0 1</Backcolor>")
				+ rule("Button:pressed:focused", "<Forecolor>0 0 1 1</Forecolor>"));
			gui::WindowBase* b = f.make("Button");
			b->setStateBits(State::Hovered | State::Pressed, true);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", green), ":pressed outweighs :hovered");
			CHECK(!f.shows(*b, "Forecolor", blue), "pressed:focused needs both bits");
			b->setStateBits(State::Focused, true);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Forecolor", blue), "with both, it applies");
			f.add(rule("Button:disabled", "<Backcolor>0 0 1 1</Backcolor>"));
			b->setStateBits(State::Disabled, true);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", blue), ":disabled outweighs both");
		}
		{
			Fixture f;
			f.add(rule("Button", "<Backcolor>1 0 0 1</Backcolor>"), "app");
			f.add(rule("Button", "<Backcolor>0 1 0 1</Backcolor>"), "scheme");
			gui::WindowBase* b = f.make("Button");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", red), "origin: the app layer beats the scheme, whatever the load order");
		}
		{
			Fixture f;
			f.add(rule("#Ok", "<Backcolor>1 0 0 1</Backcolor>") + rule(".danger", "<Backcolor>0 1 0 1</Backcolor><Forecolor>0 1 0 1</Forecolor>")
				+ rule("Button", "<Backcolor>0 0 1 1</Backcolor><Forecolor>0 0 1 1</Forecolor>")
				+ rule("Button", "<Forecolor>1 1 1 1</Forecolor>"));
			gui::WindowBase* ok = f.make("Button", "Ok");
			gui::WindowBase* other = f.make("Button", "Other");
			ok->addClass("danger");
			other->addClass("danger");
			gui::WindowBase* plain = f.make("Button", "Plain");
			f.system.updateStyles();
			CHECK(f.shows(*ok, "Backcolor", red) && f.shows(*other, "Backcolor", green) && f.shows(*plain, "Backcolor", blue),
				"selector weight: #Ok beats .danger beats Button, in any order in the sheet");
			CHECK(f.shows(*plain, "Forecolor", white), "source order: the later Button rule wins");
			other->removeClass("danger");
			f.system.updateStyles();
			CHECK(f.shows(*other, "Backcolor", blue) && f.shows(*other, "Forecolor", white), "removeClass takes the class's rule back");
			plain->addClass("danger");
			CHECK(f.shows(*plain, "Backcolor", blue), "addClass waits for the flush");
			f.system.updateStyles();
			CHECK(f.shows(*plain, "Backcolor", green) && plain->hasClass("danger") && plain->getClasses() == "danger", "and applies at it");
			plain->setClasses("b a  a");
			CHECK(plain->getClasses() == "a b" && !plain->hasClass("danger"), "setClasses sorts and drops repeats");
		}
		{
			Fixture f;
			f.add(rule("ProbeWindow:hovered", "<Level>0.5</Level>"));
			ProbeWindow* p = f.probe();
			f.system.updateStyles();
			const int sets = p->levelSets;
			const std::size_t resolves = f.system.styles().resolveCount();
			for (int i = 0; i < 11; ++i)
				p->setStateBits(State::Hovered, i % 2 == 0);
			CHECK(f.system.styles().pending() == 1, "eleven flips queue the window once");
			f.system.updateStyles();
			CHECK(f.system.styles().resolveCount() <= resolves + 1 && p->levelSets == sets + 1, "and cost one resolve and one setter call");
			CHECK(p->level == 0.5f, "the hovered rule applies");

			const std::size_t r2 = f.system.styles().resolveCount();
			const int s2 = p->levelSets;
			p->setStateBits(State::Focused, true);
			f.system.updateStyles();
			CHECK(f.system.styles().resolveCount() == r2 && p->levelSets == s2, "a state no rule mentions builds nothing and sets nothing");

			p->setStateBits(State::Hovered, false);
			p->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(p->levelSets == s2, "a flap before the flush calls no setter");
		}
		{
			Fixture f;
			f.add(rule(".a", "<Backcolor>1 0 0 1</Backcolor>"));
			const std::size_t matches = f.system.styles().matchCount();
			for (int i = 0; i < 100; ++i)
				f.make("Button")->addClass("a");
			f.system.updateStyles();
			CHECK(f.system.styles().matchCount() == matches + 1, "100 Buttons with the same classes share one match");
		}
		{
			Fixture f;
			gui::WindowBase* b = f.make("Button");
			f.system.updateStyles();
			gui::StyleValue before;
			CHECK(!f.shows(*b, "Backcolor", red), "a colour of its own at first");
			std::shared_ptr<gui::StyleSheet> s = f.add(rule("Button", "<Backcolor>1 0 0 1</Backcolor>"));
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", red), "a sheet added later styles windows that exist");
			f.system.styles().removeSheet(s);
			f.system.updateStyles();
			CHECK(!f.shows(*b, "Backcolor", red) && !b->hasStyleData(), "removed, they return to their earlier values");

			f.add(rule("Label", "<Forecolor>0 0 1 1</Forecolor>"));
			gui::window_ptr late = f.system.getWindowManager().createWindow("Label", "late");
			f.system.updateStyles();
			CHECK(!f.shows(*late, "Forecolor", blue), "a window out of the tree is not styled");
			f.system.getRootWindow().add(late);
			f.system.updateStyles();
			CHECK(f.shows(*late, "Forecolor", blue), "it is once it joins the tree");
		}
		{
			Fixture f;
			f.add(rule(".x", "<Backcolor>red</Backcolor><Forecolor>0 1 0 1</Forecolor>"), "app", "late.styles");
			std::vector<gui::WindowBase*> panels;
			for (int i = 0; i < 5; ++i)
			{
				panels.push_back(f.make("Panel"));
				panels.back()->addClass("x");
			}
			gui::WindowBase* button = f.make("Button");
			button->addClass("x");
			f.system.updateStyles();
			CHECK(f.warningsWith("late.styles: .x: ") == 1, "a value a property cannot read warns once, naming the sheet and the selector");
			CHECK(f.shows(*panels[4], "Forecolor", green) && f.shows(*button, "Forecolor", green), "and the rule's other declarations apply");
		}
	}
}

namespace
{
	gui::WindowBase* find(gui::WindowBase& from, const char* path)
	{
		gui::WindowBase* w = &from;
		std::string rest = path;
		while (w && !rest.empty())
		{
			const std::size_t slash = rest.find('/');
			const std::string name = rest.substr(0, slash);
			rest = slash == std::string::npos ? std::string() : rest.substr(slash + 1);
			w = w->child(name).get();
		}
		CHECK(w != nullptr, "finds the window");
		return w;
	}

	void test_own_values()
	{
		namespace State = gui::State;
		{
			Fixture f;
			f.add(rule("Button", "<Forecolor>1 0 0 1</Forecolor><Backcolor>0 0 1 1</Backcolor>")
				+ rule("Button:hovered", "<Forecolor>0 0 1 1</Forecolor><Backcolor>1 1 1 1</Backcolor>")
				+ rule(".title", "<Font>BigDefault</Font>")
				+ rule("Label", "<Forecolor>1 0 0 1</Forecolor>"));
			if (!CHECK(f.system.loadXml("guitest/styles/own.xml") != nullptr, "the layout loads")) return;
			f.system.updateStyles();
			gui::WindowBase& root = f.system.getRootWindow();

			gui::WindowBase* own = find(root, "Own");
			CHECK(f.shows(*own, "Forecolor", green), "an instance node's own value beats a stateless sheet rule");
			own->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(f.shows(*own, "Forecolor", blue), "a :hovered rule wins over it while hovered");
			own->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			CHECK(f.shows(*own, "Forecolor", green), "and gives the own value back after");

			CHECK(f.shows(*find(root, "Heading"), "Font", "BigDefault"), "a sheet beats a template's <Properties>");

			gui::WindowBase* frame = find(root, "Frame");
			gui::WindowBase* title = find(root, "Frame/Title");
			CHECK(frame->getClasses() == "dialog framed", "the template's root class and the instance's add up");
			CHECK(title->hasClass("big") && f.shows(*title, "Forecolor", green),
				"an instance node naming a template child gives it a class and an own value a stateless rule leaves");

			gui::WindowBase* local = find(root, "Local");
			CHECK(f.shows(*local, "Backcolor", green), "a local stateless <Style> beats a sheet's stateless rule");
			CHECK(f.shows(*local, "TextGlowSize", "4"), "a local :hovered style waits for the hover (4 is the default)");
			local->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(f.shows(*local, "TextGlowSize", "7"), "and applies with it");
			CHECK(f.shows(*local, "Backcolor", white), "a sheet's :hovered rule beats the local stateless one");
			local->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			CHECK(f.shows(*local, "TextGlowSize", "4") && f.shows(*local, "Backcolor", green), "the hover gone, both are back");

			CHECK(find(root, "Classes")->getClasses() == "a b", "class=\"b a\" gives \"a b\"");
		}
		{
			Fixture f;
			f.add(rule("Button", "<Forecolor>1 0 0 1</Forecolor>") + rule("Button:hovered", "<Forecolor>0 0 1 1</Forecolor>"));
			gui::WindowBase* b = f.make("Button");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Forecolor", red), "styled");
			b->setForeColor(gui::Color(1.f, 1.f, 0.f, 1.f));
			b->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Forecolor", blue), "the hover shows over a direct write");
			b->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Forecolor", "1 1 0 1"), "a direct write is the window's own: it comes back, not the sheet's value");
		}
		{
			Fixture f;
			f.add(rule("ProbeWindow:hovered", "<Level>0.5</Level>"));
			ProbeWindow* p = f.probe();
			p->level = 0.25f;
			f.system.updateStyles();
			p->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(p->level == 0.5f, "a property only a :hovered rule sets");
			p->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			CHECK(p->level == 0.25f, "returns to its base value");
		}
		{
			Fixture f;
			const std::size_t marks = f.system.styles().markOwnCount();
			CHECK(f.system.loadXml("guitest/test.xml") != nullptr, "the gallery loads");
			f.system.updateStyles();
			CHECK(f.system.styles().markOwnCount() == marks && !find(f.system.getRootWindow(), "Animation")->hasStyleData(),
				"with no sheet, no class and no <Style>, the loader marks nothing");
		}
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: style_test <bin/data directory>\n");
		return 2;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	registerProbeWindow();
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_selectors();
	test_sheets();
	test_cascade();
	test_own_values();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
