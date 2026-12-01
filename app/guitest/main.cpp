#include "ui_application.h"
#include "../common/gui_filesystem.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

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
			"  --renderer <api>     gl, metal or vulkan (default gl); this build has: %s\n"
			"  --data <dir>         GUI data directory (default: ./data, then the source tree's bin/data)\n"
			"  --size <w> <h>       window size (default 1024 768)\n"
			"  --frames <n>         draw n frames, then exit\n"
			"  --screenshot <file>  save the last frame as a PNG before exiting (implies --frames 30)\n"
			"  --script <file>      replay an input script, then exit; looked up in the data\n"
			"                       directory too (try guitest/controls.script)\n"
			"  --check-formats      draw a swatch of every texture format and check the\n"
			"                       colours read back (implies --frames 3)\n"
			"Exits with 1 if the GUI logged an error and --frames or --script was given,\n"
			"if a script line failed, or if a texture format swatch came out wrong.\n"
			"F5 reloads the layout; edits to files in the data directory reload it too.\n",
			availableAPIs().c_str());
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
	std::string screenshot;
	std::string script;
	std::string data_dir;
	GraphicsAPI api = GraphicsAPI::OpenGL;
	bool checkFormats = false;

	for (int i = 1; i < argc; ++i)
	{
		const std::string arg = argv[i];
		if (arg == "--data" && i + 1 < argc) {
			data_dir = argv[++i];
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
		else if (arg == "--screenshot" && i + 1 < argc) {
			screenshot = argv[++i];
		}
		else if (arg == "--script" && i + 1 < argc) {
			script = argv[++i];
		}
		else if (arg == "--check-formats") {
			checkFormats = true;
		}
		else {
			usage();
			return arg == "--help" || arg == "-h" ? 0 : 2;
		}
	}

	if (width <= 0 || height <= 0) {
		usage();
		return 2;
	}
	if (!screenshot.empty() && !frames && script.empty())
		frames = 30;
	if (checkFormats && !frames && script.empty())
		frames = 3;

	if (data_dir.empty())
		data_dir = findDataDir();
	if (data_dir.empty() || !isDataDir(data_dir)) {
		fprintf(stderr, "No GUI data found. Pass the data directory with --data <dir>.\n");
		return 2;
	}
	printf("GUI data: %s\n", data_dir.c_str());

	int result = 0;
	{
		ApplicationGUI sample(width, height, "GUI sample", data_dir, api);
		if (!script.empty()
			&& !sample.loadInputScript(script)
			&& !sample.loadInputScript(data_dir + "/" + script)) {
			fprintf(stderr, "Could not read the script %s\n", script.c_str());
			return 2;
		}
		if (!screenshot.empty())
			sample.setExitScreenshot(screenshot);
		sample.setFormatCheck(checkFormats);
		sample.run(frames);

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
	}

	return result;
}
