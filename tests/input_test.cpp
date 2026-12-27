// Keyboard, clipboard and focus behaviour of the controls, driven through
// System the way a host drives it: keys with their modifiers held, clicks at
// cursor positions.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/button.h"
#include "src/checkbox.h"
#include "src/combobox.h"
#include "src/dragcontainer.h"
#include "src/list.h"
#include "src/menu.h"
#include "src/scriptbridge.h"
#include "src/scrollpane.h"
#include "src/slider.h"
#include "src/editbox.h"
#include "src/eventtypes.h"
#include "src/framewindow.h"
#include "src/panel.h"
#include "src/label.h"
#include "src/utils.h"
#include "test_support.h"

#include <cstdio>
#include <memory>
#include <string>

using namespace test_support;

namespace
{
	std::string g_root;

	typedef gui::EventArgs K;

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;

		explicit Fixture(const char* scheme = "default")
			: fs(std::make_shared<DiskFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, scheme, nullptr, log)
		{
			// cursor positions in the units the windows are laid out in
			renderer.setOriginalSize(renderer.getViewportSize());
			gui::event resized = { 0 };
			resized.type = gui::event_viewport_resize;
			system.handle_event(resized);
			// the same shortcuts on every platform the test runs on
			system.setShortcutKeys(gui::CONTROL, gui::CONTROL);
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		// what a host sends
		bool hold(K::Keys k)
		{
			gui::event e = { 0 };
			e.type = gui::event_keyboard | gui::event_key_down;
			e.keyboard.key = k;
			return system.handle_event(e);
		}
		void release(K::Keys k)
		{
			gui::event e = { 0 };
			e.type = gui::event_keyboard | gui::event_key_up;
			e.keyboard.key = k;
			system.handle_event(e);
		}
		bool character(unsigned int code)
		{
			gui::event e = { 0 };
			e.type = gui::event_char;
			e.text.code = code;
			return system.handle_event(e);
		}
		void mouseMove(float x, float y)
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_move;
			e.mouse.x = (int)x;
			e.mouse.y = (int)y;
			system.handle_event(e);
		}
		void mouseButton(bool down, int button = gui::button_left)
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_button | (down ? gui::event_key_down : gui::event_key_up);
			e.mouse.button = button;
			system.handle_event(e);
		}
		void mouseDouble(int button = gui::button_left)
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_dbclick;
			e.mouse.button = button;
			system.handle_event(e);
		}
		void mouseWheel(int delta)
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_wheel;
			e.mouse.delta = delta;
			system.handle_event(e);
		}
		void click(float x, float y)
		{
			mouseMove(x, y);
			mouseButton(true);
			mouseButton(false);
		}
		void focusLost()
		{
			gui::event e = { 0 };
			e.type = gui::event_focus;
			system.handle_event(e);
		}

		void key(K::Keys k)
		{
			hold(k);
			release(k);
		}
		void key(K::Keys k, int times)
		{
			for (int i = 0; i < times; ++i)
				key(k);
		}
		/// One key with modifiers held around it.
		void chord(K::Keys mod, K::Keys k)
		{
			hold(mod); key(k); release(mod);
		}
		void chord(K::Keys mod1, K::Keys mod2, K::Keys k)
		{
			hold(mod1); hold(mod2); key(k); release(mod2); release(mod1);
		}
	};

	struct ProbeEdit : gui::Editbox
	{
		using gui::Editbox::Editbox;
		float extent(const std::string& t) const { return m_font->getFormattedTextExtent(gui::UTF8ToUTF16(t), gui::Rect(), m_format); }
		size_t caret() const { return m_caretPos; }
		size_t selStart() const { return m_selectionStart; }
		size_t selEnd() const { return m_selectionEnd; }
		/// The cursor position over the text, x from its left edge.
		gui::point textPoint(float x) const { return m_area.getPosition() + gui::point(x + m_editOffset, 4.f); }
		std::string shown() const { return gui::UTF16ToUTF8(shownText()); }
		size_t shownCaretPos() const { return shownCaret(); }
		/// The cursor position over a line of a multi-line box, x from its left edge.
		gui::point linePoint(size_t line, float x) { return m_area.getPosition() + gui::point(4.f + x, LinesMargin + (line + 0.5f) * lineHeight() - m_scrollY); }
		float lineWidth(size_t line) { const Line l = lines()[line]; return lineX(l, l.end); }
		size_t undoDepth() const { return m_undo.size(); }
		/// Where the caret is drawn, from the text's left edge.
		float caretX() { gui::point at; float h = 0.f; caretPlace(at, h); return at.x - 4.f - m_editOffset; }
		gui::Font& font() const { return *m_font; }
		std::vector<std::pair<float, float> > spans(size_t from, size_t to) const
		{
			std::vector<std::pair<float, float> > out;
			m_font->getTextSpans(shownText(), from, to, out);
			return out;
		}
	};

	/// A focused edit box 300 wide at the top left of the root window.
	struct EditFixture : Fixture
	{
		std::shared_ptr<ProbeEdit> edit;

		EditFixture() : edit(std::make_shared<ProbeEdit>(system, "Edit"))
		{
			system.getRootWindow().addChildWindow(edit.get());
			edit->setFont("Default");
			edit->setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(300.f, 24.f)));
			edit->setMaxLength(100);
			system.queryInputFocus(edit.get());
		}

		void type(const wchar_t* text) { edit->onChar(text); }
	};

	void test_editbox_character_consumption()
	{
		EditFixture fx;
		CHECK(fx.character('a'), "the host sees that the edit box consumed the character");
		CHECK(fx.edit->getText() == "a", "the edit box inserted the character once");
		fx.system.queryInputFocus(nullptr);
		CHECK(!fx.character('b'), "without focus the host keeps the character");
	}

	void test_editbox_shift_selection()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;

		edit.setText("hello world");
		fx.hold(K::K_SHIFT);
		fx.key(K::K_LEFT, 5);
		fx.release(K::K_SHIFT);
		CHECK(edit.selStart() == 6 && edit.selEnd() == 11, "shift: Shift+Left extends the selection");
		fx.type(L"X");
		CHECK(edit.getText() == "hello X", "shift: typing replaces what Shift selected");

		edit.setText("abcd");
		fx.hold(K::K_SHIFT);
		fx.key(K::K_LEFT, 2);
		fx.key(K::K_RIGHT);
		fx.release(K::K_SHIFT);
		CHECK(edit.selStart() == 3 && edit.selEnd() == 4, "shift: Shift+Right shrinks a selection made leftwards");
		fx.type(L"z");
		CHECK(edit.getText() == "abcz", "shift: the anchor stays where the selection started");

		edit.setText("abc");
		fx.chord(K::K_SHIFT, K::K_HOME);
		CHECK(edit.selStart() == 0 && edit.selEnd() == 3, "shift: Shift+Home selects to the start");
		fx.key(K::K_DELETE);
		CHECK(edit.getText().empty(), "shift: Delete removes it");

		edit.setText("abc");
		fx.key(K::K_HOME);
		fx.chord(K::K_SHIFT, K::K_END);
		CHECK(edit.selStart() == 0 && edit.selEnd() == 3, "shift: Shift+End selects to the end");

		// a plain arrow drops the selection and leaves the caret at its edge
		edit.setText("abcd");
		edit.setSelection(1, 3);
		fx.key(K::K_LEFT);
		CHECK(edit.selStart() == edit.selEnd(), "arrows: Left drops the selection");
		fx.type(L"z");
		CHECK(edit.getText() == "azbcd", "arrows: Left puts the caret at the selection's start");
		edit.setText("abcd");
		edit.setSelection(1, 3);
		fx.key(K::K_RIGHT);
		fx.type(L"z");
		CHECK(edit.getText() == "abczd", "arrows: Right puts the caret at the selection's end");

		// a surrogate pair is one step
		const std::string face = "\xF0\x9F\x98\x80";
		edit.setText("a" + face);
		fx.chord(K::K_SHIFT, K::K_LEFT);
		CHECK(edit.selStart() == 1 && edit.selEnd() == 3, "shift: one step selects a whole surrogate pair");
	}

	void test_editbox_words()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;

		edit.setText("one two  three");
		fx.key(K::K_HOME);
		fx.chord(K::K_CONTROL, K::K_RIGHT);
		CHECK(edit.caret() == 3, "words: the word key and Right stop after the word");
		fx.chord(K::K_CONTROL, K::K_RIGHT);
		CHECK(edit.caret() == 7, "words: and after the next one");
		fx.chord(K::K_CONTROL, K::K_RIGHT);
		CHECK(edit.caret() == 14, "words: spaces are skipped on the way");
		fx.chord(K::K_CONTROL, K::K_RIGHT);
		CHECK(edit.caret() == 14, "words: the end of the text stops it");
		fx.chord(K::K_CONTROL, K::K_LEFT);
		CHECK(edit.caret() == 9, "words: Left stops before the word");
		fx.chord(K::K_CONTROL, K::K_LEFT);
		CHECK(edit.caret() == 4, "words: and before the one in front of it");

		edit.setText("one two");
		fx.chord(K::K_CONTROL, K::K_SHIFT, K::K_LEFT);
		CHECK(edit.selStart() == 4 && edit.selEnd() == 7, "words: with Shift a word is selected");
		fx.key(K::K_BACK);
		CHECK(edit.getText() == "one ", "words: and Backspace removes it");

		edit.setText("one two");
		fx.chord(K::K_CONTROL, K::K_BACK);
		CHECK(edit.getText() == "one ", "words: the word key and Backspace remove the word before the caret");
		fx.key(K::K_HOME);
		fx.chord(K::K_CONTROL, K::K_DELETE);
		CHECK(edit.getText() == " ", "words: the word key and Delete remove the word after it");

		// punctuation is not a word
		edit.setText("a, b");
		fx.key(K::K_HOME);
		fx.chord(K::K_CONTROL, K::K_RIGHT);
		fx.chord(K::K_CONTROL, K::K_RIGHT);
		CHECK(edit.caret() == 4, "words: punctuation is stepped over");

		// a password box gives no word boundaries away
		edit.setText("one two");
		edit.setPassword(true);
		fx.chord(K::K_CONTROL, K::K_LEFT);
		CHECK(edit.caret() == 0, "words: a password box moves to the start");
		fx.chord(K::K_CONTROL, K::K_RIGHT);
		CHECK(edit.caret() == 7, "words: and to the end");
		edit.setPassword(false);

		// a read-only box moves its caret and deletes nothing
		edit.setText("one two");
		edit.setReadOnly(true);
		fx.chord(K::K_CONTROL, K::K_BACK);
		CHECK(edit.getText() == "one two", "words: a read-only box keeps its text");
		edit.setReadOnly(false);
	}

	void test_editbox_select_all()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;

		edit.setText("abc");
		fx.chord(K::K_CONTROL, K::K_A);
		CHECK(edit.selStart() == 0 && edit.selEnd() == 3, "select all: the command key and A select the text");
		fx.type(L"x");
		CHECK(edit.getText() == "x", "select all: typing replaces it");

		// A alone selects nothing
		edit.setText("abc");
		fx.key(K::K_A);
		CHECK(edit.selStart() == edit.selEnd(), "select all: A without the command key selects nothing");

		// AltGr is Control and Alt to Windows and to browsers: it types a
		// character and is no shortcut
		edit.setText("abc");
		fx.hold(K::K_CONTROL);
		fx.hold(K::K_MENU);
		fx.key(K::K_A);
		CHECK(edit.selStart() == edit.selEnd(), "altgr: Control with Alt and A selects nothing");
		fx.type(L"\x0105");
		fx.key(K::K_Z);
		fx.release(K::K_MENU);
		fx.release(K::K_CONTROL);
		CHECK(edit.getText() == "abc\xC4\x85", "altgr: the character joins the text, and Z with it undoes nothing");
		fx.hold(K::K_CONTROL);
		fx.hold(K::K_MENU);
		fx.key(K::K_LEFT);
		fx.release(K::K_MENU);
		fx.release(K::K_CONTROL);
		CHECK(edit.caret() == 3, "altgr: nor is it the word key");
		fx.chord(K::K_CONTROL, K::K_A);
		CHECK(edit.selStart() == 0 && edit.selEnd() == 4, "altgr: Control alone is the command key still");

		// the keys a Mac host reports
		fx.system.setShortcutKeys(gui::WIN, gui::MENU);
		edit.setText("one two");
		fx.chord(K::K_CONTROL, K::K_A);
		CHECK(edit.selStart() == edit.selEnd(), "mac keys: Control is not the command key");
		fx.chord(K::K_LWIN, K::K_A);
		CHECK(edit.selStart() == 0 && edit.selEnd() == 7, "mac keys: Command and A select the text");
		fx.key(K::K_END);
		fx.chord(K::K_MENU, K::K_LEFT);
		CHECK(edit.caret() == 4, "mac keys: Option and Left move by a word");
		fx.chord(K::K_LWIN, K::K_LEFT);
		CHECK(edit.caret() == 0, "mac keys: Command and Left move to the start");
		fx.chord(K::K_LWIN, K::K_SHIFT, K::K_RIGHT);
		CHECK(edit.selStart() == 0 && edit.selEnd() == 7, "mac keys: with Shift, Command and Right select to the end");

		// a window that loses the host's focus forgets the held keys
		fx.hold(K::K_LWIN);
		fx.focusLost();
		CHECK(!fx.system.isCommandKeyPressed(), "focus lost: no modifier stays held");
	}

	void test_editbox_mouse()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;

		auto click = [&](float x)
		{
			const gui::point pt = edit.textPoint(x);
			fx.click(pt.x, pt.y);
		};

		edit.setText("one two three");
		const float inTwo = 4.f + edit.extent("one t") + 1.f;
		click(inTwo);
		fx.mouseDouble();
		CHECK(edit.selStart() == 4 && edit.selEnd() == 7, "mouse: a double click selects the word under the cursor");
		// the release that ends the double click keeps it
		fx.mouseButton(false);
		CHECK(edit.selStart() == 4 && edit.selEnd() == 7, "mouse: and the button's release keeps it");
		fx.type(L"2");
		CHECK(edit.getText() == "one 2 three", "mouse: typing replaces the word");

		// Shift and a click select from the caret to the click
		edit.setText("one two three");
		fx.key(K::K_HOME);
		fx.hold(K::K_SHIFT);
		click(4.f + edit.extent("one two") + 1.f);
		fx.release(K::K_SHIFT);
		CHECK(edit.selStart() == 0 && edit.selEnd() >= 7 && edit.selEnd() <= 8, "mouse: Shift and a click select from the caret");

		// a host that sends no double clicks leaves finding them to the system
		edit.setText("one two three");
		fx.system.setDoubleClickTime(0.4f);
		click(inTwo);
		CHECK(edit.selStart() == edit.selEnd(), "mouse: one click selects nothing");
		fx.system.tick(0.1f);
		click(inTwo);
		CHECK(edit.selStart() == 4 && edit.selEnd() == 7, "mouse: two quick clicks are a double click");
		fx.system.tick(0.1f);
		click(inTwo);
		CHECK(edit.selStart() == edit.selEnd(), "mouse: a third click is a click");
		fx.system.tick(1.f);
		click(inTwo);
		CHECK(edit.selStart() == edit.selEnd(), "mouse: two slow clicks are two clicks");
		fx.system.tick(1.f);
		fx.system.setDoubleClickTime(0.f);

		// a password box selects everything
		edit.setText("one two");
		edit.setPassword(true);
		click(8.f);
		fx.mouseDouble();
		CHECK(edit.selStart() == 0 && edit.selEnd() == 7, "mouse: a double click in a password box selects it all");
	}

	struct TestClipboard : gui::clipboard
	{
		std::string text;
		int sets = 0;
		std::string getText() override { return text; }
		void setText(const std::string& t) override { text = t; ++sets; }
	};

	void test_editbox_clipboard()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;

		// with no host clipboard the system keeps the text
		edit.setText("hello world");
		edit.setSelection(0, 5);
		fx.chord(K::K_CONTROL, K::K_C);
		CHECK(fx.system.getClipboardText() == "hello", "clipboard: the command key and C copy the selection");
		CHECK(edit.getText() == "hello world", "clipboard: copying changes nothing");
		fx.key(K::K_END);
		fx.chord(K::K_CONTROL, K::K_V);
		CHECK(edit.getText() == "hello worldhello", "clipboard: the command key and V paste at the caret");
		edit.setSelection(0, 6);
		fx.chord(K::K_CONTROL, K::K_X);
		CHECK(edit.getText() == "worldhello" && fx.system.getClipboardText() == "hello ",
			"clipboard: the command key and X cut the selection");
		fx.type(L"_");
		CHECK(edit.getText() == "_worldhello", "clipboard: the caret is where the cut text was");
		edit.selectAll();
		fx.chord(K::K_CONTROL, K::K_V);
		CHECK(edit.getText() == "hello ", "clipboard: pasting replaces the selection");
		fx.type(L"!");
		CHECK(edit.getText() == "hello !", "clipboard: the caret is after the pasted text");

		// a host clipboard takes over
		std::shared_ptr<TestClipboard> clip = std::make_shared<TestClipboard>();
		fx.system.setClipboard(clip);
		clip->text = "from host";
		edit.setText("");
		fx.chord(K::K_CONTROL, K::K_V);
		CHECK(edit.getText() == "from host", "clipboard: text comes from the host's clipboard");
		edit.setSelection(0, 4);
		fx.chord(K::K_CONTROL, K::K_C);
		CHECK(clip->text == "from" && clip->sets == 1, "clipboard: and goes to it");

		// nothing selected: the clipboard is left alone
		edit.clearSelection();
		fx.chord(K::K_CONTROL, K::K_C);
		fx.chord(K::K_CONTROL, K::K_X);
		CHECK(clip->text == "from" && clip->sets == 1, "clipboard: copying no selection keeps the clipboard");

		// the older shortcuts
		edit.setText("abc");
		edit.selectAll();
		fx.hold(K::K_CONTROL);
		CHECK(fx.hold(K::K_INSERT), "clipboard: Control and Insert consume the press");
		fx.release(K::K_INSERT);
		fx.release(K::K_CONTROL);
		CHECK(clip->text == "abc", "clipboard: Control and Insert copy");
		fx.key(K::K_END);
		fx.hold(K::K_SHIFT);
		CHECK(fx.hold(K::K_INSERT), "clipboard: Shift and Insert consume the press");
		fx.release(K::K_INSERT);
		fx.release(K::K_SHIFT);
		CHECK(edit.getText() == "abcabc", "clipboard: Shift and Insert paste");
		edit.setSelection(0, 2);
		fx.chord(K::K_SHIFT, K::K_DELETE);
		CHECK(edit.getText() == "cabc" && clip->text == "ab", "clipboard: Shift and Delete cut");

		// one line only
		clip->text = "a\r\nb\tc\x01" "d";
		edit.setText("");
		edit.paste();
		CHECK(edit.getText() == "a b cd", "clipboard: line breaks and tabs paste as spaces, control characters not at all");

		// MaxLength cuts the pasted text, never inside a character
		const std::string face = "\xF0\x9F\x98\x80";
		edit.setMaxLength(5);
		edit.setText("abc");
		clip->text = "defgh";
		edit.paste();
		CHECK(edit.getText() == "abcde", "clipboard: pasted text is cut at MaxLength");
		edit.setMaxLength(4);
		edit.setText("abc");
		clip->text = face + "x";
		edit.paste();
		CHECK(edit.getText() == "abc", "clipboard: a pair that does not fit is not pasted by half");
		edit.selectAll();
		clip->text = "wxyz12";
		edit.paste();
		CHECK(edit.getText() == "wxyz", "clipboard: the selection it replaces makes room");
		edit.setMaxLength(100);

		// a numeric box takes digits only
		edit.setText("");
		edit.setNumeric(true);
		fx.type(L"12");
		clip->text = "3a";
		edit.paste();
		CHECK(edit.getText() == "12", "clipboard: a numeric box refuses text that is not all digits");
		clip->text = "34";
		edit.paste();
		CHECK(edit.getText() == "1234", "clipboard: and takes digits");
		edit.setNumeric(false);

		// a password box gives nothing to the clipboard
		edit.setText("secret");
		edit.setPassword(true);
		clip->text = "kept";
		edit.selectAll();
		fx.chord(K::K_CONTROL, K::K_C);
		fx.chord(K::K_CONTROL, K::K_X);
		CHECK(clip->text == "kept" && edit.getText() == "secret", "clipboard: a password box copies and cuts nothing");
		fx.key(K::K_END);
		fx.chord(K::K_CONTROL, K::K_V);
		CHECK(edit.getText() == "secretkept", "clipboard: it still takes pasted text");
		edit.setPassword(false);

		// a read-only box copies, and neither cuts nor pastes
		edit.setText("fixed");
		edit.setReadOnly(true);
		edit.selectAll();
		fx.chord(K::K_CONTROL, K::K_C);
		CHECK(clip->text == "fixed", "clipboard: a read-only box copies");
		clip->text = "new";
		fx.chord(K::K_CONTROL, K::K_X);
		fx.chord(K::K_CONTROL, K::K_V);
		CHECK(edit.getText() == "fixed" && clip->text == "new", "clipboard: and neither cuts nor pastes");
		edit.setReadOnly(false);

		// the letter alone does none of this
		edit.setText("abc");
		edit.selectAll();
		fx.key(K::K_X);
		fx.key(K::K_V);
		CHECK(edit.getText() == "abc", "clipboard: X and V without the command key do nothing");

		fx.system.setClipboard(nullptr);
		CHECK(fx.system.getClipboardText() == "hello ", "clipboard: without the host's the system's own text is back");
	}

	/// Loads a control from its template into parent at the given place.
	template <class T>
	T* make(Fixture& fx, gui::WindowBase& parent, const char* file, const char* name, float x, float y, float w, float h)
	{
		T* wnd = dynamic_cast<T*>(fx.system.loadXml(parent, file));
		if (!wnd)
			return nullptr;
		wnd->setName(name);
		wnd->setArea(gui::Rect(gui::point(x, y), gui::Size(w, h)));
		return wnd;
	}

	/// The largest alpha among the quads of the last frame, 0 to 255.
	unsigned frameAlpha(Fixture& fx)
	{
		fx.system.draw();
		fx.system.render();
		unsigned top = 0;
		for (const gui::QuadInfo& q : fx.device.drawn)
			top = (std::max)(top, (unsigned)((q.topLeftCol >> 24) & 0xFF));
		return top;
	}

	void test_checkbox_keyboard_activation()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		auto* first = make<gui::Checkbox>(fx, root, "base\\checkbox.xml", "First", 10.f, 10.f, 120.f, 16.f);
		auto* second = make<gui::Checkbox>(fx, root, "base\\checkbox.xml", "Second", 10.f, 40.f, 120.f, 16.f);
		if (!CHECK(first && second, "created two checkboxes"))
			return;
		fx.system.queryInputFocus(first);
		fx.hold(K::K_SPACE);
		fx.key(K::K_TAB);
		CHECK(fx.system.getWindowWithFocus() == second, "Tab moved focus to the second checkbox");
		fx.release(K::K_SPACE);
		CHECK(!first->isChecked() && !second->isChecked(), "releasing Space after Tab leaves both checkboxes alone");

		second->setChecked(false);
		fx.hold(K::K_RETURN);
		fx.key(K::K_TAB, 2);
		CHECK(fx.system.getWindowWithFocus() == second, "Tab brought focus back to the second checkbox");
		fx.release(K::K_RETURN);
		CHECK(!second->isChecked(), "losing focus cancels a pending press even if focus returns");
		fx.key(K::K_SPACE);
		CHECK(second->isChecked(), "a fresh press and release toggles the focused checkbox");
	}

	void test_disabled()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::Checkbox* check = make<gui::Checkbox>(fx, root, "base\\checkbox.xml", "Check", 10.f, 10.f, 120.f, 16.f);
		gui::Editbox* edit = make<gui::Editbox>(fx, root, "base\\editbox.xml", "Edit", 10.f, 40.f, 200.f, 24.f);
		if (!CHECK(check && edit, "disabled: makes the controls")) return;
		check->setChecked(false);
		edit->setText("");

		fx.click(14.f, 14.f);
		CHECK(check->isChecked(), "disabled: an enabled check box takes a click");

		// a press that is taken away (a finger that goes on to scroll does
		// it) leaves the box unpressed: the release toggles nothing
		fx.mouseMove(14.f, 14.f);
		fx.mouseButton(true);
		fx.system.queryCaptureInput(nullptr);
		fx.mouseButton(false);
		CHECK(check->isChecked(), "check box: a press that was taken away toggles nothing");
		fx.mouseMove(14.f, 14.f);
		fx.mouseButton(true);
		check->setEnabled(false);
		check->setEnabled(true);
		fx.mouseButton(false);
		CHECK(check->isChecked(), "check box: nor one the box was disabled under");

		// a release over a disabled window still ends the press that could
		// have become a drag: no drag starts once the button is up
		gui::Button* drag = make<gui::Button>(fx, root, "base\\button.xml", "Drag", 300.f, 300.f, 100.f, 30.f);
		if (!CHECK(drag != nullptr, "disabled: makes a button to drag")) return;
		drag->setDraggable(true);
		fx.mouseMove(320.f, 310.f);
		fx.mouseButton(true);
		drag->setEnabled(false);
		fx.mouseButton(false);
		fx.mouseMove(500.f, 500.f);
		CHECK(!fx.system.getDragContainer()->getVisible(), "disabled: a release over a disabled window ends the press");
		root.remove(root.child("Drag"));
		fx.mouseMove(14.f, 14.f);
		check->setEnabled(false);
		CHECK(!check->isEnabled() && !check->getEnabled(), "disabled: the window says so");
		fx.click(14.f, 14.f);
		CHECK(check->isChecked(), "disabled: a disabled check box takes none");
		check->setEnabled(true);
		fx.click(14.f, 14.f);
		CHECK(!check->isChecked(), "disabled: enabled again it does");

		// the keyboard: a disabled window loses the focus and gets none
		fx.click(20.f, 50.f);
		CHECK(fx.system.getWindowWithFocus() == edit, "disabled: an enabled box takes the focus");
		fx.character('a');
		edit->setEnabled(false);
		CHECK(fx.system.getWindowWithFocus() == nullptr, "disabled: disabling the focused window drops the focus");
		fx.character('b');
		fx.click(20.f, 50.f);
		fx.character('c');
		CHECK(edit->getText() == "a", "disabled: a disabled box takes no typing");
		CHECK(fx.system.getWindowWithFocus() == nullptr, "disabled: and no focus from a click");
		CHECK(!fx.system.queryInputFocus(edit), "disabled: nor when asked for it");
		edit->setEnabled(true);

		// inside a disabled window everything is disabled
		gui::Panel* panel = make<gui::Panel>(fx, root, "base\\panel.xml", "Panel", 300.f, 10.f, 200.f, 100.f);
		if (!CHECK(panel != nullptr, "disabled: makes a panel")) return;
		gui::Checkbox* inner = make<gui::Checkbox>(fx, *panel, "base\\checkbox.xml", "Inner", 10.f, 10.f, 120.f, 16.f);
		if (!CHECK(inner != nullptr, "disabled: makes a check box in it")) return;
		inner->setChecked(false);
		panel->setEnabled(false);
		CHECK(inner->getEnabled() && !inner->isEnabled(), "disabled: a window in a disabled one is disabled, its own setting kept");
		fx.click(314.f, 24.f);
		CHECK(!inner->isChecked(), "disabled: and takes no click");
		panel->setEnabled(true);
		fx.click(314.f, 24.f);
		CHECK(inner->isChecked(), "disabled: until the outer one is enabled");

		// a press on a disabled window does not fall through to the one behind
		gui::Checkbox* behind = make<gui::Checkbox>(fx, root, "base\\checkbox.xml", "Behind", 10.f, 200.f, 120.f, 16.f);
		gui::Panel* cover = make<gui::Panel>(fx, root, "base\\panel.xml", "Cover", 0.f, 190.f, 200.f, 40.f);
		if (!CHECK(behind && cover, "disabled: makes a covered check box")) return;
		behind->setChecked(false);
		cover->setEnabled(false);
		fx.click(14.f, 204.f);
		CHECK(!behind->isChecked(), "disabled: a press on a disabled window stops there");
		cover->setVisible(false);

		// Tab steps over a disabled sibling
		gui::Editbox* second = make<gui::Editbox>(fx, root, "base\\editbox.xml", "Second", 10.f, 70.f, 200.f, 24.f);
		gui::Editbox* third = make<gui::Editbox>(fx, root, "base\\editbox.xml", "Third", 10.f, 100.f, 200.f, 24.f);
		if (!CHECK(second && third, "disabled: makes more boxes")) return;
		second->setEnabled(false);
		fx.system.queryInputFocus(edit);
		for (int i = 0; i < 8 && fx.system.getWindowWithFocus() != third; ++i)
		{
			fx.key(K::K_TAB);
			CHECK(fx.system.getWindowWithFocus() != second, "disabled: Tab never stops on a disabled window");
		}
		CHECK(fx.system.getWindowWithFocus() == third, "disabled: Tab reaches the window after it");
		fx.system.queryInputFocus(nullptr);

		// drawn fainter: at the scheme's disabled opacity once the fade is over
		second->setVisible(false);
		third->setVisible(false);
		edit->setVisible(false);
		panel->setVisible(false);
		behind->setVisible(false);
		check->setText("Check");
		const unsigned full = frameAlpha(fx);
		CHECK(full == 255, "disabled: an enabled window draws opaque");
		check->setEnabled(false);
		frameAlpha(fx);		// the frame the fade starts in
		fx.system.tick(2.f);
		const unsigned faint = frameAlpha(fx);
		CHECK(faint >= 92 && faint <= 102, "disabled: a disabled one at 38 percent");
		check->setEnabled(true);
		frameAlpha(fx);
		fx.system.tick(2.f);
		CHECK(frameAlpha(fx) == 255, "disabled: and opaque again when enabled");
	}

	bool near(float a, float b, float by = 0.011f) { return a > b - by && a < b + by; }

	void test_slider_keys()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::Slider* slider = make<gui::Slider>(fx, root, "base\\slider.xml", "Slider", 10.f, 10.f, 210.f, 16.f);
		if (!CHECK(slider != nullptr, "slider: makes one")) return;

		// a press on the thumb gives the slider the focus
		fx.click(14.f, 18.f);
		CHECK(fx.system.getWindowWithFocus() == slider, "slider: a press on its thumb focuses it");
		slider->setScrollPosition(0.f);

		fx.key(K::K_RIGHT);
		CHECK(near(slider->getScrollPosition(), 0.05f), "slider: Right is one step");
		fx.key(K::K_UP);
		CHECK(near(slider->getScrollPosition(), 0.10f), "slider: Up grows it too");
		fx.key(K::K_LEFT);
		fx.key(K::K_DOWN);
		CHECK(near(slider->getScrollPosition(), 0.f), "slider: Left and Down take it back");
		fx.key(K::K_LEFT);
		CHECK(near(slider->getScrollPosition(), 0.f), "slider: and stop at the start");
		fx.key(K::K_PRIOR);
		CHECK(near(slider->getScrollPosition(), 0.25f), "slider: Page Up is five steps");
		fx.key(K::K_NEXT);
		CHECK(near(slider->getScrollPosition(), 0.f), "slider: Page Down five back");
		fx.key(K::K_END);
		CHECK(near(slider->getScrollPosition(), 1.f), "slider: End is the far end");
		fx.key(K::K_RIGHT);
		CHECK(near(slider->getScrollPosition(), 1.f), "slider: where Right stops");
		fx.key(K::K_HOME);
		CHECK(near(slider->getScrollPosition(), 0.f), "slider: Home is the start");

		slider->setStepSize(0.2f);
		fx.key(K::K_RIGHT);
		CHECK(near(slider->getScrollPosition(), 0.2f), "slider: the step is the slider's own");

		// a key it has no use for is not taken
		gui::event e = { 0 };
		e.type = gui::event_keyboard | gui::event_key_down;
		e.keyboard.key = K::K_F4;
		CHECK(!fx.system.handle_event(e), "slider: other keys are left alone");
	}

	void test_scrollpane_keys()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::ScrollPane* pane = make<gui::ScrollPane>(fx, root, "base\\scrollpane.xml", "Pane", 10.f, 10.f, 200.f, 100.f);
		if (!CHECK(pane != nullptr, "scroll pane: makes one")) return;
		gui::ScrollBar* bar = dynamic_cast<gui::ScrollBar*>(pane->child("scrollbar").get());
		if (!CHECK(bar != nullptr, "scroll pane: has its bar")) return;

		auto page = std::make_shared<gui::WindowBase>(fx.system, "Page");
		page->setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(180.f, 500.f)));
		page->setVisible(true);
		root.add(page);
		pane->setTarget(page.get());
		gui::Button* button = make<gui::Button>(fx, *page, "base\\button.xml", "Button", 10.f, 10.f, 80.f, 24.f);
		if (!CHECK(button != nullptr, "scroll pane: makes a button in it")) return;

		// the keys a focused window inside has no use for scroll the pane
		fx.system.queryInputFocus(button);
		fx.key(K::K_DOWN);
		CHECK(near(bar->getScrollPosition(), 0.1f), "scroll pane: Down from a button inside is one step");
		fx.key(K::K_UP);
		CHECK(near(bar->getScrollPosition(), 0.f), "scroll pane: Up is one back");
		fx.key(K::K_NEXT);
		// 100 of 500 in sight: a page is 90 of the 400 to scroll
		CHECK(near(bar->getScrollPosition(), 0.225f), "scroll pane: Page Down is nine tenths of what is in sight");
		CHECK(near(page->getArea().m_top, -90.f) || (page->getArea().m_top < -89.f && page->getArea().m_top > -91.f),
			"scroll pane: and the page moves with it");
		fx.key(K::K_END);
		CHECK(near(bar->getScrollPosition(), 1.f), "scroll pane: End is the bottom");
		fx.key(K::K_PRIOR);
		CHECK(near(bar->getScrollPosition(), 0.775f), "scroll pane: Page Up a page back");
		fx.key(K::K_HOME);
		CHECK(near(bar->getScrollPosition(), 0.f), "scroll pane: Home is the top");

		// the button still gets its own keys
		fx.key(K::K_SPACE);
		CHECK(near(bar->getScrollPosition(), 0.f), "scroll pane: the button's own keys do not scroll");

		// Left and Right are not a bar's that runs down
		gui::event e = { 0 };
		e.type = gui::event_keyboard | gui::event_key_down;
		e.keyboard.key = K::K_RIGHT;
		CHECK(!fx.system.handle_event(e), "scroll pane: Right is left alone");

		// showRect scrolls as little as it takes
		pane->showRect(gui::Rect(0.f, 300.f, 100.f, 320.f));
		CHECK(near(bar->getScrollPosition(), 220.f / 400.f), "scroll pane: a part below comes to the bottom edge");
		pane->showRect(gui::Rect(0.f, 250.f, 100.f, 270.f));
		CHECK(near(bar->getScrollPosition(), 220.f / 400.f), "scroll pane: a part in sight moves nothing");
		pane->showRect(gui::Rect(0.f, 40.f, 100.f, 60.f));
		CHECK(near(bar->getScrollPosition(), 40.f / 400.f), "scroll pane: a part above comes to the top edge");

		// a page that fits takes no keys
		page->setSize(gui::Size(180.f, 80.f));
		e.keyboard.key = K::K_NEXT;
		CHECK(!fx.system.handle_event(e), "scroll pane: nothing to scroll, nothing taken");
	}

	void test_list_keys()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::ListBox* list = make<gui::ListBox>(fx, root, "base\\listbox.xml", "List", 10.f, 10.f, 150.f, 10.f);
		if (!CHECK(list != nullptr, "list: makes one")) return;
		const char* names[] = { "one", "two", "three", "four", "five" };
		for (const char* name : names)
			list->addItem(name);
		int clicks = 0;
		struct : gui::events::listener {} l;
		l.subscribe<gui::events::ClickEvent>([&](gui::events::ClickEvent) { ++clicks; }, list);

		CHECK(list->isTabStop(), "list: is a tab stop");
		fx.system.queryInputFocus(list);
		CHECK(list->getSelectedIndex() == -1, "list: starts with nothing selected");
		fx.key(K::K_DOWN);
		CHECK(list->getSelectedIndex() == 0, "list: Down selects the first item");
		fx.key(K::K_DOWN, 2);
		CHECK(list->getSelectedIndex() == 2 && list->getSelectedItem()->getText() == "three", "list: Down goes down");
		fx.key(K::K_UP);
		CHECK(list->getSelectedIndex() == 1, "list: Up goes up");
		fx.key(K::K_END);
		CHECK(list->getSelectedIndex() == 4, "list: End is the last item");
		fx.key(K::K_DOWN);
		CHECK(list->getSelectedIndex() == 4, "list: where Down stops");
		fx.key(K::K_HOME);
		CHECK(list->getSelectedIndex() == 0, "list: Home is the first");
		fx.key(K::K_UP);
		CHECK(list->getSelectedIndex() == 0, "list: where Up stops");
		fx.key(K::K_NEXT);
		CHECK(list->getSelectedIndex() == 4, "list: Page Down in a list shown whole is its end");
		fx.key(K::K_PRIOR);
		CHECK(list->getSelectedIndex() == 0, "list: Page Up its start");

		fx.key(K::K_DOWN);
		fx.key(K::K_RETURN);
		CHECK(clicks == 1, "list: Return clicks the selected item");
		fx.key(K::K_SPACE);
		CHECK(clicks == 2, "list: Space too");

		// the cursor leaving a focused list leaves the selection
		const gui::Rect area = list->getArea();
		fx.mouseMove(area.m_left + 20.f, area.m_top + 10.f);
		fx.mouseMove(600.f, 600.f);
		CHECK(list->getSelectedIndex() >= 0, "list: a focused list keeps its selection when the cursor leaves");
		fx.system.queryInputFocus(nullptr);
		fx.mouseMove(area.m_left + 20.f, area.m_top + 10.f);
		fx.mouseMove(600.f, 600.f);
		CHECK(list->getSelectedIndex() == -1, "list: one without the focus drops it");

		// in a scroll pane the selection stays in sight
		gui::ScrollPane* pane = make<gui::ScrollPane>(fx, root, "base\\scrollpane.xml", "Pane", 300.f, 10.f, 170.f, 60.f);
		gui::ListBox* tall = make<gui::ListBox>(fx, root, "base\\listbox.xml", "Tall", 0.f, 0.f, 150.f, 10.f);
		if (!CHECK(pane && tall, "list: makes a list in a pane")) return;
		for (int i = 0; i < 30; ++i)
			tall->addItem("item " + std::to_string(i));
		pane->setTarget(tall);
		gui::ScrollBar* bar = dynamic_cast<gui::ScrollBar*>(pane->child("scrollbar").get());
		if (!CHECK(bar != nullptr, "list: the pane has its bar")) return;
		fx.system.queryInputFocus(tall);
		fx.key(K::K_END);
		CHECK(tall->getSelectedIndex() == 29, "list: End in a pane selects the last item");
		CHECK(bar->getScrollPosition() > 0.9f, "list: and scrolls to it");
		fx.key(K::K_HOME);
		CHECK(bar->getScrollPosition() < 0.03f, "list: Home scrolls back");
		fx.key(K::K_NEXT);
		const int paged = tall->getSelectedIndex();
		CHECK(paged > 0 && paged < 10, "list: Page Down in a pane is a page of rows");
		fx.key(K::K_NEXT);
		CHECK(tall->getSelectedIndex() == 2 * paged, "list: and the same again");

		// the categories of a categorized list
		gui::CategorizedList* cats = make<gui::CategorizedList>(fx, root, "base\\categorizedlist.xml", "Cats", 10.f, 300.f, 150.f, 10.f);
		if (!CHECK(cats != nullptr, "categories: makes a list")) return;
		cats->addCategory("A");
		cats->addCategory("B");
		cats->addCategory("C");
		CHECK(cats->isTabStop(), "categories: is a tab stop");
		fx.system.queryInputFocus(cats);
		CHECK(cats->getCurrentCategory() == -1, "categories: starts on none");
		fx.key(K::K_DOWN);
		CHECK(cats->getCurrentCategory() == 0, "categories: Down goes to the first");
		fx.key(K::K_RIGHT);
		CHECK(!cats->getCategoryByIndex(0)->isCollapsed(), "categories: Right opens it");
		fx.key(K::K_LEFT);
		CHECK(cats->getCategoryByIndex(0)->isCollapsed(), "categories: Left closes it");
		fx.key(K::K_SPACE);
		CHECK(!cats->getCategoryByIndex(0)->isCollapsed(), "categories: Space opens a closed one");
		fx.key(K::K_RETURN);
		CHECK(cats->getCategoryByIndex(0)->isCollapsed(), "categories: Return closes an open one");
		fx.key(K::K_END);
		CHECK(cats->getCurrentCategory() == 2, "categories: End is the last");
		fx.key(K::K_UP);
		CHECK(cats->getCurrentCategory() == 1, "categories: Up goes up");
		cats->removeCategory(0);
		CHECK(cats->getCurrentCategory() == 0, "categories: the current one follows a removal before it");
	}

	void test_combobox_keys()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::Combobox* combo = make<gui::Combobox>(fx, root, "base\\combobox.xml", "Combo", 10.f, 10.f, 150.f, 24.f);
		if (!CHECK(combo != nullptr, "combo: makes one")) return;
		combo->AddItem("red");
		combo->AddItem("green");
		combo->AddItem("blue");
		combo->setText("");

		fx.system.queryInputFocus(combo);
		CHECK(!combo->isListShown(), "combo: the list starts closed");
		fx.key(K::K_DOWN);
		CHECK(combo->isListShown(), "combo: Down opens it");
		CHECK(fx.system.getWindowWithFocus() == combo, "combo: the box keeps the focus");
		fx.key(K::K_DOWN, 2);
		fx.key(K::K_RETURN);
		CHECK(!combo->isListShown() && combo->getText() == "green", "combo: Return takes the selected item");

		fx.key(K::K_UP);
		CHECK(combo->isListShown(), "combo: Up opens it too");
		fx.key(K::K_DOWN);
		fx.key(K::K_ESCAPE);
		CHECK(!combo->isListShown() && combo->getText() == "green", "combo: Escape closes it and takes nothing");

		// opened again it starts from the item the box shows
		fx.key(K::K_DOWN);
		fx.key(K::K_UP);
		fx.key(K::K_RETURN);
		CHECK(combo->getText() == "red", "combo: the arrows start from the shown item");
		fx.key(K::K_DOWN);
		fx.key(K::K_END);
		fx.key(K::K_RETURN);
		CHECK(combo->getText() == "blue", "combo: End in the open list is its last item");

		// the template's box takes no typing, and opens on Space
		fx.character('x');
		CHECK(combo->getText() == "blue", "combo: the box is read-only as the template makes it");
		fx.key(K::K_SPACE);
		CHECK(combo->isListShown(), "combo: Space opens a read-only box");
		fx.key(K::K_ESCAPE);

		// one that does keeps the edit box's keys while the list is closed
		combo->setReadOnly(false);
		fx.key(K::K_SPACE);
		CHECK(!combo->isListShown(), "combo: Space in a box that takes typing is a space");
		fx.key(K::K_HOME);
		fx.character('x');
		CHECK(combo->getText() == "xblue", "combo: Home with the list closed moves the caret");

		// Return with nothing selected closes the list and keeps the text
		fx.key(K::K_DOWN);
		fx.key(K::K_RETURN);
		CHECK(!combo->isListShown() && combo->getText() == "xblue", "combo: Return on no item keeps the text");
	}

	void test_menu_keys()
	{
		Fixture fx;
		gui::Menu* menu = fx.system.getMenu();
		if (!CHECK(menu != nullptr, "menu: the system has one")) return;
		const char* names[] = { "Cut", "Copy", "Paste" };
		for (const char* name : names)
		{
			gui::MenuItem item;
			item.text = name;
			menu->addItem(item);
		}
		// a script that closes the menu on the release, as base/menu.lua does
		fx.system.getScriptSystem().ExecuteString("function onMenu() local a = to_menuargs(eventArgs) "
			"if a.mstate == EventArgs.Up then gui.menu:hide() end a.handled = true end", "input_test");
		menu->addScriptEventHandler("On_MenuClicked", "onMenu()");

		gui::event e = { 0 };
		e.type = gui::event_keyboard | gui::event_key_down;
		e.keyboard.key = K::K_DOWN;
		CHECK(!fx.system.handle_event(e), "menu: a closed menu takes no keys");

		fx.mouseMove(300.f, 300.f);
		gui::point at(0.f, 0.f);
		menu->show(at);
		CHECK(menu->getVisible() && menu->getSelected() == -1, "menu: opens with nothing selected");
		fx.key(K::K_DOWN);
		CHECK(menu->getSelected() == 0, "menu: Down selects the first item");
		fx.key(K::K_UP);
		CHECK(menu->getSelected() == 2, "menu: Up from the first goes round to the last");
		fx.key(K::K_DOWN);
		CHECK(menu->getSelected() == 0, "menu: Down from the last goes round to the first");
		fx.key(K::K_END);
		CHECK(menu->getSelected() == 2, "menu: End is the last");
		fx.key(K::K_HOME);
		fx.key(K::K_DOWN);
		CHECK(menu->getSelected() == 1, "menu: Home then Down is the second");
		fx.key(K::K_RETURN);
		CHECK(!menu->getVisible(), "menu: Return chooses and the handler closes the menu");

		menu->show(at);
		fx.key(K::K_ESCAPE);
		CHECK(!menu->getVisible(), "menu: Escape closes it");
	}

	// a menu given less room than its items scrolls through them
	void test_menu_scroll()
	{
		Fixture fx;
		gui::Menu* menu = fx.system.getMenu();
		if (!CHECK(menu != nullptr, "menu scroll: the system has one")) return;
		menu->clear();
		for (int i = 0; i < 20; ++i)
		{
			gui::MenuItem item;
			item.text = "item " + std::to_string(i);
			menu->addItem(item);
		}
		const float row = menu->getRowHeight();
		CHECK(menu->getVisibleRows() == 20, "menu scroll: a menu sized by its items shows them all");

		fx.mouseMove(300.f, 300.f);
		gui::point at(0.f, 0.f);
		menu->show(at);
		gui::Rect area = menu->getArea();
		area.setHeight(row * 5.f + row * 0.5f);	// room for five and a half
		menu->setArea(area);
		CHECK(menu->getVisibleRows() == 5, "menu scroll: only whole items show");
		CHECK(menu->getScroll() == 0, "menu scroll: starts at the top");

		fx.key(K::K_END);
		CHECK(menu->getSelected() == 19 && menu->getScroll() == 15, "menu scroll: End scrolls to the last item");
		fx.key(K::K_DOWN);
		CHECK(menu->getSelected() == 0 && menu->getScroll() == 0, "menu scroll: Down from the last goes back to the top");
		fx.key(K::K_UP);
		CHECK(menu->getScroll() == 15, "menu scroll: Up from the first scrolls to the end");

		menu->setScroll(0);
		const gui::point corner = area.getPosition();
		fx.mouseMove(corner.x + 4.f, corner.y + row * 1.5f);
		CHECK(menu->getSelected() == 1, "menu scroll: the cursor is on the second item");
		fx.mouseWheel(-1);
		CHECK(menu->getScroll() == 3, "menu scroll: a notch down moves three items");
		CHECK(menu->getSelected() == 4, "menu scroll: the item under the cursor follows the scroll");
		for (int i = 0; i < 10; ++i)
			fx.mouseWheel(-120);	// a notch as Windows counts it: still three items
		CHECK(menu->getScroll() == 15, "menu scroll: never past the last item");
		fx.mouseWheel(1);
		CHECK(menu->getScroll() == 12, "menu scroll: a notch up moves back");
		fx.mouseMove(corner.x + 4.f, corner.y + row * 5.2f);
		CHECK(menu->getSelected() == -1, "menu scroll: the gap under the last whole item selects nothing");
		// the arrows: the down one on the last row shown, the up one on the first
		const float right = corner.x + area.getWidth() - 2.f;
		fx.mouseMove(right, corner.y + row * 4.5f);
		CHECK(menu->getSelected() == -1, "menu scroll: the down arrow is not its row's item");
		fx.click(right, corner.y + row * 4.5f);
		CHECK(menu->getScroll() == 15 && menu->getVisible(), "menu scroll: a click on the down arrow scrolls and keeps the menu");
		fx.click(right, corner.y + row * 0.5f);
		CHECK(menu->getScroll() == 12, "menu scroll: a click on the up arrow scrolls back");
		// a host's own double click: press, release, double click, release
		fx.click(right, corner.y + row * 4.5f);
		fx.mouseDouble();
		fx.mouseButton(false);
		CHECK(menu->getScroll() == 15 && menu->getVisible(),
			"menu scroll: a double click on the down arrow chooses no item it scrolled under the cursor");
		// one row: both arrows side by side, the up one on the left
		area.setHeight(row);
		menu->setArea(area);
		menu->setScroll(5);
		fx.click(right, corner.y + row * 0.5f);
		CHECK(menu->getScroll() == 8 && menu->getVisible(), "menu scroll: one row's down arrow is on the right");
		fx.click(right - row, corner.y + row * 0.5f);	// a row is wider than an arrow
		CHECK(menu->getScroll() == 5 && menu->getVisible(), "menu scroll: one row's up arrow is left of it");
		area.setHeight(row * 5.f + row * 0.5f);
		menu->setArea(area);
		menu->setScroll(12);
		fx.system.getScriptSystem().ExecuteString("gui.menu.scroll = -5", "menu_scroll");
		CHECK(menu->getScroll() == 0, "menu scroll: a script's scroll below 0 is the top");
		menu->setScroll(100);
		CHECK(menu->getScroll() == 15, "menu scroll: setScroll stops at the end");
		area.setHeight(row * 10.f);
		menu->setArea(area);
		CHECK(menu->getScroll() == 10, "menu scroll: a taller area shows the items above the end");
		area.setHeight(row * 20.f);
		menu->setArea(area);
		CHECK(menu->getScroll() == 0, "menu scroll: an area for every item shows them from the top");
		CHECK(!menu->onMouseWheel(-1), "menu scroll: a menu that shows every item leaves the wheel to others");

		// Return, Space and a pad's accept choose the item the keys selected,
		// wherever the cursor rests: on a scroll arrow too. The script records
		// the item chosen and closes the menu unless `keep` is set.
		lua_State* L = fx.system.getScriptSystem().getLuaState();
		auto chosen = [&]() {
			// a script's globals live in the scripts' environment
			gui::pushScriptEnvironment(L);
			lua_getfield(L, -1, "chosen");
			const int id = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : -100;
			lua_pop(L, 2);
			return id;
		};
		fx.system.getScriptSystem().ExecuteString("chosen = -1 keep = false function onMenu() local a = to_menuargs(eventArgs) "
			"if a.mstate == EventArgs.Up then chosen = a.id if not keep then gui.menu:hide() end end a.handled = true end",
			"menu_scroll");
		menu->addScriptEventHandler("On_MenuClicked", "onMenu()");
		// the menu at five and a half rows, scrolled to the top, the cursor on its down arrow
		auto reopen = [&]() {
			fx.system.getScriptSystem().ExecuteString("chosen = -1", "menu_scroll");
			menu->show(at);
			menu->setArea(area);
			menu->setScroll(0);
			fx.mouseMove(right, corner.y + row * 4.5f);
		};
		area.setHeight(row * 5.f + row * 0.5f);
		reopen();
		fx.key(K::K_DOWN);
		fx.key(K::K_DOWN);
		CHECK(menu->getSelected() == 1, "menu scroll: Down selects with the cursor on the down arrow");
		fx.key(K::K_RETURN);
		CHECK(menu->getScroll() == 0, "menu scroll: Return on an arrow scrolls nothing");
		CHECK(!menu->getVisible() && chosen() == 1, "menu scroll: Return on an arrow chooses the selected item");
		reopen();
		fx.key(K::K_DOWN, 3);
		fx.key(K::K_SPACE);
		CHECK(menu->getScroll() == 0 && chosen() == 2, "menu scroll: Space on an arrow chooses the selected item");
		reopen();
		fx.key(K::K_DOWN);
		fx.system.handleAction(gui::nav_accept, true);
		fx.system.handleAction(gui::nav_accept, false);
		CHECK(menu->getScroll() == 0 && chosen() == 0, "menu scroll: a pad's accept on an arrow chooses the selected item");

		// The arrow-press flags stay the mouse's: a button held on an arrow
		// across a choosing key still lets go choosing nothing.
		fx.system.getScriptSystem().ExecuteString("keep = true", "menu_scroll");
		reopen();
		fx.mouseButton(true);	// held on the down arrow
		CHECK(menu->getScroll() == 3, "menu scroll: a press on the down arrow scrolls");
		fx.key(K::K_DOWN);	// from no item to the first, scrolled back to the top
		fx.key(K::K_RETURN);
		CHECK(menu->getVisible() && chosen() == 0, "menu scroll: Return with the button held chooses the selected item");
		fx.system.getScriptSystem().ExecuteString("chosen = -1", "menu_scroll");
		fx.mouseButton(false);
		CHECK(chosen() == -1, "menu scroll: the held button's release after Return chooses nothing");
		fx.system.getScriptSystem().ExecuteString("keep = false", "menu_scroll");
		menu->clear();
		CHECK(menu->getScroll() == 0, "menu scroll: clear starts over at the top");
		menu->reset();
	}

	bool at(float a, float b) { return a > b - 0.1f && a < b + 0.1f; }

	/// The box round every quad of the last frame.
	gui::Rect frameBounds(Fixture& fx)
	{
		fx.system.draw();
		fx.system.render();
		gui::Rect box(1.0e9f, 1.0e9f, -1.0e9f, -1.0e9f);
		for (const gui::QuadInfo& q : fx.device.drawn)
		{
			for (const gui::QuadInfo::vec2& p : q.positions)
			{
				box.m_left = (std::min)(box.m_left, p.x);
				box.m_top = (std::min)(box.m_top, p.y);
				box.m_right = (std::max)(box.m_right, p.x);
				box.m_bottom = (std::max)(box.m_bottom, p.y);
			}
		}
		return box;
	}

	void test_focus_mark()
	{
		{
			Fixture fx;
			gui::WindowBase& root = fx.system.getRootWindow();
			gui::Slider* slider = make<gui::Slider>(fx, root, "base\\slider.xml", "Slider", 100.f, 100.f, 200.f, 16.f);
			gui::Editbox* edit = make<gui::Editbox>(fx, root, "base\\editbox.xml", "Edit", 100.f, 200.f, 200.f, 24.f);
			if (!CHECK(slider && edit, "focus mark: makes the controls")) return;
			edit->setVisible(false);

			CHECK(!fx.system.isFocusMarkShown(), "focus mark: not shown to start with");
			fx.click(104.f, 108.f);
			CHECK(fx.system.getWindowWithFocus() == slider, "focus mark: the click focuses the slider");
			CHECK(!fx.system.isFocusMarkShown(), "focus mark: a click shows none");
			const gui::Rect plain = frameBounds(fx);
			const size_t plainQuads = fx.device.drawn.size();

			fx.key(K::K_SHIFT);
			CHECK(!fx.system.isFocusMarkShown(), "focus mark: a modifier alone shows none");
			fx.key(K::K_RIGHT);
			CHECK(fx.system.isFocusMarkShown(), "focus mark: a key shows it");
			fx.key(K::K_HOME);
			const gui::Rect marked = frameBounds(fx);
			CHECK(fx.device.drawn.size() > plainQuads, "focus mark: it is drawn");
			CHECK(at(marked.m_left, 97.f) && at(marked.m_top, 97.f) && at(marked.m_right, 303.f) && at(marked.m_bottom, 119.f),
				"focus mark: 3 units outside the control");
			CHECK(at(plain.m_left, 100.f) && at(plain.m_bottom, 116.f), "focus mark: without it the control draws inside itself");

			fx.mouseMove(500.f, 500.f);
			fx.mouseButton(true);
			fx.mouseButton(false);
			CHECK(!fx.system.isFocusMarkShown(), "focus mark: a mouse press hides it");

			// the host can show it without a key, for a gamepad
			fx.system.queryInputFocus(slider);
			fx.system.showFocusMark(true);
			const gui::Rect forced = frameBounds(fx);
			CHECK(at(forced.m_left, 97.f) && at(forced.m_right, 303.f), "focus mark: the host can turn it on");

			// it goes with the focus, and an edit box shows the focus its own way
			edit->setVisible(true);
			fx.system.queryInputFocus(edit);
			const gui::Rect both = frameBounds(fx);
			CHECK(at(both.m_left, 100.f) && at(both.m_top, 100.f), "focus mark: gone from the slider that lost the focus");
			CHECK(at(both.m_bottom, 224.f), "focus mark: none round an edit box with a focus frame of its own");
		}
		{
			// the classic scheme's is a dotted line 2 outside
			Fixture fx("classic");
			gui::WindowBase& root = fx.system.getRootWindow();
			gui::Checkbox* check = make<gui::Checkbox>(fx, root, "base\\checkbox.xml", "Check", 100.f, 100.f, 120.f, 16.f);
			if (!CHECK(check != nullptr, "focus mark: makes a classic check box")) return;
			fx.system.queryInputFocus(check);
			frameBounds(fx);
			const size_t plainQuads = fx.device.drawn.size();
			fx.system.showFocusMark(true);
			const gui::Rect marked = frameBounds(fx);
			CHECK(fx.device.drawn.size() > plainQuads + 100, "focus mark: classic draws a line of dots");
			CHECK(at(marked.m_left, 98.f) && at(marked.m_top, 98.f) && at(marked.m_right, 222.f) && at(marked.m_bottom, 118.f),
				"focus mark: classic 2 units outside the control");
		}
	}

	/// The names Tab visits from the focused window until it is back, joined by spaces.
	std::string tabRound(Fixture& fx, bool backward = false)
	{
		std::string names;
		gui::WindowBase* start = fx.system.getWindowWithFocus();
		for (int i = 0; i < 20; ++i)
		{
			if (backward) fx.chord(K::K_SHIFT, K::K_TAB); else fx.key(K::K_TAB);
			gui::WindowBase* now = fx.system.getWindowWithFocus();
			if (!now || now == start)
				break;
			names += (names.empty() ? "" : " ") + now->getName();
		}
		return names;
	}

	void test_tab_order()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::FrameWindow* frame = make<gui::FrameWindow>(fx, root, "base\\framewindow.xml", "Frame", 10.f, 10.f, 400.f, 300.f);
		gui::FrameWindow* other = make<gui::FrameWindow>(fx, root, "base\\framewindow.xml", "Other", 450.f, 10.f, 300.f, 300.f);
		if (!CHECK(frame && other, "tab: makes two frame windows")) return;

		gui::Button* a = make<gui::Button>(fx, *frame, "base\\button.xml", "A", 10.f, 40.f, 80.f, 24.f);
		gui::Panel* panel = make<gui::Panel>(fx, *frame, "base\\panel.xml", "P", 10.f, 80.f, 300.f, 100.f);
		gui::Button* d = make<gui::Button>(fx, *frame, "base\\button.xml", "D", 10.f, 200.f, 80.f, 24.f);
		if (!CHECK(a && panel && d, "tab: makes the frame's controls")) return;
		gui::Editbox* b = make<gui::Editbox>(fx, *panel, "base\\editbox.xml", "B", 10.f, 10.f, 100.f, 24.f);
		gui::Checkbox* c = make<gui::Checkbox>(fx, *panel, "base\\checkbox.xml", "C", 10.f, 40.f, 100.f, 16.f);
		gui::Combobox* combo = make<gui::Combobox>(fx, *panel, "base\\combobox.xml", "Combo", 150.f, 10.f, 100.f, 24.f);
		gui::Button* x = make<gui::Button>(fx, *other, "base\\button.xml", "X", 10.f, 40.f, 80.f, 24.f);
		gui::Button* r1 = make<gui::Button>(fx, root, "base\\button.xml", "R1", 10.f, 400.f, 80.f, 24.f);
		gui::Button* r2 = make<gui::Button>(fx, root, "base\\button.xml", "R2", 100.f, 400.f, 80.f, 24.f);
		if (!CHECK(b && c && combo && x && r1 && r2, "tab: makes the rest")) return;

		// through the panel and out again, round the frame, never into the
		// other frame, the root's buttons or the combo box's own button
		fx.system.queryInputFocus(a);
		CHECK(tabRound(fx) == "B C Combo D", "tab: goes through a panel in the order of the layout");
		CHECK(fx.system.getWindowWithFocus() == a, "tab: and round to where it started");
		CHECK(tabRound(fx, true) == "D Combo C B", "tab: Shift+Tab the other way");
		CHECK(fx.system.isFocusMarkShown(), "tab: shows the focus mark");

		// outside every frame: the root's own tab stops
		fx.system.queryInputFocus(r1);
		CHECK(tabRound(fx) == "R2", "tab: the windows outside the frames are a round of their own");
		fx.system.queryInputFocus(x);
		CHECK(tabRound(fx).empty() && fx.system.getWindowWithFocus() == x, "tab: a lone tab stop keeps the focus");

		// TabIndex puts windows first
		d->setTabIndex(1);
		b->setTabIndex(2);
		fx.system.queryInputFocus(d);
		CHECK(tabRound(fx) == "B A C Combo", "tab: TabIndex comes first, lowest first");
		d->setTabIndex(0);
		b->setTabIndex(0);

		// hidden and disabled windows are passed by, with what is in them
		panel->setEnabled(false);
		fx.system.queryInputFocus(a);
		CHECK(tabRound(fx) == "D", "tab: passes by a disabled panel and all in it");
		panel->setEnabled(true);
		c->setVisible(false);
		CHECK(tabRound(fx) == "B Combo D", "tab: passes by a hidden window");
		c->setVisible(true);

		// from a window that is no tab stop, Tab goes to the first
		a->setTabStop(false);
		fx.system.queryInputFocus(a);
		fx.key(K::K_TAB);
		CHECK(fx.system.getWindowWithFocus() == b, "tab: from a window that is no tab stop to the first one");
		a->setTabStop(true);

		// with no focus the key does nothing, and focusNext starts in the
		// frame in front
		fx.system.queryInputFocus(nullptr);
		fx.key(K::K_TAB);
		CHECK(fx.system.getWindowWithFocus() == nullptr, "tab: with no focus the key moves none");
		other->rise();
		CHECK(fx.system.focusNext() && fx.system.getWindowWithFocus() == x, "tab: focusNext starts in the frame in front");
		fx.system.queryInputFocus(nullptr);
		frame->rise();
		CHECK(fx.system.focusNext(true) && fx.system.getWindowWithFocus() == d, "tab: backward from the last");

		// a Tab that moves the focus is used; one that cannot is not
		gui::event e = { 0 };
		e.type = gui::event_keyboard | gui::event_key_down;
		e.keyboard.key = K::K_TAB;
		CHECK(fx.system.handle_event(e), "tab: a Tab that moved the focus is a key the interface used");
		fx.system.queryInputFocus(x);
		CHECK(!fx.system.handle_event(e), "tab: one with nowhere to go is not");

		const std::vector<gui::WindowBase*> order = fx.system.tabOrder(a);
		CHECK(order.size() == 5 && order[0] == a && order[4] == d, "tab: tabOrder lists the round");
	}

	void test_editbox_numeric_history()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;
		edit.setText("abc");
		edit.selectAll();
		fx.character('7');
		CHECK(edit.getText() == "7" && edit.canUndo(), "typing a digit replaced the letters");
		edit.setNumeric(true);
		edit.undo();
		CHECK(edit.getText() == "7" && !edit.canUndo(), "numeric undo cannot restore letters");

		edit.setNumeric(false);
		edit.setText("12");
		fx.character('3');
		edit.selectAll();
		fx.character('x');
		edit.undo();
		CHECK(edit.getText() == "123" && edit.canRedo(), "undo left letters in the redo history");
		edit.setNumeric(true);
		edit.redo();
		CHECK(edit.getText() == "123" && !edit.canRedo(), "numeric redo cannot restore letters");
		edit.undo();
		CHECK(edit.getText() == "12", "numeric mode keeps valid undo steps");
		edit.redo();
		CHECK(edit.getText() == "123", "numeric mode can redo a valid edit");
	}

	void test_editbox_undo()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;

		CHECK(!edit.canUndo() && !edit.canRedo(), "undo: nothing to take back in a new box");
		fx.type(L"h"); fx.type(L"e"); fx.type(L"y"); fx.type(L" ");
		fx.type(L"y"); fx.type(L"o"); fx.type(L"u");
		CHECK(edit.getText() == "hey you" && edit.undoDepth() == 2, "undo: typing is kept a word at a time");
		fx.chord(K::K_CONTROL, K::K_Z);
		CHECK(edit.getText() == "hey " && edit.caret() == 4, "undo: the command key and Z take the last word back");
		fx.chord(K::K_CONTROL, K::K_Z);
		CHECK(edit.getText().empty() && !edit.canUndo(), "undo: and the one before");
		fx.chord(K::K_CONTROL, K::K_Z);
		CHECK(edit.getText().empty(), "undo: with nothing left it does nothing");
		fx.chord(K::K_CONTROL, K::K_SHIFT, K::K_Z);
		CHECK(edit.getText() == "hey ", "redo: the command key, Shift and Z put a change back");
		fx.chord(K::K_CONTROL, K::K_Y);
		CHECK(edit.getText() == "hey you" && !edit.canRedo() && edit.caret() == 7, "redo: so do Control and Y");

		// a new change drops what could be redone
		fx.chord(K::K_CONTROL, K::K_Z);
		fx.type(L"x");
		CHECK(edit.getText() == "hey x" && !edit.canRedo(), "redo: nothing to redo after a new change");

		// text set from outside starts afresh
		edit.setText("abcdef");
		CHECK(!edit.canUndo() && !edit.canRedo(), "undo: setText is no change to take back");

		// a run of Backspace is one change, a run of Delete another
		fx.key(K::K_BACK, 3);
		CHECK(edit.getText() == "abc" && edit.undoDepth() == 1, "undo: a run of Backspace is one change");
		fx.key(K::K_HOME);
		fx.key(K::K_DELETE, 2);
		CHECK(edit.getText() == "c" && edit.undoDepth() == 2, "undo: Delete after moving the caret is another");
		fx.key(K::K_DELETE, 3);
		CHECK(edit.getText().empty() && edit.undoDepth() == 2, "undo: a key that erased nothing is no change");
		edit.undo();
		CHECK(edit.getText() == "abc" && edit.caret() == 0, "undo: the Delete run comes back, the caret where it was");
		edit.undo();
		CHECK(edit.getText() == "abcdef" && edit.caret() == 6, "undo: then the Backspace run");

		// moving the caret ends a run of typing
		edit.setText("");
		fx.type(L"a"); fx.type(L"b");
		fx.key(K::K_LEFT);
		fx.key(K::K_RIGHT);
		fx.type(L"c");
		edit.undo();
		CHECK(edit.getText() == "ab", "undo: typing after a caret move is a change of its own");

		// typing over a selection: the selection comes back
		edit.setText("abcd");
		edit.setSelection(1, 3);
		fx.type(L"X");
		CHECK(edit.getText() == "aXd", "undo: typed over a selection");
		edit.undo();
		CHECK(edit.getText() == "abcd" && edit.selStart() == 1 && edit.selEnd() == 3, "undo: the text and its selection are back");
		edit.redo();
		CHECK(edit.getText() == "aXd" && edit.selStart() == edit.selEnd(), "redo: typed over again");

		// a paste and a cut are one change each
		edit.setText("one");
		fx.system.setClipboardText("two three");
		fx.chord(K::K_CONTROL, K::K_V);
		CHECK(edit.getText() == "onetwo three", "undo: pasted");
		edit.undo();
		CHECK(edit.getText() == "one", "undo: a paste goes as a whole");
		edit.selectAll();
		fx.chord(K::K_CONTROL, K::K_X);
		CHECK(edit.getText().empty(), "undo: cut");
		edit.undo();
		CHECK(edit.getText() == "one", "undo: a cut comes back");

		// an emoji typed as two halves is one change with what was typed before it
		edit.setText("");
		fx.type(L"a");
		const wchar_t lead[2] = { (wchar_t)0xD83D, 0 };
		const wchar_t trail[2] = { (wchar_t)0xDE00, 0 };
		fx.type(lead); fx.type(trail);
		CHECK(edit.getText() == "a\xF0\x9F\x98\x80" && edit.undoDepth() == 1, "undo: a surrogate pair typed in halves joins the run");
		edit.undo();
		CHECK(edit.getText().empty(), "undo: and goes with it");

		// a read-only box changes nothing
		edit.setText("");
		fx.type(L"q");
		edit.setReadOnly(true);
		CHECK(!edit.canUndo(), "undo: a read-only box takes nothing back");
		fx.chord(K::K_CONTROL, K::K_Z);
		CHECK(edit.getText() == "q", "undo: its text stays");
		edit.setReadOnly(false);

		// no more than a hundred changes are kept
		edit.setMaxLength(1000);
		edit.setText("");
		for (int i = 0; i < 130; ++i)
		{
			fx.type(L"w");
			fx.type(L" ");
		}
		CHECK(edit.undoDepth() == 100, "undo: a hundred changes are kept, the oldest dropped");

		// the keys count as used
		gui::event e = { 0 };
		e.type = gui::event_keyboard | gui::event_key_down;
		e.keyboard.key = K::K_LEFT;
		CHECK(fx.system.handle_event(e), "keys: an arrow in an edit box is a key the interface used");
		e.keyboard.key = K::K_F5;
		CHECK(!fx.system.handle_event(e), "keys: a key it has no use for is not");

		// scripts
		edit.setText("");
		fx.type(L"s");
		fx.system.getScriptSystem().ExecuteString(
			"local box = to_editbox(gui:find('Edit')); assert(box.canUndo and not box.canRedo); box:undo(); assert(box.canRedo)", "input_test");
		CHECK(edit.getText().empty(), "undo: scripts undo");
	}

	void test_editbox_right_to_left()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;
		// "shalom", and the widths of its first letters
		const std::string shalom = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
		edit.setText(shalom);
		const float width = edit.extent(shalom);
		const float first = edit.extent("\xD7\xA9");

		fx.key(K::K_HOME);
		CHECK(near(edit.caretX(), width, 0.6f), "rtl: the caret before the text stands at its right");
		fx.key(K::K_LEFT);
		CHECK(edit.caret() == 1 && near(edit.caretX(), width - first, 0.6f), "rtl: Left goes on, past the first letter");
		fx.key(K::K_RIGHT);
		CHECK(edit.caret() == 0, "rtl: Right goes back");
		fx.key(K::K_END);
		CHECK(near(edit.caretX(), 0.f, 0.6f), "rtl: the caret after the text stands at its left");

		fx.hold(K::K_SHIFT);
		fx.key(K::K_RIGHT);
		fx.release(K::K_SHIFT);
		CHECK(edit.selStart() == 3 && edit.selEnd() == 4, "rtl: Shift+Right selects the letter before");
		const auto last = edit.spans(3, 4);
		CHECK(last.size() == 1 && near(last[0].first, 0.f, 0.6f) && last[0].second > 2.f, "rtl: which is at the left");
		fx.key(K::K_RIGHT);
		CHECK(edit.caret() == 3, "rtl: a plain Right leaves the caret at the selection's right edge");

		const gui::point right = edit.textPoint(width + 20.f);
		fx.click(right.x, right.y);
		CHECK(edit.caret() == 0, "rtl: a click right of the text goes to its start");
		const gui::point inFirst = edit.textPoint(width - first / 2.f);
		fx.click(inFirst.x, inFirst.y);
		CHECK(edit.caret() == 0, "rtl: a click on the first letter goes before it");

		// left-to-right text with a Hebrew word: a selection over both is
		// two stretches on the screen
		const std::string mixed = "ab " + shalom;
		edit.setText(mixed);
		const auto split = edit.spans(1, 4);
		CHECK(split.size() == 2, "bidi: a selection into the word is two stretches");
		CHECK(split.size() == 2 && near(split[1].second, edit.extent(mixed), 0.6f), "bidi: its first letter is the rightmost");
		fx.key(K::K_HOME);
		fx.key(K::K_RIGHT);
		CHECK(edit.caret() == 1, "bidi: in a left-to-right line Right goes on");

		// a box too narrow for the text shows its start, at the right
		std::string line;
		for (int i = 0; i < 20; ++i)
			line += shalom + " ";
		edit.setText(line);
		fx.key(K::K_HOME);
		gui::Rect at;
		CHECK(fx.system.getTextInputRect(at) && at.m_left > 250.f && at.m_left <= 300.f, "rtl: a long text scrolls to the caret");
		CHECK(near(edit.caretX(), edit.extent(line), 1.f), "rtl: at the text's right end");
	}

	// A click where the caret stands puts it there: the pixel and the position
	// agree, inside a ligature and in right-to-left text too.
	void test_editbox_hit_testing()
	{
		EditFixture fx;
		gui::Font& font = fx.edit->font();
		const std::wstring line = L"lazy caret boxes";
		font.isRightToLeft(line);
		const size_t before = font.memoryUsage();
		font.getCaretX(line, 1);
		const size_t measured = font.memoryUsage();
		CHECK(measured >= before + line.size() * sizeof(gui::CharBox), "hit: the font counts its cached character boxes");
		font.getCharAtPixel(line, 2.f);
		CHECK(font.memoryUsage() == measured, "hit: reusing the same boxes counts them once");

		const wchar_t* texts[] = {
			L"office fi",				// ffi and fi are single glyphs
			L"\x05E9\x05DC\x05D5\x05DD",	// Hebrew
			L"\x0633\x0644\x0627\x0645",	// Arabic with a lam-alef ligature
		};
		for (const wchar_t* c : texts)
		{
			const std::wstring text = c;
			for (size_t pos = 0; pos <= text.length(); ++pos)
			{
				const float x = font.getCaretX(text, pos);
				const size_t hit = font.getCharAtPixel(text, x);
				if (hit != pos)
					printf("  text %u, position %u: a click at its caret gives %u\n",
						(unsigned)text[0], (unsigned)pos, (unsigned)hit);
				CHECK(hit == pos, "hit: the pixel of a caret is that position");
			}
		}
	}

	void test_editbox_composition()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;

		CHECK(fx.system.wantsTextInput(), "ime: a focused edit box wants text");
		edit.setText("ab");
		CHECK(fx.system.handleComposition("xy", 1), "ime: an edit box shows composed text");
		CHECK(edit.getText() == "ab" && edit.shown() == "abxy", "ime: it is shown at the caret and is no part of the text");
		CHECK(edit.shownCaretPos() == 3, "ime: the caret stands inside it");

		gui::Rect inside, after;
		CHECK(fx.system.getTextInputRect(inside), "ime: the box says where its caret is");
		fx.system.handleComposition("xy");
		CHECK(fx.system.getTextInputRect(after) && after.m_left > inside.m_left + 1.f, "ime: with no caret given it stands after the composed text");
		CHECK(inside.m_top >= 0.f && inside.m_bottom <= 24.f && inside.getHeight() > 6.f, "ime: the caret's place lies inside the box");
		CHECK(near(inside.m_left, 4.f + edit.extent("abx"), 0.5f), "ime: at the caret's own position");

		// keys belong to the input method while it composes
		fx.key(K::K_BACK);
		fx.key(K::K_LEFT);
		CHECK(edit.getText() == "ab" && edit.caret() == 2, "ime: keys change nothing while text is composed");

		// the host ends the composing and sends what was composed
		fx.system.handleComposition("xyz");
		CHECK(edit.shown() == "abxyz", "ime: new composed text replaces the old");
		CHECK(fx.system.handleCompositionEnd(), "ime: the composing ends");
		CHECK(edit.shown() == "ab", "ime: nothing of it is left");
		fx.character(0x65E5);
		CHECK(edit.getText() == "ab\xE6\x97\xA5", "ime: the final text arrives as characters");

		// a host that sends the characters without ending first
		fx.system.handleComposition("ni");
		fx.character(0x4F60);
		CHECK(edit.getText() == "ab\xE6\x97\xA5\xE4\xBD\xA0" && edit.shown() == edit.getText(), "ime: typed text ends the composing itself");

		// the caret counts characters, not units
		fx.system.handleComposition("\xF0\x9F\x98\x80z", 1);
		CHECK(edit.shownCaretPos() == edit.caret() + 2, "ime: an emoji in the composed text is one character");
		fx.system.handleCompositionEnd();

		// A preedit previews the replacement. Only the committed characters
		// change the document and create an undo record.
		edit.setText("hello");
		edit.selectAll();
		fx.system.handleComposition("n");
		CHECK(edit.getText() == "hello" && edit.shown() == "n" && edit.shownCaretPos() == 1,
			"ime: composing previews the replacement over the selection");
		fx.system.handleCompositionEnd();
		CHECK(edit.shown() == "hello" && edit.selStart() == 0 && edit.selEnd() == 5 && edit.undoDepth() == 0,
			"ime: cancel keeps the original selection and undo history");

		fx.system.setTextInputSelection(4, 1);
		fx.system.handleComposition("ni");
		fx.system.handleComposition("nia", 2);
		CHECK(edit.shown() == "hniao" && edit.shownCaretPos() == 3, "ime: updates replace a backward selection in place");
		fx.system.handleCompositionEnd();
		fx.character('A');
		fx.character('B');
		CHECK(edit.getText() == "hABo" && edit.undoDepth() == 1, "ime: the committed characters replace the selection once");
		edit.undo();
		CHECK(edit.getText() == "hello" && edit.selStart() == 1 && edit.selEnd() == 4 && edit.caret() == 1,
			"ime: undo restores the text and selection direction");
		fx.system.handleComposition("z");
		fx.system.queryInputFocus(nullptr);
		CHECK(edit.getText() == "hello" && edit.shown() == "hello" && edit.undoDepth() == 0,
			"ime: focus loss cancels a preedit over a selection");
		fx.system.queryInputFocus(&edit);

		// a click and a loss of focus drop it
		edit.clearSelection();
		fx.system.handleComposition("zz");
		fx.click(10.f, 10.f);
		CHECK(edit.shown() == "hello", "ime: a click drops composed text");
		fx.system.handleComposition("zz");
		fx.system.queryInputFocus(nullptr);
		CHECK(edit.shown() == "hello", "ime: so does losing the focus");
		CHECK(!fx.system.handleComposition("zz") && !fx.system.wantsTextInput(), "ime: without a focus nothing takes it");
		gui::Rect none;
		CHECK(!fx.system.getTextInputRect(none), "ime: and there is no caret to report");

		// boxes that refuse it
		fx.system.queryInputFocus(&edit);
		edit.setPassword(true);
		CHECK(!fx.system.handleComposition("zz"), "ime: a password box takes no composed text");
		edit.setPassword(false);
		edit.setReadOnly(true);
		CHECK(!fx.system.handleComposition("zz") && !fx.system.wantsTextInput(), "ime: nor does a read-only box");
		edit.setReadOnly(false);

		// drawn: the composed text and a line under it
		gui::Editbox* box = make<gui::Editbox>(fx, fx.system.getRootWindow(), "base/editbox.xml", "Composed", 10.f, 100.f, 200.f, 24.f);
		if (!CHECK(box != nullptr, "ime: loads an edit box")) return;
		fx.system.queryInputFocus(box);
		box->setText("ab");
		fx.system.handleComposition("xy");
		fx.system.draw();
		fx.system.render();
		const size_t composing = fx.device.drawn.size();
		fx.system.handleCompositionEnd();
		fx.character('x');
		fx.character('y');
		fx.system.draw();
		fx.system.render();
		CHECK(composing > fx.device.drawn.size(), "ime: composed text draws as typed text does, with a line under it");
	}

	// A host with an on-screen keyboard mirrors the focused box in a text
	// field of the platform's own and passes the field's edits back.
	void test_editbox_text_field()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;
		gui::System& sys = fx.system;

		edit.setText("hello wrld");
		gui::TextInputState st;
		CHECK(sys.getTextInputState(st), "field: a focused box has a state");
		CHECK(st.text == "hello wrld" && st.selectionStart == 10 && st.selectionEnd == 10 && st.caret == 10, "field: its text and caret");
		CHECK(!st.multiLine && !st.numeric && !st.password, "field: a plain box of one line");

		// single-character inserts count as typing
		CHECK(sys.replaceTextInput(10, 10, "s"), "field: an insert is taken");
		CHECK(edit.getText() == "hello wrlds" && edit.caret() == 11, "field: the caret follows what was put in");
		sys.replaceTextInput(11, 11, "!");
		const size_t typed = edit.undoDepth();
		// autocorrect puts a word in place of another
		CHECK(sys.replaceTextInput(6, 11, "worlds"), "field: a replaced word is taken");
		CHECK(edit.getText() == "hello worlds!" && edit.caret() == 12, "field: the word is replaced and the caret stands after it");
		CHECK(edit.undoDepth() == typed + 1, "field: a replacement is an undo step of its own");
		edit.undo();
		CHECK(edit.getText() == "hello wrlds!", "field: undo takes the correction back");
		edit.undo();
		CHECK(edit.getText() == "hello wrld", "field: and typing goes back as typing");

		// a deleted range, as Android's backspace sends it
		CHECK(sys.replaceTextInput(9, 10, ""), "field: a deletion is taken");
		CHECK(edit.getText() == "hello wrl" && edit.caret() == 9, "field: the range is gone");

		// a suggested word inserted whole is an undo step of its own
		edit.setText("he");
		sys.replaceTextInput(2, 2, "l");
		const size_t letters = edit.undoDepth();
		sys.replaceTextInput(3, 3, "lo world");
		CHECK(edit.undoDepth() == letters + 1, "field: a longer insert does not join the typing");
		edit.undo();
		CHECK(edit.getText() == "hel", "field: undo takes the suggestion back alone");
		edit.setText("hello wrl");
		sys.setTextInputSelection(9, 9);

		// the field moves the caret and selects
		CHECK(sys.setTextInputSelection(2, 5), "field: a selection is taken");
		CHECK(edit.selStart() == 2 && edit.selEnd() == 5 && edit.caret() == 5, "field: from anchor to caret");
		sys.setTextInputSelection(5, 2);
		CHECK(edit.selStart() == 2 && edit.selEnd() == 5 && edit.caret() == 2, "field: a backward selection keeps its caret at the start");
		sys.getTextInputState(st);
		CHECK(st.selectionStart == 2 && st.selectionEnd == 5 && st.caret == 2, "field: the state says so");
		sys.setTextInputSelection(3, 3);
		CHECK(edit.selStart() == edit.selEnd() && edit.caret() == 3, "field: a caret alone");

		// offsets count UTF-16 units and never split a character
		edit.setText("a\xF0\x9F\x98\x80" "b");
		sys.getTextInputState(st);
		CHECK(st.caret == 4, "field: an emoji is two units");
		sys.replaceTextInput(2, 2, "x");
		CHECK(edit.getText() == "ax\xF0\x9F\x98\x80" "b", "field: an offset inside a pair goes to the pair's start");

		// edits the box rejects
		edit.setText("abc");
		CHECK(sys.replaceTextInput(3, 3, "d\ne\tf") && edit.getText() == "abcd e f", "field: one line takes no line breaks or tabs");
		edit.setMaxLength(9);
		CHECK(!sys.replaceTextInput(8, 8, "xy") && edit.getText() == "abcd e f", "field: text past MaxLength is refused whole");
		CHECK(sys.replaceTextInput(8, 8, "x") && edit.getText() == "abcd e fx", "field: what fits is taken");
		edit.setMaxLength(100);
		edit.setNumeric(true);
		edit.setText("12");
		CHECK(!sys.replaceTextInput(2, 2, "a") && edit.getText() == "12", "field: a numeric box refuses letters");
		CHECK(sys.replaceTextInput(2, 2, "3") && edit.getText() == "123", "field: and takes digits");
		sys.getTextInputState(st);
		CHECK(st.numeric, "field: the state says the box is numeric");
		edit.setNumeric(false);

		// a password box gives masks and still takes edits
		edit.setPassword(true);
		edit.setText("s\xF0\x9F\x98\x80");
		sys.getTextInputState(st);
		CHECK(st.password && st.text == "***", "field: a password box never hands out its text");
		sys.replaceTextInput(3, 3, "t");
		sys.replaceTextInput(0, 1, "");
		CHECK(edit.getText() == "\xF0\x9F\x98\x80t", "field: edits reach the password itself");
		edit.setPassword(false);

		// a field edit drops composed text
		edit.setText("ab");
		sys.handleComposition("zz");
		sys.replaceTextInput(2, 2, "c");
		CHECK(edit.shown() == "abc", "field: an edit ends what was composed");

		// a box of lines takes line breaks
		edit.setMultiLine(true);
		edit.setText("one");
		sys.getTextInputState(st);
		CHECK(st.multiLine, "field: the state says the box has lines");
		CHECK(sys.replaceTextInput(3, 3, "\ntwo") && edit.getText() == "one\ntwo", "field: a line break is kept");
		edit.setMultiLine(false);

		// a read-only box has nothing to mirror
		edit.setReadOnly(true);
		CHECK(!sys.getTextInputState(st) && !sys.replaceTextInput(0, 0, "x") && !sys.setTextInputSelection(0, 1), "field: a read-only box takes nothing");
		edit.setReadOnly(false);
		sys.queryInputFocus(nullptr);
		CHECK(!sys.getTextInputState(st) && !sys.replaceTextInput(0, 0, "x"), "field: no focus, no state");
	}

	// Text box areas for tap hit-testing, and lifting the caret above a
	// keyboard.
	void test_text_input_areas()
	{
		Fixture fx;
		gui::System& sys = fx.system;
		gui::WindowBase& root = sys.getRootWindow();

		gui::Editbox* name = make<gui::Editbox>(fx, root, "base\\editbox.xml", "Name", 10.f, 10.f, 200.f, 24.f);
		gui::Editbox* code = make<gui::Editbox>(fx, root, "base\\editbox.xml", "Code", 10.f, 40.f, 200.f, 24.f);
		gui::Editbox* shown = make<gui::Editbox>(fx, root, "base\\editbox.xml", "Shown", 10.f, 70.f, 200.f, 24.f);
		gui::Editbox* hidden = make<gui::Editbox>(fx, root, "base\\editbox.xml", "Hidden", 10.f, 100.f, 200.f, 24.f);
		if (!CHECK(name && code && shown && hidden, "areas: loads the boxes")) return;
		code->setPassword(true);
		code->setNumeric(true);
		shown->setReadOnly(true);
		hidden->setVisible(false);

		std::vector<gui::System::TextInputArea> areas;
		sys.getTextInputAreas(areas);
		CHECK(areas.size() == 2, "areas: shown boxes the user can type into, and no others");
		if (areas.size() == 2)
		{
			CHECK(near(areas[0].rect.m_left, 10.f) && near(areas[0].rect.m_top, 10.f) && near(areas[0].rect.getWidth(), 200.f), "areas: where the first box is");
			CHECK(!areas[0].password && areas[1].password && areas[1].numeric, "areas: what kind of keyboard each needs");
			CHECK(!areas[0].focused && !areas[0].cover, "areas: no box has the focus yet");
		}
		sys.queryInputFocus(code);
		sys.getTextInputAreas(areas);
		CHECK(areas.size() == 2 && areas[1].focused && !areas[0].focused, "areas: the focused box is marked");

		// a button drawn over part of a box takes taps there
		gui::Button* over = make<gui::Button>(fx, root, "base\\button.xml", "Over", 150.f, 0.f, 100.f, 30.f);
		if (!CHECK(over != nullptr, "areas: loads a button")) return;
		sys.getTextInputAreas(areas);
		CHECK(areas.size() == 3 && areas[2].cover, "areas: a window over a box is listed after it");
		if (areas.size() == 3)
			CHECK(near(areas[2].rect.m_left, 150.f) && near(areas[2].rect.m_top, 10.f) && near(areas[2].rect.getWidth(), 60.f)
				&& near(areas[2].rect.getHeight(), 20.f), "areas: only the part it hides");
		over->setIgnoreInputEvents(true);
		sys.getTextInputAreas(areas);
		CHECK(areas.size() == 2, "areas: a window that takes no input covers nothing");
		over->setVisible(false);
		sys.queryInputFocus(nullptr);
		code->setVisible(false);
		name->setVisible(false);

		// a box at the bottom of a pane, under the keyboard
		gui::ScrollPane* pane = make<gui::ScrollPane>(fx, root, "base\\scrollpane.xml", "Pane", 300.f, 100.f, 200.f, 300.f);
		if (!CHECK(pane != nullptr, "reveal: makes a scroll pane")) return;
		auto page = std::make_shared<gui::WindowBase>(sys, "Page");
		page->setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(180.f, 1000.f)));
		page->setVisible(true);
		root.add(page);
		pane->setTarget(page.get());
		gui::Editbox* low = make<gui::Editbox>(fx, *page, "base\\editbox.xml", "Low", 10.f, 250.f, 150.f, 24.f);
		if (!CHECK(low != nullptr, "reveal: puts a box in the pane")) return;

		sys.getTextInputAreas(areas);
		CHECK(areas.size() == 1 && near(areas[0].rect.m_top, 350.f), "areas: a box in a pane is where the pane shows it");

		sys.queryInputFocus(low);
		gui::Rect caret;
		sys.getTextInputRect(caret);
		CHECK(near(sys.revealTextInput(500.f), 0.f), "reveal: a caret above the keyboard needs nothing");
		sys.getTextInputRect(caret);
		const float before = caret.m_bottom;
		CHECK(near(sys.revealTextInput(300.f), 0.f), "reveal: the pane scrolls the caret above the keyboard");
		sys.getTextInputRect(caret);
		CHECK(near(caret.m_bottom, 300.f, 0.5f) && caret.m_bottom < before, "reveal: right to its edge");
		// the pane stops at its own top; the host pans the remainder
		const float rest = sys.revealTextInput(50.f);
		sys.getTextInputRect(caret);
		CHECK(near(caret.m_top, 100.f, 0.5f), "reveal: the caret stays inside the pane");
		CHECK(near(rest, caret.m_bottom - 50.f, 0.5f) && rest > 0.f, "reveal: what is still covered is reported");
		sys.queryInputFocus(nullptr);
		CHECK(near(sys.revealTextInput(0.f), 0.f), "reveal: nothing to show without a focused box");
	}

	void test_editbox_multiline()
	{
		EditFixture fx;
		ProbeEdit& edit = *fx.edit;
		edit.setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(200.f, 80.f)));
		CHECK(edit.getLineCount() == 1, "lines: a plain box has one line");
		edit.setMultiLine(true);
		edit.setMaxLength(1000);

		edit.setText("one\ntwo\nthree");
		CHECK(edit.getLineCount() == 3 && edit.caret() == 0, "lines: a line feed ends a line, and the caret starts at the top");
		fx.key(K::K_DOWN);
		CHECK(edit.caret() == 4, "lines: Down goes a line down");
		fx.key(K::K_END);
		CHECK(edit.caret() == 7, "lines: End goes to the end of the line");
		fx.key(K::K_DOWN);
		CHECK(edit.caret() == 11, "lines: Down keeps the column");
		fx.key(K::K_END);
		fx.key(K::K_UP, 2);
		CHECK(edit.caret() == 3, "lines: Up into shorter lines stops at their ends");
		fx.key(K::K_DOWN, 2);
		CHECK(edit.caret() == 13, "lines: and comes back to the column it left");
		fx.key(K::K_HOME);
		CHECK(edit.caret() == 8, "lines: Home goes to the start of the line");
		fx.chord(K::K_CONTROL, K::K_HOME);
		CHECK(edit.caret() == 0, "lines: with the command key to the start of the text");
		fx.chord(K::K_CONTROL, K::K_END);
		CHECK(edit.caret() == 13, "lines: and End to its end");
		fx.key(K::K_UP, 5);
		CHECK(edit.caret() == 0, "lines: Up on the first line goes to the start of the text");
		fx.key(K::K_DOWN, 5);
		CHECK(edit.caret() == 13, "lines: Down on the last line to its end");

		// selecting across lines
		fx.chord(K::K_CONTROL, K::K_HOME);
		fx.key(K::K_RIGHT);
		fx.chord(K::K_SHIFT, K::K_DOWN);
		CHECK(edit.selStart() == 1 && edit.selEnd() == 5, "lines: Shift and Down select to the line below");
		fx.chord(K::K_CONTROL, K::K_C);
		CHECK(fx.system.getClipboardText() == "ne\nt", "lines: the copy has the line break");

		// Return breaks the line; the command key with it accepts
		fx.chord(K::K_CONTROL, K::K_END);
		fx.key(K::K_RETURN);
		CHECK(edit.getText() == "one\ntwo\nthree\n" && edit.getLineCount() == 4 && edit.caret() == 14, "lines: Return starts a new line");
		fx.type(L"4");
		edit.undo();
		edit.undo();
		CHECK(edit.getText() == "one\ntwo\nthree", "lines: undo takes the line break back");
		fx.key(K::K_UP);
		fx.key(K::K_BACK, 4);
		CHECK(edit.getText() == "onetwo\nthree" || edit.getLineCount() == 2, "lines: Backspace at a line's start joins it to the one before");

		// the keys are used: nothing above the box scrolls or moves with them
		gui::event e = { 0 };
		e.type = gui::event_keyboard | gui::event_key_down;
		e.keyboard.key = K::K_DOWN;
		CHECK(fx.system.handle_event(e), "lines: Down is a key the box used");

		// long lines wrap to the box
		edit.setText("The quick brown fox jumps over the lazy dog and keeps on running until the line ends somewhere.");
		const size_t wrapped = edit.getLineCount();
		CHECK(wrapped >= 3, "lines: a long line wraps");
		bool fits = true;
		for (size_t i = 0; i < wrapped; ++i)
			fits = fits && edit.lineWidth(i) <= 190.f + 0.5f;
		CHECK(fits, "lines: no line is wider than the box");
		edit.setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(120.f, 80.f)));
		CHECK(edit.getLineCount() > wrapped, "lines: a narrower box wraps to more lines");
		edit.setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(200.f, 80.f)));
		CHECK(edit.getLineCount() == wrapped, "lines: and a wider one to fewer again");

		// a click puts the caret on the line under it
		edit.setText("first\nsecond\nthird");
		const gui::point second = edit.linePoint(1, edit.extent("sec") + 2.f);
		fx.click(second.x, second.y);
		CHECK(edit.caret() == 9, "lines: a click puts the caret where it lands");
		const gui::point below = edit.linePoint(2, 150.f);
		fx.click(below.x, 76.f);
		CHECK(edit.caret() == 18, "lines: a click below the text goes to the last line");
		// a drag selects across lines
		const gui::point from = edit.linePoint(0, edit.extent("fi") + 2.f);
		const gui::point to = edit.linePoint(2, edit.extent("thi") + 2.f);
		fx.mouseMove(from.x, from.y);
		fx.mouseButton(true);
		fx.mouseMove(to.x, to.y);
		fx.mouseButton(false);
		CHECK(edit.selStart() == 2 && edit.selEnd() == 16, "lines: a drag selects from line to line");

		// more lines than the box shows: it scrolls with the caret
		std::string many;
		for (int i = 0; i < 20; ++i)
			many += "line " + std::to_string(i) + (i < 19 ? "\n" : "");
		edit.setText(many);
		CHECK(edit.getLineCount() == 20 && edit.getFirstLine() == 0, "scroll: new text shows its start");
		fx.chord(K::K_CONTROL, K::K_END);
		const size_t bottom = edit.getFirstLine();
		CHECK(bottom > 10 && bottom < 20, "scroll: the box scrolls to the caret at the end");
		fx.key(K::K_PRIOR);
		CHECK(edit.getFirstLine() < bottom && edit.caret() < many.size() - 10, "scroll: Page Up moves the caret a page and the box with it");
		fx.chord(K::K_CONTROL, K::K_HOME);
		CHECK(edit.getFirstLine() == 0, "scroll: back to the top");
		fx.mouseMove(50.f, 40.f);
		fx.mouseWheel(-1);
		CHECK(edit.getFirstLine() == 3, "scroll: the wheel scrolls three lines");
		fx.mouseWheel(1);
		fx.mouseWheel(1);
		CHECK(edit.getFirstLine() == 0, "scroll: and back, no further than the top");
		gui::Rect place;
		fx.chord(K::K_CONTROL, K::K_END);
		CHECK(fx.system.getTextInputRect(place) && place.m_top >= 0.f && place.m_bottom <= 80.5f, "scroll: the caret's place is inside the box");

		// pasted text keeps its lines here, and loses them in a one-line box
		edit.setText("");
		fx.system.setClipboardText("a\r\nb\rc\nd");
		fx.chord(K::K_CONTROL, K::K_V);
		CHECK(edit.getText() == "a\nb\nc\nd", "lines: pasted line breaks are kept, each as one line feed");
		edit.setText("x\r\ny");
		CHECK(edit.getText() == "x\ny", "lines: so are those of text set by the program");
		edit.setMultiLine(false);
		CHECK(edit.getText() == "x y" && edit.getLineCount() == 1, "lines: back on one line the breaks are spaces");
		edit.setText("");
		fx.chord(K::K_CONTROL, K::K_V);
		CHECK(edit.getText() == "a b c d", "lines: a one-line box pastes one line");
		fx.key(K::K_RETURN);
		CHECK(edit.getText() == "a b c d", "lines: and Return adds none");

		// a password box stays on one line
		edit.setMultiLine(true);
		edit.setPassword(true);
		edit.setText("ab");
		fx.key(K::K_RETURN);
		CHECK(edit.getText() == "ab" && edit.getLineCount() == 1, "lines: a password box has one line");
		edit.setPassword(false);

		// composed text wraps with the rest
		edit.setText("one\ntwo");
		fx.chord(K::K_CONTROL, K::K_END);
		fx.system.handleComposition("xy");
		gui::Rect composed;
		fx.system.getTextInputRect(composed);
		CHECK(edit.shown() == "one\ntwoxy" && composed.m_top > 10.f, "lines: text is composed on the caret's line");
		fx.system.handleCompositionEnd();

		fx.system.setTextInputSelection(2, 5);
		fx.system.handleComposition("ab");
		CHECK(edit.shown() == "onabwo" && edit.shownCaretPos() == 4, "lines: a preedit can span a selected line break");
		fx.system.handleCompositionEnd();
		CHECK(edit.shown() == "one\ntwo" && edit.selStart() == 2 && edit.selEnd() == 5, "lines: cancel restores the line break");

		// the template: a box with a scroll bar
		gui::Editbox* box = make<gui::Editbox>(fx, fx.system.getRootWindow(), "base/textbox.xml", "Notes", 10.f, 100.f, 200.f, 80.f);
		if (!CHECK(box != nullptr && box->getMultiLine(), "textbox: the template loads a box with lines")) return;
		gui::ScrollBar* bar = dynamic_cast<gui::ScrollBar*>(box->child("scrollbar").get());
		if (!CHECK(bar != nullptr, "textbox: it has a scroll bar")) return;
		CHECK(near(bar->getArea().m_right, 200.f, 0.1f) && near(bar->getArea().getHeight(), 80.f, 0.1f), "textbox: the bar runs down the right edge");
		box->setText("short");
		CHECK(!bar->canScroll(), "textbox: nothing to scroll with a line of text");
		box->setText(many);
		CHECK(bar->canScroll() && near(bar->getScrollPosition(), 0.f, 0.001f), "textbox: with more lines than fit the bar can scroll");
		fx.system.queryInputFocus(box);
		fx.chord(K::K_CONTROL, K::K_END);
		CHECK(near(bar->getScrollPosition(), 1.f, 0.001f) && box->getFirstLine() > 10, "textbox: the bar follows the caret to the end");
		bar->setScrollPosition(0.f);
		CHECK(box->getFirstLine() == 0, "textbox: moving the bar scrolls the text");
		bar->setScrollPosition(0.5f);
		const size_t middle = box->getFirstLine();
		CHECK(middle > 3 && middle < 15, "textbox: half way down the bar is half way down the text");
		fx.mouseMove(50.f, 140.f);
		fx.mouseWheel(-1);
		CHECK(box->getFirstLine() == middle + 3 && bar->getScrollPosition() > 0.5f, "textbox: the wheel moves both");
		fx.system.draw();
		fx.system.render();
		CHECK(!fx.device.drawn.empty(), "textbox: draws");
		box->setEnabled(false);
		CHECK(!fx.system.wantsTextInput(), "textbox: a disabled box wants no text");
	}

	void test_touch()
	{
		Fixture fx;
		gui::System& sys = fx.system;
		gui::WindowBase& root = sys.getRootWindow();

		gui::Button* lone = make<gui::Button>(fx, root, "base\\button.xml", "Lone", 300.f, 10.f, 100.f, 30.f);
		if (!CHECK(lone != nullptr, "touch: makes a button")) return;
		int loneClicks = 0;
		struct : gui::events::listener {} l;
		l.subscribe<gui::events::ClickEvent>([&](gui::events::ClickEvent) { ++loneClicks; }, lone);

		// a tap is a click, and nothing stays under the finger once it lifts
		CHECK(sys.handleTouch(1, gui::touch_began, 350.f, 25.f), "touch: a finger down on a button is used");
		CHECK(lone->getState() == gui::Button::Pushed, "touch: the button is pressed");
		sys.handleTouch(1, gui::touch_ended, 350.f, 25.f);
		CHECK(loneClicks == 1, "touch: a tap clicks");
		CHECK(lone->getState() == gui::Button::Normal, "touch: the button is not left hovered");

		// through handle_event, as the other input goes
		gui::event e = { 0 };
		e.type = gui::event_touch;
		e.touch.id = 4;
		e.touch.phase = gui::touch_began;
		e.touch.x = 350.f;
		e.touch.y = 25.f;
		sys.handle_event(e);
		e.touch.phase = gui::touch_ended;
		sys.handle_event(e);
		CHECK(loneClicks == 2, "touch: the touch event does the same");

		// a second finger does nothing while the first is down
		sys.handleTouch(1, gui::touch_began, 350.f, 25.f);
		CHECK(!sys.handleTouch(2, gui::touch_began, 600.f, 400.f), "touch: a second finger is ignored");
		CHECK(!sys.handleTouch(2, gui::touch_moved, 610.f, 300.f) && !sys.handleTouch(2, gui::touch_ended, 610.f, 300.f), "touch: all the way");
		sys.handleTouch(1, gui::touch_ended, 350.f, 25.f);
		CHECK(loneClicks == 3, "touch: and the first still clicks");

		// a finger the platform took away clicks nothing
		sys.handleTouch(1, gui::touch_began, 350.f, 25.f);
		sys.handleTouch(1, gui::touch_cancelled, 350.f, 25.f);
		CHECK(loneClicks == 3 && lone->getState() == gui::Button::Normal, "touch: a cancelled touch clicks nothing");

		// nor does it drag a window that can be dragged: the pointer's way
		// out is no drag across the screen
		lone->setDraggable(true);
		sys.handleTouch(1, gui::touch_began, 350.f, 25.f);
		sys.handleTouch(1, gui::touch_cancelled, 350.f, 25.f);
		CHECK(!sys.getDragContainer()->getVisible(), "touch: a cancelled touch starts no drag");
		CHECK(loneClicks == 3 && lone->getState() == gui::Button::Normal, "touch: and leaves the button as it was");
		lone->setDraggable(false);

		// a drag with nothing to scroll is a drag of the pointer: off the button, no click
		sys.handleTouch(1, gui::touch_began, 350.f, 25.f);
		sys.handleTouch(1, gui::touch_moved, 350.f, 200.f);
		CHECK(!sys.isTouchScrolling(), "touch: nothing scrolls outside a scroll pane");
		sys.handleTouch(1, gui::touch_ended, 350.f, 200.f);
		CHECK(loneClicks == 3, "touch: a finger that left the button clicks nothing");

		// a scroll pane with a button and a slider on a tall page
		gui::ScrollPane* pane = make<gui::ScrollPane>(fx, root, "base\\scrollpane.xml", "Pane", 10.f, 10.f, 200.f, 100.f);
		if (!CHECK(pane != nullptr, "touch: makes a scroll pane")) return;
		gui::ScrollBar* bar = dynamic_cast<gui::ScrollBar*>(pane->child("scrollbar").get());
		auto page = std::make_shared<gui::WindowBase>(sys, "Page");
		page->setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(180.f, 500.f)));
		page->setVisible(true);
		root.add(page);
		pane->setTarget(page.get());
		gui::Button* button = make<gui::Button>(fx, *page, "base\\button.xml", "Button", 10.f, 40.f, 80.f, 30.f);
		gui::Slider* slider = make<gui::Slider>(fx, *page, "base\\slider.xml", "Slider", 10.f, 80.f, 150.f, 16.f);
		if (!CHECK(bar && button && slider, "touch: fills the pane")) return;
		int clicks = 0;
		l.subscribe<gui::events::ClickEvent>([&](gui::events::ClickEvent) { ++clicks; }, button);
		const float range = 400.f;	// 500 of page in 100 of pane

		// a tap on the button in the pane still clicks
		sys.handleTouch(1, gui::touch_began, 60.f, 65.f);
		sys.handleTouch(1, gui::touch_moved, 61.f, 62.f);
		sys.handleTouch(1, gui::touch_ended, 61.f, 62.f);
		CHECK(clicks == 1 && near(bar->getScrollPosition(), 0.f), "touch: a tap in a pane clicks, a small move scrolls nothing");

		// dragged up past the slop the press is taken back and the page follows the finger
		sys.handleTouch(1, gui::touch_began, 60.f, 65.f);
		CHECK(button->getState() == gui::Button::Pushed, "touch: the button under the finger is pressed");
		sys.handleTouch(1, gui::touch_moved, 60.f, 59.f);
		CHECK(!sys.isTouchScrolling() && button->getState() == gui::Button::Pushed, "touch: within the slop nothing scrolls");
		CHECK(sys.handleTouch(1, gui::touch_moved, 60.f, 50.f), "touch: past it the drag is used");
		CHECK(sys.isTouchScrolling() && button->getState() != gui::Button::Pushed, "touch: the scroll begins and the press is taken back");
		CHECK(near(bar->getScrollPosition(), 0.f), "touch: it begins where the finger is");
		sys.tick(0.016f);
		sys.handleTouch(1, gui::touch_moved, 60.f, 30.f);
		CHECK(near(bar->getScrollPosition(), 20.f / range), "touch: the page follows the finger");
		CHECK(near(page->getArea().m_top, -20.f, 0.1f), "touch: by as much as it moved");
		sys.tick(0.016f);
		sys.handleTouch(1, gui::touch_moved, 60.f, 40.f);
		CHECK(near(bar->getScrollPosition(), 10.f / range), "touch: and back down with it");
		// the finger rests, then lifts: the page stays
		for (int i = 0; i < 20; ++i)
			sys.tick(0.016f);
		sys.handleTouch(1, gui::touch_ended, 60.f, 40.f);
		CHECK(clicks == 1, "touch: a scroll clicks nothing");
		CHECK(!sys.isTouchScrolling(), "touch: a finger that rested leaves the page where it is");
		const float rested = bar->getScrollPosition();
		sys.tick(0.1f);
		CHECK(near(bar->getScrollPosition(), rested), "touch: it does not coast");

		// lifted while moving, the page coasts on and comes to rest
		sys.handleTouch(1, gui::touch_began, 180.f, 90.f);
		float y = 90.f;
		for (int i = 0; i < 6; ++i)
		{
			y -= 10.f;
			sys.handleTouch(1, gui::touch_moved, 180.f, y);
			sys.tick(0.016f);
		}
		sys.handleTouch(1, gui::touch_ended, 180.f, y);
		const float lifted = bar->getScrollPosition();
		CHECK(sys.isTouchScrolling(), "touch: lifted in motion, the page coasts");
		sys.tick(0.016f);
		const float after = bar->getScrollPosition();
		CHECK(after > lifted + 0.01f, "touch: on in the direction it went");
		sys.tick(0.016f);
		CHECK(bar->getScrollPosition() - after < after - lifted, "touch: slower each frame");
		int frames = 0;
		while (sys.isTouchScrolling() && frames < 2000)
		{
			sys.tick(0.016f);
			++frames;
		}
		CHECK(frames > 5 && frames < 600 && bar->getScrollPosition() <= 1.f, "touch: and comes to rest");

		// a finger down stops the coasting
		pane->onTouchScroll(0.f, 1000.f);
		sys.handleTouch(1, gui::touch_began, 180.f, 90.f);
		y = 90.f;
		for (int i = 0; i < 6; ++i)
		{
			y -= 10.f;
			sys.handleTouch(1, gui::touch_moved, 180.f, y);
			sys.tick(0.016f);
		}
		sys.handleTouch(1, gui::touch_ended, 180.f, y);
		sys.handleTouch(3, gui::touch_began, 150.f, 50.f);
		CHECK(!sys.isTouchScrolling(), "touch: a finger down stops the coasting");
		const float held = bar->getScrollPosition();
		sys.tick(0.05f);
		CHECK(near(bar->getScrollPosition(), held), "touch: the page stays under it");
		sys.handleTouch(3, gui::touch_ended, 150.f, 50.f);

		// the coasting stops at the end of the page
		sys.handleTouch(1, gui::touch_began, 180.f, 95.f);
		y = 95.f;
		for (int i = 0; i < 9; ++i)
		{
			y -= 10.f;
			sys.handleTouch(1, gui::touch_moved, 180.f, y);
			sys.tick(0.004f);
		}
		sys.handleTouch(1, gui::touch_ended, 180.f, y);
		frames = 0;
		while (sys.isTouchScrolling() && frames < 2000)
		{
			sys.tick(0.016f);
			++frames;
		}
		CHECK(near(bar->getScrollPosition(), 1.f) && frames < 200, "touch: a fast flick ends at the end of the page");

		// sideways the finger scrolls nothing
		pane->onTouchScroll(0.f, 1000.f);
		sys.handleTouch(1, gui::touch_began, 100.f, 20.f);
		sys.handleTouch(1, gui::touch_moved, 160.f, 24.f);
		CHECK(!sys.isTouchScrolling() && near(bar->getScrollPosition(), 0.f), "touch: a sideways drag scrolls nothing");
		sys.handleTouch(1, gui::touch_ended, 160.f, 24.f);

		// a slider in the pane keeps the finger: its thumb moves, the page does not
		slider->setScrollPosition(0.f);
		const gui::point thumb = slider->child("thumb")->transformToRootCoord(slider->child("thumb")->getArea().getPosition());
		const float before = slider->getScrollPosition();
		sys.handleTouch(1, gui::touch_began, thumb.x + 3.f, thumb.y + 5.f);
		sys.handleTouch(1, gui::touch_moved, thumb.x + 40.f, thumb.y + 25.f);
		sys.handleTouch(1, gui::touch_moved, thumb.x + 60.f, thumb.y + 45.f);
		CHECK(!sys.isTouchScrolling() && near(bar->getScrollPosition(), 0.f), "touch: a finger on a slider scrolls nothing");
		CHECK(slider->getScrollPosition() > before + 0.2f, "touch: it drags the thumb");
		sys.handleTouch(1, gui::touch_ended, thumb.x + 60.f, thumb.y + 45.f);

		// a larger slop takes a longer drag
		sys.setTouchSlop(30.f);
		sys.handleTouch(1, gui::touch_began, 150.f, 60.f);
		sys.handleTouch(1, gui::touch_moved, 150.f, 40.f);
		CHECK(!sys.isTouchScrolling(), "touch: the slop can be set");
		sys.handleTouch(1, gui::touch_moved, 150.f, 20.f);
		CHECK(sys.isTouchScrolling(), "touch: past the new slop it scrolls");
		sys.handleTouch(1, gui::touch_cancelled, 150.f, 20.f);
		CHECK(!sys.isTouchScrolling(), "touch: a cancelled scroll does not coast");
		sys.setTouchSlop(8.f);

		// a pane in a window the pointer moves: up and down the finger scrolls
		// the pane and the window stays, sideways it moves the window
		gui::FrameWindow* frame = make<gui::FrameWindow>(fx, root, "base\\framewindow.xml", "Frame", 300.f, 200.f, 300.f, 250.f);
		gui::ScrollPane* inner = frame ? make<gui::ScrollPane>(fx, *frame, "base\\scrollpane.xml", "Inner", 10.f, 40.f, 200.f, 100.f) : nullptr;
		if (!CHECK(frame && inner, "touch: makes a window with a pane")) return;
		frame->setMovable(true);
		gui::ScrollBar* innerBar = dynamic_cast<gui::ScrollBar*>(inner->child("scrollbar").get());
		auto sheet = std::make_shared<gui::WindowBase>(sys, "Sheet");
		sheet->setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(180.f, 500.f)));
		sheet->setVisible(true);
		inner->add(sheet);
		inner->setTarget(sheet.get());
		const gui::point home = frame->getArea().getPosition();
		const gui::point in = inner->transformToRootCoord(inner->getArea().getPosition());
		sys.handleTouch(1, gui::touch_began, in.x + 50.f, in.y + 80.f);
		sys.handleTouch(1, gui::touch_moved, in.x + 50.f, in.y + 74.f);
		CHECK(near(frame->getArea().m_top, home.y), "touch: within the slop the window stays under the finger");
		sys.handleTouch(1, gui::touch_moved, in.x + 50.f, in.y + 60.f);
		sys.handleTouch(1, gui::touch_moved, in.x + 50.f, in.y + 30.f);
		CHECK(sys.isTouchScrolling() && near(innerBar->getScrollPosition(), 30.f / range), "touch: a pane in a movable window scrolls");
		CHECK(near(frame->getArea().m_top, home.y) && near(frame->getArea().m_left, home.x), "touch: and the window stays");
		sys.handleTouch(1, gui::touch_cancelled, in.x + 50.f, in.y + 30.f);
		sys.handleTouch(1, gui::touch_began, in.x + 50.f, in.y + 80.f);
		sys.handleTouch(1, gui::touch_moved, in.x + 90.f, in.y + 84.f);
		CHECK(!sys.isTouchScrolling() && near(frame->getArea().m_left, home.x + 40.f, 1.f), "touch: sideways the finger moves the window");
		sys.handleTouch(1, gui::touch_ended, in.x + 90.f, in.y + 84.f);
		root.remove(root.child("Frame"));

		// the pane goes while it coasts: nothing is left to scroll
		sys.handleTouch(1, gui::touch_began, 180.f, 90.f);
		y = 90.f;
		for (int i = 0; i < 6; ++i)
		{
			y -= 10.f;
			sys.handleTouch(1, gui::touch_moved, 180.f, y);
			sys.tick(0.016f);
		}
		sys.handleTouch(1, gui::touch_ended, 180.f, y);
		CHECK(sys.isTouchScrolling(), "touch: coasting again");
		l.unsubscribe<gui::events::ClickEvent>();
		root.remove(root.child("Pane"));
		CHECK(!sys.isTouchScrolling(), "touch: a pane that is gone coasts no more");
		sys.tick(0.016f);
	}

	void test_navigation()
	{
		Fixture fx;
		gui::System& sys = fx.system;
		gui::WindowBase& root = sys.getRootWindow();
		auto focus = [&] { return sys.getWindowWithFocus(); };
		auto go = [&](gui::nav_code way) { return sys.handleNavigation(way); };

		// three in a row, two under them, a wide one under those, one far off
		gui::Button* a = make<gui::Button>(fx, root, "base\\button.xml", "A", 10.f, 10.f, 80.f, 30.f);
		gui::Button* b = make<gui::Button>(fx, root, "base\\button.xml", "B", 110.f, 10.f, 80.f, 30.f);
		gui::Button* c = make<gui::Button>(fx, root, "base\\button.xml", "C", 210.f, 10.f, 80.f, 30.f);
		gui::Button* d = make<gui::Button>(fx, root, "base\\button.xml", "D", 10.f, 60.f, 80.f, 30.f);
		gui::Button* e = make<gui::Button>(fx, root, "base\\button.xml", "E", 110.f, 60.f, 80.f, 30.f);
		gui::Button* f = make<gui::Button>(fx, root, "base\\button.xml", "F", 10.f, 110.f, 280.f, 30.f);
		gui::Button* g = make<gui::Button>(fx, root, "base\\button.xml", "G", 400.f, 200.f, 80.f, 30.f);
		if (!CHECK(a && b && c && d && e && f && g, "nav: makes the buttons")) return;

		CHECK(!go(gui::nav_right) && focus() == nullptr, "nav: with no focus a step does nothing");
		sys.queryInputFocus(a);
		sys.showFocusMark(false);
		CHECK(go(gui::nav_right) && focus() == b, "nav: right goes to the next in the row");
		CHECK(sys.isFocusMarkShown(), "nav: a step shows the focus mark");
		CHECK(go(gui::nav_right) && focus() == c, "nav: and on");
		CHECK(go(gui::nav_left) && focus() == b, "nav: left goes back");
		CHECK(go(gui::nav_down) && focus() == e, "nav: down goes to the one below");
		CHECK(go(gui::nav_left) && focus() == d, "nav: left along the second row");
		CHECK(!go(gui::nav_left) && focus() == d, "nav: at the edge a step is not used and the focus stays");
		CHECK(go(gui::nav_up) && focus() == a, "nav: up goes to the one above");
		CHECK(!go(gui::nav_up) && focus() == a, "nav: nothing above the first row");
		sys.queryInputFocus(d);
		CHECK(go(gui::nav_down) && focus() == f, "nav: down to the wide one");
		CHECK(go(gui::nav_up) && focus() == e, "nav: up from it to the one nearest its middle");
		// the one right of C's column is nearer, but only E is in D's row
		sys.queryInputFocus(d);
		CHECK(go(gui::nav_right) && focus() == e, "nav: a window in the row goes before a nearer one off it");
		// with nothing in the row, the nearest one that way
		sys.queryInputFocus(c);
		CHECK(go(gui::nav_right) && focus() == g, "nav: with none in the row, the nearest that way");
		CHECK(go(gui::nav_left) && focus() == f, "nav: and back to the nearest");

		// hidden and disabled windows are passed by
		sys.queryInputFocus(a);
		b->setEnabled(false);
		CHECK(go(gui::nav_right) && focus() == c, "nav: a disabled window is passed by");
		b->setEnabled(true);
		b->setVisible(false);
		CHECK(go(gui::nav_left) && focus() == a, "nav: and a hidden one");
		b->setVisible(true);

		// the event does the same
		gui::event ev = { 0 };
		ev.type = gui::event_navigate | gui::event_key_down;
		ev.navigate.code = gui::nav_right;
		CHECK(sys.handle_event(ev) && focus() == b, "nav: the event steps");
		ev.type = gui::event_navigate | gui::event_key_up;
		CHECK(!sys.handle_event(ev) && focus() == b, "nav: a step has no release");

		// a named window goes before the nearest
		sys.queryInputFocus(a);
		a->setFocusRight("E");
		CHECK(a->getFocusRight() == "E" && a->getFocusLeft().empty(), "nav: a link is kept");
		CHECK(sys.focusTarget(a, gui::nav_right) == e, "nav: the link is where the step goes");
		CHECK(go(gui::nav_right) && focus() == e, "nav: a link goes before the nearest window");
		sys.queryInputFocus(a);
		e->setVisible(false);
		CHECK(go(gui::nav_right) && focus() == b, "nav: a link to a hidden window falls back on the nearest");
		e->setVisible(true);
		sys.queryInputFocus(a);
		a->setFocusRight("Nowhere");
		CHECK(go(gui::nav_right) && focus() == b, "nav: so does a link to no window");
		sys.queryInputFocus(a);
		a->setFocusDown("A");
		CHECK(!go(gui::nav_down) && focus() == a, "nav: a window's own name keeps the focus on it");
		a->setFocusDown("");
		a->setFocusRight("");
		CHECK(go(gui::nav_down) && focus() == d, "nav: a link taken off is gone");

		// accept is the Space key: down presses, up clicks
		int clicks = 0;
		struct : gui::events::listener {} l;
		l.subscribe<gui::events::ClickEvent>([&](gui::events::ClickEvent) { ++clicks; }, d);
		CHECK(sys.handleAction(gui::nav_accept, true) && d->getState() == gui::Button::Pushed, "nav: accept presses the button");
		CHECK(clicks == 0, "nav: it clicks when accept comes up");
		sys.handleAction(gui::nav_accept, false);
		CHECK(clicks == 1, "nav: accept clicks");
		ev.type = gui::event_navigate | gui::event_key_down;
		ev.navigate.code = gui::nav_accept;
		sys.handle_event(ev);
		ev.type = gui::event_navigate | gui::event_key_up;
		sys.handle_event(ev);
		CHECK(clicks == 2, "nav: the accept event clicks");
		l.unsubscribe<gui::events::ClickEvent>();

		// a slider keeps the steps along it and lets the others go
		gui::Slider* slider = make<gui::Slider>(fx, root, "base\\slider.xml", "Slider", 10.f, 160.f, 150.f, 16.f);
		if (!CHECK(slider != nullptr, "nav: makes a slider")) return;
		slider->setScrollPosition(0.5f);
		sys.queryInputFocus(f);
		CHECK(go(gui::nav_down) && focus() == slider, "nav: down to the slider");
		CHECK(go(gui::nav_right) && focus() == slider && slider->getScrollPosition() > 0.5f, "nav: right moves its thumb");
		CHECK(go(gui::nav_left) && go(gui::nav_left) && slider->getScrollPosition() < 0.5f, "nav: left moves it back");
		slider->setScrollPosition(1.f);
		CHECK(go(gui::nav_right) && focus() == slider, "nav: at its end the slider still keeps the step");
		CHECK(go(gui::nav_up) && focus() == f, "nav: a step across the slider leaves it");

		// a check box takes accept as Space
		gui::Checkbox* check = make<gui::Checkbox>(fx, root, "base\\checkbox.xml", "Check", 10.f, 190.f, 120.f, 16.f);
		if (!CHECK(check != nullptr, "nav: makes a check box")) return;
		sys.queryInputFocus(slider);
		CHECK(go(gui::nav_down) && focus() == check, "nav: down to the check box");
		const bool was = check->isChecked();
		sys.handleAction(gui::nav_accept, true);
		sys.handleAction(gui::nav_accept, false);
		CHECK(check->isChecked() != was, "nav: accept ticks a check box");

		// a window that has all the input keeps the pad off the others,
		// and gets no key made of a pad's button
		sys.queryInputFocus(slider);
		slider->setScrollPosition(0.5f);
		sys.EnterExclusiveInputMode(check);
		CHECK(!go(gui::nav_right) && near(slider->getScrollPosition(), 0.5f), "nav: a window with all the input stops the steps");
		CHECK(!go(gui::nav_down) && focus() == slider, "nav: and the focus stays");
		const bool ticked = check->isChecked();
		CHECK(!sys.handleAction(gui::nav_accept, true) && !sys.handleAction(gui::nav_accept, false)
			&& check->isChecked() == ticked, "nav: accept is no Space key for it");
		CHECK(!sys.handleAction(gui::nav_cancel, true) && !sys.handleAction(gui::nav_cancel, false), "nav: nor cancel an Escape");
		sys.LeaveExclusiveInputMode();
		CHECK(go(gui::nav_right) && slider->getScrollPosition() > 0.5f, "nav: without it the steps are back");

		// a list moves its selection, and lets the step go past its ends
		gui::ListBox* list = make<gui::ListBox>(fx, root, "base\\listbox.xml", "List", 10.f, 230.f, 150.f, 10.f);
		if (!CHECK(list != nullptr, "nav: makes a list")) return;
		list->addItem("one");
		list->addItem("two");
		list->addItem("three");
		sys.queryInputFocus(check);
		CHECK(go(gui::nav_down) && focus() == list, "nav: down to the list");
		CHECK(go(gui::nav_down) && focus() == list && list->getSelectedIndex() == 0, "nav: a step selects in the list");
		go(gui::nav_down);
		go(gui::nav_down);
		CHECK(list->getSelectedIndex() == 2 && focus() == list, "nav: down the list");
		CHECK(go(gui::nav_up) && list->getSelectedIndex() == 1, "nav: and up it");
		go(gui::nav_up);
		CHECK(go(gui::nav_up) && focus() == check && list->getSelectedIndex() == 0, "nav: past the first item the step leaves the list");
		CHECK(sys.focusTarget(list, gui::nav_left) == nullptr, "nav: nothing left of the list");

		// a combo box opens on accept, the steps move in its list, accept takes the item
		gui::Combobox* combo = make<gui::Combobox>(fx, root, "base\\combobox.xml", "Combo", 300.f, 60.f, 150.f, 24.f);
		if (!CHECK(combo != nullptr, "nav: makes a combo box")) return;
		combo->AddItem("red");
		combo->AddItem("green");
		combo->AddItem("blue");
		combo->setText("red");
		sys.queryInputFocus(e);
		CHECK(go(gui::nav_right) && focus() == combo, "nav: right to the combo box");
		CHECK(sys.handleAction(gui::nav_accept, true) && combo->isListShown(), "nav: accept opens its list");
		sys.handleAction(gui::nav_accept, false);
		CHECK(combo->isListShown(), "nav: letting accept go leaves it open");
		CHECK(go(gui::nav_down) && focus() == combo && combo->isListShown(), "nav: a step moves in the open list");
		CHECK(go(gui::nav_left) && focus() == combo, "nav: the open list keeps the steps across it too");
		sys.handleAction(gui::nav_accept, true);
		sys.handleAction(gui::nav_accept, false);
		CHECK(!combo->isListShown() && combo->getText() == "green", "nav: accept takes the item");
		sys.handleAction(gui::nav_accept, true);
		sys.handleAction(gui::nav_accept, false);
		CHECK(combo->isListShown(), "nav: open again");
		CHECK(sys.handleAction(gui::nav_cancel, true) && !combo->isListShown(), "nav: cancel closes it as Escape does");
		sys.handleAction(gui::nav_cancel, false);
		CHECK(combo->getText() == "green", "nav: and the text stays");
		CHECK(go(gui::nav_left) && focus() == e, "nav: closed, the combo box lets the steps go");

		// arrow keys move the focus only where the host asks for it
		sys.queryInputFocus(a);
		gui::event key = { 0 };
		key.type = gui::event_keyboard | gui::event_key_down;
		key.keyboard.key = K::K_RIGHT;
		CHECK(!sys.handle_event(key) && focus() == a, "nav: an arrow key moves no focus by itself");
		sys.setArrowKeyNavigation(true);
		CHECK(sys.handle_event(key) && focus() == b, "nav: with arrow navigation on it does");
		key.type = gui::event_keyboard | gui::event_key_up;
		sys.handle_event(key);
		sys.queryInputFocus(slider);
		slider->setScrollPosition(0.5f);
		fx.key(K::K_RIGHT);
		CHECK(focus() == slider && slider->getScrollPosition() > 0.5f, "nav: a window that uses the arrow keeps it");
		// the arrows a pad's step would take on from a control go on too
		fx.key(K::K_UP);
		CHECK(focus() == f, "nav: an arrow across the slider moves the focus on");
		sys.queryInputFocus(list);
		list->setSelectedIndex(1);
		fx.key(K::K_UP);
		CHECK(focus() == list && list->getSelectedIndex() == 0, "nav: an arrow moves in a list");
		fx.key(K::K_UP);
		CHECK(focus() == check, "nav: and past its first item it moves the focus on");
		gui::Editbox* edit = make<gui::Editbox>(fx, root, "base\\editbox.xml", "Edit", 300.f, 110.f, 150.f, 24.f);
		if (!CHECK(edit != nullptr, "nav: makes an edit box")) return;
		edit->setText("abc");
		sys.queryInputFocus(edit);
		fx.key(K::K_LEFT);
		CHECK(focus() == edit, "nav: an edit box keeps Left for its caret");
		fx.key(K::K_UP);
		CHECK(focus() == combo, "nav: and lets Up go");
		sys.setArrowKeyNavigation(false);
		sys.queryInputFocus(slider);
		slider->setScrollPosition(0.5f);
		fx.key(K::K_UP);
		CHECK(focus() == slider && slider->getScrollPosition() > 0.5f, "nav: with it off the slider keeps all four arrows");

		// a frame window is a round of its own, as it is for Tab
		gui::FrameWindow* frame = make<gui::FrameWindow>(fx, root, "base\\framewindow.xml", "Frame", 500.f, 10.f, 250.f, 300.f);
		if (!CHECK(frame != nullptr, "nav: makes a frame window")) return;
		gui::Button* in1 = make<gui::Button>(fx, *frame, "base\\button.xml", "In1", 20.f, 40.f, 80.f, 30.f);
		gui::Button* in2 = make<gui::Button>(fx, *frame, "base\\button.xml", "In2", 120.f, 40.f, 80.f, 30.f);
		sys.queryInputFocus(in1);
		CHECK(go(gui::nav_right) && focus() == in2, "nav: inside a frame window");
		CHECK(!go(gui::nav_right) && focus() == in2, "nav: it does not leave the frame window");
		sys.queryInputFocus(in1);
		CHECK(!go(gui::nav_left) && focus() == in1, "nav: to either side");
		sys.queryInputFocus(c);
		CHECK(go(gui::nav_right) && focus() != in1 && focus() != in2, "nav: and none comes in from outside");
		// a link by path from a window around both
		in2->setFocusDown("Frame.In1");
		sys.queryInputFocus(in2);
		CHECK(go(gui::nav_down) && focus() == in1, "nav: a link by path");

		// in a scroll pane the focus is scrolled into sight
		gui::ScrollPane* pane = make<gui::ScrollPane>(fx, *frame, "base\\scrollpane.xml", "Pane", 20.f, 90.f, 200.f, 100.f);
		if (!CHECK(pane != nullptr, "nav: makes a scroll pane")) return;
		gui::ScrollBar* bar = dynamic_cast<gui::ScrollBar*>(pane->child("scrollbar").get());
		auto page = std::make_shared<gui::WindowBase>(sys, "Page");
		page->setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(180.f, 500.f)));
		page->setVisible(true);
		pane->add(page);
		pane->setTarget(page.get());
		gui::Button* top = make<gui::Button>(fx, *page, "base\\button.xml", "Top", 10.f, 10.f, 80.f, 30.f);
		gui::Button* low = make<gui::Button>(fx, *page, "base\\button.xml", "Low", 10.f, 250.f, 80.f, 30.f);
		if (!CHECK(bar && top && low, "nav: fills the pane")) return;
		sys.queryInputFocus(in1);
		CHECK(go(gui::nav_down) && focus() == top, "nav: down into the pane");
		CHECK(near(bar->getScrollPosition(), 0.f), "nav: a window in sight scrolls nothing");
		CHECK(go(gui::nav_down) && focus() == low, "nav: down to a window out of sight");
		// its bottom, 280, comes to the bottom of the pane, 100 tall, on a page that scrolls 400
		CHECK(near(bar->getScrollPosition(), 180.f / 400.f), "nav: the pane scrolls to show it");
		const float shown = bar->getScrollPosition();
		CHECK(go(gui::nav_down) && focus() == low && bar->getScrollPosition() > shown, "nav: with no window further down the pane scrolls on");
		CHECK(go(gui::nav_up) && focus() == top && near(bar->getScrollPosition(), 10.f / 400.f), "nav: up, and the pane follows");
		sys.queryInputFocus(in2);
		bar->setScrollPosition(1.f);
		sys.focusNext();
		CHECK(focus() == top && near(bar->getScrollPosition(), 10.f / 400.f), "nav: Tab scrolls the focus into sight too");

		// a pane with the focus itself scrolls under the steps, then lets them go
		low->setVisible(false);
		top->setVisible(false);
		pane->setTabStop(true);
		bar->setScrollPosition(0.f);
		sys.queryInputFocus(pane);
		CHECK(go(gui::nav_down) && focus() == pane && bar->getScrollPosition() > 0.f, "nav: a focused pane scrolls under a step");
		bar->setScrollPosition(0.f);
		CHECK(go(gui::nav_up) && focus() != pane, "nav: at its top a step up leaves the pane");
	}
	/// Counts the StateChangedEvents and TabChangedEvents windows send.
	struct ChangeCounter : gui::events::listener
	{
		int states = 0;
		int tabs = 0;
		void watchState(gui::WindowBase* w)
		{
			subscribe<gui::events::StateChangedEvent>([this](gui::events::StateChangedEvent) { ++states; }, w);
		}
		void watchTabs(gui::WindowBase* w)
		{
			subscribe<gui::events::TabChangedEvent>([this](gui::events::TabChangedEvent) { ++tabs; }, w);
		}
	};

	void test_radio_buttons()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::RadioButton* a = make<gui::RadioButton>(fx, root, "base\\radiobutton.xml", "A", 10.f, 10.f, 120.f, 18.f);
		gui::RadioButton* b = make<gui::RadioButton>(fx, root, "base\\radiobutton.xml", "B", 10.f, 30.f, 120.f, 18.f);
		gui::RadioButton* c = make<gui::RadioButton>(fx, root, "base\\radiobutton.xml", "C", 10.f, 50.f, 120.f, 18.f);
		gui::RadioButton* other = make<gui::RadioButton>(fx, root, "base\\radiobutton.xml", "Other", 10.f, 80.f, 120.f, 18.f);
		if (!CHECK(a && b && c && other, "radio: makes the buttons")) return;
		other->setGroup("second");
		other->setChecked(true);
		ChangeCounter counter;
		counter.watchState(a);
		counter.watchState(b);
		counter.watchState(c);

		CHECK(a->groupButtons().size() == 3 && other->groupButtons().size() == 1, "radio: the group is the buttons with the same name");
		CHECK(a->checkedInGroup() == nullptr, "radio: none checked at first");

		fx.click(14.f, 19.f);
		CHECK(a->isChecked() && !b->isChecked() && counter.states == 1, "radio: a click checks it and raises one event");
		fx.click(14.f, 39.f);
		CHECK(!a->isChecked() && b->isChecked() && counter.states == 2, "radio: checking B unchecks A");
		CHECK(b->hasState(gui::State::Checked) && !a->hasState(gui::State::Checked), "radio: the Checked bit follows");
		fx.click(14.f, 39.f);
		CHECK(b->isChecked() && counter.states == 2, "radio: a click on the checked button keeps it, with no event");
		CHECK(other->isChecked(), "radio: another group is left alone");

		// the arrows go through the group and round its ends, moving the focus
		CHECK(fx.system.getWindowWithFocus() == b, "radio: a click focuses the button");
		fx.key(K::K_DOWN);
		CHECK(c->isChecked() && !b->isChecked() && fx.system.getWindowWithFocus() == c, "radio: Down checks the next");
		fx.key(K::K_RIGHT);
		CHECK(a->isChecked() && fx.system.getWindowWithFocus() == a, "radio: Right goes round to the first");
		fx.key(K::K_UP);
		CHECK(c->isChecked(), "radio: Up goes round to the last");
		fx.key(K::K_LEFT);
		CHECK(b->isChecked() && counter.states == 6, "radio: Left checks the one before; each step raises an event");

		// a disabled button is stepped over
		c->setEnabled(false);
		fx.key(K::K_DOWN);
		CHECK(a->isChecked(), "radio: a disabled button is stepped over");
		c->setEnabled(true);

		// Space on a checked button changes nothing
		fx.key(K::K_SPACE);
		CHECK(a->isChecked() && counter.states == 7, "radio: Space on the checked button keeps it");

		// a pad's step stops at the ends of the group, so the focus can leave it
		CHECK(!a->onNavigate(K::K_UP), "radio: a step up from the first leaves the group");
		CHECK(a->onNavigate(K::K_DOWN) && b->isChecked(), "radio: a step down checks the next");

		// from code: unchecks the others, no event
		const int events = counter.states;
		c->setChecked(true);
		CHECK(c->isChecked() && !a->isChecked() && !b->isChecked() && counter.states == events, "radio: setChecked unchecks the others, with no event");
		c->setChecked(false);
		CHECK(c->checkedInGroup() == nullptr, "radio: setChecked(false) leaves none checked");

		// joining a group that has a checked button gives up the check
		other->setGroup("");
		c->setChecked(true);
		CHECK(!other->isChecked() && c->isChecked(), "radio: joined, the button is one of the group");
	}

	void test_tab_container()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::TabContainer* tabs = make<gui::TabContainer>(fx, root, "base\\tabcontainer.xml", "Tabs", 10.f, 10.f, 300.f, 200.f);
		if (!CHECK(tabs != nullptr, "tabs: makes one")) return;
		CHECK(tabs->getSelected() == -1 && tabs->getTabCount() == 0, "tabs: none selected without pages");
		gui::WindowBase* one = make<gui::Panel>(fx, *tabs, "base\\tabpage.xml", "One", 0.f, 0.f, 10.f, 10.f);
		gui::WindowBase* two = make<gui::Panel>(fx, *tabs, "base\\tabpage.xml", "Two", 0.f, 0.f, 10.f, 10.f);
		gui::WindowBase* three = make<gui::Panel>(fx, *tabs, "base\\tabpage.xml", "Three", 0.f, 0.f, 10.f, 10.f);
		if (!CHECK(one && two && three, "tabs: makes the pages")) return;
		gui::Button* inTwo = make<gui::Button>(fx, *two, "base\\button.xml", "InTwo", 10.f, 10.f, 80.f, 24.f);
		if (!CHECK(inTwo != nullptr, "tabs: makes a button on a page")) return;
		ChangeCounter counter;
		counter.watchTabs(tabs);

		// the first page shows, filling the area below the row of tabs
		CHECK(tabs->getSelected() == 0 && one->getVisible() && !two->getVisible() && !three->getVisible(), "tabs: the first page shows");
		const float header = tabs->getHeaderHeight();
		const float pad = tabs->getPagePadding();
		CHECK(near(two->getArea().m_top, header + pad) && near(two->getArea().getWidth(), 300.f - 2.f * pad)
			&& near(two->getArea().getHeight(), 200.f - header - 2.f * pad), "tabs: a page fills the area below the tabs");

		// titles: the page's name, or the one set for it
		CHECK(tabs->getTabTitle(1) == "Two", "tabs: a tab shows its page's name");
		tabs->setTabTitle(1, "Second");
		CHECK(tabs->getTabTitle(1) == "Second", "tabs: a title replaces the name");
		const gui::Rect r0 = tabs->getTabRect(0);
		const gui::Rect r1 = tabs->getTabRect(1);
		CHECK(near(r1.m_left, r0.m_right) && r1.getWidth() > 2.f * tabs->getTabPadding(), "tabs: tabs run left to right, text and padding wide");
		CHECK(tabs->tabAt(gui::point(r1.m_left + 2.f, 5.f)) == 1 && tabs->tabAt(gui::point(5.f, header + 5.f)) == -1, "tabs: tabAt finds the tab, not the page");

		// a click on a tab selects its page
		const float y = 10.f + header / 2.f;
		fx.click(10.f + r1.m_left + 4.f, y);
		CHECK(tabs->getSelected() == 1 && two->getVisible() && !one->getVisible() && counter.tabs == 1, "tabs: a click selects the tab");
		fx.click(10.f + r1.m_left + 4.f, y);
		CHECK(counter.tabs == 1, "tabs: a click on the selected tab changes nothing");
		// a press that leaves the tab selects nothing
		fx.mouseMove(10.f + r1.m_right + 4.f, y);
		fx.mouseButton(true);
		fx.mouseMove(10.f + r0.m_left + 4.f, y);
		fx.mouseButton(false);
		CHECK(tabs->getSelected() == 1, "tabs: a press released on another tab selects nothing");

		// keys, with the focus on the container
		CHECK(fx.system.getWindowWithFocus() == tabs, "tabs: a press on a tab focuses the container");
		fx.key(K::K_RIGHT);
		CHECK(tabs->getSelected() == 2 && counter.tabs == 2, "tabs: Right selects the next tab");
		fx.key(K::K_RIGHT);
		CHECK(tabs->getSelected() == 2, "tabs: and stops at the last");
		fx.key(K::K_HOME);
		CHECK(tabs->getSelected() == 0, "tabs: Home selects the first");
		fx.key(K::K_END);
		CHECK(tabs->getSelected() == 2, "tabs: End the last");
		fx.key(K::K_LEFT);
		CHECK(tabs->getSelected() == 1 && counter.tabs == 5, "tabs: Left the one before");

		// the focus leaves a page that is hidden
		inTwo->setInputFocus(true);
		CHECK(fx.system.getWindowWithFocus() == inTwo, "tabs: a button on the page takes the focus");
		tabs->setSelected(0);
		CHECK(fx.system.getWindowWithFocus() == tabs && counter.tabs == 5, "tabs: setSelected moves the focus out of the hidden page, with no event");

		CHECK(tabs->selectPage("Three") && tabs->getSelectedPage() == three, "tabs: selectPage by name");
		CHECK(!tabs->selectPage("Four"), "tabs: no page of that name");

		// removing the selected page selects the first
		tabs->remove(tabs->getChildren()[2]);
		CHECK(tabs->getSelectedPage() == one && one->getVisible() && tabs->getTabCount() == 2, "tabs: removing the selected page selects the first");

		// a page that leaves the container shows again
		gui::window_ptr twoPtr = tabs->getChildren()[1];
		CHECK(!twoPtr->getVisible(), "tabs: an unselected page is hidden");
		tabs->remove(twoPtr);
		CHECK(twoPtr->getVisible() && tabs->getTabCount() == 1, "tabs: a removed page shows again");

		// a title set at run time belongs to its page, not to the name
		gui::WindowBase* a = make<gui::Panel>(fx, *tabs, "base\\tabpage.xml", "Same", 0.f, 0.f, 10.f, 10.f);
		gui::WindowBase* b = make<gui::Panel>(fx, *tabs, "base\\tabpage.xml", "Same", 0.f, 0.f, 10.f, 10.f);
		if (!CHECK(a && b && tabs->getTabCount() == 3, "tabs: adds two pages of one name")) return;
		tabs->setTabTitle(1, "First same");
		CHECK(tabs->getTabTitle(1) == "First same" && tabs->getTabTitle(2) == "Same", "tabs: setTabTitle names one page only");

		// after load, an index past the end selects nothing and arms nothing
		tabs->setSelected(4);
		CHECK(tabs->getSelectedPage() == one, "tabs: setSelected past the end changes nothing");
		make<gui::Panel>(fx, *tabs, "base\\tabpage.xml", "Four", 0.f, 0.f, 10.f, 10.f);
		make<gui::Panel>(fx, *tabs, "base\\tabpage.xml", "Five", 0.f, 0.f, 10.f, 10.f);
		CHECK(tabs->getTabCount() == 5 && tabs->getSelectedPage() == one, "tabs: a page added later does not take the selection");
	}

	void test_tab_container_disabled_and_ctrl_tab()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::TabContainer* tabs = make<gui::TabContainer>(fx, root, "base\\tabcontainer.xml", "Tabs", 10.f, 10.f, 300.f, 200.f);
		if (!CHECK(tabs != nullptr, "tabs2: makes one")) return;
		gui::WindowBase* pages[4] = {};
		const char* names[4] = { "A", "B", "C", "D" };
		for (int i = 0; i < 4; ++i)
			pages[i] = make<gui::Panel>(fx, *tabs, "base\\tabpage.xml", names[i], 0.f, 0.f, 10.f, 10.f);
		if (!CHECK(pages[0] && pages[3], "tabs2: makes the pages")) return;
		gui::Button* inA = make<gui::Button>(fx, *pages[0], "base\\button.xml", "InA", 10.f, 10.f, 80.f, 24.f);
		if (!CHECK(inA != nullptr, "tabs2: makes a button on a page")) return;
		ChangeCounter counter;
		counter.watchTabs(tabs);

		// B and D are disabled
		tabs->setTabDisabled(1, true);
		tabs->setTabDisabled(3, true);
		CHECK(tabs->isTabDisabled(1) && !tabs->isTabDisabled(2) && !tabs->isTabDisabled(9), "tabs2: isTabDisabled");

		// a click on a disabled tab does nothing
		const float y = 10.f + tabs->getHeaderHeight() / 2.f;
		const gui::Rect rb = tabs->getTabRect(1);
		fx.click(10.f + rb.m_left + 4.f, y);
		CHECK(tabs->getSelected() == 0 && counter.tabs == 0, "tabs2: a click on a disabled tab selects nothing");

		// the keys step over disabled tabs
		tabs->setInputFocus(true);
		fx.key(K::K_RIGHT);
		CHECK(tabs->getSelected() == 2, "tabs2: Right skips a disabled tab");
		fx.key(K::K_RIGHT);
		CHECK(tabs->getSelected() == 2, "tabs2: and stops before a disabled last tab");
		fx.key(K::K_END);
		CHECK(tabs->getSelected() == 2, "tabs2: End takes the last tab that is enabled");
		fx.key(K::K_HOME);
		CHECK(tabs->getSelected() == 0 && counter.tabs == 2, "tabs2: Home the first");

		// Ctrl+Tab from inside a page goes round, past disabled tabs
		inA->setInputFocus(true);
		fx.chord(K::K_CONTROL, K::K_TAB);
		CHECK(tabs->getSelected() == 2 && counter.tabs == 3, "tabs2: Ctrl+Tab from a page selects the next enabled tab");
		CHECK(fx.system.getWindowWithFocus() == tabs, "tabs2: the focus leaves the hidden page for the container");
		fx.chord(K::K_CONTROL, K::K_TAB);
		CHECK(tabs->getSelected() == 0, "tabs2: Ctrl+Tab goes round to the first");
		fx.chord(K::K_CONTROL, K::K_SHIFT, K::K_TAB);
		CHECK(tabs->getSelected() == 2 && counter.tabs == 5, "tabs2: Ctrl+Shift+Tab goes back round");

		// code may still select a disabled tab, and enabling one restores it
		tabs->setSelected(3);
		CHECK(tabs->getSelected() == 3, "tabs2: setSelected picks a disabled tab");
		tabs->setTabDisabled(1, false);
		fx.key(K::K_HOME);
		fx.key(K::K_RIGHT);
		CHECK(tabs->getSelected() == 1, "tabs2: an enabled tab takes keys again");

		// a control that takes every key (a key binder) does not hide
		// Ctrl+Tab from the container
		gui::KeyBinder* binder = make<gui::KeyBinder>(fx, *tabs->getSelectedPage(), "base\\keybinder.xml", "Bind", 10.f, 40.f, 120.f, 24.f);
		if (CHECK(binder != nullptr, "tabs2: makes a key binder on a page"))
		{
			const int at = tabs->getSelected();
			binder->setInputFocus(true);
			fx.chord(K::K_CONTROL, K::K_TAB);
			CHECK(tabs->getSelected() != at, "tabs2: Ctrl+Tab from a key binder switches tabs");
		}

		// with no tab container around it, Ctrl+Tab still moves the focus
		gui::Button* b1 = make<gui::Button>(fx, root, "base\\button.xml", "B1", 400.f, 10.f, 80.f, 24.f);
		gui::Button* b2 = make<gui::Button>(fx, root, "base\\button.xml", "B2", 400.f, 40.f, 80.f, 24.f);
		if (!CHECK(b1 && b2, "tabs2: makes two buttons")) return;
		b1->setInputFocus(true);
		fx.chord(K::K_CONTROL, K::K_TAB);
		CHECK(fx.system.getWindowWithFocus() != b1, "tabs2: an unused Ctrl+Tab moves the focus as Tab does");
		// a container whose tabs are all disabled leaves Ctrl+Tab to Tab
		for (size_t i = 0; i < tabs->getTabCount(); ++i)
			tabs->setTabDisabled(i, true);
		tabs->setInputFocus(true);
		const int stays = tabs->getSelected();
		fx.chord(K::K_CONTROL, K::K_TAB);
		CHECK(tabs->getSelected() == stays && fx.system.getWindowWithFocus() != tabs, "tabs2: with every tab disabled Ctrl+Tab moves the focus");
	}

	void test_tab_container_hover()
	{
		Fixture fx;
		gui::WindowBase& root = fx.system.getRootWindow();
		gui::TabContainer* tabs = make<gui::TabContainer>(fx, root, "base\\tabcontainer.xml", "Tabs", 10.f, 10.f, 300.f, 200.f);
		if (!CHECK(tabs != nullptr, "hover: makes one")) return;
		for (const char* name : { "A", "B", "C" })
			make<gui::Panel>(fx, *tabs, "base\\tabpage.xml", name, 0.f, 0.f, 10.f, 10.f);
		if (!CHECK(tabs->getTabCount() == 3, "hover: makes the pages")) return;
		auto frame = [&](float dt) { fx.system.tick(dt); fx.system.draw(); fx.system.render(); };
		const float y = 10.f + tabs->getHeaderHeight() / 2.f;
		auto tabX = [&](size_t i) { return 10.f + tabs->getTabRect(i).m_left + 4.f; };
		const float duration = tabs->getTransition();
		if (!CHECK(duration > 0.05f, "hover: the scheme gives a transition")) return;
		frame(0.f);

		// the hover layer over a tab fades in: the most opaque quad of the
		// layer's grey (0.110) that covers most of tab C
		const gui::Rect rc = tabs->getTabRect(2);
		auto layerAlpha = [&]() {
			float most = 0.f;
			for (const gui::QuadInfo& q : fx.device.drawn)
			{
				const unsigned long c = q.topLeftCol;
				const unsigned long r = (c >> 16) & 0xff, g = (c >> 8) & 0xff, b = c & 0xff;
				const float width = q.positions[1].x - q.positions[0].x;
				if (q.sdfEdge > 0.f && r == 0x1c && g == r && b == r && width >= rc.getWidth() * 0.8f)
					most = (std::max)(most, ((c >> 24) & 0xff) / 255.f);
			}
			return most;
		};
		CHECK(layerAlpha() < 0.005f, "hover: no layer at rest");
		fx.mouseMove(tabX(2), y);
		frame(0.f);
		frame(duration * 0.4f);
		const float partWay = layerAlpha();
		CHECK(partWay > 0.005f && partWay < 0.075f, "hover: part way, the layer is fading in");
		frame(duration);
		frame(0.f);
		CHECK(layerAlpha() > partWay && layerAlpha() > 0.07f, "hover: then it shows in full");

		// a hover over another tab right after a click leaves the change of
		// tab running as it was: it ends one transition after the click
		fx.click(tabX(1), y);
		frame(0.f);
		CHECK(tabs->getSelected() == 1 && tabs->isTransitioning(), "hover: a click starts the change of tab");
		frame(duration * 0.2f);
		fx.mouseMove(tabX(2), y);
		frame(duration * 0.2f);
		CHECK(tabs->isTransitioning(), "hover: still changing tab");
		frame(duration * 0.7f);
		CHECK(!tabs->isTransitioning(), "hover: moving the cursor did not restart the change of tab");

		// disabling the tab under the cursor drops the Hovered state;
		// enabling it brings it back
		CHECK(tabs->hasState(gui::State::Hovered), "hover: the cursor on a tab sets Hovered");
		tabs->setTabDisabled(2, true);
		CHECK(!tabs->hasState(gui::State::Hovered), "hover: disabling the tab under the cursor clears Hovered");
		tabs->setTabDisabled(2, false);
		CHECK(tabs->hasState(gui::State::Hovered), "hover: enabling it sets Hovered again");
	}

}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: input_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_editbox_character_consumption();
	test_editbox_shift_selection();
	test_editbox_words();
	test_editbox_select_all();
	test_editbox_mouse();
	test_editbox_clipboard();
	test_editbox_numeric_history();
	test_editbox_undo();
	test_editbox_composition();
	test_editbox_right_to_left();
	test_editbox_hit_testing();
	test_editbox_text_field();
	test_text_input_areas();
	test_editbox_multiline();
	test_touch();
	test_navigation();
	test_checkbox_keyboard_activation();
	test_disabled();
	test_slider_keys();
	test_scrollpane_keys();
	test_list_keys();
	test_combobox_keys();
	test_menu_keys();
	test_menu_scroll();
	test_focus_mark();
	test_tab_order();
	test_radio_buttons();
	test_tab_container();
	test_tab_container_disabled_and_ctrl_tab();
	test_tab_container_hover();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
