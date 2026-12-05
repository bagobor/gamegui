// State bits: every window keeps a mask of the states styles select on, and
// the code that picks a control's look sets them. A button's and a check
// box's bits follow the look they draw; the system gives a plain window its
// Hovered; focus and enabling set theirs; an application's own bits change
// nothing else.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/menu.h"
#include "test_support.h"

#include <cstdio>
#include <functional>
#include <memory>
#include <string>

using namespace test_support;
namespace State = gui::State;

namespace
{
	std::string g_root;

	gui::event mouseMove(float x, float y)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_move;
		e.mouse.x = (int)x;
		e.mouse.y = (int)y;
		return e;
	}

	gui::event mouseButton(bool down)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_button | (down ? gui::event_key_down : gui::event_key_up);
		e.mouse.button = gui::button_left;
		return e;
	}

	gui::event key(gui::EventArgs::Keys k, bool down)
	{
		gui::event e = {};
		e.keyboard.type = gui::event_keyboard | (down ? gui::event_key_down : gui::event_key_up);
		e.keyboard.key = k;
		return e;
	}

	// Checkbox::visualState() is protected: the look the box draws
	struct CheckboxLook : gui::Checkbox
	{
		using gui::Checkbox::visualState;
	};
	int lookOf(gui::Checkbox& c) { return (c.*(&CheckboxLook::visualState))(); }

	// the data directory, with one layout of the test's own
	struct ProbeFilesystem : DiskFilesystem
	{
		using DiskFilesystem::DiskFilesystem;

		std::string load_text(const std::string& filename) override
		{
			if (filename == "probe/ticked.xml")
				return "<?xml version=\"1.0\" ?>\n"
					"<Checkbox name=\"Ticked\">\n"
					"<Properties><Checked>true</Checked></Properties>\n"
					"</Checkbox>\n";
			if (filename == "probe/disabled.xml")
				return "<?xml version=\"1.0\" ?>\n"
					"<Panel name=\"Off\">\n"
					"<Properties><Enabled>false</Enabled></Properties>\n"
					"</Panel>\n";
			if (filename == "probe/ticked.lua" || filename == "probe/disabled.lua")
				return std::string();
			return DiskFilesystem::load_text(filename);
		}
	};

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;

		Fixture()
			: fs(std::make_shared<ProbeFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
			log.quiet = true;
			// one GUI unit per pixel of the device's viewport: the cursor is where an event says
			renderer.setOriginalSize(gui::Size(1024.f, 768.f));
		}

		template <typename T>
		T* make(const char* type, const char* name, const gui::Rect& area)
		{
			T* w = dynamic_cast<T*>(system.createWindow(&system.getRootWindow(), name, type));
			if (CHECK(w != nullptr, "makes a window by type"))
				w->setArea(area);
			return w;
		}

		bool frame(float dt = 0.016f)
		{
			system.tick(dt);
			const bool changed = system.draw();
			system.render();
			return changed;
		}
	};

	void test_names()
	{
		unsigned short bit = 0;
		CHECK(gui::parseStateName("hovered", bit) && bit == State::Hovered, "reads a state name");
		CHECK(gui::parseStateName("USER3", bit) && bit == State::User3, "in any letter case");
		CHECK(gui::parseStateName("Checked", bit) && bit == State::Checked && gui::parseStateName("focused", bit) && bit == State::Focused
			&& gui::parseStateName("pressed", bit) && bit == State::Pressed && gui::parseStateName("open", bit) && bit == State::Open
			&& gui::parseStateName("disabled", bit) && bit == State::Disabled && gui::parseStateName("user1", bit) && bit == State::User1
			&& gui::parseStateName("user2", bit) && bit == State::User2 && gui::parseStateName("user4", bit) && bit == State::User4, "reads all ten");
		bit = 7;
		CHECK(!gui::parseStateName("glowing", bit) && !gui::parseStateName("", bit) && !gui::parseStateName("hover", bit) && bit == 7,
			"refuses any other name and leaves the bit alone");
		CHECK(std::string(gui::stateName(State::Hovered)) == "hovered" && std::string(gui::stateName(State::User4)) == "user4", "names a bit");
		for (unsigned short b = 1; b <= State::User4; b = (unsigned short)(b << 1))
		{
			unsigned short back = 0;
			CHECK(gui::parseStateName(gui::stateName(b), back) && back == b, "a bit's name reads back as the bit");
		}
		CHECK(std::string(gui::stateName(0)).empty() && std::string(gui::stateName(State::Hovered | State::Pressed)).empty()
			&& std::string(gui::stateName(1024)).empty(), "no name for what is not one state bit");
		CHECK(State::Disabled > State::Pressed && State::Pressed > State::Hovered && State::Hovered > State::Focused
			&& State::Focused > State::Checked, "the stronger state has the higher bit");
	}

	// the bits a button's look stands for
	bool buttonBitsMatch(const gui::Button& b)
	{
		const unsigned short look = b.getStateMask() & (State::Hovered | State::Pressed);
		switch (b.getState())
		{
		case gui::Button::Normal: return look == 0;
		case gui::Button::Hovered: return look == State::Hovered;
		case gui::Button::Pushed: return (look & State::Pressed) != 0;
		default: return true;
		}
	}

	void test_button()
	{
		Fixture f;
		gui::Button* b = f.make<gui::Button>("Button", "b", gui::Rect(100.f, 100.f, 200.f, 140.f));
		if (!b) return;
		f.frame();
		CHECK(b->getStateMask() == 0, "a new button has no state");

		f.system.handle_event(mouseMove(150.f, 120.f));
		CHECK(b->getState() == gui::Button::Hovered && buttonBitsMatch(*b), "move in: hovered");
		CHECK(b->hasState(State::Hovered) && !b->hasState(State::Pressed), "which is the Hovered bit alone");
		f.system.handle_event(mouseButton(true));
		CHECK(b->getState() == gui::Button::Pushed && buttonBitsMatch(*b), "press: pressed");
		CHECK(b->hasState(State::Pressed), "which is the Pressed bit");
		f.system.handle_event(mouseMove(400.f, 400.f));
		CHECK(buttonBitsMatch(*b), "move out with the button held: bits follow the look");
		f.system.handle_event(mouseButton(false));
		CHECK(buttonBitsMatch(*b) && !b->hasState(State::Pressed), "release outside: not pressed");
		f.system.handle_event(mouseMove(401.f, 401.f));
		CHECK(b->getState() == gui::Button::Normal && buttonBitsMatch(*b) && !b->hasState(State::Hovered), "the cursor away: no state");
		f.system.handle_event(mouseMove(150.f, 120.f));
		CHECK(b->getState() == gui::Button::Hovered && buttonBitsMatch(*b), "move in again: hovered");
		f.system.handle_event(mouseButton(true));
		CHECK(buttonBitsMatch(*b) && b->hasState(State::Pressed), "press: pressed");
		f.system.handle_event(mouseButton(false));
		CHECK(b->getState() == gui::Button::Hovered && buttonBitsMatch(*b) && !b->hasState(State::Pressed), "release inside: hovered");

		// the keyboard pushes the focused button too
		b->setInputFocus(true);
		f.system.handle_event(key(gui::EventArgs::K_SPACE, true));
		CHECK(b->getState() == gui::Button::Pushed && buttonBitsMatch(*b), "space down: pressed");
		f.system.handle_event(key(gui::EventArgs::K_SPACE, false));
		CHECK(b->getState() == gui::Button::Normal && buttonBitsMatch(*b), "space up: no state");

		// a disabled button takes no hover: the system does not tell it the cursor came
		gui::Button* off = f.make<gui::Button>("Button", "off", gui::Rect(100.f, 300.f, 200.f, 340.f));
		if (!off) return;
		off->setEnabled(false);
		f.system.handle_event(mouseMove(150.f, 320.f));
		CHECK(off->getState() == gui::Button::Normal && !off->hasState(State::Hovered) && off->hasState(State::Disabled),
			"a disabled button under the cursor is not hovered");
	}

	bool checkboxBitsMatch(gui::Checkbox& c)
	{
		const int look = lookOf(c);
		return c.hasState(State::Checked) == c.isChecked()
			&& c.hasState(State::Checked) == ((look & 1) != 0)
			&& c.hasState(State::Hovered) == ((look & 2) != 0)
			&& c.hasState(State::Pressed) == ((look & 4) != 0);
	}

	void test_checkbox()
	{
		Fixture f;
		gui::Checkbox* c = f.make<gui::Checkbox>("Checkbox", "c", gui::Rect(100.f, 200.f, 200.f, 230.f));
		if (!c) return;
		f.frame();
		CHECK(c->getStateMask() == 0 && checkboxBitsMatch(*c), "a new check box has no state");

		f.system.handle_event(mouseMove(150.f, 215.f));
		CHECK(checkboxBitsMatch(*c) && c->hasState(State::Hovered), "move in: hovered");
		f.system.handle_event(mouseButton(true));
		CHECK(checkboxBitsMatch(*c) && c->hasState(State::Pressed), "press: pressed");
		f.system.handle_event(mouseMove(400.f, 400.f));
		CHECK(checkboxBitsMatch(*c) && !c->hasState(State::Pressed), "move out with the button held: not pressed");
		f.system.handle_event(mouseMove(150.f, 215.f));
		CHECK(checkboxBitsMatch(*c) && c->hasState(State::Pressed), "and back in: pressed again");
		f.system.handle_event(mouseMove(400.f, 400.f));
		f.system.handle_event(mouseButton(false));
		CHECK(checkboxBitsMatch(*c) && !c->isChecked(), "release outside: not checked");
		f.system.handle_event(mouseMove(150.f, 215.f));
		CHECK(checkboxBitsMatch(*c), "move in");
		f.system.handle_event(mouseButton(true));
		CHECK(checkboxBitsMatch(*c), "press");
		f.system.handle_event(mouseButton(false));
		CHECK(checkboxBitsMatch(*c) && c->isChecked() && c->hasState(State::Checked), "release inside: checked");
		f.system.handle_event(mouseMove(400.f, 400.f));
		CHECK(checkboxBitsMatch(*c) && !c->hasState(State::Hovered) && c->hasState(State::Checked), "the cursor away: checked only");

		c->setChecked(false);
		CHECK(checkboxBitsMatch(*c) && !c->hasState(State::Checked), "setChecked(false) clears Checked");
		c->setChecked(true);
		CHECK(checkboxBitsMatch(*c) && c->hasState(State::Checked), "setChecked(true) sets it");

		c->setInputFocus(true);
		f.system.handle_event(key(gui::EventArgs::K_SPACE, true));
		f.system.handle_event(key(gui::EventArgs::K_SPACE, false));
		CHECK(checkboxBitsMatch(*c) && !c->isChecked(), "space toggles it and the bit");

		gui::Checkbox* ticked = dynamic_cast<gui::Checkbox*>(f.system.loadXml(f.system.getRootWindow(), "probe/ticked.xml"));
		if (CHECK(ticked != nullptr && ticked->isChecked(), "a layout loads a checked box"))
			CHECK(ticked->getStateMask() == State::Checked, "which has the Checked bit from the start");
	}

	void test_window_bits()
	{
		Fixture f;
		gui::Panel* p = f.make<gui::Panel>("Panel", "p", gui::Rect(300.f, 100.f, 400.f, 200.f));
		gui::Editbox* e1 = f.make<gui::Editbox>("Editbox", "e1", gui::Rect(500.f, 100.f, 600.f, 130.f));
		gui::Editbox* e2 = f.make<gui::Editbox>("Editbox", "e2", gui::Rect(500.f, 200.f, 600.f, 230.f));
		if (!p || !e1 || !e2) return;
		f.frame();

		CHECK(p->getStateMask() == 0, "a new window has no state");
		p->setEnabled(false);
		CHECK(p->getStateMask() == State::Disabled, "setEnabled(false) sets Disabled");
		p->setEnabled(true);
		CHECK(p->getStateMask() == 0, "setEnabled(true) clears it");
		gui::WindowBase* off = f.system.loadXml(f.system.getRootWindow(), "probe/disabled.xml");
		if (CHECK(off != nullptr && !off->getEnabled(), "a layout loads a disabled window"))
			CHECK(off->getStateMask() == State::Disabled, "which has the Disabled bit from the start");

		e1->setInputFocus(true);
		CHECK(e1->hasState(State::Focused) && !e2->hasState(State::Focused), "the focused window has Focused");
		e2->setInputFocus(true);
		CHECK(!e1->hasState(State::Focused) && e2->hasState(State::Focused), "which moves with the focus");
		f.system.queryInputFocus(nullptr);
		CHECK(!e1->hasState(State::Focused) && !e2->hasState(State::Focused), "and goes when no window has it");

		f.system.handle_event(mouseMove(350.f, 150.f));
		CHECK(p->getStateMask() == State::Hovered, "a plain window under the cursor has Hovered");
		f.system.handle_event(mouseMove(550.f, 115.f));
		CHECK(p->getStateMask() == 0, "and loses it when the cursor leaves");
		CHECK(e1->hasState(State::Hovered) && !e2->hasState(State::Hovered), "the window the cursor went to has it");
		f.system.handle_event(mouseMove(350.f, 400.f));
		CHECK(!e1->hasState(State::Hovered), "over no window, none has it");

		p->setStateBits(State::User1, true);
		CHECK(p->getStateMask() == State::User1, "setStateBits sets only the bit it is given");
		p->setStateBits(State::User3 | State::User4, true);
		CHECK(p->hasState(State::User3 | State::User4) && p->hasState(State::User1) && !p->hasState(State::User1 | State::User2),
			"hasState wants every bit it is asked for");
		p->setStateBits(State::User1 | State::User3, false);
		CHECK(p->getStateMask() == State::User4, "setStateBits clears the bits it is given");
		p->setStateBits(State::User4, false);
	}

	// enabling changes what the cursor is on: a window disabled under it
	// leaves hover, and one enabled again under it is hovered once more;
	// Disabled is set on every window that takes no input, the ones inside a
	// disabled window too
	void test_enable()
	{
		Fixture f;
		gui::Button* b = f.make<gui::Button>("Button", "b", gui::Rect(100.f, 100.f, 200.f, 140.f));
		gui::Panel* p = f.make<gui::Panel>("Panel", "p", gui::Rect(300.f, 100.f, 500.f, 300.f));
		if (!b || !p) return;
		f.frame();

		f.system.handle_event(mouseMove(150.f, 120.f));
		CHECK(b->getState() == gui::Button::Hovered && b->hasState(State::Hovered), "move in: hovered");
		b->setEnabled(false);
		CHECK(b->getState() == gui::Button::Normal && !b->hasState(State::Hovered) && b->hasState(State::Disabled),
			"disabled under the cursor: hovered no more");
		b->setEnabled(true);
		CHECK(b->getState() == gui::Button::Hovered && b->hasState(State::Hovered) && !b->hasState(State::Disabled),
			"enabled again under the cursor: hovered");

		f.system.handle_event(mouseMove(350.f, 150.f));
		CHECK(p->hasState(State::Hovered) && !b->hasState(State::Hovered), "a plain window under the cursor is hovered");
		p->setEnabled(false);
		CHECK(!p->hasState(State::Hovered) && p->hasState(State::Disabled), "disabled, it is hovered no more");
		p->setEnabled(true);
		CHECK(p->hasState(State::Hovered), "enabled, it is hovered again");

		gui::Button* inner = dynamic_cast<gui::Button*>(f.system.createWindow(p, "inner", "Button"));
		if (!CHECK(inner != nullptr, "makes a button inside the panel"))
			return;
		inner->setArea(gui::Rect(10.f, 10.f, 100.f, 50.f));
		f.frame();
		f.system.handle_event(mouseMove(350.f, 130.f));
		CHECK(inner->getState() == gui::Button::Hovered, "the button inside is hovered");
		p->setEnabled(false);
		CHECK(inner->hasState(State::Disabled) && !inner->isEnabled(), "a button inside a disabled panel is Disabled");
		CHECK(inner->getState() == gui::Button::Normal && !inner->hasState(State::Hovered), "and hovered no more");
		gui::WindowBase* later = f.system.createWindow(p, "later", "Panel");
		CHECK(later && later->hasState(State::Disabled), "a window put in a disabled panel is Disabled");
		p->setEnabled(true);
		CHECK(!inner->hasState(State::Disabled) && later && !later->hasState(State::Disabled), "enabling the panel clears the bit inside");
		CHECK(inner->getState() == gui::Button::Hovered && inner->hasState(State::Hovered), "and the button under the cursor is hovered again");

		inner->setEnabled(false);
		p->setEnabled(false);
		p->setEnabled(true);
		CHECK(inner->hasState(State::Disabled), "a window disabled itself stays Disabled when its parent comes back");
		inner->setEnabled(true);
		CHECK(!inner->hasState(State::Disabled), "until it is enabled itself");

		// a window taken out of a disabled panel takes input again
		p->setEnabled(false);
		if (later)
		{
			f.system.getRootWindow().add(later->ptr());
			CHECK(!later->hasState(State::Disabled), "moved out of a disabled panel: not Disabled");
		}
		p->setEnabled(true);
	}

	// a panel that counts what the system tells it about the cursor
	class CountingPanel : public gui::Panel
	{
	public:
		explicit CountingPanel(gui::System& sys, const std::string& name) : gui::Panel(sys, name) {}
		int enters = 0, leaves = 0;
		std::function<void()> lostFocus, left;
		bool* destroyed = nullptr;
		~CountingPanel() override { if (destroyed) *destroyed = true; }
		bool onMouseEnter() override { ++enters; return gui::Panel::onMouseEnter(); }
		bool onMouseLeave() override
		{
			++leaves;
			if (left) left();
			return gui::Panel::onMouseLeave();
		}
		bool onFocusLost(gui::WindowBase* next) override
		{
			if (lostFocus) lostFocus();
			return gui::Panel::onFocusLost(next);
		}
	};

	std::shared_ptr<CountingPanel> addCounting(gui::System& sys, gui::WindowBase& parent, const char* name, const gui::Rect& area)
	{
		std::shared_ptr<CountingPanel> w = std::make_shared<CountingPanel>(sys, name);
		parent.addChildWindow(w.get());
		w->setArea(area);
		return w;
	}

	// enter and leave come in pairs, whatever enabling and moving windows do
	void test_hover_events()
	{
		Fixture f;
		gui::WindowBase& root = f.system.getRootWindow();
		std::shared_ptr<CountingPanel> c = addCounting(f.system, root, "c", gui::Rect(100.f, 100.f, 200.f, 200.f));
		f.frame();

		f.system.handle_event(mouseMove(150.f, 150.f));
		CHECK(c->enters == 1 && c->leaves == 0, "move in: one enter");
		c->setEnabled(false);
		CHECK(c->enters == 1 && c->leaves == 1, "disabled under the cursor: one leave");
		f.system.handle_event(mouseMove(400.f, 400.f));
		CHECK(c->leaves == 1, "moving off a disabled window sends no second leave");
		f.system.handle_event(mouseMove(150.f, 150.f));
		CHECK(c->enters == 1, "moving onto a disabled window sends no enter");
		c->setEnabled(true);
		CHECK(c->enters == 2 && c->leaves == 1, "enabled under the cursor: an enter");
		f.system.handle_event(mouseMove(400.f, 400.f));
		CHECK(c->enters == 2 && c->leaves == 2, "and its leave when the cursor goes");

		// a hovered window put into a disabled panel leaves hover, and taken
		// out again gets it back
		gui::Panel* off = f.make<gui::Panel>("Panel", "off", gui::Rect(500.f, 100.f, 700.f, 300.f));
		if (!off) return;
		off->setEnabled(false);
		f.system.handle_event(mouseMove(150.f, 150.f));
		CHECK(c->enters == 3 && c->hasState(State::Hovered), "hovered again");
		off->addChildWindow(c.get());
		CHECK(c->leaves == 3 && !c->hasState(State::Hovered) && c->hasState(State::Disabled), "moved into a disabled panel: it leaves hover");
		root.addChildWindow(c.get());
		CHECK(c->enters == 4 && c->hasState(State::Hovered) && !c->hasState(State::Disabled), "moved out again: hovered");
		CHECK(c->enters == c->leaves + 1, "enters and leaves pair up");
	}

	// a focus handler that destroys the window under the cursor while its
	// panel is disabled: the hover update reads no window that is gone
	void test_disable_destroys_hovered()
	{
		Fixture f;
		gui::WindowBase& root = f.system.getRootWindow();
		gui::Panel* p = f.make<gui::Panel>("Panel", "p", gui::Rect(100.f, 100.f, 400.f, 400.f));
		if (!p) return;
		std::shared_ptr<CountingPanel> focused = addCounting(f.system, *p, "focused", gui::Rect(0.f, 0.f, 50.f, 50.f));
		std::shared_ptr<CountingPanel> under = addCounting(f.system, *p, "under", gui::Rect(100.f, 100.f, 200.f, 200.f));
		f.frame();
		f.system.handle_event(mouseMove(250.f, 250.f));
		if (!CHECK(f.system.getMouseWindow() == under.get(), "the cursor is on the inner window"))
			return;
		focused->setInputFocus(true);
		CHECK(f.system.getWindowWithFocus() == focused.get(), "the other inner window has the focus");
		gui::WindowBase* parent = p;
		bool gone = false;
		under->destroyed = &gone;
		focused->lostFocus = [parent, &under]() {
			parent->remove(under->ptr());
			under.reset();
		};
		p->setEnabled(false);
		CHECK(gone && f.system.getMouseWindow() == nullptr, "the handler destroyed it, and the system knows");
		(void)root;
	}

	// the leave handler of the window the cursor goes from destroys the one
	// it goes onto: the system does not take that one as hovered
	void test_leave_destroys_next()
	{
		Fixture f;
		gui::WindowBase& root = f.system.getRootWindow();
		std::shared_ptr<CountingPanel> from = addCounting(f.system, root, "from", gui::Rect(100.f, 100.f, 200.f, 200.f));
		std::shared_ptr<CountingPanel> onto = addCounting(f.system, root, "onto", gui::Rect(300.f, 100.f, 400.f, 200.f));
		f.frame();
		f.system.handle_event(mouseMove(150.f, 150.f));
		if (!CHECK(f.system.getMouseWindow() == from.get(), "the cursor is on the first window"))
			return;
		bool gone = false;
		onto->destroyed = &gone;
		const gui::WindowBase* ontoAddress = onto.get();
		from->left = [&root, &onto]() {
			root.remove(onto->ptr());
			onto.reset();
		};
		f.system.handle_event(mouseMove(350.f, 150.f));
		CHECK(gone && f.system.getMouseWindow() != ontoAddress, "the handler destroyed it, and the system holds no pointer to it");
		CHECK(from->leaves == 1 && from->enters == 1, "the first window had one enter and one leave");
		from->left = nullptr;
	}

	void test_open()
	{
		Fixture f;
		gui::Menu* menu = f.system.getMenu();
		if (CHECK(menu != nullptr, "the system has a menu"))
		{
			CHECK(!menu->hasState(State::Open), "a hidden menu is not open");
			gui::point at(0.f, 0.f);
			menu->show(at);
			CHECK(menu->getVisible() && menu->hasState(State::Open), "a shown menu is Open");
			menu->reset();
			CHECK(!menu->getVisible() && !menu->hasState(State::Open), "and not once it is put away");
		}

		gui::Combobox* combo = dynamic_cast<gui::Combobox*>(f.system.loadXml(f.system.getRootWindow(), "base/combobox.xml"));
		if (!CHECK(combo != nullptr, "loads a combo box"))
			return;
		combo->setArea(gui::Rect(600.f, 300.f, 700.f, 318.f));
		f.frame();
		gui::WindowBase* list = combo->findChildWindow("_List");
		if (!CHECK(list != nullptr && !list->getVisible() && !combo->hasState(State::Open), "its list starts hidden and it is not open"))
			return;
		f.system.handle_event(mouseMove(691.f, 309.f));
		f.system.handle_event(mouseButton(true));
		f.system.handle_event(mouseButton(false));
		CHECK(list->getVisible() && combo->hasState(State::Open), "the drop-down button opens it");
		f.system.handle_event(mouseMove(620.f, 309.f));
		f.system.handle_event(mouseButton(true));
		f.system.handle_event(mouseButton(false));
		CHECK(!list->getVisible() && !combo->hasState(State::Open), "a click on the box closes it");
	}

	void test_unchanged_frame()
	{
		Fixture f;
		gui::Panel* p = f.make<gui::Panel>("Panel", "p", gui::Rect(300.f, 100.f, 400.f, 200.f));
		if (!p) return;
		f.frame();
		f.frame();
		if (!CHECK(!f.frame(), "a frame with nothing new changes nothing"))
			return;
		p->setStateBits(State::User2, true);
		CHECK(!f.frame(), "a state bit alone changes no frame");
		CHECK(p->hasState(State::User2), "and stays set");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: states_test <bin/data directory>\n");
		return 2;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_names();
	test_button();
	test_checkbox();
	test_window_bits();
	test_enable();
	test_hover_events();
	test_disable_destroys_hovered();
	test_leave_destroys_next();
	test_open();
	test_unchanged_frame();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
