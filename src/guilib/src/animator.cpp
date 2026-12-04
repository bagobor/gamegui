#include "stdafx.h"
#include "animator.h"

#include <algorithm>
#include <cmath>

#include "input.h"
#include "system.h"
#include "window.h"

namespace gui
{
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
		if (keys.empty())
			return refuse(target, prop, "it has no keys");

		std::vector<AnimKey> sorted(keys);
		std::stable_sort(sorted.begin(), sorted.end(), [](const AnimKey& a, const AnimKey& b) { return a.time < b.time; });
		const float duration = sorted.back().time;
		if (options.repeats == 0 && !(duration > 0.f))
			return refuse(target, prop, "it repeats forever and has no duration");

		const BoundProp bound = table.bind(prop, target);
		if (!bound.object)
			return refuse(target, prop, "the window has no such property");

		// handlers run from here on: the window stays while they do
		const window_ptr keep = target.ptr();
		const int old = indexOf(target, prop);
		if (old >= 0)
			end(static_cast<unsigned>(old), false);

		StyleValue now;
		if (!table.get(bound, now))
			return refuse(target, prop, "its value cannot be read");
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
		t.duration = duration;
		t.time = 0.0;
		t.start = now;
		t.last = StyleValue();
		t.born = m_serial;
		t.live = true;
		t.wrote = false;
		t.moves = isContinuous(table.entry(prop).kind);

		m_byTarget.emplace(&target, index);
		target.m_hasTracks = true;
		++m_live;
		m_stats.tracks = m_live;

		AnimHandle h;
		h.index = index;
		h.generation = t.generation;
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
		if (write(h.index, v))
			end(h.index, true);
	}

	void Animator::restore(AnimHandle h)
	{
		if (!running(h)) return;

		const StyleValue v = m_tracks[h.index].start;
		if (write(h.index, v))
			end(h.index, false);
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
		for (std::size_t i = 0; i < mine.size(); ++i)
			cancel(mine[i]);
	}

	void Animator::forget(WindowBase& target)
	{
		std::unordered_multimap<const WindowBase*, unsigned>::iterator it;
		while ((it = m_byTarget.find(&target)) != m_byTarget.end())
			release(it->second, false);
	}

	void Animator::clear()
	{
		for (unsigned i = 0; i < m_tracks.size(); ++i)
		{
			if (m_tracks[i].live)
				release(i, true);
		}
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

		AnimationEventArgs args;
		args.name = "On_AnimationEnd";
		args.animation = t.options.name;
		args.finished = finished;

		// the handlers may remove the window: it stays until both have run
		const window_ptr keep = target->ptr();
		release(index, true);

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
		// a kind that does not move changes at its key's time
		if (!t.moves) return a.value;

		const float span = b.time - a.time;
		const float share = span > 0.f ? (local - a.time) / span : 1.f;
		return interpolate(a.value, b.value, a.easing(share));
	}

	bool Animator::write(unsigned index, const StyleValue& v)
	{
		Track& t = m_tracks[index];
		if (t.wrote && v == t.last) return true;

		const BoundProp prop = t.prop;
		const unsigned generation = t.generation;
		// before the setter: its handlers may come back in here
		t.last = v;
		t.wrote = true;
		++m_stats.writes;

		PropertyTable::instance().set(prop, v);

		return m_tracks[index].live && m_tracks[index].generation == generation;
	}

	void Animator::advance(unsigned index, float delta)
	{
		{
			Track& t = m_tracks[index];
			t.time += static_cast<double>(delta) * t.options.speed;
		}

		const Track& t = m_tracks[index];
		const Place place = locate(t);
		if (place.before) return;

		const StyleValue v = place.ended && t.options.end == AnimOptions::Restore ? t.start : valueAt(t, place.local);
		if (!write(index, v)) return;
		if (place.ended)
			end(index, true);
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
