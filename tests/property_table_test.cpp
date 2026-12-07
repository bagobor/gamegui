// The property system styles and animation stand on: StyleValue, a tagged
// property value with the XML's text forms and interpolation, and the
// PropertyTable, which gives every property registered with props an id, a
// kind and flags. Argument: the bin/data directory.

#include "guilib.h"
#include "src/dragcontainer.h"
#include "src/menu.h"
#include "src/properties.h"
#include "src/propertytable.h"
#include "src/stylevalue.h"
#include "src/tooltip.h"
#include "test_support.h"

#include <climits>
#include <clocale>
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

		// spaces and line ends around a value do not matter, as in a pretty-printed XML node
		StyleValue w;
		CHECK(gui::parseStyleValue(ValueKind::Color, "\n\t1 0.5 0 1\n", w) && w == StyleValue::of(gui::Color(1.f, 0.5f, 0.f, 1.f)), "reads a colour with space around it");
		CHECK(gui::parseStyleValue(ValueKind::Point, " 3 4 \n", w) && w == StyleValue::of(gui::point(3.f, 4.f)), "a point");
		CHECK(gui::parseStyleValue(ValueKind::Point, " 5\n", w, true) && w == StyleValue::of(gui::point(5.f, 5.f)), "a point from one number");
		CHECK(gui::parseStyleValue(ValueKind::Size, "\t30 40\r\n", w) && w == StyleValue::of(gui::Size(30.f, 40.f)), "a size");
		CHECK(gui::parseStyleValue(ValueKind::Rect, " 1 2 3 4\n", w) && w == StyleValue::of(gui::Rect(1.f, 2.f, 3.f, 4.f)), "a rect");
		StyleValue fit, fitSpaced;
		CHECK(gui::parseStyleValue(ValueKind::SizeRule, "fit", fit) && gui::parseStyleValue(ValueKind::SizeRule, "\n fit \n", fitSpaced) && fit == fitSpaced, "a size rule");
		CHECK(gui::parseStyleValue(ValueKind::Enum, " row\n", w) && w == StyleValue::text(ValueKind::Enum, "row"), "an enum word");
		CHECK(gui::parseStyleValue(ValueKind::Font, "\tDefault ", w) && w.asText() == "Default", "a font name");
		CHECK(gui::parseStyleValue(ValueKind::Image, " Skin.Frame\n", w) && w.asText() == "Skin.Frame", "an image name");
		CHECK(gui::parseStyleValue(ValueKind::Text, " 1 2 \n", w) && w.asText() == "1 2", "text for a type the table does not know");
		CHECK(gui::parseStyleValue(ValueKind::String, " two words ", w) && w.asText() == " two words ", "a string keeps its spaces");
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
		CHECK(gui::interpolate(StyleValue::of(16777217), StyleValue::of(16777217), 0.5f).asInt() == 16777217
			&& gui::interpolate(StyleValue::of(16777217), StyleValue::of(16777219), 0.5f).asInt() == 16777218, "an int keeps every digit");
		CHECK(gui::interpolate(StyleValue::of(INT_MAX), StyleValue::of(INT_MAX), 0.f).asInt() == INT_MAX
			&& gui::interpolate(StyleValue::of(0), StyleValue::of(INT_MAX), 2.f).asInt() == INT_MAX
			&& gui::interpolate(StyleValue::of(0), StyleValue::of(INT_MIN), 2.f).asInt() == INT_MIN, "and stops at the ends of the int range");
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

	// a text no value holds any more leaves the pool: an animation through
	// many strings does not keep each one for the life of the program
	void test_text_pool()
	{
		using gui::StyleValue;
		using gui::ValueKind;
		const size_t before = gui::styleTextCount();
		{
			const StyleValue kept = StyleValue::text(ValueKind::String, "pool-kept");
			CHECK(gui::styleTextCount() == before + 1, "a new text is held");
			for (int i = 0; i < 1000; ++i)
			{
				const StyleValue passing = StyleValue::text(ValueKind::String, "pool-" + std::to_string(i));
				if (passing.asText() != "pool-" + std::to_string(i))
					CHECK(false, "a value reads its own text");
			}
			CHECK(gui::styleTextCount() == before + 1, "texts made and dropped are not kept");

			StyleValue copy = kept;
			StyleValue moved = StyleValue::text(ValueKind::String, "pool-moved");
			StyleValue target = std::move(moved);
			CHECK(copy == kept && copy.asText() == "pool-kept" && target.asText() == "pool-moved", "copies and moves keep their text");
			copy = StyleValue::of(2.f);
			CHECK(kept.asText() == "pool-kept" && gui::styleTextCount() == before + 2, "overwriting a copy leaves the text with the other");
			target = kept;
			CHECK(gui::styleTextCount() == before + 1 && target == kept, "assigning drops the text the value held");
			const StyleValue again = StyleValue::text(ValueKind::String, "pool-again");
			CHECK(again.asText() == "pool-again" && kept.asText() == "pool-kept", "a freed place takes a new text");
		}
		CHECK(gui::styleTextCount() == before, "all gone when no value holds them");
		CHECK(StyleValue::text(ValueKind::String, "").asText().empty() && gui::styleTextCount() == before, "the empty text is not counted");
	}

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
		}

		template <typename T>
		T* make(const char* type, const char* name)
		{
			T* w = dynamic_cast<T*>(system.createWindow(&system.getRootWindow(), name, type));
			CHECK(w != nullptr, "makes a window by type");
			return w;
		}
	};

	void test_property_table()
	{
		Fixture f;
		gui::Button* b = f.make<gui::Button>("Button", "b");
		gui::Slider* s = f.make<gui::Slider>("Slider", "s");
		gui::Editbox* e = f.make<gui::Editbox>("Editbox", "e");
		if (!b || !s || !e) return;

		gui::PropertyTable& t = gui::PropertyTable::instance();
		const gui::PropId back = t.find(*b, "Backcolor");
		CHECK(back != gui::InvalidProp && back == t.find(*s, "Backcolor"), "a base class property has one id for every class");
		CHECK(back == t.find(*b, "Backcolor"), "the same name gives the same id again");
		CHECK(t.find(*b, "NoSuchThing") == gui::InvalidProp, "an unknown name has no id");
		CHECK(t.find(*b, "Position") == gui::InvalidProp && t.find(*s, "Position") != gui::InvalidProp, "a property belongs to its class chain");
		CHECK(t.find(*b, "Forecolor") != back, "two properties, two ids");
		CHECK(t.size() >= 3, "counts what it has interned");
		CHECK(t.entry(gui::InvalidProp).prop == nullptr && t.entry(gui::InvalidProp).name.empty()
			&& t.entry(static_cast<gui::PropId>(t.size())).prop == nullptr, "an id past the table gives an empty entry");

		CHECK(t.entry(back).kind == gui::ValueKind::Color && (t.entry(back).flags & gui::PropAnimatable), "a colour animates");
		CHECK(t.entry(back).name == "Backcolor" && t.entry(back).owner.name() == "WindowBase", "an entry knows its name and the class that registered it");
		const gui::PropertyEntry& type = t.entry(t.find(*b, "Type"));
		CHECK((type.flags & gui::PropReadOnly) && !(type.flags & gui::PropAnimatable), "Type is read only and does not animate");
		CHECK(!(t.entry(t.find(*b, "Name")).flags & gui::PropAnimatable), "Name does not animate");
		CHECK(!(t.entry(t.find(*e, "MaxLength")).flags & gui::PropAnimatable) && !(t.entry(t.find(*e, "Password")).flags & gui::PropAnimatable)
			&& !(t.entry(t.find(*e, "Numeric")).flags & gui::PropAnimatable) && !(t.entry(t.find(*b, "Transition")).flags & gui::PropAnimatable),
			"setters that cut data or change behaviour do not animate");
		const gui::PropertyEntry& gap = t.entry(t.find(*b, "Gap"));
		CHECK(gap.kind == gui::ValueKind::Float && gap.hasMin && gap.min == 0.f && !gap.hasMax && (gap.flags & gui::PropAffectsLayout), "Gap has a minimum and feeds layout");
		CHECK((t.entry(t.find(*b, "Width")).flags & gui::PropAffectsLayout) && t.entry(t.find(*b, "Width")).kind == gui::ValueKind::SizeRule, "Width is a size rule that feeds layout");
		CHECK(!(t.entry(back).flags & (gui::PropAffectsLayout | gui::PropInherited | gui::PropRenderOnly | gui::PropScalarBoth)), "a colour has no other flag");
		CHECK(t.entry(t.find(*b, "Font")).kind == gui::ValueKind::Font, "Font is a font");
		CHECK(t.entry(t.find(*b, "Text")).kind == gui::ValueKind::String, "Text is a string");
		CHECK(t.entry(t.find(*b, "Visible")).kind == gui::ValueKind::Bool, "Visible is a bool");
		CHECK(t.entry(t.find(*b, "Pos")).kind == gui::ValueKind::Point && t.entry(t.find(*b, "Size")).kind == gui::ValueKind::Size, "Pos is a point, Size a size");
		CHECK(t.entry(t.find(*b, "Padding")).kind == gui::ValueKind::Rect, "Padding is a rect");
		CHECK(t.entry(t.find(*b, "Formatting")).kind == gui::ValueKind::Enum && t.entry(t.find(*b, "Layout")).kind == gui::ValueKind::Enum, "enums with a text form are enums");
		CHECK(t.entry(t.find(*e, "MaxLength")).kind == gui::ValueKind::Int, "MaxLength is an int");

		const gui::BoundProp bp = t.bind(back, *b);
		CHECK(bp.id == back && bp.object, "binds a property to a window");
		CHECK(t.set(bp, gui::StyleValue::of(gui::Color(1.f, 0.f, 0.f, 1.f))) && sameColor(b->getBackColor(), 1.f, 0.f, 0.f, 1.f), "sets through the setter");
		gui::StyleValue got;
		CHECK(t.get(bp, got) && got.kind() == gui::ValueKind::Color && sameColor(got.asColor(), 1.f, 0.f, 0.f, 1.f), "and reads through the getter");
		CHECK(!t.set(bp, gui::StyleValue::of(1.f)) && sameColor(b->getBackColor(), 1.f, 0.f, 0.f, 1.f), "refuses a value of another kind");
		const gui::BoundProp typeProp = t.bind(t.find(*b, "Type"), *b);
		CHECK(!t.set(typeProp, gui::StyleValue::text(gui::ValueKind::String, "x")), "refuses a read-only property");
		CHECK(t.get(typeProp, got) && got.asText() == "Button", "reads a read-only one");

		// a property five bases down, through the window's most derived class
		gui::ScrollThumb* thumb = f.make<gui::ScrollThumb>("ScrollThumb", "thumb");
		if (thumb)
		{
			CHECK(t.find(*thumb, "Backcolor") == back, "a deep class reaches the base's property");
			CHECK(t.set(t.bind(back, *thumb), gui::StyleValue::of(gui::Color(0.f, 1.f, 0.f, 1.f))) && sameColor(thumb->getBackColor(), 0.f, 1.f, 0.f, 1.f)
				&& sameColor(b->getBackColor(), 1.f, 0.f, 0.f, 1.f), "and sets it on that window alone");
		}

		// one of each kind, there and back
		const gui::BoundProp fmt = t.bind(t.find(*b, "Formatting"), *b);
		CHECK(t.set(fmt, gui::StyleValue::text(gui::ValueKind::Enum, "Centred")) && b->getTextFormatting() == gui::Centred
			&& t.get(fmt, got) && got.kind() == gui::ValueKind::Enum && got.asText() == "Centred", "an enum goes through its text");
		CHECK(!t.set(fmt, gui::StyleValue::text(gui::ValueKind::Enum, "Sideways")) && b->getTextFormatting() == gui::Centred, "an enum refuses a word it does not have");
		const gui::BoundProp text = t.bind(t.find(*b, "Text"), *b);
		CHECK(t.set(text, gui::StyleValue::text(gui::ValueKind::String, "Go")) && b->getText() == "Go" && t.get(text, got) && got.asText() == "Go", "a string");
		const gui::BoundProp vis = t.bind(t.find(*b, "Visible"), *b);
		CHECK(t.set(vis, gui::StyleValue::of(false)) && !b->getVisible() && t.get(vis, got) && got == gui::StyleValue::of(false), "a bool");
		const gui::BoundProp pos = t.bind(t.find(*b, "Pos"), *b);
		CHECK(t.set(pos, gui::StyleValue::of(gui::point(7.f, 9.f))) && b->getPosition() == gui::point(7.f, 9.f) && t.get(pos, got) && got.asPoint() == gui::point(7.f, 9.f), "a point");
		const gui::BoundProp size = t.bind(t.find(*b, "Size"), *b);
		CHECK(t.set(size, gui::StyleValue::of(gui::Size(60.f, 28.f))) && b->getSize() == gui::Size(60.f, 28.f) && t.get(size, got) && got.asSize() == gui::Size(60.f, 28.f), "a size");
		const gui::BoundProp pad = t.bind(t.find(*b, "Padding"), *b);
		CHECK(t.set(pad, gui::StyleValue::of(gui::Rect(1.f, 2.f, 3.f, 4.f))) && t.get(pad, got) && got.asRect() == gui::Rect(1.f, 2.f, 3.f, 4.f), "a rect");
		gui::StyleValue grow;
		const gui::BoundProp width = t.bind(t.find(*b, "Width"), *b);
		CHECK(gui::parseStyleValue(gui::ValueKind::SizeRule, "grow", grow) && t.set(width, grow) && b->getLayoutWidth().kind == gui::SizeRule::Grow
			&& t.get(width, got) && got == grow, "a size rule");
		const gui::BoundProp gapProp = t.bind(t.find(*b, "Gap"), *b);
		CHECK(t.set(gapProp, gui::StyleValue::of(6.f)) && b->getLayoutGap() == 6.f && t.get(gapProp, got) && got.asFloat() == 6.f, "a float");
		const gui::BoundProp maxLen = t.bind(t.find(*e, "MaxLength"), *e);
		CHECK(t.set(maxLen, gui::StyleValue::of(12)) && e->getMaxLength() == 12 && t.get(maxLen, got) && got.asInt() == 12, "an int");
		CHECK(!t.set(maxLen, gui::StyleValue::of(-1)) && e->getMaxLength() == 12, "an unsigned property refuses a negative int");
		e->setMaxLength(static_cast<size_t>(4294967295u));
		const gui::StyleValue before = gui::StyleValue::of(7);
		got = before;
		CHECK(!t.get(maxLen, got) && got == before, "an unsigned value past the int range does not read, out untouched");
		e->setMaxLength(12);
		const gui::BoundProp font = t.bind(t.find(*b, "Font"), *b);
		CHECK(t.get(font, got) && got.kind() == gui::ValueKind::Font, "a font reads as a font");

		CHECK(!t.bind(gui::InvalidProp, *b).object && !t.get(t.bind(gui::InvalidProp, *b), got)
			&& !t.set(t.bind(gui::InvalidProp, *b), gui::StyleValue::of(1.f)), "an invalid id binds to nothing");
		CHECK(!t.bind(t.find(*s, "Position"), *b).object, "a property does not bind to a window of another class");
	}

	// a class of the test's own, for a value type no window property has
	struct LongProbe
	{
		long v = 0;
		long get() const { return v; }
		void set(long x) { v = x; }
	};

	void test_long_property()
	{
		props::registry::class_<LongProbe>("LongProbe").reg("Offset", &LongProbe::get, &LongProbe::set);
		const props::class_info cls = props::registry::type_of(typeid(LongProbe));
		gui::PropertyTable& t = gui::PropertyTable::instance();
		const gui::PropId id = t.find(cls, "Offset");
		if (!CHECK(id != gui::InvalidProp && t.entry(id).kind == gui::ValueKind::Int, "a long property is an int"))
			return;
		LongProbe probe;
		gui::BoundProp p;
		p.id = id;
		p.object = cls.bind(&probe);
		gui::StyleValue got;
		CHECK(t.set(p, gui::StyleValue::of(-5)) && probe.v == -5 && t.get(p, got) && got.asInt() == -5, "a long takes a negative int");
	}

	// What <Properties> takes and the registry did not have: the text
	// effects, TabStop, ChildAlign, and three window classes.
	void test_registry_additions()
	{
		Fixture f;
		gui::Label* l = f.make<gui::Label>("Label", "l");
		if (!l) return;
		gui::PropertyTable& t = gui::PropertyTable::instance();

		bool all = true;
		for (const char* name : { "TextOutlineColor", "TextOutlineWidth", "TextGlowColor", "TextGlowSize",
			"TextShadowColor", "TextShadowOffset", "TextShadowSoftness", "TabStop", "ChildAlign" })
		{
			if (t.find(*l, name) == gui::InvalidProp)
			{
				all = false;
				printf("  no property %s\n", name);
			}
		}
		if (!CHECK(all, "the nine missing properties are registered")) return;

		CHECK(t.entry(t.find(*l, "TextOutlineColor")).kind == gui::ValueKind::Color && t.entry(t.find(*l, "TextGlowColor")).kind == gui::ValueKind::Color
			&& t.entry(t.find(*l, "TextShadowColor")).kind == gui::ValueKind::Color, "the effect colours are colours");
		CHECK(t.entry(t.find(*l, "TextShadowOffset")).kind == gui::ValueKind::Point, "the shadow offset is a point");
		bool floors = true;
		for (const char* name : { "TextOutlineWidth", "TextGlowSize", "TextShadowSoftness" })
		{
			const gui::PropertyEntry& e = t.entry(t.find(*l, name));
			floors = floors && e.kind == gui::ValueKind::Float && e.hasMin && e.min == 0.f && (e.flags & gui::PropAnimatable);
		}
		CHECK(floors, "the effect sizes are floats from 0 up that animate");

		CHECK(t.set(t.bind(t.find(*l, "TextGlowSize"), *l), gui::StyleValue::of(4.f)) && l->getTextGlowSize() == 4.f, "TextGlowSize reaches the window");
		CHECK(t.set(t.bind(t.find(*l, "TextGlowColor"), *l), gui::StyleValue::of(gui::Color(1.f, 0.f, 0.f, 1.f)))
			&& sameColor(l->getTextGlowColor(), 1.f, 0.f, 0.f, 1.f) && l->textEffects() != nullptr, "TextGlowColor does too, and the window now has text effects");
		CHECK(t.set(t.bind(t.find(*l, "TextShadowOffset"), *l), gui::StyleValue::of(gui::point(2.f, 3.f)))
			&& l->getTextShadowOffset() == gui::point(2.f, 3.f), "TextShadowOffset is set as a point");

		const gui::BoundProp tab = t.bind(t.find(*l, "TabStop"), *l);
		CHECK(!l->isTabStop() && t.set(tab, gui::StyleValue::of(true)) && l->isTabStop(), "TabStop is set");
		gui::StyleValue got;
		CHECK(t.get(tab, got) && got == gui::StyleValue::of(true), "and read");

		const gui::PropertyEntry& align = t.entry(t.find(*l, "ChildAlign"));
		const gui::BoundProp alignProp = t.bind(t.find(*l, "ChildAlign"), *l);
		CHECK(align.kind == gui::ValueKind::Enum && (align.flags & gui::PropAffectsLayout), "ChildAlign is words and feeds layout");
		CHECK(t.set(alignProp, gui::StyleValue::text(gui::ValueKind::Enum, "hcenter | vcenter"))
			&& l->getChildAlign() == (unsigned)(gui::HCenter | gui::VCenter), "ChildAlign reads the words the XML takes");
		CHECK(t.get(alignProp, got) && got.asText() == "hcenter | vcenter", "and writes them");
		CHECK(!t.set(alignProp, gui::StyleValue::text(gui::ValueKind::Enum, "sideways"))
			&& l->getChildAlign() == (unsigned)(gui::HCenter | gui::VCenter), "ChildAlign refuses a word it does not have");
		// One value has many spellings and get() returns one of them: what
		// was read back, not what was written, is the value to compare with.
		const gui::StyleValue swapped = gui::StyleValue::text(gui::ValueKind::Enum, "vcenter | hcenter");
		gui::StyleValue first, second;
		CHECK(t.set(alignProp, swapped) && t.get(alignProp, first) && first != swapped && first.asText() == "hcenter | vcenter",
			"another spelling of a value reads back in the one get() uses");
		CHECK(t.set(alignProp, first) && t.get(alignProp, second) && second == first, "and that spelling reads back as itself");

		CHECK(gui::windowProperties(*f.system.getMenu()).type().name() == "Menu", "Menu is a registered class");
		CHECK(gui::windowProperties(*f.system.getTooltip()).type().name() == "Tooltip", "so is Tooltip");
		CHECK(gui::windowProperties(*f.system.getDragContainer()).type().name() == "DragContainer", "and DragContainer");
		CHECK(t.find(*f.system.getMenu(), "Backcolor") == t.find(*l, "Backcolor"), "a Menu reaches the base's properties through Panel");
	}

	// Text read once with no window, as a style sheet reads it at load: an
	// enum word is checked against the property's own type.
	void test_parse()
	{
		using gui::StyleValue;
		using gui::ValueKind;

		Fixture f;
		gui::Label* l = f.make<gui::Label>("Label", "l");
		if (!l) return;
		gui::PropertyTable& t = gui::PropertyTable::instance();
		StyleValue v;

		const gui::PropId layout = t.find(*l, "Layout");
		CHECK(t.parse(layout, " column\n", v) && v == StyleValue::text(ValueKind::Enum, "column"), "an enum word the property has, spaces trimmed");
		const StyleValue kept = v;
		CHECK(!t.parse(layout, "diagonal", v) && v == kept, "refuses a word it does not have, value untouched");
		CHECK(t.parse(t.find(*l, "ChildAlign"), "hcenter | vcenter", v) && !t.parse(t.find(*l, "ChildAlign"), "sideways", v), "ChildAlign's words");
		CHECK(t.parse(t.find(*l, "Formatting"), "Centred", v) && !t.parse(t.find(*l, "Formatting"), "Sideways", v), "Formatting's words");

		CHECK(t.parse(t.find(*l, "Backcolor"), "1 0 0 1", v) && v == StyleValue::of(gui::Color(1.f, 0.f, 0.f, 1.f))
			&& !t.parse(t.find(*l, "Backcolor"), "red", v), "the kinds StyleValue reads, as parseStyleValue reads them");
		CHECK(!t.parse(gui::InvalidProp, "1", v), "an invalid id reads nothing");
	}
	// numbers in style and property text have a '.' point whatever the C
	// locale of the program is; an int out of range is refused
	void test_number_text()
	{
		using gui::StyleValue;
		using gui::ValueKind;

		StyleValue v;
		CHECK(!gui::parseStyleValue(ValueKind::Int, "3000000000", v) && !gui::parseStyleValue(ValueKind::Int, "-3000000000", v)
			&& !gui::parseStyleValue(ValueKind::Int, "99999999999999999999", v), "an int past 32 bits is refused");
		CHECK(gui::parseStyleValue(ValueKind::Int, "2147483647", v) && v.asInt() == 2147483647, "the largest int is read");

		const char* comma[] = { "de_DE.UTF-8", "de_DE", "fr_FR.UTF-8", "ru_RU.UTF-8", "German" };
		bool set = false;
		for (const char* name : comma)
			if (std::setlocale(LC_NUMERIC, name) && *std::localeconv()->decimal_point == ',')
			{
				set = true;
				break;
			}
		if (!set)
		{
			std::setlocale(LC_NUMERIC, "C");
			printf("no locale with a decimal comma: number text checks skipped\n");
			return;
		}
		CHECK(gui::parseStyleValue(ValueKind::Float, "0.5", v) && v.asFloat() == 0.5f, "a comma locale: a float with a point");
		CHECK(!gui::parseStyleValue(ValueKind::Float, "0,5", v), "and not with a comma");
		CHECK(gui::parseStyleValue(ValueKind::Point, "1.5 2.25", v) && v.asPoint() == gui::point(1.5f, 2.25f), "a point's numbers");
		CHECK(gui::parseStyleValue(ValueKind::Color, "0.5 0.25 1 1", v) && sameColor(v.asColor(), 0.5f, 0.25f, 1.f, 1.f), "a colour's");
		CHECK(gui::formatStyleValue(StyleValue::of(0.5f)) == "0.5" && gui::formatStyleValue(StyleValue::of(gui::point(1.5f, 2.f))) == "1.5 2",
			"written with a point too");

		Fixture f;
		gui::Label* l = f.make<gui::Label>("Label", "l");
		if (l)
		{
			gui::PropertyTable& t = gui::PropertyTable::instance();
			const gui::PropId width = t.find(*l, "TextOutlineWidth");
			CHECK(t.parse(width, "1.5", v) && v.asFloat() == 1.5f, "the table reads a float with a point");
			const props::object_ref owner = gui::windowProperties(*l);
			const props::property* p = t.entry(width).prop;
			if (CHECK(p != nullptr, "finds the property"))
			{
				CHECK(gui::setPropertyText(*p, owner, "2.5") && l->getTextOutlineWidth() == 2.5f, "a property set from text with a point");
				CHECK(gui::propertyText(*p, owner) == "2.5", "and read back with one");
			}
		}
		std::setlocale(LC_NUMERIC, "C");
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
	test_text_pool();
	test_property_table();
	test_long_property();
	test_registry_additions();
	test_parse();
	test_number_text();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
