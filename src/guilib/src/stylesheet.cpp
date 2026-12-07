#include "stdafx.h"
#include "stylesheet.h"

#include <algorithm>
#include <sstream>

#include "propertytable.h"
#include "states.h"
#include "system.h"

namespace gui
{
	namespace
	{
		/// True when some registered class has a property of this name: a
		/// rule with no type may meet any window.
		bool anyClassHas(const std::string& name)
		{
			bool found = false;
			props::registry::for_each_class([&](const props::class_info& c) {
				found = found || PropertyTable::instance().find(c, name) != InvalidProp;
			});
			return found;
		}

		std::vector<std::string> words(const std::string& text)
		{
			std::vector<std::string> out;
			std::istringstream in(text);
			std::string w;
			while (in >> w)
				out.push_back(w);
			return out;
		}

		/// <Transitions properties="A B" duration="0.15" easing="standard" delay="0"/>.
		/// False, with the reason in error, for a duration, delay or easing
		/// it cannot read.
		bool readTransition(xml::node node, TransitionSpec& out, std::string& error)
		{
			out.properties = words(node["properties"].value());
			const std::string duration = node["duration"].value();
			if (!duration.empty() && !StateTransition::parseDuration(duration.c_str(), out.duration))
			{
				error = "a transition time it cannot read: \"" + duration + "\"";
				return false;
			}
			const std::string delay = node["delay"].value();
			if (!delay.empty() && !StateTransition::parseDuration(delay.c_str(), out.delay))
			{
				error = "a transition delay it cannot read: \"" + delay + "\"";
				return false;
			}
			const std::string easing = node["easing"].value();
			if (!easing.empty() && !Easing::parse(easing, out.easing))
			{
				error = "an easing it cannot read: \"" + easing + "\"";
				return false;
			}
			return true;
		}
	}

	std::shared_ptr<StyleSheet> StyleSheet::load(System& system, const std::string& file)
	{
		const std::string text = system.filesystem()->load_text(file);
		if (text.empty())
		{
			system.logEvent(log::error, "The style sheet " + file + " is missing or empty.");
			return std::shared_ptr<StyleSheet>();
		}
		return parseText(system, text, file);
	}

	std::shared_ptr<StyleSheet> StyleSheet::parseText(System& system, const std::string& text, const std::string& source)
	{
		xml::document doc;
		if (!doc.load(text.c_str()))
		{
			system.logEvent(log::error, "The style sheet " + source + " is not XML it can read.");
			return std::shared_ptr<StyleSheet>();
		}
		return parse(system, doc.child("Styles"), source);
	}

	std::shared_ptr<StyleSheet> StyleSheet::parse(System& system, xml::node styles, const std::string& source)
	{
		if (styles.empty() || std::string(styles.name()) != "Styles")
		{
			system.logEvent(log::error, "The style sheet " + source + " has no <Styles> root.");
			return std::shared_ptr<StyleSheet>();
		}

		std::shared_ptr<StyleSheet> sheet = std::make_shared<StyleSheet>();
		sheet->m_source = source;
		PropertyTable& table = PropertyTable::instance();
		const auto warn = [&](const std::string& what, const std::string& message)
		{
			system.logEvent(log::warning, source + ": " + what + ": " + message);
		};

		for (xml::node node = styles.first_child(); !node.empty(); node = node.next_sibling())
		{
			if (node.type() != xml::node_element || std::string(node.name()) != "Style")
				continue;
			StyleRule rule;
			rule.text = node["select"].value();
			std::string error;
			if (!StyleSelector::parse(rule.text, rule.selector, error))
			{
				warn(rule.text, error + "; the rule is left out");
				continue;
			}
			props::class_info type;
			if (!rule.selector.type.empty())
			{
				type = props::registry::find(rule.selector.type);
				if (!type)
				{
					warn(rule.text, "no window type " + rule.selector.type + "; the rule is left out");
					continue;
				}
			}

			bool movesUnderPointer = false;
			for (xml::node child = node.first_child(); !child.empty(); child = child.next_sibling())
			{
				if (child.type() != xml::node_element)
					continue;
				const std::string tag = child.name();
				if (tag == "Transitions")
				{
					TransitionSpec spec;
					if (readTransition(child, spec, error))
						rule.transitions.push_back(spec);
					else
						warn(rule.text, error + "; the transition is left out");
					continue;
				}
				if (type && table.find(type, tag) == InvalidProp)
				{
					warn(rule.text, rule.selector.type + " has no property " + tag + "; the declaration is left out");
					continue;
				}
				if (!type && !anyClassHas(tag))
				{
					warn(rule.text, "no window type has a property " + tag + "; the declaration is left out");
					continue;
				}
				StyleDeclaration d;
				d.property = tag;
				d.text = child.child_value();
				// "$name" with space or line ends around it, as pretty-printed
				// XML has it, is the variable; a value is trimmed when read
				const std::size_t first = d.text.find_first_not_of(" \t\r\n");
				if (first != std::string::npos && d.text[first] == '$')
					d.text = d.text.substr(first, d.text.find_last_not_of(" \t\r\n") + 1 - first);
				if (d.text.size() > 1 && d.text[0] == '$')
					sheet->m_variables.insert(d.text.substr(1));
				if (tag == "Pos" || tag == "Size")
					movesUnderPointer = true;
				rule.declarations.push_back(d);
			}

			if (movesUnderPointer && (rule.selector.states & (State::Hovered | State::Pressed)))
				warn(rule.text, "a rule for :hovered or :pressed that sets Pos or Size can move the window from under the pointer"
					" and lose the state it set, flickering; Translate and Scale do not move the area");
			rule.order = (unsigned)sheet->m_rules.size();
			sheet->m_rules.push_back(rule);
		}
		sheet->index();
		return sheet;
	}

	void StyleSheet::index()
	{
		for (const StyleRule& r : m_rules)
		{
			const StyleSelector& s = r.selector;
			if (!s.part.empty())
				continue;	// parts are reached through their window, not matched as one
			if (!s.name.empty())
				m_byName[s.name].push_back(r.order);
			else if (!s.classes.empty())
				m_byClass[s.classes[0]].push_back(r.order);
			else if (!s.type.empty())
				m_byType[s.type].push_back(r.order);
			else
				m_any.push_back(r.order);
		}
	}

	void StyleSheet::candidates(const std::vector<std::string>& typeChain, const std::vector<std::string>& classes,
		const std::string& name, std::vector<const StyleRule*>& out) const
	{
		const std::size_t first = out.size();
		const auto take = [&](const std::vector<unsigned>& orders)
		{
			for (unsigned i : orders)
			{
				const StyleRule& r = m_rules[i];
				if (r.selector.matches(typeChain, classes, name))
					out.push_back(&r);
			}
		};
		const auto bucket = [&](const Bucket& b, const std::string& key)
		{
			const Bucket::const_iterator it = b.find(key);
			if (it != b.end())
				take(it->second);
		};

		if (!name.empty())
			bucket(m_byName, name);
		for (const std::string& c : classes)
			bucket(m_byClass, c);
		for (const std::string& t : typeChain)
			bucket(m_byType, t);
		take(m_any);
		// each rule sits in one bucket, and classes and the chain hold no
		// repeats, so no rule came twice: only the order is left
		std::sort(out.begin() + (std::ptrdiff_t)first, out.end(),
			[](const StyleRule* a, const StyleRule* b) { return a->order < b->order; });
	}
}
