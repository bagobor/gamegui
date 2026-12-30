// A window may be removed from the tree at any time, also by one of its own
// handlers while the system is still in the call that reached it. Each case
// here removes a window (the one handling the event, or one around it) from
// inside a handler and then goes on sending input, ticking and drawing: the
// system must not read the window again, and the window gets no more of the
// event. The sanitizer build is what makes a read of a destroyed window fail.
// Arguments: the bin/data directory, then optionally the name of one case.

#include "guilib.h"
#include "src/button.h"
#include "src/dragcontainer.h"
#include "src/eventtypes.h"
#include "src/windowhandle.h"
#include "test_support.h"

#include <cstdio>
#include <cstring>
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
			system.setShortcutKeys(gui::CONTROL, gui::CONTROL);
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		gui::WindowBase& root() { return system.getRootWindow(); }

		void mouseMove(float x, float y)
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_move;
			e.mouse.x = (int)x;
			e.mouse.y = (int)y;
			system.handle_event(e);
		}
		void mouseButton(bool down)
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_button | (down ? gui::event_key_down : gui::event_key_up);
			e.mouse.button = gui::button_left;
			system.handle_event(e);
		}
		void mouseDouble()
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_dbclick;
			e.mouse.button = gui::button_left;
			system.handle_event(e);
		}
		void mouseWheel(int delta)
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_wheel;
			e.mouse.delta = delta;
			system.handle_event(e);
		}
		void key(K::Keys k, bool down)
		{
			gui::event e = { 0 };
			e.type = gui::event_keyboard | (down ? gui::event_key_down : gui::event_key_up);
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
		void navigate(gui::nav_code code)
		{
			gui::event e = { 0 };
			e.type = gui::event_navigate | gui::event_key_down;
			e.navigate.code = code;
			system.handle_event(e);
		}

		/// What a host does after any input: more input, a frame.
		void carryOn()
		{
			mouseMove(300.f, 250.f);
			mouseButton(true);
			mouseButton(false);
			mouseWheel(1);
			key(K::K_A, true);
			key(K::K_A, false);
			character('a');
			system.tick(0.016f);
			system.draw();
			system.render();
			mouseMove(20.f, 20.f);
			system.tick(0.016f);
			system.draw();
		}
	};

	/// A window that removes a window from the tree inside one handler:
	/// itself, or `victim` when that is set.
	struct Doomed : gui::WindowBase
	{
		enum When
		{
			Never,
			Move,
			Wheel,
			Press,
			Release,
			Double,
			Key,
			UnusedKey,
			UnusedKeyUsed,
			CtrlTab,
			Char,
			Enter,
			Leave,
			FocusGained,
			FocusLost,
			CaptureGained,
			CaptureLost,
			Tick,
			Navigate,
			Accept,
			TouchScroll,
			/// The window is moved or sized: a script does it with
			/// `this.area = this.area`, which is how a drag handler strikes.
			Moved
		};

		Doomed(gui::System& sys, const std::string& name)
			: WindowBase(sys, name)
		{
			++alive;
		}
		~Doomed() override { --alive; }

		When when = Never;
		gui::WindowBase* victim = nullptr;
		/// Where the victim is put instead of being left out of the tree.
		gui::WindowBase* moveTo = nullptr;
		/// Resets the system after the removal, and notes in `aliveAfterReset`
		/// how many of these windows the reset left.
		bool resets = false;
		bool touchScrolls = false;
		/// Asks the system to end the drag when the button comes up on it.
		bool stopsDrag = false;
		/// Counts in `heard` the events that reach this window.
		bool listens = false;
		static int alive;
		static int strikes;
		static int heard;
		static int aliveAfterReset;

		/// Removes the victim. When that destroys this window, nothing of it
		/// may be read after the call: the handlers below return a constant.
		void strike()
		{
			++strikes;
			gui::WindowBase* v = victim ? victim : this;
			gui::WindowBase* parent = v->getParentConst();
			if (!parent)
				return;
			gui::window_ptr keep = v->ptr();
			parent->remove(keep);
			if (moveTo)
				moveTo->add(keep);
			keep.reset();
			if (resets)
			{
				m_system.reset(false, false);
				aliveAfterReset = alive;
			}
		}
		void hear()
		{
			if (listens)
				++heard;
		}

		bool onMouseMove() override
		{
			hear();
			if (when == Move)
			{
				strike();
				return false;
			}
			return WindowBase::onMouseMove();
		}
		bool onMouseWheel(int d) override
		{
			if (when == Wheel)
			{
				strike();
				return false;
			}
			return WindowBase::onMouseWheel(d);
		}
		bool onMouseButton(K::MouseButtons b, K::ButtonState s) override
		{
			hear();
			gui::System& sys = m_system;
			const bool stops = stopsDrag && s == K::Up;
			if ((when == Press && s == K::Down) || (when == Release && s == K::Up))
			{
				strike();
				if (stops)
					sys.stopDrag();
				return false;
			}
			if (stops)
			{
				sys.stopDrag();
				return true;
			}
			return WindowBase::onMouseButton(b, s);
		}
		bool onMoved() override
		{
			if (when == Moved)
			{
				strike();
				return false;
			}
			return WindowBase::onMoved();
		}
		bool onMouseDouble(K::MouseButtons b) override
		{
			if (when == Double)
			{
				strike();
				return false;
			}
			return WindowBase::onMouseDouble(b);
		}
		bool onKeyboardButton(K::Keys k, K::ButtonState s) override
		{
			if (when == Key)
			{
				strike();
				return false;
			}
			return WindowBase::onKeyboardButton(k, s);
		}
		bool onUnusedKey(K::Keys, K::ButtonState) override
		{
			if (when == UnusedKey)
			{
				strike();
				return false;
			}
			if (when == UnusedKeyUsed)
			{
				strike();
				return true;
			}
			return false;
		}
		bool onCtrlTab(bool, K::ButtonState) override
		{
			if (when == CtrlTab)
			{
				strike();
			}
			return false;
		}
		bool onChar(const wchar_t* t) override
		{
			if (when == Char)
			{
				strike();
				return false;
			}
			return WindowBase::onChar(t);
		}
		bool onMouseEnter() override
		{
			if (when == Enter)
			{
				strike();
				return false;
			}
			return WindowBase::onMouseEnter();
		}
		bool onMouseLeave() override
		{
			if (when == Leave)
			{
				strike();
				return false;
			}
			return WindowBase::onMouseLeave();
		}
		bool onFocusGained() override
		{
			if (when == FocusGained)
			{
				strike();
				return false;
			}
			return WindowBase::onFocusGained();
		}
		bool onFocusLost(gui::WindowBase* n) override
		{
			if (when == FocusLost)
			{
				strike();
				return false;
			}
			return WindowBase::onFocusLost(n);
		}
		bool onCaptureGained() override
		{
			if (when == CaptureGained)
			{
				strike();
				return false;
			}
			return WindowBase::onCaptureGained();
		}
		bool onCaptureLost() override
		{
			if (when == CaptureLost)
			{
				strike();
				return false;
			}
			return WindowBase::onCaptureLost();
		}
		bool onTick(float d) override
		{
			hear();
			if (when == Tick)
			{
				strike();
				return false;
			}
			return WindowBase::onTick(d);
		}
		bool onNavigate(K::Keys) override
		{
			if (when == Navigate)
			{
				strike();
			}
			return false;
		}
		bool onAccept(K::ButtonState) override
		{
			if (when == Accept)
			{
				strike();
			}
			return false;
		}
		bool scrollsByTouch() const override { return touchScrolls; }
		bool onTouchScroll(float, float) override
		{
			if (when == TouchScroll)
			{
				strike();
				return false;
			}
			return touchScrolls;
		}
	};
	int Doomed::alive = 0;
	int Doomed::strikes = 0;
	int Doomed::heard = 0;
	int Doomed::aliveAfterReset = -1;

	std::shared_ptr<Doomed> doomed(Fixture& fx, gui::WindowBase& parent, const char* name, Doomed::When when,
		float x = 10.f, float y = 10.f, float w = 100.f, float h = 40.f)
	{
		auto wnd = std::make_shared<Doomed>(fx.system, name);
		wnd->setArea(gui::Rect(gui::point(x, y), gui::Size(w, h)));
		wnd->setVisible(true);
		wnd->when = when;
		parent.add(wnd);
		return wnd;
	}

	/// A plain window that holds the others, 200 by 150 at the top left.
	gui::WindowBase* stage(Fixture& fx, const char* name = "Stage")
	{
		auto wnd = std::make_shared<gui::WindowBase>(fx.system, name);
		wnd->setArea(gui::Rect(gui::point(0.f, 0.f), gui::Size(200.f, 150.f)));
		wnd->setVisible(true);
		fx.root().add(wnd);
		return wnd.get();
	}

	/// The case ran its handler, the windows it removed are destroyed, and
	/// the system names none of them.
	void settled(Fixture& fx, const char* what, int strikes = 1)
	{
		char text[160];
		snprintf(text, sizeof(text), "%s: the handler ran", what);
		CHECK(Doomed::strikes >= strikes, text);
		snprintf(text, sizeof(text), "%s: the window is destroyed", what);
		CHECK(Doomed::alive == 0, text);
		snprintf(text, sizeof(text), "%s: the system names no window that is gone", what);
		CHECK(!fx.system.getWindowWithFocus() && !fx.system.getCaptureWindow() && (!fx.system.getMouseWindow() || fx.system.getMouseWindow()->getParentConst()), text);
		fx.carryOn();
	}

	// ---- the pointer ----

	void move_removes_itself()
	{
		Fixture fx;
		doomed(fx, *stage(fx), "D", Doomed::Move).reset();
		fx.mouseMove(20.f, 20.f);
		settled(fx, "move");
	}

	void move_removes_its_parent()
	{
		Fixture fx;
		// the parent would be offered the move next
		auto outer = doomed(fx, fx.root(), "Outer", Doomed::Never, 0.f, 0.f, 200.f, 150.f);
		outer->listens = true;
		auto d = doomed(fx, *outer, "D", Doomed::Move);
		d->victim = outer.get();
		outer.reset();
		d.reset();
		fx.mouseMove(20.f, 20.f);
		CHECK(Doomed::heard == 0, "move, parent: a window that was removed is offered no more of the event");
		settled(fx, "move, parent");
		CHECK(!fx.system.find("Outer"), "move, parent: the parent is gone");
	}

	void move_removes_itself_and_is_kept()
	{
		Fixture fx;
		// the host holds the window: removed, it lives on outside the tree
		auto d = doomed(fx, *stage(fx), "D", Doomed::Move);
		fx.mouseMove(20.f, 20.f);
		CHECK(Doomed::strikes == 1 && Doomed::alive == 1 && !d->getParentConst(), "move, kept: the window is out of the tree and alive");
		d->when = Doomed::Never;
		fx.carryOn();
		CHECK(Doomed::alive == 1, "move, kept: it stays the host's");
		d.reset();
		CHECK(Doomed::alive == 0, "move, kept: and goes with the host's pointer");
	}

	void move_puts_itself_elsewhere()
	{
		Fixture fx;
		// taken out and put back in one handler: the window is not leaving
		gui::WindowBase* other = stage(fx, "Other");
		auto d = doomed(fx, *stage(fx), "D", Doomed::Move);
		d->setTabStop(true);
		d->moveTo = other;
		gui::WindowBase* raw = d.get();
		fx.system.queryInputFocus(raw);
		d.reset();
		fx.mouseMove(20.f, 20.f);
		CHECK(Doomed::strikes == 1 && Doomed::alive == 1, "move, elsewhere: the window lives on");
		CHECK(fx.system.find("Other.D") == raw, "move, elsewhere: in its new place");
		CHECK(fx.system.getWindowWithFocus() == raw, "move, elsewhere: with the focus it had");
		static_cast<Doomed*>(raw)->when = Doomed::Never;
		fx.carryOn();
		other->remove(raw->ptr());
	}

	void move_while_captured()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::Move);
		fx.system.queryCaptureInput(d.get());
		d.reset();
		fx.mouseMove(300.f, 250.f); // away from the window: the capture gets it
		settled(fx, "move, captured");
	}

	void wheel_removes_itself()
	{
		Fixture fx;
		doomed(fx, *stage(fx), "D", Doomed::Wheel).reset();
		fx.mouseMove(20.f, 20.f);
		fx.mouseWheel(1);
		settled(fx, "wheel");
	}

	void press_removes_itself()
	{
		Fixture fx;
		doomed(fx, *stage(fx), "D", Doomed::Press).reset();
		fx.mouseMove(20.f, 20.f);
		fx.mouseButton(true);
		fx.mouseButton(false);
		settled(fx, "press");
	}

	void press_removes_its_parent()
	{
		Fixture fx;
		gui::WindowBase* s = stage(fx);
		auto d = doomed(fx, *s, "D", Doomed::Press);
		d->victim = s;
		d.reset();
		fx.mouseMove(20.f, 20.f);
		fx.mouseButton(true);
		fx.mouseButton(false);
		settled(fx, "press, parent");
	}

	void release_removes_itself()
	{
		Fixture fx;
		doomed(fx, *stage(fx), "D", Doomed::Release).reset();
		fx.mouseMove(20.f, 20.f);
		fx.mouseButton(true);
		fx.mouseButton(false);
		settled(fx, "release");
	}

	void press_on_a_draggable_removes_it()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::Press);
		d->setDraggable(true);
		d.reset();
		fx.mouseMove(20.f, 20.f);
		fx.mouseButton(true);
		// the drag would start here, on a window that is gone
		fx.mouseMove(60.f, 60.f);
		fx.mouseMove(120.f, 120.f);
		fx.mouseButton(false);
		settled(fx, "press, draggable");
	}

	void double_click_removes_itself()
	{
		Fixture fx;
		doomed(fx, *stage(fx), "D", Doomed::Double).reset();
		fx.mouseMove(20.f, 20.f);
		fx.mouseDouble();
		settled(fx, "double click");
	}

	void enter_removes_itself()
	{
		Fixture fx;
		doomed(fx, *stage(fx), "D", Doomed::Enter).reset();
		fx.mouseMove(20.f, 20.f);
		settled(fx, "enter");
	}

	void leave_removes_itself()
	{
		Fixture fx;
		doomed(fx, *stage(fx), "D", Doomed::Leave).reset();
		fx.mouseMove(20.f, 20.f);
		fx.mouseMove(300.f, 250.f);
		settled(fx, "leave");
	}

	// ---- focus and capture ----

	void focus_gained_by_a_press_removes_the_pressed()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::FocusGained);
		d->setTabStop(true);
		d.reset();
		fx.mouseMove(20.f, 20.f);
		fx.mouseButton(true); // gives it the focus, then goes on to press it
		fx.mouseButton(false);
		settled(fx, "focus gained");
	}

	void focus_lost_removes_the_window_pressed()
	{
		Fixture fx;
		gui::WindowBase* s = stage(fx);
		auto old = doomed(fx, *s, "Old", Doomed::FocusLost, 10.f, 80.f);
		auto pressed = doomed(fx, *s, "Pressed", Doomed::Never);
		old->setTabStop(true);
		pressed->setTabStop(true);
		old->victim = pressed.get();
		fx.system.queryInputFocus(old.get());
		pressed.reset();
		fx.mouseMove(20.f, 20.f);
		Doomed::heard = 0;
		static_cast<Doomed*>(fx.system.find("Stage.Pressed"))->listens = true;
		fx.mouseButton(true); // Old loses the focus and removes the window under the press
		CHECK(Doomed::heard == 0, "focus lost: the press does not reach a window removed on its way");
		CHECK(!fx.system.getWindowWithFocus(), "focus lost: nor does the focus");
		fx.mouseButton(false);
		CHECK(Doomed::strikes == 1 && Doomed::alive == 1, "focus lost: the pressed window is destroyed");
		CHECK(!fx.system.find("Stage.Pressed"), "focus lost: it left the tree");
		fx.carryOn();
		s->remove(old);
		old.reset();
	}

	void focus_lost_removes_itself()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::FocusLost);
		d->setTabStop(true);
		fx.system.queryInputFocus(d.get());
		d.reset();
		fx.system.queryInputFocus(nullptr);
		settled(fx, "focus lost, itself");
	}

	void capture_lost_removes_itself()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::CaptureLost);
		fx.system.queryCaptureInput(d.get());
		d.reset();
		fx.system.queryCaptureInput(nullptr);
		settled(fx, "capture lost");
	}

	void capture_gained_removes_itself()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::CaptureGained);
		gui::WindowBase* raw = d.get();
		d.reset();
		fx.system.queryCaptureInput(raw);
		settled(fx, "capture gained");
	}

	// ---- keys ----

	void key_removes_the_focus()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::Key);
		d->setTabStop(true);
		fx.system.queryInputFocus(d.get());
		d.reset();
		fx.key(K::K_B, true);
		fx.key(K::K_B, false);
		settled(fx, "key");
	}

	void char_removes_the_focus()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::Char);
		d->setTabStop(true);
		fx.system.queryInputFocus(d.get());
		d.reset();
		fx.character('x');
		settled(fx, "char");
	}

	/// The focus inside `outer`, which is asked about keys the focus has no use for.
	gui::WindowBase* focusInside(Fixture& fx, gui::WindowBase& outer)
	{
		auto inner = std::make_shared<gui::WindowBase>(fx.system, "Inner");
		inner->setArea(gui::Rect(gui::point(5.f, 5.f), gui::Size(50.f, 20.f)));
		inner->setVisible(true);
		inner->setTabStop(true);
		outer.add(inner);
		fx.system.queryInputFocus(inner.get());
		return inner.get();
	}

	void unused_key_removes_the_window_asked()
	{
		Fixture fx;
		auto outer = doomed(fx, *stage(fx), "Outer", Doomed::UnusedKey);
		focusInside(fx, *outer);
		outer.reset();
		fx.key(K::K_B, true);
		settled(fx, "unused key");
	}

	void ctrl_tab_removes_the_window_asked()
	{
		Fixture fx;
		auto outer = doomed(fx, *stage(fx), "Outer", Doomed::CtrlTab);
		focusInside(fx, *outer);
		outer.reset();
		fx.key(K::K_CONTROL, true);
		fx.key(K::K_TAB, true);
		fx.key(K::K_TAB, false);
		fx.key(K::K_CONTROL, false);
		settled(fx, "ctrl+tab");
	}

	void navigation_removes_the_focus()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::Navigate);
		d->setTabStop(true);
		fx.system.queryInputFocus(d.get());
		d.reset();
		fx.navigate(gui::nav_right);
		settled(fx, "navigate");
	}

	void navigation_scroll_removes_the_window_asked()
	{
		Fixture fx;
		// it uses the step (as a scroll pane does) and is gone when the
		// release of the same step would reach it
		auto outer = doomed(fx, *stage(fx), "Outer", Doomed::UnusedKeyUsed);
		focusInside(fx, *outer);
		outer.reset();
		fx.navigate(gui::nav_down);
		settled(fx, "navigate, scroll");
	}

	void accept_removes_the_focus()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::Accept);
		d->setTabStop(true);
		fx.system.queryInputFocus(d.get());
		d.reset();
		fx.system.handleAction(gui::nav_accept, true);
		fx.system.handleAction(gui::nav_accept, false);
		settled(fx, "accept");
	}

	// ---- ticks ----

	void tick_removes_itself()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::Tick);
		auto other = doomed(fx, *stage(fx, "Stage2"), "Other", Doomed::Never);
		fx.system.subscribeTick(d.get());
		fx.system.subscribeTick(other.get());
		d.reset();
		fx.system.tick(0.016f);
		fx.system.tick(0.016f);
		CHECK(Doomed::strikes == 1 && Doomed::alive == 1, "tick: the window is destroyed, the other one stays");
		fx.carryOn();
		other->getParentConst()->remove(other);
		other.reset();
	}

	void tick_removes_the_next_ticked()
	{
		Fixture fx;
		gui::WindowBase* s = stage(fx);
		auto first = doomed(fx, *s, "First", Doomed::Tick);
		auto second = doomed(fx, *s, "Second", Doomed::Never, 10.f, 80.f);
		first->victim = second.get();
		second->listens = true;
		fx.system.subscribeTick(first.get());
		fx.system.subscribeTick(second.get());
		second.reset();
		fx.system.tick(0.016f);
		CHECK(Doomed::heard == 0, "tick, next: a window removed in the tick is not ticked");
		CHECK(Doomed::strikes == 1 && Doomed::alive == 1, "tick, next: the next ticked window is destroyed");
		first->when = Doomed::Never;
		fx.carryOn();
		s->remove(first);
		first.reset();
	}

	// ---- a finger ----

	void touch_scroller_removed_as_the_scroll_starts()
	{
		Fixture fx;
		// The finger goes down on a child of a window that scrolls by touch.
		// When the finger starts to scroll, the press is taken back and the
		// pointer leaves the child, whose leave handler removes the scroller.
		gui::WindowBase* s = stage(fx);
		auto scroller = doomed(fx, *s, "Scroller", Doomed::Never, 0.f, 0.f, 200.f, 150.f);
		scroller->touchScrolls = true;
		auto child = doomed(fx, *scroller, "Child", Doomed::Leave);
		child->victim = scroller.get();
		scroller.reset();
		child.reset();
		fx.system.handleTouch(1, gui::touch_began, 20.f, 20.f);
		fx.system.handleTouch(1, gui::touch_moved, 20.f, 60.f); // far enough to be a scroll
		fx.system.handleTouch(1, gui::touch_moved, 20.f, 90.f);
		fx.system.tick(0.016f);
		fx.system.handleTouch(1, gui::touch_ended, 20.f, 90.f);
		fx.system.tick(0.016f);
		settled(fx, "touch, scroll starts");
	}

	void touch_scroll_removes_the_scroller()
	{
		Fixture fx;
		auto scroller = doomed(fx, *stage(fx), "Scroller", Doomed::TouchScroll, 0.f, 0.f, 200.f, 150.f);
		scroller->touchScrolls = true;
		scroller.reset();
		fx.system.handleTouch(1, gui::touch_began, 20.f, 20.f);
		fx.system.handleTouch(1, gui::touch_moved, 20.f, 60.f);
		fx.system.handleTouch(1, gui::touch_moved, 20.f, 90.f); // scrolls it: it removes itself
		fx.system.handleTouch(1, gui::touch_moved, 20.f, 120.f);
		fx.system.tick(0.016f);
		fx.system.handleTouch(1, gui::touch_ended, 20.f, 120.f);
		fx.system.tick(0.016f);
		settled(fx, "touch, scrolled");
	}

	// ---- all the input, a drag ----

	void exclusive_window_removes_itself()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::Key);
		fx.system.EnterExclusiveInputMode(d.get());
		CHECK(fx.system.hasExclusiveInput(d.get()), "exclusive: the window has all the input");
		d.reset();
		fx.key(K::K_B, true);
		CHECK(fx.system.hasExclusiveInput(nullptr), "exclusive: no window has it after");
		settled(fx, "exclusive");
	}

	void dragged_window_removes_itself()
	{
		Fixture fx;
		auto d = doomed(fx, *stage(fx), "D", Doomed::Never);
		d->setDraggable(true);
		d->addScriptEventHandler("On_DragStarted", "eventArgs.handled = true");
		d->addScriptEventHandler("On_DragStopped", "eventArgs.handled = true");
		Doomed* raw = d.get();
		d.reset();
		fx.mouseMove(20.f, 20.f);
		fx.mouseButton(true);
		fx.mouseMove(30.f, 30.f); // past the threshold: the drag starts
		CHECK(fx.system.getDragContainer()->getVisible(), "drag: the window is being dragged");
		raw->when = Doomed::Move;
		fx.mouseMove(34.f, 34.f); // still over the window, which removes itself
		CHECK(!fx.system.getDragContainer()->getVisible(), "drag: the drag ends with the window");
		fx.mouseMove(120.f, 120.f);
		fx.mouseButton(false);
		settled(fx, "drag");
	}

	/// A drag under way: `subject` is dragged and the cursor is over
	/// `target`, which takes drops. A handler that runs marks its window
	/// with one of the tags below.
	struct Drag
	{
		std::shared_ptr<Doomed> subject;
		std::shared_ptr<Doomed> target;
	};
	const size_t Stopped = 1;
	const size_t Dropped = 2;
	const char* const StrikeInScript = "this.area = this.area";

	Drag draggable(Fixture& fx)
	{
		gui::WindowBase* s = stage(fx);
		Drag drag;
		drag.subject = doomed(fx, *s, "Subject", Doomed::Never, 10.f, 10.f, 60.f, 40.f);
		drag.target = doomed(fx, *s, "Target", Doomed::Never, 100.f, 10.f, 60.f, 40.f);
		drag.subject->setDraggable(true);
		drag.subject->addScriptEventHandler("On_DragStarted", "eventArgs.handled = true");
		drag.subject->addScriptEventHandler("On_DragStopped", "this.tag = 1 eventArgs.handled = true");
		drag.target->setAcceptDrop(true);
		drag.target->addScriptEventHandler("On_DragDropped", "this.tag = 2");
		return drag;
	}
	Drag dragging(Fixture& fx)
	{
		Drag drag = draggable(fx);
		fx.mouseMove(20.f, 20.f);
		fx.mouseButton(true);
		fx.mouseMove(40.f, 30.f); // past the threshold: the drag starts
		fx.mouseMove(120.f, 30.f); // over the target
		CHECK(fx.system.getDragContainer()->getVisible(), "drag: the subject is being dragged");
		return drag;
	}

	void drag_start_removes_the_window()
	{
		Fixture fx;
		// The handler that is asked whether the drag may start removes its
		// window and says yes. The host starts the drag itself, outside any
		// event: the window still lives until the call returns.
		Drag drag = draggable(fx);
		drag.subject->addScriptEventHandler("On_DragStarted", std::string(StrikeInScript) + " eventArgs.handled = true");
		drag.subject->when = Doomed::Moved;
		gui::WindowBase* subject = drag.subject.get();
		drag.subject.reset();
		CHECK(!fx.system.startDrag(subject, gui::point(5.f, 5.f)), "drag start: no drag of a window that left");
		CHECK(Doomed::strikes == 1 && Doomed::alive == 1, "drag start: the window is destroyed");
		CHECK(!fx.system.getDragContainer()->getVisible(), "drag start: nothing is dragged");
		CHECK(fx.system.stopDrag() && !drag.target->getUserData(), "drag start: and nothing is dropped");
		fx.carryOn();
	}

	void drag_start_removes_the_window_and_is_kept()
	{
		Fixture fx;
		// the same from a mouse move, with a window the host holds
		Drag drag = draggable(fx);
		drag.subject->addScriptEventHandler("On_DragStarted", std::string(StrikeInScript) + " eventArgs.handled = true");
		drag.subject->when = Doomed::Moved;
		fx.mouseMove(20.f, 20.f);
		fx.mouseButton(true);
		fx.mouseMove(40.f, 30.f);
		CHECK(Doomed::strikes == 1 && !drag.subject->getParentConst(), "drag start, kept: the window is out of the tree");
		CHECK(!fx.system.getDragContainer()->getVisible(), "drag start, kept: nothing is dragged");
		drag.subject->when = Doomed::Never;
		fx.mouseMove(120.f, 30.f);
		fx.mouseButton(false);
		CHECK(fx.system.stopDrag() && !drag.target->getUserData() && !drag.subject->getUserData(), "drag start, kept: nothing is dropped or stopped");
		fx.carryOn();
	}

	void drop_removes_the_dragged_window()
	{
		Fixture fx;
		// the drop consumes what was dragged: the target's handler removes
		// the dragged window. The host ends the drag outside any event.
		Drag drag = dragging(fx);
		drag.target->addScriptEventHandler("On_DragDropped", std::string("this.tag = 2 ") + StrikeInScript);
		drag.target->when = Doomed::Moved;
		drag.target->victim = drag.subject.get();
		drag.subject.reset();
		CHECK(fx.system.stopDrag(), "drop: the drag ends with the window dragged");
		CHECK(Doomed::strikes == 1 && Doomed::alive == 1, "drop: the dragged window is destroyed");
		CHECK(drag.target->getUserData() == Dropped, "drop: the target took it");
		CHECK(!fx.system.getDragContainer()->getVisible(), "drop: nothing is dragged after");
		drag.target->when = Doomed::Never;
		fx.carryOn();
	}

	void drop_removes_the_dragged_window_and_is_kept()
	{
		Fixture fx;
		// The same inside an event, with a dragged window the host holds: it
		// left the tree in the drop, so it is not told the drag stopped.
		Drag drag = dragging(fx);
		drag.target->addScriptEventHandler("On_DragDropped", std::string("this.tag = 2 ") + StrikeInScript);
		drag.target->when = Doomed::Moved;
		drag.target->victim = drag.subject.get();
		drag.target->stopsDrag = true;
		fx.mouseButton(false);
		CHECK(Doomed::strikes == 1 && !drag.subject->getParentConst(), "drop, kept: the dragged window is out of the tree");
		CHECK(drag.target->getUserData() == Dropped, "drop, kept: the target took it");
		CHECK(!drag.subject->getUserData(), "drop, kept: a window that left is not told the drag stopped");
		CHECK(!fx.system.getDragContainer()->getVisible(), "drop, kept: the drag ended");
		drag.target->when = Doomed::Never;
		fx.carryOn();
	}

	void drop_removes_the_drop_target()
	{
		Fixture fx;
		// the target's handler removes the target itself, outside any event
		Drag drag = dragging(fx);
		drag.target->addScriptEventHandler("On_DragDropped", std::string("this.tag = 2 ") + StrikeInScript);
		drag.target->when = Doomed::Moved;
		drag.target.reset();
		CHECK(fx.system.stopDrag(), "drop, target: the drag ends");
		CHECK(Doomed::strikes == 1 && Doomed::alive == 1, "drop, target: the target is destroyed");
		CHECK(drag.subject->getUserData() == Stopped, "drop, target: the dragged window is told the drag stopped");
		CHECK(!fx.system.getDragContainer()->getVisible(), "drop, target: nothing is dragged after");
		fx.carryOn();
	}

	void drop_on_a_window_that_left()
	{
		Fixture fx;
		// the window under the cursor removes itself as the button comes up
		// and then ends the drag: it takes no drop
		Drag drag = dragging(fx);
		drag.target->when = Doomed::Release;
		drag.target->stopsDrag = true;
		fx.mouseButton(false);
		CHECK(Doomed::strikes == 1 && !drag.target->getParentConst(), "drop, left: the target is out of the tree");
		CHECK(!drag.target->getUserData(), "drop, left: a window that left takes no drop");
		CHECK(drag.subject->getUserData() == Stopped, "drop, left: the dragged window is told the drag stopped");
		CHECK(!fx.system.getDragContainer()->getVisible(), "drop, left: the drag ended");
		drag.target->when = Doomed::Never;
		fx.carryOn();
	}

	void reset_takes_the_removed_windows()
	{
		Fixture fx;
		// A handler removes a window and then resets the system. The removed
		// window goes with the tree, inside reset(): it must not outlive
		// what a reset takes down. The host holds the window that does it.
		gui::WindowBase* s = stage(fx);
		auto first = doomed(fx, *s, "First", Doomed::Move);
		auto second = doomed(fx, *s, "Second", Doomed::Never, 10.f, 80.f);
		first->victim = second.get();
		first->resets = true;
		second.reset();
		fx.mouseMove(20.f, 20.f);
		CHECK(Doomed::strikes == 1 && Doomed::aliveAfterReset == 1, "reset: a window removed before it is destroyed by it");
		first->when = Doomed::Never;
		fx.carryOn();
		first.reset();
		CHECK(Doomed::alive == 0, "reset: the host's window goes with its pointer");
	}

	// ---- the handle ----

	void handle_follows_the_window()
	{
		Fixture fx;
		gui::WindowHandle none;
		CHECK(!none && !none.get(), "handle: an empty one names nothing");

		auto wnd = std::make_shared<gui::WindowBase>(fx.system, "Owned");
		gui::WindowBase* raw = wnd.get();
		gui::WindowHandle handle(raw);
		const gui::WindowHandle copy = handle;
		CHECK(handle && handle.get() == raw, "handle: names the window while it lives");

		// asked while the window is told it goes: its listeners still see
		// what it was
		const gui::WindowBase* seen = nullptr;
		struct : gui::events::listener
		{
		} l;
		l.subscribe<gui::events::DestroyedEvent>([&](gui::events::DestroyedEvent) { seen = handle.get(); }, raw);
		wnd.reset();
		CHECK(seen == raw, "handle: still names the window in its Destroyed event");
		CHECK(!handle && !handle.get() && !copy.get(), "handle: null once the window is destroyed, as its copies are");

		// a window no shared_ptr owns is followed the same way
		gui::WindowHandle plain;
		{
			gui::WindowBase local(fx.system, "Local");
			plain = gui::WindowHandle(&local);
			CHECK(plain.get() == &local, "handle: names a window nothing owns");
			fx.system.queryCaptureInput(&local);
			CHECK(fx.system.getCaptureWindow() == &local, "handle: which can take the capture");
		}
		CHECK(!plain.get(), "handle: null when that window goes");
		CHECK(!fx.system.getCaptureWindow(), "handle: and the system drops it");

		handle = gui::WindowHandle(&fx.root());
		handle.reset();
		CHECK(!handle.get(), "handle: reset, it names nothing");
	}

	// ---- a control of the library ----

	void click_closes_the_dialog()
	{
		Fixture fx;
		// the case every game has: a button whose click removes the window
		// it sits in
		gui::WindowBase* dialog = stage(fx, "Dialog");
		gui::Button* button = dynamic_cast<gui::Button*>(fx.system.loadXml(*dialog, "base\\button.xml"));
		if (!CHECK(button != nullptr, "dialog: makes a button"))
			return;
		button->setArea(gui::Rect(gui::point(10.f, 10.f), gui::Size(80.f, 30.f)));
		int clicks = 0;
		struct : gui::events::listener
		{
		} l;
		l.subscribe<gui::events::ClickEvent>([&](gui::events::ClickEvent) {
			++clicks;
			gui::window_ptr keep = dialog->ptr();
			fx.root().remove(keep);
		},
			button);
		fx.mouseMove(20.f, 20.f);
		fx.mouseButton(true);
		fx.mouseButton(false);
		CHECK(clicks == 1, "dialog: the button clicked");
		CHECK(!fx.system.find("Dialog"), "dialog: it is gone");
		fx.carryOn();
		l.unsubscribe<gui::events::ClickEvent>();
	}

	struct Case
	{
		const char* name;
		void (*run)();
	};
	const Case g_cases[] = {
		{ "move_removes_itself", move_removes_itself },
		{ "move_removes_its_parent", move_removes_its_parent },
		{ "move_removes_itself_and_is_kept", move_removes_itself_and_is_kept },
		{ "move_puts_itself_elsewhere", move_puts_itself_elsewhere },
		{ "move_while_captured", move_while_captured },
		{ "wheel_removes_itself", wheel_removes_itself },
		{ "press_removes_itself", press_removes_itself },
		{ "press_removes_its_parent", press_removes_its_parent },
		{ "release_removes_itself", release_removes_itself },
		{ "press_on_a_draggable_removes_it", press_on_a_draggable_removes_it },
		{ "double_click_removes_itself", double_click_removes_itself },
		{ "enter_removes_itself", enter_removes_itself },
		{ "leave_removes_itself", leave_removes_itself },
		{ "focus_gained_by_a_press_removes_the_pressed", focus_gained_by_a_press_removes_the_pressed },
		{ "focus_lost_removes_the_window_pressed", focus_lost_removes_the_window_pressed },
		{ "focus_lost_removes_itself", focus_lost_removes_itself },
		{ "capture_lost_removes_itself", capture_lost_removes_itself },
		{ "capture_gained_removes_itself", capture_gained_removes_itself },
		{ "key_removes_the_focus", key_removes_the_focus },
		{ "char_removes_the_focus", char_removes_the_focus },
		{ "unused_key_removes_the_window_asked", unused_key_removes_the_window_asked },
		{ "ctrl_tab_removes_the_window_asked", ctrl_tab_removes_the_window_asked },
		{ "navigation_removes_the_focus", navigation_removes_the_focus },
		{ "navigation_scroll_removes_the_window_asked", navigation_scroll_removes_the_window_asked },
		{ "accept_removes_the_focus", accept_removes_the_focus },
		{ "tick_removes_itself", tick_removes_itself },
		{ "tick_removes_the_next_ticked", tick_removes_the_next_ticked },
		{ "touch_scroller_removed_as_the_scroll_starts", touch_scroller_removed_as_the_scroll_starts },
		{ "touch_scroll_removes_the_scroller", touch_scroll_removes_the_scroller },
		{ "exclusive_window_removes_itself", exclusive_window_removes_itself },
		{ "dragged_window_removes_itself", dragged_window_removes_itself },
		{ "drag_start_removes_the_window", drag_start_removes_the_window },
		{ "drag_start_removes_the_window_and_is_kept", drag_start_removes_the_window_and_is_kept },
		{ "drop_removes_the_dragged_window", drop_removes_the_dragged_window },
		{ "drop_removes_the_dragged_window_and_is_kept", drop_removes_the_dragged_window_and_is_kept },
		{ "drop_removes_the_drop_target", drop_removes_the_drop_target },
		{ "drop_on_a_window_that_left", drop_on_a_window_that_left },
		{ "reset_takes_the_removed_windows", reset_takes_the_removed_windows },
		{ "handle_follows_the_window", handle_follows_the_window },
		{ "click_closes_the_dialog", click_closes_the_dialog },
	};
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: window_lifetime_test <bin/data directory> [case | --list]\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';
	const char* only = argc > 2 ? argv[2] : nullptr;
	if (only && !strcmp(only, "--list"))
	{
		for (const Case& c : g_cases)
			printf("%s\n", c.name);
		return 0;
	}

	int ran = 0;
	for (const Case& c : g_cases)
	{
		if (only && strcmp(only, c.name) != 0)
			continue;
		Doomed::alive = 0;
		Doomed::strikes = 0;
		Doomed::heard = 0;
		Doomed::aliveAfterReset = -1;
		c.run();
		++ran;
	}
	if (!ran)
	{
		printf("no such case: %s\n", only);
		return 1;
	}

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
