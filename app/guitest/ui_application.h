#pragma once

#include <guilib/guilib.h>
#include "base_application.h"
#include <efsw/efsw.hpp>
#include <iostream>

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
	ApplicationGUI(int w, int h, const char* title, const std::string& data_dir);
	~ApplicationGUI();

	/// Runs until the window closes, or for max_frames frames when not zero.
	void run(size_t max_frames = 0);

	/// Number of errors the GUI has logged so far.
	unsigned errorCount() const;

	virtual void createGUISystem();
	virtual void resetGUISystem();

	virtual bool isFinished();

	bool isInitialized() const { return m_system != 0; }

	bool handleMouseMove(int x, int y);
	bool handleMouseWheel(int diff);
	bool handleMouseButton(gui::EventArgs::MouseButtons btn, gui::EventArgs::ButtonState state);

	void handleViewportChange();

	void load(const std::string& xml);

	// from BaseApplicationGLFW
	void onMousebutton(int button, int action);
	void onMousepos(int x, int y);
	void onMousewheel(int delta);
	void onKey(int key, int action);
	void onChar(unsigned int codepoint);
	void onFocus(bool focused);

protected:
	virtual void onWindowSize(int w, int h);

	void update();
	void render();

	const std::string& getActionName(efsw::Action action);
	// efsw changed the last parameter of this callback from a string to a
	// const reference between releases; whichever the base class declares,
	// one of these overrides it.
	void handleFileAction(efsw::WatchID watchid, const std::string& dir, const std::string& filename, efsw::Action action, std::string oldFilename);
	void handleFileAction(efsw::WatchID watchid, const std::string& dir, const std::string& filename, efsw::Action action, const std::string& oldFilename);
	void onFileAction(const std::string& dir, const std::string& filename, const std::string& oldFilename, efsw::Action action);

protected:
	std::string m_filename;
	std::string m_data_dir;

	gui::RenderDevicePtr m_render_device;
	std::shared_ptr<gui::Renderer> m_render;
	std::shared_ptr<gui::System> m_system;
	std::shared_ptr<gui::platform::log> m_log;

	unsigned int m_framecount;

	bool m_active;
	double m_elapsed;

	int mouse_x, mouse_y;
	efsw::FileWatcher m_fileWatcher;
	efsw::WatchID m_watchID;
	bool m_needReload;
};
