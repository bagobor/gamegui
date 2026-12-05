#pragma once

// The style engine: it matches windows against the loaded sheets, resolves
// the rules in force for a window's state into a block of values, and
// applies a changed block through the windows' own setters. Changes queue
// and resolve once at the next flush (System::updateStyles, the start of
// every layout update). See docs/styles.md.

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "propertytable.h"
#include "stylesheet.h"
#include "stylevalue.h"

namespace gui
{
	class System;
	class WindowBase;
	struct StyleData;
	struct HeldProp;
	struct Resolved;
	struct MatchedRules;

	class StyleEngine
	{
	public:
		explicit StyleEngine(System& system);
		~StyleEngine();
		StyleEngine(const StyleEngine&) = delete;
		StyleEngine& operator=(const StyleEngine&) = delete;

		/// Layers in rising order. "template", "scheme" and "app" exist from
		/// the start, in that order. A new layer goes right after `after`;
		/// an unknown `after` puts it last. A name already there is left.
		void addLayer(const std::string& name, const std::string& after);
		/// The sheet joins the layer (an unknown layer: "app") after the
		/// sheets already there, and every window in the tree is matched
		/// again at the next flush.
		void addSheet(const std::shared_ptr<StyleSheet>& sheet, const std::string& layer = "app");
		void removeSheet(const std::shared_ptr<StyleSheet>& sheet);

		/// A variable a declaration names as "$name". A change matches the
		/// styled windows again when a loaded sheet uses the name, and does
		/// nothing else otherwise. The scheme's <Colors> and <Vars> set them.
		void setVar(const std::string& name, const std::string& text);
		bool getVar(const std::string& name, std::string& text) const;

		/// The window has its name and classes, or will have them by the
		/// next flush: match it then. Nothing happens while no sheet was
		/// ever added and the window has no style data.
		void windowReady(WindowBase& wnd);
		void windowDestroyed(WindowBase& wnd);
		void classesChanged(WindowBase& wnd);
		/// Queues the window: its state bits changed.
		void stateChanged(WindowBase& wnd);
		/// Resolves each queued window once. A window queued again while
		/// the flush runs (a setter's handler) is resolved by the same call,
		/// up to 8 passes.
		void flush();

		std::size_t pending() const { return m_queued.size(); }
		std::size_t matchCount() const { return m_matchCount; }		///< MatchedRules built since the start
		std::size_t resolveCount() const { return m_resolveCount; }	///< Resolved blocks built since the start
		std::size_t generation() const { return m_generation; }		///< rises when sheets or variables change
		std::size_t markOwnCount() const { return m_markOwnCount; }	///< markOwn() calls since the start

		/// The window's own XML node set this property: stateless sheet rules
		/// leave it alone. The loader calls it after init() has run.
		void markOwn(WindowBase& wnd, const std::string& property);
		/// A local declaration; states 0 for none. A stateless one is the
		/// window's own value, as a setter call is: the later of the two
		/// stands. False, with a warning, for a property the window lacks
		/// or text it cannot read.
		bool setLocalStyle(WindowBase& wnd, unsigned short states, const std::string& property, const std::string& text);
		/// Drops the window's local declarations that have a state. Own
		/// values stay.
		void clearLocalStyles(WindowBase& wnd);

		/// From the animator: an explicit track on a styled window's property
		/// has gone. keep: it held its value, which is now the window's own;
		/// otherwise the styles apply again.
		void trackEnded(WindowBase& wnd, PropId prop, bool keep);
		/// From the animator: a style track wrote this value.
		void styleWrote(WindowBase& wnd, PropId prop, const StyleValue& value);

		// for WindowBase: its classes live in its style data
		static bool hasClass(const WindowBase& wnd, const std::string& name);
		static std::string getClasses(const WindowBase& wnd);
		/// Sorted, without repeats; creates the window's style data when
		/// the list is not empty.
		void setClasses(WindowBase& wnd, std::vector<std::string> classes);
		static const std::vector<std::string>& classes(const WindowBase& wnd);

	private:
		struct Layer
		{
			std::string name;
			std::vector<std::shared_ptr<StyleSheet> > sheets;
		};

		StyleData& data(WindowBase& wnd);
		void queue(WindowBase& wnd, bool rematch);
		void queueTree(WindowBase& wnd);
		/// The window's class chain by registered name, its own first.
		const std::vector<std::string>& typeChain(WindowBase& wnd);
		std::shared_ptr<MatchedRules> match(WindowBase& wnd, const std::vector<std::string>& classes);
		void resolveAndApply(WindowBase& wnd);
		/// The held entry of a property, made with the field's value as
		/// base and as last written when it is new.
		HeldProp& hold(StyleData& d, WindowBase& wnd, PropId id);
		/// Drops the window's style data when it holds nothing.
		void release(WindowBase& wnd);
		/// The transition in force in the block for this property.
		static const TransitionSpec* covering(const Resolved* block, const std::string& property);
		void changed();

		System& m_system;
		std::vector<Layer> m_layers;
		std::unordered_map<std::string, std::weak_ptr<MatchedRules> > m_matches;
		std::unordered_map<const void*, std::vector<std::string> > m_chains;	// by props class record
		std::unordered_set<std::string> m_warned;	// declarations whose value a property could not read
		std::unordered_map<std::string, std::string> m_vars;
		std::unordered_set<WindowBase*> m_styled;	// windows with style data
		// windows to resolve in the order they came, and whether each needs
		// a new match; a destroyed window's entry is left null
		struct Queued
		{
			WindowBase* wnd;
			bool rematch;
		};
		std::vector<Queued> m_queue;
		std::unordered_map<WindowBase*, std::size_t> m_queued;	// index in m_queue
		bool m_flushing = false;
		std::size_t m_matchCount = 0;
		std::size_t m_resolveCount = 0;
		std::size_t m_generation = 0;
		std::size_t m_markOwnCount = 0;
	};
}
