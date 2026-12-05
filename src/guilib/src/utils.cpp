#include "stdafx.h"
#include "utils.h"

#include "vector.h"
#include "rect.h"
#include "color.h"

#include "utf8.h"
#include <cmath>

#include "base.h"

#include "graphemebreak.h"


namespace gui
{
	// translate from UTF-8 to UTF-16
	std::wstring UTF8ToUTF16(const std::string& text)
	{	
		std::wstring out;
		UTF8ToUTF16(text, out);
		return out;
	}

	namespace
	{
		// The character at 'it', which moves past it. Bytes that are not
		// UTF-8 (Latin-1 text, a cut string) read as U+FFFD: one for each
		// maximal part of a sequence (Unicode's rule), so an overlong form
		// or an encoded surrogate reads as one U+FFFD per byte.
		// (the vendored utf8::replace_invalid does not compile)
		uint32_t nextLenient(std::string::const_iterator& it, std::string::const_iterator end)
		{
			std::string::const_iterator at = it;
			try
			{
				const uint32_t cp = utf8::next(at, end);
				it = at;
				return cp;
			}
			catch (const utf8::exception&)
			{
			}
			// skip the continuation bytes the lead allows, the second one
			// in the lead's own range
			const unsigned char lead = (unsigned char)*it;
			size_t more = lead >= 0xF0 && lead <= 0xF4 ? 3 : lead >= 0xE0 && lead <= 0xEF ? 2 : lead >= 0xC2 && lead <= 0xDF ? 1 : 0;
			const unsigned char lo = lead == 0xE0 ? 0xA0 : lead == 0xF0 ? 0x90 : 0x80;
			const unsigned char hi = lead == 0xED ? 0x9F : lead == 0xF4 ? 0x8F : 0xBF;
			at = it + 1;
			for (bool second = true; more > 0 && at != end; --more, second = false)
			{
				const unsigned char c = (unsigned char)*at;
				if (second ? (c < lo || c > hi) : (c & 0xC0) != 0x80)
					break;
				++at;
			}
			it = at;
			return 0xFFFD;
		}
	}

	void UTF8ToUTF16(const std::string& text, std::wstring& out)
	{
		out.clear();
		// never more units than bytes: one allocation, not one per doubling
		out.reserve(text.size());
		try
		{
			utf8::utf8to16(text.begin(), text.end(), std::back_inserter(out));
		}
		catch (const utf8::exception&)
		{
			// a byte that is not UTF-8: show U+FFFD for it rather than
			// throw out of setText
			out.clear();
			for (std::string::const_iterator it = text.begin(); it != text.end();)
			{
				const uint32_t cp = nextLenient(it, text.end());
				if (cp > 0xFFFF)
				{
					out += (wchar_t)(0xD800 + ((cp - 0x10000) >> 10));
					out += (wchar_t)(0xDC00 + ((cp - 0x10000) & 0x3FF));
				}
				else
					out += (wchar_t)cp;
			}
		}
	}

	size_t UTF8BytesForUTF16(const std::string& text, size_t units)
	{
		// read as UTF8ToUTF16 reads, counting the units each character makes
		std::string::const_iterator it = text.begin();
		for (size_t made = 0; made < units && it != text.end();)
			made += nextLenient(it, text.end()) > 0xFFFF ? 2 : 1;
		return static_cast<size_t>(it - text.begin());
	}

	// translate from UTF-16 to UTF-8
	std::string UTF16ToUTF8(const std::wstring& wtext)
	{	
		std::string out;
		try
		{
			utf8::utf16to8(wtext.begin(), wtext.end(), std::back_inserter(out));
		}
		catch (const utf8::exception&)
		{
			// an unpaired surrogate (a pair split by editing): drop it
			std::wstring clean;
			clean.reserve(wtext.size());
			for (size_t i = 0; i < wtext.size(); ++i)
			{
				const unsigned c = (unsigned)wtext[i];
				const bool lead = c >= 0xD800 && c <= 0xDBFF;
				const bool trail = c >= 0xDC00 && c <= 0xDFFF;
				if (lead && i + 1 < wtext.size()
					&& (unsigned)wtext[i + 1] >= 0xDC00 && (unsigned)wtext[i + 1] <= 0xDFFF)
				{
					clean += wtext[i];
					clean += wtext[++i];
				}
				else if (!lead && !trail)
					clean += wtext[i];
			}
			out.clear();
			utf8::utf16to8(clean.begin(), clean.end(), std::back_inserter(out));
		}
		return out;
	}

	point StringToPoint(const std::string& str)
	{
		int x=0, y=0;
		sscanf(str.c_str(), "%d %d", &x, &y);
		return point((float)x, (float)y);
	}

	std::string PointToString(const point& val)
	{
		char buff[128] = {0};
		snprintf(buff, sizeof (buff), "%d %d", (int)val.x, (int)val.y);
		return std::string(buff);
	}

	bool StringToBool(const std::string& str)
	{
		if (str.empty()) return false;
		if (str.size() == 1) {
			return (str.front() == '1');
		}

		// length of "true" is 4
		static const std::string true_str = "true";
		if (str.size() != true_str.size()) return false;

		for (size_t i = 0; i < true_str.size(); ++i)
		{
			if (tolower(str[i]) != true_str[i]) return false;
		}
		return true;
	}

	const std::string& BoolToString(bool val)
	{
		static const std::string true_str("true");
		static const std::string false_str("false");
		return val ? true_str : false_str;
	}

	Size StringToSize(const std::string& str)
	{
		float w=0,h=0;
		sscanf(str.c_str(), "%f %f", &w, &h);
		return Size((float)w, (float)h);
	}

	std::string SizeToString(const Size& val)
	{
		char buff[128] = {0};
		snprintf(buff, sizeof (buff), "%d %d", (int)val.width, (int)val.height);
		return std::string(buff);
	}

	Rect StringToArea(const std::string& str)
	{
		float x = 0;
		float y = 0;
		float w = 0;
		float h = 0;
		sscanf(str.c_str(), "%f %f %f %f", &x, &y, &w, &h);
		return Rect(point(x, y), Size(w, h));
	}

	Rect StringToRect(const std::string& str)
	{
		float x = 0;
		float y = 0;
		float w = 0;
		float h = 0;
		sscanf(str.c_str(), "%f %f %f %f", &x, &y, &w, &h);
		return Rect(x, y, w, h);
	}

	std::string RectToString(const Rect& val)
	{
		char buff[128] = {0};
		snprintf(buff, sizeof (buff), "%d %d %d %d", (int)val.m_left, (int)val.m_top, (int)(val.m_right - val.m_left), (int)(val.m_bottom - val.m_top));

		return std::string(buff);
	}

	Align StringToAlign(const std::string& str)
	{
		if(str == "left" || str == "Left")
			return Left;
		if(str == "top" || str == "Top")
			return Top;
		if(str == "right" || str == "Right")
			return Right;
		if(str == "bottom" || str == "Bottom")
			return Bottom;
		if(str == "hcenter" || str == "HCenter")
			return HCenter;
		if(str == "vcenter" || str == "VCenter")
			return VCenter;

		return None;
	}

	std::string AlignToString(Align val)
	{
		switch(val)
		{
		case Left:
			return "left";
			break;
		case Top:
			return "top";
			break;
		case Right:
			return "right";
			break;
		case Bottom:
			return "bottom";
			break;
		case HCenter:
			return "hcenter";
			break;
		case VCenter:
			return "vcenter";
			break;
		case None:
		default:
			return "none";
			break;
		};
	}

	unsigned int StringToAlignment(const std::string& str)
	{		
		if (str.empty()) return 0;

		auto tokens = tokenize<char>(", |", str);

		unsigned int a = 0;
		for (auto token : tokens) {
			a |= StringToAlign(token);
		}
		return a;
	}

	std::string AlignmentToString(unsigned int val)
	{
		std::string out;

		for(unsigned int i = 0; i < 8; i++)
		{
			Align a = static_cast<Align>((1 << i) & val);
			if(a == None) continue;
			if(!out.empty()) out += " | ";
			out += AlignToString(a);
		}

		return out;
	}

	Color StringToColor(const std::string& str)
	{
		float r = 0.f;
		float g = 0.f;
		float b = 0.f;
		float a = 1.f;
		sscanf(str.c_str(), "%f %f %f %f", &r, &g, &b, &a);

		return Color(r,g,b,a);
	}

	std::string ColorToString(const Color& val)
	{
		char buff[128] = {0};
		snprintf(buff, sizeof (buff), "%f %f %f %f", val.getRed(), val.getGreen(), val.getBlue(), val.getAlpha());
		return std::string(buff);
	}

	Color HexStringToColor(const std::string& str)
	{
		unsigned int val = (unsigned int)-1;
		sscanf(str.c_str(), "%8x", &val);
		val |= 0xFF000000; // ensure alpha is 1
		return Color(val);
	}

	std::string ColorToHexString(const Color& val)
	{
		char buff[128] = {0};
		snprintf(buff, sizeof (buff), "%08x", val.getARGB());
		return std::string(buff);
	}

	namespace
	{
		std::vector<std::string> splitWords(const std::string& s)
		{
			std::vector<std::string> words;
			std::string word;
			for (char c : s)
			{
				if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
				{
					if (!word.empty())
						words.push_back(word);
					word.clear();
				}
				else
				{
					word += (char)tolower((unsigned char)c);
				}
			}
			if (!word.empty())
				words.push_back(word);
			return words;
		}

		/// A whole word that is a finite number >= 0.
		bool parseNonNegative(const std::string& word, float& out)
		{
			// no minus sign ("-0" reads as negative zero) and no hex ("0x10"),
			// both of which strtof takes
			if (word.empty() || word[0] == '-' || word.find_first_of("xX") != std::string::npos)
				return false;
			const char* begin = word.c_str();
			char* end = nullptr;
			float v = strtof(begin, &end);
			if (end != begin + word.size() || !std::isfinite(v) || v < 0.f)
				return false;
			out = v;
			return true;
		}

		/// The shortest text that reads back as the same float.
		std::string numberToString(float v)
		{
			char buff[64] = {0};
			snprintf(buff, sizeof(buff), "%g", v);
			if (strtof(buff, nullptr) != v)
				snprintf(buff, sizeof(buff), "%.9g", v);
			return buff;
		}
	}

	bool StringToSizeRule(const std::string& s, SizeRule& out)
	{
		std::vector<std::string> words = splitWords(s);
		if (words.empty())
			return false;

		SizeRule r;
		// "25%", "25 %"
		std::string& last = words.back();
		if (last[last.size() - 1] == '%')
		{
			last.erase(last.size() - 1);
			if (last.empty())
				words.pop_back();
			if (words.size() != 1 || !parseNonNegative(words[0], r.value) || r.value > 100.f)
				return false;
			r.kind = SizeRule::Percent;
			out = r;
			return true;
		}

		const std::string& head = words[0];
		if (head == "auto")
		{
			if (words.size() != 1)
				return false;
			r.kind = SizeRule::Auto;
		}
		else if (head == "fixed")
		{
			if (words.size() != 2 || !parseNonNegative(words[1], r.value))
				return false;
			r.kind = SizeRule::Fixed;
		}
		else if (head == "fit" || head == "grow")
		{
			if (words.size() > 3)
				return false;
			if (words.size() > 1 && !parseNonNegative(words[1], r.min))
				return false;
			if (words.size() > 2 && !parseNonNegative(words[2], r.max))
				return false;
			if (r.max > 0.f && r.min > r.max)
				return false;
			r.kind = head == "fit" ? SizeRule::Fit : SizeRule::Grow;
		}
		else
		{
			if (words.size() != 1 || !parseNonNegative(head, r.value))
				return false;
			r.kind = SizeRule::Fixed;
		}
		out = r;
		return true;
	}

	std::string SizeRuleToString(const SizeRule& r)
	{
		switch (r.kind)
		{
		case SizeRule::Fixed:
			return numberToString(r.value);
		case SizeRule::Percent:
			return numberToString(r.value) + "%";
		case SizeRule::Fit:
		case SizeRule::Grow:
		{
			std::string out = r.kind == SizeRule::Fit ? "fit" : "grow";
			if (r.min > 0.f || r.max > 0.f)
				out += " " + numberToString(r.min);
			if (r.max > 0.f)
				out += " " + numberToString(r.max);
			return out;
		}
		case SizeRule::Auto:
		default:
			return "auto";
		}
	}

	bool StringToLayoutDirection(const std::string& s, LayoutDirection& out)
	{
		std::vector<std::string> words = splitWords(s);
		if (words.size() != 1)
			return false;
		if (words[0] == "none")
			out = LayoutNone;
		else if (words[0] == "row")
			out = LayoutRow;
		else if (words[0] == "column")
			out = LayoutColumn;
		else
			return false;
		return true;
	}

	std::string LayoutDirectionToString(LayoutDirection d)
	{
		switch (d)
		{
		case LayoutRow: return "row";
		case LayoutColumn: return "column";
		case LayoutNone:
		default: return "none";
		}
	}

	bool StringToLength(const std::string& s, float& out)
	{
		std::vector<std::string> words = splitWords(s);
		float v = 0.f;
		if (words.size() != 1 || !parseNonNegative(words[0], v))
			return false;
		out = v;
		return true;
	}

	bool StringToPadding(const std::string& s, Rect& out)
	{
		std::vector<std::string> words = splitWords(s);
		float v[4];
		if (words.size() != 1 && words.size() != 4)
			return false;
		for (size_t i = 0; i < words.size(); ++i)
			if (!parseNonNegative(words[i], v[i]))
				return false;
		if (words.size() == 1)
			v[1] = v[2] = v[3] = v[0];
		out = Rect(v[0], v[1], v[2], v[3]);
		return true;
	}
}

namespace gui
{
	std::vector<bool> graphemeBounds(const std::wstring& text)
	{
		const size_t len = text.length();
		std::vector<bool> bounds(len + 1, false);
		bounds[0] = bounds[len] = true;
		if (len < 2)
			return bounds;
		std::vector<utf16_t> units(text.begin(), text.end());
		std::vector<char> brks(len);
		set_graphemebreaks_utf16(units.data(), len, nullptr, brks.data());
		// brks[i] is the break after unit i
		for (size_t i = 0; i + 1 < len; ++i)
			bounds[i + 1] = brks[i] == GRAPHEMEBREAK_BREAK;
		return bounds;
	}
}
