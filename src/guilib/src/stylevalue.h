#pragma once

// A property value that styles and animations can hold without knowing the
// property: its kind, and either numbers or interned text. Sheets read text
// into one once; the animator interpolates between two.

#include <string>

#include "vector.h"
#include "size.h"
#include "rect.h"
#include "color.h"
#include "layout.h"

namespace gui
{
	/// What a property holds, as far as styles and animation care. The last
	/// five are text: Enum for the enums with a text form, Image and Font
	/// for names of those, String for plain strings, Text for a property of
	/// any other type, set through its text form.
	enum class ValueKind : unsigned char
	{
		Float, Int, Bool, Color, Point, Size, Rect, SizeRule, Enum, Image, Font, String, Text
	};

	class StyleValue
	{
	public:
		/// The float 0.
		StyleValue() {}
		// A text value holds its text in the pool: copies count, and the
		// last one to go frees it.
		StyleValue(const StyleValue& o) { copyFrom(o); retain(); }
		StyleValue(StyleValue&& o) noexcept { copyFrom(o); o.m_i = 0; }
		StyleValue& operator=(const StyleValue& o)
		{
			if (this != &o) { o.retain(); release(); copyFrom(o); }
			return *this;
		}
		StyleValue& operator=(StyleValue&& o) noexcept
		{
			if (this != &o) { release(); copyFrom(o); o.m_i = 0; }
			return *this;
		}
		~StyleValue() { release(); }
		static StyleValue of(float v);
		static StyleValue of(int v);
		static StyleValue of(bool v);
		static StyleValue of(const Color& v);
		static StyleValue of(const point& v);
		static StyleValue of(const Size& v);
		static StyleValue of(const Rect& v);
		static StyleValue of(const SizeRule& v);
		/// Enum, Image, Font, String or Text. The text is interned: values
		/// with the same text share it and compare by its number.
		static StyleValue text(ValueKind kind, const std::string& s);

		ValueKind kind() const { return m_kind; }
		// Each reads a value of its own kind; for another kind the result
		// is that kind's zero.
		float asFloat() const;
		int asInt() const;
		bool asBool() const;
		Color asColor() const;
		point asPoint() const;
		Size asSize() const;
		Rect asRect() const;
		SizeRule asSizeRule() const;
		const std::string& asText() const;

		/// False when a number in it is NaN or infinite.
		bool finite() const;
		/// The same kind and the same value, number for number.
		bool operator==(const StyleValue& o) const;
		bool operator!=(const StyleValue& o) const { return !operator==(o); }

	private:
		// Enum and the kinds after it hold text; text 0 is the empty one,
		// never freed
		bool holdsText() const { return m_kind >= ValueKind::Enum && m_i != 0; }
		void retain() const { if (holdsText()) retainText(m_i); }
		void release() { if (holdsText()) releaseText(m_i); }
		static void retainText(int n);
		static void releaseText(int n);
		void copyFrom(const StyleValue& o)
		{
			m_kind = o.m_kind;
			m_rule = o.m_rule;
			for (int i = 0; i < 4; ++i) m_f[i] = o.m_f[i];
			m_i = o.m_i;
		}

		ValueKind m_kind = ValueKind::Float;
		unsigned char m_rule = 0;	// SizeRule::Kind
		float m_f[4] = { 0.f, 0.f, 0.f, 0.f };
		int m_i = 0;				// Int, Bool, or the number of interned text
	};

	/// How many texts the StyleValues alive now hold, each counted once.
	size_t styleTextCount();

	/// Float, Int, Color, Point, Size and Rect move between two values; the
	/// other kinds step from one to the other.
	bool isContinuous(ValueKind kind);

	/// Reads the kind's text form, the one layout XML and properties.h use.
	/// Space and line ends around the value are dropped, except for a String.
	/// scalarBoth lets one number fill both axes of a Point. False, and out
	/// untouched, for text of another form. Text kinds take any text.
	bool parseStyleValue(ValueKind kind, const std::string& text, StyleValue& out, bool scalarBoth = false);
	std::string formatStyleValue(const StyleValue& v);

	/// The value a share t of the way from a to b. t is not clamped: a
	/// number may pass either end. Colour channels clamp to [0, 1]. Int
	/// rounds to nearest. SizeRule moves its value, min and max when both
	/// ends are of one kind (two fixed sizes, two percentages). Every other
	/// kind, and two values of different kinds, step: a below t = 1, b from
	/// there on.
	StyleValue interpolate(const StyleValue& a, const StyleValue& b, float t);
}
