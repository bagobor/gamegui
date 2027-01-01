#include "ui_application.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "ime.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <fstream>
#include <sstream>
#include <functional>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "../common/gui_filesystem.h"
#include "../common/gui_log.h"

#include <guilib/src/keynames.h>

using namespace gui;

namespace
{
	// A static scene for the glass sample. Curved bands give the lenses
	// something to bend when you drag a window across the gallery.
	TexturePtr glassScene(Renderer& renderer)
	{
		constexpr unsigned w = 1536, h = 1152;
		std::vector<unsigned char> rgba(w * h * 4);
		for (unsigned x = 0; x < w; ++x)
		{
			const float u = (float)x / w;
			const float wave = 0.26f + 0.15f * std::cos(5.4f * u + 0.6f);
			const float swell = 0.32f + 0.21f * std::sin(5.8f * u - 1.6f);
			for (unsigned y = 0; y < h; ++y)
			{
				const float v = (float)y / h;
				float r = 35.f + 95.f * u, g = 66.f, b = 180.f;
				auto wash = [&](float red, float green, float blue, float amount) {
					const float a = std::clamp(amount, 0.f, 1.f);
					r += (red - r) * a;
					g += (green - g) * a;
					b += (blue - b) * a;
				};
				const float d = v - wave, e = v - swell;
				wash(60, 226, 249, 1.f - 4.f * std::abs(d + 0.07f));
				wash(239, 156, 230, 1.7f * u - 3.f * v);
				wash(28, 53, 183, (d + 0.018f) * 32.f);
				wash(190, 248, 255, 0.85f - 80.f * std::abs(d + 0.021f));
				wash(0, 194, 226, 1.f - 7.f * std::abs(d - 0.12f));
				wash(255, 144, 134, (0.6f - u) * 2.5f - 6.f * std::abs(e + 0.05f));
				wash(177, 135, 254, 1.f - 5.f * std::abs(e + 0.015f));
				wash(35, 41, 150, e * 18.f);
				wash(144, 190, 255, 0.48f - 54.f * std::abs(e - 0.035f));
				wash(15, 87, 167, 1.f - 5.f * std::abs(e - 0.13f));
				wash(8, 22, 58, (v - 0.38f) * 2.8f);
				auto* pixel = &rgba[(y * w + x) * 4];
				pixel[0] = (unsigned char)r;
				pixel[1] = (unsigned char)g;
				pixel[2] = (unsigned char)b;
				pixel[3] = 255;
			}
		}
		return renderer.createTexture(rgba.data(), rgba.size(), w, h, Texture::PF_RGBA8888);
	}

	/// The system clipboard, through GLFW.
	struct GlfwClipboard : gui::clipboard
	{
		explicit GlfwClipboard(GLFWwindow* w) : window(w) {}
		std::string getText() override
		{
			// GLFW reports "no text on the clipboard" as an error: not one of the GUI's
			const char* text = glfwGetClipboardString(window);
			return text ? text : "";
		}
		void setText(const std::string& text) override { glfwSetClipboardString(window, text.c_str()); }
		GLFWwindow* window;
	};
}

ApplicationGUI::ApplicationGUI(int w, int h, const char* title, const std::string& data_dir, GraphicsAPI api, bool vsync,
	const std::string& scheme, bool headless, float pixelScale)
	: BaseApplicationGLFW(w, h, title, api, vsync, headless, pixelScale)
	, m_data_dir(data_dir)
	, m_scheme(scheme)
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
	// the handler points here
	imeAttach(window, ImeHandler());
	// the swatches' textures must go before their render device
	m_formatSwatches.clear();
	m_formatImages.reset();
	// a capture never handed back is dropped: its client hears so
	m_captures.clear();
#ifdef GAMEGUI_HAS_DEVTOOLS
	// the server drives the automation, which must outlive it
	m_devtools.reset();
#endif
	// the automation must not outlive its system
	m_automation.reset();
	m_system.reset();
	m_render.reset();
	m_render_device.reset();
	m_log.reset();
}

bool ApplicationGUI::run(size_t max_frames)
{
	createGUISystem();
#ifdef GAMEGUI_HAS_DEVTOOLS
	if (m_devtoolsOn && !startDevTools())
		return false;
#endif
	BaseApplicationGLFW::run(max_frames);
	return true;
}

#ifdef GAMEGUI_HAS_DEVTOOLS
bool ApplicationGUI::startDevTools()
{
	std::string error;
	if (!m_devtools->start(error))
	{
		fprintf(stderr, "DevTools: %s\n", error.c_str());
		m_devtools.reset();
		return false;
	}
	// a client that launches the sample reads stdout up to this line
	printf("%s\n", m_devtools->listeningLine().c_str());
	printf("DevTools frontend (open it in Chrome): %s\n", m_devtools->frontendUrl().c_str());
	fflush(stdout);
	return true;
}
#endif

bool ApplicationGUI::exitRequested(int& code) const
{
#ifdef GAMEGUI_HAS_DEVTOOLS
	if (m_devtools)
		return m_devtools->exitRequested(code);
#else
	(void)code;
#endif
	return false;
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

	if (m_scheme == "glass")
		m_render->setGlassBackdrop(glassScene(*m_render), true);

	m_automation.reset();
	if(m_system)
		m_system.reset();

	m_system = std::make_shared<System>(*m_render, m_scheme, nullptr, *m_log);
	// One per system: the replay's input goes through it. Its time stays
	// real: update() ticks the GUI by 1/60 s a frame while a script runs.
	m_automation = std::make_unique<gui::Automation>(*m_system);
	// The DevTools' screenshots ask for frames through it (render() and
	// onFramePixels hand them back).
	m_automation->setFrameCapture([this](gui::Automation::FramePixels done) {
		m_captures.push_back(std::move(done));
	});
#ifdef GAMEGUI_HAS_DEVTOOLS
	// Made before the layout loads: the Console's history starts here, so a
	// client that connects later gets the loading's lines. run() starts it.
	if (m_devtoolsOn)
		m_devtools = std::make_unique<gui::DevTools>(*m_system, m_devtoolsOptions);
#endif
	// GLFW reports presses only: the library pairs them into double clicks
	m_system->setDoubleClickTime(0.4f);
	// A replay keeps the library's own clipboard: a test must not replace
	// what the user has copied. Headless, there is no system clipboard.
	if (!m_replaying && window)
		m_system->setClipboard(std::make_shared<GlfwClipboard>(window));
	// composed text comes from the window; a replay has its own
	if (!m_replaying && window)
	{
		ImeHandler ime;
		ime.compose = [this](const std::string& text, int caret) {
			if (m_system)
				m_system->handleComposition(text, caret);
		};
		ime.end = [this]() {
			if (m_system)
				m_system->handleCompositionEnd();
		};
		ime.caret = [this](float& x, float& y, float& height) {
			gui::Rect rect;
			if (!m_system || !m_system->getTextInputRect(rect))
				return false;
			x = rect.m_left;
			y = rect.m_top;
			height = rect.getHeight();
			return true;
		};
		imeAttach(window, ime);
	}

	if(m_system)
	{
		Cursor& cursor = m_system->getCursor();
		cursor.setType("CursorNormal");
	}

	m_fileWatcher.watch();
	load(m_filename);

	if (m_checkFormats)
		createFormatSwatches();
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
	// A move between displays can change pixel density without a window resize.
	// The frame loop has just polled the framebuffer, even on an idle frame.
	if (m_system && width() && height() && framebufferWidth() && framebufferHeight())
		m_system->getWindowManager().setPixelScale(static_cast<float>(framebufferWidth()) / static_cast<float>(width()));

	if (m_needReload.exchange(false))
	{
		// A replay must not reload: its own shots land in the watched data
		// folder when it runs from there, and a reload throws away the state
		// the next script lines check.
		if (!m_replaying) {
			resetGUISystem();
			m_framecount = 0;
		}
	}

	// a style sheet saved in an editor: the sheet swaps in place, the
	// layout stays. Not during a replay, as above: the script checks what
	// the sheets it started with show.
	std::vector<std::string> sheets;
	{
		std::lock_guard<std::mutex> lock(m_changedSheetsLock);
		sheets.swap(m_changedSheets);
	}
	if (m_system && !m_replaying)
		for (const std::string& file : sheets)
			if (m_system->styles().reload(file))
				printf("Reloaded the style sheet %s\n", file.c_str());

	m_framecount++;
	if(m_system)
	{
		if (m_replaying)
			stepScript();
		else if (!isHeadless())
			pollGamepad((float)frameDt());
		moveSlider();

		// A replayed script counts frames, so the GUI clock follows them.
		m_system->tick(m_replaying ? 1.f / 60.f : (float)frameDt());
#ifdef GAMEGUI_HAS_DEVTOOLS
		// What the clients sent, before the frame is drawn: an edit or a
		// screenshot asked for now shows in this frame.
		if (m_devtools)
			m_devtools->update();
#endif
		++m_drawnFrames;
		if (!m_system->draw())
			++m_unchangedFrames;
	}
}

void ApplicationGUI::benchmarkStarted()
{
	m_drawnFrames = 0;
	m_unchangedFrames = 0;
	m_reuseStart = m_render_device ? m_render_device->vertexReuses() : 0;
	graphics().restartRepaintCount();
}

bool ApplicationGUI::frameUnchanged() const
{
	// a capture is handed a frame drawn after it was asked for, never the
	// one on the screen
	return m_system && !m_system->lastDrawChanged() && !m_needReload.load() && m_pendingShot.empty() && m_captures.empty();
}

namespace
{
	gui::WindowBase* findAny(gui::WindowBase& w, const std::string& name)
	{
		if (w.getName() == name)
			return &w;
		for (const auto& child : w.getChildren())
			if (gui::WindowBase* found = findAny(*child, name))
				return found;
		return nullptr;
	}
}

void ApplicationGUI::applyStill()
{
	if (!m_still || !m_system)
		return;
	gui::WindowBase& root = m_system->getRootWindow();
	m_system->getScriptSystem().ExecuteString("if Gallery then Gallery.showWindowNames = false end", "--still");
	if (gui::WindowBase* fx = findAny(root, "FxScript"))
		fx->setVisible(false);
	m_benchSlider = dynamic_cast<gui::Slider*>(findAny(root, "TestSlider"));
	m_benchProgress = dynamic_cast<gui::Progress*>(findAny(root, "TestProgress"));
	m_benchLabel = dynamic_cast<gui::Label*>(findAny(root, "SliderValue"));
	if (m_movingSlider)
		return;
	if (gui::Editbox* edit = dynamic_cast<gui::Editbox*>(findAny(root, "TestSubEditWindow")))
	{
		edit->setCaretBlink(0.5f);
		edit->setInputFocus(true);
	}
}

// The change lvgl_bench and cegui_bench time in their slider mode: one step of a 0-100% sweep.
// The first gamepad steers the focus: the D-pad and the left stick step
// from control to control, A accepts and B cancels. A direction that is
// held steps again after 0.4 s and then eight times a second.
void ApplicationGUI::pollGamepad(float elapsed)
{
	GLFWgamepadstate pad;
	bool found = false;
	for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST && !found; ++jid)
		found = glfwJoystickIsGamepad(jid) && glfwGetGamepadState(jid, &pad);
	if (!found)
	{
		// a pad that went away lets go of the buttons it held
		m_padHeld = -1;
		if (m_padAccept)
			m_system->handleAction(gui::nav_accept, false);
		if (m_padCancel)
			m_system->handleAction(gui::nav_cancel, false);
		m_padAccept = m_padCancel = false;
		return;
	}

	const float x = pad.axes[GLFW_GAMEPAD_AXIS_LEFT_X];
	const float y = pad.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
	const bool sideways = fabsf(x) > fabsf(y);
	int way = -1;
	if (pad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT] || (sideways && x < -0.6f)) way = gui::nav_left;
	else if (pad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT] || (sideways && x > 0.6f)) way = gui::nav_right;
	else if (pad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP] || (!sideways && y < -0.6f)) way = gui::nav_up;
	else if (pad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN] || (!sideways && y > 0.6f)) way = gui::nav_down;

	bool step = false;
	if (way != m_padHeld)
	{
		m_padHeld = way;
		m_padRepeat = 0.4f;
		step = way >= 0;
	}
	else if (way >= 0)
	{
		m_padRepeat -= elapsed;
		if (m_padRepeat <= 0.f)
		{
			m_padRepeat = 0.125f;
			step = true;
		}
	}
	if (step)
	{
		// the first step takes the focus: with none the library leaves the pad to the game
		if (!m_system->getWindowWithFocus())
		{
			m_system->focusNext();
			m_system->showFocusMark(true);
		}
		else
			m_system->handleNavigation((gui::nav_code)way);
	}

	const bool accept = pad.buttons[GLFW_GAMEPAD_BUTTON_A] == GLFW_PRESS;
	if (accept != m_padAccept)
	{
		m_padAccept = accept;
		m_system->handleAction(gui::nav_accept, accept);
	}
	const bool cancel = pad.buttons[GLFW_GAMEPAD_BUTTON_B] == GLFW_PRESS;
	if (cancel != m_padCancel)
	{
		m_padCancel = cancel;
		m_system->handleAction(gui::nav_cancel, cancel);
	}
}

void ApplicationGUI::moveSlider()
{
	if (!m_movingSlider)
		return;
	m_sliderStep = (m_sliderStep + 1) % 101;
	const float value = m_sliderStep / 100.f;
	if (m_benchSlider)
		m_benchSlider->setScrollPosition(value);
	if (m_benchProgress)
		m_benchProgress->setProgress(value);
	if (m_benchLabel)
		m_benchLabel->setText(std::to_string(m_sliderStep) + "%");
}

void ApplicationGUI::render()
{
	if (m_render) {
		m_render->setOriginalSize(gui::Size(static_cast<float>(width()), static_cast<float>(height())));
	}

	if (m_system)
	{
		m_system->render();
	}

	if (m_checkFormats)
		drawFormatSwatches();

	// The script waits until the frame is complete and saved.
	if (!m_pendingShot.empty())
		requestScreenshot(m_pendingShot);
	// Captures asked for before this frame's System::render get it.
	if (!m_captures.empty())
		requestFramePixels();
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

void ApplicationGUI::onFramePixels(const std::vector<unsigned char>& pixels, int fbWidth, int fbHeight)
{
	// a capture asked for from inside one of these waits for the next frame
	std::vector<gui::Automation::FramePixels> captures;
	captures.swap(m_captures);
	const bool ok = !pixels.empty();
	for (const gui::Automation::FramePixels& done : captures)
		done(ok, pixels, ok ? fbWidth : 0, ok ? fbHeight : 0);
}

bool ApplicationGUI::isFinished()
{
	int code = 0;
	return (m_replaying && m_scriptLine >= m_script.size() && !m_scriptWait) || exitRequested(code);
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
	// a replay must not replace what the user has copied
	if (m_system)
		m_system->setClipboard(nullptr);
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

namespace
{
	// whether the input went through; error says why not
	bool sent(const gui::ActionResult& result, std::string& error)
	{
		if (!result.ok)
			error = result.error;
		return result.ok;
	}

	// what follows the command, without the spaces before it
	std::string restOfLine(std::istream& args)
	{
		std::string text;
		std::getline(args, text);
		const size_t from = text.find_first_not_of(' ');
		return from == std::string::npos ? std::string() : text.substr(from);
	}
}

// Reads where a mouse or touch command points: "<x> <y>", or "<window> [<dx> <dy>]"
// for the middle of a window or an offset from its top left corner. A window
// is named by its path from the root, as in TestWindow.TestButton.
bool ApplicationGUI::scriptTarget(std::istream& args, gui::Target& out, std::string& error)
{
	std::string first;
	if (!(args >> first))
	{
		error = "expected a window name or x y";
		return false;
	}

	out = gui::Target();
	char* end = nullptr;
	const float x = strtof(first.c_str(), &end);
	if (end && !*end)
	{
		float y = 0;
		if (!(args >> y))
		{
			error = "expected y after x";
			return false;
		}
		// on the unit the point falls in, as for a window below
		out.at = gui::point(truncf(x), truncf(y));
		return true;
	}

	std::string unparsed;
	const std::vector<gui::WindowBase*> found = m_automation->query("path:" + first, nullptr, false, unparsed);
	if (found.empty())
	{
		error = "no window named " + first;
		return false;
	}
	out.window = found.front();
	// The replay tests raw input, as a host sends it: a click on a disabled
	// control too, which the GUI must ignore. No check stops it.
	out.force = true;

	const gui::Rect box = m_automation->screenBox(*out.window);
	gui::point at = box.getPosition();
	float dx = 0, dy = 0;
	if (args >> dx >> dy)
		at += gui::point(dx, dy);
	else
		at += gui::point(floorf(box.getWidth() / 2), floorf(box.getHeight() / 2));
	// The replay has always put the mouse on the unit the point falls in;
	// Automation takes the nearest one. Aimed at that unit, a window at a
	// fractional place (a scroll bar's thumb) is pressed where it was, and
	// the screenshots show the hover looks they always showed. A finger
	// went to the exact point before; it goes to that unit now too.
	out.hasOffset = true;
	out.offset = gui::point(truncf(at.x), truncf(at.y)) - box.getPosition();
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
	if (cmd == "move" || cmd == "click" || cmd == "rclick" || cmd == "dblclick")
	{
		gui::Target target;
		if (!scriptTarget(args, target, error))
			return false;
		if (cmd == "move")
			return sent(m_automation->move(target), error);
		// a double click as a host with double clicks of its own sends it
		if (cmd == "dblclick")
			return sent(m_automation->click(target, gui::button_left, 2), error);
		return sent(m_automation->click(target, cmd == "click" ? gui::button_left : gui::button_right), error);
	}
	if (cmd == "down" || cmd == "up")
	{
		std::string which;
		args >> which;
		int button = gui::button_left;
		if (which == "right") button = gui::button_right;
		else if (which == "middle") button = gui::button_middle;
		return sent(cmd == "down" ? m_automation->buttonDown(button) : m_automation->buttonUp(button), error);
	}
	if (cmd == "wheel")
	{
		int delta = 0;
		if (!(args >> delta))
		{
			error = "wheel needs a number";
			return false;
		}
		return sent(m_automation->wheel(delta), error);
	}
	if (cmd == "key" || cmd == "keydown" || cmd == "keyup")
	{
		// a letter or digit, a key's name or a key code (gui::keyFromName)
		std::string name;
		if (!(args >> name))
		{
			error = cmd + " needs a key";
			return false;
		}
		gui::EventArgs::Keys key{};
		if (!gui::keyFromName(name, key, m_system.get()))
		{
			error = "unknown key " + name;
			return false;
		}
		if (cmd == "keydown")
			return sent(m_automation->keyDown(key), error);
		if (cmd == "keyup")
			return sent(m_automation->keyUp(key), error);
		return sent(m_automation->key(key), error);
	}
	if (cmd == "text")
		return sent(m_automation->text(restOfLine(args)), error);

	if (cmd == "compose")
	{
		// text an input method is composing at the caret; no text ends the composing
		return sent(m_automation->compose(restOfLine(args)), error);
	}

	if (cmd == "nav")
	{
		// a step of a pad, or its accept or cancel button pressed and let go
		static const char* const names[] = { "left", "right", "up", "down", "accept", "cancel" };
		std::string what;
		args >> what;
		int code = -1;
		for (int i = 0; i < 6; ++i)
			if (what == names[i])
				code = i;
		if (code < 0)
		{
			error = "nav needs left, right, up, down, accept or cancel";
			return false;
		}
		return sent(m_automation->navigate((gui::nav_code)code), error);
	}

	if (cmd == "touch")
	{
		// a finger: down, move, up or cancel, at a window or at x y
		std::string what;
		args >> what;
		gui::touch_phase phase;
		if (what == "down") phase = gui::touch_began;
		else if (what == "move") phase = gui::touch_moved;
		else if (what == "up") phase = gui::touch_ended;
		else if (what == "cancel") phase = gui::touch_cancelled;
		else
		{
			error = "touch needs down, move, up or cancel";
			return false;
		}
		gui::Target target;
		if (!scriptTarget(args, target, error))
			return false;
		return sent(m_automation->touch(0, phase, target), error);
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
	// the GUI drops composed text on a click: the platform has to as well
	if (!m_replaying && action == GLFW_PRESS)
		imeCancel(window);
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
		const std::string suffix = ".styles";
		if (filename.size() > suffix.size() && filename.compare(filename.size() - suffix.size(), suffix.size(), suffix) == 0) {
			// the watcher's thread: the main loop reloads it
			std::lock_guard<std::mutex> lock(m_changedSheetsLock);
			const bool slash = !dir.empty() && (dir.back() == '/' || dir.back() == '\\');
			m_changedSheets.push_back(slash || dir.empty() ? dir + filename : dir + "/" + filename);
		}
		else
			m_needReload.store(true);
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
	if (m_scheme == "glass" && xml == "guitest/test.xml")
	{
		if (auto* controls = m_system->loadXml(m_system->getRootWindow(), "guitest/glass.xml"))
		{
			// Apply the bottom anchor now that the panel has a parent.
			controls->onMoved();
			if (auto* examples = m_system->find("SkinFields"))
				examples->setVisible(false);
		}
	}
	applyStill();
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

namespace
{
	const char* formatName(Texture::PixelFormat format)
	{
		switch (format) {
		case Texture::PF_RGBA8888:	return "RGBA8888";
		case Texture::PF_RGB888:	return "RGB888";
		case Texture::PF_RGB565:	return "RGB565";
		case Texture::PF_RGBA4444:	return "RGBA4444";
		case Texture::PF_RGB5A1:	return "RGB5A1";
		case Texture::PF_A8:		return "A8";
		case Texture::PF_R8:		return "R8";
		case Texture::PF_RG8:		return "RG8";
		case Texture::PF_R16F:		return "R16F";
		case Texture::PF_RGBA16F:	return "RGBA16F";
		default:					return "?";
		}
	}

	// native-endian bytes of 16-bit words: packed pixels, half floats
	std::vector<unsigned char> words(std::initializer_list<uint16_t> values)
	{
		std::vector<unsigned char> out;
		for (uint16_t v : values) {
			unsigned char b[2];
			memcpy(b, &v, 2);
			out.insert(out.end(), b, b + 2);
		}
		return out;
	}

	enum Backing { NoBacking, Black, Orange };

	struct FormatCase
	{
		const char* name;
		Texture::PixelFormat format;
		std::vector<unsigned char> pixel;	// one pixel, repeated over the texture
		Backing backing;
		unsigned char expected[3];
	};
}

void ApplicationGUI::createFormatSwatches()
{
	m_formatSwatches.clear();
	m_formatImages.reset(new Imageset("formatcheck"));

	const unsigned SIDE = 4;
	auto define = [&](const std::string& name, const std::vector<unsigned char>& pixel, Texture::PixelFormat format,
		Texture::PixelFormat* stored) -> const Image*
	{
		std::vector<unsigned char> data;
		for (unsigned i = 0; i < SIDE * SIDE; ++i)
			data.insert(data.end(), pixel.begin(), pixel.end());
		TexturePtr tex = m_render->createTexture(data.data(), data.size(), SIDE, SIDE, format);
		if (!tex)
			return nullptr;
		if (stored)
			*stored = tex->getPixelFormat();
		SubImage info;
		info.m_ordinal = m_formatImages->AppendTexture(tex);
		info.m_src = Rect(0.f, 0.f, (float)SIDE, (float)SIDE);
		Image::SubImages subs;
		subs.push_back(info);
		m_formatImages->DefineImage(name, Size((float)SIDE, (float)SIDE), subs);
		return m_formatImages->GetImage(name);
	};

	const Image* backings[3] = {
		nullptr,
		define("backing black", { 0, 0, 0, 255 }, Texture::PF_RGBA8888, nullptr),
		define("backing orange", { 200, 100, 50, 255 }, Texture::PF_RGBA8888, nullptr),
	};

	// Extreme channel values only for the packed formats, so the expected
	// bytes do not depend on how a GPU rounds when it widens them.
	const FormatCase cases[] = {
		{ "RGBA8888", Texture::PF_RGBA8888, { 200, 100, 50, 255 }, NoBacking, { 200, 100, 50 } },
		{ "RGB888", Texture::PF_RGB888, { 50, 200, 100 }, NoBacking, { 50, 200, 100 } },
		{ "RGB565", Texture::PF_RGB565, words({ 0xF81F }), NoBacking, { 255, 0, 255 } },
		{ "RGBA4444", Texture::PF_RGBA4444, words({ 0x0FFF }), NoBacking, { 0, 255, 255 } },
		{ "RGB5A1", Texture::PF_RGB5A1, words({ 0xFFC1 }), NoBacking, { 255, 255, 0 } },
		{ "A8 opaque", Texture::PF_A8, { 255 }, Black, { 255, 255, 255 } },
		{ "A8 half", Texture::PF_A8, { 128 }, Black, { 128, 128, 128 } },
		{ "A8 clear", Texture::PF_A8, { 0 }, Orange, { 200, 100, 50 } },
		{ "R8", Texture::PF_R8, { 255 }, NoBacking, { 255, 0, 0 } },
		{ "RG8", Texture::PF_RG8, { 0, 255 }, NoBacking, { 0, 255, 0 } },
		{ "R16F", Texture::PF_R16F, words({ 0x3800 }), NoBacking, { 128, 0, 0 } },
		{ "RGBA16F", Texture::PF_RGBA16F, words({ 0x0000, 0x3800, 0x3C00, 0x3C00 }), NoBacking, { 0, 128, 255 } },
	};

	float x = 16.f;
	for (const FormatCase& c : cases)
	{
		FormatSwatch s;
		s.name = c.name;
		s.image = define(c.name, c.pixel, c.format, &s.stored);
		s.backing = backings[c.backing];
		memcpy(s.expected, c.expected, 3);
		s.rect = Rect(x, 16.f, x + 28.f, 44.f);
		m_formatSwatches.push_back(s);
		x += 36.f;
	}
}

void ApplicationGUI::drawFormatSwatches()
{
	if (!m_render)
		return;
	const Rect clip(0.f, 0.f, (float)width(), (float)height());
	const ColorRect white(Color(1.f, 1.f, 1.f, 1.f));
	for (const FormatSwatch& s : m_formatSwatches)
	{
		if (s.backing)
			m_render->immediateDraw(*s.backing, s.rect, 0.f, clip, white);
		if (s.image)
			m_render->immediateDraw(*s.image, s.rect, 0.f, clip, white);
	}
}

void ApplicationGUI::onLastFrame(const std::vector<unsigned char>& pixels, int fbWidth, int fbHeight)
{
	m_formatFailures = 0;
	m_formatsChecked = true;
	if (fbWidth <= 0 || fbHeight <= 0 || width() <= 0 || pixels.size() < (size_t)fbWidth * fbHeight * 4)
	{
		fprintf(stderr, "texture formats: the frame could not be read back\n");
		m_formatFailures = m_formatSwatches.empty() ? 1u : (unsigned)m_formatSwatches.size();
		return;
	}

	const float scale = (float)fbWidth / (float)width();
	for (const FormatSwatch& s : m_formatSwatches)
	{
		if (!s.image)
		{
			fprintf(stderr, "texture format %-10s could not be created\n", s.name.c_str());
			++m_formatFailures;
			continue;
		}
		const int cx = (int)((s.rect.m_left + s.rect.m_right) * 0.5f * scale);
		const int cy = (int)((s.rect.m_top + s.rect.m_bottom) * 0.5f * scale);
		if (cx < 0 || cx >= fbWidth || cy < 0 || cy >= fbHeight)
		{
			fprintf(stderr, "texture format %-10s is outside the %dx%d frame: make the window larger\n",
				s.name.c_str(), fbWidth, fbHeight);
			++m_formatFailures;
			continue;
		}
		const unsigned char* p = &pixels[((size_t)cy * fbWidth + cx) * 4];
		bool ok = true;
		for (int c = 0; c < 3; ++c)
			ok = ok && std::abs((int)p[c] - (int)s.expected[c]) <= 2;
		if (!ok)
			++m_formatFailures;
		fprintf(ok ? stdout : stderr, "texture format %-10s %s: %3u %3u %3u, expected %3u %3u %3u (stored as %s)\n",
			s.name.c_str(), ok ? "ok    " : "WRONG ", p[0], p[1], p[2],
			s.expected[0], s.expected[1], s.expected[2], formatName(s.stored));
	}
}
