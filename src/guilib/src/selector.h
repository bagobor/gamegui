#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace gui
{
	class System;
	class WindowBase;

	/// A parsed selector. Make one with parseSelector() and match it with
	/// matchSelector(); its parts are the matcher's business.
	///
	/// The grammar, as in CSS where the forms are the same:
	///
	///   path:A.B        the window System::find finds for that dotted path;
	///                   it stands alone, with nothing else around it
	///   Button          windows whose getType() is exactly that (a Button
	///                   is not a Label here)
	///   #Ok             windows named Ok
	///   [Text="OK"]     windows whose property has that text (propertyText);
	///                   [Text*="O"] when the text contains it. A window
	///                   whose class has no such property does not match.
	///                   Values are quoted with " or ', \ escapes the next
	///                   character.
	///   :visible        the window and every window it is in are visible
	///   :enabled        isEnabled(): it and every window it is in are enabled
	///   :focused        the window with the system's focus
	///   :has-text("s")  the Text property contains s
	///   A B, A > B      B inside A at any depth, B a child of A
	///   :nth(n)         the nth (from 0) of the whole selector's matches,
	///                   in document order; it must come last
	///
	/// Simple parts combine with no space between them: Button#Ok:enabled.
	/// Names are letters, digits, '_' and '-' (and any non-ASCII byte).
	struct Selector
	{
		enum class Combinator { Descendant, Child };
		enum class State { Visible, Enabled, Focused };

		struct Property
		{
			std::string name;
			std::string value;
			bool contains = false;	// *= rather than =
		};

		/// Simple parts with no combinator between them: Button#Ok:enabled.
		struct Compound
		{
			/// how it relates to the compound before it; the first has none
			Combinator combinator = Combinator::Descendant;
			std::string type;	// empty for any
			std::vector<std::string> names;
			std::vector<Property> properties;
			std::vector<State> states;
		};

		/// the path of a path: selector; empty for any other
		std::string path;
		/// left to right
		std::vector<Compound> compounds;
		/// :nth(n)
		bool hasNth = false;
		size_t nth = 0;
	};

	/// Whether the window is visible and so is every window it is in: what
	/// :visible tests.
	bool isShown(const WindowBase& wnd);

	/// Parses text into out. False when text is not a selector, with error
	/// set to "column N: ..." naming the 1-based column where it went wrong:
	/// one past the end when the text stopped short, and the opening quote
	/// of a string that has no closing one. out is then partly filled and of
	/// no use.
	bool parseSelector(const std::string& text, Selector& out, std::string& error);

	/// The windows inside root that sel matches, in document order (a
	/// window before its children, children in order). root itself is never
	/// a result, and neither is the system's root window. The parts of a
	/// selector left of a combinator may match windows above root, as in
	/// CSS's querySelectorAll, the system's root window included (as CSS's
	/// html is): "#systemroot > Panel" finds the panels at the top. A path:
	/// selector's window counts when it is inside root. Every match when
	/// all, else the first; with :nth(n), the nth match alone either way.
	std::vector<WindowBase*> matchSelector(System& sys, const Selector& sel, WindowBase& root, bool all);
}
