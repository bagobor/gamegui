// Cascading styles: selectors, sheets, the engine's cascade, own values,
// transitions, variables, reset and reload.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/selector.h"
#include "test_support.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;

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

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
