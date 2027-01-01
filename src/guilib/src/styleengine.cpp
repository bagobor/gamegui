#include "stdafx.h"
#include "styleengine.h"

#include <algorithm>
#include <sstream>

#include "animator.h"
#include "properties.h"
#include "states.h"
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
	struct ResolvedValue
	{
		PropId id;
		StyleValue value;
		bool stateful;	// the winner needs a state: it applies over an own value
	};

	struct Resolved
	{
		std::vector<ResolvedValue> values;	// sorted by id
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
		// by mask & mentioned; a few masks, looked up for every window
		std::vector<std::pair<unsigned short, std::unique_ptr<Resolved> > > resolved;

		std::unique_ptr<Resolved>& block(unsigned short mask)
		{
			for (std::pair<unsigned short, std::unique_ptr<Resolved> >& r : resolved)
				if (r.first == mask)
					return r.second;
			resolved.emplace_back(mask, std::unique_ptr<Resolved>());
			return resolved.back().second;
		}
	};

	/// What the engine keeps of a property it wrote or the window owns.
	struct HeldProp
	{
		PropId id = InvalidProp;
		StyleValue base;		// the value before the engine first wrote
		StyleValue written;		// what the field read after the engine's last write
		bool own = false;		// the window set it: stateless rules leave it
		StyleValue ownValue;
		// marked own at load and not read yet: the field holds the own value,
		// which is also base and last written (see settle)
		bool unread = false;
	};

	/// A local declaration with a state.
	struct LocalDecl
	{
		PropId id;
		StyleValue value;
		unsigned short states;
	};

	struct StyleData
	{
		std::vector<std::string> classes;		// sorted, no repeats
		std::shared_ptr<MatchedRules> matched;
		// the block applied, and what keeps it alive after a new match
		std::shared_ptr<MatchedRules> shownOwner;
		const Resolved* shown = nullptr;
		std::vector<HeldProp> held;				// sorted by id
		// own values a layout set that no rule has reached yet: the field
		// still shows each, so it needs no entry until the engine reads it
		PropId pending[6];
		unsigned char pendingCount = 0;
		std::vector<LocalDecl> locals;			// in the order set
		bool reapply = false;					// an own value changed: walk every held property
		bool snap = false;						// the next apply starts no transition
		// the engine's list of windows with style data
		WindowBase* owner = nullptr;
		StyleData* prev = nullptr;
		std::unique_ptr<StyleData> next; // owned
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

		const ResolvedValue* findValue(const Resolved* block, PropId id)
		{
			if (!block) return nullptr;
			std::vector<ResolvedValue>::const_iterator it = std::lower_bound(block->values.begin(), block->values.end(), id,
				[](const ResolvedValue& v, PropId i) { return v.id < i; });
			return it != block->values.end() && it->id == id ? &*it : nullptr;
		}

		/// An unread entry takes the field's value now.
		void settle(HeldProp& h, const StyleValue& field)
		{
			if (!h.unread) return;
			h.base = field;
			h.written = field;
			h.ownValue = field;
			h.unread = false;
		}

		std::vector<HeldProp>::iterator findHeld(std::vector<HeldProp>& held, PropId id)
		{
			std::vector<HeldProp>::iterator it = std::lower_bound(held.begin(), held.end(), id,
				[](const HeldProp& p, PropId i) { return p.id < i; });
			return it != held.end() && it->id == id ? it : held.end();
		}

		bool isPending(const StyleData& d, PropId id)
		{
			return std::find(d.pending, d.pending + d.pendingCount, id) != d.pending + d.pendingCount;
		}

		/// The window's entry for id; a pending own value becomes an unread one.
		std::vector<HeldProp>::iterator findHeld(StyleData& d, PropId id)
		{
			PropId* const end = d.pending + d.pendingCount;
			PropId* const p = std::find(d.pending, end, id);
			if (p == end)
				return findHeld(d.held, id);
			std::copy(p + 1, end, p);
			--d.pendingCount;
			HeldProp fresh;
			fresh.id = id;
			fresh.own = true;
			fresh.unread = true;
			return d.held.insert(std::lower_bound(d.held.begin(), d.held.end(), id,
				[](const HeldProp& h, PropId i) { return h.id < i; }), fresh);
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
		// one entry at a time: a long list must not unwind through the stack
		while (m_first)
		{
			m_first->owner->m_style = nullptr;
			std::unique_ptr<StyleData> rest = std::move(m_first->next);
			m_first = std::move(rest);
		}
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
		layerFor(*sheet, layer).sheets.push_back(sheet);
		changed();
	}

	void StyleEngine::loadSheet(const std::shared_ptr<StyleSheet>& sheet, const std::string& layer)
	{
		if (!sheet) return;
		std::vector<std::shared_ptr<StyleSheet> >& sheets = layerFor(*sheet, layer).sheets;
		std::vector<std::shared_ptr<StyleSheet> >::iterator it = std::find_if(sheets.begin(), sheets.end(),
			[&](const std::shared_ptr<StyleSheet>& s) { return s->source() == sheet->source(); });
		if (it == sheets.end())
			sheets.push_back(sheet);
		else
		{
			// in the place of the first, so the order of the layer stays
			*it = sheet;
			sheets.erase(std::remove_if(it + 1, sheets.end(),
				[&](const std::shared_ptr<StyleSheet>& s) { return s->source() == sheet->source(); }), sheets.end());
		}
		changed();
	}

	StyleEngine::Layer& StyleEngine::layerFor(const StyleSheet& sheet, const std::string& layer)
	{
		Layer* target = nullptr;
		for (Layer& l : m_layers)
			if (l.name == layer)
				target = &l;
		if (!target)
		{
			m_system.logEvent(log::warning, "No style layer " + layer + ": the sheet " + sheet.source() + " joins the app layer.");
			for (Layer& l : m_layers)
				if (l.name == "app")
					target = &l;
		}
		return *target;
	}

	void StyleEngine::removeSheet(const std::shared_ptr<StyleSheet>& sheet)
	{
		bool found = false;
		for (Layer& l : m_layers)
		{
			// every copy: addSheet adds one each time
			std::vector<std::shared_ptr<StyleSheet> >::iterator it = std::remove(l.sheets.begin(), l.sheets.end(), sheet);
			if (it != l.sheets.end())
			{
				l.sheets.erase(it, l.sheets.end());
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
		// the scheme's sheets load before the root exists; the root's
		// children are matched as they join it
		if (WindowBase* root = m_system.findRootWindow())
			queueTree(*root);	// the tooltip, the menu and the drag container are its children
	}

	void StyleEngine::setVar(const std::string& name, const std::string& text)
	{
		std::unordered_map<std::string, std::string>::iterator it = m_vars.find(name);
		if (it != m_vars.end() && it->second == text)
			return;
		m_vars[name] = text;
		bool used = false;
		for (const Layer& l : m_layers)
			for (const std::shared_ptr<StyleSheet>& sheet : l.sheets)
				used = used || sheet->usesVariable(name);
		if (!used)
			return;
		++m_generation;
		m_matches.clear();
		// a window with no style data matched no rule: no variable reaches it
		for (StyleData* d = m_first.get(); d; d = d->next.get())
			queue(*d->owner, true);
	}

	bool StyleEngine::getVar(const std::string& name, std::string& text) const
	{
		std::unordered_map<std::string, std::string>::const_iterator it = m_vars.find(name);
		if (it == m_vars.end())
			return false;
		text = it->second;
		return true;
	}

	void StyleEngine::windowReady(WindowBase& wnd)
	{
		if (m_generation == 0 && !wnd.m_style)
			return;
		queueTree(wnd);
	}

	namespace
	{
		const std::uint32_t SlotTag = 0x80000000u;
	}

	StyleEngine::Queued* StyleEngine::slot(WindowBase& wnd)
	{
		if (!wnd.m_styleSlot)
			return nullptr;
		std::vector<Queued>& in = (wnd.m_styleSlot & SlotTag) == m_queueTag ? m_queue : m_work;
		return &in[(wnd.m_styleSlot & ~SlotTag) - 1];
	}

	bool StyleEngine::unqueue(WindowBase& wnd)
	{
		Queued* q = slot(wnd);
		if (!q)
			return false;
		if ((wnd.m_styleSlot & SlotTag) == m_queueTag)
			--m_pending;
		const bool rematch = q->rematch;
		q->wnd = nullptr;
		wnd.m_styleSlot = 0;
		return rematch;
	}

	void StyleEngine::windowDestroyed(WindowBase& wnd)
	{
		unqueue(wnd);
		drop(wnd);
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
		// a window the running pass has yet to reach is resolved by it
		if (Queued* q = slot(wnd))
		{
			q->rematch = q->rematch || rematch;
			return;
		}
		m_queue.push_back(Queued{ &wnd, rematch });
		wnd.m_styleSlot = (std::uint32_t)m_queue.size() | m_queueTag;
		++m_pending;
	}

	void StyleEngine::queueTree(WindowBase& wnd)
	{
		// the stack is kept for its capacity: nothing here calls out
		m_walk.assign(1, &wnd);
		while (!m_walk.empty())
		{
			WindowBase* w = m_walk.back();
			m_walk.pop_back();
			queue(*w, true);
			for (const window_ptr& c : w->getChildren())
				m_walk.push_back(c.get());
		}
	}

	void StyleEngine::flush()
	{
		if (m_flushing) return;
		m_flushing = true;
		const int maxPasses = 8;
		for (int pass = 0; pass < maxPasses && !m_queue.empty(); ++pass)
		{
			// the queued windows keep their slots: the tags tell them apart
			m_work.swap(m_queue);
			m_queue.clear();
			m_queueTag ^= SlotTag;
			m_pending = 0;
			for (std::size_t i = 0; i < m_work.size(); ++i)
			{
				const Queued q = m_work[i];
				if (!q.wnd) continue;	// destroyed, or reset, since it was queued
				WindowBase& wnd = *q.wnd;
				wnd.m_styleSlot = 0;	// queued again from here on: the next pass
				// a setter's handler may take the window out of the tree: the
				// apply keeps it alive from its first write until this window
				// is done
				std::shared_ptr<void> keep;
				if (q.rematch)
				{
					std::shared_ptr<MatchedRules> m = match(wnd, wnd.m_style ? wnd.m_style->classes : noClasses());
					if (!m && !wnd.m_style)
						continue;
					data(wnd).matched = m;
				}
				if (wnd.m_style)
				{
					resolveAndApply(wnd, keep, !wnd.m_style->snap);
					release(wnd);
				}
			}
			m_work.clear();
		}
		m_flushing = false;
	}

	StyleData& StyleEngine::data(WindowBase& wnd)
	{
		if (!wnd.m_style)
		{
			std::unique_ptr<StyleData> d = std::make_unique<StyleData>();
			d->owner = &wnd;
			if (m_first)
				m_first->prev = d.get();
			d->next = std::move(m_first);
			wnd.m_style = d.get();
			m_first = std::move(d);
		}
		return *wnd.m_style;
	}

	void StyleEngine::drop(WindowBase& wnd)
	{
		StyleData* d = wnd.m_style;
		if (!d) return;
		wnd.m_style = nullptr;
		// the entry after takes this one's place; that frees this one
		std::unique_ptr<StyleData>& place = d->prev ? d->prev->next : m_first;
		std::unique_ptr<StyleData> rest = std::move(d->next);
		if (rest)
			rest->prev = d->prev;
		place = std::move(rest);
	}

	void StyleEngine::release(WindowBase& wnd)
	{
		StyleData* d = wnd.m_style;
		if (d && d->classes.empty() && !d->matched && !d->shown && d->locals.empty() && d->pendingCount == 0
			&& std::none_of(d->held.begin(), d->held.end(), [](const HeldProp& h) { return h.own; }))
			drop(wnd);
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

	bool StyleEngine::gather(WindowBase& wnd, const std::vector<std::string>& classes, std::vector<Found>& found)
	{
		const std::vector<std::string>& chain = typeChain(wnd);
		const std::string& name = wnd.getName();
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
		return namesMatter;
	}

	const std::string* StyleEngine::declText(const StyleSheet& sheet, const StyleRule& rule, const StyleDeclaration& d)
	{
		if (d.text.size() < 2 || d.text[0] != '$')
			return &d.text;
		const std::unordered_map<std::string, std::string>::const_iterator v = m_vars.find(d.text.substr(1));
		if (v != m_vars.end())
			return &v->second;
		// once per sheet and name
		if (m_warned.insert(sheet.source() + '\x1f' + d.text).second)
			m_system.logEvent(log::warning, sheet.source() + ": " + rule.text + ": no variable " + d.text
				+ "; the declarations that use it are left out until it is set");
		return nullptr;
	}

	const StyleEngine::ClassOf& StyleEngine::classOf(WindowBase& wnd)
	{
		const std::type_info* type = &typeid(wnd);
		std::unordered_map<const std::type_info*, ClassOf>::const_iterator it = m_classes.find(type);
		if (it != m_classes.end())
			return it->second;
		// as windowProperties picks it
		const props::class_info own = props::registry::type_of(typeid(wnd));
		ClassOf c{ own ? own : props::registry::type_of<WindowBase>(), (bool)own };
		return m_classes.emplace(type, c).first->second;
	}

	const void* StyleEngine::typeKey(WindowBase& wnd)
	{
		return classOf(wnd).cls.record();
	}

	props::object_ref StyleEngine::objectOf(WindowBase& wnd)
	{
		const ClassOf& c = classOf(wnd);
		return c.exact ? c.cls.bind(dynamic_cast<void*>(&wnd)) : c.cls.bind(static_cast<void*>(&wnd));
	}

	std::shared_ptr<MatchedRules> StyleEngine::match(WindowBase& wnd, const std::vector<std::string>& classes)
	{
		// a window with local declarations has rules of its own: not shared
		const std::vector<LocalDecl>* locals = wnd.m_style && !wnd.m_style->locals.empty() ? &wnd.m_style->locals : nullptr;
		MatchSlot* slot = nullptr;
		if (!locals)
		{
			// the windows of one class with the same classes match the same
			// rules, unless a rule names one of them
			const std::string& name = wnd.getName();
			bool named = false;
			if (!name.empty())
				for (const Layer& l : m_layers)
					for (const std::shared_ptr<StyleSheet>& sheet : l.sheets)
						named = named || sheet->namesWindow(name);
			const void* type = typeKey(wnd);
			m_key.assign(reinterpret_cast<const char*>(&type), sizeof(type));
			for (const std::string& c : classes)
			{
				m_key += c;
				m_key += ' ';
			}
			if (named)
			{
				m_key += '\x1f';
				m_key += name;
			}
			std::unordered_map<std::string, MatchSlot>::iterator it = m_matches.find(m_key);
			if (it == m_matches.end())
			{
				// windows hold their own match: dropping the cache only costs a rematch
				if (m_matches.size() >= MatchCacheMax)
					m_matches.clear();
				it = m_matches.emplace(m_key, MatchSlot()).first;
			}
			slot = &it->second;	// a node: the reference outlives a rehash
			if (slot->none)
				return std::shared_ptr<MatchedRules>();
			if (slot->rules)
				return slot->rules;
		}

		std::vector<Found> found;
		gather(wnd, classes, found);
		if (found.empty() && !locals)
		{
			slot->none = true;
			return std::shared_ptr<MatchedRules>();
		}

		std::shared_ptr<MatchedRules> m = std::make_shared<MatchedRules>();
		++m_matchCount;
		PropertyTable& table = PropertyTable::instance();
		const props::class_info type = windowProperties(wnd).type();
		std::vector<std::pair<Key, StyleDecl> > decls;
		std::vector<std::pair<Key, MatchedRules::Transitions> > transitions;
		for (const Found& f : found)
		{
			const StyleSelector& sel = f.rule->selector;
			m->mentioned = (unsigned short)(m->mentioned | sel.states);
			Key k{ sel.states, f.layer, f.sheetIndex, sel.weight(), f.rule->order, 0 };
			if (!f.rule->transitions.empty())
				transitions.push_back(std::make_pair(k, MatchedRules::Transitions{ sel.states, f.rule->transitions }));
			for (unsigned i = 0; i < f.rule->declarations.size(); ++i)
			{
				const StyleDeclaration& d = f.rule->declarations[i];
				const std::string* text = declText(*f.sheet, *f.rule, d);
				if (!text)
					continue;
				StyleDecl out;
				out.id = table.find(type, d.property);
				out.states = sel.states;
				if (out.id == InvalidProp)
					continue;	// a rule with no type: this window has no such property
				if (!table.parse(out.id, *text, out.value))
				{
					// once per declaration, however many windows meet it
					std::ostringstream id;
					id << f.sheet->source() << '\x1f' << f.rule->order << '\x1f' << i;
					if (m_warned.insert(id.str()).second)
						m_system.logEvent(log::warning, f.sheet->source() + ": " + f.rule->text + ": " + d.property
							+ " cannot read \"" + *text + "\"; the declaration is left out");
					continue;
				}
				k.decl = i;
				decls.push_back(std::make_pair(k, out));
			}
		}
		if (locals)
		{
			// the top origin, above every layer
			const unsigned layer = (unsigned)m_layers.size();
			for (unsigned i = 0; i < locals->size(); ++i)
			{
				const LocalDecl& l = (*locals)[i];
				m->mentioned = (unsigned short)(m->mentioned | l.states);
				StyleDecl out;
				out.id = l.id;
				out.value = l.value;
				out.states = l.states;
				decls.push_back(std::make_pair(Key{ l.states, layer, 0, 0, i, 0 }, out));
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
		if (slot)
			slot->rules = m;
		return m;
	}

	void StyleEngine::resolveAndApply(WindowBase& wnd, std::shared_ptr<void>& keep, bool animate)
	{
		StyleData& d = *wnd.m_style;
		const Resolved* next = nullptr;
		if (d.matched)
		{
			MatchedRules& m = *d.matched;
			const unsigned short mask = (unsigned short)(wnd.styleStateMask() & m.mentioned);
			std::unique_ptr<Resolved>& slot = m.block(mask);
			if (!slot)
			{
				slot.reset(new Resolved());
				++m_resolveCount;
				std::unordered_map<PropId, const StyleDecl*> winners;
				for (const StyleDecl& decl : m.decls)
					if ((decl.states & ~mask) == 0)
						winners[decl.id] = &decl;
				slot->values.reserve(winners.size());
				for (const std::pair<const PropId, const StyleDecl*>& w : winners)
					slot->values.push_back(ResolvedValue{ w.first, w.second->value, w.second->states != 0 });
				std::sort(slot->values.begin(), slot->values.end(),
					[](const ResolvedValue& a, const ResolvedValue& b) { return a.id < b.id; });
				for (const MatchedRules::Transitions& t : m.transitions)
					if ((t.states & ~mask) == 0)
						slot->transitions.insert(slot->transitions.end(), t.specs.begin(), t.specs.end());
			}
			next = slot.get();
		}
		const bool all = d.reapply;
		d.reapply = false;
		d.snap = false;
		if (next == d.shown && !all)
			return;

		const Resolved* old = d.shown;
		// both blocks stay alive to the end: a setter's handler may reset the
		// window and replace the block shown
		std::shared_ptr<MatchedRules> oldOwner = d.shownOwner;
		std::shared_ptr<MatchedRules> nextOwner = d.matched;
		d.shown = next;
		d.shownOwner = d.matched;

		// every property either block holds, and with `all` every one the
		// engine holds; the list is kept for the next apply at this depth
		struct Depth
		{
			std::size_t& depth;
			explicit Depth(std::size_t& d) : depth(d) { ++depth; }
			~Depth() { --depth; }
		} depth(m_applyDepth);
		if (m_idLists.size() < m_applyDepth)
			m_idLists.emplace_back();
		std::vector<PropId>& ids = m_idLists[m_applyDepth - 1];	// a deque: a deeper apply leaves it in place
		ids.clear();
		if (old) for (const ResolvedValue& v : old->values) ids.push_back(v.id);
		if (next) for (const ResolvedValue& v : next->values) ids.push_back(v.id);
		// a pending own value is on screen and no block has it: nothing to give
		// back. A held entry that is not own and in no block is a property on
		// its way back to its base value.
		if (all) for (const HeldProp& h : d.held) ids.push_back(h.id);
		std::sort(ids.begin(), ids.end());
		ids.erase(std::unique(ids.begin(), ids.end()), ids.end());

		PropertyTable& table = PropertyTable::instance();
		Animator& animator = m_system.animator();
		const bool tracks = wnd.hasTracks();
		// a change on a window seen in the last frame may animate
		const bool onScreen = animate && wnd.m_lastDrawn != 0 && wnd.m_lastDrawn + 1 >= m_system.getDrawCount();
		props::object_ref whole;	// bound once, when a property first needs it
		for (PropId id : ids)
		{
			const ResolvedValue* o = findValue(old, id);
			const ResolvedValue* n = findValue(next, id);
			if (!all && o && n && o->stateful == n->stateful && o->value == n->value)
				continue;
			AnimHandle running;
			if (tracks)
			{
				running = animator.find(wnd, id);
				// an explicit track owns the property until it goes
				if (running && !animator.isStyleTrack(running))
					continue;
			}
			std::vector<HeldProp>::iterator h = findHeld(d, id);
			if (!n && h == d.held.end())
				continue;	// never written, nothing to give back
			if (!whole)
				whole = objectOf(wnd);
			const BoundProp bound = table.bind(id, whole);
			StyleValue field;
			const bool read = table.get(bound, field);
			if (h == d.held.end())
				h = d.held.insert(std::lower_bound(d.held.begin(), d.held.end(), id,
					[](const HeldProp& p, PropId i) { return p.id < i; }), HeldProp{ id, field, field, false, StyleValue() });
			else if (h->unread)
				settle(*h, field);
			else if (read && field != h->written)
			{
				// a direct write since the engine's last: the window's own
				h->own = true;
				h->ownValue = field;
			}

			// a copy: the setter's handlers may change the held list
			const StyleValue target = n && (n->stateful || !h->own) ? n->value : h->own ? h->ownValue : h->base;
			const TransitionSpec* spec = onScreen && read && field != target ? covering(next, table.entry(id).name) : nullptr;
			if (!keep)
				keep = wnd.weak_from_this().lock();	// the writes may run handlers that destroy it
			const bool animated = spec && animator.transition(wnd, id, target, *spec);
			if (!animated)
			{
				if (running)
					animator.cancel(running);	// a style track: no handler runs
				if (!read || field != target)
					table.set(bound, target);
			}
			if (wnd.m_style != &d || d.shown != next)
				return;	// a setter's handler destroyed the window's data, or applied another block
			h = findHeld(d, id);
			if (h == d.held.end() || animated)
				continue;	// a style track reports its own writes
			StyleValue back;
			h->written = table.get(bound, back) ? back : target;
			if (!n && !h->own)
				d.held.erase(h);
		}
	}

	const TransitionSpec* StyleEngine::covering(const Resolved* block, const std::string& property)
	{
		if (!block) return nullptr;
		// the highest ranked rule comes last
		for (std::vector<TransitionSpec>::const_reverse_iterator it = block->transitions.rbegin(); it != block->transitions.rend(); ++it)
			if (it->properties.empty() || std::find(it->properties.begin(), it->properties.end(), property) != it->properties.end())
				return &*it;
		return nullptr;
	}

	void StyleEngine::trackEnded(WindowBase& wnd, PropId prop, bool keep)
	{
		if (!wnd.m_style) return;
		StyleData& d = *wnd.m_style;
		if (keep && !m_resetting)
		{
			HeldProp& h = hold(d, wnd, prop);
			StyleValue field;
			if (PropertyTable::instance().get(PropertyTable::instance().bind(prop, wnd), field))
			{
				settle(h, field);
				h.own = true;
				h.ownValue = field;
				h.written = field;
			}
			return;
		}
		// back to the styles: the next flush walks every property again
		std::vector<HeldProp>::iterator h = findHeld(d, prop);
		if (h != d.held.end())
		{
			StyleValue field;
			if (PropertyTable::instance().get(PropertyTable::instance().bind(prop, wnd), field))
			{
				settle(*h, field);	// a restore gives the value the track started from
				h->written = field;	// the restored value is no direct write
			}
		}
		d.reapply = true;
		queue(wnd, false);
	}

	void StyleEngine::styleWrote(WindowBase& wnd, PropId prop, const StyleValue& value)
	{
		if (!wnd.m_style) return;
		std::vector<HeldProp>::iterator h = findHeld(*wnd.m_style, prop);
		if (h != wnd.m_style->held.end())
		{
			settle(*h, value);
			h->written = value;
		}
	}

	void StyleEngine::styleTrackDropped(WindowBase& wnd, PropId)
	{
		// a reset applies the styles itself
		if (!wnd.m_style || m_resetting) return;
		wnd.m_style->reapply = true;
		wnd.m_style->snap = true;
		queue(wnd, false);
	}

	void StyleEngine::trackStarting(WindowBase& wnd, PropId prop, const StyleValue& now)
	{
		if (!wnd.m_style) return;
		StyleData& d = *wnd.m_style;
		if (!isPending(d, prop) && findHeld(d.held, prop) == d.held.end())
			return;
		settle(*findHeld(d, prop), now);
	}

	HeldProp& StyleEngine::hold(StyleData& d, WindowBase& wnd, PropId id)
	{
		std::vector<HeldProp>::iterator h = findHeld(d, id);
		if (h != d.held.end())
			return *h;
		StyleValue field;
		PropertyTable::instance().get(PropertyTable::instance().bind(id, wnd), field);
		return *d.held.insert(std::lower_bound(d.held.begin(), d.held.end(), id,
			[](const HeldProp& p, PropId i) { return p.id < i; }), HeldProp{ id, field, field, false, StyleValue() });
	}

	void StyleEngine::markOwn(WindowBase& wnd, const std::string& property)
	{
		const PropId id = PropertyTable::instance().find(wnd, property);
		if (id != InvalidProp)
			markOwn(wnd, &id, 1);
		else
			++m_markOwnCount;
	}

	void StyleEngine::markOwn(WindowBase& wnd, const char* const* names, std::size_t count)
	{
		PropertyTable& table = PropertyTable::instance();
		const props::class_info type = classOf(wnd).cls;
		PropId ids[16];
		std::size_t found = 0;
		// sixteen names at a time: the rest go to the call below
		for (std::size_t i = 0; i < count && i < 16; ++i)
		{
			const PropId id = table.find(type, names[i]);
			if (id != InvalidProp)
				ids[found++] = id;
		}
		if (found)
			markOwn(wnd, ids, found);
		if (count > 16)
			markOwn(wnd, names + 16, count - 16);
	}

	void StyleEngine::markOwn(WindowBase& wnd, const PropId* ids, std::size_t count)
	{
		m_markOwnCount += count;
		if (count == 0) return;
		PropertyTable& table = PropertyTable::instance();
		StyleData& d = data(wnd);
		for (std::size_t i = 0; i < count; ++i)
		{
			std::vector<HeldProp>::iterator h = std::lower_bound(d.held.begin(), d.held.end(), ids[i],
				[](const HeldProp& p, PropId id) { return p.id < id; });
			if (h == d.held.end() || h->id != ids[i])
			{
				if (isPending(d, ids[i]))
					continue;
				if (d.pendingCount < sizeof(d.pending) / sizeof(d.pending[0]))
				{
					d.pending[d.pendingCount++] = ids[i];
					continue;
				}
				// the value is read when the engine first needs it
				HeldProp fresh;
				fresh.id = ids[i];
				fresh.own = true;
				fresh.unread = true;
				d.held.insert(h, fresh);
				continue;
			}
			StyleValue field;
			if (!table.get(table.bind(ids[i], objectOf(wnd)), field))
				continue;
			h->own = true;
			h->ownValue = field;
			h->written = field;
			h->unread = false;
		}
	}

	bool StyleEngine::setLocalStyle(WindowBase& wnd, unsigned short states, const std::string& property, const std::string& text)
	{
		PropertyTable& table = PropertyTable::instance();
		const PropId id = table.find(wnd, property);
		StyleValue v;
		if (id == InvalidProp || !table.parse(id, text, v))
		{
			m_system.logEvent(log::warning, "The window " + wnd.getName() + " has a <Style> it cannot use: "
				+ (id == InvalidProp ? std::string(wnd.getType()) + " has no property " + property : property + " cannot read \"" + text + "\""));
			return false;
		}
		return setLocalStyle(wnd, states, id, v);
	}

	bool StyleEngine::setLocalStyle(WindowBase& wnd, unsigned short states, PropId id, const StyleValue& v)
	{
		PropertyTable& table = PropertyTable::instance();
		if (!table.bind(id, wnd).object)
			return false;
		StyleData& d = data(wnd);
		if (states == 0)
		{
			// the window's own value, as a setter call would make it; a
			// direct write before this one is overruled
			HeldProp& h = hold(d, wnd, id);
			StyleValue field;
			if (table.get(table.bind(id, wnd), field))
			{
				settle(h, field);
				h.written = field;
			}
			h.own = true;
			h.ownValue = v;
			d.reapply = true;
			queue(wnd, false);
			return true;
		}
		for (LocalDecl& l : d.locals)
			if (l.id == id && l.states == states)
			{
				l.value = v;
				queue(wnd, true);
				return true;
			}
		d.locals.push_back(LocalDecl{ id, v, states });
		queue(wnd, true);
		return true;
	}

	void StyleEngine::clearLocalStyles(WindowBase& wnd)
	{
		if (!wnd.m_style || wnd.m_style->locals.empty()) return;
		wnd.m_style->locals.clear();
		queue(wnd, true);
	}

	void StyleEngine::resetStyles(WindowBase& wnd)
	{
		// a track's handler may take the window out of the tree
		std::shared_ptr<void> keep = wnd.weak_from_this().lock();
		if (wnd.hasTracks())
		{
			m_resetting = true;
			m_system.animator().cancelAll(wnd);
			m_resetting = false;
		}
		// what the queue owes the window is done here
		if (unqueue(wnd))
		{
			std::shared_ptr<MatchedRules> m = match(wnd, classes(wnd));
			if (m || wnd.m_style)
				data(wnd).matched = m;
		}
		if (!wnd.m_style)
			return;
		wnd.m_style->reapply = true;
		resolveAndApply(wnd, keep, false);
		release(wnd);
	}

	void StyleEngine::resetAll()
	{
		// a reset's handlers may destroy windows: each is held weakly
		std::vector<std::weak_ptr<TreeNode<WindowBase> > > all;
		for (StyleData* d = m_first.get(); d; d = d->next.get())
			all.push_back(d->owner->weak_from_this());
		for (const std::weak_ptr<TreeNode<WindowBase> >& w : all)
			if (std::shared_ptr<TreeNode<WindowBase> > alive = w.lock())
				resetStyles(static_cast<WindowBase&>(*alive));
	}

	namespace
	{
		std::string slashes(std::string path)
		{
			std::replace(path.begin(), path.end(), '\\', '/');
			return path;
		}

		/// file names the sheet's source, or ends with it after a '/'.
		bool sameFile(const std::string& file, const std::string& source)
		{
			if (source.empty() || file.size() < source.size())
				return false;
			if (file.size() == source.size())
				return file == source;
			const std::size_t at = file.size() - source.size();
			return file[at - 1] == '/' && file.compare(at, source.size(), source) == 0;
		}
	}

	bool StyleEngine::reload(const std::string& file)
	{
		const std::string path = slashes(file);
		std::vector<std::shared_ptr<StyleSheet> > hits;
		for (const Layer& l : m_layers)
			for (const std::shared_ptr<StyleSheet>& sheet : l.sheets)
				if (sameFile(path, slashes(sheet->source())) && std::find(hits.begin(), hits.end(), sheet) == hits.end())
					hits.push_back(sheet);
		if (hits.empty())
			return false;
		// every sheet reads its file first: one that fails leaves them all
		std::vector<std::shared_ptr<StyleSheet> > fresh;
		for (const std::shared_ptr<StyleSheet>& sheet : hits)
		{
			std::shared_ptr<StyleSheet> f = StyleSheet::load(m_system, sheet->source());
			if (!f)
				return false;
			fresh.push_back(f);
		}
		for (std::size_t i = 0; i < hits.size(); ++i)
		{
			// the new text warns again
			const std::string prefix = hits[i]->source() + '\x1f';
			for (std::unordered_set<std::string>::iterator it = m_warned.begin(); it != m_warned.end();)
				it = it->compare(0, prefix.size(), prefix) == 0 ? m_warned.erase(it) : std::next(it);
			// in place: whoever holds the sheet holds the new text
			*hits[i] = std::move(*fresh[i]);
		}
		changed();
		return true;
	}

	namespace
	{
		std::string statesText(unsigned short states)
		{
			std::string out;
			for (unsigned short bit = 1; bit != 0 && bit <= states; bit = (unsigned short)(bit << 1))
				if (states & bit)
					out += std::string(":") + stateName(bit);
			return out;
		}
	}

	StyleExplanation StyleEngine::explain(WindowBase& wnd, const std::string& property)
	{
		StyleExplanation out;
		PropertyTable& table = PropertyTable::instance();
		const PropId id = table.find(wnd, property);
		if (id == InvalidProp)
			return out;
		StyleValue field;
		const bool read = table.get(table.bind(id, wnd), field);
		if (read)
			out.value = formatStyleValue(field);

		const unsigned short mask = wnd.styleStateMask();
		const props::class_info type = windowProperties(wnd).type();
		std::vector<Found> found;
		gather(wnd, classes(wnd), found);
		std::vector<std::pair<Key, StyleExplanation::Entry> > entries;
		for (const Found& f : found)
		{
			const StyleSelector& sel = f.rule->selector;
			if ((sel.states & ~mask) != 0)
				continue;
			for (unsigned i = 0; i < f.rule->declarations.size(); ++i)
			{
				const StyleDeclaration& d = f.rule->declarations[i];
				if (table.find(type, d.property) != id)
					continue;
				const std::string* text = declText(*f.sheet, *f.rule, d);
				StyleValue v;
				if (!text || !table.parse(id, *text, v))
					continue;	// left out of the cascade too
				StyleExplanation::Entry e;
				e.source = f.sheet->source();
				e.selector = f.rule->text;
				e.value = text == &d.text ? d.text : d.text + " (" + *text + ")";
				entries.push_back(std::make_pair(Key{ sel.states, f.layer, f.sheetIndex, sel.weight(), f.rule->order, i }, e));
			}
		}
		StyleData* d = wnd.m_style;
		if (d)
		{
			for (unsigned i = 0; i < d->locals.size(); ++i)
			{
				const LocalDecl& l = d->locals[i];
				if (l.id != id || (l.states & ~mask) != 0)
					continue;
				StyleExplanation::Entry e;
				e.source = "local";
				e.selector = statesText(l.states);
				e.value = formatStyleValue(l.value);
				entries.push_back(std::make_pair(Key{ l.states, (unsigned)m_layers.size(), 0, 0, i, 0 }, e));
			}
		}
		// strongest first
		std::stable_sort(entries.begin(), entries.end(),
			[](const std::pair<Key, StyleExplanation::Entry>& a, const std::pair<Key, StyleExplanation::Entry>& b) { return b.first < a.first; });

		bool own = false;
		if (d)
		{
			std::vector<HeldProp>::iterator h = findHeld(*d, id);
			// a direct write the next flush has not seen yet counts
			own = h != d->held.end() && (h->own || (!h->unread && read && field != h->written));
		}
		const bool wins = !entries.empty() && (entries[0].first.states != 0 || !own);
		if (m_system.animator().hasTracks() && m_system.animator().find(wnd, id))
			out.origin = StyleExplanation::Animated;
		else if (wins)
			out.origin = StyleExplanation::Styled;
		else if (own)
			out.origin = StyleExplanation::Own;
		out.entries.reserve(entries.size());
		for (std::pair<Key, StyleExplanation::Entry>& e : entries)
			out.entries.push_back(std::move(e.second));
		if (wins)
			out.entries[0].won = true;
		return out;
	}

	StyleExplanation::Origin StyleEngine::origin(const WindowBase& wnd, PropId id) const
	{
		const StyleData* d = wnd.m_style;
		if (!d)
			return StyleExplanation::Base;
		const ResolvedValue* n = findValue(d->shown, id);
		std::vector<HeldProp>::const_iterator h = std::lower_bound(d->held.begin(), d->held.end(), id,
			[](const HeldProp& p, PropId i) { return p.id < i; });
		const bool own = (h != d->held.end() && h->id == id && h->own) || isPending(*d, id);
		if (n && (n->stateful || !own))
			return StyleExplanation::Styled;
		return own ? StyleExplanation::Own : StyleExplanation::Base;
	}

	bool StyleEngine::hasClass(const WindowBase& wnd, const std::string& name)
	{
		const std::vector<std::string>& c = classes(wnd);
		if (name.find_first_of(" \t\r\n") == std::string::npos)
			return std::binary_search(c.begin(), c.end(), name);
		// space separated, as addClass takes them: every word
		std::istringstream in(name);
		std::string word;
		bool any = false;
		while (in >> word)
		{
			if (!std::binary_search(c.begin(), c.end(), word))
				return false;
			any = true;
		}
		return any;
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
		// a name with spaces in it is several classes, as in a class
		// attribute: kept whole, no selector could match it, and its
		// match key would be that of the words it holds
		const auto spaced = [](const std::string& name) { return name.find_first_of(" \t\r\n") != std::string::npos; };
		if (std::any_of(list.begin(), list.end(), spaced))
		{
			std::vector<std::string> words;
			for (const std::string& name : list)
			{
				std::istringstream in(name);
				std::string word;
				while (in >> word)
					words.push_back(word);
			}
			list.swap(words);
		}
		std::sort(list.begin(), list.end());
		list.erase(std::unique(list.begin(), list.end()), list.end());
		list.erase(std::remove(list.begin(), list.end(), std::string()), list.end());
		if (list == classes(wnd))
			return;
		data(wnd).classes.swap(list);
		classesChanged(wnd);
	}
}
