// The property system styles and animation stand on: StyleValue, a tagged
// property value with the XML's text forms and interpolation, and the
// PropertyTable, which gives every property registered with props an id, a
// kind and flags. Argument: the bin/data directory.

#include "guilib.h"
#include "src/stylevalue.h"
#include "test_support.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace test_support;

namespace
{
	std::string g_root;

	bool near(float a, float b, float eps = 1e-5f)
	{
		return std::fabs(a - b) <= eps;
	}

	bool sameColor(const gui::Color& a, float r, float g, float b, float alpha)
	{
		return a.getRed() == r && a.getGreen() == g && a.getBlue() == b && a.getAlpha() == alpha;
	}

	void test_style_value()
	{
		using gui::StyleValue;
		using gui::ValueKind;

		StyleValue v;
		CHECK(v.kind() == ValueKind::Float && v.asFloat() == 0.f, "a new value is the float 0");
		CHECK(gui::parseStyleValue(ValueKind::Color, "1 0.5 0 1", v) && v.kind() == ValueKind::Color
			&& sameColor(v.asColor(), 1.f, 0.5f, 0.f, 1.f), "reads a colour");
		const StyleValue kept = v;
		CHECK(!gui::parseStyleValue(ValueKind::Color, "red", v) && v == kept, "refuses a colour that is no colour, value untouched");
		CHECK(gui::parseStyleValue(ValueKind::Point, "0.96", v, true) && v.asPoint() == gui::point(0.96f, 0.96f), "one number fills a point when asked");
		CHECK(!gui::parseStyleValue(ValueKind::Point, "0.96", v), "and does not otherwise");
		CHECK(gui::parseStyleValue(ValueKind::Point, "3 4", v) && v.asPoint() == gui::point(3.f, 4.f), "reads a point");
		CHECK(gui::parseStyleValue(ValueKind::Float, "0.25", v) && v.asFloat() == 0.25f, "reads a float");
		CHECK(!gui::parseStyleValue(ValueKind::Float, "0.25 1", v) && !gui::parseStyleValue(ValueKind::Float, "inf", v), "refuses two numbers and infinity");
		CHECK(gui::parseStyleValue(ValueKind::Int, "12", v) && v.asInt() == 12, "reads an int");
		CHECK(!gui::parseStyleValue(ValueKind::Int, "1.5", v), "refuses a fraction for an int");
		CHECK(gui::parseStyleValue(ValueKind::Bool, "true", v) && v.asBool() && gui::parseStyleValue(ValueKind::Bool, "0", v) && !v.asBool(), "reads a bool as a word or a digit");
		CHECK(!gui::parseStyleValue(ValueKind::Bool, "maybe", v), "refuses a bool that is neither");
		CHECK(gui::parseStyleValue(ValueKind::Rect, "4", v) && v.asRect() == gui::Rect(4.f, 4.f, 4.f, 4.f), "one number fills a rect, as Padding takes it");
		CHECK(gui::parseStyleValue(ValueKind::Size, "60 28", v) && v.asSize() == gui::Size(60.f, 28.f), "reads a size");
		CHECK(gui::parseStyleValue(ValueKind::Font, "Caption", v) && v.kind() == ValueKind::Font && v.asText() == "Caption", "a font is its name");

		CHECK(gui::formatStyleValue(StyleValue::of(gui::Size(60.f, 28.f))) == "60 28", "formats as the XML does");
		CHECK(gui::formatStyleValue(StyleValue::of(gui::Color(1.f, 0.5f, 0.f, 1.f))) == "1 0.5 0 1", "formats a colour");
		CHECK(gui::formatStyleValue(StyleValue::of(true)) == "true" && gui::formatStyleValue(StyleValue::of(7)) == "7", "formats a bool and an int");
		CHECK(gui::formatStyleValue(StyleValue::text(ValueKind::Enum, "Centred")) == "Centred", "formats text as itself");

		const StyleValue a = StyleValue::of(gui::Color(0.f, 0.f, 0.f, 1.f)), b = StyleValue::of(gui::Color(1.f, 1.f, 1.f, 1.f));
		CHECK(near(gui::interpolate(a, b, 0.25f).asColor().getRed(), 0.25f), "a colour moves by channel");
		CHECK(gui::interpolate(a, b, 1.5f).asColor().getRed() == 1.f && gui::interpolate(a, b, -0.5f).asColor().getRed() == 0.f, "and clamps past either end");
		CHECK(near(gui::interpolate(StyleValue::of(10.f), StyleValue::of(20.f), 1.5f).asFloat(), 25.f), "a float overshoots");
		CHECK(gui::interpolate(StyleValue::of(1), StyleValue::of(4), 0.5f).asInt() == 3, "an int rounds to nearest");
		CHECK(gui::interpolate(StyleValue::of(gui::point(0.f, 10.f)), StyleValue::of(gui::point(10.f, 0.f)), 0.5f).asPoint() == gui::point(5.f, 5.f), "a point moves by axis");
		CHECK(gui::interpolate(StyleValue::of(gui::Rect(0.f, 0.f, 0.f, 0.f)), StyleValue::of(gui::Rect(4.f, 8.f, 4.f, 8.f)), 0.5f).asRect() == gui::Rect(2.f, 4.f, 2.f, 4.f), "a rect moves by side");
		const StyleValue s1 = StyleValue::text(ValueKind::Font, "Default"), s2 = StyleValue::text(ValueKind::Font, "Caption");
		CHECK(gui::interpolate(s1, s2, 0.99f) == s1 && gui::interpolate(s1, s2, 1.f) == s2, "a font steps at the end");
		CHECK(gui::interpolate(StyleValue::of(false), StyleValue::of(true), 0.5f) == StyleValue::of(false)
			&& gui::interpolate(StyleValue::of(false), StyleValue::of(true), 1.f) == StyleValue::of(true), "a bool steps at the end");

		StyleValue r1, r2, r3;
		CHECK(gui::parseStyleValue(ValueKind::SizeRule, "100", r1) && gui::parseStyleValue(ValueKind::SizeRule, "200", r2)
			&& gui::parseStyleValue(ValueKind::SizeRule, "fit", r3), "reads size rules");
		const gui::SizeRule mid = gui::interpolate(r1, r2, 0.5f).asSizeRule();
		CHECK(mid.kind == gui::SizeRule::Fixed && near(mid.value, 150.f), "two fixed sizes meet half way");
		CHECK(gui::interpolate(r3, r2, 0.5f) == r3 && gui::interpolate(r3, r2, 1.f) == r2, "rules of two kinds step");
		CHECK(gui::formatStyleValue(r3) == "fit", "formats a size rule");

		CHECK(gui::isContinuous(ValueKind::Float) && gui::isContinuous(ValueKind::Int) && gui::isContinuous(ValueKind::Color)
			&& gui::isContinuous(ValueKind::Point) && gui::isContinuous(ValueKind::Size) && gui::isContinuous(ValueKind::Rect), "numbers and colours are continuous");
		CHECK(!gui::isContinuous(ValueKind::Bool) && !gui::isContinuous(ValueKind::Enum) && !gui::isContinuous(ValueKind::Image)
			&& !gui::isContinuous(ValueKind::Font) && !gui::isContinuous(ValueKind::String) && !gui::isContinuous(ValueKind::Text)
			&& !gui::isContinuous(ValueKind::SizeRule), "the rest step");

		CHECK(!StyleValue::of(std::nanf("")).finite() && !StyleValue::of(gui::point(0.f, INFINITY)).finite(), "knows a value that is not finite");
		CHECK(StyleValue::of(1.f).finite() && s1.finite(), "and one that is");
		CHECK(StyleValue::of(1.f) != StyleValue::of(1) && StyleValue::of(1.f) == StyleValue::of(1.f), "equal means the same kind and the same value");
		CHECK(StyleValue::text(ValueKind::Font, "Default") != StyleValue::text(ValueKind::String, "Default"), "text of two kinds differs");
		CHECK(sizeof(StyleValue) <= 24, "stays small");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: property_table_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_style_value();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
