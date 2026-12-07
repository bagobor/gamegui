#include "stdafx.h"
#include "scriptanimation.h"

#include "window.h"
#include "system.h"
#include "windowmanager.h"
#include "propertytable.h"
#include "states.h"
#include "styleengine.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <memory>
#include <sstream>

namespace gui
{
namespace script
{
	namespace
	{
		const char* const s_options[] = { "duration", "easing", "delay", "repeats", "reverse", "repeatDelay",
			"speed", "restore", "whenHidden", "name", "onDone" };

		bool isOption(const std::string& key)
		{
			for (const char* option : s_options)
				if (key == option)
					return true;
			return false;
		}

		void warn(WindowBase& wnd, const std::string& what)
		{
			wnd.getSystem().logEvent(log::warning, std::string("Window '") + wnd.getName() + "': animate: " + what);
		}

		/// A finite number under `key`. False when there is none; false with
		/// a warning for anything else.
		bool readNumber(WindowBase& wnd, const luabridge::LuaRef& spec, const char* key, float& out)
		{
			const luabridge::LuaRef v = spec[key];
			if (v.isNil())
				return false;
			const float number = v.isNumber() ? static_cast<float>(v.unsafe_cast<double>()) : 0.f;
			if (!v.isNumber() || !std::isfinite(number))
			{
				warn(wnd, std::string("'") + key + "' is not a number; its default is used");
				return false;
			}
			out = number;
			return true;
		}

		bool readBool(WindowBase& wnd, const luabridge::LuaRef& spec, const char* key, bool& out)
		{
			const luabridge::LuaRef v = spec[key];
			if (v.isNil())
				return false;
			if (!v.isBool())
			{
				warn(wnd, std::string("'") + key + "' is not true or false; its default is used");
				return false;
			}
			out = v.unsafe_cast<bool>();
			return true;
		}

		/// A Lua value as the property takes it: its Lua type, or its text form.
		bool toStyleValue(const luabridge::LuaRef& v, PropId id, StyleValue& out)
		{
			const PropertyTable& table = PropertyTable::instance();
			const PropertyEntry& e = table.entry(id);
			const bool both = (e.flags & PropScalarBoth) != 0;
			// text as the XML gives it; an enum word the property has
			if (v.isString())
				return table.parse(id, v.unsafe_cast<std::string>(), out);
			const double number = v.isNumber() ? v.unsafe_cast<double>() : 0.0;
			if (v.isNumber() && !std::isfinite(number))
				return false;
			switch (e.kind)
			{
			case ValueKind::Float:
				if (!v.isNumber()) return false;
				out = StyleValue::of(static_cast<float>(number));
				return true;
			case ValueKind::Int:
			{
				if (!v.isNumber()) return false;
				// a number an int cannot hold is refused, as PropertyTable::get
				// refuses one
				const double rounded = std::round(number);
				if (rounded < INT_MIN || rounded > INT_MAX) return false;
				out = StyleValue::of(static_cast<int>(rounded));
				return true;
			}
			case ValueKind::Bool:
				if (!v.isBool()) return false;
				out = StyleValue::of(v.unsafe_cast<bool>());
				return true;
			case ValueKind::Color:
				if (!v.isInstance<Color>()) return false;
				out = StyleValue::of(v.unsafe_cast<Color>());
				return true;
			case ValueKind::Point:
				if (v.isNumber() && both)
				{
					out = StyleValue::of(point(static_cast<float>(number), static_cast<float>(number)));
					return true;
				}
				if (!v.isInstance<point>()) return false;
				out = StyleValue::of(v.unsafe_cast<point>());
				return true;
			case ValueKind::Size:
				if (!v.isInstance<Size>()) return false;
				out = StyleValue::of(v.unsafe_cast<Size>());
				return true;
			case ValueKind::Rect:
				if (!v.isInstance<Rect>()) return false;
				out = StyleValue::of(v.unsafe_cast<Rect>());
				return true;
			case ValueKind::SizeRule:
				// a number is a fixed size, as in XML
				if (!v.isNumber()) return false;
				return parseStyleValue(e.kind, std::to_string(number), out);
			default:
				return false;	// a text kind takes text
			}
		}

		/// What the tracks of one call share. When the last of them has
		/// gone, onDone runs, then On_AnimationEnd with the call's name;
		/// finished is true when every track reached its end.
		struct Call
		{
			Call(const luabridge::LuaRef& f, bool callable, const std::string& n, System& s, WindowBase& w)
				: fn(f), hasFn(callable), name(n), system(&s), window(&w) {}
			luabridge::LuaRef fn;
			bool hasFn;
			std::string name;
			System* system;
			// alive whenever the call ends: neither runs for a window that is going
			WindowBase* window;
			int left = 0;
			bool finished = true;
		};

		struct Wanted
		{
			std::string name;
			PropId id = InvalidProp;
			StyleValue value;
		};
	}

	bool Animation::isRunning() const
	{
		if (!system)
			return false;
		for (const AnimHandle& h : handles)
			if (system->animator().isRunning(h))
				return true;
		return false;
	}

	// Each walks a copy: a handler that runs on the way may call back in.
	void Animation::cancel()
	{
		if (!system)
			return;
		const std::vector<AnimHandle> all = handles;
		for (const AnimHandle& h : all)
			system->animator().cancel(h);
	}

	void Animation::finish()
	{
		if (!system)
			return;
		const std::vector<AnimHandle> all = handles;
		for (const AnimHandle& h : all)
			system->animator().finish(h);
	}

	void Animation::restore()
	{
		if (!system)
			return;
		const std::vector<AnimHandle> all = handles;
		for (const AnimHandle& h : all)
			system->animator().restore(h);
	}

	Animation animate(WindowBase& wnd, const luabridge::LuaRef& spec)
	{
		System& system = wnd.getSystem();
		// A track this call replaces tells its owner, and a handler may
		// remove the window: it lives until the call is over.
		const window_ptr keep = wnd.ptr();
		Animation out;
		out.system = &system;
		if (!spec.isTable())
		{
			warn(wnd, "it takes a table, { Property = value, duration = seconds }; nothing starts");
			return out;
		}

		// the options; one that cannot be read keeps its default
		AnimOptions options;
		float duration = system.getWindowManager().getTransitionDuration();
		Easing easing = system.getWindowManager().getTransitionEasing();
		float number = 0.f;
		if (readNumber(wnd, spec, "duration", number))
		{
			if (number >= 0.f)
				duration = number;
			else
				warn(wnd, "'duration' is below 0; the scheme's is used");
		}
		{
			const luabridge::LuaRef v = spec["easing"];
			if (!v.isNil() && (!v.isString() || !Easing::parse(v.unsafe_cast<std::string>(), easing)))
				warn(wnd, "'easing' is no curve Easing::parse reads; the scheme's is used");
		}
		readNumber(wnd, spec, "delay", options.delay);
		readNumber(wnd, spec, "repeatDelay", options.repeatDelay);
		if (readNumber(wnd, spec, "speed", number))
		{
			if (number > 0.f)
				options.speed = number;
			else
				warn(wnd, "'speed' is not above 0; 1 is used");
		}
		{
			const luabridge::LuaRef v = spec["repeats"];
			if (v.isString() && v.unsafe_cast<std::string>() == "forever")
				options.repeats = 0;
			else if (!v.isNil())
			{
				const double runs = v.isNumber() ? v.unsafe_cast<double>() : 0.0;
				if (v.isNumber() && runs >= 1.0 && runs <= 1.0e9 && runs == std::floor(runs))
					options.repeats = static_cast<int>(runs);
				else
					warn(wnd, "'repeats' is a whole number from 1, or \"forever\"; 1 is used");
			}
		}
		readBool(wnd, spec, "reverse", options.reverse);
		bool restore = false;
		if (readBool(wnd, spec, "restore", restore) && restore)
			options.end = AnimOptions::Restore;
		{
			const luabridge::LuaRef v = spec["whenHidden"];
			const std::string text = v.isString() ? v.unsafe_cast<std::string>() : std::string();
			if (text == "run")
				options.runWhenHidden = true;
			else if (!v.isNil() && text != "pause")
				warn(wnd, "'whenHidden' is \"run\" or \"pause\"; \"pause\" is used");
		}
		std::string name;
		{
			const luabridge::LuaRef v = spec["name"];
			if (v.isString())
				name = v.unsafe_cast<std::string>();
			else if (!v.isNil())
				warn(wnd, "'name' is not text; the animation has none");
		}
		std::shared_ptr<Call> call;
		{
			const luabridge::LuaRef v = spec["onDone"];
			const bool callable = v.isCallable();
			if (!callable && !v.isNil())
				warn(wnd, "'onDone' is not a function; nothing is called");
			if (callable || !name.empty())
				call = std::make_shared<Call>(v, callable, name, system, wnd);
		}

		// every other key names a property
		PropertyTable& table = PropertyTable::instance();
		std::vector<Wanted> wanted;
		for (luabridge::Iterator it(spec); !it.isNil(); ++it)
		{
			const luabridge::LuaRef key = it.key();
			if (!key.isString())
			{
				warn(wnd, "a key that is not a name is left out");
				continue;
			}
			Wanted w;
			w.name = key.unsafe_cast<std::string>();
			if (isOption(w.name))
				continue;
			w.id = table.find(wnd, w.name);
			if (w.id == InvalidProp)
			{
				warn(wnd, std::string("a ") + wnd.getType() + " has no property '" + w.name + "'; it is left out");
				continue;
			}
			if (!toStyleValue(it.value(), w.id, w.value))
			{
				warn(wnd, "the property '" + w.name + "' does not take the value given; it is left out");
				continue;
			}
			wanted.push_back(w);
		}
		// a table has no order: the names give one
		std::sort(wanted.begin(), wanted.end(), [](const Wanted& a, const Wanted& b) { return a.name < b.name; });

		// One track for each property. The call, not a track, carries the
		// name: On_AnimationEnd has it once, when the last track goes.
		Animator& animator = system.animator();
		for (std::size_t i = wanted.size(); i-- > 0; )
		{
			AnimOptions o = options;
			if (call)
			{
				// counted before it starts: a handler that runs while it does
				// may stop the call's other tracks
				++call->left;
				o.onDone = [call](bool finished) {
					if (!finished)
						call->finished = false;
					if (--call->left > 0)
						return;
					if (call->hasFn)
					{
						// `this` is the window while the function runs, as in a handler
						ScriptSystem& scripts = call->system->getScriptSystem();
						scripts.pushThis(call->window);
						const auto result = call->fn(call->finished);
						scripts.popThis();
						if (!result)
							call->system->logEvent(log::error, std::string("An animation's onDone failed: ") + result.message());
					}
					if (!call->name.empty())
					{
						AnimationEventArgs args;
						args.name = "On_AnimationEnd";
						args.animation = call->name;
						args.finished = call->finished;
						call->window->callHandler(&args);
					}
				};
			}
			const AnimHandle h = animator.animateTo(wnd, wanted[i].id, wanted[i].value, duration, easing, o);
			if (h)
				out.handles.push_back(h);
			else if (call)
				--call->left;	// the animator refused it, with its own warning
		}
		std::reverse(out.handles.begin(), out.handles.end());
		return out;
	}

	luabridge::LuaRef animationStats(System& system, lua_State* L)
	{
		const Animator& animator = system.animator();
		const Animator::Stats& stats = animator.stats();
		luabridge::LuaRef out = luabridge::newTable(L);
		out["tracks"] = static_cast<double>(stats.tracks);
		out["paused"] = static_cast<double>(stats.paused);
		out["writes"] = static_cast<double>(stats.writes);
		out["layoutWrites"] = static_cast<double>(stats.layoutWrites);

		std::vector<Animator::TrackInfo> tracks;
		animator.list(tracks);
		luabridge::LuaRef list = luabridge::newTable(L);
		int n = 0;
		for (const Animator::TrackInfo& info : tracks)
		{
			luabridge::LuaRef t = luabridge::newTable(L);
			t["window"] = info.window ? info.window->getName() : std::string();
			t["property"] = PropertyTable::instance().entry(info.prop).name;
			t["forever"] = info.forever;
			list[++n] = t;
		}
		out["list"] = list;
		return out;
	}

	void setState(WindowBase& wnd, const std::string& name, bool on)
	{
		unsigned short bit = 0;
		if (!parseStateName(name, bit))
		{
			wnd.getSystem().logEvent(log::warning, std::string("Window '") + wnd.getName() + "': setState: no state '" + name + "'");
			return;
		}
		const unsigned short user = State::User1 | State::User2 | State::User3 | State::User4;
		if ((bit & user) == 0)
		{
			wnd.getSystem().logEvent(log::warning, std::string("Window '") + wnd.getName() + "': setState sets User1 to User4; '"
				+ name + "' is the library's to set");
			return;
		}
		wnd.setStateBits(bit, on);
	}

	bool hasState(WindowBase& wnd, const std::string& name)
	{
		unsigned short bit = 0;
		if (!parseStateName(name, bit))
		{
			wnd.getSystem().logEvent(log::warning, std::string("Window '") + wnd.getName() + "': hasState: no state '" + name + "'");
			return false;
		}
		return wnd.hasState(bit);
	}

	void setStyle(WindowBase& wnd, const luabridge::LuaRef& spec)
	{
		System& system = wnd.getSystem();
		auto warning = [&](const std::string& what) {
			system.logEvent(log::warning, std::string("Window '") + wnd.getName() + "': setStyle: " + what);
		};
		if (!spec.isTable())
		{
			warning("takes a table; nothing is set");
			return;
		}
		unsigned short states = 0;
		const luabridge::LuaRef state = spec["state"];
		if (!state.isNil())
		{
			if (!state.isString())
			{
				warning("'state' is not text; nothing is set");
				return;
			}
			std::istringstream names(state.unsafe_cast<std::string>());
			std::string word;
			while (names >> word)
			{
				unsigned short bit = 0;
				if (!parseStateName(word, bit))
				{
					warning("no state '" + word + "'; nothing is set");
					return;
				}
				states = (unsigned short)(states | bit);
			}
		}
		PropertyTable& table = PropertyTable::instance();
		std::vector<std::pair<std::string, luabridge::LuaRef> > values;
		for (luabridge::Iterator it(spec); !it.isNil(); ++it)
		{
			if (!it.key().isString())
			{
				warning("a key that is not a name is left out");
				continue;
			}
			const std::string name = it.key().unsafe_cast<std::string>();
			if (name != "state")
				values.push_back(std::make_pair(name, it.value()));
		}
		// a table has no order: the names give one
		std::sort(values.begin(), values.end(),
			[](const std::pair<std::string, luabridge::LuaRef>& a, const std::pair<std::string, luabridge::LuaRef>& b) { return a.first < b.first; });
		for (const std::pair<std::string, luabridge::LuaRef>& v : values)
		{
			const PropId id = table.find(wnd, v.first);
			StyleValue value;
			if (id == InvalidProp)
				warning(std::string("a ") + wnd.getType() + " has no property '" + v.first + "'; it is left out");
			else if (!toStyleValue(v.second, id, value))
				warning("the property '" + v.first + "' does not take the value given; it is left out");
			else
				system.styles().setLocalStyle(wnd, states, id, value);
		}
	}

	luabridge::LuaRef explainStyle(WindowBase& wnd, const std::string& property, lua_State* L)
	{
		const StyleExplanation e = wnd.getSystem().styles().explain(wnd, property);
		static const char* const origins[] = { "base", "own", "styled", "animated" };
		luabridge::LuaRef out = luabridge::newTable(L);
		out["origin"] = std::string(origins[e.origin]);
		out["value"] = e.value;
		luabridge::LuaRef entries = luabridge::newTable(L);
		int n = 0;
		for (const StyleExplanation::Entry& entry : e.entries)
		{
			luabridge::LuaRef t = luabridge::newTable(L);
			t["source"] = entry.source;
			t["selector"] = entry.selector;
			t["value"] = entry.value;
			t["won"] = entry.won;
			entries[++n] = t;
		}
		out["entries"] = entries;
		return out;
	}
}
}
