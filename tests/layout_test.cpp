// Layouts: the size grammar and its parsers, then (later) trees solved on the
// null device. Argument: the bin/data directory.

#include "guilib.h"
#include "src/layout.h"
#include "src/utils.h"
#include "test_support.h"

#include <cstdio>
#include <string>

using namespace test_support;

namespace
{
	std::string label(const char* what, const std::string& input)
	{
		return std::string(what) + " \"" + input + "\"";
	}

	void parsesTo(const std::string& input, gui::SizeRule::Kind kind, float value, float mn, float mx)
	{
		gui::SizeRule r;
		bool ok = gui::StringToSizeRule(input, r);
		CHECK(ok, label("parses", input).c_str());
		if (!ok)
			return;
		bool same = r.kind == kind && r.value == value && r.min == mn && r.max == mx;
		if (!same)
			printf("  \"%s\": kind %d value %g min %g max %g\n", input.c_str(), (int)r.kind, r.value, r.min, r.max);
		CHECK(same, label("value of", input).c_str());

		// Round trip through the string form.
		gui::SizeRule back;
		std::string text = gui::SizeRuleToString(r);
		CHECK(gui::StringToSizeRule(text, back) && back == r, label("round trip of", input).c_str());
	}

	void rejects(const std::string& input)
	{
		gui::SizeRule r;
		r.kind = gui::SizeRule::Grow;
		r.value = 3.f;
		r.min = 4.f;
		r.max = 5.f;
		const gui::SizeRule before = r;
		CHECK(!gui::StringToSizeRule(input, r), label("rejects", input).c_str());
		CHECK(r == before, label("leaves the rule alone on", input).c_str());
	}

	void test_parsers()
	{
		using K = gui::SizeRule;
		parsesTo("120", K::Fixed, 120.f, 0.f, 0.f);
		parsesTo("fixed 40", K::Fixed, 40.f, 0.f, 0.f);
		parsesTo("fit", K::Fit, 0.f, 0.f, 0.f);
		parsesTo("fit 70", K::Fit, 0.f, 70.f, 0.f);
		parsesTo("fit 70 200", K::Fit, 0.f, 70.f, 200.f);
		parsesTo("grow", K::Grow, 0.f, 0.f, 0.f);
		parsesTo("grow 100 300", K::Grow, 0.f, 100.f, 300.f);
		parsesTo("25%", K::Percent, 25.f, 0.f, 0.f);
		parsesTo(" 50 % ", K::Percent, 50.f, 0.f, 0.f);
		parsesTo("auto", K::Auto, 0.f, 0.f, 0.f);
		// case and whitespace
		parsesTo("  GROW\t10  ", K::Grow, 0.f, 10.f, 0.f);
		parsesTo("Fixed 12.5", K::Fixed, 12.5f, 0.f, 0.f);
		parsesTo("AUTO", K::Auto, 0.f, 0.f, 0.f);

		rejects("");
		rejects("wide");
		rejects("-5");
		rejects("120%");
		rejects("fit x");
		rejects("grow 300 100");
		rejects("fixed");
		rejects("auto 5");
		rejects("fit 1 2 3");
		rejects("%");
		rejects("nan");

		// Direction
		gui::LayoutDirection d = gui::LayoutNone;
		CHECK(gui::StringToLayoutDirection("row", d) && d == gui::LayoutRow, "direction row");
		CHECK(gui::StringToLayoutDirection("column", d) && d == gui::LayoutColumn, "direction column");
		CHECK(gui::StringToLayoutDirection("none", d) && d == gui::LayoutNone, "direction none");
		CHECK(gui::StringToLayoutDirection("Row", d) && d == gui::LayoutRow, "direction Row");
		CHECK(!gui::StringToLayoutDirection("grid", d) && d == gui::LayoutRow, "direction grid rejected, value kept");
		for (gui::LayoutDirection each : { gui::LayoutNone, gui::LayoutRow, gui::LayoutColumn })
		{
			gui::LayoutDirection back = each == gui::LayoutRow ? gui::LayoutColumn : gui::LayoutRow;
			CHECK(gui::StringToLayoutDirection(gui::LayoutDirectionToString(each), back) && back == each, "direction round trip");
		}

		// Padding
		gui::Rect p(9, 9, 9, 9);
		CHECK(gui::StringToPadding("8", p) && p == gui::Rect(8, 8, 8, 8), "padding 8");
		CHECK(gui::StringToPadding("1 2 3 4", p) && p.m_left == 1 && p.m_top == 2 && p.m_right == 3 && p.m_bottom == 4, "padding 1 2 3 4");
		const gui::Rect kept = p;
		CHECK(!gui::StringToPadding("1 2", p) && p == kept, "padding 1 2 rejected");
		CHECK(!gui::StringToPadding("a", p) && p == kept, "padding a rejected");
		CHECK(!gui::StringToPadding("-1", p) && p == kept, "padding -1 rejected");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: layout_test <bin/data directory>\n");
		return 1;
	}

	test_parsers();

	if (g_failures)
	{
		printf("%d check(s) failed\n", g_failures);
		return 1;
	}
	printf("layout_test: all checks passed\n");
	return 0;
}
