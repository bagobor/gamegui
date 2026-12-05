#include "stdafx.h"
#include "styleengine.h"

#include <algorithm>
#include <sstream>

#include "properties.h"
#include "system.h"
#include "window.h"

namespace gui
{
	/// One declaration as it applies to a window type: the property and
	/// the value read, with the state its rule needs.
	struct StyleDecl
	{
		PropId id = InvalidProp;
		StyleValue value;
		unsigned short states = 0;
	};

	/// The winners for one state mask, sorted by property id, and the
	/// transitions in force.
	struct Resolved
	{
		std::vector<std::pair<PropId, StyleValue> > values;
		std::vector<TransitionSpec> transitions;
	};

	/// The rules a window type with these classes (and name, when a rule
	/// names it) can match, in cascade order. Shared by every such window.
	struct MatchedRules
	{
		std::vector<StyleDecl> decls;	// rising cascade key: the last that applies wins
		struct Transitions
		{
			unsigned short states;
			std::vector<TransitionSpec> specs;
		};
		std::vector<Transitions> transitions;	// in cascade order
		unsigned short mentioned = 0;			// every state bit a rule needs
		std::unordered_map<unsigned short, std::unique_ptr<Resolved> > resolved;	// by mask & mentioned
	};

	/// What the engine keeps of a property it wrote.
	struct HeldProp
	{
		PropId id = InvalidProp;
		StyleValue base;		// the value before the engine first wrote
		StyleValue written;		// the value the engine wrote last
	};

	struct StyleData
	{
		std::vector<std::string> classes;		// sorted, no repeats
		std::shared_ptr<MatchedRules> matched;
		// the block applied, and what keeps it alive after a new match
		std::shared_ptr<MatchedRules> shownOwner;
		const Resolved* shown = nullptr;
		std::vector<HeldProp> held;				// sorted by id
	};

	namespace
	{
		const std::vector<std::string>& noClasses()
		{
			static const std::vector<std::string> none;
			return none;
		}

		/// The cascade key past the state: layer, sheet, selector weight,
		/// rule, declaration.
		struct Key
		{
			unsigned short states;
			unsigned layer, sheet, weight, rule, decl;

			bool operator<(const Key& o) const
			{
				if (states != o.states) return states < o.states;
				if (layer != o.layer) return layer < o.layer;
				if (sheet != o.sheet) return sheet < o.sheet;
				if (weight != o.weight) return weight < o.weight;
				if (rule != o.rule) return rule < o.rule;
				return decl < o.decl;
			}
		};

		bool sameValue(const Resolved* block, std::size_t i, const StyleValue& v)
		{
			return block && i < block->values.size() && block->values[i].second == v;
		}
	}

	StyleEngine::StyleEngine(System& system) : m_system(system)
	{
		m_layers.push_back(Layer{ "template", {} });
		m_layers.push_back(Layer{ "scheme", {} });
		m_layers.push_back(Layer{ "app", {} });
	}

	StyleEngine::~StyleEngine()
	{
	}

	void StyleEngine::addLayer(const std::string& name, const std::string& after)
	{
		for (const Layer& l : m_layers)
			if (l.name == name)
				return;
		std::vector<Layer>::iterator at = m_layers.end();
		for (std::vector<Layer>::iterator it = m_layers.begin(); it != m_layers.end(); ++it)
			if (it->name == after)
				at = it + 1;
		m_layers.insert(at, Layer{ name, {} });
	}

	void StyleEngine::addSheet(const std::shared_ptr<StyleSheet>& sheet, const std::string& layer)
	{
		if (!sheet) return;
		Layer* target = nullptr;
		for (Layer& l : m_layers)
			if (l.name == layer)
				target = &l;
		if (!target)
		{
			m_system.logEvent(log::warning, "No style layer " + layer + ": the sheet " + sheet->source() + " joins the app layer.");
			for (Layer& l : m_layers)
				if (l.name == "app")
					target = &l;
		}
		target->sheets.push_back(sheet);
		changed();
	}

	void StyleEngine::removeSheet(const std::shared_ptr<StyleSheet>& sheet)
	{
		bool found = false;
		for (Layer& l : m_layers)
		{
			std::vector<std::shared_ptr<StyleSheet> >::iterator it = std::find(l.sheets.begin(), l.sheets.end(), sheet);
			if (it != l.sheets.end())
			{
				l.sheets.erase(it);
				found = true;
			}
		}
		if (found)
			changed();
	}

	void StyleEngine::changed()
	{
		++m_generation;
		m_matches.clear();
		// the tooltip, the menu and the drag container are the root's children
		queueTree(m_system.getRootWindow());
	}

	void StyleEngine::windowReady(WindowBase& wnd)
	{
		if (m_generation == 0 && !wnd.m_style)
			return;
		queueTree(wnd);
	}

	void StyleEngine::windowDestroyed(WindowBase& wnd)
	{
		std::unordered_map<WindowBase*, std::size_t>::iterator q = m_queued.find(&wnd);
		if (q != m_queued.end())
		{
			m_queue[q->second].wnd = nullptr;
			m_queued.erase(q);
		}
		delete wnd.m_style;
		wnd.m_style = nullptr;
	}

	void StyleEngine::classesChanged(WindowBase& wnd)
	{
		queue(wnd, true);
	}

	void StyleEngine::stateChanged(WindowBase& wnd)
	{
		if (wnd.m_style)
			queue(wnd, false);
	}

	void StyleEngine::queue(WindowBase& wnd, bool rematch)
	{
		std::unordered_map<WindowBase*, std::size_t>::iterator q = m_queued.find(&wnd);
		if (q != m_queued.end())
		{
			m_queue[q->second].rematch = m_queue[q->second].rematch || rematch;
			return;
		}
		m_queued[&wnd] = m_queue.size();
		m_queue.push_back(Queued{ &wnd, rematch });
	}

	void StyleEngine::queueTree(WindowBase& wnd)
	{
		std::vector<WindowBase*> stack{ &wnd };
		while (!stack.empty())
		{
			WindowBase* w = stack.back();
			stack.pop_back();
			queue(*w, true);
			for (const window_ptr& c : w->getChildren())
				stack.push_back(c.get());
		}
	}

	void StyleEngine::flush()
	{
		if (m_flushing) return;
		m_flushing = true;
		const int maxPasses = 8;
		for (int pass = 0; pass < maxPasses && !m_queue.empty(); ++pass)
		{
			std::vector<Queued> work;
			work.swap(m_queue);
			m_queued.clear();
			for (const Queued& q : work)
			{
				if (!q.wnd) continue;	// destroyed since it was queued
				WindowBase& wnd = *q.wnd;
				// a setter's handler may take the window out of the tree:
				// it stays alive until this window is done
				std::shared_ptr<TreeNode<WindowBase> > keep = wnd.weak_from_this().lock();
				if (q.rematch)
				{
					std::shared_ptr<MatchedRules> m = match(wnd, wnd.m_style ? wnd.m_style->classes : noClasses());
					if (!m && !wnd.m_style)
						continue;
					data(wnd).matched = m;
				}
				if (wnd.m_style)
				{
					resolveAndApply(wnd);
					release(wnd);
				}
			}
		}
		m_flushing = false;
	}

	StyleData& StyleEngine::data(WindowBase& wnd)
	{
		if (!wnd.m_style)
			wnd.m_style = new StyleData();
		return *wnd.m_style;
	}

	void StyleEngine::release(WindowBase& wnd)
	{
		StyleData* d = wnd.m_style;
		if (d && d->classes.empty() && !d->matched && !d->shown)
		{
			delete d;
			wnd.m_style = nullptr;
		}
	}

	const std::vector<std::string>& StyleEngine::typeChain(WindowBase& wnd)
	{
		const props::class_info own = windowProperties(wnd).type();
		std::vector<std::string>& chain = m_chains[own.record()];
		if (chain.empty())
		{
			std::vector<props::class_info> stack{ own };
			while (!stack.empty())
			{
				const props::class_info c = stack.back();
				stack.pop_back();
				if (!c) continue;
				if (!c.name().empty() && std::find(chain.begin(), chain.end(), c.name()) == chain.end())
					chain.push_back(c.name());
				std::vector<props::class_info> bases;
				c.for_each_base([&](const props::class_info& b) { bases.push_back(b); });
				// the first base is walked first
				stack.insert(stack.end(), bases.rbegin(), bases.rend());
			}
		}
		return chain;
	}

	std::shared_ptr<MatchedRules> StyleEngine::match(WindowBase& wnd, const std::vector<std::string>& classes)
	{
		const std::vector<std::string>& chain = typeChain(wnd);
		const std::string& name = wnd.getName();

		struct Found
		{
			const StyleRule* rule;
			const StyleSheet* sheet;
			unsigned layer, sheetIndex;
		};
		std::vector<Found> found;
		std::vector<const StyleRule*> rules;
		bool namesMatter = false;
		unsigned sheetIndex = 0;
		for (unsigned l = 0; l < m_layers.size(); ++l)
		{
			for (const std::shared_ptr<StyleSheet>& sheet : m_layers[l].sheets)
			{
				rules.clear();
				sheet->candidates(chain, classes, name, rules);
				for (const StyleRule* r : rules)
				{
					found.push_back(Found{ r, sheet.get(), l, sheetIndex });
					namesMatter = namesMatter || !r->selector.name.empty();
				}
				++sheetIndex;
			}
		}
		if (found.empty())
			return std::shared_ptr<MatchedRules>();

		std::string key = chain.empty() ? std::string() : chain[0];
		key += '\x1f';
		for (const std::string& c : classes)
			key += c + ' ';
		if (namesMatter)
			key += '\x1f' + name;
		std::weak_ptr<MatchedRules>& slot = m_matches[key];
		if (std::shared_ptr<MatchedRules> shared = slot.lock())
			return shared;

		std::shared_ptr<MatchedRules> m = std::make_shared<MatchedRules>();
		++m_matchCount;
		PropertyTable& table = PropertyTable::instance();
		const props::class_info type = windowProperties(wnd).type();
		std::vector<std::pair<Key, StyleDecl> > decls;
		std::vector<std::pair<Key, MatchedRules::Transitions> > transitions;
		for (const Found& f : found)
		{
			const Selector& sel = f.rule->selector;
			m->mentioned = (unsigned short)(m->mentioned | sel.states);
			Key k{ sel.states, f.layer, f.sheetIndex, sel.weight(), f.rule->order, 0 };
			if (!f.rule->transitions.empty())
				transitions.push_back(std::make_pair(k, MatchedRules::Transitions{ sel.states, f.rule->transitions }));
			for (unsigned i = 0; i < f.rule->declarations.size(); ++i)
			{
				const StyleDeclaration& d = f.rule->declarations[i];
				if (!d.text.empty() && d.text[0] == '$')
					continue;	// variables: task 3.6
				StyleDecl out;
				out.id = table.find(type, d.property);
				out.states = sel.states;
				if (out.id == InvalidProp)
					continue;	// a rule with no type: this window has no such property
				if (!table.parse(out.id, d.text, out.value))
				{
					// once per declaration, however many windows meet it
					std::ostringstream id;
					id << f.sheet->source() << '\x1f' << f.rule->order << '\x1f' << i;
					if (m_warned.insert(id.str()).second)
						m_system.logEvent(log::warning, f.sheet->source() + ": " + f.rule->text + ": " + d.property
							+ " cannot read \"" + d.text + "\"; the declaration is left out");
					continue;
				}
				k.decl = i;
				decls.push_back(std::make_pair(k, out));
			}
		}
		std::stable_sort(decls.begin(), decls.end(),
			[](const std::pair<Key, StyleDecl>& a, const std::pair<Key, StyleDecl>& b) { return a.first < b.first; });
		std::stable_sort(transitions.begin(), transitions.end(),
			[](const std::pair<Key, MatchedRules::Transitions>& a, const std::pair<Key, MatchedRules::Transitions>& b) { return a.first < b.first; });
		m->decls.reserve(decls.size());
		for (std::pair<Key, StyleDecl>& d : decls)
			m->decls.push_back(std::move(d.second));
		for (std::pair<Key, MatchedRules::Transitions>& t : transitions)
			m->transitions.push_back(std::move(t.second));
		slot = m;
		return m;
	}

	void StyleEngine::resolveAndApply(WindowBase& wnd)
	{
		StyleData& d = *wnd.m_style;
		const Resolved* next = nullptr;
		if (d.matched)
		{
			MatchedRules& m = *d.matched;
			const unsigned short mask = (unsigned short)(wnd.getStateMask() & m.mentioned);
			std::unique_ptr<Resolved>& slot = m.resolved[mask];
			if (!slot)
			{
				slot.reset(new Resolved());
				++m_resolveCount;
				std::unordered_map<PropId, const StyleValue*> winners;
				for (const StyleDecl& decl : m.decls)
					if ((decl.states & ~mask) == 0)
						winners[decl.id] = &decl.value;
				slot->values.reserve(winners.size());
				for (const std::pair<const PropId, const StyleValue*>& w : winners)
					slot->values.push_back(std::make_pair(w.first, *w.second));
				std::sort(slot->values.begin(), slot->values.end(),
					[](const std::pair<PropId, StyleValue>& a, const std::pair<PropId, StyleValue>& b) { return a.first < b.first; });
				for (const MatchedRules::Transitions& t : m.transitions)
					if ((t.states & ~mask) == 0)
						slot->transitions.insert(slot->transitions.end(), t.specs.begin(), t.specs.end());
			}
			next = slot.get();
		}
		if (next == d.shown)
			return;

		// the old and the new block side by side, both sorted by id
		const Resolved* old = d.shown;
		std::shared_ptr<MatchedRules> oldOwner = d.shownOwner;	// keeps `old` alive to the end
		d.shown = next;
		d.shownOwner = d.matched;
		PropertyTable& table = PropertyTable::instance();
		const std::size_t oldCount = old ? old->values.size() : 0, newCount = next ? next->values.size() : 0;
		std::size_t i = 0, j = 0;
		while (i < oldCount || j < newCount)
		{
			const PropId oldId = i < oldCount ? old->values[i].first : InvalidProp;
			const PropId newId = j < newCount ? next->values[j].first : InvalidProp;
			if (j < newCount && (i >= oldCount || newId <= oldId))
			{
				const StyleValue& v = next->values[j].second;
				const bool same = newId == oldId && sameValue(old, i, v);
				if (newId == oldId) ++i;
				++j;
				if (same) continue;
				// the first write keeps what the field held
				std::vector<HeldProp>::iterator h = std::lower_bound(d.held.begin(), d.held.end(), newId,
					[](const HeldProp& p, PropId id) { return p.id < id; });
				const BoundProp bound = table.bind(newId, wnd);
				if (h == d.held.end() || h->id != newId)
				{
					HeldProp p;
					p.id = newId;
					table.get(bound, p.base);
					h = d.held.insert(h, p);
				}
				h->written = v;
				table.set(bound, v);
			}
			else
			{
				// the property left the block: back to its earlier value
				++i;
				std::vector<HeldProp>::iterator h = std::lower_bound(d.held.begin(), d.held.end(), oldId,
					[](const HeldProp& p, PropId id) { return p.id < id; });
				if (h == d.held.end() || h->id != oldId)
					continue;
				const StyleValue base = h->base;
				d.held.erase(h);
				table.set(table.bind(oldId, wnd), base);
			}
			if (wnd.m_style != &d)
				return;	// a setter's handler destroyed the window's data
		}
	}

	bool StyleEngine::hasClass(const WindowBase& wnd, const std::string& name)
	{
		const std::vector<std::string>& c = classes(wnd);
		return std::binary_search(c.begin(), c.end(), name);
	}

	std::string StyleEngine::getClasses(const WindowBase& wnd)
	{
		std::string out;
		for (const std::string& c : classes(wnd))
		{
			if (!out.empty()) out += ' ';
			out += c;
		}
		return out;
	}

	const std::vector<std::string>& StyleEngine::classes(const WindowBase& wnd)
	{
		return wnd.m_style ? wnd.m_style->classes : noClasses();
	}

	void StyleEngine::setClasses(WindowBase& wnd, std::vector<std::string> list)
	{
		std::sort(list.begin(), list.end());
		list.erase(std::unique(list.begin(), list.end()), list.end());
		list.erase(std::remove(list.begin(), list.end(), std::string()), list.end());
		if (list == classes(wnd))
			return;
		data(wnd).classes.swap(list);
		classesChanged(wnd);
	}
}
