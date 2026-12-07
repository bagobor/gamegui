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
// state-flip    10,000 Buttons under a sheet with a :hovered rule, every
//               one hovered or left: one System::updateStyles
// unstyled-flip the same 10,000 flips with no sheet loaded: the flips and
//               the updateStyles after them
// styled-load   a generated layout of 4,000 windows loaded with a sheet of
//               200 rules and flushed, then the same with no sheet (the
//               median of 50 runs, the layout removed after each)
//
// STYLE_BENCH_LOAD=styled or =plain runs one half of styled-load alone, so
// that a counter such as /usr/bin/time -l sees one of them (instructions
// retired hold still on a busy machine, times do not); STYLE_BENCH_LOADS
// sets the number of loads, so that two counts give one load's share.
// One line for each scenario: its name, the windows, the median of 200 runs
// in milliseconds. STYLE_BENCH_IDLE_ONLY leaves the animator out, so the
// file builds against a library from before it, to time that one's tick.

#include "guilib.h"
#include "src/states.h"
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

	/// The disk, and one generated file kept in memory.
	struct BenchFilesystem : DiskFilesystem
	{
		std::string name, text;

		explicit BenchFilesystem(const std::string& root) : DiskFilesystem(root) {}

		std::string load_text(const std::string& filename) override
		{
			return filename == name ? text : DiskFilesystem::load_text(filename);
		}
	};

	struct Bench
	{
		CollectingLog log;
		NullDevice device;
		std::shared_ptr<BenchFilesystem> fs;
		gui::Renderer renderer;
		gui::System system;
		std::vector<gui::WindowBase*> windows;

		explicit Bench(const std::string& root, const char* type = "Panel", int count = kWindows)
			: fs(std::make_shared<BenchFilesystem>(root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
			log.quiet = true;
			renderer.setOriginalSize(gui::Size(1024.f, 768.f));
			windows.reserve(count);
			for (int i = 0; i < count; ++i)
			{
				gui::WindowBase* w = system.createWindow(&system.getRootWindow(), "Bench" + std::to_string(i), type);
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
	/// Flips the hover bit of every window, then times what `measure` does.
	template <class F>
	double flipMs(Bench& b, bool flipInside, F&& measure)
	{
		std::vector<double> times;
		times.reserve(kRuns);
		bool on = false;
		for (int i = 0; i < kRuns; ++i)
		{
			on = !on;
			if (!flipInside)
				for (gui::WindowBase* w : b.windows)
					w->setStateBits(gui::State::Hovered, on);
			const auto t0 = std::chrono::steady_clock::now();
			if (flipInside)
				for (gui::WindowBase* w : b.windows)
					w->setStateBits(gui::State::Hovered, on);
			measure();
			const auto t1 = std::chrono::steady_clock::now();
			times.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
		}
		std::sort(times.begin(), times.end());
		return times[times.size() / 2];
	}

	int stateFlip(const std::string& root, bool styled)
	{
		Bench b(root, "Button");
		if (b.windows.size() != (size_t)kWindows)
			return 1;
		gui::StyleEngine& styles = b.system.styles();
		if (styled)
		{
			std::shared_ptr<gui::StyleSheet> sheet = gui::StyleSheet::parseText(b.system,
				"<Styles>"
				"<Style select='Button'><Backcolor>0.2 0.2 0.2 1</Backcolor><Forecolor>1 1 1 1</Forecolor></Style>"
				"<Style select='Button:hovered'><Backcolor>0.3 0.3 0.3 1</Backcolor></Style>"
				"</Styles>", "bench");
			if (!sheet)
				return 1;
			styles.addSheet(sheet);
		}
		b.system.updateStyles();
		const std::size_t resolves = styles.resolveCount();
		const double ms = flipMs(b, !styled, [&] { b.system.updateStyles(); });
		if (styles.pending() != 0)
			return 1;
		printf("%s %zu windows  %.4f ms  (%zu blocks resolved)\n", styled ? "state-flip   " : "unstyled-flip",
			b.windows.size(), ms, styles.resolveCount() - resolves);
		return 0;
	}

	/// A layout of 40 panels with 99 children each: Buttons and Labels, a
	/// third of them with a class, every tenth with a name a rule names.
	std::string generatedLayout()
	{
		std::string xml = "<?xml version=\"1.0\" ?>\n<root>\n<Children>\n";
		int n = 0;
		for (int p = 0; p < 40; ++p)
		{
			xml += "<Panel name=\"P" + std::to_string(p) + "\"><Properties><Area>0 0 400 400</Area></Properties><Children>\n";
			for (int c = 0; c < 99; ++c, ++n)
			{
				const char* type = c % 2 ? "Label" : "Button";
				xml += std::string("<") + type + " name=\"W" + std::to_string(n) + "\"";
				if (n % 3 == 0)
					xml += " class=\"c" + std::to_string(n % 50) + "\"";
				xml += "><Properties><Area>" + std::to_string(c % 10 * 40) + " " + std::to_string(c / 10 * 40)
					+ " 38 38</Area><Text>w</Text></Properties></" + type + ">\n";
			}
			xml += "</Children></Panel>\n";
		}
		return xml + "</Children>\n</root>\n";
	}

	/// 200 rules: 50 classes, 50 classes with a state, 50 names, 50 for a
	/// type with a state or a class.
	std::string generatedSheet()
	{
		std::string xml = "<Styles>";
		for (int i = 0; i < 50; ++i)
		{
			const std::string k = std::to_string(i);
			const std::string colour = std::to_string(i / 50.f) + " 0.5 0.5 1";
			xml += "<Style select='.c" + k + "'><Backcolor>" + colour + "</Backcolor></Style>";
			xml += "<Style select='.c" + k + ":hovered'><Forecolor>" + colour + "</Forecolor></Style>";
			xml += "<Style select='#W" + std::to_string(i * 70) + "'><Backcolor>" + colour + "</Backcolor></Style>";
			xml += std::string("<Style select='") + (i % 2 ? "Label" : "Button") + (i % 4 < 2 ? ":pressed" : ".x" + k) + "'><Forecolor>" + colour + "</Forecolor></Style>";
		}
		return xml + "</Styles>";
	}

	int styledLoad(const std::string& root)
	{
		double ms[2] = { 0.0, 0.0 };
		std::size_t windows = 0;
		const char* half = getenv("STYLE_BENCH_LOAD");
		for (int styled = 1; styled >= 0; --styled)
		{
			if (half && std::string(half) != (styled ? "styled" : "plain"))
				continue;
			Bench b(root, "Panel", 0);
			b.fs->name = "bench/generated.xml";
			b.fs->text = generatedLayout();
			if (styled)
			{
				std::shared_ptr<gui::StyleSheet> sheet = gui::StyleSheet::parseText(b.system, generatedSheet(), "bench");
				if (!sheet || sheet->rules().size() != 200)
					return 1;
				b.system.styles().addSheet(sheet);
			}
			std::vector<double> times;
			const char* loadsEnv = getenv("STYLE_BENCH_LOADS");	// more loads, for a counter
			const int loads = loadsEnv && atoi(loadsEnv) > 0 ? atoi(loadsEnv) : 50;
			for (int i = 0; i < loads + 3; ++i)
			{
				const auto t0 = std::chrono::steady_clock::now();
				gui::WindowBase* layout = b.system.loadXml(b.fs->name);
				b.system.updateStyles();
				const auto t1 = std::chrono::steady_clock::now();
				if (!layout)
					return 1;
				windows = 0;
				std::vector<gui::WindowBase*> stack{ layout };
				while (!stack.empty())
				{
					gui::WindowBase* w = stack.back();
					stack.pop_back();
					++windows;
					for (const gui::window_ptr& c : w->getChildren())
						stack.push_back(c.get());
				}
				// a <root> file loads into the root window and reuses the
				// children it finds there by name: clear them, so that every
				// load creates its windows
				const std::vector<gui::window_ptr> children(layout->getChildren().begin(), layout->getChildren().end());
				for (const gui::window_ptr& c : children)
					layout->remove(c);
				if (i >= 3)	// the first loads fill the caches
					times.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
			}
			std::sort(times.begin(), times.end());
			ms[styled] = times[times.size() / 2];
		}
		if (half)
			printf("styled-load   %zu windows  %s  %.3f ms\n", windows, half, ms[std::string(half) == "styled" ? 1 : 0]);
		else
			printf("styled-load   %zu windows  %.3f ms  (no sheet %.3f ms, %+.1f%%)\n", windows, ms[1], ms[0], (ms[1] / ms[0] - 1.0) * 100.0);
		return 0;
	}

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
		printf("usage: style_bench <bin/data directory> [tracks|tracks-eased|idle|state-flip|unstyled-flip|styled-load]\n");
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
	if (only.empty() || only == "state-flip")
		failed += stateFlip(root, true);
	if (only.empty() || only == "unstyled-flip")
		failed += stateFlip(root, false);
	if (only.empty() || only == "styled-load")
		failed += styledLoad(root);
#endif
	if (only.empty() || only == "idle")
		failed += idle(root);
	if (failed)
		printf("style_bench: a scenario could not be set up\n");
	return failed ? 1 : 0;
}
