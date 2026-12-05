#include "stdafx.h"
#include "stylevalue.h"

#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <sstream>
#include <unordered_map>
#include <vector>

#include "properties.h"

namespace gui
{
	namespace
	{
		/// The texts StyleValues hold, each once, with how many values hold
		/// it. A text no value holds is freed and its place reused. A deque
		/// never moves what it holds, so a text stays where it is while a
		/// value holds it. Not for use from two threads at once.
		struct TextPool
		{
			struct Entry
			{
				std::string text;
				unsigned refs = 0;
			};
			std::deque<Entry> entries;
			std::unordered_map<std::string, int> numbers;
			std::vector<int> unused;

			TextPool() { entries.emplace_back(); numbers[std::string()] = 0; }

			/// The text's number, held once more.
			int acquire(const std::string& s)
			{
				const std::unordered_map<std::string, int>::const_iterator it = numbers.find(s);
				if (it != numbers.end())
				{
					if (it->second != 0) ++entries[it->second].refs;
					return it->second;
				}
				int n;
				if (!unused.empty())
				{
					n = unused.back();
					unused.pop_back();
				}
				else
				{
					n = static_cast<int>(entries.size());
					entries.emplace_back();
				}
				entries[n].text = s;
				entries[n].refs = 1;
				numbers.emplace(s, n);
				return n;
			}

			void release(int n)
			{
				Entry& e = entries[n];
				if (--e.refs != 0) return;
				numbers.erase(e.text);
				std::string().swap(e.text);
				unused.push_back(n);
			}
		};

		TextPool& pool()
		{
			// never destroyed: a static StyleValue may let its text go
			// after this would have been
			static TextPool* p = new TextPool;
			return *p;
		}

		bool isTextKind(ValueKind kind)
		{
			return kind == ValueKind::Enum || kind == ValueKind::Image || kind == ValueKind::Font
				|| kind == ValueKind::String || kind == ValueKind::Text;
		}

		std::string trimmed(const std::string& s)
		{
			const size_t first = s.find_first_not_of(" \t\r\n");
			if (first == std::string::npos) return std::string();
			const size_t last = s.find_last_not_of(" \t\r\n");
			return s.substr(first, last - first + 1);
		}

		template <typename T>
		bool readForm(const std::string& text, T& out)
		{
			std::istringstream is(text);
			T v;
			if (!(is >> v)) return false;
			out = v;
			return true;
		}

		template <typename T>
		std::string writeForm(const T& v)
		{
			std::ostringstream os;
			os << v;
			return os.str();
		}

		float mix(float a, float b, float t) { return a + (b - a) * t; }
		float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
	}

	void StyleValue::retainText(int n)
	{
		++pool().entries[n].refs;
	}

	void StyleValue::releaseText(int n)
	{
		pool().release(n);
	}

	size_t styleTextCount()
	{
		return pool().numbers.size() - 1;
	}

	StyleValue StyleValue::of(float v)
	{
		StyleValue s;
		s.m_f[0] = v;
		return s;
	}

	StyleValue StyleValue::of(int v)
	{
		StyleValue s;
		s.m_kind = ValueKind::Int;
		s.m_i = v;
		return s;
	}

	StyleValue StyleValue::of(bool v)
	{
		StyleValue s;
		s.m_kind = ValueKind::Bool;
		s.m_i = v ? 1 : 0;
		return s;
	}

	StyleValue StyleValue::of(const Color& v)
	{
		StyleValue s;
		s.m_kind = ValueKind::Color;
		s.m_f[0] = v.getRed(); s.m_f[1] = v.getGreen(); s.m_f[2] = v.getBlue(); s.m_f[3] = v.getAlpha();
		return s;
	}

	StyleValue StyleValue::of(const point& v)
	{
		StyleValue s;
		s.m_kind = ValueKind::Point;
		s.m_f[0] = v.x; s.m_f[1] = v.y;
		return s;
	}

	StyleValue StyleValue::of(const Size& v)
	{
		StyleValue s;
		s.m_kind = ValueKind::Size;
		s.m_f[0] = v.width; s.m_f[1] = v.height;
		return s;
	}

	StyleValue StyleValue::of(const Rect& v)
	{
		StyleValue s;
		s.m_kind = ValueKind::Rect;
		s.m_f[0] = v.m_left; s.m_f[1] = v.m_top; s.m_f[2] = v.m_right; s.m_f[3] = v.m_bottom;
		return s;
	}

	StyleValue StyleValue::of(const SizeRule& v)
	{
		StyleValue s;
		s.m_kind = ValueKind::SizeRule;
		s.m_rule = static_cast<unsigned char>(v.kind);
		s.m_f[0] = v.value; s.m_f[1] = v.min; s.m_f[2] = v.max;
		return s;
	}

	StyleValue StyleValue::text(ValueKind kind, const std::string& text)
	{
		StyleValue s;
		s.m_kind = isTextKind(kind) ? kind : ValueKind::Text;
		s.m_i = pool().acquire(text);
		return s;
	}

	float StyleValue::asFloat() const { return m_kind == ValueKind::Float ? m_f[0] : 0.f; }
	int StyleValue::asInt() const { return m_kind == ValueKind::Int ? m_i : 0; }
	bool StyleValue::asBool() const { return m_kind == ValueKind::Bool && m_i != 0; }
	Color StyleValue::asColor() const { return m_kind == ValueKind::Color ? Color(m_f[0], m_f[1], m_f[2], m_f[3]) : Color(0.f, 0.f, 0.f, 0.f); }
	point StyleValue::asPoint() const { return m_kind == ValueKind::Point ? point(m_f[0], m_f[1]) : point(0.f, 0.f); }
	Size StyleValue::asSize() const { return m_kind == ValueKind::Size ? Size(m_f[0], m_f[1]) : Size(0.f, 0.f); }
	Rect StyleValue::asRect() const { return m_kind == ValueKind::Rect ? Rect(m_f[0], m_f[1], m_f[2], m_f[3]) : Rect(0.f, 0.f, 0.f, 0.f); }

	SizeRule StyleValue::asSizeRule() const
	{
		SizeRule r;
		if (m_kind != ValueKind::SizeRule) return r;
		r.kind = static_cast<SizeRule::Kind>(m_rule);
		r.value = m_f[0]; r.min = m_f[1]; r.max = m_f[2];
		return r;
	}

	const std::string& StyleValue::asText() const
	{
		return pool().entries[isTextKind(m_kind) ? m_i : 0].text;
	}

	bool StyleValue::finite() const
	{
		return std::isfinite(m_f[0]) && std::isfinite(m_f[1]) && std::isfinite(m_f[2]) && std::isfinite(m_f[3]);
	}

	bool StyleValue::operator==(const StyleValue& o) const
	{
		// the fields a kind does not use stay zero
		return m_kind == o.m_kind && m_rule == o.m_rule && m_i == o.m_i
			&& m_f[0] == o.m_f[0] && m_f[1] == o.m_f[1] && m_f[2] == o.m_f[2] && m_f[3] == o.m_f[3];
	}

	bool isContinuous(ValueKind kind)
	{
		return kind == ValueKind::Float || kind == ValueKind::Int || kind == ValueKind::Color
			|| kind == ValueKind::Point || kind == ValueKind::Size || kind == ValueKind::Rect;
	}

	bool parseStyleValue(ValueKind kind, const std::string& text, StyleValue& out, bool scalarBoth)
	{
		// space and line ends around a value are not part of it, as around
		// the text of an XML node; only a plain string keeps them
		if (kind != ValueKind::String)
		{
			const std::string t = trimmed(text);
			if (t.size() != text.size())
				return parseStyleValue(kind, t, out, scalarBoth);
		}
		switch (kind)
		{
		case ValueKind::Float:
		{
			const std::string t = trimmed(text);
			char* end = nullptr;
			const float v = static_cast<float>(readNumber(t.c_str(), &end));
			if (t.empty() || *end || !std::isfinite(v)) return false;
			out = StyleValue::of(v);
			return true;
		}
		case ValueKind::Int:
		{
			const std::string t = trimmed(text);
			char* end = nullptr;
			errno = 0;
			const long v = std::strtol(t.c_str(), &end, 10);
			// a long of 32 bits stops at INT_MAX: ERANGE says it went past
			if (t.empty() || *end || errno == ERANGE || v < INT_MIN || v > INT_MAX) return false;
			out = StyleValue::of(static_cast<int>(v));
			return true;
		}
		case ValueKind::Bool:
		{
			const std::string t = trimmed(text);
			if (t == "true" || t == "1") out = StyleValue::of(true);
			else if (t == "false" || t == "0") out = StyleValue::of(false);
			else return false;
			return true;
		}
		case ValueKind::Color:
		{
			Color v;
			if (!readForm(text, v)) return false;
			out = StyleValue::of(v);
			return true;
		}
		case ValueKind::Point:
		{
			point v;
			if (!readForm(text, v))
			{
				StyleValue one;
				if (!scalarBoth || !parseStyleValue(ValueKind::Float, text, one)) return false;
				v = point(one.asFloat(), one.asFloat());
			}
			out = StyleValue::of(v);
			return true;
		}
		case ValueKind::Size:
		{
			Size v;
			if (!readForm(text, v)) return false;
			out = StyleValue::of(v);
			return true;
		}
		case ValueKind::Rect:
		{
			Rect v;
			if (!readForm(text, v)) return false;
			out = StyleValue::of(v);
			return true;
		}
		case ValueKind::SizeRule:
		{
			SizeRule v;
			if (!readForm(text, v)) return false;
			out = StyleValue::of(v);
			return true;
		}
		default:
			out = StyleValue::text(kind, text);
			return true;
		}
	}

	std::string formatStyleValue(const StyleValue& v)
	{
		switch (v.kind())
		{
		case ValueKind::Float: return numberText(v.asFloat());
		case ValueKind::Int: return std::to_string(v.asInt());
		case ValueKind::Bool: return v.asBool() ? "true" : "false";
		case ValueKind::Color: return writeForm(v.asColor());
		case ValueKind::Point: return writeForm(v.asPoint());
		case ValueKind::Size: return writeForm(v.asSize());
		case ValueKind::Rect: return writeForm(v.asRect());
		case ValueKind::SizeRule: return writeForm(v.asSizeRule());
		default: return v.asText();
		}
	}

	StyleValue interpolate(const StyleValue& a, const StyleValue& b, float t)
	{
		if (a.kind() == b.kind())
		{
			switch (a.kind())
			{
			case ValueKind::Float:
				return StyleValue::of(mix(a.asFloat(), b.asFloat(), t));
			case ValueKind::Int:
				return StyleValue::of(static_cast<int>(std::lround(mix(static_cast<float>(a.asInt()), static_cast<float>(b.asInt()), t))));
			case ValueKind::Color:
			{
				const Color x = a.asColor(), y = b.asColor();
				return StyleValue::of(Color(
					clamp01(mix(x.getRed(), y.getRed(), t)), clamp01(mix(x.getGreen(), y.getGreen(), t)),
					clamp01(mix(x.getBlue(), y.getBlue(), t)), clamp01(mix(x.getAlpha(), y.getAlpha(), t))));
			}
			case ValueKind::Point:
			{
				const point x = a.asPoint(), y = b.asPoint();
				return StyleValue::of(point(mix(x.x, y.x, t), mix(x.y, y.y, t)));
			}
			case ValueKind::Size:
			{
				const Size x = a.asSize(), y = b.asSize();
				return StyleValue::of(Size(mix(x.width, y.width, t), mix(x.height, y.height, t)));
			}
			case ValueKind::Rect:
			{
				const Rect x = a.asRect(), y = b.asRect();
				return StyleValue::of(Rect(mix(x.m_left, y.m_left, t), mix(x.m_top, y.m_top, t),
					mix(x.m_right, y.m_right, t), mix(x.m_bottom, y.m_bottom, t)));
			}
			case ValueKind::SizeRule:
			{
				const SizeRule x = a.asSizeRule(), y = b.asSizeRule();
				if (x.kind != y.kind) break;
				SizeRule r;
				r.kind = x.kind;
				r.value = mix(x.value, y.value, t);
				r.min = mix(x.min, y.min, t);
				r.max = mix(x.max, y.max, t);
				return StyleValue::of(r);
			}
			default:
				break;
			}
		}
		return t < 1.f ? a : b;
	}
}
