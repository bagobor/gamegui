// Cascading styles: selectors, sheets, the engine's cascade, own values,
// transitions, variables, reset and reload.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/selector.h"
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

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: style_test <bin/data directory>\n");
		return 2;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_selectors();
	test_sheets();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
