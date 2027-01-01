// Cascading styles: selectors, sheets, the engine's cascade, own values,
// transitions, variables, reset and reload.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/styleselector.h"
#include "src/eventtypes.h"
#include "src/propertytable.h"
#include "src/styleengine.h"
#include "src/stylesheet.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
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

		explicit Fixture(const char* scheme = "default", gui::filesystem_ptr files = gui::filesystem_ptr())
			: fs(files ? files : std::make_shared<DiskFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, scheme, nullptr, log)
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
		using gui::StyleSelector;
		namespace State = gui::State;
		StyleSelector s;
		std::string error;

		CHECK(StyleSelector::parse("Button.danger:hovered", s, error), "a compound with type, class and state parses");
		CHECK(s.type == "Button" && s.classes == std::vector<std::string>{ "danger" } && s.states == State::Hovered
			&& s.name.empty() && s.part.empty(), "its parts");
		CHECK(s.weight() == 0x101, "type and one class weigh 0x101");

		CHECK(StyleSelector::parse("#OkButton", s, error) && s.name == "OkButton" && s.type.empty(), "a name parses");
		CHECK(s.weight() == 0x10000, "a name weighs 0x10000");
		CHECK(StyleSelector::parse(".b.a.b", s, error) && s.classes == (std::vector<std::string>{ "a", "b" }), "classes come sorted, once each");
		CHECK(StyleSelector::parse(".a.b", s, error) && s.weight() == 0x200, "two classes weigh 0x200");
		CHECK(StyleSelector::parse("Button:pressed:focused", s, error) && s.states == (State::Pressed | State::Focused), "several states");
		CHECK(StyleSelector::parse("Button:Hovered", s, error) && s.states == State::Hovered, "a state name in any case");
		CHECK(StyleSelector::parse("Slider::track", s, error) && s.type == "Slider" && s.part == "track", "a part");
		CHECK(StyleSelector::parse(" Button ", s, error) && s.type == "Button", "space around the compound");

		const char* bad[] = { "", "   ", "Button Label", "Panel > Button", "Button:glowing", "..a", "#", "Button::",
			"#a#b", "Slider::track:hovered", "Button!", ".", ":" };
		for (const char* text : bad)
		{
			error.clear();
			const bool ok = StyleSelector::parse(text, s, error);
			if (!CHECK(!ok && !error.empty(), "a broken selector is refused with a message"))
				printf("    selector '%s'\n", text);
		}
		StyleSelector::parse("Button Label", s, error);
		CHECK(error.find("combinators are not supported") != std::string::npos, "a space names combinators");
		StyleSelector::parse("Panel > Button", s, error);
		CHECK(error.find("combinators are not supported") != std::string::npos, "so does '>'");

		const std::vector<std::string> imageButton{ "ImageButton", "Button", "Label", "WindowBase" };
		const std::vector<std::string> label{ "Label", "WindowBase" };
		const std::vector<std::string> none;
		StyleSelector::parse("Button", s, error);
		CHECK(s.matches(imageButton, none, "x"), "a type matches a derived class");
		CHECK(!s.matches(label, none, "x"), "and not a base");
		StyleSelector::parse(".a.b", s, error);
		CHECK(s.matches(label, { "a", "b", "c" }, ""), "classes match a superset");
		CHECK(!s.matches(label, { "a" }, ""), "and not a subset");
		StyleSelector::parse("#Ok", s, error);
		CHECK(s.matches(label, none, "Ok") && !s.matches(label, none, "Cancel"), "a name matches exactly");
		StyleSelector::parse("Button:hovered", s, error);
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

		// bad sheet input: three warnings at load, the good rules all kept
		const std::size_t warnings = f.log.warnings.size();
		std::shared_ptr<gui::StyleSheet> bad = gui::StyleSheet::load(f.system, "guitest/styles/bad.styles");
		if (CHECK(bad != nullptr, "a sheet with bad input loads"))
		{
			CHECK(f.log.warnings.size() == warnings + 3, "three warnings at load");
			CHECK(f.warningsWith("guitest/styles/bad.styles: Button Label: combinators") == 1, "the broken selector, with its file");
			CHECK(f.warningsWith("NoSuchProp") == 1, "the unknown property");
			CHECK(f.warningsWith("guitest/styles/bad.styles: .x: no window type has a property Backcolour") == 1,
				"a misspelt property in a rule with no type, with its file and selector");
			CHECK(bad->rules().size() == 4 && bad->rules()[3].declarations.size() == 1, "the four rules with a good selector stay, the misspelt declaration left out");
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
			gui::WindowBase* row = f.system.getRootWindow().child("Styles").get();
			while (!stack.empty())
			{
				gui::WindowBase* w = stack.back();
				stack.pop_back();
				++all;
				if (w->hasStyleData()) ++styled;
				for (const gui::window_ptr& c : w->getChildren())
					if (c.get() != row)	// its buttons have classes
						stack.push_back(c.get());
			}
			CHECK(all > 50 && styled == 0 && f.system.styles().pending() == 0, "with no sheet no window without a class has style data");
			CHECK(row && row->child("Go")->hasStyleData() && row->child("Glow")->hasStyleData() && !row->child("Theme")->hasStyleData(),
				"the Styles row's buttons with a class have it, the one without has none");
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
			// a name with spaces in it is several classes, never one that
			// shares a match with them
			Fixture f;
			f.add(rule(".a.b", "<Backcolor>1 0 0 1</Backcolor>"));
			gui::WindowBase* both = f.make("Button");
			both->addClass("a");
			both->addClass("b");
			f.system.updateStyles();
			gui::WindowBase* spaced = f.make("Button");
			spaced->addClass(" a  b ");
			f.system.updateStyles();
			CHECK(spaced->getClasses() == "a b" && spaced->hasClass("a") && f.shows(*spaced, "Backcolor", red),
				"addClass with spaces adds each word");
			CHECK(spaced->hasClass("b a") && spaced->hasClass(" a ") && !spaced->hasClass("a c") && !spaced->hasClass("  "),
				"hasClass with spaces: true when the window has every word");
			spaced->removeClass("b a");
			f.system.updateStyles();
			CHECK(spaced->getClasses().empty() && !f.shows(*spaced, "Backcolor", red), "removeClass with spaces removes each word");
			gui::WindowBase* direct = f.make("Button");
			f.system.styles().setClasses(*direct, { "a b" });
			CHECK(direct->getClasses() == "a b" && direct->hasClass("b"), "StyleEngine::setClasses splits a name with spaces too");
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

			// a layout loaded again: its windows are new, their match is not
			while (!f.system.getRootWindow().getChildren().empty())
				f.system.getRootWindow().remove(f.system.getRootWindow().getChildren().front());
			f.make("Button")->addClass("a");
			f.system.updateStyles();
			CHECK(f.system.styles().matchCount() == matches + 1, "a match outlives the windows that used it");

			// a class for every window: the cache stays bounded
			for (int i = 0; i < 5000; ++i)
				f.make("Button")->addClass("k" + std::to_string(i));
			f.system.updateStyles();
			CHECK(f.system.styles().matchCacheSize() <= 4096, "the match cache keeps at most 4096 entries");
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
			f.system.styles().addSheet(s, "app");	// a second copy
			f.system.styles().removeSheet(s);
			f.system.updateStyles();
			CHECK(!f.shows(*b, "Backcolor", red) && !b->hasStyleData(), "removed, every copy, they return to their earlier values");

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

	// Forced states (DevTools' :hov box): the style engine matches them as
	// if set, and the window's own state bits never show them.
	void test_forced_states()
	{
		namespace State = gui::State;
		Fixture f;
		f.add(rule("Button:hovered", "<Backcolor>1 0 0 1</Backcolor>") + rule("Button", "<Backcolor>0 1 0 1</Backcolor>"));
		gui::WindowBase* b = f.make("Button");
		f.system.updateStyles();
		CHECK(f.shows(*b, "Backcolor", green), "forced: at rest");
		b->setForcedStates(State::Hovered);
		f.system.updateStyles();
		CHECK(f.shows(*b, "Backcolor", red) && (b->getStateMask() & State::Hovered) == 0 && b->getForcedStates() == gui::State::Hovered,
			"forced: the hovered rule applies, and the state bits do not show it");
		b->setStateBits(State::Hovered, true);
		b->setStateBits(State::Hovered, false);
		f.system.updateStyles();
		CHECK(f.shows(*b, "Backcolor", red), "forced: a control's own change of the bit leaves it forced");
		b->setForcedStates(0);
		f.system.updateStyles();
		CHECK(f.shows(*b, "Backcolor", green), "forced: cleared, the rest colour is back");
	}

	void test_own_values()
	{
		namespace State = gui::State;
		{
			Fixture f;
			f.add(rule("Button", "<Forecolor>1 0 0 1</Forecolor><Backcolor>0 0 1 1</Backcolor>")
				+ rule("Button:hovered", "<Forecolor>0 0 1 1</Forecolor><Backcolor>1 1 1 1</Backcolor>")
				+ rule(".title", "<Font>bigdefault</Font>")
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

		}
		{
			// <Area> sets Pos and Size, <TextGlow size> the glow's colour and size
			Fixture f;
			f.add(rule("Button", "<Size>50 20</Size><TextGlowColor>1 0 0 1</TextGlowColor><TextGlowSize>9</TextGlowSize>"));
			if (!CHECK(f.system.loadXml("guitest/styles/own.xml") != nullptr, "the layout loads")) return;
			f.system.updateStyles();
			gui::WindowBase* placed = find(f.system.getRootWindow(), "Placed");
			CHECK(f.shows(*placed, "Size", "210 60") && f.shows(*placed, "TextGlowColor", green) && f.shows(*placed, "TextGlowSize", "3"),
				"the values of <Area> and <TextGlow> are the window's own");
			CHECK(f.shows(*find(f.system.getRootWindow(), "Own"), "Size", "50 20"), "a window without <Area> takes the rule's size");
		}
		{
			Fixture f;
			f.add(rule("Button", "<Forecolor>1 0 0 1</Forecolor><Backcolor>0 0 1 1</Backcolor>")
				+ rule("Button:hovered", "<Forecolor>0 0 1 1</Forecolor><Backcolor>1 1 1 1</Backcolor>")
				+ rule(".title", "<Font>bigdefault</Font>")
				+ rule("Label", "<Forecolor>1 0 0 1</Forecolor>"));
			if (!CHECK(f.system.loadXml("guitest/styles/own.xml") != nullptr, "the layout loads")) return;
			f.system.updateStyles();
			gui::WindowBase& root = f.system.getRootWindow();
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
			// the Styles row's three buttons with a class: Pos, Size (from <Area>) and Text each
			CHECK(f.system.styles().markOwnCount() == marks + 9 && !find(f.system.getRootWindow(), "Animation")->hasStyleData(),
				"with no sheet, the loader marks only windows with a class or a <Style>");
		}
		{
			// a layout that a template's script loads as the template loads
			// is no template: its <Properties> are own values
			Fixture f;
			f.add(rule("Button", "<Forecolor>1 0 0 1</Forecolor>"));
			CHECK(f.system.loadXml("guitest/styles/scripted-host.xml") != nullptr, "the layout loads");
			f.system.updateStyles();
			gui::WindowBase* inner = f.system.getRootWindow().child("Inner").get();
			CHECK(inner && f.shows(*inner, "Forecolor", green), "a layout a template's script loads keeps its own values");
		}
		{
			// more than 16 names, some of them no property: each counted once
			Fixture f;
			f.add(rule("Button", "<Forecolor>1 0 0 1</Forecolor>"));
			gui::WindowBase* b = f.make("Button");
			const char* names[] = { "NoSuchA", "NoSuchB", "Pos", "Size", "Visible", "Text", "Forecolor", "Backcolor",
				"TextGlowColor", "TextGlowSize", "TextOutlineColor", "TextOutlineWidth", "TextShadowColor", "TextShadowOffset",
				"TextShadowSoftness", "Opacity", "Modulate", "Translate", "Scale", "Pivot" };
			std::size_t known = 0;
			for (const char* n : names)
				if (gui::PropertyTable::instance().find(*b, n) != gui::InvalidProp) ++known;
			const std::size_t marks = f.system.styles().markOwnCount();
			f.system.styles().markOwn(*b, names, sizeof(names) / sizeof(names[0]));
			CHECK(known > 16 && f.system.styles().markOwnCount() == marks + known, "markOwn by names counts each property once");
		}
	}
}

namespace
{
	bool near(float a, float b) { return std::fabs(a - b) < 0.02f; }

	void test_variables()
	{
		{
			Fixture f;
			f.add(rule("Button", "<Forecolor>$text</Forecolor>"));
			gui::WindowBase* b = f.make("Button", "b");
			gui::WindowBase* label = f.make("Label", "l");
			f.system.updateStyles();
			const gui::Color text = f.system.getSchemeColor("text", gui::Color(1.f, 0.f, 1.f, 1.f));
			CHECK(b->getForeColor() == text && text != gui::Color(1.f, 0.f, 1.f, 1.f), "$text reads the scheme colour, as getSchemeColor does");
			std::string value;
			CHECK(f.system.styles().getVar("text", value) && !value.empty(), "a scheme colour is a variable");

			const std::size_t matches = f.system.styles().matchCount(), generation = f.system.styles().generation();
			f.system.styles().setVar("text", "1 0 0 1");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Forecolor", red), "setVar applies at the next flush");
			CHECK(f.system.styles().matchCount() == matches + 1 && !label->hasStyleData(), "only the styled window group is matched again");
			CHECK(f.system.styles().generation() == generation + 1, "a variable a sheet uses raises the generation");
			f.system.styles().setVar("nobodyUsesThis", "3");
			CHECK(f.system.styles().generation() == generation + 1 && f.system.styles().pending() == 0, "one no sheet uses changes nothing");
		}
		{
			Fixture f;
			f.add(rule("Button", "<Forecolor>$undefined</Forecolor><Backcolor>0 1 0 1</Backcolor>")
				+ rule("Button:hovered", "<Forecolor>$undefined</Forecolor>"), "app", "vars.styles");
			f.make("Button", "one");
			gui::WindowBase* two = f.make("Label", "two");
			two->addClass("x");
			gui::WindowBase* b = f.make("Button", "b");
			f.system.updateStyles();
			CHECK(f.warningsWith("vars.styles") == 1 && f.warningsWith("$undefined") == 1, "an undefined variable warns once for the sheet");
			CHECK(f.warningsWith("vars.styles: Button: no variable $undefined") == 1, "naming the first rule that uses it");
			CHECK(f.shows(*b, "Backcolor", green), "the rule's other declarations apply");
			f.system.styles().setVar("undefined", "0 0 1 1");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Forecolor", blue), "defining the variable later applies it");
		}
		{
			// pretty-printed XML puts space and line ends around a value
			Fixture f;
			std::shared_ptr<gui::StyleSheet> s = f.add(rule("Button", "<Forecolor>\n\t\t$accent \n\t</Forecolor>"), "app", "spaced.styles");
			f.system.styles().setVar("accent", "0 0 1 1");
			gui::WindowBase* b = f.make("Button", "b");
			f.system.updateStyles();
			CHECK(s && s->usesVariable("accent") && f.shows(*b, "Forecolor", blue) && f.warningsWith("spaced.styles") == 0,
				"a variable with space and line ends around it reads as one");
			f.system.styles().setVar("accent", "1 0 0 1");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Forecolor", red), "and setVar restyles it");
		}
		{
			// the engine keeps the styled windows in a list; a variable and
			// resetAll walk it. Windows leave it from its ends and its middle.
			Fixture f;
			f.add(rule("Button", "<Forecolor>$accent</Forecolor>"));
			f.system.styles().setVar("accent", "0 0 1 1");
			gui::WindowBase* root = &f.system.getRootWindow();
			gui::WindowBase* made[5];
			for (int i = 0; i < 5; ++i)
				made[i] = f.make("Button", ("b" + std::to_string(i)).c_str());
			f.system.updateStyles();
			const auto walked = [&](const char* colour) {
				f.system.styles().setVar("accent", colour);
				f.system.updateStyles();
				for (gui::WindowBase* w : made)
					if (w && !f.shows(*w, "Forecolor", colour))
						return false;
				f.system.styles().resetAll();
				f.system.updateStyles();
				return true;
			};
			const int order[] = { 4, 2, 0, 3, 1 }; // the newest, a middle one, the oldest, the rest
			bool reached = walked("1 0 0 1");
			for (int at : order)
			{
				root->remove(made[at]->ptr());
				made[at] = nullptr;
				reached = reached && walked(at % 2 ? "0 1 0 1" : "1 0 0 1") && walked("0 0 1 1");
			}
			CHECK(reached, "a variable reaches every styled window left as others are removed");
			gui::WindowBase* late = f.make("Button", "late");
			f.system.styles().setVar("accent", "1 0 0 1");
			f.system.updateStyles();
			CHECK(f.shows(*late, "Forecolor", red), "and a window styled after the list emptied");
		}
		{
			Fixture f("styletest");
			gui::WindowBase* b = f.make("Button", "b");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", "0 0.5 1 1"), "a scheme's <Styles> and <Vars> style a window made afterwards");
			CHECK(f.log.warnings.empty(), "with nothing to warn about");
		}
	}

	/// A disk filesystem whose names under "tmp/" are files in a scratch
	/// directory, so a test can rewrite a sheet as an editor would.
	struct ScratchFilesystem : DiskFilesystem
	{
		std::string scratch;	// ends in '/'; tmp/x is scratch + "tmp/x"

		ScratchFilesystem(const std::string& root, const std::string& dir) : DiskFilesystem(root), scratch(dir) {}

		std::string load_text(const std::string& filename) override
		{
			if (filename.compare(0, 4, "tmp/") != 0)
				return DiskFilesystem::load_text(filename);
			std::ifstream in(scratch + filename, std::ios::binary);
			return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
		}

		void write(const std::string& name, const std::string& text)
		{
			std::ofstream out(scratch + name, std::ios::binary | std::ios::trunc);
			out << text;
		}
	};

	void test_reset_reload_explain()
	{
		namespace State = gui::State;
		{
			Fixture f;
			f.add(rule("Button:hovered", "<Backcolor>1 0 0 1</Backcolor>"));
			gui::WindowBase* b = f.make("Button", "b");
			gui::WindowBase* other = f.make("Button", "other");
			const gui::Color before = b->getBackColor();
			const gui::PropId back = gui::PropertyTable::instance().find(*b, "Backcolor");
			b->setStateBits(State::Hovered, true);
			other->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			f.system.animator().animateTo(*b, back, gui::StyleValue::of(gui::Color(0.f, 0.f, 1.f, 1.f)), 5.f);
			f.system.animator().animateTo(*other, back, gui::StyleValue::of(gui::Color(0.f, 0.f, 1.f, 1.f)), 5.f);
			// a property no rule sets: the reset leaves it where the track left it
			const gui::PropId fore = gui::PropertyTable::instance().find(*b, "Forecolor");
			const gui::Color foreBefore = b->getForeColor();
			f.system.animator().animateTo(*b, fore, gui::StyleValue::of(gui::Color(0.f, 0.f, 1.f, 1.f)), 5.f);
			f.system.tick(1.f);
			CHECK(!f.shows(*b, "Backcolor", red), "an explicit track moves the hovered colour");
			const gui::Color foreMid = b->getForeColor();
			f.system.styles().resetStyles(*b);
			CHECK(!f.system.animator().find(*b, fore) && b->getForeColor() == foreMid && foreMid != foreBefore
				&& f.system.styles().origin(*b, fore) != gui::StyleExplanation::Own,
				"resetStyles: a property no rule covers keeps the value on screen, not as an own value");
			CHECK(!f.system.animator().find(*b, back) && f.shows(*b, "Backcolor", red), "resetStyles: no track, the hover value on screen");
			CHECK(f.system.animator().isRunning(f.system.animator().find(*other, back)), "another window's track runs on");
			b->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			CHECK(b->getBackColor() == before, "the cancelled track left no own value: the leave gives the base back");
			f.system.styles().resetAll();
			CHECK(!f.system.animator().find(*other, back) && f.shows(*other, "Backcolor", red), "resetAll resets every styled window");
		}
		{
			// a layout's own value no rule has reached yet, then a track over it
			Fixture f;
			f.add(rule("Button:hovered", "<Forecolor>1 0 0 1</Forecolor>"));
			if (!CHECK(f.system.loadXml("guitest/styles/own.xml") != nullptr, "the layout loads")) return;
			f.system.updateStyles();
			gui::WindowBase* own = find(f.system.getRootWindow(), "Own");
			const gui::PropId fore = gui::PropertyTable::instance().find(*own, "Forecolor");
			f.system.animator().animateTo(*own, fore, gui::StyleValue::of(gui::Color(0.f, 0.f, 1.f, 1.f)), 4.f);
			f.system.tick(1.f);
			f.system.styles().resetStyles(*own);
			f.system.updateStyles();
			CHECK(f.shows(*own, "Forecolor", green), "resetStyles during a track gives the layout's own value back");
		}
		{
			const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("gamegui_style_test_" + std::to_string((unsigned long)std::hash<std::string>()(g_root) % 100000));
			std::filesystem::create_directories(dir / "tmp");
			std::shared_ptr<ScratchFilesystem> files = std::make_shared<ScratchFilesystem>(g_root, dir.generic_string() + "/");
			files->write("tmp/reload.styles", "<Styles>" + rule("Button", "<Backcolor>1 0 0 1</Backcolor>") + "</Styles>");
			Fixture f("default", files);
			std::shared_ptr<gui::StyleSheet> sheet = gui::StyleSheet::load(f.system, "tmp/reload.styles");
			CHECK(sheet != nullptr, "the scratch sheet loads");
			f.system.styles().addSheet(sheet);
			gui::WindowBase* b = f.make("Button", "b");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", red), "the first text");

			files->write("tmp/reload.styles", "<Styles>" + rule("Button", "<Backcolor>0 0 1 1</Backcolor>") + "</Styles>");
			CHECK(f.system.styles().reload((dir / "tmp" / "reload.styles").string()), "reload by the path a watcher gives");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", blue), "styled windows show the new text");

			files->write("tmp/reload.styles", "this is not < xml");
			f.log.quiet = true;
			CHECK(!f.system.styles().reload("tmp/reload.styles"), "a rewrite that is not XML is refused");
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", blue), "and the old look stays");
			CHECK(!f.system.styles().reload("guitest/styles/none.styles"), "a file no sheet came from: false");
			f.log.errors.clear();

			files->write("tmp/reload.styles", "<Styles>" + rule("Button", "<Backcolor>0 1 0 1</Backcolor>") + "</Styles>");
			CHECK(f.system.styles().reload("tmp/reload.styles"), "the sheet reloads by its own name");
			f.system.styles().removeSheet(sheet);
			f.system.updateStyles();
			CHECK(!f.shows(*b, "Backcolor", green), "the sheet object that was reloaded is the one the engine holds");
			std::error_code ignored;
			std::filesystem::remove_all(dir, ignored);
		}
		{
			Fixture f;
			f.add(rule("Button", "<Backcolor>1 0 0 1</Backcolor>") + rule(".dialog", "<Backcolor>0 0 1 1</Backcolor>"));
			CHECK(f.system.loadXml("guitest/styles/own.xml") != nullptr, "the layout loads");
			f.system.updateStyles();
			gui::WindowBase* own = find(f.system.getRootWindow(), "Own");
			gui::WindowBase* local = find(f.system.getRootWindow(), "Local");
			gui::WindowBase* frame = find(f.system.getRootWindow(), "Frame");
			const bool first = own && local && frame && f.shows(*own, "Backcolor", red) && f.shows(*local, "Backcolor", green)
				&& f.shows(*frame, "Backcolor", blue);
			CHECK(first, "the first load is styled");
			f.system.reset(false, true);
			CHECK(f.system.loadXml("guitest/styles/own.xml") != nullptr, "the layout loads again");
			f.system.updateStyles();
			own = find(f.system.getRootWindow(), "Own");
			local = find(f.system.getRootWindow(), "Local");
			frame = find(f.system.getRootWindow(), "Frame");
			CHECK(own && local && frame && f.shows(*own, "Backcolor", red) && f.shows(*local, "Backcolor", green)
				&& f.shows(*frame, "Backcolor", blue), "after reset(false, true) the layout is styled as the first load was");
			CHECK(f.system.styles().pending() == 0, "after one flush");
		}
		{
			Fixture f;
			f.add(rule("Button:hovered", "<Backcolor>1 0 0 1</Backcolor>"), "scheme", "scheme.styles");
			f.add(rule("Button", "<Backcolor>0 1 0 1</Backcolor>"), "app", "app.styles");
			gui::WindowBase* b = f.make("Button", "b");
			b->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			gui::StyleExplanation e = f.system.styles().explain(*b, "Backcolor");
			CHECK(e.origin == gui::StyleExplanation::Styled && e.entries.size() == 2, "explain: styled, two declarations");
			CHECK(e.entries.size() == 2 && e.entries[0].source == "scheme.styles" && e.entries[0].selector == "Button:hovered"
				&& e.entries[0].won && e.entries[0].value == "1 0 0 1", "the :hovered rule comes first and won");
			CHECK(e.entries.size() == 2 && e.entries[1].source == "app.styles" && e.entries[1].selector == "Button" && !e.entries[1].won,
				"then the app rule");
			CHECK(f.shows(*b, "Backcolor", e.value.c_str()), "the value is the one on screen");

			b->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			b->setBackColor(gui::Color(1.f, 1.f, 0.f, 1.f));
			f.system.updateStyles();
			e = f.system.styles().explain(*b, "Backcolor");
			CHECK(e.origin == gui::StyleExplanation::Own && e.entries.size() == 1 && !e.entries[0].won, "an own value: Own, the rule lost");

			f.system.animator().animateTo(*b, gui::PropertyTable::instance().find(*b, "Backcolor"),
				gui::StyleValue::of(gui::Color(0.f, 0.f, 1.f, 1.f)), 5.f);
			e = f.system.styles().explain(*b, "Backcolor");
			CHECK(e.origin == gui::StyleExplanation::Animated, "during an explicit track: Animated");

			e = f.system.styles().explain(*b, "NoSuchProperty");
			CHECK(e.origin == gui::StyleExplanation::Base && e.entries.empty() && e.value.empty(), "a property the window lacks");
			gui::WindowBase* label = f.make("Label", "l");
			e = f.system.styles().explain(*label, "Backcolor");
			CHECK(e.origin == gui::StyleExplanation::Base && e.entries.empty() && !e.value.empty(), "an unstyled window: Base, its value");
		}
	}

	void test_reset_bits()
	{
		namespace State = gui::State;
		Fixture f;
		gui::WindowBase* b = f.make("Button", "kept");
		b->setArea(gui::Rect(10, 10, 110, 40));
		gui::window_ptr kept = b->ptr();
		f.system.queryInputFocus(b);
		gui::event move = {};
		move.mouse.type = gui::event_mouse | gui::mouse_move;
		move.mouse.x = 20;
		move.mouse.y = 20;
		f.system.handle_event(move);
		CHECK(b->hasState(State::Focused) && b->hasState(State::Hovered), "focused and hovered through the system");
		f.system.reset();
		CHECK(!kept->hasState(State::Focused) && !kept->hasState(State::Hovered), "a window a host keeps across a reset loses both bits");
	}

	void test_transitions()
	{
		namespace State = gui::State;
		const gui::Color black(0.f, 0.f, 0.f, 1.f);
		const std::string sheet = rule("Button", "<Transitions properties='Backcolor' duration='1' easing='linear'/>")
			+ rule("Button:hovered", "<Backcolor>1 1 1 1</Backcolor><Forecolor>0 0 1 1</Forecolor>");
		{
			Fixture f;
			f.add(sheet);
			gui::WindowBase* b = f.make("Button", "b");
			b->setArea(gui::Rect(10, 10, 110, 40));
			b->setBackColor(black);
			f.system.draw();
			const gui::PropId back = gui::PropertyTable::instance().find(*b, "Backcolor");

			b->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Forecolor", blue), "a property the transition does not cover switches at once");
			CHECK(f.system.animator().isStyleTrack(f.system.animator().find(*b, back)), "a style track runs on the covered one");
			f.system.tick(0.25f);
			CHECK(near(b->getBackColor().getRed(), 0.25f), "a quarter of a second in: a quarter of the way");

			f.system.tick(0.25f);
			b->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			f.system.tick(0.25f);
			const float falling = b->getBackColor().getRed();
			CHECK(near(falling, 0.25f), "left at half way: a quarter of a second later, a quarter of the way");
			f.system.tick(0.1f);
			CHECK(b->getBackColor().getRed() < falling, "and falling");
			f.system.tick(1.f);
			CHECK(near(b->getBackColor().getRed(), 0.f) && !f.system.animator().find(*b, back), "at the end it is black, the track gone");

			b->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			f.system.tick(2.f);
			b->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			f.system.tick(2.f);
			CHECK(near(b->getBackColor().getRed(), 0.f), "the own value was never anything but black: a later hover returns to black");

			// a style transition stopped from outside the engine
			b->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			f.system.tick(0.25f);
			f.system.animator().cancelAll(*b);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Backcolor", white) && !f.system.animator().find(*b, back), "stopAnimations: the styled value shows at once");
			b->setStateBits(State::Hovered, false);
			f.system.updateStyles();
			f.system.tick(0.25f);
			f.system.animator().clear();
			f.system.updateStyles();
			CHECK(near(b->getBackColor().getRed(), 0.f), "a cleared animator: the styled value shows at once");

			gui::WindowBase* late = f.make("Button", "late");
			late->setArea(gui::Rect(10, 60, 110, 90));
			late->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(f.shows(*late, "Backcolor", white) && !f.system.animator().find(*late, back), "a window not drawn last frame switches with no track");

			gui::WindowBase* explicitly = f.make("Button", "explicit");
			explicitly->setArea(gui::Rect(10, 100, 110, 130));
			explicitly->setBackColor(black);
			f.system.draw();
			gui::StyleValue yellow;
			gui::PropertyTable::instance().parse(back, "1 1 0 1", yellow);
			const gui::AnimHandle h = f.system.animator().animateTo(*explicitly, back, yellow, 1.f, gui::Easing::linear());
			explicitly->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			f.system.tick(0.5f);
			CHECK(f.system.animator().isRunning(h) && near(explicitly->getBackColor().getBlue(), 0.f) && near(explicitly->getBackColor().getRed(), 0.5f),
				"an explicit track keeps writing over a style change");
			f.system.animator().restore(h);
			f.system.updateStyles();
			f.system.tick(1.f);
			CHECK(f.shows(*explicitly, "Backcolor", white), "restored, the hover colour shows");
		}
		{
			Fixture f;
			f.add(rule("Button", "<Transitions duration='1'/>") + rule("Button:hovered", "<Font>bigdefault</Font>"));
			gui::WindowBase* b = f.make("Button", "font");
			b->setArea(gui::Rect(10, 10, 110, 40));
			f.system.draw();
			b->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(f.shows(*b, "Font", "BigDefault"), "a discrete property under a transition switches at once");
		}
		{
			Fixture f;
			f.add(rule("Button:hovered", "<Size>50 50</Size>"));
			gui::WindowBase* a = f.make("Button", "a");
			gui::WindowBase* b = f.make("Button", "b");
			std::weak_ptr<gui::WindowBase> gone = a->ptr();
			struct Remover : gui::events::listener { int calls = 0; } remover;
			gui::WindowBase* root = &f.system.getRootWindow();
			remover.subscribe<gui::events::SizedEvent>([&remover, root, a](gui::events::SizedEvent) {
				if (remover.calls++ == 0) root->remove(a->ptr());
			}, a);
			a->setStateBits(State::Hovered, true);
			b->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(remover.calls >= 1 && gone.expired(), "a window whose handler destroys it during the apply is gone");
			CHECK(f.shows(*b, "Size", "50 50") && f.system.styles().pending() == 0, "the flush completes and the next window gets its values");
		}
		{
			// the handler destroys a window queued after its own
			Fixture f;
			f.add(rule("Button:hovered", "<Size>50 50</Size>"));
			gui::WindowBase* a = f.make("Button", "a");
			gui::WindowBase* b = f.make("Button", "b");
			gui::WindowBase* c = f.make("Button", "c");
			std::weak_ptr<gui::WindowBase> gone = b->ptr();
			struct Remover : gui::events::listener { int calls = 0; } remover;
			gui::WindowBase* root = &f.system.getRootWindow();
			remover.subscribe<gui::events::SizedEvent>([&remover, root, b](gui::events::SizedEvent) {
				if (remover.calls++ == 0) root->remove(b->ptr());
			}, a);
			a->setStateBits(State::Hovered, true);
			b->setStateBits(State::Hovered, true);
			c->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(remover.calls >= 1 && gone.expired() && f.shows(*c, "Size", "50 50") && f.system.styles().pending() == 0,
				"a window destroyed by an earlier window's handler is left out of the flush");
		}
		{
			// a setter's handler that sets local styles on its own window
			// grows the list the apply walks
			Fixture f;
			f.add(rule("Button:hovered", "<Size>50 50</Size><Backcolor>1 0 0 1</Backcolor><Forecolor>1 0 0 1</Forecolor>"
				"<TextGlowSize>9</TextGlowSize><TextOutlineWidth>3</TextOutlineWidth>"));
			gui::WindowBase* a = f.make("Button", "a");
			struct Styler : gui::events::listener { int calls = 0; } styler;
			gui::StyleEngine* styles = &f.system.styles();
			styler.subscribe<gui::events::SizedEvent>([&styler, styles, a](gui::events::SizedEvent) {
				if (styler.calls++ != 0) return;
				const char* props[] = { "Pos", "Opacity", "Modulate", "TextShadowColor", "TextGlowColor", "TextOutlineColor",
					"Translate", "Scale", "Pivot", "Gap", "TabIndex", "Padding" };
				const char* values[] = { "5 5", "0.5", "1 1 1 1", "0 0 0 1", "0 0 0 1", "0 0 0 1", "1 1", "1 1", "0 0", "2", "3", "1 1 1 1" };
				for (int i = 0; i < 12; ++i)
					styles->setLocalStyle(*a, 0, props[i], values[i]);
			}, a);
			a->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			f.system.updateStyles();
			CHECK(styler.calls >= 1 && f.shows(*a, "Forecolor", red) && f.shows(*a, "TextGlowSize", "9") && f.shows(*a, "TextOutlineWidth", "3")
				&& f.shows(*a, "Opacity", "0.5"), "the apply goes on with the values it chose, and the local ones apply after");
		}
		{
			// a setter's handler that resets its own window's styles, with a
			// new match owed, replaces the block the apply walks
			Fixture f;
			f.add(rule("Button:hovered", "<Size>50 50</Size><Backcolor>1 0 0 1</Backcolor><Forecolor>1 0 0 1</Forecolor>"
				"<TextGlowSize>9</TextGlowSize><TextOutlineWidth>3</TextOutlineWidth>")
				+ rule(".x:hovered", "<Backcolor>0 0 1 1</Backcolor>"));
			gui::WindowBase* a = f.make("Button", "a");
			struct Resetter : gui::events::listener { int calls = 0; } resetter;
			gui::StyleEngine* styles = &f.system.styles();
			resetter.subscribe<gui::events::SizedEvent>([&resetter, styles, a](gui::events::SizedEvent) {
				if (resetter.calls++ != 0) return;
				a->addClass("x");
				styles->resetStyles(*a);
			}, a);
			a->setStateBits(State::Hovered, true);
			f.system.updateStyles();
			CHECK(resetter.calls >= 1 && f.shows(*a, "Backcolor", blue) && f.shows(*a, "Forecolor", red) && f.shows(*a, "TextGlowSize", "9")
				&& f.system.styles().pending() == 0, "a reset from a setter's handler applies the new block; the walk of the old one stops");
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
	test_forced_states();
	test_transitions();
	test_reset_bits();
	test_variables();
	test_reset_reload_explain();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
