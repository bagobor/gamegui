#pragma once

#include <guilib/guilib.h>
#include <guilib/src/automation.h>
#include <guilib/src/imagesetmanager.h>
#ifdef GAMEGUI_HAS_DEVTOOLS
#include <guidevtools/devtools.h>
#endif
#include "base_application.h"
#include <efsw/efsw.hpp>
#include <atomic>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace gui
{
	namespace platform
	{
		class log;
	}
}

class ApplicationGUI : public BaseApplicationGLFW, public efsw::FileWatchListener
{
public:
	/// data_dir holds the GUI data (schemes, imagesets, layouts, scripts).
	/// scheme names the skin: scheme/<name>.scheme picks the default imageset and font.
	/// headless and pixelScale: see BaseApplicationGLFW.
	ApplicationGUI(int w, int h, const char* title, const std::string& data_dir, GraphicsAPI api, bool vsync = true,
		const std::string& scheme = "default", bool headless = false, float pixelScale = 1.f);
	~ApplicationGUI();

	/// Runs until the window closes, a script ends or a DevTools client
	/// asks to exit, or for max_frames frames when not zero. False, with
	/// nothing run, when the DevTools server could not start (the reason
	/// is printed).
	bool run(size_t max_frames = 0);

	/// Number of errors the GUI has logged so far.
	unsigned errorCount() const;

#ifdef GAMEGUI_HAS_DEVTOOLS
	/// Serves the DevTools while run() runs: it prints the listening line
	/// on stdout once the server listens.
	void setDevTools(const gui::DevToolsOptions& options)
	{
		m_devtoolsOptions = options;
		m_devtoolsOn = true;
	}
#endif
	/// Whether a DevTools client asked the sample to exit, and with what
	/// code.
	bool exitRequested(int& code) const;

	/// Loads an input script (see bin/data/guitest/controls.script for the
	/// commands). While one is loaded the sample replays it instead of taking
	/// input from the window, advances the GUI clock by 1/60 s a frame, and
	/// run() returns when the script ends. The input goes through the
	/// system's gui::Automation, its window targets forced (Target::force):
	/// a click on a hidden or disabled window goes out as a host's would.
	bool loadInputScript(const std::string& filename);

	/// Number of script lines that failed: unknown commands, windows or
	/// keys (a key code is 10 to 255), input gui::Automation refused (no
	/// GUI units on the screen yet), and 'lua' lines whose chunk raised an
	/// error.
	unsigned scriptFailures() const { return m_scriptFailures; }

	/// Draws a swatch of every texture format over the GUI and checks the
	/// colours the last frame shows (see --check-formats).
	void setFormatCheck(bool check) { m_checkFormats = check; }

	/// Skips frames in which nothing changed: nothing is drawn or presented
	/// and the window keeps showing the last frame. For interactive runs:
	/// a benchmark, a script or a frame count wants every frame.
	void setSkipUnchanged(bool skip) { m_skipUnchanged = skip; }

	/// A still GUI: the gallery's per-frame overlay and script-drawn line
	/// off, and one edit box focused with a blinking caret, the only thing
	/// that changes (see --still).
	void setStill(bool still) { m_still = still; }
	/// The layout to show in place of the gallery, in the data directory.
	void setLayout(const std::string& file) { m_filename = file; }
	/// --still without the caret: the slider, its progress bar and its label
	/// change every frame, the change lvgl_bench and cegui_bench time (see --moving-slider).
	void setMovingSlider(bool moving) { m_movingSlider = moving; if (moving) m_still = true; }

	/// Frames whose GUI draw changed nothing (System::lastDrawChanged).
	size_t unchangedFrames() const { return m_unchangedFrames; }
	size_t drawnFrames() const { return m_drawnFrames; }
	/// render() calls that drew the last frame's vertices again (a GPU
	/// device on a frame the GUI did not change), since the benchmark began
	size_t vertexReuses() const { return m_render_device ? m_render_device->vertexReuses() - m_reuseStart : 0; }
	/// Swatches that came out wrong, or all of them if the frame could not be
	/// read or the run ended before the last frame.
	unsigned formatFailures() const
	{
		if (m_checkFormats && !m_formatsChecked)
			return m_formatSwatches.empty() ? 1u : (unsigned)m_formatSwatches.size();
		return m_formatFailures;
	}

	virtual void createGUISystem();
	virtual void resetGUISystem();

	bool isFinished() override;

	bool isInitialized() const { return m_system != nullptr; }

	bool handleMouseMove(int x, int y);
	bool handleMouseWheel(int diff);
	bool handleMouseButton(gui::EventArgs::MouseButtons btn, gui::EventArgs::ButtonState state);

	void handleViewportChange();

	void load(const std::string& xml);

	// from BaseApplicationGLFW
	void onMousebutton(int button, int action) override;
	void onMousepos(int x, int y) override;
	void onMousewheel(int delta) override;
	void onKey(int key, int action) override;
	void onChar(unsigned int codepoint) override;
	void onFocus(bool focused) override;

protected:
	void onWindowSize(int w, int h) override;

	void update() override;
	void render() override;
	bool updateBeforeFrame() const override { return m_skipUnchanged && !m_replaying && !m_checkFormats; }
	bool frameUnchanged() const override;
	void benchmarkStarted() override;
	void applyStill();
	void moveSlider();
	void onScreenshot(const std::string& filename, bool ok) override;
	void onFramePixels(const std::vector<unsigned char>& pixels, int width, int height) override;
	bool wantsLastFrame() const override { return m_checkFormats; }
	void onLastFrame(const std::vector<unsigned char>& pixels, int width, int height) override;
	void createFormatSwatches();
	void drawFormatSwatches();

	void stepScript();
	bool runScriptLine(const std::string& line, std::string& error);
	bool scriptTarget(std::istream& args, gui::Target& out, std::string& error);
#ifdef GAMEGUI_HAS_DEVTOOLS
	// Starts the server of m_devtools, which createGUISystem() made, and
	// prints its listening line; false, with the reason printed, when it
	// cannot listen.
	bool startDevTools();
#endif

	const std::string& getActionName(efsw::Action action);
	// efsw changed the last parameter of this callback from a string to a
	// const reference between releases; whichever the base class declares,
	// one of these overrides it.
	void handleFileAction(efsw::WatchID watchid, const std::string& dir, const std::string& filename, efsw::Action action, std::string oldFilename);
	void handleFileAction(efsw::WatchID watchid, const std::string& dir, const std::string& filename, efsw::Action action, const std::string& oldFilename) override;
	void onFileAction(const std::string& dir, const std::string& filename, const std::string& oldFilename, efsw::Action action);

protected:
	std::string m_filename;
	std::string m_data_dir;
	std::string m_scheme;

	gui::RenderDevicePtr m_render_device;
	std::shared_ptr<gui::Renderer> m_render;
	std::shared_ptr<gui::System> m_system;
	// the system's one automation: the replay's input and the DevTools'
	// go through it
	std::unique_ptr<gui::Automation> m_automation;
	// Frames the automation asked for (Automation::captureFrame), handed
	// back with the next frame drawn, which is drawn whether or not it
	// changed.
	std::vector<gui::Automation::FramePixels> m_captures;
#ifdef GAMEGUI_HAS_DEVTOOLS
	gui::DevToolsOptions m_devtoolsOptions;
	bool m_devtoolsOn = false;
	// drives m_automation: the destructor resets it first
	std::unique_ptr<gui::DevTools> m_devtools;
#endif
	std::shared_ptr<gui::platform::log> m_log;

	unsigned int m_framecount;

	bool m_active;
	double m_elapsed;

	int mouse_x, mouse_y;
	efsw::FileWatcher m_fileWatcher;
	efsw::WatchID m_watchID;
	std::atomic<bool> m_needReload;
	std::mutex m_changedSheetsLock;
	std::vector<std::string> m_changedSheets;	// .styles files the watcher saw change

	std::string m_scriptName;
	std::vector<std::string> m_script;
	size_t m_scriptLine;
	unsigned m_scriptWait;
	unsigned m_scriptFailures;
	bool m_replaying;

	// the first gamepad steers the focus
	void pollGamepad(float elapsed);
	int m_padHeld = -1;			// the direction held, a gui::nav_code, or -1
	float m_padRepeat = 0.f;	// seconds until a held direction steps again
	bool m_padAccept = false;
	bool m_padCancel = false;
	std::string m_pendingShot;

	struct FormatSwatch
	{
		std::string name;
		const gui::Image* image = nullptr;
		const gui::Image* backing = nullptr;	// drawn first, opaque
		unsigned char expected[3] = {};
		gui::Rect rect;
		gui::Texture::PixelFormat stored = gui::Texture::PF_INVALID;
	};
	bool m_checkFormats = false;
	bool m_skipUnchanged = false;
	bool m_still = false;
	bool m_movingSlider = false;
	unsigned m_sliderStep = 0;
	gui::Slider* m_benchSlider = nullptr;
	gui::Progress* m_benchProgress = nullptr;
	gui::Label* m_benchLabel = nullptr;
	size_t m_unchangedFrames = 0;
	size_t m_drawnFrames = 0;
	size_t m_reuseStart = 0;
	unsigned m_formatFailures = 0;
	bool m_formatsChecked = false;	// onLastFrame ran
	std::unique_ptr<gui::Imageset> m_formatImages;
	std::vector<FormatSwatch> m_formatSwatches;
};
