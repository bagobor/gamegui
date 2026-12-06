#include "stdafx.h"
#include "animator.h"
#include "styleengine.h"

#include <algorithm>
#include <climits>
#include <cmath>

#include "input.h"
#include "system.h"
#include "window.h"

namespace gui
{
	namespace
	{
		float within(float v, const PropertyEntry& e)
		{
			if (e.hasMin && v < e.min) v = e.min;
			if (e.hasMax && v > e.max) v = e.max;
			return v;
		}

		/// v with every number in it inside the property's "min" and "max".
		/// A colour keeps to [0, 1] by itself (interpolate).
		StyleValue withinLimits(const StyleValue& v, const PropertyEntry& e)
		{
			if (!e.hasMin && !e.hasMax) return v;
			switch (v.kind())
			{
			case ValueKind::Float:
				return StyleValue::of(within(v.asFloat(), e));
			case ValueKind::Int:
			{
				// in double, which holds every int: through float a value
				// above 2^24 loses its last digits
				double x = v.asInt();
				if (e.hasMin && x < e.min) x = e.min;
				if (e.hasMax && x > e.max) x = e.max;
				return StyleValue::of(x >= INT_MAX ? INT_MAX : (x <= INT_MIN ? INT_MIN : static_cast<int>(x)));
			}
			case ValueKind::Point:
			{
				const point p = v.asPoint();
				return StyleValue::of(point(within(p.x, e), within(p.y, e)));
			}
			case ValueKind::Size:
			{
				const Size s = v.asSize();
				return StyleValue::of(Size(within(s.width, e), within(s.height, e)));
			}
			case ValueKind::Rect:
			{
				const Rect r = v.asRect();
				return StyleValue::of(Rect(within(r.m_left, e), within(r.m_top, e), within(r.m_right, e), within(r.m_bottom, e)));
			}
			case ValueKind::SizeRule:
			{
				SizeRule r = v.asSizeRule();
				r.value = within(r.value, e);
				// its own min and max are lengths: they keep to the lower limit
				if (e.hasMin && r.min < e.min) r.min = e.min;
				if (e.hasMin && r.max < e.min) r.max = e.min;
				return StyleValue::of(r);
			}
			default:
				return v;
			}
		}

		bool about(float a, float b)
		{
			const float larger = std::fabs(a) > std::fabs(b) ? std::fabs(a) : std::fabs(b);
			return std::fabs(a - b) <= 1.0e-2f + 1.0e-3f * larger;
		}

		/// The value a setter was given, as near as a getter that works its
		/// answer out can give it back: an area keeps left and right, so a
		/// width reads back a float step off once the window is away from 0.
		bool about(const StyleValue& a, const StyleValue& b)
		{
			if (a.kind() != b.kind()) return false;
			switch (a.kind())
			{
			case ValueKind::Float:
				return about(a.asFloat(), b.asFloat());
			case ValueKind::Color:
			{
				const Color x = a.asColor(), y = b.asColor();
				return about(x.getRed(), y.getRed()) && about(x.getGreen(), y.getGreen())
					&& about(x.getBlue(), y.getBlue()) && about(x.getAlpha(), y.getAlpha());
			}
			case ValueKind::Point:
				return about(a.asPoint().x, b.asPoint().x) && about(a.asPoint().y, b.asPoint().y);
			case ValueKind::Size:
				return about(a.asSize().width, b.asSize().width) && about(a.asSize().height, b.asSize().height);
			case ValueKind::Rect:
			{
				const Rect x = a.asRect(), y = b.asRect();
				return about(x.m_left, y.m_left) && about(x.m_top, y.m_top) && about(x.m_right, y.m_right) && about(x.m_bottom, y.m_bottom);
			}
			default:
				return a == b;
			}
		}

		/// The window, held; null for one in its destructor, which nothing
		/// can hold any more.
		window_ptr held(WindowBase& w)
		{
			return std::static_pointer_cast<WindowBase>(w.weak_from_this().lock());
		}
	}

	Animator::Animator(System& system)
		: m_system(system)
	{
	}

	Animator::~Animator()
	{
	}

	AnimHandle Animator::refuse(WindowBase& target, PropId prop, const std::string& reason)
	{
		const PropertyTable& table = PropertyTable::instance();
		const std::string name = prop < table.size() ? table.entry(prop).name : std::string("?");
		m_system.logEvent(log::warning, "Animation refused on window '" + target.getName() + "', property '" + name + "': " + reason);
		return AnimHandle();
	}

	int Animator::indexOf(const WindowBase& target, PropId prop) const
	{
		typedef std::unordered_multimap<const WindowBase*, unsigned>::const_iterator iter;
		const std::pair<iter, iter> range = m_byTarget.equal_range(&target);
		for (iter it = range.first; it != range.second; ++it)
		{
			if (m_tracks[it->second].prop.id == prop)
				return static_cast<int>(it->second);
		}
		return -1;
	}

	AnimHandle Animator::animate(WindowBase& target, PropId prop, const std::vector<AnimKey>& keys, const AnimOptions& options)
	{
		return start(target, prop, keys, options, Easing());
	}

	AnimHandle Animator::animateTo(WindowBase& target, PropId prop, const StyleValue& to, float duration, const Easing& easing, const AnimOptions& options)
	{
		std::vector<AnimKey> keys(1);
		keys[0].time = duration > 0.f ? duration : 0.f;
		keys[0].value = to;
		return start(target, prop, keys, options, easing);
	}

	AnimHandle Animator::start(WindowBase& target, PropId prop, const std::vector<AnimKey>& keys, const AnimOptions& options, const Easing& fromNow)
	{
		PropertyTable& table = PropertyTable::instance();
		if (prop >= table.size())
			return refuse(target, prop, "no such property");
		const PropertyEntry& entry = table.entry(prop);
		if (entry.flags & PropReadOnly)
			return refuse(target, prop, "it is read-only");
		if (!(entry.flags & PropAnimatable))
			return refuse(target, prop, "it is registered with animate=no");
		if (!m_placeKnown)
		{
			const props::class_info window = props::registry::type_of<WindowBase>();
			m_pos = table.find(window, "Pos");
			m_size = table.find(window, "Size");
			m_visible = table.find(window, "Visible");
			m_placeKnown = true;
		}
		if ((prop == m_pos || prop == m_size) && target.isLaidOutByParent())
			return refuse(target, prop, "a layout places this window; animate Translate, or the layout's Width, Height, Gap or Padding");

		if (keys.empty())
			return refuse(target, prop, "it has no keys");
		for (std::size_t i = 0; i < keys.size(); ++i)
		{
			if (!(keys[i].time >= 0.f) || !std::isfinite(keys[i].time))
				return refuse(target, prop, "a key's time is not a finite number of seconds from 0 on");
			if (keys[i].value.kind() != entry.kind)
				return refuse(target, prop, "a key holds a value of another kind than the property");
			if (!keys[i].value.finite())
				return refuse(target, prop, "a key holds a value that is not finite");
		}
		if (options.repeats < 0)
			return refuse(target, prop, "its run count is negative");
		if (!(options.speed > 0.f) || !std::isfinite(options.speed))
			return refuse(target, prop, "its speed is not a finite number above 0");
		if (!std::isfinite(options.delay) || !std::isfinite(options.repeatDelay))
			return refuse(target, prop, "a delay is not finite");

		std::vector<AnimKey> sorted(keys);
		std::stable_sort(sorted.begin(), sorted.end(), [](const AnimKey& a, const AnimKey& b) { return a.time < b.time; });
		const float duration = sorted.back().time;
		if (options.repeats == 0 && !(duration > 0.f))
			return refuse(target, prop, "it repeats forever and has no duration");

		const BoundProp bound = table.bind(prop, target);
		if (!bound.object)
			return refuse(target, prop, "the window has no such property");

		// handlers run from here on: the window stays while they do
		const window_ptr keep = held(target);
		if (!keep)
			return refuse(target, prop, "the window is being destroyed");
		// The handler of the track this one replaces may start another on
		// the property: that one is replaced too. One that keeps doing so
		// is dropped without a word in the end.
		int old;
		for (int round = 0; round < 4 && (old = indexOf(target, prop)) >= 0; ++round)
			end(static_cast<unsigned>(old), false);
		while ((old = indexOf(target, prop)) >= 0)
			release(static_cast<unsigned>(old), true);

		StyleValue now;
		if (!table.get(bound, now))
			return refuse(target, prop, "its value cannot be read");
		if (target.hasStyleData())
			m_system.styles().trackStarting(target, prop, now);
		if (sorted.front().time > 0.f)
		{
			AnimKey first;
			first.value = now;
			first.easing = fromNow;
			sorted.insert(sorted.begin(), first);
		}

		unsigned index = 0;
		if (!m_free.empty())
		{
			index = m_free.back();
			m_free.pop_back();
		}
		else
		{
			index = static_cast<unsigned>(m_tracks.size());
			m_tracks.push_back(Track());
		}

		Track& t = m_tracks[index];
		t.target = &target;
		t.prop = bound;
		t.keys.swap(sorted);
		t.options = options;
		if (t.options.delay < 0.f) t.options.delay = 0.f;
		if (t.options.repeatDelay < 0.f) t.options.repeatDelay = 0.f;
		t.duration = duration;
		t.time = 0.0;
		t.start = now;
		// the value now counts as written: a first key that holds it writes nothing
		t.asked = now;
		t.last = now;
		t.born = m_serial;
		t.live = true;
		// a size rule moves between two rules of one kind (see valueAt)
		t.moves = isContinuous(entry.kind) || entry.kind == ValueKind::SizeRule;
		t.layout = (entry.flags & PropAffectsLayout) != 0;
		// a track on Visible is how a hidden window shows itself
		t.whenHidden = options.runWhenHidden || prop == m_visible;

		m_byTarget.emplace(&target, index);
		target.m_hasTracks = true;
		++m_live;
		m_stats.tracks = m_live;

		AnimHandle h;
		h.index = index;
		h.generation = t.generation;
		return h;
	}

	AnimHandle Animator::transition(WindowBase& target, PropId prop, const StyleValue& to, const TransitionSpec& spec)
	{
		PropertyTable& table = PropertyTable::instance();
		const PropertyEntry& entry = table.entry(prop);
		// what start() would refuse with a warning is set at once instead
		if (!entry.prop || (entry.flags & PropReadOnly) || !(entry.flags & PropAnimatable) || !isContinuous(entry.kind)
			|| to.kind() != entry.kind || !to.finite() || !(spec.duration > 0.f) || !std::isfinite(spec.duration))
			return AnimHandle();
		if (!m_placeKnown)
		{
			const props::class_info window = props::registry::type_of<WindowBase>();
			m_pos = table.find(window, "Pos");
			m_size = table.find(window, "Size");
			m_visible = table.find(window, "Visible");
			m_placeKnown = true;
		}
		if ((prop == m_pos || prop == m_size) && target.isLaidOutByParent())
			return AnimHandle();

		const int current = indexOf(target, prop);
		if (current >= 0 && m_tracks[current].style)
		{
			Track& t = m_tracks[current];
			const Place place = locate(t);
			// going back where it came from: the same way, as long as it took
			if (to == t.start && t.keys.size() == 2 && t.options.repeats == 1 && !t.options.reverse
				&& t.keys[0].easing.monotonic() && !place.before && !place.ended)
			{
				const double spent = t.time - t.options.delay;
				t.options.reverse = true;
				t.options.repeats = 2;
				t.options.repeatDelay = 0.f;
				t.time = t.options.delay + 2.0 * t.duration - spent;
				t.start = t.keys[1].value;	// where a retrace of this would go
				AnimHandle h;
				h.index = static_cast<unsigned>(current);
				h.generation = t.generation;
				return h;
			}
		}

		AnimOptions options;
		options.delay = spec.delay > 0.f && std::isfinite(spec.delay) ? spec.delay : 0.f;
		std::vector<AnimKey> keys(1);
		keys[0].time = spec.duration;
		keys[0].value = to;
		const AnimHandle h = start(target, prop, keys, options, spec.easing);
		if (running(h))
			m_tracks[h.index].style = true;
		return h;
	}

	bool Animator::isRunning(AnimHandle h) const
	{
		return running(h);
	}

	AnimHandle Animator::find(const WindowBase& target, PropId prop) const
	{
		AnimHandle h;
		const int index = indexOf(target, prop);
		if (index >= 0)
		{
			h.index = static_cast<unsigned>(index);
			h.generation = m_tracks[h.index].generation;
		}
		return h;
	}

	void Animator::cancel(AnimHandle h)
	{
		if (running(h))
			end(h.index, false);
	}

	void Animator::finish(AnimHandle h)
	{
		if (!running(h)) return;

		const Track& t = m_tracks[h.index];
		StyleValue v = t.start;
		if (t.options.end != AnimOptions::Restore)
		{
			// a forever track has no end: the end of the run it is in
			const bool backwards = t.options.repeats > 0
				? t.options.reverse && t.options.repeats % 2 == 0
				: locate(t).backwards;
			v = valueAt(t, backwards ? 0.f : t.duration);
		}
		// a handler of the write may have removed the window: its track
		// went with it when the write let go
		if (write(h.index, v, true) && running(h))
			end(h.index, true);
	}

	void Animator::restore(AnimHandle h)
	{
		if (!running(h)) return;

		const StyleValue v = m_tracks[h.index].start;
		if (write(h.index, v, true) && running(h))
		{
			m_tracks[h.index].restored = true;
			end(h.index, false);
		}
	}

	void Animator::cancelAll(WindowBase& target)
	{
		typedef std::unordered_multimap<const WindowBase*, unsigned>::const_iterator iter;
		// onDone may start and stop tracks: the handles are taken first
		std::vector<AnimHandle> mine;
		const std::pair<iter, iter> range = m_byTarget.equal_range(&target);
		for (iter it = range.first; it != range.second; ++it)
		{
			AnimHandle h;
			h.index = it->second;
			h.generation = m_tracks[h.index].generation;
			mine.push_back(h);
		}
		std::vector<PropId> styled;
		for (std::size_t i = 0; i < mine.size(); ++i)
			if (m_tracks[mine[i].index].style)
				styled.push_back(m_tracks[mine[i].index].prop.id);
		// the handlers of the other tracks may remove the window
		const std::weak_ptr<WindowBase> alive = held(target);
		for (std::size_t i = 0; i < mine.size(); ++i)
			cancel(mine[i]);
		if (!styled.empty() && !alive.expired())
			for (PropId p : styled)
				m_system.styles().styleTrackDropped(target, p);
	}

	void Animator::forget(WindowBase& target)
	{
		std::unordered_multimap<const WindowBase*, unsigned>::iterator it;
		while ((it = m_byTarget.find(&target)) != m_byTarget.end())
			release(it->second, false);
	}

	void Animator::clear(bool toStyles)
	{
		std::vector<std::pair<window_ptr, PropId> > styled;
		for (unsigned i = 0; i < m_tracks.size(); ++i)
		{
			if (!m_tracks[i].live)
				continue;
			if (toStyles && m_tracks[i].style)
				if (window_ptr w = held(*m_tracks[i].target))
					styled.push_back(std::make_pair(w, m_tracks[i].prop.id));
			release(i, true);
		}
		for (const std::pair<window_ptr, PropId>& s : styled)
			m_system.styles().styleTrackDropped(*s.first, s.second);
	}

	void Animator::release(unsigned index, bool touchTarget)
	{
		Track& t = m_tracks[index];

		typedef std::unordered_multimap<const WindowBase*, unsigned>::iterator iter;
		const std::pair<iter, iter> range = m_byTarget.equal_range(t.target);
		for (iter it = range.first; it != range.second; ++it)
		{
			if (it->second == index)
			{
				m_byTarget.erase(it);
				break;
			}
		}
		// a window that is being destroyed is left alone
		if (touchTarget && m_byTarget.find(t.target) == m_byTarget.end())
			t.target->m_hasTracks = false;

		t.live = false;
		t.style = false;
		t.restored = false;
		if (++t.generation == 0) t.generation = 1;
		t.keys.clear();
		t.options = AnimOptions();
		t.target = nullptr;
		t.prop = BoundProp();

		--m_live;
		m_stats.tracks = m_live;
		// a slot freed while a step walks is not handed out before the walk ends
		(m_stepping ? m_freedInStep : m_free).push_back(index);
	}

	void Animator::end(unsigned index, bool finished)
	{
		Track& t = m_tracks[index];
		WindowBase* target = t.target;
		std::function<void(bool)> onDone;
		onDone.swap(t.options.onDone);
		const bool style = t.style;
		const PropId prop = t.prop.id;
		// a value restored goes back to the styles; a held one is the window's own
		const bool holdsValue = !t.restored && t.options.end != AnimOptions::Restore;

		AnimationEventArgs args;
		args.name = "On_AnimationEnd";
		args.animation = t.options.name;
		args.finished = finished;

		// the handlers may remove the window: it stays until both have run
		const window_ptr keep = held(*target);
		if (!keep)
		{
			// called from the window's own destructor: no handler runs
			// for a window that is going
			release(index, false);
			return;
		}
		release(index, true);

		// the style engine's tracks are its own business
		if (style) return;
		if (target->hasStyleData())
			m_system.styles().trackEnded(*target, prop, holdsValue);
		if (onDone)
			onDone(finished);
		target->callHandler(&args);
	}

	Animator::Place Animator::locate(const Track& t) const
	{
		Place place;
		const double at = t.time - t.options.delay;
		if (at < 0.0)
		{
			place.before = true;
			return place;
		}

		const double length = t.duration;
		const int runs = t.options.repeats;
		const double period = length + t.options.repeatDelay;
		double run = 0.0;
		double into = length;
		if (period > 0.0)
		{
			run = std::floor(at / period);
			into = at - run * period;
		}
		else if (runs > 0)
		{
			run = runs;	// no length at all: over at once
		}

		if (runs > 0 && (run >= runs || (run == runs - 1 && into >= length)))
		{
			place.ended = true;
			run = runs - 1;
			into = length;
		}
		else if (into > length)
		{
			into = length;	// waiting for the next run
		}

		place.backwards = t.options.reverse && std::fmod(run, 2.0) == 1.0;
		place.local = static_cast<float>(place.backwards ? length - into : into);
		return place;
	}

	StyleValue Animator::valueAt(const Track& t, float local) const
	{
		const std::vector<AnimKey>& keys = t.keys;
		if (local >= keys.back().time) return keys.back().value;
		if (local <= keys.front().time) return keys.front().value;

		std::size_t i = 0;
		while (i + 2 < keys.size() && keys[i + 1].time <= local)
			++i;
		const AnimKey& a = keys[i];
		const AnimKey& b = keys[i + 1];
		// a kind that does not move changes at its key's time, whatever the
		// curve; so do two size rules of different kinds
		if (!t.moves) return a.value;
		if (a.value.kind() == ValueKind::SizeRule && a.value.asSizeRule().kind != b.value.asSizeRule().kind)
			return a.value;

		const float span = b.time - a.time;
		const float share = span > 0.f ? (local - a.time) / span : 1.f;
		float eased = a.easing(share);
		// a function of the application's may return anything
		if (!std::isfinite(eased)) eased = share;
		return interpolate(a.value, b.value, eased);
	}

	bool Animator::write(unsigned index, const StyleValue& value, bool command)
	{
		Track& t = m_tracks[index];
		// nothing that is not finite reaches a setter
		if (!value.finite()) return true;
		const PropertyTable& table = PropertyTable::instance();
		const PropertyEntry& entry = table.entry(t.prop.id);
		const StyleValue v = withinLimits(value, entry);

		const BoundProp prop = t.prop;
		const unsigned generation = t.generation;
		StyleValue seen;
		if (command)
		{
			if (table.get(prop, seen) && seen == v) return true;
		}
		else
		{
			if (v == t.asked) return true;
			// someone else set the property since this track wrote it: the
			// last writer wins, and that value stays. A float step is no
			// write: the width of an area moves by one when Pos is set.
			if (table.get(prop, seen) && seen != t.last)
			{
				if (!about(seen, t.last))
				{
					end(index, false);
					return false;
				}
				t.last = seen;
			}
		}

		// the setter's handlers may remove the window, which stays until
		// the setter has returned, and may come back in here
		const window_ptr keep = held(*t.target);
		if (!keep)
		{
			release(index, false);
			return false;
		}
		WindowBase* const target = t.target;
		t.asked = v;
		++m_stats.writes;
		if (t.layout) ++m_stats.layoutWrites;

		table.set(prop, v);

		if (!m_tracks[index].live || m_tracks[index].generation != generation) return false;
		if (m_tracks[index].style)
		{
			// the engine compares the field with what was written last
			StyleValue now;
			m_system.styles().styleWrote(*target, prop.id, table.get(prop, now) ? now : v);
			if (!m_tracks[index].live || m_tracks[index].generation != generation) return false;
		}
		if (command) return true;
		// The value the property gives back is the one to compare with next
		// time: a text kind has many spellings for one value, and a number
		// may come back a float step off. A setter has refused when the
		// property reads what it read before the write (seen, which is the
		// track's last by now) and that is not the value asked for.
		StyleValue after;
		if (!table.get(prop, after))
		{
			m_tracks[index].last = v;
			return true;
		}
		if (entry.kind >= ValueKind::Enum || after != seen || about(after, v))
		{
			m_tracks[index].last = after;
			return true;
		}
		m_system.logEvent(log::warning, "Animation stopped on window '" + target->getName() + "', property '" + entry.name
			+ "': the setter did not take the value");
		end(index, false);
		return false;
	}

	bool Animator::hidden(const WindowBase& target) const
	{
		const WindowBase* w = &target;
		for (;;)
		{
			if (!w->getVisible()) return true;
			const WindowBase* parent = w->getParent();
			// a window outside the root's tree is not on screen either
			if (!parent) return w != &m_system.getRootWindow();
			w = parent;
		}
	}

	void Animator::advance(unsigned index, float delta)
	{
		{
			Track& t = m_tracks[index];
			// its time stands still while nobody can see the window
			if (!t.whenHidden && hidden(*t.target))
			{
				++m_stats.paused;
				return;
			}
			t.time += static_cast<double>(delta) * t.options.speed;
		}

		const Track& t = m_tracks[index];
		const Place place = locate(t);
		if (place.before) return;

		const StyleValue v = place.ended && t.options.end == AnimOptions::Restore ? t.start : valueAt(t, place.local);
		const unsigned generation = t.generation;
		if (!write(index, v, false)) return;
		// a handler of the last write may have removed the window: its track
		// went with it when the write let go
		if (place.ended && m_tracks[index].live && m_tracks[index].generation == generation)
			end(index, true);
	}

	void Animator::list(std::vector<TrackInfo>& out) const
	{
		for (const Track& t : m_tracks)
		{
			if (!t.live)
				continue;
			TrackInfo info;
			info.window = t.target;
			info.prop = t.prop.id;
			info.forever = t.options.repeats == 0;
			out.push_back(info);
		}
	}

	void Animator::step(float delta)
	{
		if (!(delta > 0.f) || !std::isfinite(delta)) return;

		++m_serial;
		m_stats.writes = 0;
		m_stats.layoutWrites = 0;
		m_stats.paused = 0;

		m_stepping = true;
		// by index, up to the count now: a handler may add tracks, and one
		// made during this step waits for the next
		const std::size_t count = m_tracks.size();
		for (std::size_t i = 0; i < count; ++i)
		{
			if (!m_tracks[i].live || m_tracks[i].born == m_serial) continue;
			advance(static_cast<unsigned>(i), delta);
		}
		m_stepping = false;

		if (!m_freedInStep.empty())
		{
			m_free.insert(m_free.end(), m_freedInStep.begin(), m_freedInStep.end());
			m_freedInStep.clear();
		}
	}
}
