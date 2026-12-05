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
		if (n != 0) ++pool().entries[n].refs;
	}

	void StyleValue::releaseText(int n)
	{
		if (n != 0) pool().release(n);
	}

	size_t styleTextCount()
	{
		return pool().numbers.size() - 1;
	}

	StyleValue StyleValue::text(ValueKind kind, const std::string& text)
	{
		StyleValue s;
		s.m_kind = isTextKind(kind) ? kind : ValueKind::Text;
		s.m_i = pool().acquire(text);
		return s;
	}

	const std::string& StyleValue::asText() const
	{
		return pool().entries[isTextKind(m_kind) ? m_i : 0].text;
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
			{
				// in double, which holds every int; past either end of the
				// int range it stops there
				const double x = a.asInt(), y = b.asInt();
				const double v = std::round(x + (y - x) * static_cast<double>(t));
				return StyleValue::of(v >= INT_MAX ? INT_MAX : (v <= INT_MIN ? INT_MIN : static_cast<int>(v)));
			}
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
