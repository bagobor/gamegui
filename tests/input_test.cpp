// Keyboard, clipboard and focus behaviour of the controls, driven through
// System the way a host drives it: keys with their modifiers held, clicks at
// cursor positions.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/button.h"
#include "src/checkbox.h"
#include "src/combobox.h"
#include "src/list.h"
#include "src/menu.h"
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
		void hold(K::Keys k)
		{
			gui::event e = { 0 };
			e.type = gui::event_keyboard | gui::event_key_down;
			e.keyboard.key = k;
			system.handle_event(e);
		}
		void release(K::Keys k)
		{
			gui::event e = { 0 };
			e.type = gui::event_keyboard | gui::event_key_up;
			e.keyboard.key = k;
			system.handle_event(e);
		}
		void character(unsigned int code)
		{
			gui::event e = { 0 };
			e.type = gui::event_char;
			e.text.code = code;
			system.handle_event(e);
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
		fx.chord(K::K_CONTROL, K::K_INSERT);
		CHECK(clip->text == "abc", "clipboard: Control and Insert copy");
		fx.key(K::K_END);
		fx.chord(K::K_SHIFT, K::K_INSERT);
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

	bool near(float a, float b) { return a > b - 0.011f && a < b + 0.011f; }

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

	test_editbox_shift_selection();
	test_editbox_words();
	test_editbox_select_all();
	test_editbox_mouse();
	test_editbox_clipboard();
	test_disabled();
	test_slider_keys();
	test_scrollpane_keys();
	test_list_keys();
	test_combobox_keys();
	test_menu_keys();
	test_focus_mark();
	test_tab_order();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
