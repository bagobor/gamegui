#pragma once


#include <string>
#include <vector>
#include "align.h"
#include "layout.h"

namespace gui
{
	std::wstring UTF8ToUTF16(const std::string& text);
	/// The same into a string of the caller's, whose memory is used again.
	void UTF8ToUTF16(const std::string& text, std::wstring& out);
	std::string UTF16ToUTF8(const std::wstring& wtext);
	/// 'text' as well-formed UTF-8, as UTF8ToUTF16 reads it: a byte that
	/// cannot start a character (Latin-1 text) becomes one U+FFFD, and so
	/// does an ill-formed or cut sequence together with its trail bytes. Code that keeps byte offsets into a text and measures it as
	/// UTF-16 starts from this, so the two agree.
	std::string UTF8ReplaceInvalid(const std::string& text);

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
