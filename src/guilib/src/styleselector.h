#pragma once

// A style rule's selector: one compound of an optional type, any classes,
// an optional name, any states and an optional part, as in
// "Button.danger:hovered" or "Slider::track". A space and '>' are kept free
// for combinators, which are not supported. See docs/styles.md.

#include <string>
#include <vector>

namespace gui
{
	struct StyleSelector
	{
		std::string type;					// empty: any
		std::vector<std::string> classes;	// sorted, no repeats
		std::string name;
		unsigned short states = 0;			// State bits, all required
		std::string part;

		/// One compound. False, with a message in error, for anything else:
		/// a space or '>' between parts gets "combinators are not supported".
		static bool parse(const std::string& text, StyleSelector& out, std::string& error);
		/// The selector's weight in the cascade: name 0x10000, each class
		/// 0x100, type 1.
		unsigned weight() const;
		/// Type against a window's class chain (derived classes match),
		/// classes as a subset of the window's (sorted), name exact. States
		/// are not looked at.
		bool matches(const std::vector<std::string>& typeChain, const std::vector<std::string>& classes, const std::string& name) const;
	};
}
