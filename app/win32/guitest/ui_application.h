#pragma once

#include <guilib/guilib.h>
#include "base_application.h"
#include <efsw/efsw.hpp>
#include <iostream>

namespace gui
{
	namespace platform_win32
	{
		class log;
	}
}

class ApplicationGUI : public BaseApplicationGLFW, public efsw::FileWatchListener
{
public:
	ApplicationGUI(int w, int h, const char* title);
	~ApplicationGUI();

	void run();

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
	void onChar(int character, int action);

protected:
	virtual void onWindowSize(int w, int h);

	void update();
	void render();

	const std::string& getActionName(efsw::Action action);
	// efsw changed the last parameter of this callback from a string to a
	// const reference between the copy in external/ and the releases CMake
	// fetches; whichever the base class declares, one of these overrides it.
	void handleFileAction(efsw::WatchID watchid, const std::string& dir, const std::string& filename, efsw::Action action, std::string oldFilename);
	void handleFileAction(efsw::WatchID watchid, const std::string& dir, const std::string& filename, efsw::Action action, const std::string& oldFilename);
	void onFileAction(const std::string& dir, const std::string& filename, const std::string& oldFilename, efsw::Action action);

protected:
	std::string m_filename;

	gui::RenderDevicePtr m_render_device;
	std::shared_ptr<gui::Renderer> m_render;
	std::shared_ptr<gui::System> m_system;
	std::shared_ptr<gui::log> m_log;

	unsigned int m_framecount;

	bool m_active;
	double m_elapsed;

	int mouse_x, mouse_y;
	efsw::FileWatcher m_fileWatcher;
	efsw::WatchID m_watchID;
	bool m_needReload;
};
