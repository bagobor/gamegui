#include "ui_application.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <iostream>
#include <fstream>
#include <sstream>
#include <functional>

#include "../common/gui_filesystem.h"
#include "../common/gui_log.h"

using namespace gui;

ApplicationGUI::ApplicationGUI(int w, int h, const char* title, const std::string& data_dir, GraphicsAPI api, bool vsync)
	: BaseApplicationGLFW(w, h, title, api, vsync)
	, m_data_dir(data_dir)
	, m_framecount(0)
	, m_active(true)
	, m_elapsed(0)
	, mouse_x(0)
	, mouse_y(0)
	, m_watchID(0)
	, m_needReload(false)
	, m_scriptLine(0)
	, m_scriptWait(0)
	, m_scriptFailures(0)
	, m_replaying(false)
{
	m_filename = "guitest/test.xml";
}

ApplicationGUI::~ApplicationGUI()
{
	m_fileWatcher.removeWatch(m_watchID);
	m_system.reset();
	m_render.reset();
	m_render_device.reset();
	m_log.reset();
}

void ApplicationGUI::run(size_t max_frames)
{
	createGUISystem();
	BaseApplicationGLFW::run(max_frames);
}

unsigned ApplicationGUI::errorCount() const
{
	return m_log ? m_log->errors() : 0;
}

void ApplicationGUI::createGUISystem()
{
	filesystem_ptr fs = std::make_shared<platform::filesystem>(m_data_dir);
	m_log = std::make_shared<platform::log>("guitest.log");

	m_watchID = m_fileWatcher.addWatch(fs->get_root_dir(0), this, true);

	m_render_device = graphics().createRenderDevice(fs);
	// The GUI lays out and takes input in window coordinates; the frame loop
	// maps them onto however many pixels the framebuffer has.
	gui::RenderDevice::ViewPort vp = { 0, 0, (unsigned)width(), (unsigned)height() };
	m_render_device->setViewport(vp);
	m_render = std::make_shared<gui::Renderer>(*m_render_device, fs);
	// On a HiDPI display the framebuffer has more pixels than the window has
	// units: let the fonts rasterise their glyphs at that density.
	if (width() > 0)
		m_render->setPixelScale((float)framebufferWidth() / (float)width());

	if(m_system)
		m_system.reset();
	
	m_system = std::make_shared<System>(*m_render, "default", nullptr, *m_log);

	if(m_system)
	{
		Cursor& cursor = m_system->getCursor();
		cursor.setType("CursorNormal");
	}

	m_fileWatcher.watch();
	load(m_filename);
}

void ApplicationGUI::resetGUISystem()
{
	if(m_render)
		m_render->clearRenderList();

	if(m_system)
		m_system->reset();

	load(m_filename);
}

void ApplicationGUI::update()
{
	if (m_needReload) {
		m_needReload = false;
		resetGUISystem();
		m_framecount = 0;
	}

	m_framecount++;
	if(m_system)
	{
		if (m_replaying)
			stepScript();

		// A replayed script counts frames, so the GUI clock follows them.
		m_system->tick(m_replaying ? 1.f / 60.f : (float)frameDt());
		m_system->draw();
	}	
}

void ApplicationGUI::render()
{
	if (m_render) {
		m_render->setOriginalSize(gui::Size(width(), height()));
	}

	if (m_system)
	{
		m_system->render();
	}

	// The script waits until the frame is complete and saved.
	if (!m_pendingShot.empty())
		requestScreenshot(m_pendingShot);
}

void ApplicationGUI::onScreenshot(const std::string& filename, bool ok)
{
	if (!ok)
	{
		fprintf(stderr, "%s: could not save %s\n", m_scriptName.c_str(), filename.c_str());
		++m_scriptFailures;
	}
	if (filename == m_pendingShot)
		m_pendingShot.clear();
}

bool ApplicationGUI::isFinished()
{
	return m_replaying && m_scriptLine >= m_script.size() && !m_scriptWait;
}

bool ApplicationGUI::loadInputScript(const std::string& filename)
{
	std::ifstream in(filename.c_str());
	if (!in) return false;

	m_script.clear();
	std::string line;
	while (std::getline(in, line))
	{
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);
		m_script.push_back(line);
	}

	m_scriptName = filename;
	m_scriptLine = 0;
	m_scriptWait = 0;
	m_replaying = true;
	return true;
}

// Runs script lines until one asks to wait for frames or the script ends.
void ApplicationGUI::stepScript()
{
	if (m_scriptWait)
	{
		--m_scriptWait;
		return;
	}

	while (m_scriptLine < m_script.size() && !m_scriptWait && m_pendingShot.empty())
	{
		const std::string& line = m_script[m_scriptLine++];
		std::string error;
		if (!runScriptLine(line, error))
		{
			fprintf(stderr, "%s:%u: %s\n", m_scriptName.c_str(), (unsigned)m_scriptLine, error.c_str());
			++m_scriptFailures;
		}
	}
}

void ApplicationGUI::sendMouseMove(const gui::point& pt)
{
	gui::event e = {0};
	e.type = gui::event_mouse | gui::mouse_move;
	e.mouse.x = (int)pt.x;
	e.mouse.y = (int)pt.y;
	m_system->handle_event(e);
}

void ApplicationGUI::sendMouseButton(int button, bool down)
{
	gui::event e = {0};
	e.type = gui::event_mouse | gui::mouse_button;
	e.type |= down ? gui::event_key_down : gui::event_key_up;
	e.mouse.button = button;
	m_system->handle_event(e);
}

// Reads where a mouse command points: "<x> <y>", or "<window> [<dx> <dy>]"
// for the middle of a window or an offset from its top left corner. A window
// is named by its path from the root, as in TestWindow.TestButton.
bool ApplicationGUI::scriptTarget(std::istream& args, gui::point& out, std::string& error)
{
	std::string first;
	if (!(args >> first))
	{
		error = "expected a window name or x y";
		return false;
	}

	char* end = 0;
	const float x = strtof(first.c_str(), &end);
	if (end && !*end)
	{
		float y = 0;
		if (!(args >> y))
		{
			error = "expected y after x";
			return false;
		}
		out = gui::point(x, y);
		return true;
	}

	gui::WindowBase* wnd = m_system->find(first);
	if (!wnd)
	{
		error = "no window named " + first;
		return false;
	}

	const gui::Rect area = wnd->getArea();
	out = wnd->transformToRootCoord(area.getPosition());

	float dx = 0, dy = 0;
	if (args >> dx >> dy)
		out += gui::point(dx, dy);
	else
		out += gui::point(floorf(area.getWidth() / 2), floorf(area.getHeight() / 2));
	return true;
}

bool ApplicationGUI::runScriptLine(const std::string& line, std::string& error)
{
	std::istringstream args(line);
	std::string cmd;
	if (!(args >> cmd) || cmd[0] == '#')
		return true;

	if (cmd == "frames")
	{
		unsigned n = 1;
		args >> n;
		m_scriptWait = n;
		return true;
	}
	if (cmd == "shot")
	{
		// taken after this frame is drawn
		if (!(args >> m_pendingShot))
		{
			error = "shot needs a file name";
			return false;
		}
		return true;
	}
	if (cmd == "lua")
	{
		std::string chunk;
		std::getline(args, chunk);
		gui::ScriptSystem& scripts = m_system->getScriptSystem();
		if (!scripts.ExecuteString(chunk, m_scriptName))
		{
			error = scripts.GetLastError();
			return false;
		}
		return true;
	}
	if (cmd == "move" || cmd == "click" || cmd == "rclick")
	{
		gui::point pt;
		if (!scriptTarget(args, pt, error))
			return false;
		sendMouseMove(pt);
		if (cmd != "move")
		{
			const int button = cmd == "click" ? gui::button_left : gui::button_right;
			sendMouseButton(button, true);
			sendMouseButton(button, false);
		}
		return true;
	}
	if (cmd == "down" || cmd == "up")
	{
		std::string which;
		args >> which;
		int button = gui::button_left;
		if (which == "right") button = gui::button_right;
		else if (which == "middle") button = gui::button_middle;
		sendMouseButton(button, cmd == "down");
		return true;
	}
	if (cmd == "wheel")
	{
		int delta = 0;
		if (!(args >> delta))
		{
			error = "wheel needs a number";
			return false;
		}
		gui::event e = {0};
		e.type = gui::event_mouse | gui::mouse_wheel;
		e.mouse.delta = delta;
		m_system->handle_event(e);
		return true;
	}
	if (cmd == "key")
	{
		// a letter or digit, one of the names below, or a key code
		static const struct { const char* name; int key; } names[] = {
			{ "RETURN", gui::EventArgs::K_RETURN }, { "BACK", gui::EventArgs::K_BACK },
			{ "DELETE", gui::EventArgs::K_DELETE }, { "TAB", gui::EventArgs::K_TAB },
			{ "ESCAPE", gui::EventArgs::K_ESCAPE }, { "SPACE", gui::EventArgs::K_SPACE },
			{ "LEFT", gui::EventArgs::K_LEFT }, { "RIGHT", gui::EventArgs::K_RIGHT },
			{ "UP", gui::EventArgs::K_UP }, { "DOWN", gui::EventArgs::K_DOWN },
			{ "HOME", gui::EventArgs::K_HOME }, { "END", gui::EventArgs::K_END },
		};

		std::string name;
		if (!(args >> name))
		{
			error = "key needs a key";
			return false;
		}

		int key = 0;
		for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
			if (name == names[i].name)
				key = names[i].key;
		if (!key && name.size() == 1 && isalnum((unsigned char)name[0]))
			key = toupper((unsigned char)name[0]);
		if (!key)
			key = atoi(name.c_str());
		if (!key)
		{
			error = "unknown key " + name;
			return false;
		}

		gui::event e = {0};
		e.type = gui::event_keyboard | gui::event_key_down;
		e.keyboard.key = (gui::EventArgs::Keys)key;
		m_system->handle_event(e);
		e.type = gui::event_keyboard | gui::event_key_up;
		m_system->handle_event(e);
		return true;
	}
	if (cmd == "text")
	{
		std::string text;
		std::getline(args, text);
		for (size_t i = text.find_first_not_of(' '); i < text.size(); ++i)
		{
			gui::event e = {0};
			e.type = gui::event_char;
			e.text.code = (unsigned char)text[i];
			m_system->handle_event(e);
		}
		return true;
	}

	error = "unknown command " + cmd;
	return false;
}

void ApplicationGUI::onWindowSize(int w, int h) {
	BaseApplicationGLFW::onWindowSize(w, h);

	gui::RenderDevice::ViewPort vp = {0, 0, (unsigned)w, (unsigned)h};

	if (m_render_device) {
		m_render_device->setViewport(vp);
	}

	handleViewportChange();
}

void ApplicationGUI::handleViewportChange()
{
	if(!m_system) return;

	gui::event e = {0};
	e.type = gui::event_viewport_resize;
	m_system->handle_event(e);
}


bool ApplicationGUI::handleMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
{
	if (!m_system) {
		return false;
	}

	gui::event e = {0};
	e.type = gui::event_mouse | gui::mouse_button;
	e.type |= (state == EventArgs::Down) ? gui::event_key_down : gui::event_key_up;

	switch(btn) {
		case EventArgs::Left:
			e.mouse.button = gui::button_left;
			break;
		case EventArgs::Middle:
			e.mouse.button = gui::button_middle;
			break;
		case EventArgs::Right:
			e.mouse.button = gui::button_right;
			break;
	}

	return m_system->handle_event(e);
}

void ApplicationGUI::onMousebutton(int button, int action) {
	if (!m_system || m_replaying || button > 2 || action > 1) return;

	int gui_buttons_map[] = { gui::button_left, gui::button_right, gui::button_middle };
	gui::event_type gui_actions_map[] = { gui::event_key_up, gui::event_key_down };

	gui::event e = { 0 };
	e.type = gui::event_mouse | gui::mouse_button;
	e.type |= gui_actions_map[action];
	e.mouse.button = gui_buttons_map[button];
	m_system->handle_event(e);
}

void ApplicationGUI::onMousepos(int x, int y) {
	mouse_x = x;
	mouse_y = y;

	if (!m_system || m_replaying) return;

	gui::event e = {0};
	e.type = gui::event_mouse | gui::mouse_move;
	e.mouse.x = mouse_x;
	e.mouse.y = mouse_y;
	m_system->handle_event(e);
}

void ApplicationGUI::onMousewheel(int delta) {
	if (!m_system || m_replaying) return;

	gui::event e = {0};
	e.type = gui::event_mouse | gui::mouse_wheel;
	e.mouse.delta = delta;
	m_system->handle_event(e);
}

void ApplicationGUI::handleFileAction(efsw::WatchID, const std::string& dir, const std::string& filename, efsw::Action action, std::string oldFilename)
{
	onFileAction(dir, filename, oldFilename, action);
}

void ApplicationGUI::handleFileAction(efsw::WatchID, const std::string& dir, const std::string& filename, efsw::Action action, const std::string& oldFilename)
{
	onFileAction(dir, filename, oldFilename, action);
}

void ApplicationGUI::onFileAction(const std::string& dir, const std::string& filename, const std::string& oldFilename, efsw::Action action)
{
	if (efsw::Actions::Modified == action) {
		m_needReload = true;
	}
	printf("DIR (%s) FILE (%s to %s) has event %s\n", dir.c_str(), oldFilename.c_str(), filename.c_str(), getActionName(action).c_str());
}

namespace
{
	// The GUI names keys by Windows virtual-key code. GLFW uses the same
	// values for letters and digits; the rest are translated here.
	bool translateKey(int key, gui::EventArgs::Keys& out)
	{
		typedef gui::EventArgs K;
		if ((key >= GLFW_KEY_A && key <= GLFW_KEY_Z) || (key >= GLFW_KEY_0 && key <= GLFW_KEY_9)) {
			out = (K::Keys)key;
			return true;
		}
		if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F24) {
			out = (K::Keys)(K::K_F1 + (key - GLFW_KEY_F1));
			return true;
		}
		if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9) {
			out = (K::Keys)(K::K_NUMPAD0 + (key - GLFW_KEY_KP_0));
			return true;
		}

		switch (key)
		{
		case GLFW_KEY_BACKSPACE:     out = K::K_BACK; break;
		case GLFW_KEY_TAB:           out = K::K_TAB; break;
		case GLFW_KEY_ENTER:
		case GLFW_KEY_KP_ENTER:      out = K::K_RETURN; break;
		case GLFW_KEY_LEFT_SHIFT:
		case GLFW_KEY_RIGHT_SHIFT:   out = K::K_SHIFT; break;
		case GLFW_KEY_LEFT_CONTROL:
		case GLFW_KEY_RIGHT_CONTROL: out = K::K_CONTROL; break;
		case GLFW_KEY_LEFT_ALT:
		case GLFW_KEY_RIGHT_ALT:     out = K::K_MENU; break;
		case GLFW_KEY_LEFT_SUPER:    out = K::K_LWIN; break;
		case GLFW_KEY_RIGHT_SUPER:   out = K::K_RWIN; break;
		case GLFW_KEY_PAUSE:         out = K::K_PAUSE; break;
		case GLFW_KEY_CAPS_LOCK:     out = K::K_CAPITAL; break;
		case GLFW_KEY_ESCAPE:        out = K::K_ESCAPE; break;
		case GLFW_KEY_SPACE:         out = K::K_SPACE; break;
		case GLFW_KEY_PAGE_UP:       out = K::K_PRIOR; break;
		case GLFW_KEY_PAGE_DOWN:     out = K::K_NEXT; break;
		case GLFW_KEY_END:           out = K::K_END; break;
		case GLFW_KEY_HOME:          out = K::K_HOME; break;
		case GLFW_KEY_LEFT:          out = K::K_LEFT; break;
		case GLFW_KEY_UP:            out = K::K_UP; break;
		case GLFW_KEY_RIGHT:         out = K::K_RIGHT; break;
		case GLFW_KEY_DOWN:          out = K::K_DOWN; break;
		case GLFW_KEY_PRINT_SCREEN:  out = K::K_SNAPSHOT; break;
		case GLFW_KEY_INSERT:        out = K::K_INSERT; break;
		case GLFW_KEY_DELETE:        out = K::K_DELETE; break;
		case GLFW_KEY_MENU:          out = K::K_APPS; break;
		case GLFW_KEY_KP_MULTIPLY:   out = K::K_MULTIPLY; break;
		case GLFW_KEY_KP_ADD:        out = K::K_ADD; break;
		case GLFW_KEY_KP_SUBTRACT:   out = K::K_SUBTRACT; break;
		case GLFW_KEY_KP_DECIMAL:    out = K::K_DECIMAL; break;
		case GLFW_KEY_KP_DIVIDE:     out = K::K_DIVIDE; break;
		case GLFW_KEY_NUM_LOCK:      out = K::K_NUMLOCK; break;
		case GLFW_KEY_SCROLL_LOCK:   out = K::K_SCROLL; break;
		case GLFW_KEY_SEMICOLON:     out = K::K_OEM_1; break;
		case GLFW_KEY_EQUAL:         out = K::K_OEM_PLUS; break;
		case GLFW_KEY_COMMA:         out = K::K_OEM_COMMA; break;
		case GLFW_KEY_MINUS:         out = K::K_OEM_MINUS; break;
		case GLFW_KEY_PERIOD:        out = K::K_OEM_PERIOD; break;
		case GLFW_KEY_SLASH:         out = K::K_OEM_2; break;
		case GLFW_KEY_GRAVE_ACCENT:  out = K::K_OEM_3; break;
		case GLFW_KEY_LEFT_BRACKET:  out = K::K_OEM_4; break;
		case GLFW_KEY_BACKSLASH:     out = K::K_OEM_5; break;
		case GLFW_KEY_RIGHT_BRACKET: out = K::K_OEM_6; break;
		case GLFW_KEY_APOSTROPHE:    out = K::K_OEM_7; break;
		default:
			return false;
		}
		return true;
	}
}

void ApplicationGUI::onKey(int key, int action) {
	// F5 reloads the layout and its scripts.
	if (!m_filename.empty() && key == GLFW_KEY_F5 && action == GLFW_PRESS)
	{
		resetGUISystem();
		return;
	}

	if (!m_system || m_replaying) return;

	gui::EventArgs::Keys gui_key;
	if (!translateKey(key, gui_key)) return;

	gui::event e = { 0 };
	e.type = gui::event_keyboard;
	// A held key repeats as further key-down events, as it does on Windows.
	e.type |= (action == GLFW_RELEASE) ? gui::event_key_up : gui::event_key_down;
	e.keyboard.key = gui_key;
	m_system->handle_event(e);
}

void ApplicationGUI::onChar(unsigned int codepoint) {
	if (!m_system || m_replaying) return;

	gui::event e = { 0 };
	e.type = gui::event_char;
	e.text.code = codepoint;
	m_system->handle_event(e);
}

void ApplicationGUI::onFocus(bool focused) {
	if (!m_system || focused || m_replaying) return;

	gui::event e = { 0 };
	e.type = gui::event_focus;
	m_system->handle_event(e);
}

void ApplicationGUI::load(const std::string& xml)
{
	if(!m_system) return;
	m_system->loadXml(xml);
}

const std::string& ApplicationGUI::getActionName(efsw::Action action)
{
	static std::string action_names[] = {
		"Bad Action",
		"Add",
		"Delete",
		"Modified",
		"Moved"
	};
	action = (efsw::Actions::Action)(action < 0 ? 0 : action);
	action = (efsw::Actions::Action)(action <= efsw::Actions::Moved ? action : 0);
	return action_names[action];
}
