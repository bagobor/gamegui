// Small control fixes: BaseList::clear detaches its items and drops a
// ListBox's selection; a ScrollBar made without a template is vertical;
// System::loadXml(filename) turns down a file that is not a <root> layout;
// CategorizedList::clear drops its categories and removeCategory takes its
// items along and ignores an index past the end; Editbox keeps MaxLength in
// setText and appends to the text it shows, and edits a grapheme cluster
// (a surrogate pair, an emoji sequence, a letter with its marks) as one
// character.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/markuptext.h"
#include "src/editbox.h"
#include "src/label.h"
#include "src/list.h"
#include "src/slider.h"
#include "src/utils.h"
#include "test_support.h"

#include <cstdio>
#include <memory>
#include <string>

using namespace test_support;

namespace
{
	std::string g_root;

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
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}
	};

	// reaches the protected state the fixes are about
	struct ProbeList : gui::ListBox
	{
		using gui::ListBox::ListBox;
		void select(size_t i) { m_selectedItem = m_children[i]; }
	};

	struct ProbeScrollBar : gui::ScrollBar
	{
		using gui::ScrollBar::ScrollBar;
		bool horizontal() const { return m_horiz; }
	};

	struct ProbeEdit : gui::Editbox
	{
		using gui::Editbox::Editbox;
		std::wstring shown() const { return shownText(); }
		size_t shownAt(size_t pos) const { return shownPos(pos); }
		float offset() const { return m_editOffset; }
		float extent(const std::wstring& t) const { return m_font->getFormattedTextExtent(t, gui::Rect(), m_format); }
		// x from the left of the text, for a box with no parent
		size_t indexAt(float x) { return getTextIndexAtPoint(m_area.getPosition() + gui::point(x + m_editOffset, 1.f)); }
	};

	void test_focus_target_hidden_by_handler()
	{
		struct HideNext : gui::WindowBase
		{
			using WindowBase::WindowBase;
			bool onFocusLost(gui::WindowBase* next) override
			{
				if (next)
					next->setVisible(false);
				return true;
			}
		};
		Fixture fx;
		auto old = std::make_shared<HideNext>(fx.system, "Old");
		auto next = std::make_shared<gui::WindowBase>(fx.system, "Next");
		fx.system.getRootWindow().add(old);
		fx.system.getRootWindow().add(next);
		fx.system.queryInputFocus(old.get());
		CHECK(!fx.system.queryInputFocus(next.get()) && !fx.system.getWindowWithFocus() && !next->getVisible(),
			"focus: losing focus can hide the requested target");
	}

	void test_capture_transfer()
	{
		struct Redirect : gui::WindowBase
		{
			using WindowBase::WindowBase;
			gui::WindowBase* next = nullptr;
			bool onCaptureLost() override
			{
				setVisible(false);
				m_system.queryCaptureInput(next);
				return true;
			}
		};
		Fixture fx;
		auto old = std::make_shared<Redirect>(fx.system, "Old");
		auto requested = std::make_shared<gui::WindowBase>(fx.system, "Requested");
		auto redirect = std::make_shared<gui::WindowBase>(fx.system, "Redirect");
		old->next = redirect.get();
		fx.system.queryCaptureInput(old.get());
		fx.system.queryCaptureInput(requested.get());
		CHECK(fx.system.getCaptureWindow() == redirect.get(), "capture: the losing handler can redirect capture");
		fx.system.queryCaptureInput(old.get());
		CHECK(fx.system.getCaptureWindow() == redirect.get(), "capture: a hidden control cannot reclaim capture");
		fx.system.queryCaptureInput(nullptr);
	}

	void test_key_binder_cancellation()
	{
		Fixture fx;
		auto parent = std::make_shared<gui::WindowBase>(fx.system, "Parent");
		auto binder = std::make_shared<gui::KeyBinder>(fx.system, "Bind");
		fx.system.getRootWindow().add(parent);
		parent->add(binder);
		binder->addScriptEventHandler("On_KeyBind", "this.text = 'bound'");
		using K = gui::EventArgs;
		auto arm = [&] { binder->onMouseButton(K::Left, K::Up); };
		auto release = [&] {
			gui::event e = { 0 };
			e.type = gui::event_keyboard | gui::event_key_up;
			e.keyboard.key = K::K_A;
			fx.system.handle_event(e);
		};
		arm();
		binder->setEnabled(false);
		release();
		CHECK(binder->getText().empty(), "a disabled binder drops exclusive input");
		binder->setEnabled(true);
		arm();
		parent->setVisible(false);
		release();
		CHECK(binder->getText().empty(), "hiding the parent disarms its binder");
		parent->setVisible(true);
		arm();
		release();
		CHECK(binder->getText() == "bound", "a fresh press arms the binder again");
	}

	void test_password_mask()
	{
		Fixture fx;
		ProbeEdit edit(fx.system, "Password");
		edit.setMaxLength(100);
		edit.setText("a\xF0\x9F\x98\x80" "b");
		CHECK(edit.shown() == gui::UTF8ToUTF16("a\xF0\x9F\x98\x80" "b"), "password: a plain box shows its text");
		edit.setPassword(true);
		CHECK(edit.shown() == L"***", "password: one mask per character, a pair included");
		CHECK(edit.shownAt(1) == 1 && edit.shownAt(3) == 2 && edit.shownAt(4) == 3,
			"password: caret offsets skip the second unit of a pair");

		// a lone lead surrogate needs room for its trail
		edit.setMaxLength(4);
		edit.setPassword(false);
		edit.setText("abc");
		edit.onChar(L"\xD83D");
		CHECK(edit.shown() == L"abc", "password: a lone lead with no room for its trail is refused");
		edit.setMaxLength(100);
		edit.setText("a\xF0\x9F\x98\x80" "b");
		edit.setPassword(true);

		// offsets from scripts are kept inside the text and off a pair
		edit.setCaretPos(2);
		edit.onChar(L"z");
		CHECK(edit.getText() == "az\xF0\x9F\x98\x80" "b", "caret: an offset inside a pair snaps before it");
		edit.setSelection(0, 100);
		edit.onChar(L"x");
		CHECK(edit.getText() == "x", "selection: an end past the text is clamped");
		edit.setText("\xF0\x9F\x98\x80");
		edit.setSelection(1, 2);
		edit.onChar(L"y");
		CHECK(edit.getText() == "y", "selection: half a pair selects all of it");
	}

	void test_password_rescroll()
	{
		Fixture fx;
		ProbeEdit edit(fx.system, "Scrolled");
		edit.setFont("Default");
		edit.setSize(gui::Size(60.f, 24.f));
		edit.setMaxLength(100);
		edit.setText("WWWWWWWWWWWWWWWWWWWW");
		if (!CHECK(edit.offset() < 0.f, "password rescroll: a long text scrolls to its end")) return;
		edit.setPassword(true);
		const float width = 60.f - 6.f;
		const float masks = edit.extent(edit.shown());
		CHECK(masks + edit.offset() >= width - 0.5f || edit.offset() == 0.f,
			"password rescroll: the masks leave no empty space at the right");
	}

	void test_list_clear()
	{
		Fixture fx;
		ProbeList list(fx.system, "List");
		auto first = std::make_shared<gui::Label>(fx.system, "First");
		auto second = std::make_shared<gui::Label>(fx.system, "Second");
		list.add(first);
		list.add(second);
		list.select(1);
		CHECK(list.getSelectedItem() == second.get(), "list clear: an item is selected");

		list.clear();
		CHECK(list.getChildren().empty(), "list clear: no items left");
		CHECK(list.getSelectedItem() == nullptr, "list clear: the selection is dropped");
		CHECK(first->getParent() == nullptr && second->getParent() == nullptr,
			"list clear: the items no longer name the list as parent");

		// the list still works after a clear
		list.add(first);
		list.select(0);
		CHECK(list.getSelectedItem() == first.get(), "list clear: items can be added again");
	}

	void test_scrollbar_default()
	{
		Fixture fx;
		ProbeScrollBar bar(fx.system, "Bar");
		CHECK(!bar.horizontal(), "scroll bar: vertical until told otherwise");
	}

	void test_categorized_clear()
	{
		Fixture fx;
		gui::WindowBase* w = fx.system.createWindow(&fx.system.getRootWindow(), "Cats", "CategorizedList");
		gui::CategorizedList* list = dynamic_cast<gui::CategorizedList*>(w);
		if (!CHECK(list != nullptr, "categorized clear: makes a list")) return;
		auto item = std::make_shared<gui::Label>(fx.system, "Item");
		list->getCategoryByIndex(list->addCategory("A"))->add(item.get());
		CHECK(list->getChildren().size() == 1 && list->getCategoryCount() == 1, "categorized clear: has an item");
		list->clear();
		CHECK(list->getChildren().empty(), "categorized clear: no items left");
		CHECK(list->getCategoryCount() == 0, "categorized clear: no categories left");
		CHECK(item->getParent() == nullptr, "categorized clear: the item is detached");
	}

	void test_remove_category()
	{
		Fixture fx;
		gui::WindowBase* w = fx.system.createWindow(&fx.system.getRootWindow(), "Cats", "CategorizedList");
		gui::CategorizedList* list = dynamic_cast<gui::CategorizedList*>(w);
		if (!CHECK(list != nullptr, "remove category: makes a list")) return;
		auto kept = std::make_shared<gui::Label>(fx.system, "Kept");
		auto dropped = std::make_shared<gui::Label>(fx.system, "Dropped");
		list->getCategoryByIndex(list->addCategory("A"))->add(kept.get());
		list->getCategoryByIndex(list->addCategory("B"))->add(dropped.get());

		list->removeCategory(1);
		CHECK(list->getCategoryCount() == 1, "remove category: the category is gone");
		CHECK(dropped->getParent() == nullptr, "remove category: its item leaves the list");
		CHECK(kept->getParent() == list && list->getChildren().size() == 1,
			"remove category: the other category keeps its item");

		// scripts can pass any index
		list->removeCategory(5);
		CHECK(list->getCategoryCount() == 1, "remove category: an index past the end removes nothing");
	}

	void test_editbox_text()
	{
		Fixture fx;
		gui::Editbox* edit = dynamic_cast<gui::Editbox*>(
			fx.system.loadXml(fx.system.getRootWindow(), "base\\editbox.xml"));
		if (!CHECK(edit != nullptr, "editbox: makes an editbox")) return;
		edit->setMaxLength(4);
		edit->setText("123456");
		CHECK(edit->getText() == "1234", "editbox: setText keeps MaxLength");
		edit->setMaxLength(10);
		edit->appendText("ab");
		CHECK(edit->getText() == "1234ab", "editbox: appendText adds to the edited text");
		edit->appendText("cdefgh");
		CHECK(edit->getText() == "1234abcdef", "editbox: appendText keeps MaxLength");

		// U+1F600 is two UTF-16 units: a cut never splits it
		const std::string face = "\xF0\x9F\x98\x80";
		edit->setMaxLength(5);
		edit->setText("1234" + face);
		CHECK(edit->getText() == "1234", "editbox: setText cuts before a surrogate pair");
		edit->setMaxLength(10);
		edit->setText("123" + face + "56");
		edit->setMaxLength(4);
		CHECK(edit->getText() == "123", "editbox: setMaxLength cuts before a surrogate pair");
		CHECK(gui::UTF8ToUTF16("a\xFF" "b") == L"a\xFFFD" L"b",
			"utf: a byte that is not UTF-8 reads as U+FFFD, not thrown");
		CHECK(gui::UTF8ToUTF16("\xFF" + face) == gui::UTF8ToUTF16("\xEF\xBF\xBD" + face),
			"utf: an emoji after a bad byte is kept");
		CHECK(gui::UTF8ToUTF16("a\xE2\x82") == L"a\xFFFD",
			"utf: a cut sequence reads as one U+FFFD");
		CHECK(gui::UTF8ToUTF16("\xED\xA0\x80x") == L"\xFFFDx",
			"utf: an encoded surrogate reads as one U+FFFD");
		// the same repair as UTF-8: well-formed text is kept byte for byte
		CHECK(gui::UTF8ReplaceInvalid("a\xC3\xA9" + face + "b") == "a\xC3\xA9" + face + "b" && gui::UTF8ReplaceInvalid("").empty(),
			"utf: well-formed text is kept as it is");
		CHECK(gui::UTF8ReplaceInvalid("a\xFF\xE9" "b") == "a\xEF\xBF\xBD\xEF\xBF\xBD" "b",
			"utf: each bad byte becomes U+FFFD");
		CHECK(gui::UTF8ReplaceInvalid("a\xE2\x82") == "a\xEF\xBF\xBD" && gui::UTF8ReplaceInvalid("\xED\xA0\x80x") == "\xEF\xBF\xBDx",
			"utf: a cut or ill-formed sequence becomes one U+FFFD");
		CHECK(gui::UTF8ToUTF16("caf\xE9 d\xE9j\xE0") == L"caf\xFFFD d\xFFFDj\xFFFD",
			"utf: Latin-1 bytes read as one U+FFFD each");
		CHECK(gui::UTF8ToUTF16("\xC0\xAF\xF4\x90\x80\x80") == L"\xFFFD\xFFFD",
			"utf: an overlong form and a code point past U+10FFFF read as one U+FFFD each");
		CHECK(gui::UTF16ToUTF8(std::wstring(L"a") + (wchar_t)0xD83D) == "a",
			"utf: an unpaired surrogate is dropped, not thrown");
		CHECK(gui::PointToString(gui::point(10.f, 20.f)) == "10 20"
			&& gui::SizeToString(gui::Size(30.f, 40.f)) == "30 40"
			&& gui::RectToString(gui::Rect(1.f, 2.f, 4.f, 6.f)) == "1 2 3 4",
			"utils: points, sizes and rects print as whole numbers");

		// a surrogate pair is one character to the caret, Backspace and Delete
		using K = gui::EventArgs;
		auto key = [&](gui::EventArgs::Keys k) { edit->onKeyboardButton(k, K::Down); edit->onKeyboardButton(k, K::Up); };
		edit->setSize(gui::Size(200.f, 24.f));
		edit->setMaxLength(100);
		// (checked by what is left after the next edit: a half pair would read
		// as nothing, so the text alone could not tell)
		edit->setText("a" + face);           // caret at the end
		key(K::K_BACK);
		key(K::K_BACK);
		CHECK(edit->getText().empty(), "editbox: two Backspaces remove a pair and a letter");
		edit->setText(face + "b");
		key(K::K_LEFT);                      // before b
		key(K::K_LEFT);                      // before the face, not inside it
		edit->onChar(L"z");
		CHECK(edit->getText() == "z" + face + "b", "editbox: Left steps over a whole pair");
		key(K::K_DELETE);
		key(K::K_DELETE);
		CHECK(edit->getText() == "z", "editbox: Delete removes a whole pair");

		// typed past U+FFFF, the way System::handleChar passes it on
		edit->setText("x");
		const unsigned code = 0x1F600;
		const wchar_t typed[3] = { (wchar_t)(sizeof(wchar_t) == 2 ? 0xD83D : code),
			(wchar_t)(sizeof(wchar_t) == 2 ? 0xDE00 : 0), 0 };
		edit->onChar(typed);
		CHECK(edit->getText() == "x" + face, "editbox: a typed character past U+FFFF is kept whole");
		key(K::K_BACK);
		CHECK(edit->getText() == "x", "editbox: and one Backspace removes it");

		// a pair that would not fit leaves the selection it would replace
		edit->setMaxLength(4);
		edit->setText("abcd");
		edit->setSelection(1, 2);
		edit->onChar(typed);
		CHECK(edit->getText() == "abcd", "editbox: a pair too long for the box keeps the selection");
		edit->onChar(L"z");
		CHECK(edit->getText() == "azcd", "editbox: and a letter still replaces it");

		// setText drops a selection that would lie past the new text
		edit->setText("hello");
		edit->setSelection(3, 5);
		edit->setText("a");
		edit->onChar(L"b");
		CHECK(edit->getText() == "ab", "editbox: setText drops the old selection");
		edit->setMaxLength(100);

		// a box with no width yet still moves its caret
		edit->setSize(gui::Size(0.f, 24.f));
		edit->setText("");
		edit->onChar(L"a");
		edit->onChar(L"b");
		CHECK(edit->getText() == "ab", "editbox: typing into a box with no width keeps the order");
		key(K::K_LEFT);
		key(K::K_BACK);
		CHECK(edit->getText() == "b", "editbox: and the caret keys work in it");
	}

	void test_editbox_clusters()
	{
		Fixture fx;
		ProbeEdit edit(fx.system, "Clusters");
		edit.setSize(gui::Size(200.f, 24.f));
		edit.setMaxLength(100);
		using K = gui::EventArgs;
		auto key = [&](gui::EventArgs::Keys k) { edit.onKeyboardButton(k, K::Down); edit.onKeyboardButton(k, K::Up); };

		// a grapheme cluster is one character, whatever its code points
		const std::string family = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7"; // man ZWJ woman ZWJ girl
		const std::string flag = "\xF0\x9F\x87\xBA\xF0\x9F\x87\xA6";       // regional indicators U A
		const std::string accent = "e\xCC\x81";                              // e + combining acute
		const std::string thumb = "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD";      // thumbs up + skin tone
		const std::string heart = "\xE2\x9D\xA4\xEF\xB8\x8F";                // heart + variation selector

		const std::string clusters[] = { family, flag, accent, thumb, heart };
		for (const std::string& c : clusters)
		{
			edit.setText("a" + c);
			key(K::K_BACK);
			CHECK(edit.getText() == "a", "clusters: one Backspace removes a whole cluster");
			edit.setText(c + "b");
			key(K::K_LEFT);
			key(K::K_LEFT);
			edit.onChar(L"z");
			CHECK(edit.getText() == "z" + c + "b", "clusters: Left steps over a whole cluster");
			key(K::K_DELETE);
			CHECK(edit.getText() == "zb", "clusters: one Delete removes a whole cluster");
			edit.setText("x" + c);
			edit.setCaretPos(2);
			edit.onChar(L"y");
			CHECK(edit.getText() == "xy" + c, "clusters: an offset inside a cluster snaps before it");
		}

		// a selection that touches part of a cluster takes all of it
		edit.setText("a" + flag + "b");
		edit.setSelection(2, 3);
		edit.onChar(L"z");
		CHECK(edit.getText() == "azb", "clusters: part of a flag selects the whole flag");

		// an empty selection inside a cluster stays empty
		edit.setText(flag);
		edit.setSelection(2, 2);
		edit.onChar(L"z");
		CHECK(edit.getText() == flag + "z", "clusters: an empty selection replaces nothing");

		// a typed joiner that merges two emoji leaves the caret after it
		const std::string man = "\xF0\x9F\x91\xA8", woman = "\xF0\x9F\x91\xA9";
		edit.setText(man + woman);
		key(K::K_LEFT);
		edit.onChar(L"\x200D");
		edit.onChar(L"z");
		CHECK(edit.getText() == man + "\xE2\x80\x8D" + woman + "z", "clusters: the caret stays after a typed joiner");

		// typing over a selection puts the text where the selection was, even
		// when removing it joins two lone flag letters into one flag
		const std::string letterU = "\xF0\x9F\x87\xBA", letterA = "\xF0\x9F\x87\xA6";
		edit.setText(letterU + "x" + letterA);
		edit.setSelection(2, 3);
		edit.onChar(L"z");
		CHECK(edit.getText() == letterU + "z" + letterA, "clusters: typed text replaces the selection in place");

		// MaxLength never keeps part of a cluster
		edit.setMaxLength(5);
		edit.setText("ab" + flag);
		CHECK(edit.getText() == "ab", "clusters: setText cuts before a cluster");
		edit.setMaxLength(100);

		// a click never lands inside a cluster, however the font draws it
		edit.setFont("Default");
		edit.setText("a" + family + "b");
		bool inside = false;
		for (float x = 0.f; x < 150.f; x += 1.f)
		{
			const size_t at = edit.indexAt(x);
			inside = inside || (at > 1 && at < 9);
		}
		CHECK(!inside, "clusters: a click never puts the caret inside a cluster");

		// a password box shows one mask per cluster
		edit.setText(family + accent + "c");
		edit.setPassword(true);
		CHECK(edit.shown() == L"***", "clusters: one mask per cluster");
		CHECK(edit.shownAt(8) == 1 && edit.shownAt(10) == 2, "clusters: caret offsets count clusters");
		edit.setPassword(false);
	}

	struct ProbeLabel : gui::Label
	{
		using gui::Label::Label;
		/// what the label draws in an area of this size
		std::wstring shown(float w, float h)
		{
			gui::Font::SpacingScope spacing(m_font.get(), m_spacing);
			return fittedText(gui::Size(w, h));
		}
		float extent(const std::wstring& t) { return m_font->getTextExtent(t); }
		size_t lines(const std::wstring& t, float w) { return m_font->getFormattedLineCount(t, gui::Rect(0.f, 0.f, w, 0.f), m_format); }
		float lineHeight() { return m_font->getLineSpacing(); }
	};

	void test_label_ellipsis()
	{
		Fixture fx;
		ProbeLabel label(fx.system, "Cut");
		label.setFont("Default");
		const std::wstring dots = L"\x2026";
		const std::string text = "Hello wonderful world";
		const std::wstring wide = gui::UTF8ToUTF16(text);
		label.setText(text);
		const float full = label.extent(wide);
		const float line = label.lineHeight();

		// clipped, as before, unless asked
		CHECK(label.shown(full / 2, line) == wide, "ellipsis: a label clips its text by default");
		label.setOverflow(gui::OverflowEllipsis);
		CHECK(label.shown(full + 1.f, line) == wide, "ellipsis: text that fits is drawn whole");
		label.setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(full + 1.f, line)));
		CHECK(!label.isTextCut(), "ellipsis: and is not reported as cut");

		const std::wstring half = label.shown(full / 2, line);
		CHECK(half.size() > 1 && half.size() < wide.size() && half.back() == dots[0], "ellipsis: text too wide ends in an ellipsis");
		CHECK(wide.compare(0, half.size() - 1, half, 0, half.size() - 1) == 0, "ellipsis: before it comes the start of the text");
		CHECK(label.extent(half) <= full / 2, "ellipsis: and the whole fits the label");
		CHECK(half.size() < 2 || half[half.size() - 2] != L' ', "ellipsis: no space is left before it");
		label.setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(full / 2, line)));
		CHECK(label.isTextCut(), "ellipsis: a cut text is reported");
		CHECK(label.getText() == text, "ellipsis: the label still holds the whole text");

		// the cut comes after "Hello " at this width: the space goes
		const std::wstring hello = label.shown(label.extent(L"Hello w") + label.extent(dots) - 1.f, line);
		CHECK(hello == L"Hello" + dots, "ellipsis: a cut after a space drops the space");

		// no room for anything: the ellipsis alone
		CHECK(label.shown(1.f, line) == dots, "ellipsis: with no room the ellipsis is all there is");

		// each line of a text with line breaks is cut on its own
		label.setText("short\nA line much too long to fit");
		const std::wstring two = label.shown(label.extent(L"A line much"), line * 2);
		CHECK(two.compare(0, 6, L"short\n") == 0 && two.back() == dots[0], "ellipsis: only the line that is too long is cut");

		// never inside a character: a family of four people is 11 units
		const std::string family = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7\xE2\x80\x8D\xF0\x9F\x91\xA6";
		label.setText(family + family + family);
		const std::wstring three = gui::UTF8ToUTF16(family + family + family);
		bool whole = true;
		for (float w = 1.f; w < label.extent(three); w += 1.f)
		{
			const std::wstring cut = label.shown(w, line);
			whole = whole && (cut.size() - 1) % 11 == 0;
		}
		CHECK(whole, "ellipsis: a cut never falls inside a character");

		// wrapped text: the last line that fits ends in the ellipsis
		label.setTextFormatting(gui::WordWrapLeftAligned);
		const std::string para = "one two three four five six seven eight nine ten eleven twelve";
		label.setText(para);
		const float narrow = label.extent(L"one two three");
		const size_t needed = label.lines(gui::UTF8ToUTF16(para), narrow);
		if (!CHECK(needed > 2, "ellipsis: the paragraph wraps into more than two lines")) return;
		const std::wstring wrapped = label.shown(narrow, line * 2);
		CHECK(wrapped.back() == dots[0] && label.lines(wrapped, narrow) <= 2, "ellipsis: wrapped text is cut to the lines that fit");
		CHECK(wrapped.size() > 10, "ellipsis: and keeps what fits before the cut");
		CHECK(label.shown(narrow, line * (float)needed) == gui::UTF8ToUTF16(para), "ellipsis: wrapped text that fits is drawn whole");
	}

	void test_editbox_placeholder()
	{
		Fixture fx;
		gui::Editbox* edit = dynamic_cast<gui::Editbox*>(
			fx.system.loadXml(fx.system.getRootWindow(), "base\\editbox.xml"));
		if (!CHECK(edit != nullptr, "placeholder: makes an editbox")) return;
		edit->setArea(gui::Rect(gui::point(10.f, 10.f), gui::Size(200.f, 24.f)));
		edit->setText("");

		auto quads = [&]()
		{
			edit->invalidate();
			fx.system.draw();
			fx.system.render();
			return fx.device.quadsDrawn;
		};
		const size_t empty = quads();
		edit->setPlaceholder("abc");

		CHECK(edit->getPlaceholder() == "abc", "placeholder: the text is kept");
		CHECK(quads() == empty + 3, "placeholder: an empty box draws its placeholder");
		CHECK(edit->getText().empty(), "placeholder: which is not the box's text");
		edit->onChar(L"x");
		CHECK(quads() == empty + 1, "placeholder: typed text takes its place");
		edit->setText("");
		CHECK(quads() == empty + 3, "placeholder: and it is back when the box is empty again");
	}

	void test_load_non_root()
	{
		Fixture fx;
		fx.log.quiet = true;
		const size_t children = fx.system.getRootWindow().getChildren().size();
		gui::WindowBase* w = fx.system.loadXml("guitest/tooltip.xml");
		CHECK(w == nullptr, "load non-root: a single-window file is turned down");
		CHECK(fx.log.errors.size() == 1, "load non-root: and the reason is logged");
		CHECK(fx.system.getRootWindow().getChildren().size() == children, "load non-root: nothing is added");
		fx.log.errors.clear();

		w = fx.system.loadXml(fx.system.getRootWindow(), "guitest/tooltip.xml");
		CHECK(w != nullptr && w->getParent() == &fx.system.getRootWindow(),
			"load non-root: loads into a parent");
	}

	struct ProbeMarkup : gui::MarkupText
	{
		using gui::MarkupText::MarkupText;
		struct Line { float right; std::string text; };
		/// every line: where its last chunk ends, measured as it is drawn,
		/// and its text
		std::vector<Line> lines()
		{
			std::vector<Line> out;
			for (const PTextLine& line : m_textlines)
			{
				Line l = { 0.f, std::string() };
				for (const TextPtr& chunk : line->children)
				{
					const std::string part = m_text.substr(chunk->start + line->start, chunk->len);
					l.text += part;
					l.right = (std::max)(l.right, chunk->area.m_left + chunk->font->getTextExtent(part));
				}
				out.push_back(l);
			}
			return out;
		}
		float width() const { return m_viewport.getWidth(); }
		std::vector<gui::FontPtr> fonts() const
		{
			std::vector<gui::FontPtr> out;
			for (const PTextLine& line : m_textlines)
				for (const TextPtr& chunk : line->children)
					out.push_back(chunk->font);
			return out;
		}
	};

	void test_markup_styles()
	{
		Fixture fx;
		gui::WindowManager& wm = fx.system.getWindowManager();
		gui::FontPtr plain = wm.loadFont("Default");
		if (!CHECK(plain != nullptr, "styles: the default font loads")) return;

		gui::FontPtr bold = wm.loadFontStyle(plain, true, false);
		gui::FontPtr italic = wm.loadFontStyle(plain, false, true);
		gui::FontPtr both = wm.loadFontStyle(plain, true, true);
		CHECK(wm.loadFontStyle(plain, false, false) == plain, "styles: neither bold nor italic is the font itself");
		CHECK(bold && bold != plain && italic && italic != plain && both && both != bold && both != italic,
			"styles: bold, italic and both are fonts of their own");
		CHECK(wm.loadFontStyle(plain, true, false) == bold, "styles: asked again, the same font comes back");
		CHECK(bold->getName() == plain->getName() + "#bold" && both->getName() == plain->getName() + "#bold#italic",
			"styles: named after the font and the style");

		// the default font names a bold file: wider letters. Its slant is
		// made from the plain file and moves no letter.
		const std::string word = "Wide words weigh more";
		const float w = plain->getTextExtent(word);
		CHECK(bold->getTextExtent(word) > w + 5.f, "styles: bold text is wider");
		// (the width is of the ink: the last letter leans a little past its place)
		CHECK(italic->getTextExtent(word) > w - 0.01f && italic->getTextExtent(word) < w + 3.f, "styles: italic text about as wide as plain");
		CHECK(bold->getLineSpacing() == plain->getLineSpacing(), "styles: the lines are as high");

		// a font that names no bold file makes one: each letter a 24th of an em further on
		gui::FontPtr made = wm.loadFont("emojitest");
		if (CHECK(made != nullptr, "styles: the test font loads"))
		{
			gui::FontPtr madeBold = wm.loadFontStyle(made, true, false);
			const float plainWidth = made->getTextExtent(word);
			const float boldWidth = madeBold->getTextExtent(word);
			CHECK(madeBold != made, "styles: a bold is made without a bold file");
			CHECK(boldWidth > plainWidth + 20.f * 0.9f && boldWidth < plainWidth + 21.f * 1.5f,
				"styles: a made bold is wider by its letter spacing");
		}

		// markup chunks take the styled fonts, and their widths
		ProbeMarkup markup(fx.system, "Markup");
		markup.setFont("Default");
		markup.setArea(gui::Rect(gui::point(10.f, 10.f), gui::Size(600.f, 20.f)));
		markup.setText("plain [b]bold[/b] [i]slanted[/i] [b][i]both[/i][/b] plain");
		const std::vector<gui::FontPtr> fonts = markup.fonts();
		CHECK(fonts.size() >= 4, "styles: the markup has its chunks");
		bool hasBold = false, hasItalic = false, hasBoth = false;
		for (const gui::FontPtr& f : fonts)
		{
			hasBold = hasBold || f == bold;
			hasItalic = hasItalic || f == italic;
			hasBoth = hasBoth || f == both;
		}
		CHECK(hasBold && hasItalic && hasBoth, "styles: [b], [i] and the two together pick their fonts");

		// and they draw: the bold word covers more of the atlas than the plain one would
		fx.system.getRootWindow().add(std::make_shared<ProbeMarkup>(fx.system, "Shown"));
		ProbeMarkup* shown = dynamic_cast<ProbeMarkup*>(fx.system.getRootWindow().child("Shown").get());
		if (!CHECK(shown != nullptr, "styles: adds a markup window")) return;
		shown->setFont("Default");
		shown->setVisible(true);
		shown->setArea(gui::Rect(gui::point(10.f, 10.f), gui::Size(600.f, 20.f)));
		shown->setText("[b]bold[/b] and [i]slanted[/i]");
		fx.system.draw();
		fx.system.render();
		CHECK(fx.device.drawn.size() >= 14, "styles: styled chunks are drawn");
	}

	/// Lays 'text' out at a range of widths: no line runs past the right
	/// edge, and the lines hold the text with nothing lost or said twice.
	void check_markup_wrap(const std::string& text, const char* what, size_t narrowLines)
	{
		Fixture fx;
		// the window keeps its text as well-formed UTF-8
		const std::string kept = gui::UTF8ReplaceInvalid(text);
		std::string plain;	// the text without its tags
		for (size_t i = 0; i < kept.size(); ++i)
		{
			if (kept[i] == '[') { i = kept.find(']', i); continue; }
			plain += kept[i];
		}

		for (float width = 90.f; width <= 330.f; width += 17.f)
		{
			ProbeMarkup markup(fx.system, "Markup");
			markup.setFont("Default");
			markup.setArea(gui::Rect(gui::point(10.f, 10.f), gui::Size(width, 20.f)));
			markup.setText(text);
			const std::vector<ProbeMarkup::Line> lines = markup.lines();
			char label[128];
			if (width == 90.f)
			{
				snprintf(label, sizeof(label), "%s: the text is kept as well-formed UTF-8", what);
				CHECK(markup.getText() == kept, label);
				snprintf(label, sizeof(label), "%s: narrow text takes many lines", what);
				CHECK(lines.size() > narrowLines, label);
			}
			float worst = 0.f;
			std::string joined;
			for (const ProbeMarkup::Line& line : lines)
			{
				worst = (std::max)(worst, line.right - markup.width());
				joined += line.text;
			}
			snprintf(label, sizeof(label), "%s: no line runs past the right edge at width %g (by %g)", what, width, worst);
			CHECK(worst <= 0.01f, label);
			// every word is on some line, once: only the spaces lines broke at are gone
			std::string a, b;
			for (char c : joined) if (c != ' ') a += c;
			for (char c : plain) if (c != ' ') b += c;
			snprintf(label, sizeof(label), "%s: no word is lost or repeated at width %g", what, width);
			if (!CHECK(a == b, label))
				printf("  got: %s\n", joined.c_str());
		}
	}

	void test_markup_wrap()
	{
		check_markup_wrap("The quick brown fox jumps over a lazy dog and I saw a cat sit on a mat by a "
			"river in May, then a [color=FF2040C0]coloured span of several words[/color] and a few more "
			"words to fill a line or two, i o u a e, x y z. Then one word that no line holds: "
			"Pneumonoultramicroscopicsilicovolcanoconiosis\xC3\xA9\xCC\x81 and the end.", "markup", 12);
	}

	// A word no line holds, with bytes that are not UTF-8 in it (Latin-1
	// text): each reads as U+FFFD, three bytes as UTF-8 where the text had
	// one, so a cut counted in the bytes of what was measured lands too far
	// along a text that still has the bad bytes. The word ends where a tag
	// starts, so such a cut runs into the next span.
	void test_markup_wrap_bad_bytes()
	{
		check_markup_wrap("Caf\xE9 d\xE9j\xE0 vu, then one word that no line holds: "
			"\xE9\xE9\xE9\xE9Pneumono\xE9\xE9ultramicro\xFFscopicsilico\xE9\xE9\xE9volcanoconiosis\xE9\xE9\xE9\xE9\xE9\xE9"
			"[color=FF2040C0]coloured[/color] and the end.", "markup bad bytes", 6);
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: controls_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_list_clear();
	test_scrollbar_default();
	test_load_non_root();
	test_categorized_clear();
	test_remove_category();
	test_editbox_text();
	test_focus_target_hidden_by_handler();
	test_capture_transfer();
	test_key_binder_cancellation();
	test_password_mask();
	test_password_rescroll();
	test_editbox_clusters();
	test_label_ellipsis();
	test_editbox_placeholder();
	test_markup_wrap();
	test_markup_wrap_bad_bytes();
	test_markup_styles();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
