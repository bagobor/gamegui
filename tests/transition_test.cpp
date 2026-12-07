// State transitions: the easing curves and their parser, StateTransition's
// timing and how it turns back, then a button on the Material skin drawn on
// the null device while it moves from Normal to Hovered, and every other
// control that animates a change of look. Argument: the bin/data directory.

#include "guilib.h"
#include "src/button.h"
#include "src/checkbox.h"
#include "src/editbox.h"
#include "src/transition.h"
#include "test_support.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	bool near(float a, float b, float eps = 1e-3f)
	{
		return std::fabs(a - b) <= eps;
	}

	void test_easing()
	{
		const gui::Easing lin = gui::Easing::linear();
		CHECK(near(lin(0.25f), 0.25f) && near(lin(0.75f), 0.75f), "linear is the identity");
		{
			// to the last bit: a linear curve costs no search
			const float times[] = { 0.001f, 0.1f, 0.25f, 1.f / 3.f, 0.5f, 0.7f, 0.9f, 0.999f };
			const gui::Easing diagonal(0.3f, 0.3f, 0.6f, 0.6f);
			bool exact = true;
			for (float t : times)
				if (lin(t) != t || gui::Easing()(t) != t || diagonal(t) != t)
					exact = false;
			CHECK(exact, "a Bezier with its control points on the diagonal returns the time itself");
			CHECK(lin.inverse(0.3f) == 0.3f && diagonal.inverse(0.7f) == 0.7f, "and so does its inverse");
		}

		const gui::Easing std_ = gui::Easing::standard();
		CHECK(std_(0.f) == 0.f && std_(1.f) == 1.f, "standard runs from 0 to 1");
		CHECK(std_(-1.f) == 0.f && std_(2.f) == 1.f, "time outside [0, 1] is clamped");
		CHECK(std_(0.5f) > 0.75f, "standard is fast to start");
		bool rises = true;
		float last = 0.f;
		for (int i = 1; i <= 100; ++i)
		{
			const float v = std_(i / 100.f);
			rises = rises && v >= last;
			last = v;
		}
		CHECK(rises, "standard only rises");
		bool inverts = true;
		for (float p : { 0.1f, 0.3f, 0.5f, 0.8f })
			inverts = inverts && near(std_.inverse(std_(p)), p);
		CHECK(inverts, "inverse undoes the curve");

		gui::Easing e;
		CHECK(gui::Easing::parse("  Ease-In-Out ", e) && near(e.x1, 0.42f) && near(e.x2, 0.58f), "parses a name");
		CHECK(gui::Easing::parse("cubic-bezier(0.1, 0.2, 0.3, 0.4)", e) && near(e.y2, 0.4f), "parses cubic-bezier()");
		CHECK(gui::Easing::parse("0.3 -0.5 0.7 1.5", e) && near(e.y1, -0.5f) && near(e.y2, 1.5f), "parses four numbers");
		const gui::Easing before = e;
		CHECK(!gui::Easing::parse("", e), "rejects nothing");
		CHECK(!gui::Easing::parse("bouncy", e), "rejects an unknown name");
		CHECK(!gui::Easing::parse("1.5 0 0.5 1", e), "rejects x outside [0, 1]");
		CHECK(!gui::Easing::parse("0.1 0.2 0.3", e), "rejects three numbers");
		CHECK(!gui::Easing::parse("0.1 0.2 0.3 0.4 0.5", e), "rejects five numbers");
		CHECK(!gui::Easing::parse("cubic-bezier(0.1, 0.2, 0.3, 0.4", e), "rejects an open bracket");

		float d = -1.f;
		CHECK(gui::StateTransition::parseDuration("0.15 ", d) && near(d, 0.15f), "reads a duration");
		CHECK(gui::StateTransition::parseDuration("0", d) && d == 0.f, "reads 0");
		d = 7.f;
		CHECK(!gui::StateTransition::parseDuration("0.15s", d) && !gui::StateTransition::parseDuration("150", d)
			&& !gui::StateTransition::parseDuration("-1", d) && !gui::StateTransition::parseDuration("", d)
			&& !gui::StateTransition::parseDuration("nan", d) && d == 7.f, "rejects units, minutes, negatives and nothing");
		CHECK(e.x1 == before.x1 && e.y1 == before.y1 && e.x2 == before.x2 && e.y2 == before.y2, "a rejected easing leaves the old one");
	}

	float halfWay(float t) { return t * 0.5f; }

	void test_easing_shapes()
	{
		typedef gui::Easing E;
		const char* shapes[] = { "sine", "quad", "cubic", "quart", "quint", "expo", "circ", "back", "elastic", "bounce", "spring" };
		const char* directions[] = { "in", "out", "in-out", "out-in" };
		for (int s = 0; s < 11; ++s)
		{
			E curve[4];
			for (int d = 0; d < 4; ++d)
			{
				const std::string name = std::string(shapes[s]) + "-" + directions[d];
				E e;
				if (!CHECK(E::parse(name, e), (name + " parses").c_str()))
					return;
				CHECK(e.type == E::Shaped && e.shape == (E::Shape)s && e.direction == (E::Direction)d, (name + " is that shape and direction").c_str());
				CHECK(e == E::shaped((E::Shape)s, (E::Direction)d), (name + " equals shaped()").c_str());
				CHECK(e(0.f) == 0.f && near(e(1.f), 1.f), (name + " runs from 0 to 1").c_str());
				CHECK(e(-1.f) == e(0.f) && e(2.f) == e(1.f), (name + " clamps time outside [0, 1]").c_str());
				curve[d] = e;
			}
			const E& in = curve[0], & out = curve[1], & inOut = curve[2], & outIn = curve[3];
			bool mirrors = true;
			for (float t : { 0.2f, 0.5f, 0.9f })
				mirrors = mirrors && near(out(t), 1.f - in(1.f - t));
			CHECK(mirrors, (std::string(shapes[s]) + ": out mirrors in").c_str());
			CHECK(near(inOut(0.5f), 0.5f) && near(outIn(0.5f), 0.5f), (std::string(shapes[s]) + ": both halves meet half way").c_str());
			CHECK(near(inOut(0.25f), 0.5f * in(0.5f)) && near(inOut(0.75f), 0.5f + 0.5f * out(0.5f)), (std::string(shapes[s]) + ": in-out is in, then out").c_str());
			CHECK(near(outIn(0.25f), 0.5f * out(0.5f)) && near(outIn(0.75f), 0.5f + 0.5f * in(0.5f)), (std::string(shapes[s]) + ": out-in is out, then in").c_str());
		}

		CHECK(E::shaped(E::Quad, E::In)(0.5f) == 0.25f, "quad-in is the square");
		CHECK(E::shaped(E::Cubic, E::Out)(0.5f) == 0.875f, "cubic-out is the mirrored cube");
		CHECK(near(E::shaped(E::Sine, E::Out)(0.5f), 0.70711f) && near(E::shaped(E::Quart, E::In)(0.5f), 0.0625f)
			&& near(E::shaped(E::Quint, E::In)(0.5f), 0.03125f) && near(E::shaped(E::Expo, E::Out)(0.5f), 0.96875f)
			&& near(E::shaped(E::Circ, E::Out)(0.5f), 0.86603f), "the smooth shapes give Penner's values");
		CHECK(near(E::shaped(E::Back, E::Out)(0.5f), 1.08770f) && near(E::shaped(E::Bounce, E::Out)(0.5f), 0.765625f)
			&& near(E::shaped(E::Elastic, E::Out)(0.5f), 1.015625f)
			&& near(E::shaped(E::Spring, E::Out)(0.25f), 1.f - std::exp(-1.75f) * std::cos(3.14159265f) * 0.75f), "and so do the lively ones");

		float backTop = 0.f, elasticTop = 0.f, springTop = 0.f, bounceLow = 1.f, bounceTop = 0.f;
		for (int i = 0; i <= 100; ++i)
		{
			const float t = i / 100.f;
			backTop = std::max(backTop, E::shaped(E::Back, E::Out)(t));
			elasticTop = std::max(elasticTop, E::shaped(E::Elastic, E::Out)(t));
			springTop = std::max(springTop, E::shaped(E::Spring, E::Out)(t));
			bounceLow = std::min(bounceLow, E::shaped(E::Bounce, E::Out)(t));
			bounceTop = std::max(bounceTop, E::shaped(E::Bounce, E::Out)(t));
		}
		CHECK(backTop > 1.05f && elasticTop > 1.05f && springTop > 1.05f, "back, elastic and spring pass the end");
		CHECK(bounceLow >= 0.f && bounceTop <= 1.f, "bounce stays between the ends");

		const E four = E::steps(4);
		CHECK(four.type == E::Steps && four.stepCount == 4, "steps(4) is four steps");
		CHECK(four(0.24f) == 0.f && four(0.25f) == 0.25f && four(0.99f) == 0.75f && four(1.f) == 1.f, "it holds each step until the next");
		CHECK(four(-1.f) == 0.f && four(2.f) == 1.f, "and clamps time");
		CHECK(E::steps(0).stepCount == 1 && E::steps(5000).stepCount == 1000, "a step count stays in 1..1000");

		E e;
		CHECK(E::parse("steps(4)", e) && e == four, "parses steps(4)");
		CHECK(E::parse(" Steps( 12 ) ", e) && e == E::steps(12), "in any case, with spaces");
		CHECK(E::parse("steps(1)", e) && e(0.99f) == 0.f && e(1.f) == 1.f, "one step jumps at the end");
		CHECK(E::parse("steps(1000)", e) && e.stepCount == 1000, "takes a thousand steps");
		CHECK(E::parse("overshoot", e) && e == E::shaped(E::Back, E::Out), "overshoot is back-out");
		CHECK(E::parse("Elastic-In-Out", e) && e == E::shaped(E::Elastic, E::InOut), "shape names read in any case");
		const E before = e;
		CHECK(!E::parse("steps(0)", e) && !E::parse("steps(1001)", e) && !E::parse("steps(-3)", e) && !E::parse("steps()", e)
			&& !E::parse("steps(2.5)", e) && !E::parse("steps(4", e) && !E::parse("steps(4) x", e) && !E::parse("steps 4", e), "rejects a step count that is not 1..1000");
		CHECK(!E::parse("quad-sideways", e) && !E::parse("-out", e) && !E::parse("quad", e) && !E::parse("quad-", e)
			&& !E::parse("quad-in-", e) && !E::parse("wobble-in", e) && !E::parse("quad-in-out-in", e), "rejects a shape or a direction it does not know");
		CHECK(e == before, "a rejected easing leaves the old one");

		CHECK(E::standard().monotonic() && E::linear().monotonic() && four.monotonic(), "a Bezier inside the square and steps only rise");
		CHECK(E::shaped(E::Sine, E::InOut).monotonic() && E::shaped(E::Quad, E::In).monotonic() && E::shaped(E::Cubic, E::OutIn).monotonic()
			&& E::shaped(E::Quart, E::Out).monotonic() && E::shaped(E::Quint, E::In).monotonic() && E::shaped(E::Expo, E::InOut).monotonic()
			&& E::shaped(E::Circ, E::Out).monotonic(), "the smooth shapes only rise");
		CHECK(!E::shaped(E::Back, E::Out).monotonic() && !E::shaped(E::Elastic, E::In).monotonic() && !E::shaped(E::Bounce, E::Out).monotonic()
			&& !E::shaped(E::Spring, E::InOut).monotonic(), "back, elastic, bounce and spring do not");
		CHECK(!E(0.3f, -0.5f, 0.7f, 1.5f).monotonic() && !E(0.3f, 0.f, 0.7f, 1.2f).monotonic(), "nor a Bezier whose y leaves [0, 1]");
		bool rises = true;
		for (int s = 0; s < 7; ++s)
			for (int d = 0; d < 4; ++d)
			{
				const E c = E::shaped((E::Shape)s, (E::Direction)d);
				float last = 0.f;
				for (int i = 1; i <= 200; ++i)
				{
					const float v = c(i / 200.f);
					rises = rises && v >= last;
					last = v;
				}
			}
		CHECK(rises, "a curve that says it only rises does");

		const E cio = E::shaped(E::Cubic, E::InOut);
		CHECK(near(cio.inverse(cio(0.3f)), 0.3f) && near(cio.inverse(cio(0.8f)), 0.8f), "inverse undoes a curve that only rises");
		CHECK(E::shaped(E::Back, E::Out).inverse(0.4f) == 0.4f && E::shaped(E::Bounce, E::In).inverse(0.7f) == 0.7f, "and hands back its argument for one that does not");

		const E fn = E::custom(&halfWay);
		CHECK(fn.type == E::Function && fn(0.5f) == 0.25f && fn(1.f) == 0.5f && fn(3.f) == 0.5f && fn(-3.f) == 0.f, "a C++ function is called with clamped time");
		CHECK(!fn.monotonic() && fn.inverse(0.4f) == 0.4f, "and is not taken to rise");
		CHECK(E::custom(nullptr) == E::linear() && near(E::custom(nullptr)(0.3f), 0.3f), "no function is linear");

		CHECK(E::linear() == E() && E::standard() != E::linear() && E::steps(3) != E::steps(4) && E::steps(3) == E::steps(3)
			&& E::shaped(E::Quad, E::In) != E::shaped(E::Quad, E::Out) && E::shaped(E::Quad, E::In) != E::shaped(E::Cubic, E::In)
			&& fn == E::custom(&halfWay) && fn != E::linear() && E::steps(1) != E::linear(), "two easings are equal when they are the same curve");
		CHECK(sizeof(E) <= 32, "an easing stays small: every window holds one");
		CHECK(sizeof(gui::StateTransition) <= 48, "and so does the transition that holds it");
	}

	enum { A, B, C };

	void test_state_transition()
	{
		gui::StateTransition t;
		CHECK(!t.change(A, B) && !t.isRunning() && t.to() == B && t.weight() == 1.f, "no duration switches at once");

		t.setDuration(0.2f);
		t.setEasing(gui::Easing::linear());
		CHECK(!t.change(B, B), "no change, nothing to animate");
		CHECK(t.change(B, A) && t.isRunning() && t.from() == B && t.to() == A && t.weight() == 0.f, "a change starts from the old state");
		CHECK(t.advance(0.05f) && near(t.weight(), 0.25f), "a quarter of the time, a quarter of the way");
		CHECK(t.advance(0.f) && near(t.weight(), 0.25f), "no time, no way");

		// turned back at a quarter: three quarters of B show, and the time
		// left is what was spent
		CHECK(t.change(A, B) && t.from() == A && t.to() == B && near(t.weight(), 0.75f), "turning back keeps what is on screen");
		CHECK(t.advance(0.04f) && near(t.weight(), 0.95f), "it goes on");
		CHECK(!t.advance(0.01f) && !t.isRunning() && t.from() == B && t.weight() == 1.f, "and arrives after the time it had spent");

		// sent elsewhere: it starts from the nearer state
		t.change(B, A);
		t.advance(0.15f);
		CHECK(t.change(A, C) && t.from() == A && t.to() == C && t.weight() == 0.f, "redirected past halfway, from the state it was nearer");
		t.advance(0.02f);
		CHECK(t.change(C, B) && t.from() == A && t.to() == B, "redirected early, from the state it came from");

		t.setDuration(0.f);
		CHECK(!t.isRunning() && t.weight() == 1.f, "removing the duration finishes it");

		// an eased reversal keeps what is on screen too
		t.setDuration(0.2f);
		t.setEasing(gui::Easing::standard());
		t.change(A, B);
		t.advance(0.03f);
		const float w = t.weight();
		t.change(B, A);
		CHECK(near(t.weight(), 1.f - w, 2e-3f), "an eased reversal starts where it was");
	}

	// ---------------------------------------------------------------------
	// A button drawn on the null device

	std::string g_root;

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;

		Fixture()
			: fs(std::make_shared<DiskFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		gui::Button* button(const char* name)
		{
			if (!system.find(name) && !CHECK(system.loadXml("guitest/transition/buttons.xml") != nullptr, "loads the buttons"))
				return nullptr;
			gui::Button* b = dynamic_cast<gui::Button*>(system.find(name));
			CHECK(b != nullptr, "finds a button");
			return b;
		}

		void frame(float dt)
		{
			system.tick(dt);
			system.draw();
			system.render();
		}
	};

	float alpha(unsigned long argb)
	{
		return ((argb >> 24) & 0xff) / 255.f;
	}

	// the quads of the last frame in the colour of the Material state layer
	// (#202020, "on surface"), and the largest alpha among them
	size_t stateLayerQuads(const NullDevice& d, float& maxAlpha)
	{
		size_t n = 0;
		maxAlpha = 0.f;
		for (const gui::QuadInfo& q : d.drawn)
		{
			const unsigned long r = (q.topLeftCol >> 16) & 0xff;
			const unsigned long g = (q.topLeftCol >> 8) & 0xff;
			const unsigned long bl = q.topLeftCol & 0xff;
			if (q.sdfEdge > 0.f && r >= 0x1f && r <= 0x20 && g == r && bl == r)
			{
				++n;
				if (alpha(q.topLeftCol) > maxAlpha)
					maxAlpha = alpha(q.topLeftCol);
			}
		}
		return n;
	}

	void test_button()
	{
		Fixture f;
		CHECK(near(f.system.getWindowManager().getTransitionDuration(), 0.15f), "the default scheme sets a transition");

		gui::Button* b = f.button("Btn");
		if (!b)
			return;
		CHECK(near(b->getTransition(), 0.15f), "a button takes the scheme's transition");
		gui::Button* own = f.button("Own");
		CHECK(own && near(own->getTransition(), 0.5f), "<States transition> overrides it");
		CHECK(own && own->getTransitionEasing().x1 == 0.f && own->getTransitionEasing().y2 == 1.f && own->getTransitionEasing().x2 == 1.f, "<States easing> too");

		f.frame(0.f);
		float a = 0.f;
		CHECK(stateLayerQuads(f.device, a) == 0, "at rest, no state layer");

		b->onMouseEnter();
		CHECK(b->getState() == gui::Button::Hovered && b->isTransitioning(), "hovering starts a transition");
		f.frame(0.f);
		CHECK(stateLayerQuads(f.device, a) == 0 || a < 0.005f, "at its start, still the normal look");

		f.frame(0.05f);
		const size_t layer = stateLayerQuads(f.device, a);
		CHECK(layer > 0 && a > 0.005f && a < 0.08f, "part way, the state layer is fading in");
		const float partWay = a;

		f.frame(0.2f);
		CHECK(!b->isTransitioning(), "it finishes");
		stateLayerQuads(f.device, a);
		CHECK(near(a, 0.08f, 0.01f) && a > partWay, "finished, the hovered look");

		// turned back half way: it fades out from where it was
		b->onMouseLeave();
		f.frame(0.03f);
		const float leaving = stateLayerQuads(f.device, a) ? a : 0.f;
		b->onMouseEnter();
		f.frame(0.f);
		stateLayerQuads(f.device, a);
		CHECK(near(a, leaving, 0.01f), "turning back does not jump");

		// no transition: the state shows at once
		b->setTransition(0.f);
		CHECK(!b->isTransitioning(), "removing the transition finishes it");
		b->onMouseLeave();
		CHECK(!b->isTransitioning(), "without a transition nothing animates");
		f.frame(0.f);
		CHECK(stateLayerQuads(f.device, a) == 0, "and the normal look shows at once");

		CHECK(!b->setTransitionEasing("wobbly") && b->setTransitionEasing("ease-out"), "easing from a script");
	}

	// What a frame drew, quad by quad: where, in which colours, from which
	// part of the texture.
	std::vector<float> frameSignature(const NullDevice& d)
	{
		std::vector<float> s;
		for (const gui::QuadInfo& q : d.drawn)
		{
			for (const auto& p : q.positions)
			{
				s.push_back(p.x);
				s.push_back(p.y);
			}
			s.push_back((float)q.topLeftCol);
			s.push_back((float)q.topRightCol);
			s.push_back((float)q.bottomLeftCol);
			s.push_back((float)q.bottomRightCol);
			s.push_back(q.sdfEdge);
			s.push_back(q.texPosition.m_left);
			s.push_back(q.texPosition.m_top);
		}
		return s;
	}

	// One control through a change of look and back: 'change' moves it to
	// the new look, 'undo' to the old one. 'sameStart': nothing but the
	// animated look changes with it (an edit box's caret shows at once).
	void checkControl(const char* name, const std::function<void(gui::WindowBase&)>& change, const std::function<void(gui::WindowBase&)>& undo, bool sameStart = true)
	{
		Fixture f;
		if (!CHECK(f.system.loadXml("guitest/transition/controls.xml") != nullptr, "loads the controls"))
			return;
		gui::WindowBase* w = f.system.find(name);
		if (!CHECK(w != nullptr, (std::string("finds ") + name).c_str()))
			return;
		const std::string n = std::string(name) + ": ";

		f.frame(0.f);
		const std::vector<float> rest = frameSignature(f.device);
		CHECK(near(w->getTransition(), 0.15f), (n + "takes the scheme's transition").c_str());

		change(*w);
		f.frame(0.f);
		CHECK(w->isTransitioning(), (n + "a change of look starts a transition").c_str());
		if (sameStart)
			CHECK(frameSignature(f.device) == rest, (n + "at its start, the old look").c_str());

		f.frame(0.05f);
		const std::vector<float> mid = frameSignature(f.device);
		CHECK(w->isTransitioning() && mid != rest, (n + "part way, the look is changing").c_str());

		f.frame(1.f);
		f.frame(0.f);
		const std::vector<float> end = frameSignature(f.device);
		CHECK(!w->isTransitioning() && end != rest && end != mid, (n + "it finishes on the new look").c_str());

		// without a transition both looks show at once
		w->setTransition(0.f);
		undo(*w);
		f.frame(0.f);
		CHECK(!w->isTransitioning() && frameSignature(f.device) == rest, (n + "without a transition, the old look at once").c_str());
		change(*w);
		f.frame(0.f);
		CHECK(!w->isTransitioning() && frameSignature(f.device) == end, (n + "and the new one").c_str());
	}

	void test_controls()
	{
		auto hover = [](gui::WindowBase& w) { w.onMouseEnter(); };
		auto leave = [](gui::WindowBase& w) { w.onMouseLeave(); };
		checkControl("Chk", [](gui::WindowBase& w) { static_cast<gui::Checkbox&>(w).setChecked(true); },
			[](gui::WindowBase& w) { static_cast<gui::Checkbox&>(w).setChecked(false); });
		checkControl("Chk", hover, leave);
		checkControl("Edit", [](gui::WindowBase& w) { w.setInputFocus(true); }, [](gui::WindowBase& w) { w.resetInputFocus(); }, false);
		checkControl("Keys", [](gui::WindowBase& w) { w.setInputFocus(true); }, [](gui::WindowBase& w) { w.resetInputFocus(); });
		checkControl("Img", hover, leave);
		checkControl("Thumb", hover, leave);
		// the selected tab's look, text colour and indicator ease to the next tab
		checkControl("Tabs", [](gui::WindowBase& w) { static_cast<gui::TabContainer&>(w).setSelected(1); },
			[](gui::WindowBase& w) { static_cast<gui::TabContainer&>(w).setSelected(0); });

		// a window with one look never animates
		Fixture f;
		f.system.loadXml("guitest/transition/buttons.xml");
		gui::WindowBase* root = f.system.find("Btn") ? const_cast<gui::WindowBase*>(f.system.find("Btn")->getParent()) : nullptr;
		if (root)
		{
			f.frame(0.f);
			root->onMouseEnter();
			f.frame(0.f);
			CHECK(!root->isTransitioning(), "a plain window does not animate");
		}

		// a change made while the control is off screen is not replayed
		// when it shows again: neither hidden itself, nor under a hidden parent
		for (int parent = 0; parent < 2; ++parent)
		{
			Fixture h;
			if (!CHECK(h.system.loadXml("guitest/transition/controls.xml") != nullptr, "loads the controls"))
				return;
			gui::Checkbox* chk = dynamic_cast<gui::Checkbox*>(h.system.find("Chk"));
			if (!CHECK(chk != nullptr, "finds the checkbox"))
				return;
			gui::WindowBase* hidden = parent ? const_cast<gui::WindowBase*>(chk->getParent()) : chk;
			h.frame(0.f);
			chk->setChecked(true);
			h.frame(1.f);
			h.frame(0.f);
			const std::vector<float> checkedLook = frameSignature(h.device);
			chk->setChecked(false);
			h.frame(1.f);
			h.frame(0.f);

			hidden->setVisible(false);
			h.frame(0.f);
			chk->setChecked(true);
			h.frame(0.f);
			hidden->setVisible(true);
			h.frame(0.f);
			CHECK(!chk->isTransitioning() && frameSignature(h.device) == checkedLook,
				parent ? "shown again with its parent, the new look at once" : "shown again, the new look at once");
		}
	}

	// A script's On_Tick and the button's own animation share the tick:
	// one ending must not stop the other.
	void test_ticks_shared()
	{
		Fixture f;
		gui::Button* b = f.button("Btn");
		if (!b)
			return;
		b->setText("");
		b->addScriptEventHandler("On_Tick", "this.text = this.text .. 't'");

		// an animation alone sends no On_Tick
		b->onMouseEnter();
		for (int i = 0; i < 3; ++i)
			f.frame(0.02f);
		CHECK(b->getText().empty(), "an animation does not send On_Tick");

		b->startTick();
		for (int i = 0; i < 20; ++i)
			f.frame(0.02f);
		CHECK(!b->isTransitioning(), "the animation ends");
		const size_t ticks = b->getText().size();
		CHECK(ticks == 20, "On_Tick runs each frame while started");
		f.frame(0.02f);
		CHECK(b->getText().size() == ticks + 1, "the animation ending leaves On_Tick running");

		// stopping On_Tick in the middle of an animation leaves the animation
		b->onMouseLeave();
		b->stopTick();
		f.frame(0.02f);
		f.frame(0.02f);
		CHECK(b->getText().size() == ticks + 1, "stopTick stops On_Tick");
		CHECK(b->isTransitioning(), "but not the animation");
		for (int i = 0; i < 10; ++i)
			f.frame(0.02f);
		CHECK(!b->isTransitioning(), "which still finishes");
	}

	// The classic scheme's bitmap skin cross-fades.
	void test_bitmap_crossfade()
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs = std::make_shared<DiskFilesystem>(g_root);
		gui::Renderer renderer(device, fs);
		gui::System system(renderer, "classic", nullptr, log);

		if (!CHECK(system.loadXml("guitest/transition/buttons.xml") != nullptr, "classic: loads the buttons"))
			return;
		gui::Button* b = dynamic_cast<gui::Button*>(system.find("Btn"));
		if (!CHECK(b != nullptr, "classic: finds the button"))
			return;
		system.find("Own")->setVisible(false);
		system.draw();
		system.render();
		const size_t rest = device.drawn.size();
		CHECK(rest > 0, "a classic button draws");

		b->onMouseEnter();
		system.tick(0.06f);
		system.draw();
		system.render();
		CHECK(device.drawn.size() == 2 * rest, "part way, both states draw");

		system.tick(1.f);
		system.draw();
		system.render();
		CHECK(device.drawn.size() == rest && !b->isTransitioning(), "then the hovered state alone");
		CHECK(log.errors.empty(), "classic: no errors logged");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: transition_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_easing();
	test_easing_shapes();
	test_state_transition();
	test_button();
	test_ticks_shared();
	test_bitmap_crossfade();
	test_controls();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
