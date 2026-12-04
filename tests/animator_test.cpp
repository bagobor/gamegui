// The animator: keyframe tracks that drive registered properties through
// their setters, with handles, repeats, delays and the three ways to stop.
// Argument: the bin/data directory.

#include "guilib.h"
#include "test_support.h"

#include <cmath>
#include <cstdio>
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

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
