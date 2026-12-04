#pragma once

#include <string>

namespace gui
{
	/// A timing curve: it maps the share of an animation's time that has
	/// passed to the share of the way it has come. Four kinds:
	///  - Bezier: a cubic Bezier from (0, 0) to (1, 1) through the control
	///    points (x1, y1) and (x2, y2), as CSS's cubic-bezier() takes them;
	///  - Steps: stepCount equal jumps, the last at the end;
	///  - Shaped: one of Robert Penner's curves, or a spring, in one of
	///    four directions;
	///  - Function: a C++ function.
	/// The Bezier fields mean something for a Bezier only, and so on.
	struct Easing
	{
		enum Type : unsigned char { Bezier, Steps, Function, Shaped };
		enum Shape : unsigned char { Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic, Bounce, Spring };
		/// In starts slow, Out ends slow, InOut does both; OutIn is fast
		/// at both ends and slow in the middle.
		enum Direction : unsigned char { In, Out, InOut, OutIn };

		float x1 = 0.f, y1 = 0.f, x2 = 1.f, y2 = 1.f;
		float (*function)(float) = nullptr;
		int stepCount = 1;
		Type type = Bezier;
		Shape shape = Sine;
		Direction direction = In;

		Easing() {}
		Easing(float ax1, float ay1, float ax2, float ay2) : x1(ax1), y1(ay1), x2(ax2), y2(ay2) {}

		static Easing linear() { return Easing(0.f, 0.f, 1.f, 1.f); }
		/// Material 3's standard curve: quick to start, slow to settle.
		static Easing standard() { return Easing(0.2f, 0.f, 0.f, 1.f); }
		/// n equal jumps: floor(p * n) / n, and 1 at the end. n is kept
		/// in 1..1000.
		static Easing steps(int n);
		static Easing shaped(Shape s, Direction d);
		/// f maps [0, 1] to the way come; it is called with time clamped to
		/// [0, 1]. Without a function the easing is linear.
		static Easing custom(float (*f)(float));

		/// The way come at time p. p is clamped to [0, 1]; the result of
		/// Back, Elastic and Spring, of a Bezier with y outside [0, 1] and
		/// of a function may leave [0, 1].
		float operator()(float p) const;
		/// The time at which the way come is v: the inverse, for a curve that
		/// only rises. For a curve that is not monotonic() it returns v.
		float inverse(float v) const;
		/// True when the curve never falls. False for Back, Elastic, Bounce,
		/// Spring, a function, and a Bezier whose y control values leave
		/// [0, 1].
		bool monotonic() const;

		/// The same kind and the same curve.
		bool operator==(const Easing& o) const;
		bool operator!=(const Easing& o) const { return !operator==(o); }

		/// Reads a name (linear, standard, ease, ease-in, ease-out,
		/// ease-in-out, overshoot), "<shape>-<direction>" (quad-out,
		/// elastic-in-out: the shapes are sine, quad, cubic, quart, quint,
		/// expo, circ, back, elastic, bounce and spring, the directions in,
		/// out, in-out and out-in), "steps(n)" with n in 1..1000,
		/// "cubic-bezier(x1, y1, x2, y2)" or the four numbers alone. Letter
		/// case does not matter. The x values of a Bezier must lie in
		/// [0, 1]. False, and out untouched, for anything else. A curve that
		/// leaves [0, 1] is accepted, but a transition's weight is clamped
		/// to [0, 1], so a state transition never overshoots, and turning
		/// one back assumes a curve that only rises: one that dips may jump
		/// when reversed.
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
		// the easing first: it is aligned to a pointer, and every window
		// holds one of these
		Easing m_easing;
		float m_duration = 0.f;
		int m_from = 0;
		int m_to = 0;
		float m_progress = 1.f;	// time passed, as a share of the duration
	};
}
