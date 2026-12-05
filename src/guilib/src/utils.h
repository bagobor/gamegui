#pragma once


#include <vector>
#include "align.h"
#include "layout.h"

namespace gui
{
	std::wstring UTF8ToUTF16(const std::string& text);
	/// The same into a string of the caller's, whose memory is used again.
	void UTF8ToUTF16(const std::string& text, std::wstring& out);
	std::string UTF16ToUTF8(const std::wstring& wtext);
	/// How many bytes of UTF-8 'text' the first 'units' UTF-16 units of
	/// UTF8ToUTF16(text) were read from. A byte that is not UTF-8 reads as
	/// one unit and counts as the bytes it takes in 'text'. A count that
	/// ends inside a surrogate pair takes the whole character, and one past
	/// the end gives the size of 'text'.
	size_t UTF8BytesForUTF16(const std::string& text, size_t units);

	/// One flag per offset 0..length of UTF-16 text: true where a character
	/// starts or the text ends. A character is one of Unicode's extended
	/// grapheme clusters: a surrogate pair, a letter with its combining
	/// marks, a flag, an emoji with its skin tone or a ZWJ sequence is one.
	std::vector<bool> graphemeBounds(const std::wstring& text);

	class Size;
	Size StringToSize(const std::string& str);
	std::string SizeToString(const Size& val);

	struct  vec2;
	typedef	vec2 point;
	point StringToPoint(const std::string& str);
	std::string PointToString(const point& val);

	bool StringToBool(const std::string& str);
	const std::string& BoolToString(bool val);

	class Rect;
	Rect StringToArea(const std::string& str);
	Rect StringToRect(const std::string& str);
	std::string RectToString(const Rect& val);

	Align StringToAlign(const std::string& str);
	std::string AlignToString(Align val);

	unsigned int StringToAlignment(const std::string& str);
	std::string AlignmentToString(unsigned int val);

	class Color;
	Color StringToColor(const std::string& str);
	std::string ColorToString(const Color& val);
	Color HexStringToColor(const std::string& str);
	std::string ColorToHexString(const Color& val);

	// Layout properties. Case-insensitive, whitespace-tolerant; each returns
	// false and leaves `out` untouched on bad input.
	/// "<n>", "fixed <n>", "fit [min [max]]", "grow [min [max]]", "<n>%", "auto"
	bool StringToSizeRule(const std::string& s, SizeRule& out);
	std::string SizeRuleToString(const SizeRule& r);
	/// "none", "row", "column"
	bool StringToLayoutDirection(const std::string& s, LayoutDirection& out);
	std::string LayoutDirectionToString(LayoutDirection d);
	/// "8" (all four sides) or "left top right bottom"
	bool StringToPadding(const std::string& s, Rect& out);
	/// one number >= 0, e.g. a gap
	bool StringToLength(const std::string& s, float& out);
}
