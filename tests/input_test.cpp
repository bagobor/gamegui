// Keyboard, clipboard and focus behaviour of the controls, driven through
// System the way a host drives it: keys with their modifiers held, clicks at
// cursor positions.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/button.h"
#include "src/checkbox.h"
#include "src/editbox.h"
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

		Fixture()
			: fs(std::make_shared<DiskFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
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

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
