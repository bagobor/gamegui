// The browser playground: gamegui compiled to WebAssembly, drawing with the
// software render device into a pixel buffer the page copies to a canvas.
//
// The page (web/playground/) owns the editor and the canvas; this file is the
// library's side of it and runs in a worker (web/assets/gamegui-worker.js), so
// a slow frame never holds up typing. The functions below are all the worker
// calls. Files the page sets with gg_set_file() shadow the data directory
// packed with the build, so the layout being edited never touches a disk.

#include <guilib/guilib.h>
#include <guiplatform/renderer_software.h>

#include "../common/gui_filesystem.h"

#include <emscripten.h>

#include <cstdint>
#include <cstdio>
#include <exception>
#include <map>
#include <memory>
#include <string>
#include <vector>

using gui::software_platform::RenderDeviceSoftware;

// Hands a log line to the page: Module.onGuiLog(level, text), levels as in
// gui::log (0 system, 1 message, 2 warning, 3 error, 4 critical).
EM_JS(void, gg_emit_log, (int level, const char* text), {
	if (Module.onGuiLog)
		Module.onGuiLog(level, UTF8ToString(text));
})

namespace
{
	std::string normalized(std::string name)
	{
		for (char& c : name)
			if (c == '\\') c = '/';
		return name;
	}

	/// The packed data directory, with the page's files on top of it.
	class OverlayFilesystem : public gui::platform::filesystem
	{
	public:
		explicit OverlayFilesystem(const std::string& root) : gui::platform::filesystem(root) {}

		void set(const std::string& name, const std::string& text) { m_files[normalized(name)] = text; }
		void remove(const std::string& name) { m_files.erase(normalized(name)); }

		/// Whether the GUI can read the file, empty or not.
		bool has(const std::string& name)
		{
			const std::string file = normalized(name);
			return m_files.count(file) != 0 || exists(get_root_dir(0) + file);
		}

		std::string load_text(const std::string& filename) override
		{
			auto it = m_files.find(normalized(filename));
			if (it != m_files.end())
				return it->second;
			return gui::platform::filesystem::load_text(filename);
		}

		gui::data_ptr load_binary(const std::string& filename) override
		{
			auto it = m_files.find(normalized(filename));
			if (it == m_files.end())
				return gui::platform::filesystem::load_binary(filename);
			if (it->second.empty())
				return gui::data_ptr();
			return std::make_shared<gui::data>(it->second.data(), it->second.size());
		}

	private:
		std::map<std::string, std::string> m_files;
	};

	class PageLog : public gui::log
	{
	public:
		void write(gui::log::level l, const std::string& msg) override
		{
			if (l >= gui::log::error)
				++errors;
			gg_emit_log((int)l, msg.c_str());
		}
		unsigned errors = 0;
	};

	/// The page's clipboard, as far as the worker sees it: the page hands
	/// over the text of a paste event before the paste key, and collects
	/// copied text after each key (gg_take_clipboard).
	struct PageClipboard : gui::clipboard
	{
		std::string text;
		bool changed = false;
		std::string getText() override { return text; }
		void setText(const std::string& t) override { text = t; changed = true; }
	};

	struct Playground
	{
		std::shared_ptr<OverlayFilesystem> fs;
		PageLog log;
		std::shared_ptr<RenderDeviceSoftware> device;
		std::shared_ptr<gui::Renderer> renderer;
		std::shared_ptr<gui::System> system;
		std::shared_ptr<PageClipboard> clipboard = std::make_shared<PageClipboard>();
		bool macKeys = false;		// Command and Option, not Control

		void applyKeys()
		{
			if (!system)
				return;
			if (macKeys)
				system->setShortcutKeys(gui::WIN, gui::MENU);
			else
				system->setShortcutKeys(gui::CONTROL, gui::CONTROL);
		}

		int width = 0, height = 0;	// GUI units (CSS pixels)
		float scale = 1.f;			// buffer pixels per GUI unit
		bool pointerInside = false;	// the GUI draws the cursor only then

		/// A layout may show the cursor itself (the gallery does), so while
		/// the pointer is away the cursor is also parked outside the frame.
		void showCursor()
		{
			gui::Cursor& cursor = system->getCursor();
			cursor.setType("CursorNormal");
			cursor.setVisible(pointerInside);
			if (!pointerInside)
				cursor.setPosition(gui::point(-1000.f, -1000.f));
		}
		std::vector<uint8_t> frame;	// RGBA, top row first
		std::string text;			// what gg_get_file() last returned
		std::string textInput;		// what gg_text_input() last returned
		int textSeq = 0;			// the page's last text field edit applied

		int pixelWidth() const { return (int)(width * scale + 0.5f); }
		int pixelHeight() const { return (int)(height * scale + 0.5f); }

		void applyViewport()
		{
			gui::RenderDevice::ViewPort vp = { 0, 0, (unsigned)width, (unsigned)height };
			device->setViewport(vp);
			frame.assign((size_t)pixelWidth() * pixelHeight() * 4, 0);
		}

		void send(gui::event& e)
		{
			if (system)
				system->handle_event(e);
		}
	};

	Playground g;

	void appendJsonString(std::string& out, const std::string& text)
	{
		out += '"';
		for (unsigned char c : text)
		{
			if (c == '"' || c == '\\')
			{
				out += '\\';
				out += (char)c;
			}
			else if (c < 0x20)
			{
				char hex[8];
				std::snprintf(hex, sizeof(hex), "\\u%04x", c);
				out += hex;
			}
			else
				out += (char)c;
		}
		out += '"';
	}

	void appendRect(std::string& out, const gui::Rect& r)
	{
		char buf[96];
		std::snprintf(buf, sizeof(buf), "%.1f,%.1f,%.1f,%.1f", r.m_left, r.m_top, r.getWidth(), r.getHeight());
		out += buf;
	}

	/// Text input state as JSON for the page's hidden field.
	std::string textInputJson()
	{
		gui::System& sys = *g.system;
		gui::TextInputState st;
		const bool wants = sys.wantsTextInput() && sys.getTextInputState(st);
		std::string out = "{\"seq\":" + std::to_string(g.textSeq) + ",\"wants\":" + (wants ? "true" : "false");
		if (wants)
		{
			out += ",\"text\":";
			appendJsonString(out, st.text);
			out += ",\"start\":" + std::to_string(st.selectionStart)
				+ ",\"end\":" + std::to_string(st.selectionEnd)
				+ ",\"caret\":" + std::to_string(st.caret)
				+ ",\"multi\":" + (st.multiLine ? "true" : "false")
				+ ",\"numeric\":" + (st.numeric ? "true" : "false")
				+ ",\"password\":" + (st.password ? "true" : "false");
			gui::Rect caret;
			if (sys.getTextInputRect(caret))
			{
				out += ",\"rect\":[";
				appendRect(out, caret);
				out += "]";
			}
		}
		std::vector<gui::System::TextInputArea> areas;
		sys.getTextInputAreas(areas);
		out += ",\"areas\":[";
		for (size_t i = 0; i < areas.size(); ++i)
		{
			if (i)
				out += ',';
			out += '[';
			appendRect(out, areas[i].rect);
			const int flags = (areas[i].multiLine ? 1 : 0) | (areas[i].numeric ? 2 : 0) | (areas[i].password ? 4 : 0)
				| (areas[i].focused ? 8 : 0) | (areas[i].cover ? 16 : 0);
			out += ',' + std::to_string(flags) + ']';
		}
		out += "]}";
		return out;
	}

	// Nothing the page calls may let an exception out: it would abort the module.
	template <class F>
	bool guarded(const char* what, F&& body)
	{
		try {
			body();
			return true;
		} catch (const std::exception& e) {
			g.log.write(gui::log::error, std::string(what) + ": " + e.what());
		} catch (...) {
			g.log.write(gui::log::error, std::string(what) + ": unknown exception");
		}
		return false;
	}
}

extern "C" {

/// Creates the GUI system for a view of width x height GUI units drawn at
/// scale buffer pixels per unit (the page passes devicePixelRatio). Fonts
/// rasterise at that density, so a new scale means calling this again.
EMSCRIPTEN_KEEPALIVE int gg_init(int width, int height, float scale)
{
	return guarded("init", [&] {
		g.system.reset();
		g.renderer.reset();
		g.device.reset();
		if (!g.fs)
			g.fs = std::make_shared<OverlayFilesystem>("/data");

		g.width = width > 0 ? width : 1;
		g.height = height > 0 ? height : 1;
		g.scale = scale > 0 ? scale : 1.f;

		g.device = std::make_shared<RenderDeviceSoftware>(g.fs);
		// One thread: a page without cross-origin isolation has no threads
		// that share memory, and GitHub Pages cannot send those headers.
		g.device->setThreadCount(1);
		g.applyViewport();

		g.renderer = std::make_shared<gui::Renderer>(*g.device, g.fs);
		g.renderer->setPixelScale(g.scale);

		g.system = std::make_shared<gui::System>(*g.renderer, "default", nullptr, g.log);
		g.system->setClipboard(g.clipboard);
		// the browser reports presses only
		g.system->setDoubleClickTime(0.4f);
		g.applyKeys();
		g.showCursor();
	}) ? 1 : 0;
}

/// The view changed size (GUI units); the scale stays.
EMSCRIPTEN_KEEPALIVE void gg_resize(int width, int height)
{
	if (!g.system || width <= 0 || height <= 0)
		return;
	guarded("resize", [&] {
		g.width = width;
		g.height = height;
		g.applyViewport();
		gui::event e = { 0 };
		e.type = gui::event_viewport_resize;
		g.send(e);
	});
}

/// Sets a file that shadows the packed data, e.g. "playground/layout.xml".
EMSCRIPTEN_KEEPALIVE void gg_set_file(const char* name, const char* text)
{
	if (!g.fs)
		g.fs = std::make_shared<OverlayFilesystem>("/data");
	g.fs->set(name, text ? text : "");
}

EMSCRIPTEN_KEEPALIVE void gg_remove_file(const char* name)
{
	if (g.fs)
		g.fs->remove(name);
}

/// A text file as the GUI sees it; empty if there is none. The pointer is
/// good until the next call.
EMSCRIPTEN_KEEPALIVE const char* gg_get_file(const char* name)
{
	g.text.clear();
	if (g.fs)
		g.text = g.fs->load_text(name);
	return g.text.c_str();
}

/// 1 if the GUI can read the file: one the page set, or one packed with the build.
EMSCRIPTEN_KEEPALIVE int gg_has_file(const char* name)
{
	return g.fs && g.fs->has(name) ? 1 : 0;
}

/// Drops every window and the script state, then loads a layout. Fonts,
/// imagesets and textures stay loaded unless complete is set, so an edit to
/// the layout does not rasterise every glyph again. Returns 1 if the layout
/// loaded; what went wrong arrives through the log.
EMSCRIPTEN_KEEPALIVE int gg_load(const char* layout, int complete)
{
	if (!g.system)
		return 0;
	bool loaded = false;
	guarded("load", [&] {
		g.renderer->clearRenderList();
		g.system->reset(complete != 0, true);
		g.showCursor();
		loaded = g.system->loadXml(layout) != nullptr;
	});
	return loaded ? 1 : 0;
}

/// Errors logged since the module started.
EMSCRIPTEN_KEEPALIVE unsigned gg_error_count()
{
	return g.log.errors;
}

/// Advances the GUI by dt seconds and draws it. Returns the frame: rows of
/// RGBA8, top row first, gg_frame_width() x gg_frame_height() pixels.
EMSCRIPTEN_KEEPALIVE const uint8_t* gg_frame(double dt)
{
	if (!g.system || g.frame.empty())
		return nullptr;

	RenderDeviceSoftware::Target target;
	target.pixels = g.frame.data();
	target.width = (unsigned)g.pixelWidth();
	target.height = (unsigned)g.pixelHeight();
	target.stride = (size_t)target.width * 4;
	target.order = RenderDeviceSoftware::RGBA;
	// The sample's background, (0.32, 0.33, 0.35).
	RenderDeviceSoftware::clear(target, 82, 84, 89, 255);

	g.device->beginFrame(target);
	guarded("frame", [&] {
		g.system->tick((float)dt);
		g.system->draw();
		g.renderer->setOriginalSize(gui::Size((float)g.width, (float)g.height));
		g.system->render();
	});
	g.device->endFrame();
	return g.frame.data();
}

EMSCRIPTEN_KEEPALIVE int gg_frame_width() { return g.pixelWidth(); }
EMSCRIPTEN_KEEPALIVE int gg_frame_height() { return g.pixelHeight(); }

EMSCRIPTEN_KEEPALIVE void gg_mouse_move(int x, int y)
{
	// gg_init failed: there is no cursor to move
	if (!g.system)
		return;
	guarded("mouse move", [&] {
		gui::event e = { 0 };
		e.type = gui::event_mouse | gui::mouse_move;
		e.mouse.x = x;
		e.mouse.y = y;
		g.send(e);
		// The page says the pointer left by moving it far outside.
		g.pointerInside = x > -1000;
		g.system->getCursor().setVisible(g.pointerInside);
	});
}

/// button: 0 left, 1 middle, 2 right, as the browser numbers them.
EMSCRIPTEN_KEEPALIVE void gg_mouse_button(int button, int down)
{
	if (button < 0 || button > 2)
		return;
	guarded("mouse button", [&] {
		static const int buttons[] = { gui::button_left, gui::button_middle, gui::button_right };
		gui::event e = { 0 };
		e.type = gui::event_mouse | gui::mouse_button;
		e.type |= down ? gui::event_key_down : gui::event_key_up;
		e.mouse.button = buttons[button];
		g.send(e);
	});
}

/// A finger on the view. phase: 0 down, 1 moved, 2 lifted, 3 taken away
/// by the browser. The first finger down works the pointer, and scrolls
/// what scrolls under it when it drags up or down.
EMSCRIPTEN_KEEPALIVE void gg_touch(int id, int phase, int x, int y)
{
	if (!g.system || phase < 0 || phase > 3)
		return;
	guarded("touch", [&] {
		gui::event e = { 0 };
		e.type = gui::event_touch;
		e.touch.id = id;
		e.touch.phase = phase;
		e.touch.x = (float)x;
		e.touch.y = (float)y;
		g.send(e);
	});
}

/// A gamepad. code: 0 left, 1 right, 2 up, 3 down (a step: send it with
/// down set), 4 accept, 5 cancel (send the press and the release).
EMSCRIPTEN_KEEPALIVE void gg_nav(int code, int down)
{
	if (!g.system || code < gui::nav_left || code > gui::nav_cancel)
		return;
	guarded("pad", [&] {
		// the first step takes the focus: with none the library leaves the pad to the game
		if (code <= gui::nav_down && down && !g.system->getWindowWithFocus())
		{
			g.system->focusNext();
			g.system->showFocusMark(true);
			return;
		}
		gui::event e = { 0 };
		e.type = gui::event_navigate | (down ? gui::event_key_down : gui::event_key_up);
		e.navigate.code = code;
		g.send(e);
	});
}

EMSCRIPTEN_KEEPALIVE void gg_mouse_wheel(int delta)
{
	guarded("mouse wheel", [&] {
		gui::event e = { 0 };
		e.type = gui::event_mouse | gui::mouse_wheel;
		e.mouse.delta = delta;
		g.send(e);
	});
}

/// key is a Windows virtual-key code, which is what KeyboardEvent.keyCode holds.
EMSCRIPTEN_KEEPALIVE void gg_key(int key, int down)
{
	guarded("key", [&] {
		gui::event e = { 0 };
		e.type = gui::event_keyboard;
		e.type |= down ? gui::event_key_down : gui::event_key_up;
		e.keyboard.key = (gui::EventArgs::Keys)key;
		g.send(e);
	});
}

EMSCRIPTEN_KEEPALIVE void gg_char(unsigned int codepoint)
{
	guarded("char", [&] {
		gui::event e = { 0 };
		e.type = gui::event_char;
		e.text.code = codepoint;
		g.send(e);
	});
}

/// An input method's unfinished text, shown at the caret; caret counts its
/// characters. 0 when the focused box shows none.
EMSCRIPTEN_KEEPALIVE int gg_composition(const char* text, int caret)
{
	bool shown = false;
	if (g.system)
		guarded("composition", [&] { shown = g.system->handleComposition(text ? text : "", caret); });
	return shown ? 1 : 0;
}

/// The composing ended: the final text follows as characters.
EMSCRIPTEN_KEEPALIVE void gg_composition_end()
{
	if (g.system)
		guarded("composition end", [&] { g.system->handleCompositionEnd(); });
}

/// mac: the page runs on an Apple system, where shortcuts take Command and
/// words take Option.
EMSCRIPTEN_KEEPALIVE void gg_set_keys(int mac)
{
	g.macKeys = mac != 0;
	g.applyKeys();
}

/// The text of a paste event: put on the GUI's clipboard, then pasted with
/// the command key and V, as if typed.
EMSCRIPTEN_KEEPALIVE void gg_paste(const char* text)
{
	if (!g.system)
		return;
	guarded("paste", [&] {
		g.clipboard->text = text ? text : "";
		const gui::EventArgs::Keys command = g.macKeys ? gui::EventArgs::K_LWIN : gui::EventArgs::K_CONTROL;
		// A command key the user holds for the paste stays down when this
		// is done: the next shortcut (an undo) needs it. Only a paste from
		// the browser's menu, with no key held, presses it here.
		const bool held = g.system->isSysKeyPressed(g.macKeys ? gui::WIN : gui::CONTROL);
		auto key = [&](gui::EventArgs::Keys k, bool down) {
			gui::event e = { 0 };
			e.type = gui::event_keyboard | (down ? gui::event_key_down : gui::event_key_up);
			e.keyboard.key = k;
			g.send(e);
		};
		if (!held)
			key(command, true);
		key(gui::EventArgs::K_V, true);
		key(gui::EventArgs::K_V, false);
		if (!held)
			key(command, false);
	});
}

/// The text the GUI copied since the last call, or null when it copied
/// nothing. The page writes it to the real clipboard.
EMSCRIPTEN_KEEPALIVE const char* gg_take_clipboard()
{
	if (!g.clipboard->changed)
		return nullptr;
	g.clipboard->changed = false;
	return g.clipboard->text.c_str();
}

/// Text input state as JSON if it changed since the last call, else null.
EMSCRIPTEN_KEEPALIVE const char* gg_text_input()
{
	if (!g.system)
		return nullptr;
	const char* result = nullptr;
	guarded("text input", [&] {
		std::string now = textInputJson();
		if (now == g.textInput)
			return;
		g.textInput.swap(now);
		result = g.textInput.c_str();
	});
	return result;
}

/// Field edit: text replaces UTF-16 units [start, end), then selects anchor..caret.
EMSCRIPTEN_KEEPALIVE void gg_text_edit(int start, int end, const char* text, int anchor, int caret, int seq)
{
	if (!g.system)
		return;
	guarded("text edit", [&] {
		g.textSeq = seq;
		if (start < 0 || end < start || anchor < 0 || caret < 0)
			return;
		// refused: the page resets the field from the next state
		if (g.system->replaceTextInput((size_t)start, (size_t)end, text ? text : ""))
			g.system->setTextInputSelection((size_t)anchor, (size_t)caret);
	});
}

/// The page's text field moved its caret or selection.
EMSCRIPTEN_KEEPALIVE void gg_text_select(int anchor, int caret, int seq)
{
	if (!g.system)
		return;
	guarded("text select", [&] {
		g.textSeq = seq;
		if (anchor >= 0 && caret >= 0)
			g.system->setTextInputSelection((size_t)anchor, (size_t)caret);
	});
}

/// Keyboard covers the view below visibleBottom; returns how far the caret stays covered.
EMSCRIPTEN_KEEPALIVE float gg_text_reveal(float visibleBottom)
{
	float rest = 0.f;
	if (g.system)
		guarded("text reveal", [&] { rest = g.system->revealTextInput(visibleBottom); });
	return rest;
}

/// The canvas lost the keyboard.
EMSCRIPTEN_KEEPALIVE void gg_blur()
{
	guarded("blur", [&] {
		gui::event e = { 0 };
		e.type = gui::event_focus;
		g.send(e);
	});
}

} // extern "C"
