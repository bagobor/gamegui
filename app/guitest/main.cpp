#include "ui_application.h"
#include "../common/gui_filesystem.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	std::string availableAPIs()
	{
		std::string list;
		for (GraphicsAPI api : Graphics::available()) {
			if (!list.empty()) list += ", ";
			list += Graphics::name(api);
		}
		return list;
	}

	void usage()
	{
		printf(
			"guitest [options]\n"
			"  --renderer <api>     gl, metal, vulkan or software (default gl); this build has: %s\n"
			"  --data <dir>         GUI data directory (default: ./data, then the source tree's bin/data)\n"
			"  --scheme <name>      the skin, scheme/<name>.scheme in the data directory: default\n"
			"                       (material), glass (refractive) or classic (bitmap)\n"
			"  --size <w> <h>       window size (default 1024 768)\n"
			"  --layout <file>      the layout to show, in the data directory (default\n"
			"                       guitest/test.xml, the gallery; try guitest/shop_demo.xml)\n"
			"  --frames <n>         draw n frames, then exit\n"
			"  --screenshot <file>  save the last frame as a PNG before exiting (implies --frames 30)\n"
			"  --script <file>      replay an input script, then exit; looked up in the data\n"
			"                       directory too (try guitest/controls.script)\n"
			"  --bench <n>          draw the layout with vsync off for 60 warm-up frames and n\n"
			"                       timed ones, then print frame times\n"
			"  --no-vsync           do not wait for the display's refresh\n"
			"  --still              a GUI where almost nothing changes: the gallery's\n"
			"                       per-frame overlay off, one edit box with a blinking caret\n"
			"  --moving-slider      --still without the caret: the slider, its progress bar\n"
			"                       and its label change every frame\n"
			"  --every-frame        draw and present every frame, even when nothing changed\n"
			"                       (frames are skipped then, unless --frames, --bench or\n"
			"                       --script is given)\n"
			"  --check-formats      draw a swatch of every texture format and check the\n"
			"                       colours read back (implies --frames 3)\n"
			"  --headless           no window: the software renderer draws into memory, 60\n"
			"                       frames a second (as fast as it can with --no-vsync),\n"
			"                       until --frames, --script or a DevTools client ends the\n"
			"                       run; needs --renderer software\n"
			"  --pixel-scale <s>    with --headless: pixels per GUI unit (default 1; a window\n"
			"                       takes the display's, 2 on a Retina display)\n"
#ifdef GAMEGUI_HAS_DEVTOOLS
			"  --devtools [port]    serve Chrome DevTools on 127.0.0.1 (default port 9223, 0\n"
			"                       for any free one) and print its address; a client can\n"
			"                       end the run, as closing the window does\n"
			"  --devtools-token <t> with --devtools: clients must name the token in the URL\n"
			"                       (letters, digits and - . _ ~)\n"
			"  --devtools-hosted    with --devtools: let the frontend Google hosts connect\n"
			"                       (chrome-devtools-frontend.appspot.com)\n"
#endif
			"Exits with 1 if the GUI logged an error and --frames or --script was given,\n"
			"if a script line failed, or if a texture format swatch came out wrong.\n"
			"F5 reloads the layout; edits to files in the data directory reload it too.\n",
			availableAPIs().c_str());
	}

#ifdef GAMEGUI_HAS_DEVTOOLS
	// "1234": a whole number of digits only, 0 to 65535
	bool parsePort(const char* text, int& port)
	{
		if (!*text || strlen(text) > 5 || strspn(text, "0123456789") != strlen(text))
			return false;
		port = atoi(text);
		return port <= 65535;
	}
#endif

	struct Stat { double mean, median, p95; };

	Stat stat(std::vector<double> v)
	{
		Stat s = { 0, 0, 0 };
		if (v.empty()) return s;
		for (double x : v) s.mean += x;
		s.mean /= v.size();
		std::sort(v.begin(), v.end());
		s.median = v[v.size() / 2];
		s.p95 = v[std::min(v.size() - 1, (size_t)(v.size() * 0.95))];
		return s;
	}

	void printBenchmark(GraphicsAPI api, const ApplicationGUI& app)
	{
		const BaseApplicationGLFW::FrameTimes& t = app.frameTimes();
		const Stat frame = stat(t.frame);
		printf("\nBenchmark: %s, %zux%zu window, %zux%zu pixels, %zu frames, vsync off\n",
			Graphics::name(api), app.width(), app.height(),
			app.framebufferWidth(), app.framebufferHeight(), t.frame.size());
		printf("  %-34s %8s %8s %8s\n", "ms per frame", "mean", "median", "p95");
		const auto row = [](const char* name, const Stat& s) {
			printf("  %-34s %8.3f %8.3f %8.3f\n", name, s.mean, s.median, s.p95);
		};
		row("frame (start to start)", frame);
		row("  beginFrame (clear, acquire)", stat(t.begin));
		row("  GUI update (tick, build quads)", stat(t.update));
		row("  render (device draws quads)", stat(t.render));
		row("  endFrame (submit, present)", stat(t.end));
		if (!t.gpu.empty())
			row("GPU time (API timers)", stat(t.gpu));
		printf("  frames per second (mean)            %8.1f\n", frame.mean > 0 ? 1000.0 / frame.mean : 0.0);
		const double unchanged = app.drawnFrames() ? 100.0 * (double)app.unchangedFrames() / (double)app.drawnFrames() : 0.0;
		printf("  frames the GUI did not change       %7.1f%%\n", unchanged);
		const double reused = app.drawnFrames() ? 100.0 * (double)app.vertexReuses() / (double)app.drawnFrames() : 0.0;
		printf("  frames drawn from kept vertices     %7.1f%%\n", reused);
		const double repainted = app.graphics().repaintedShare();
		if (repainted >= 0.0)
			printf("  pixels repainted per frame (mean)   %7.2f%%\n", 100.0 * repainted);
		// One line for tools/benchmark.py: medians, GPU -1 when untimed;
		// shares in percent, repainted -1 when the device paints everything.
		printf("BENCH %s %zu %zu %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.1f %.1f %.2f\n", Graphics::name(api),
			app.framebufferWidth(), app.framebufferHeight(), frame.mean, frame.median,
			stat(t.begin).median, stat(t.update).median, stat(t.render).median, stat(t.end).median,
			t.gpu.empty() ? -1.0 : stat(t.gpu).median, unchanged, reused,
			repainted >= 0.0 ? 100.0 * repainted : -1.0);
	}

	// The scheme every layout starts from; its presence marks a data directory.
	bool isDataDir(const std::string& dir)
	{
		return gui::platform::filesystem::exists(dir + "/scheme/default.scheme");
	}

	std::string findDataDir()
	{
		if (isDataDir("data")) return "data";
		if (isDataDir("bin/data")) return "bin/data";
#ifdef GAMEGUI_DATA_DIR
		if (isDataDir(GAMEGUI_DATA_DIR)) return GAMEGUI_DATA_DIR;
#endif
		return std::string();
	}
}

int main(int argc, char** argv)
{
	int width = 1024;
	int height = 768;
	size_t frames = 0;
	size_t bench = 0;
	bool vsync = true;
	std::string screenshot;
	std::string layout;
	std::string script;
	std::string data_dir;
	std::string scheme = "default";
	GraphicsAPI api = GraphicsAPI::OpenGL;
	bool checkFormats = false;
	bool still = false;
	bool movingSlider = false;
	bool everyFrame = false;
	bool headless = false;
	float pixelScale = 0.f;	// not given
#ifdef GAMEGUI_HAS_DEVTOOLS
	bool devtools = false;
	gui::DevToolsOptions devtoolsOptions;
#endif

	for (int i = 1; i < argc; ++i)
	{
		const std::string arg = argv[i];
		if (arg == "--data" && i + 1 < argc) {
			data_dir = argv[++i];
		}
		else if (arg == "--scheme" && i + 1 < argc) {
			scheme = argv[++i];
		}
		else if (arg == "--renderer" && i + 1 < argc) {
			if (!Graphics::parse(argv[++i], api)) {
				fprintf(stderr, "Unknown renderer %s\n", argv[i]);
				usage();
				return 2;
			}
		}
		else if (arg == "--size" && i + 2 < argc) {
			width = atoi(argv[++i]);
			height = atoi(argv[++i]);
		}
		else if (arg == "--frames" && i + 1 < argc) {
			frames = (size_t)atoi(argv[++i]);
		}
		else if (arg == "--bench" && i + 1 < argc) {
			const int n = atoi(argv[++i]);
			if (n < 1) {
				fprintf(stderr, "--bench needs a frame count of 1 or more, not '%s'.\n", argv[i]);
				return 1;
			}
			bench = (size_t)n;
			vsync = false;
		}
		else if (arg == "--no-vsync") {
			vsync = false;
		}
		else if (arg == "--layout" && i + 1 < argc) {
			layout = argv[++i];
		}
		else if (arg == "--screenshot" && i + 1 < argc) {
			screenshot = argv[++i];
		}
		else if (arg == "--script" && i + 1 < argc) {
			script = argv[++i];
		}
		else if (arg == "--check-formats") {
			checkFormats = true;
		}
		else if (arg == "--still") {
			still = true;
		}
		else if (arg == "--moving-slider") {
			movingSlider = true;
		}
		else if (arg == "--every-frame") {
			everyFrame = true;
		}
		else if (arg == "--headless") {
			headless = true;
		}
		else if (arg == "--pixel-scale" && i + 1 < argc) {
			char* end = nullptr;
			pixelScale = strtof(argv[++i], &end);
			if (!end || *end || !(pixelScale > 0.f && pixelScale <= 8.f)) {
				fprintf(stderr, "--pixel-scale needs a number above 0 and at most 8, not '%s'.\n", argv[i]);
				return 2;
			}
		}
#ifdef GAMEGUI_HAS_DEVTOOLS
		else if (arg == "--devtools") {
			devtools = true;
			// the port is optional: a number next, or the next option
			if (i + 1 < argc && argv[i + 1][0] != '-' && !parsePort(argv[++i], devtoolsOptions.port)) {
				fprintf(stderr, "--devtools takes a port from 0 to 65535, not '%s'.\n", argv[i]);
				return 2;
			}
		}
		else if (arg == "--devtools-token" && i + 1 < argc) {
			devtoolsOptions.token = argv[++i];
		}
		else if (arg == "--devtools-hosted") {
			devtoolsOptions.allowHostedFrontend = true;
		}
#endif
		else {
			usage();
			return arg == "--help" || arg == "-h" ? 0 : 2;
		}
	}

	if (width <= 0 || height <= 0) {
		usage();
		return 2;
	}
	if (headless && api != GraphicsAPI::Software) {
		fprintf(stderr, "--headless draws with the software renderer only: add --renderer software.\n");
		return 2;
	}
	if (pixelScale > 0.f && !headless) {
		fprintf(stderr, "--pixel-scale is for --headless: a window takes the display's.\n");
		return 2;
	}
#ifdef GAMEGUI_HAS_DEVTOOLS
	if (!devtoolsOptions.token.empty() && !devtools) {
		fprintf(stderr, "--devtools-token needs --devtools.\n");
		return 2;
	}
	if (devtoolsOptions.allowHostedFrontend && !devtools) {
		fprintf(stderr, "--devtools-hosted needs --devtools.\n");
		return 2;
	}
#endif
	if (!screenshot.empty() && !frames && script.empty())
		frames = 30;
	const size_t benchWarmup = 60;
	if (bench)
		frames = benchWarmup + bench + 1;	// the last frame is drawn but not shown
	if (checkFormats && !frames && script.empty())
		frames = 3;
	// with no window to close, something else must end the run
#ifdef GAMEGUI_HAS_DEVTOOLS
	if (headless && !frames && script.empty() && !devtools) {
		fprintf(stderr, "--headless runs until --frames, --script or a DevTools client ends it: give one of them.\n");
		return 2;
	}
#else
	if (headless && !frames && script.empty()) {
		fprintf(stderr, "--headless runs until --frames or --script ends it: give one of them.\n");
		return 2;
	}
#endif

	if (data_dir.empty())
		data_dir = findDataDir();
	if (data_dir.empty() || !isDataDir(data_dir)) {
		fprintf(stderr, "No GUI data found. Pass the data directory with --data <dir>.\n");
		return 2;
	}
	printf("GUI data: %s\n", data_dir.c_str());

	int result = 0;
	{
		ApplicationGUI sample(width, height, "GUI sample", data_dir, api, vsync, scheme,
			headless, pixelScale > 0.f ? pixelScale : 1.f);
		if (bench)
			sample.setBenchmark(benchWarmup);
		if (!script.empty()
			&& !sample.loadInputScript(script)
			&& !sample.loadInputScript(data_dir + "/" + script)) {
			fprintf(stderr, "Could not read the script %s\n", script.c_str());
			return 2;
		}
		if (!screenshot.empty())
			sample.setExitScreenshot(screenshot);
		if (!layout.empty())
			sample.setLayout(layout);
		sample.setFormatCheck(checkFormats);
		sample.setStill(still);
		if (movingSlider)
			sample.setMovingSlider(true);
		sample.setSkipUnchanged(!everyFrame && !frames && script.empty());
#ifdef GAMEGUI_HAS_DEVTOOLS
		if (devtools) {
			devtoolsOptions.title = "guitest";
			sample.setDevTools(devtoolsOptions);
		}
#endif
		if (!sample.run(frames))
			return 1;
		if (bench)
			printBenchmark(api, sample);

		if (!screenshot.empty()) {
			if (sample.exitScreenshotSaved())
				printf("Saved %s\n", screenshot.c_str());
			else {
				fprintf(stderr, "Could not save %s\n", screenshot.c_str());
				result = 1;
			}
		}

		if ((frames || !script.empty()) && sample.errorCount()) {
			fprintf(stderr, "The GUI logged %u error(s).\n", sample.errorCount());
			result = 1;
		}
		if (sample.graphics().errors()) {
			fprintf(stderr, "%s reported %u error(s).\n", Graphics::name(api), sample.graphics().errors());
			result = 1;
		}
		if (sample.scriptFailures()) {
			fprintf(stderr, "%u script line(s) failed.\n", sample.scriptFailures());
			result = 1;
		}
		else if (!script.empty())
			printf("Script %s finished.\n", script.c_str());
		if (sample.formatFailures()) {
			fprintf(stderr, "%u texture format swatch(es) came out wrong.\n", sample.formatFailures());
			result = 1;
		}
		// a client's exit code, unless the run failed
		int exitCode = 0;
		if (result == 0 && sample.exitRequested(exitCode))
			result = exitCode;
	}

	return result;
}
