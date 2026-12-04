// Times the animator and the tick it runs from. Not a test: it is built
// with the tests and run by hand, on an idle machine.
//
//   style_bench <bin/data directory> [scenario]
//
// tracks        10,000 Panels, one running Backcolor track each, linear:
//               one Animator::step
// tracks-eased  the same with the standard curve, a Bezier that is searched
//               at every step
// idle          the same windows and no track: one System::tick, as the
//               mean of 1000 in a row
//
// One line for each scenario: its name, the windows, the median of 200 runs
// in milliseconds. STYLE_BENCH_IDLE_ONLY leaves the animator out, so the
// file builds against a library from before it, to time that one's tick.

#include "guilib.h"
#include "test_support.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	const int kWindows = 10000;
	// STYLE_BENCH_RUNS: more runs, to keep a scenario going under a profiler
	int runs()
	{
		const char* env = getenv("STYLE_BENCH_RUNS");
		const int n = env ? atoi(env) : 0;
		return n > 0 ? n : 200;
	}
	const int kRuns = runs();

	struct Bench
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;
		std::vector<gui::WindowBase*> windows;

		explicit Bench(const std::string& root)
			: fs(std::make_shared<DiskFilesystem>(root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
			log.quiet = true;
			renderer.setOriginalSize(gui::Size(1024.f, 768.f));
			windows.reserve(kWindows);
			for (int i = 0; i < kWindows; ++i)
			{
				gui::WindowBase* w = system.createWindow(&system.getRootWindow(), "Bench" + std::to_string(i), "Panel");
				if (!w)
					break;
				const float x = static_cast<float>(i % 100) * 10.f, y = static_cast<float>(i / 100) * 7.f;
				w->setArea(gui::Rect(x, y, x + 9.f, y + 6.f));
				windows.push_back(w);
			}
		}
	};

	template <class F>
	double medianMs(F&& run)
	{
		std::vector<double> times;
		times.reserve(kRuns);
		for (int i = 0; i < kRuns; ++i)
		{
			const auto t0 = std::chrono::steady_clock::now();
			run();
			const auto t1 = std::chrono::steady_clock::now();
			times.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
		}
		std::sort(times.begin(), times.end());
		return times[times.size() / 2];
	}

	int idle(const std::string& root)
	{
		Bench b(root);
		if (b.windows.size() != (size_t)kWindows)
			return 1;
		for (int i = 0; i < 20; ++i)
			b.system.tick(0.016f);
		// one tick is too short for the clock
		const int batch = 1000;
		const double ms = medianMs([&] {
			for (int i = 0; i < batch; ++i)
				b.system.tick(0.016f);
		}) / batch;
		printf("idle          %zu windows  %.6f ms\n", b.windows.size(), ms);
		return 0;
	}

#ifndef STYLE_BENCH_IDLE_ONLY
	int tracks(const std::string& root, bool eased)
	{
		Bench b(root);
		if (b.windows.size() != (size_t)kWindows)
			return 1;
		gui::Animator& animator = b.system.animator();
		const gui::PropId backcolor = gui::PropertyTable::instance().find(*b.windows[0], "Backcolor");
		std::vector<gui::AnimKey> keys(2);
		keys[0].time = 0.f;
		keys[0].value = gui::StyleValue::of(gui::Color(0.f, 0.f, 0.f, 1.f));
		if (eased)
			keys[0].easing = gui::Easing::standard();
		keys[1].time = 1.f;
		keys[1].value = gui::StyleValue::of(gui::Color(1.f, 1.f, 1.f, 1.f));
		gui::AnimOptions options;
		options.repeats = 0;
		options.reverse = true;
		for (gui::WindowBase* w : b.windows)
			if (!animator.animate(*w, backcolor, keys, options))
				return 1;
		for (int i = 0; i < 20; ++i)
			animator.step(0.003f);
		size_t writes = 0;
		const double ms = medianMs([&] {
			animator.step(0.003f);
			writes += animator.stats().writes;
		});
		printf("%s  %zu windows  %.4f ms  (%zu tracks, %.0f writes a step)\n", eased ? "tracks-eased" : "tracks      ",
			b.windows.size(), ms, animator.stats().tracks, static_cast<double>(writes) / kRuns);
		return 0;
	}
#endif
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: style_bench <bin/data directory> [tracks|tracks-eased|idle]\n");
		return 2;
	}
	std::string root = argv[1];
	if (!root.empty() && root.back() != '/')
		root += '/';
	const std::string only = argc > 2 ? argv[2] : "";

	int failed = 0;
#ifndef STYLE_BENCH_IDLE_ONLY
	if (only.empty() || only == "tracks")
		failed += tracks(root, false);
	if (only.empty() || only == "tracks-eased")
		failed += tracks(root, true);
#endif
	if (only.empty() || only == "idle")
		failed += idle(root);
	if (failed)
		printf("style_bench: a scenario could not be set up\n");
	return failed ? 1 : 0;
}
