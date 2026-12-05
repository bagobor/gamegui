// Selectors: the one grammar the tests, the DevTools search and the replay
// script use to name windows. path:A.B, Type, #Name, [Prop="v"],
// [Prop*="v"], :visible, :enabled, :focused, :has-text("s"), descendant
// and child combinators, and :nth(n) over the whole result list. Results
// come in document order; a bad selector names the column it failed at.
// Arguments: the bin/data directory, then the tests/data directory.

#include "guilib.h"
#include "src/automation.h"
#include "src/selector.h"
#include "test_support.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;
	std::string g_testRoot;

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;
		gui::Automation automation;
		gui::WindowBase* left = nullptr;
		gui::WindowBase* right = nullptr;
		gui::WindowBase* leftOk = nullptr;
		gui::WindowBase* leftCancel = nullptr;
		gui::WindowBase* rightOk = nullptr;
		gui::WindowBase* rightCancel = nullptr;
		gui::WindowBase* hint = nullptr;

		Fixture()
			// bin/data, with the layouts under automation/ read from tests/data
			: fs(std::make_shared<TestDataFilesystem>(g_root, g_testRoot, "automation/"))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
			, automation(system)
		{
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		bool load()
		{
			if (!CHECK(system.loadXml("automation/selectors.xml") != nullptr, "loads automation/selectors.xml"))
				return false;
			left = system.find("Left");
			right = system.find("Right");
			leftOk = system.find("Left.Ok");
			leftCancel = system.find("Left.Cancel");
			rightOk = system.find("Right.Ok");
			rightCancel = system.find("Right.Cancel");
			hint = system.find("Hint");
			return CHECK(left && right && leftOk && leftCancel && rightOk && rightCancel && hint,
				"the layout has its windows");
		}

		std::string describe(const std::vector<gui::WindowBase*>& windows)
		{
			std::string out;
			for (gui::WindowBase* w : windows)
			{
				if (!out.empty()) out += ", ";
				const gui::WindowBase* parent = w->getParent();
				if (parent && parent != &system.getRootWindow())
					out += parent->getName() + ".";
				out += w->getName();
			}
			return out.empty() ? "(none)" : out;
		}

		/// Queries the whole tree for every match and checks the result.
		void expect(const char* selector, const std::vector<gui::WindowBase*>& expected, gui::WindowBase* root = nullptr,
			bool all = true)
		{
			std::string error;
			const std::vector<gui::WindowBase*> found = automation.query(selector, root, all, error);
			const std::string name = std::string("query ") + selector + " -> " + describe(expected);
			if (!CHECK(error.empty() && found == expected, name.c_str()))
				printf("  found: %s%s%s\n", describe(found).c_str(), error.empty() ? "" : "; error: ", error.c_str());
		}
	};

	void test_selector_table()
	{
		Fixture fx;
		if (!fx.load()) return;

		fx.expect("path:Left.Ok", { fx.leftOk });
		fx.expect("Button", { fx.leftOk, fx.leftCancel, fx.rightOk, fx.rightCancel });
		fx.expect("#Ok", { fx.leftOk, fx.rightOk });
		fx.expect("#Right > #Ok", { fx.rightOk });
		fx.expect("Panel Button:enabled", { fx.leftOk, fx.leftCancel, fx.rightCancel });
		fx.expect("[Text=\"OK\"]", { fx.leftOk, fx.rightOk });
		fx.expect("[Text*=\"chan\"]", { fx.hint });
		fx.expect("Label:visible", {});
		fx.expect(":has-text(\"Save\")", { fx.hint });
		fx.expect("Button:nth(2)", { fx.rightOk });
		fx.expect("Button#Cancel:enabled", { fx.leftCancel, fx.rightCancel });
	}

	void test_more_forms()
	{
		Fixture fx;
		if (!fx.load()) return;

		// whitespace around the parts and combinators
		fx.expect("  #Right>#Ok  ", { fx.rightOk });
		fx.expect("[ Text = 'OK' ]", { fx.leftOk, fx.rightOk });
		// a type matches that type only, not a subclass: a Button is a Label
		fx.expect("Label", { fx.hint });
		// a property the class lacks matches nothing; a panel has no Text
		fx.expect("Panel[Text=\"\"]", {});
		fx.expect("[Title=\"x\"]", {});
		fx.expect("Panel > Button:nth(3)", { fx.rightCancel });
		fx.expect(":nth(99)", {});
		fx.expect("path:Nowhere.Ok", {});
		fx.expect("Button:visible", { fx.leftOk, fx.leftCancel, fx.rightOk, fx.rightCancel });

		// a panel hidden hides its buttons; disabled, it disables them
		fx.left->setVisible(false);
		fx.expect("Button:visible", { fx.rightOk, fx.rightCancel });
		fx.left->setVisible(true);
		fx.right->setEnabled(false);
		fx.expect("Button:enabled", { fx.leftOk, fx.leftCancel });
		fx.right->setEnabled(true);

		fx.leftCancel->setInputFocus(true);
		fx.expect(":focused", { fx.leftCancel });

		// a child is a direct child; a descendant is at any depth
		gui::WindowBase* inner = fx.system.createWindow(fx.left, "Inner", "Panel");
		gui::WindowBase* deep = inner ? fx.system.createWindow(inner, "Deep", "Button") : nullptr;
		if (!CHECK(deep != nullptr, "nesting: the inner panel and its button are made")) return;
		fx.expect("#Left > Button", { fx.leftOk, fx.leftCancel });
		fx.expect("#Left Button", { fx.leftOk, fx.leftCancel, deep });
		fx.expect("#Left > Panel > Button", { deep });
		// in document order: a window before its children, children in order
		fx.expect("Panel", { fx.left, inner, fx.right });
	}

	void test_first_and_scope()
	{
		Fixture fx;
		if (!fx.load()) return;

		// all = false: the first match only, or the nth
		fx.expect("Button", { fx.leftOk }, nullptr, false);
		fx.expect("Button:nth(1)", { fx.leftCancel }, nullptr, false);
		fx.expect("Label:visible", {}, nullptr, false);

		// from a root: its descendants only, never the root itself; the
		// selector's ancestors may lie above it
		fx.expect("Button", { fx.rightOk, fx.rightCancel }, fx.right);
		fx.expect("Panel", {}, fx.right);
		fx.expect("#Right #Ok", { fx.rightOk }, fx.right);
		fx.expect("path:Left.Ok", {}, fx.right);
		fx.expect("path:Right.Ok", { fx.rightOk }, fx.right);
		fx.expect("Button:nth(1)", { fx.rightCancel }, fx.right);
	}

	void test_system_windows()
	{
		Fixture fx;
		if (!fx.load()) return;

		// the system's own windows under the root are results like any other
		std::string error;
		const std::vector<gui::WindowBase*> menu = fx.automation.query("#systemmenu", nullptr, true, error);
		CHECK(error.empty() && menu.size() == 1 && menu[0]->getName() == "systemmenu"
				&& menu[0]->getParent() == &fx.system.getRootWindow(),
			"system windows: #systemmenu finds the context menu");

		// the root window matches left of a combinator, as CSS's html does,
		// and never as a result
		const std::string rootName = fx.system.getRootWindow().getName();
		fx.expect(("#" + rootName + " > Panel").c_str(), { fx.left, fx.right });
		fx.expect(("#" + rootName + " #Ok").c_str(), { fx.leftOk, fx.rightOk });
		fx.expect(("#" + rootName).c_str(), {});
	}

	void test_quoted_values()
	{
		// a backslash takes the next character as it is, a quote included
		gui::Selector parsed;
		std::string error;
		const bool ok = gui::parseSelector("[Text=\"a\\\"b\\\\c\"]", parsed, error);
		CHECK(ok && parsed.compounds.size() == 1 && parsed.compounds[0].properties.size() == 1
				&& parsed.compounds[0].properties[0].value == "a\"b\\c",
			"quoted values: \\\" and \\\\ read as a quote and a backslash");

		Fixture fx;
		if (!fx.load()) return;
		fx.expect("[Text='Sa\\ve changes']", { fx.hint });
	}

	void test_parse_errors()
	{
		struct Case { const char* selector; const char* column; };
		const Case cases[] = {
			{ "#", "column 2:" },
			{ "[Text=]", "column 7:" },
			{ "Button >", "column 9:" },
			{ ":nth(x)", "column 6:" },
			{ ":bogus", "column 2:" },
			{ "path:Left.Ok > Button", "column 14:" },
			// :nth must end the selector, a state after it included
			{ "Button:nth(1):visible", "column 14:" },
			// a string with no closing quote names its opening quote
			{ "[Text=\"OK]", "column 7:" },
			{ "[Text='OK\\']", "column 7:" },
			// past the largest int, whatever the width of size_t
			{ ":nth(2147483648)", "column 6:" },
			{ ":nth(99999999999999999999)", "column 6:" },
		};
		for (const Case& c : cases)
		{
			gui::Selector parsed;
			std::string error;
			const bool ok = gui::parseSelector(c.selector, parsed, error);
			const std::string name = std::string("parse error: ") + c.selector + " fails at " + c.column;
			if (!CHECK(!ok && error.compare(0, std::strlen(c.column), c.column) == 0, name.c_str()))
				printf("  parsed: %s; error: %s\n", ok ? "yes" : "no", error.c_str());
		}

		// query reports the error and finds nothing
		Fixture fx;
		if (!fx.load()) return;
		std::string error;
		const std::vector<gui::WindowBase*> found = fx.automation.query("Button >", nullptr, true, error);
		CHECK(found.empty() && !error.empty(), "parse error: query returns nothing and the message");
		fx.automation.query("Button", nullptr, true, error);
		CHECK(error.empty(), "parse error: a good query clears the message");

		// the largest int is still a number
		gui::Selector parsed;
		CHECK(gui::parseSelector(":nth(2147483647)", parsed, error) && parsed.nth == 2147483647u,
			"parse error: :nth(2147483647) parses");
	}
}

int main(int argc, char** argv)
{
	if (argc < 3)
	{
		printf("usage: selector_test <bin/data directory> <tests/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';
	g_testRoot = argv[2];

	test_selector_table();
	test_more_forms();
	test_first_and_scope();
	test_system_windows();
	test_quoted_values();
	test_parse_errors();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
