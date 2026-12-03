#pragma once

#include <string>

namespace gui
{
	/// A timing curve: a cubic Bezier from (0, 0) to (1, 1) through the
	/// control points (x1, y1) and (x2, y2), as CSS's cubic-bezier() takes
	/// them. It maps the share of a transition's time that has passed to the
	/// share of the way it has come.
	struct Easing
	{
		float x1 = 0.f, y1 = 0.f, x2 = 1.f, y2 = 1.f;

		Easing() {}
		Easing(float ax1, float ay1, float ax2, float ay2) : x1(ax1), y1(ay1), x2(ax2), y2(ay2) {}

		static Easing linear() { return Easing(0.f, 0.f, 1.f, 1.f); }
		/// Material 3's standard curve: quick to start, slow to settle.
		static Easing standard() { return Easing(0.2f, 0.f, 0.f, 1.f); }

		/// The way come at time p, both in [0, 1].
		float operator()(float p) const;
		/// The time at which the way come is v: the inverse, for a curve that
		/// only rises.
		float inverse(float v) const;

		/// Reads a name (linear, standard, ease, ease-in, ease-out,
		/// ease-in-out), "cubic-bezier(x1, y1, x2, y2)" or the four numbers
		/// alone. The x values must lie in [0, 1]. False, and out untouched,
		/// for anything else. y values outside [0, 1] are accepted, but a
		/// transition's weight is clamped to [0, 1], so a curve never
		/// overshoots, and turning a transition back assumes a curve that
		/// only rises: one that dips may jump when reversed.
		static bool parse(const std::string& text, Easing& out);
	};

	/// A control moving from one visual state to another over a duration:
	/// what to draw and how much of each. States are the control's own
	/// numbers. Interrupted, it carries on from what is on screen: turned
	/// back to where it came from, it retraces its way; sent somewhere else,
	/// it starts from the nearer of the two states it was between.
	class StateTransition
	{
	public:
		StateTransition() {}

		/// Seconds; 0 switches at once.
		void setDuration(float seconds);
		/// Reads a duration as written in XML: a number of seconds in
		/// [0, 60), nothing after it but spaces. False, and out untouched,
		/// for anything else.
		static bool parseDuration(const char* text, float& out);
		float getDuration() const { return m_duration; }
		void setEasing(const Easing& easing) { m_easing = easing; }
		const Easing& getEasing() const { return m_easing; }

		/// The target is now 'to'; 'current' is the state the control was
		/// in before (used when nothing is running). True when the change
		/// is animated: the caller then ticks advance() until it is false.
		bool change(int current, int to);
		/// Moves the time on. False once the transition has finished.
		bool advance(float delta);
		/// Jumps to the end.
		void finish();

		bool isRunning() const { return m_progress < 1.f; }
		/// The state drawn underneath and the one coming in...
		int from() const { return m_from; }
		int to() const { return m_to; }
		/// ...and how much of 'to' shows, in [0, 1], eased.
		float weight() const;

	private:
		float m_duration = 0.f;
		Easing m_easing;
		int m_from = 0;
		int m_to = 0;
		float m_progress = 1.f;	// time passed, as a share of the duration
	};
}
