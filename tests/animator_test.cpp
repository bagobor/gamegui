// The animator: keyframe tracks that drive registered properties through
// their setters, with handles, repeats, delays and the three ways to stop.
// Argument: the bin/data directory.

#include "guilib.h"
#include "test_support.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;

	bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

	// the data directory, with layouts of the test's own
	struct ProbeFilesystem : DiskFilesystem
	{
		using DiskFilesystem::DiskFilesystem;

		std::string load_text(const std::string& filename) override
		{
			if (filename == "probe/pulse.xml")
				return "<?xml version=\"1.0\" ?>\n"
					"<Panel name=\"Pulse\">\n"
					"<Properties><Area>0 0 50 50</Area></Properties>\n"
					"<Events><On_AnimationEnd>if eventArgs.animation == \"pulse\" and eventArgs.finished then this.enabled = false end</On_AnimationEnd></Events>\n"
					"</Panel>\n";
			if (filename.compare(0, 6, "probe/") == 0)
				return std::string();
			return DiskFilesystem::load_text(filename);
		}
	};

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;

		Fixture()
			: fs(std::make_shared<ProbeFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
			log.quiet = true;
			renderer.setOriginalSize(gui::Size(1024.f, 768.f));
		}

		template <typename T>
		T* make(const char* type, const char* name, const gui::Rect& area, gui::WindowBase* parent = nullptr)
		{
			T* w = dynamic_cast<T*>(system.createWindow(parent ? parent : &system.getRootWindow(), name, type));
			if (CHECK(w != nullptr, "makes a window by type"))
				w->setArea(area);
			return w;
		}

		ProbeWindow* probe(const char* name, gui::WindowBase* parent = nullptr)
		{
			std::shared_ptr<ProbeWindow> w = std::make_shared<ProbeWindow>(system, name);
			(parent ? parent : &system.getRootWindow())->add(w);
			return w.get();
		}

		void destroy(gui::WindowBase* w)
		{
			gui::window_ptr keep = w->ptr();
			w->getParentConst()->remove(keep);
		}
	};

	const gui::Color black(0.f, 0.f, 0.f, 1.f);
	const gui::Color white(1.f, 1.f, 1.f, 1.f);

	gui::StyleValue value(const gui::Color& c) { return gui::StyleValue::of(c); }
	float red(gui::WindowBase* w) { return w->getBackColor().getRed(); }

	void test_tracks()
	{
		Fixture f;
		gui::System& sys = f.system;
		gui::PropertyTable& table = gui::PropertyTable::instance();
		gui::Panel* p = f.make<gui::Panel>("Panel", "p", gui::Rect(10.f, 10.f, 110.f, 60.f));
		ProbeWindow* probe = f.probe("probe");
		if (!p) return;
		const gui::PropId back = table.find(*p, "Backcolor");
		const gui::PropId level = table.find(*probe, "Level");
		gui::Animator& a = sys.animator();
		const gui::Easing linear = gui::Easing::linear();

		CHECK(back != gui::InvalidProp && level != gui::InvalidProp, "the properties have ids");
		CHECK(!a.hasTracks(), "idle at the start");
		p->setBackColor(black);
		gui::AnimHandle h = a.animateTo(*p, back, value(white), 1.f, linear);
		CHECK(h && a.hasTracks() && a.isRunning(h), "a track runs");
		CHECK(a.stats().tracks == 1, "the statistics count it");
		a.step(0.25f);
		CHECK(near(red(p), 0.25f), "a quarter of the way after a quarter of the time");
		a.step(1.f);
		CHECK(red(p) == 1.f && !a.isRunning(h) && !a.hasTracks(), "ends on the end value and leaves no track");
		CHECK(a.stats().tracks == 0, "the statistics see it go");

		// delay
		{
			gui::AnimOptions o;
			o.delay = 0.5f;
			probe->level = 0.f;
			probe->levelSets = 0;
			a.animateTo(*probe, level, gui::StyleValue::of(10.f), 1.f, linear, o);
			a.step(0.4f);
			CHECK(probe->levelSets == 0 && probe->level == 0.f, "no write before the delay is over");
			a.step(0.6f);
			CHECK(near(probe->level, 5.f), "half way a second after a half second delay");
			a.cancelAll(*probe);
			CHECK(!a.hasTracks(), "cancelAll leaves no track");
		}

		// repeats and reverse
		{
			gui::AnimOptions o;
			o.repeats = 2;
			o.reverse = true;
			p->setBackColor(black);
			gui::AnimHandle r = a.animateTo(*p, back, value(white), 1.f, linear, o);
			a.step(0.5f);
			CHECK(near(red(p), 0.5f), "the first run goes forwards");
			a.step(1.f);
			CHECK(near(red(p), 0.5f) && a.isRunning(r), "the second run comes back");
			a.step(0.5f);
			CHECK(red(p) == 0.f && !a.isRunning(r), "back at the start value at the end of two runs");
		}

		// forever needs a duration
		{
			gui::AnimOptions o;
			o.repeats = 0;
			const size_t warnings = f.log.warnings.size();
			gui::AnimHandle none = a.animateTo(*p, back, value(white), 0.f, linear, o);
			CHECK(!none && !a.hasTracks(), "a forever track with no duration is refused");
			CHECK(f.log.warnings.size() == warnings + 1, "with one warning");
		}

		// a forever track keeps running
		{
			gui::AnimOptions o;
			o.repeats = 0;
			p->setBackColor(black);
			gui::AnimHandle forever = a.animateTo(*p, back, value(white), 1.f, linear, o);
			a.step(3.25f);
			CHECK(a.isRunning(forever) && near(red(p), 0.25f), "a forever track wraps round");
			a.cancel(forever);
		}

		// keys, with a step between the first two
		{
			std::vector<gui::AnimKey> keys(3);
			keys[0].time = 0.f;  keys[0].value = value(black); keys[0].easing = gui::Easing::steps(1);
			keys[1].time = 0.5f; keys[1].value = value(white); keys[1].easing = linear;
			keys[2].time = 1.f;  keys[2].value = value(black);
			p->setBackColor(white);
			gui::AnimHandle k = a.animate(*p, back, keys);
			a.step(0.25f);
			CHECK(red(p) == 0.f, "a steps(1) key holds its value until the next key");
			a.step(0.25f);
			CHECK(red(p) == 1.f, "the value jumps at the second key's time");
			a.step(0.25f);
			CHECK(near(red(p), 0.5f), "the next span moves evenly");
			a.step(0.25f);
			CHECK(red(p) == 0.f && !a.isRunning(k), "and ends on the last key");
		}

		// a first key later than 0 starts from the value now
		{
			std::vector<gui::AnimKey> keys(1);
			keys[0].time = 1.f;
			keys[0].value = value(white);
			p->setBackColor(black);
			a.animate(*p, back, keys);
			a.step(0.5f);
			CHECK(near(red(p), 0.5f), "a first key later than 0 gets a key holding the value now");
			a.cancelAll(*p);
		}

		// End::Restore
		{
			gui::AnimOptions o;
			o.end = gui::AnimOptions::Restore;
			p->setBackColor(black);
			a.animateTo(*p, back, value(white), 1.f, linear, o);
			a.step(0.5f);
			CHECK(near(red(p), 0.5f), "a restoring track runs as any other");
			a.step(1.f);
			CHECK(red(p) == 0.f && !a.hasTracks(), "the start value is back after the end");
		}

		// a second track on the same property replaces the first
		{
			int doneFalse = 0, doneTrue = 0;
			gui::AnimOptions o;
			o.onDone = [&](bool finished) { if (finished) ++doneTrue; else ++doneFalse; };
			p->setBackColor(black);
			gui::AnimHandle first = a.animateTo(*p, back, value(white), 1.f, linear, o);
			a.step(0.5f);
			gui::AnimHandle second = a.animateTo(*p, back, value(black), 1.f, linear);
			CHECK(doneFalse == 1 && doneTrue == 0, "the replaced track's onDone(false) ran once");
			CHECK(!a.isRunning(first) && a.isRunning(second), "the old handle is stale, the new one runs");
			CHECK(a.stats().tracks == 1, "one track for one property");
			CHECK(a.find(*p, back).index == second.index && a.find(*p, back).generation == second.generation, "find returns the running track");
			a.step(0.5f);
			CHECK(near(red(p), 0.25f), "the new track starts from the half-way colour");
			a.step(1.f);
			CHECK(!a.find(*p, back), "find returns a null handle when none runs");
		}

		// cancel, finish, restore
		{
			p->setBackColor(black);
			gui::AnimHandle c = a.animateTo(*p, back, value(white), 1.f, linear);
			a.step(0.25f);
			a.cancel(c);
			CHECK(near(red(p), 0.25f) && !a.hasTracks() && !a.isRunning(c), "cancel keeps the value on screen");
			a.cancel(c);
			a.finish(c);
			a.restore(c);
			CHECK(near(red(p), 0.25f), "a stale handle does nothing");

			p->setBackColor(black);
			int done = 0;
			gui::AnimOptions o;
			o.onDone = [&](bool finished) { if (finished) ++done; };
			gui::AnimHandle fin = a.animateTo(*p, back, value(white), 1.f, linear, o);
			a.step(0.25f);
			a.finish(fin);
			CHECK(red(p) == 1.f && !a.hasTracks() && !a.isRunning(fin), "finish jumps to the end value");
			CHECK(done == 1, "and counts as finished");

			p->setBackColor(black);
			gui::AnimHandle r = a.animateTo(*p, back, value(white), 1.f, linear);
			a.step(0.25f);
			a.restore(r);
			CHECK(red(p) == 0.f && !a.hasTracks() && !a.isRunning(r), "restore returns the start value");

			gui::AnimHandle again = a.animateTo(*p, back, value(white), 1.f, linear);
			CHECK(again && !a.isRunning(r) && !a.isRunning(fin) && !a.isRunning(c), "a slot used again does not wake old handles");
			a.cancel(again);
		}

		// speed
		{
			gui::AnimOptions o;
			o.speed = 2.f;
			p->setBackColor(black);
			gui::AnimHandle s = a.animateTo(*p, back, value(white), 1.f, linear, o);
			a.step(0.25f);
			CHECK(near(red(p), 0.5f), "speed 2 runs twice as fast");
			a.step(0.25f);
			CHECK(red(p) == 1.f && !a.isRunning(s), "and is done at half the duration");
		}

		// onDone and On_AnimationEnd
		{
			int done = 0, cancelled = 0;
			gui::AnimOptions o;
			o.onDone = [&](bool finished) { if (finished) ++done; else ++cancelled; };
			p->setBackColor(black);
			a.animateTo(*p, back, value(white), 1.f, linear, o);
			a.step(0.5f);
			CHECK(done == 0, "onDone waits for the end");
			a.step(0.5f);
			a.step(0.5f);
			CHECK(done == 1 && cancelled == 0, "onDone(true) runs once at the end");

			gui::WindowBase* pulse = sys.loadXml(sys.getRootWindow(), "probe/pulse.xml");
			if (CHECK(pulse != nullptr, "loads the probe layout"))
			{
				gui::AnimOptions named;
				named.name = "other";
				a.animateTo(*pulse, table.find(*pulse, "Backcolor"), value(white), 0.1f, linear, named);
				a.step(0.2f);
				CHECK(pulse->getEnabled(), "the handler sees the animation's name");
				named.name = "pulse";
				a.animateTo(*pulse, table.find(*pulse, "Backcolor"), value(black), 0.1f, linear, named);
				a.step(0.2f);
				CHECK(!pulse->getEnabled(), "On_AnimationEnd runs with eventArgs.animation and eventArgs.finished");
			}
		}

		// the hook in System::tick
		{
			p->setBackColor(black);
			gui::AnimHandle t = a.animateTo(*p, back, value(white), 1.f, linear);
			sys.tick(0.1f);
			CHECK(near(red(p), 0.1f), "System::tick advances a track");
			a.cancel(t);
		}

		// a window that goes takes its tracks along
		{
			gui::Panel* gone = f.make<gui::Panel>("Panel", "gone", gui::Rect(0.f, 0.f, 10.f, 10.f));
			int calls = 0;
			gui::AnimOptions o;
			o.onDone = [&](bool) { ++calls; };
			gui::AnimHandle g = a.animateTo(*gone, back, value(white), 1.f, linear, o);
			gui::AnimHandle stays = a.animateTo(*p, back, value(white), 1.f, linear);
			f.destroy(gone);
			CHECK(!a.isRunning(g) && a.isRunning(stays) && a.stats().tracks == 1, "a destroyed window's tracks go with it");
			CHECK(calls == 0, "and no handler runs for a window that is going");
			a.step(0.5f);
			CHECK(a.isRunning(stays), "the other tracks step on");

			sys.reset();
			CHECK(!a.hasTracks(), "reset drops every track");
		}
	}

	float notANumber(float) { return std::nanf(""); }

	// a window whose size handler does what the test tells it
	struct HookWindow : gui::WindowBase
	{
		explicit HookWindow(gui::System& sys, const std::string& name = std::string()) : gui::WindowBase(sys, name) {}

		bool onSized(bool update = true) override
		{
			const bool handled = gui::WindowBase::onSized(update);
			++sizedCalls;
			if (sized)
			{
				const std::function<void()> run = sized;
				run();
			}
			return handled;
		}

		~HookWindow() override
		{
			if (dying) dying(*this);
		}

		std::function<void()> sized;
		// runs in the destructor, as a widget's own cleanup would
		std::function<void(HookWindow&)> dying;
		int sizedCalls = 0;
	};

	HookWindow* hook(Fixture& f, const char* name, gui::WindowBase* parent = nullptr)
	{
		std::shared_ptr<HookWindow> w = std::make_shared<HookWindow>(f.system, name);
		(parent ? parent : &f.system.getRootWindow())->add(w);
		w->setArea(gui::Rect(0.f, 0.f, 10.f, 10.f));
		w->sizedCalls = 0;
		return w.get();
	}

	void test_rules()
	{
		Fixture f;
		gui::System& sys = f.system;
		gui::PropertyTable& table = gui::PropertyTable::instance();
		gui::Animator& a = sys.animator();
		const gui::Easing linear = gui::Easing::linear();
		gui::Panel* p = f.make<gui::Panel>("Panel", "p", gui::Rect(10.f, 10.f, 110.f, 60.f));
		gui::Editbox* edit = f.make<gui::Editbox>("Editbox", "edit", gui::Rect(10.f, 100.f, 110.f, 130.f));
		ProbeWindow* probe = f.probe("probe");
		if (!p || !edit) return;

		// identity, read-only, and setters that destroy data
		{
			size_t warnings = f.log.warnings.size();
			CHECK(!a.animateTo(*p, table.find(*p, "Name"), gui::StyleValue::text(gui::ValueKind::String, "other"), 1.f), "Name does not animate");
			CHECK(f.log.warnings.size() == warnings + 1, "one warning for Name");
			warnings = f.log.warnings.size();
			CHECK(!a.animateTo(*p, table.find(*p, "Type"), gui::StyleValue::text(gui::ValueKind::Text, "Label"), 1.f), "Type is read-only");
			CHECK(f.log.warnings.size() == warnings + 1, "one warning for Type");
			warnings = f.log.warnings.size();
			CHECK(!a.animateTo(*edit, table.find(*edit, "MaxLength"), gui::StyleValue::of(3), 1.f), "MaxLength does not animate");
			CHECK(f.log.warnings.size() == warnings + 1, "one warning for MaxLength");
			warnings = f.log.warnings.size();
			CHECK(!a.animateTo(*p, gui::InvalidProp, gui::StyleValue::of(1.f), 1.f), "an invalid property is refused");
			CHECK(f.log.warnings.size() == warnings + 1, "one warning for an invalid property");
			CHECK(!a.hasTracks(), "a refused track leaves nothing behind");
		}

		// Pos and Size belong to a layout that places the window
		{
			gui::Panel* row = f.make<gui::Panel>("Panel", "row", gui::Rect(200.f, 10.f, 500.f, 110.f));
			gui::Panel* plain = f.make<gui::Panel>("Panel", "plain", gui::Rect(200.f, 200.f, 500.f, 300.f));
			if (!row || !plain) return;
			row->setLayoutDirection(gui::LayoutRow);
			gui::Panel* placed = f.make<gui::Panel>("Panel", "placed", gui::Rect(0.f, 0.f, 50.f, 50.f), row);
			gui::Panel* second = f.make<gui::Panel>("Panel", "second", gui::Rect(0.f, 0.f, 50.f, 50.f), row);
			gui::Panel* loose = f.make<gui::Panel>("Panel", "loose", gui::Rect(0.f, 0.f, 50.f, 50.f), plain);
			if (!placed || !second || !loose) return;
			sys.updateLayouts();
			const gui::PropId pos = table.find(*placed, "Pos");
			const gui::PropId size = table.find(*placed, "Size");

			const size_t warnings = f.log.warnings.size();
			CHECK(!a.animateTo(*placed, pos, gui::StyleValue::of(gui::point(30.f, 30.f)), 1.f), "Pos of a window a layout places is refused");
			CHECK(f.log.warnings.size() == warnings + 1 && f.log.warnings.back().find("Translate") != std::string::npos, "and the warning names Translate");
			CHECK(!a.animateTo(*placed, size, gui::StyleValue::of(gui::Size(30.f, 30.f)), 1.f), "Size of such a window is refused too");

			gui::AnimHandle moving = a.animateTo(*loose, pos, gui::StyleValue::of(gui::point(40.f, 20.f)), 1.f, linear);
			CHECK(moving && a.isRunning(moving), "Pos of a window no layout places runs");
			a.step(0.5f);
			CHECK(near(loose->getPosition().x, 20.f) && near(loose->getPosition().y, 10.f), "and moves the window");
			a.cancel(moving);

			// a layout input animates, within its limits, and each write solves the layout
			row->setLayoutGap(4.f);
			sys.updateLayouts();
			const gui::PropId gap = table.find(*row, "Gap");
			const size_t before = f.log.warnings.size();
			gui::AnimHandle closing = a.animateTo(*row, gap, gui::StyleValue::of(0.f), 1.f, gui::Easing::shaped(gui::Easing::Back, gui::Easing::Out));
			bool neverBelow = true, solvedEachWrite = true, countedEachWrite = true;
			size_t writes = 0;
			for (int i = 0; i < 12; ++i)
			{
				const size_t solves = sys.layoutSolveCount();
				a.step(0.1f);
				sys.updateLayouts();
				if (row->getLayoutGap() < 0.f) neverBelow = false;
				const gui::Animator::Stats& stats = a.stats();
				writes += stats.writes;
				if ((sys.layoutSolveCount() > solves) != (stats.writes > 0)) solvedEachWrite = false;
				if (stats.layoutWrites != stats.writes) countedEachWrite = false;
			}
			CHECK(writes >= 3 && !a.isRunning(closing), "the gap animates to its end");
			CHECK(neverBelow && row->getLayoutGap() == 0.f, "an overshooting curve does not take Gap below its minimum");
			CHECK(f.log.warnings.size() == before, "and no setter had to refuse a value");
			CHECK(solvedEachWrite, "the layout solves once for each write");
			CHECK(countedEachWrite, "and the statistics count the layout writes");

			// Padding: each side keeps to the minimum
			row->setLayoutPadding(gui::Rect(8.f, 8.f, 8.f, 8.f));
			const gui::PropId padding = table.find(*row, "Padding");
			const size_t beforePadding = f.log.warnings.size();
			a.animateTo(*row, padding, gui::StyleValue::of(gui::Rect(0.f, 0.f, 0.f, 0.f)), 1.f, gui::Easing::shaped(gui::Easing::Back, gui::Easing::Out));
			bool sidesStay = true;
			for (int i = 0; i < 12; ++i)
			{
				a.step(0.1f);
				const gui::Rect now = row->getLayoutPadding();
				if (now.m_left < 0.f || now.m_top < 0.f || now.m_right < 0.f || now.m_bottom < 0.f) sidesStay = false;
			}
			CHECK(sidesStay && f.log.warnings.size() == beforePadding && !a.hasTracks(), "an overshooting curve keeps every side of Padding at 0 or more");

			// a size rule moves between two rules of one kind and steps between kinds
			gui::SizeRule from, to, share;
			from.kind = gui::SizeRule::Fixed; from.value = 100.f;
			to.kind = gui::SizeRule::Fixed; to.value = 200.f;
			share.kind = gui::SizeRule::Percent; share.value = 50.f;
			const gui::PropId width = table.find(*second, "Width");
			second->setLayoutWidth(from);
			std::vector<gui::AnimKey> keys(3);
			keys[0].time = 0.f; keys[0].value = gui::StyleValue::of(from); keys[0].easing = linear;
			keys[1].time = 1.f; keys[1].value = gui::StyleValue::of(to); keys[1].easing = gui::Easing::shaped(gui::Easing::Elastic, gui::Easing::Out);
			keys[2].time = 2.f; keys[2].value = gui::StyleValue::of(share);
			a.animate(*second, width, keys);
			a.step(0.5f);
			CHECK(second->getLayoutWidth().kind == gui::SizeRule::Fixed && near(second->getLayoutWidth().value, 150.f), "two fixed sizes move from one to the other");
			a.step(0.5f);
			CHECK(second->getLayoutWidth() == to, "and arrive at the second");
			bool heldUntilKey = true;
			for (int i = 0; i < 9; ++i)
			{
				a.step(0.1f);
				if (second->getLayoutWidth() != to) heldUntilKey = false;
			}
			CHECK(heldUntilKey, "a rule of another kind waits for its key, whatever the curve");
			a.step(0.2f);
			CHECK(second->getLayoutWidth() == share && !a.hasTracks(), "and takes over at the key's time");
		}

		// a kind that does not move is written once, when the time crosses its key
		{
			std::vector<gui::AnimKey> keys(2);
			keys[0].time = 0.f;  keys[0].value = gui::StyleValue::of(true);
			keys[1].time = 0.5f; keys[1].value = gui::StyleValue::of(false);

			gui::AnimHandle hide = a.animate(*p, table.find(*p, "Visible"), keys);
			a.step(0.4f);
			CHECK(p->getVisible(), "Visible keeps its first key's value");
			a.step(0.2f);
			CHECK(!p->getVisible() && !a.isRunning(hide), "and changes when the time crosses the next key");
			p->setVisible(true);

			probe->flag = true;
			probe->flagSets = 0;
			a.animate(*probe, table.find(*probe, "Flag"), keys);
			for (int i = 0; i < 10; ++i)
				a.step(0.1f);
			CHECK(probe->flagSets == 1 && !probe->flag, "the setter of a stepped kind runs once across a key");
		}

		// odd deltas
		{
			const gui::PropId level = table.find(*probe, "Level");
			probe->level = 0.f;
			probe->levelSets = 0;
			gui::AnimHandle h = a.animateTo(*probe, level, gui::StyleValue::of(10.f), 1.f, linear);
			a.step(0.f);
			CHECK(probe->levelSets == 0, "a delta of 0 writes nothing");
			a.step(-1.f);
			CHECK(probe->levelSets == 0 && a.isRunning(h), "a negative delta writes nothing");
			a.step(std::nanf(""));
			a.step(INFINITY);
			CHECK(probe->levelSets == 0 && a.isRunning(h), "a delta that is not a number is ignored");
			a.step(0.5f);
			CHECK(near(probe->level, 5.f), "and none of them moved the time");
			a.step(10.f);
			CHECK(probe->level == 10.f && !a.isRunning(h), "a long delta lands on the end value");

			const size_t warnings = f.log.warnings.size();
			CHECK(!a.animateTo(*probe, level, gui::StyleValue::of(std::nanf("")), 1.f), "a key that is not a number is refused");
			CHECK(!a.animateTo(*probe, level, gui::StyleValue::of(3), 1.f), "a key of another kind is refused");
			gui::AnimOptions still;
			still.speed = 0.f;
			CHECK(!a.animateTo(*probe, level, gui::StyleValue::of(1.f), 1.f, linear, still), "a speed of 0 is refused");
			gui::AnimOptions minus;
			minus.repeats = -1;
			CHECK(!a.animateTo(*probe, level, gui::StyleValue::of(1.f), 1.f, linear, minus), "a negative run count is refused");
			std::vector<gui::AnimKey> early(1);
			early[0].time = -1.f;
			early[0].value = gui::StyleValue::of(1.f);
			CHECK(!a.animate(*probe, level, early), "a key before the start is refused");
			CHECK(f.log.warnings.size() == warnings + 5 && !a.hasTracks(), "each with one warning");

			// an easing function that returns no number
			probe->level = 0.f;
			gui::AnimHandle odd = a.animateTo(*probe, level, gui::StyleValue::of(10.f), 1.f, gui::Easing::custom(&notANumber));
			a.step(0.5f);
			CHECK(std::isfinite(probe->level), "no value that is not finite reaches a setter");
			a.step(1.f);
			CHECK(probe->level == 10.f && !a.isRunning(odd), "and the track still ends on its end value");
		}
	}

	void test_writers()
	{
		Fixture f;
		gui::System& sys = f.system;
		gui::PropertyTable& table = gui::PropertyTable::instance();
		gui::Animator& a = sys.animator();
		const gui::Easing linear = gui::Easing::linear();
		gui::Panel* p = f.make<gui::Panel>("Panel", "p", gui::Rect(10.f, 10.f, 110.f, 60.f));
		ProbeWindow* probe = f.probe("probe");
		if (!p) return;
		const gui::PropId back = table.find(*p, "Backcolor");
		const gui::PropId size = table.find(*p, "Size");
		const gui::Color green(0.f, 1.f, 0.f, 1.f);

		// a direct write ends the track, and the value written stays
		{
			int doneFalse = 0, doneTrue = 0;
			gui::AnimOptions o;
			o.onDone = [&](bool finished) { if (finished) ++doneTrue; else ++doneFalse; };
			p->setBackColor(black);
			gui::AnimHandle h = a.animateTo(*p, back, value(white), 1.f, linear, o);
			a.step(0.3f);
			p->setBackColor(green);
			a.step(0.3f);
			CHECK(p->getBackColor() == green, "the colour someone else set stays");
			CHECK(!a.isRunning(h) && !a.hasTracks(), "and the track is gone");
			CHECK(doneFalse == 1 && doneTrue == 0, "with onDone(false), once");

			// before the first write too
			p->setBackColor(black);
			gui::AnimOptions late;
			late.delay = 0.5f;
			a.animateTo(*p, back, value(white), 1.f, linear, late);
			a.step(0.2f);
			p->setBackColor(green);
			a.step(0.6f);
			CHECK(p->getBackColor() == green && !a.hasTracks(), "a write during the delay ends the track as well");

			// finish and restore are commands: they write whatever was set meanwhile
			p->setBackColor(black);
			gui::AnimHandle fin = a.animateTo(*p, back, value(white), 1.f, linear);
			a.step(0.3f);
			p->setBackColor(green);
			a.finish(fin);
			CHECK(p->getBackColor() == white && !a.hasTracks(), "finish writes the end value over a direct write");
		}

		// a setter that refuses the value
		{
			const gui::PropId stubborn = table.find(*probe, "Stubborn");
			int doneFalse = 0;
			gui::AnimOptions o;
			o.onDone = [&](bool finished) { if (!finished) ++doneFalse; };
			probe->stubbornSets = 0;
			const size_t warnings = f.log.warnings.size();
			gui::AnimHandle h = a.animateTo(*probe, stubborn, gui::StyleValue::of(10.f), 1.f, linear, o);
			CHECK(h && a.isRunning(h), "a stubborn property starts a track");
			a.step(0.1f);
			CHECK(!a.isRunning(h) && !a.hasTracks(), "the track is gone after the first step");
			a.step(0.1f);
			a.step(0.1f);
			CHECK(probe->stubbornSets == 1, "the setter ran once");
			CHECK(f.log.warnings.size() == warnings + 1, "with one warning");
			CHECK(doneFalse == 1, "and onDone(false)");
		}

		// a text kind reads back in another spelling: no refusal
		{
			gui::Panel* row = f.make<gui::Panel>("Panel", "row", gui::Rect(200.f, 10.f, 500.f, 110.f));
			if (!row) return;
			row->setLayoutDirection(gui::LayoutRow);
			const gui::PropId align = table.find(*row, "ChildAlign");
			std::vector<gui::AnimKey> keys(2);
			keys[0].time = 0.2f; keys[0].value = gui::StyleValue::text(gui::ValueKind::Enum, "vcenter | hcenter");
			keys[1].time = 0.6f; keys[1].value = gui::StyleValue::text(gui::ValueKind::Enum, "right | bottom");
			const size_t warnings = f.log.warnings.size();
			gui::AnimHandle h = a.animate(*row, align, keys);
			a.step(0.3f);
			CHECK(a.isRunning(h) && row->getChildAlign() == (gui::HCenter | gui::VCenter), "an enum takes its key's value");
			a.step(0.1f);
			a.step(0.1f);
			CHECK(a.isRunning(h), "and its other spelling on the way back is no refusal and no foreign write");
			a.step(0.2f);
			CHECK(row->getChildAlign() == (gui::Right | gui::Bottom) && !a.isRunning(h), "the next key follows");
			CHECK(f.log.warnings.size() == warnings, "without a warning");
		}

		// "destroy in setter": the size handler destroys the window
		{
			HookWindow* doomed = hook(f, "doomed");
			HookWindow* sibling = hook(f, "sibling");
			doomed->sized = [&]() { f.destroy(doomed); };
			int doomedDone = 0;
			gui::AnimOptions o;
			o.onDone = [&](bool) { ++doomedDone; };
			a.animateTo(*doomed, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear, o);
			a.animateTo(*sibling, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear);
			a.step(0.5f);
			CHECK(sys.find("doomed") == nullptr, "the handler destroyed the window");
			CHECK(near(sibling->getSize().width, 30.f) && a.stats().tracks == 1, "its sibling's track wrote in the same step and lives on");
			CHECK(doomedDone == 0, "no handler runs for the window that went");
			a.step(1.f);
			CHECK(!a.hasTracks() && sibling->getSize().width == 50.f, "the step after ends the sibling's track");
		}

		// the size handler destroys the window's parent
		{
			gui::Panel* parent = f.make<gui::Panel>("Panel", "parent", gui::Rect(0.f, 300.f, 100.f, 400.f));
			if (!parent) return;
			HookWindow* child = hook(f, "child", parent);
			HookWindow* other = hook(f, "other");
			child->sized = [&]() { f.destroy(parent); };
			a.animateTo(*child, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear);
			a.animateTo(*other, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear);
			a.step(0.5f);
			CHECK(sys.find("parent") == nullptr && sys.find("child") == nullptr, "the handler destroyed the parent and the child with it");
			CHECK(near(other->getSize().width, 30.f) && a.stats().tracks == 1, "another window's track wrote in the same step");
			a.cancelAll(*other);
			CHECK(!a.hasTracks(), "and nothing is left of the child's track");
		}

		// the handler destroys the window on the track's last write: the
		// window goes when the write lets go of it, and its track with it
		{
			HookWindow* last = hook(f, "lastWrite");
			HookWindow* sibling = hook(f, "lastSibling");
			last->sized = [&]() { f.destroy(last); };
			int done = 0;
			gui::AnimOptions o;
			o.onDone = [&](bool) { ++done; };
			a.animateTo(*last, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear, o);
			a.animateTo(*sibling, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear);
			a.step(2.f);
			CHECK(sys.find("lastWrite") == nullptr, "the handler destroyed the window on the last write");
			CHECK(done == 0, "no handler runs for it");
			CHECK(!a.hasTracks() && sibling->getSize().width == 50.f, "the sibling's track ended in the same step");
			f.destroy(sibling);
		}

		// the same under finish and under restore
		{
			HookWindow* finished = hook(f, "finishDoomed");
			gui::AnimHandle h = a.animateTo(*finished, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear);
			finished->sized = [&]() { f.destroy(finished); };
			a.finish(h);
			CHECK(sys.find("finishDoomed") == nullptr && !a.hasTracks(), "finish survives a handler that destroys the window");

			HookWindow* restored = hook(f, "restoreDoomed");
			h = a.animateTo(*restored, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear);
			a.step(0.5f);
			restored->sized = [&]() { f.destroy(restored); };
			a.restore(h);
			CHECK(sys.find("restoreDoomed") == nullptr && !a.hasTracks(), "restore survives it too");
		}

		// a window that stops its own animations in its destructor, and one
		// that starts one there
		{
			HookWindow* tidy = hook(f, "tidy");
			int done = 0;
			gui::AnimOptions o;
			o.onDone = [&](bool) { ++done; };
			a.animateTo(*tidy, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear, o);
			a.animateTo(*tidy, back, value(black), 1.f, linear);
			gui::AnimHandle late;
			size_t warnings = 0;
			tidy->dying = [&](HookWindow& w)
			{
				a.cancelAll(w);
				warnings = f.log.warnings.size();
				late = a.animateTo(w, back, value(white), 1.f, linear);
			};
			f.destroy(tidy);
			CHECK(sys.find("tidy") == nullptr && !a.hasTracks(), "cancelAll from a destructor drops the tracks");
			CHECK(done == 0, "and runs no handler on a window that is going");
			CHECK(!late && f.log.warnings.size() == warnings + 1, "a track on a window in its destructor is refused with a warning");
		}

		// Size on a window away from its parent's origin: the area keeps
		// left and right, so the width reads back a float step off
		{
			const float places[][2] = { { 100.f, 100.f }, { 344.f, 486.f }, { 101.3f, 203.7f }, { 12345.f, 6789.f } };
			const size_t warnings = f.log.warnings.size();
			for (const float* at : places)
			{
				HookWindow* w = hook(f, "away");
				w->setArea(gui::Rect(at[0], at[1], at[0] + 10.f, at[1] + 10.f));
				int doneTrue = 0;
				gui::AnimOptions o;
				o.onDone = [&](bool finished) { if (finished) ++doneTrue; };
				gui::AnimHandle h = a.animateTo(*w, size, gui::StyleValue::of(gui::Size(150.f, 90.f)), 1.f, gui::Easing::standard(), o);
				for (int i = 0; i < 59; ++i)
					a.step(1.f / 60.f);
				CHECK(a.isRunning(h), "a Size track away from the origin runs to its last step");
				a.step(0.1f);
				CHECK(doneTrue == 1 && near(w->getSize().width, 150.f, 1e-2f) && near(w->getSize().height, 90.f, 1e-2f), "and ends on its value");
				f.destroy(w);
			}
			CHECK(f.log.warnings.size() == warnings, "with no warning of a refused value");

			const gui::PropId pos = table.find(*p, "Pos");
			HookWindow* both = hook(f, "both");
			both->setArea(gui::Rect(100.f, 100.f, 132.f, 132.f));
			a.animateTo(*both, pos, gui::StyleValue::of(gui::point(32.f, 32.f)), 1.f, linear);
			a.animateTo(*both, size, gui::StyleValue::of(gui::Size(160.f, 160.f)), 1.f, linear);
			for (int i = 0; i < 61; ++i)
				a.step(1.f / 60.f);
			const gui::Rect area = both->getArea();
			CHECK(!a.hasTracks() && near(area.m_left, 32.f) && near(area.m_top, 32.f) && near(area.getWidth(), 160.f, 1e-2f) && near(area.getHeight(), 160.f, 1e-2f),
				"Pos and Size animate together");
			f.destroy(both);
		}

		// the handler of a replaced track starts a track on the same
		// property: the caller's track, made last, is the one left
		{
			const gui::Color blue(0.f, 0.f, 1.f, 1.f);
			p->setBackColor(black);
			gui::AnimOptions o;
			o.onDone = [&](bool finished) { if (!finished) a.animateTo(*p, back, value(green), 1.f, linear); };
			a.animateTo(*p, back, value(white), 1.f, linear, o);
			gui::AnimHandle wanted = a.animateTo(*p, back, value(blue), 1.f, linear);
			CHECK(a.stats().tracks == 1 && a.isRunning(wanted), "one track on the property after a handler started one in between");
			a.step(2.f);
			CHECK(p->getBackColor() == blue && !a.hasTracks(), "and it is the caller's");
		}

		// onDone starts a new track on the same property
		{
			gui::AnimHandle next;
			gui::AnimOptions o;
			o.onDone = [&](bool finished) { if (finished) next = a.animateTo(*p, back, value(black), 1.f, linear); };
			p->setBackColor(black);
			a.animateTo(*p, back, value(white), 0.5f, linear, o);
			a.step(0.75f);
			CHECK(next && a.isRunning(next) && p->getBackColor() == white, "a track started in onDone waits for the next step");
			a.step(0.25f);
			CHECK(near(red(p), 0.75f), "and runs from there");
			a.cancel(next);
		}

		// the size handler cancels the running track
		{
			HookWindow* w = hook(f, "canceller");
			gui::AnimHandle h;
			w->sized = [&]() { a.cancel(h); };
			h = a.animateTo(*w, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear);
			a.step(0.5f);
			const int calls = w->sizedCalls;
			CHECK(calls == 1 && !a.isRunning(h) && !a.hasTracks(), "a handler may cancel the track that called it");
			a.step(0.5f);
			CHECK(w->sizedCalls == calls && near(w->getSize().width, 30.f), "no further write follows");
		}

		// the size handler replaces the running track
		{
			HookWindow* w = hook(f, "replacer");
			gui::AnimHandle second;
			bool once = false;
			w->sized = [&]() { if (!once) { once = true; second = a.animateTo(*w, size, gui::StyleValue::of(gui::Size(10.f, 10.f)), 1.f, linear); } };
			gui::AnimHandle first = a.animateTo(*w, size, gui::StyleValue::of(gui::Size(50.f, 50.f)), 1.f, linear);
			a.step(0.5f);
			CHECK(!a.isRunning(first) && a.isRunning(second) && a.stats().tracks == 1, "a handler may replace the track that called it");
			a.step(1.f);
			CHECK(w->getSize().width == 10.f && !a.hasTracks(), "the new track runs to its end");
		}

		// "reset with live tracks"
		{
			std::vector<gui::Panel*> many;
			for (int i = 0; i < 100; ++i)
			{
				const std::string name = "many" + std::to_string(i);
				gui::Panel* w = f.make<gui::Panel>("Panel", name.c_str(), gui::Rect(0.f, 0.f, 10.f, 10.f));
				if (!w) return;
				gui::AnimOptions o;
				o.repeats = 0;
				a.animateTo(*w, back, value(white), 1.f, linear, o);
			}
			CHECK(a.stats().tracks == 100, "a hundred tracks run");
			a.step(0.1f);
			sys.reset();
			CHECK(!a.hasTracks() && a.stats().tracks == 0, "reset leaves no track");
			a.step(0.1f);

			gui::Panel* fresh = f.make<gui::Panel>("Panel", "fresh", gui::Rect(0.f, 0.f, 10.f, 10.f));
			if (!fresh) return;
			fresh->setBackColor(black);
			gui::AnimHandle h = a.animateTo(*fresh, back, value(white), 1.f, linear);
			a.step(0.5f);
			CHECK(a.isRunning(h) && near(red(fresh), 0.5f), "a new window animates as before");
			sys.tick(1.f);
			CHECK(red(fresh) == 1.f && !a.hasTracks(), "to its end");
		}
	}

	void test_hidden()
	{
		Fixture f;
		gui::System& sys = f.system;
		gui::PropertyTable& table = gui::PropertyTable::instance();
		gui::Animator& a = sys.animator();
		const gui::Easing linear = gui::Easing::linear();
		gui::Panel* panel = f.make<gui::Panel>("Panel", "panel", gui::Rect(10.f, 10.f, 110.f, 60.f));
		if (!panel) return;
		ProbeWindow* probe = f.probe("probe", panel);
		const gui::PropId level = table.find(*probe, "Level");
		gui::AnimOptions forever;
		forever.repeats = 0;

		// a track waits while a parent is hidden
		panel->setVisible(false);
		gui::AnimHandle h = a.animateTo(*probe, level, gui::StyleValue::of(10.f), 1.f, linear, forever);
		for (int i = 0; i < 10; ++i)
			a.step(0.1f);
		CHECK(probe->levelSets == 0 && a.isRunning(h), "a track on a child of a hidden panel writes nothing");
		CHECK(a.stats().paused == 1 && a.stats().writes == 0 && a.stats().tracks == 1, "the statistics count it as paused");
		panel->setVisible(true);
		a.step(0.1f);
		CHECK(probe->levelSets == 1 && near(probe->level, 1.f), "shown again, it carries on from where its time stood");
		CHECK(a.stats().paused == 0, "and is no longer paused");

		// and while the window itself is hidden
		probe->setVisible(false);
		a.step(0.1f);
		CHECK(probe->levelSets == 1 && a.stats().paused == 1, "a track on a hidden window waits too");
		probe->setVisible(true);
		a.cancel(h);

		// runWhenHidden
		panel->setVisible(false);
		gui::AnimOptions always = forever;
		always.runWhenHidden = true;
		probe->levelSets = 0;
		probe->level = 0.f;
		gui::AnimHandle r = a.animateTo(*probe, level, gui::StyleValue::of(10.f), 1.f, linear, always);
		a.step(0.5f);
		CHECK(probe->levelSets == 1 && near(probe->level, 5.f) && a.stats().paused == 0, "runWhenHidden writes while hidden");
		a.cancel(r);

		// a track on Visible runs on a hidden window, and shows it
		std::vector<gui::AnimKey> keys(1);
		keys[0].time = 0.2f;
		keys[0].value = gui::StyleValue::of(true);
		a.animate(*panel, table.find(*panel, "Visible"), keys);
		a.step(0.1f);
		CHECK(!panel->getVisible(), "a Visible track on a hidden window waits for its key");
		a.step(0.2f);
		CHECK(panel->getVisible() && !a.hasTracks(), "then shows the window");

		// a window outside the root's tree counts as hidden
		std::shared_ptr<ProbeWindow> loose = std::make_shared<ProbeWindow>(sys, "loose");
		gui::AnimHandle l = a.animateTo(*loose, level, gui::StyleValue::of(10.f), 1.f, linear);
		a.step(0.5f);
		CHECK(loose->levelSets == 0 && a.stats().paused == 1 && a.isRunning(l), "a window outside the tree counts as hidden");
		sys.getRootWindow().add(loose);
		a.step(0.5f);
		CHECK(near(loose->level, 5.f), "and runs once it is in");
		a.cancelAll(*loose);
	}

	// an int property's limits keep every digit of a value inside them
	void test_int_limits()
	{
		Fixture f;
		ProbeWindow* w = f.probe("counted");
		const gui::PropId count = gui::PropertyTable::instance().find(*w, "Count");
		if (!CHECK(count != gui::InvalidProp, "the probe registers Count")) return;
		gui::Animator& a = f.system.animator();
		a.animateTo(*w, count, gui::StyleValue::of(16777217), 0.1f, gui::Easing::linear());
		a.step(0.2f);
		CHECK(w->count == 16777217, "a value above 2^24 inside the limits arrives whole");
		a.animateTo(*w, count, gui::StyleValue::of(-5), 0.1f, gui::Easing::linear());
		a.step(0.2f);
		CHECK(w->count == 0, "a value below min stops at min");
	}

	void test_two_systems()
	{
		Fixture one;
		Fixture two;
		gui::Panel* p = one.make<gui::Panel>("Panel", "p", gui::Rect(10.f, 10.f, 110.f, 60.f));
		gui::Panel* q = two.make<gui::Panel>("Panel", "q", gui::Rect(10.f, 10.f, 110.f, 60.f));
		if (!p || !q) return;
		const gui::PropId back = gui::PropertyTable::instance().find(*p, "Backcolor");
		p->setBackColor(black);
		one.system.animator().animateTo(*p, back, value(white), 1.f, gui::Easing::linear());
		two.system.tick(0.5f);
		CHECK(red(p) == 0.f && !two.system.animator().hasTracks(), "a track does not run when another system ticks");
		one.system.tick(0.5f);
		CHECK(near(red(p), 0.5f), "it runs when its own system ticks");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: animator_test <bin/data directory>\n");
		return 2;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	registerProbeWindow();

	test_tracks();
	test_rules();
	test_writers();
	test_hidden();
	test_int_limits();
	test_two_systems();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
