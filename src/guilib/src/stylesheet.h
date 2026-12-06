#pragma once

// A style sheet: the rules of one <Styles> file, each a selector with
// property declarations and transitions, and an index that finds the rules
// a window can match. Values stay text until a rule is applied. See
// docs/styles.md.

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "styleselector.h"
#include "transition.h"

namespace xml
{
	class node;
}

namespace gui
{
	class System;

	struct TransitionSpec
	{
		std::vector<std::string> properties;	// empty: every property the change touches
		float duration = 0.f;
		Easing easing = Easing::standard();
		float delay = 0.f;
	};

	struct StyleDeclaration
	{
		std::string property;
		std::string text;		// the value as written, or "$name"
		int line = 0;			// 0: the XML reader keeps no positions
	};

	struct StyleRule
	{
		StyleSelector selector;
		std::string text;		// the selector as written
		std::vector<StyleDeclaration> declarations;
		std::vector<TransitionSpec> transitions;
		unsigned order = 0;		// position in the sheet
	};

	class StyleSheet
	{
	public:
		/// Reads a <Styles> file. Null, with an error logged, when the file
		/// is missing or is not XML with a <Styles> root.
		static std::shared_ptr<StyleSheet> load(System& system, const std::string& file);
		/// Reads a <Styles> element; source names it in messages. Null, with
		/// an error logged, for an empty node or one of another name.
		static std::shared_ptr<StyleSheet> parse(System& system, xml::node styles, const std::string& source);
		/// The same from the text of a file.
		static std::shared_ptr<StyleSheet> parseText(System& system, const std::string& text, const std::string& source);

		const std::string& source() const { return m_source; }
		const std::vector<StyleRule>& rules() const { return m_rules; }
		/// Appends, in sheet order, the rules whose selector matches this
		/// type chain, classes (sorted) and name, found through an index by
		/// name, class and type. States are not looked at; a rule naming a
		/// part is never a candidate.
		void candidates(const std::vector<std::string>& typeChain, const std::vector<std::string>& classes,
			const std::string& name, std::vector<const StyleRule*>& out) const;
		/// True when a rule names a window called this.
		bool namesWindow(const std::string& name) const { return m_byName.count(name) != 0; }
		/// True when a declaration's value is "$name".
		bool usesVariable(const std::string& name) const { return m_variables.count(name) != 0; }

	private:
		typedef std::unordered_map<std::string, std::vector<unsigned> > Bucket;

		void index();

		std::string m_source;
		std::vector<StyleRule> m_rules;
		std::unordered_set<std::string> m_variables;
		// each rule sits in one place: under its name, else its first
		// class, else its type, else with the rules for any window
		Bucket m_byName, m_byClass, m_byType;
		std::vector<unsigned> m_any;
	};
}
