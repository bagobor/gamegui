#pragma once

// Window properties described with cpp-props-nonintrusive: each window class
// lists its properties once, under the names its XML uses, and a
// PropertyList shows and edits them. The window classes themselves are not
// changed; the properties go through their existing getters and setters.

#include <iosfwd>
#include <string>

#include <props/props.h>

#include "layout.h"
#include "textformatting.h"

namespace gui
{
	struct vec2;
	typedef vec2 point;
	class Size;
	class Rect;
	class Color;
	class WindowBase;

	// Text forms of the property value types, the same as in layout XML.
	// Reading takes the whole of the text and fails on anything else.
	/// "x y"
	std::ostream& operator<<(std::ostream& os, const point& v);
	std::istream& operator>>(std::istream& is, point& v);
	/// "width height"
	std::ostream& operator<<(std::ostream& os, const Size& v);
	std::istream& operator>>(std::istream& is, Size& v);
	/// "left top right bottom"; reads one number for all four too, none
	/// negative, as Padding (the one Rect property) does in XML
	std::ostream& operator<<(std::ostream& os, const Rect& v);
	std::istream& operator>>(std::istream& is, Rect& v);
	/// "red green blue [alpha]", each 0..1
	std::ostream& operator<<(std::ostream& os, const Color& v);
	std::istream& operator>>(std::istream& is, Color& v);
	/// "fit", "grow 10 200", "120", "50%", "auto"
	std::ostream& operator<<(std::ostream& os, const SizeRule& v);
	std::istream& operator>>(std::istream& is, SizeRule& v);
	/// "left | top", "hcenter | vcenter": the words ChildAlign takes in XML
	std::ostream& operator<<(std::ostream& os, const ChildAlignFlags& v);
	std::istream& operator>>(std::istream& is, ChildAlignFlags& v);
	/// "none", "row", "column"
	std::ostream& operator<<(std::ostream& os, LayoutDirection v);
	std::istream& operator>>(std::istream& is, LayoutDirection& v);
	/// "LeftAligned", "Centred", "WordWrapLeftAligned", ...
	std::ostream& operator<<(std::ostream& os, TextFormatting v);
	std::istream& operator>>(std::istream& is, TextFormatting& v);

	/// Registers the properties of every built-in window class. Runs once;
	/// later calls do nothing. The WindowManager calls it.
	void registerWindowProperties();

	/// A number as short text: "0.5", "12", "-3.25", with as many digits as
	/// reading it back to the same float takes. The point is '.' whatever
	/// the C locale's is.
	std::string numberText(float v);

	/// strtod as it reads in the "C" locale: the point is '.', and the
	/// locale's own one (a comma in many) ends the number.
	double readNumber(const char* text, char** end);

	/// The properties of `wnd`'s own class, or those of WindowBase when its
	/// class has none registered.
	props::object_ref windowProperties(WindowBase& wnd);

	/// A property's value as text: floats short ("0.5", not "0.5000000"),
	/// everything else in its text form.
	std::string propertyText(const props::property& p, const props::object_ref& owner);

	/// The property of that name, in that letter case first, else in any;
	/// null when the class has none.
	const props::property* findProperty(const props::object_ref& obj, const std::string& name);

	/// Sets a property from text, the way a PropertyList edit does. False
	/// when the property is read-only, the text is not of its form, a number
	/// is outside the property's "min"/"max" attributes, or the setter
	/// refused it (the value stayed as it was).
	bool setPropertyText(const props::property& p, const props::object_ref& owner, const std::string& text);
}
