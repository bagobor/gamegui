#pragma once

// Property animation. A track drives one registered property of one window
// through the property's setter: its value is a function of the track's time
// alone, and it is written only when it differs from the value written last.
// The system steps the animator from tick() while a track runs, and not
// otherwise. See docs/animation.md.

#include <cstddef>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "propertytable.h"
#include "transition.h"

namespace gui
{
	class System;
	class WindowBase;
	struct TransitionSpec;

	/// Names one track. A handle stays safe after its track has gone: it is
	/// then not running, and cancel, finish and restore do nothing.
	struct AnimHandle
	{
		unsigned index = 0, generation = 0;
		explicit operator bool() const { return generation != 0; }
	};

	struct AnimKey
	{
		float time = 0.f;	// seconds from the track's start
		StyleValue value;
		Easing easing;		// towards the next key; linear unless set
	};

	struct AnimOptions
	{
		float delay = 0.f;
		int repeats = 1;			// runs in all; 0 repeats forever
		bool reverse = false;		// every second run plays backwards
		float repeatDelay = 0.f;
		float speed = 1.f;
		enum End { Hold, Restore } end = Hold;
		bool runWhenHidden = false;
		std::string name;			// On_AnimationEnd carries it
		/// Runs once when the track goes: true at its end and after
		/// finish(), false when it was cancelled, restored or replaced. It
		/// does not run for a window that is being destroyed, nor on
		/// System::reset.
		std::function<void(bool finished)> onDone;
	};

	class Animator
	{
	public:
		explicit Animator(System& system);
		~Animator();

		/// Starts a track. The keys are put in order of time; a first key
		/// later than 0 gets a key at 0 holding the value now. A track
		/// already running on the same window and property is replaced: its
		/// onDone(false) runs first. A null handle, with one warning, for a
		/// track the rules refuse.
		AnimHandle animate(WindowBase& target, PropId prop, const std::vector<AnimKey>& keys, const AnimOptions& options = AnimOptions());
		/// From the value now to `to`.
		AnimHandle animateTo(WindowBase& target, PropId prop, const StyleValue& to, float duration,
			const Easing& easing = Easing::standard(), const AnimOptions& options = AnimOptions());

		/// A track the style engine owns (see StyleEngine). A second call on
		/// the same property retargets it from the value on screen; when `to`
		/// is the value the running track started from and its easing only
		/// rises, it retraces its way in the time it has spent. Such a track
		/// runs no handler when it goes. A null handle when nothing is to be
		/// animated: the caller then sets the value.
		AnimHandle transition(WindowBase& target, PropId prop, const StyleValue& to, const TransitionSpec& spec);
		/// True for a running track that transition() made.
		bool isStyleTrack(AnimHandle h) const { return running(h) && m_tracks[h.index].style; }

		bool isRunning(AnimHandle h) const;
		/// The track running on this window and property, or a null handle.
		AnimHandle find(const WindowBase& target, PropId prop) const;
		void cancel(AnimHandle h);	// the value on screen stays
		void finish(AnimHandle h);	// jumps to the end value; a forever track to the end of its run
		void restore(AnimHandle h);	// back to the value it started from
		/// Cancels every track of the window. A style transition goes too, and
		/// the style engine shows the styled value at its next flush.
		void cancelAll(WindowBase& target);

		/// Drops the tracks of a window that is being destroyed: nothing is
		/// written and no handler runs.
		void forget(WindowBase& target);
		/// Drops every track the same way, for System::reset. The style
		/// engine hears of the style transitions of windows that stay, unless
		/// toStyles is false (the System going).
		void clear(bool toStyles = true);

		bool hasTracks() const { return m_live != 0; }
		/// Moves every track on by delta seconds. System::tick calls it; a
		/// test or a tool may call it by hand. A delta that is not a
		/// positive, finite number does nothing.
		void step(float delta);

		struct TrackInfo
		{
			const WindowBase* window = nullptr;
			PropId prop = InvalidProp;
			bool forever = false;	// repeats without end
		};
		/// Adds the tracks running now to out, in no order.
		void list(std::vector<TrackInfo>& out) const;

		struct Stats { std::size_t tracks = 0, paused = 0, writes = 0, layoutWrites = 0; };
		/// tracks: running now. The others: what the last step did. paused
		/// counts the tracks that stood still because their window was
		/// hidden; AnimOptions::runWhenHidden and a track on Visible run on.
		const Stats& stats() const { return m_stats; }

	private:
		struct Track
		{
			WindowBase* target = nullptr;
			BoundProp prop;
			std::vector<AnimKey> keys;
			AnimOptions options;
			float duration = 0.f;	// the last key's time
			double time = 0.0;		// seconds since it was made, at its speed
			StyleValue start;		// the property when the track was made
			// The value the track asked the setter for last, and the value the
			// property then held: the same, except for a text kind, which may
			// read back in another spelling. At first both are the start value.
			StyleValue asked;
			StyleValue last;
			unsigned generation = 1;
			unsigned born = 0;		// the step during which it was made
			bool live = false;
			bool moves = false;		// a kind that moves between keys; the others step
			bool layout = false;	// its setter queues a layout solve
			bool whenHidden = false;	// runs while its window is hidden
			bool style = false;		// the style engine's: no handler, its writes reported
			bool restored = false;	// restore() ends it
		};

		/// Where a track's time puts it.
		struct Place
		{
			bool before = false;	// still in its delay
			bool ended = false;
			bool backwards = false;	// in a run that plays backwards
			float local = 0.f;		// the time within the keys
		};

		/// fromNow: the easing of the key at 0 that holds the value now.
		AnimHandle start(WindowBase& target, PropId prop, const std::vector<AnimKey>& keys, const AnimOptions& options, const Easing& fromNow);
		Place locate(const Track& t) const;
		StyleValue valueAt(const Track& t, float local) const;
		/// The window, or a window above it, is not visible, or it is not in the root's tree.
		bool hidden(const WindowBase& target) const;
		void advance(unsigned index, float delta);
		/// Writes v unless it is the value asked for last. A step's write
		/// ends the track when someone else has set the property since, or
		/// when the setter does not take the value; a command (finish,
		/// restore) writes whatever the property holds. False when the track
		/// is gone afterwards.
		bool write(unsigned index, const StyleValue& v, bool command);
		/// Frees the slot, then tells the owner: On_AnimationEnd and onDone.
		void end(unsigned index, bool finished);
		void release(unsigned index, bool touchTarget);
		int indexOf(const WindowBase& target, PropId prop) const;
		bool running(AnimHandle h) const { return h.index < m_tracks.size() && m_tracks[h.index].live && m_tracks[h.index].generation == h.generation; }
		AnimHandle refuse(WindowBase& target, PropId prop, const std::string& reason);

		System& m_system;
		std::vector<Track> m_tracks;
		std::vector<unsigned> m_free;
		std::vector<unsigned> m_freedInStep;	// slots given back while a step walks
		std::unordered_multimap<const WindowBase*, unsigned> m_byTarget;
		std::size_t m_live = 0;
		unsigned m_serial = 0;	// counts steps
		// Pos and Size of WindowBase, looked up at the first track
		PropId m_pos = InvalidProp, m_size = InvalidProp, m_visible = InvalidProp;
		bool m_placeKnown = false;
		bool m_stepping = false;
		Stats m_stats;
	};
}
