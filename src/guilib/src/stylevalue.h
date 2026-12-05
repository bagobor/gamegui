#pragma once

// A property value that styles and animations can hold without knowing the
// property: its kind, and either numbers or interned text. Sheets read text
// into one once; the animator interpolates between two.

#include <cmath>
#include <cstring>
#include <string>

#include "vector.h"
#include "size.h"
#include "rect.h"
#include "color.h"
#include "layout.h"

// the copies and the destructor stay a test and a branch where they are used
#if defined(_MSC_VER)
#define GUI_STYLEVALUE_INLINE __forceinline
#else
#define GUI_STYLEVALUE_INLINE inline __attribute__((always_inline))
#endif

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
		// last one to go frees it. The rest copy as plain bytes.
		GUI_STYLEVALUE_INLINE StyleValue(const StyleValue& o) noexcept
		{
			bytesFrom(o);
			if (holdsText()) retainText(m_i);
		}
		GUI_STYLEVALUE_INLINE StyleValue(StyleValue&& o) noexcept
		{
			bytesFrom(o);
			o.m_i = 0;
		}
		GUI_STYLEVALUE_INLINE StyleValue& operator=(const StyleValue& o) noexcept
		{
			if (o.holdsText()) retainText(o.m_i);
			if (holdsText()) releaseText(m_i);
			bytesFrom(o);
			return *this;
		}
		GUI_STYLEVALUE_INLINE StyleValue& operator=(StyleValue&& o) noexcept
		{
			if (this != &o)
			{
				if (holdsText()) releaseText(m_i);
				bytesFrom(o);
				o.m_i = 0;
			}
			return *this;
		}
		GUI_STYLEVALUE_INLINE ~StyleValue()
		{
			if (holdsText()) releaseText(m_i);
		}
		static StyleValue of(float v) { StyleValue s; s.m_f[0] = v; return s; }
		static StyleValue of(int v) { StyleValue s; s.m_kind = ValueKind::Int; s.m_i = v; return s; }
		static StyleValue of(bool v) { StyleValue s; s.m_kind = ValueKind::Bool; s.m_i = v ? 1 : 0; return s; }
		static StyleValue of(const Color& v) { return numbers(ValueKind::Color, v.getRed(), v.getGreen(), v.getBlue(), v.getAlpha()); }
		static StyleValue of(const point& v) { return numbers(ValueKind::Point, v.x, v.y); }
		static StyleValue of(const Size& v) { return numbers(ValueKind::Size, v.width, v.height); }
		static StyleValue of(const Rect& v) { return numbers(ValueKind::Rect, v.m_left, v.m_top, v.m_right, v.m_bottom); }
		static StyleValue of(const SizeRule& v)
		{
			StyleValue s = numbers(ValueKind::SizeRule, v.value, v.min, v.max);
			s.m_rule = static_cast<unsigned char>(v.kind);
			return s;
		}
		/// Enum, Image, Font, String or Text. The text is interned: values
		/// with the same text share it and compare by its number.
		static StyleValue text(ValueKind kind, const std::string& s);

		ValueKind kind() const { return m_kind; }
		// Each reads a value of its own kind; for another kind the result
		// is that kind's zero.
		float asFloat() const { return m_kind == ValueKind::Float ? m_f[0] : 0.f; }
		int asInt() const { return m_kind == ValueKind::Int ? m_i : 0; }
		bool asBool() const { return m_kind == ValueKind::Bool && m_i != 0; }
		Color asColor() const { return m_kind == ValueKind::Color ? Color(m_f[0], m_f[1], m_f[2], m_f[3]) : Color(0.f, 0.f, 0.f, 0.f); }
		point asPoint() const { return m_kind == ValueKind::Point ? point(m_f[0], m_f[1]) : point(0.f, 0.f); }
		Size asSize() const { return m_kind == ValueKind::Size ? Size(m_f[0], m_f[1]) : Size(0.f, 0.f); }
		Rect asRect() const { return m_kind == ValueKind::Rect ? Rect(m_f[0], m_f[1], m_f[2], m_f[3]) : Rect(0.f, 0.f, 0.f, 0.f); }
		SizeRule asSizeRule() const
		{
			SizeRule r;
			if (m_kind != ValueKind::SizeRule) return r;
			r.kind = static_cast<SizeRule::Kind>(m_rule);
			r.value = m_f[0]; r.min = m_f[1]; r.max = m_f[2];
			return r;
		}
		const std::string& asText() const;

		/// False when a number in it is NaN or infinite.
		bool finite() const { return std::isfinite(m_f[0]) && std::isfinite(m_f[1]) && std::isfinite(m_f[2]) && std::isfinite(m_f[3]); }
		/// The same kind and the same value, number for number.
		bool operator==(const StyleValue& o) const
		{
			// the fields a kind does not use stay zero
			return m_kind == o.m_kind && m_rule == o.m_rule && m_i == o.m_i
				&& m_f[0] == o.m_f[0] && m_f[1] == o.m_f[1] && m_f[2] == o.m_f[2] && m_f[3] == o.m_f[3];
		}
		bool operator!=(const StyleValue& o) const { return !operator==(o); }

	private:
		// Enum and the kinds after it hold text, by number; text 0, the
		// empty one, is never freed
		bool holdsText() const { return m_kind >= ValueKind::Enum; }
		static StyleValue numbers(ValueKind kind, float a, float b, float c = 0.f, float d = 0.f)
		{
			StyleValue s;
			s.m_kind = kind;
			s.m_f[0] = a; s.m_f[1] = b; s.m_f[2] = c; s.m_f[3] = d;
			return s;
		}
		static void retainText(int n);
		static void releaseText(int n);
		void bytesFrom(const StyleValue& o) { std::memcpy(static_cast<void*>(this), &o, sizeof(StyleValue)); }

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
