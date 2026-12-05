// The automation core: node ids and tree change hooks. Each window gets an
// id the first time automation sees it, stable while it lives and never
// reused; a destroyed window's id resolves to nothing. Tree listeners hear
// every window joining or leaving a parent and every window destroyed. A
// system with no automation attached calls nothing, and takes one only.
// Input: clicks, keys, text and touches at a window or a point; a window
// target that is hidden, disabled or under another window gets nothing and
// an error that names it.
// Arguments: the bin/data directory, then the tests/data directory.

#include "guilib.h"
#include "src/automation.h"
#include "src/checkbox.h"
#include "src/editbox.h"
#include "src/keynames.h"
#include "src/label.h"
#include "src/scrollpane.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;
	std::string g_testRoot;

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;
		gui::WindowBase& root;
		gui::WindowBase* button = nullptr;
		gui::WindowBase* label = nullptr;
		gui::WindowBase* panel = nullptr;
		gui::WindowBase* edit = nullptr;

		Fixture()
			// bin/data, with the layouts under automation/ read from tests/data
			: fs(std::make_shared<TestDataFilesystem>(g_root, g_testRoot, "automation/"))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
			, root(system.getRootWindow())
		{
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		bool load()
		{
			if (!CHECK(system.loadXml("automation/tree.xml") != nullptr, "loads automation/tree.xml"))
				return false;
			button = system.find("Frame.Button");
			label = system.find("Frame.Label");
			panel = system.find("Frame.Panel");
			edit = system.find("Frame.Panel.Edit");
			return CHECK(button && label && panel && edit, "the tree has its windows");
		}
	};

	// Takes a window out of its parent, which held the last reference to it.
	void destroy(gui::WindowBase* wnd)
	{
		wnd->getParentConst()->remove(wnd->ptr());
	}

	struct RecordingObserver : gui::TreeObserver
	{
		std::vector<std::string> events;

		void childAdded(gui::WindowBase& parent, gui::WindowBase& child, size_t index) override
		{
			events.push_back("added " + parent.getName() + " " + child.getName() + " " + std::to_string(index));
		}

		void childRemoved(gui::WindowBase& parent, gui::WindowBase& child) override
		{
			events.push_back("removed " + parent.getName() + " " + child.getName());
		}

		void destroyed(gui::WindowBase& wnd) override
		{
			events.push_back("destroyed " + wnd.getName());
		}
	};

	// Notes, for each window destroyed, whether the system still had the
	// focus on it at that moment.
	struct FocusProbe : gui::TreeObserver
	{
		explicit FocusProbe(gui::System& s) : sys(s) {}

		gui::System& sys;
		std::vector<std::string> focusedWhenDestroyed;

		void childAdded(gui::WindowBase& /*parent*/, gui::WindowBase& /*child*/, size_t /*index*/) override {}
		void childRemoved(gui::WindowBase& /*parent*/, gui::WindowBase& /*child*/) override {}

		void destroyed(gui::WindowBase& wnd) override
		{
			if (sys.getWindowWithFocus() == &wnd)
				focusedWhenDestroyed.push_back(wnd.getName());
		}
	};

	void print_events(const std::vector<std::string>& events)
	{
		for (const std::string& e : events)
			printf("  event: %s\n", e.c_str());
	}

	void test_node_ids_stable_and_unique()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation automation(fx.system);
		CHECK(fx.system.automation() == &automation, "node ids: the automation attaches itself");

		int a = automation.nodeId(*fx.button), b = automation.nodeId(*fx.label);
		CHECK(a >= 2 && b >= 2 && a != b, "node ids: ids start at 2 and differ");
		CHECK(automation.nodeId(*fx.button) == a, "node ids: same window, same id");
		CHECK(automation.window(a) == fx.button, "node ids: id maps back");
		CHECK(automation.window(b) == fx.label, "node ids: the second id maps back too");
		CHECK(automation.window(gui::Automation::kDocumentId) == nullptr, "node ids: the document id names no window");
		CHECK(automation.window(9999) == nullptr, "node ids: an unknown id resolves to null");
	}

	void test_ids_not_reused_after_destroy()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation automation(fx.system);

		int old = automation.nodeId(*fx.edit);
		destroy(fx.edit);
		CHECK(automation.window(old) == nullptr, "no reuse: destroyed id resolves to null");
		CHECK(automation.nodeId(*fx.system.createWindow(&fx.root, "New", "Button")) > old, "no reuse: a new window gets a new id");
	}

	void test_observer_sees_add_remove_destroy()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation automation(fx.system);
		RecordingObserver rec;
		automation.addTreeListener(&rec);

		gui::WindowBase* child = fx.system.createWindow(fx.panel, "Child", "Label");
		if (!CHECK(child != nullptr, "observer: the child is created")) return;
		gui::window_ptr childPtr = child->ptr();
		const std::vector<std::string> added = { "added Panel Child 1" };
		if (!CHECK(rec.events == added, "observer: sees the child added at index 1"))
			print_events(rec.events);

		fx.panel->remove(childPtr);
		const std::vector<std::string> removed = { "added Panel Child 1", "removed Panel Child" };
		if (!CHECK(rec.events == removed, "observer: sees the child removed"))
			print_events(rec.events);

		const int id = automation.nodeId(*childPtr);
		childPtr.reset();
		const std::vector<std::string> destroyed = { "added Panel Child 1", "removed Panel Child", "destroyed Child" };
		if (!CHECK(rec.events == destroyed, "observer: sees the child destroyed"))
			print_events(rec.events);
		CHECK(automation.window(id) == nullptr, "observer: the destroyed child's id resolves to null");

		// a no-op add or remove reports nothing
		const size_t before = rec.events.size();
		fx.panel->add(fx.edit->ptr());
		fx.root.remove(fx.edit->ptr());
		if (!CHECK(rec.events.size() == before, "observer: a no-op add or remove reports nothing"))
			print_events(rec.events);

		// moving a window reports its removal from the old parent first
		rec.events.clear();
		fx.root.add(fx.edit->ptr());
		const std::vector<std::string> moved = { "removed Panel Edit",
			"added " + fx.root.getName() + " Edit " + std::to_string(fx.root.getChildren().size() - 1) };
		if (!CHECK(rec.events == moved, "observer: a move is a removal, then an addition"))
			print_events(rec.events);

		automation.removeTreeListener(&rec);
		rec.events.clear();
		fx.system.createWindow(fx.panel, "Quiet", "Label");
		CHECK(rec.events.empty(), "observer: a removed listener hears nothing");
	}

	void test_destroying_a_subtree()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation automation(fx.system);
		RecordingObserver rec;
		automation.addTreeListener(&rec);

		const int panelId = automation.nodeId(*fx.panel);
		const int editId = automation.nodeId(*fx.edit);
		destroy(fx.panel);
		// the panel leaves its parent, then goes; its child goes with it and
		// reports no removal from the panel
		const std::vector<std::string> expected = { "removed Frame Panel", "destroyed Panel", "destroyed Edit" };
		if (!CHECK(rec.events == expected, "subtree: removed from the parent, then the window, then its child destroyed"))
			print_events(rec.events);
		CHECK(std::find(rec.events.begin(), rec.events.end(), "removed Panel Edit") == rec.events.end(),
			"subtree: the child reports no removal from the destroyed window");
		CHECK(automation.window(panelId) == nullptr && automation.window(editId) == nullptr,
			"subtree: both ids resolve to null");
	}

	void test_focus_seen_while_destroyed()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation automation(fx.system);
		FocusProbe probe(fx.system);
		automation.addTreeListener(&probe);

		fx.edit->setInputFocus(true);
		if (!CHECK(fx.system.getWindowWithFocus() == fx.edit, "focus: the edit box takes the focus")) return;
		destroy(fx.edit);
		const std::vector<std::string> expected = { "Edit" };
		CHECK(probe.focusedWhenDestroyed == expected, "focus: a listener sees the destroyed window still focused");
		CHECK(fx.system.getWindowWithFocus() == nullptr, "focus: and the system drops it afterwards");
	}

	void test_second_automation_stays_detached()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation first(fx.system);
		RecordingObserver firstRec;
		first.addTreeListener(&firstRec);
		{
			gui::Automation second(fx.system);
			CHECK(fx.system.automation() == &first, "one per system: the first stays attached");
			CHECK(fx.log.errors.size() == 1, "one per system: the second logs an error");

			RecordingObserver secondRec;
			second.addTreeListener(&secondRec);
			CHECK(second.nodeId(*fx.button) == 0, "one per system: the second gives out no ids");
			const int firstId = first.nodeId(*fx.button);
			CHECK(second.window(firstId) == nullptr && second.window(0) == nullptr,
				"one per system: the second's window() finds nothing");
			fx.system.createWindow(fx.panel, "Quiet", "Label");
			CHECK(secondRec.events.empty(), "one per system: the second's listeners hear nothing");
			CHECK(firstRec.events.size() == 1, "one per system: the first's listeners still hear");
		}
		CHECK(fx.system.automation() == &first, "one per system: destroying the second leaves the first attached");
		fx.system.createWindow(fx.panel, "Loud", "Label");
		CHECK(firstRec.events.size() == 2, "one per system: and the first still hears");
		fx.log.errors.clear();
	}

	void test_detaching_forgets_ids()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation automation(fx.system);
		const int id = automation.nodeId(*fx.button);
		if (!CHECK(automation.window(id) == fx.button, "detaching: the id resolves while attached")) return;

		// whatever it held may be destroyed unseen from here on
		fx.system.attachAutomation(nullptr);
		CHECK(automation.window(id) == nullptr, "detaching: the old id resolves to null");
		CHECK(automation.nodeId(*fx.button) == 0, "detaching: no new ids while detached");

		fx.system.attachAutomation(&automation);
		const int again = automation.nodeId(*fx.button);
		CHECK(again > id && automation.window(again) == fx.button, "detaching: attached again, the window gets a new id");
		CHECK(automation.window(id) == nullptr, "detaching: and the old one stays dead");
	}

	void test_detached_system_calls_nothing()
	{
		Fixture fx;
		if (!fx.load()) return;
		CHECK(fx.system.automation() == nullptr, "detached: no automation by default");

		for (int i = 0; i < 100; ++i)
		{
			gui::WindowBase* w = fx.system.createWindow(fx.panel, "Temp" + std::to_string(i), "Button");
			if (!CHECK(w != nullptr, "detached: a window is created")) return;
			destroy(w);
		}
		CHECK(fx.panel->getChildren().size() == 1, "detached: every window made was destroyed");

		{
			gui::Automation automation(fx.system);
			CHECK(fx.system.automation() == &automation, "detached: an automation attaches");
		}
		CHECK(fx.system.automation() == nullptr, "detached: and detaches when destroyed");
		destroy(fx.edit);
		CHECK(fx.system.automation() == nullptr, "detached: destroying a window after the automation went is safe");
	}

	// automation/input.xml: a panel Root at 20 20 with a button Btn that
	// counts its clicks in Clicks and its double clicks in Doubles, an edit
	// box, a check box, a scroll pane with a button Far out of its view and
	// a hidden frame window Cover over the button.
	struct InputFixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;
		gui::Automation automation;
		gui::WindowBase* root = nullptr;
		gui::WindowBase* btn = nullptr;
		gui::Label* clicks = nullptr;
		gui::Label* doubles = nullptr;
		gui::Editbox* edit = nullptr;
		gui::Checkbox* check = nullptr;
		gui::ScrollPane* pane = nullptr;
		gui::WindowBase* farButton = nullptr;
		gui::WindowBase* cover = nullptr;

		/// originalPerViewport: GUI units per unit of the viewport the host's
		/// events are in; 1 as most hosts set it, 0.5 for a viewport twice
		/// the original size.
		explicit InputFixture(float originalPerViewport = 1.f)
			: fs(std::make_shared<TestDataFilesystem>(g_root, g_testRoot, "automation/"))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
			, automation(system)
		{
			// as a host does: it gives the renderer the size the GUI is laid out in
			const gui::Size viewport = renderer.getViewportSize();
			renderer.setOriginalSize(gui::Size(viewport.width * originalPerViewport, viewport.height * originalPerViewport));
			gui::event resized = {};
			resized.type = gui::event_viewport_resize;
			system.handle_event(resized);
		}

		~InputFixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		bool load()
		{
			if (!CHECK(system.loadXml("automation/input.xml") != nullptr, "loads automation/input.xml"))
				return false;
			root = system.find("Root");
			btn = system.find("Root.Btn");
			clicks = dynamic_cast<gui::Label*>(system.find("Root.Clicks"));
			doubles = dynamic_cast<gui::Label*>(system.find("Root.Doubles"));
			edit = dynamic_cast<gui::Editbox*>(system.find("Root.Edit"));
			check = dynamic_cast<gui::Checkbox*>(system.find("Root.Check"));
			pane = dynamic_cast<gui::ScrollPane*>(system.find("Root.Pane"));
			farButton = system.find("Root.Pane.Page.Far");
			cover = system.find("Root.Cover");
			return CHECK(root && btn && clicks && doubles && edit && check && pane && farButton && cover,
				"the input layout has its windows");
		}
	};

	gui::Target on(gui::WindowBase* wnd)
	{
		gui::Target t;
		t.window = wnd;
		return t;
	}

	gui::Target on(gui::WindowBase* wnd, float dx, float dy)
	{
		gui::Target t = on(wnd);
		t.hasOffset = true;
		t.offset = gui::point(dx, dy);
		return t;
	}

	gui::Target at(float x, float y)
	{
		gui::Target t;
		t.at = gui::point(x, y);
		return t;
	}

	bool expectError(const gui::ActionResult& result, const std::string& expected, const char* name)
	{
		const bool ok = CHECK(!result.ok && result.error == expected, name);
		if (!ok)
			printf("  ok: %s; error: %s\n", result.ok ? "yes" : "no", result.error.c_str());
		return ok;
	}

	void test_screen_box_and_path()
	{
		InputFixture fx;
		if (!fx.load()) return;

		CHECK(fx.automation.screenBox(*fx.btn) == gui::Rect(30.f, 30.f, 130.f, 58.f),
			"screen box: the button's area moved by its panel's");
		CHECK(fx.automation.screenBox(*fx.root) == gui::Rect(20.f, 20.f, 580.f, 420.f),
			"screen box: a window at the top keeps its area");
		CHECK(fx.automation.pathOf(*fx.btn) == "Root.Btn", "path: names from the top down");
		CHECK(fx.automation.pathOf(*fx.root) == "Root", "path: a window at the top is its name");
		gui::WindowBase& top = fx.system.getRootWindow();
		CHECK(fx.automation.pathOf(top) == top.getName(), "path: the root window is its own name");
	}

	void test_click_counts()
	{
		InputFixture fx;
		if (!fx.load()) return;

		const gui::ActionResult first = fx.automation.click(on(fx.btn));
		const gui::ActionResult second = fx.automation.click(on(fx.btn));
		CHECK(first.ok && second.ok && first.error.empty() && second.error.empty(),
			"click counts: both clicks reach the button");
		if (!CHECK(fx.clicks->getText() == "2", "click counts: the button counted two clicks"))
			printf("  clicks: %s\n", fx.clicks->getText().c_str());
		CHECK(fx.doubles->getText() == "0", "click counts: two single clicks make no double click");
	}

	void test_click_hidden_fails()
	{
		InputFixture fx;
		if (!fx.load()) return;

		fx.btn->setVisible(false);
		expectError(fx.automation.click(on(fx.btn)), "Root.Btn is hidden", "click hidden: the error names the button");
		fx.btn->setVisible(true);
		fx.root->setVisible(false);
		expectError(fx.automation.click(on(fx.btn)), "Root.Btn is hidden", "click hidden: a hidden panel hides its button");
		CHECK(fx.clicks->getText() == "0", "click hidden: nothing was clicked");
	}

	void test_click_disabled_fails()
	{
		InputFixture fx;
		if (!fx.load()) return;

		fx.btn->setEnabled(false);
		expectError(fx.automation.click(on(fx.btn)), "Root.Btn is disabled", "click disabled: the error names the button");
		fx.btn->setEnabled(true);
		fx.root->setEnabled(false);
		expectError(fx.automation.click(on(fx.btn)), "Root.Btn is disabled",
			"click disabled: a disabled panel disables its button");
		CHECK(fx.clicks->getText() == "0", "click disabled: nothing was clicked");
	}

	void test_click_covered_names_cover()
	{
		InputFixture fx;
		if (!fx.load()) return;

		fx.cover->setVisible(true);
		const gui::ActionResult covered = fx.automation.click(on(fx.btn));
		if (!CHECK(!covered.ok && covered.error.compare(0, 9, "Root.Btn ") == 0
				&& covered.error.find("covered by Root.Cover") != std::string::npos,
				"click covered: the error names the button and the window over it"))
			printf("  error: %s\n", covered.error.c_str());
		CHECK(fx.clicks->getText() == "0", "click covered: nothing was clicked");

		// a point is not checked: the click lands on the cover
		const gui::ActionResult blind = fx.automation.click(at(80.f, 44.f));
		CHECK(blind.ok && fx.clicks->getText() == "0", "click covered: a click at a point goes to what is there");

		// the cover hides every part of it
		expectError(fx.automation.click(on(fx.btn, 1.f, 1.f)), covered.error, "click covered: its corner is covered too");
		fx.cover->setVisible(false);
		CHECK(fx.automation.click(on(fx.btn)).ok && fx.clicks->getText() == "1", "click covered: uncovered, it clicks");
	}

	void test_click_offset()
	{
		InputFixture fx;
		if (!fx.load()) return;

		if (!CHECK(!fx.check->isChecked(), "click offset: the check box starts unticked")) return;
		const gui::ActionResult result = fx.automation.click(on(fx.check, 6.f, 6.f));
		CHECK(result.ok && fx.check->isChecked(), "click offset: a click 6 6 into the check box ticks it");

		// an offset outside the window is refused
		expectError(fx.automation.click(on(fx.check, 6.f, -50.f)), "Root.Check is not under the point 36 70",
			"click offset: an offset outside the window is refused");
		CHECK(fx.check->isChecked(), "click offset: and changes nothing");
	}

	void test_click_ignored_fails()
	{
		InputFixture fx;
		if (!fx.load()) return;

		fx.btn->setIgnoreInputEvents(true);
		expectError(fx.automation.click(on(fx.btn)), "Root.Btn ignores input", "click ignored: the error names the button");
		fx.btn->setIgnoreInputEvents(false);
		fx.root->setIgnoreInputEvents(true);
		expectError(fx.automation.click(on(fx.btn)), "Root.Btn ignores input",
			"click ignored: a panel that ignores input takes it from its button");
		CHECK(fx.clicks->getText() == "0", "click ignored: nothing was clicked");
	}

	void test_click_out_of_view_fails()
	{
		InputFixture fx;
		if (!fx.load()) return;

		// the page's foot is below the pane's bottom edge
		expectError(fx.automation.click(on(fx.farButton)), "Root.Pane.Page.Far is out of view",
			"click out of view: a button scrolled out of the pane is refused");
		expectError(fx.automation.move(on(fx.farButton)), "Root.Pane.Page.Far is out of view",
			"click out of view: and so is a move onto it");

		// scrolled into view, it takes the click
		fx.pane->showDescendant(*fx.farButton);
		const gui::ActionResult shown = fx.automation.click(on(fx.farButton));
		if (!CHECK(shown.ok && fx.system.getWindowWithFocus() == fx.farButton, "click out of view: scrolled to, it is clicked"))
			printf("  error: %s\n", shown.error.c_str());
	}

	// A host whose viewport is not the size the GUI is laid out in: the
	// pointer must still land on the GUI point aimed at.
	void test_scaled_host()
	{
		const float scales[] = { 0.5f, 2.f };
		for (float scale : scales)
		{
			InputFixture fx(scale);
			if (!fx.load()) return;
			const std::string name = scale < 1.f ? "viewport twice the GUI: " : "viewport half the GUI: ";

			const gui::ActionResult clicked = fx.automation.click(on(fx.btn));
			const gui::point pointer = fx.system.getCursor().getPosition();
			if (!CHECK(clicked.ok && pointer.x == 80.f && pointer.y == 44.f,
					(name + "the pointer lands on the button's centre").c_str()))
				printf("  ok: %s; error: %s; pointer at %g %g\n", clicked.ok ? "yes" : "no", clicked.error.c_str(),
					static_cast<double>(pointer.x), static_cast<double>(pointer.y));
			CHECK(fx.clicks->getText() == "1", (name + "and clicks it").c_str());

			// a finger tapped on it clicks it too
			fx.automation.touch(1, gui::touch_began, on(fx.btn));
			fx.automation.touch(1, gui::touch_ended, on(fx.btn));
			if (!CHECK(fx.clicks->getText() == "2", (name + "a tap clicks it").c_str()))
				printf("  clicks: %s\n", fx.clicks->getText().c_str());

			// a point target is in GUI units as well
			const gui::ActionResult pointed = fx.automation.move(at(36.f, 126.f));
			const gui::point moved = fx.system.getCursor().getPosition();
			CHECK(pointed.ok && moved.x == 36.f && moved.y == 126.f, (name + "a point target lands on that point").c_str());
		}
	}

	// A host whose units are not a power of two of the GUI's: 800 GUI units
	// across a 1920 pixel viewport. The pointer goes to the host pixel
	// nearest the point aimed at, never a whole one short of it.
	void test_non_dyadic_scale()
	{
		InputFixture fx(800.f / 1920.f);
		if (!fx.load()) return;
		const gui::Size original = fx.renderer.getOriginalSize();
		const float half = original.width / 1024.f / 2.f + 1e-3f;

		int misses = 0;
		for (int i = 0; i < 100; ++i)
		{
			const gui::point aim(1.f + 3.7f * static_cast<float>(i), 2.f + 2.9f * static_cast<float>(i));
			const gui::ActionResult moved = fx.automation.move(at(aim.x, aim.y));
			const gui::point pointer = fx.system.getCursor().getPosition();
			if (!moved.ok || fabsf(pointer.x - aim.x) > half || fabsf(pointer.y - aim.y) > half)
			{
				if (++misses == 1)
					printf("  aimed at %g %g, pointer at %g %g\n", static_cast<double>(aim.x), static_cast<double>(aim.y),
						static_cast<double>(pointer.x), static_cast<double>(pointer.y));
			}
		}
		CHECK(misses == 0, "non-dyadic scale: the pointer is within half a host pixel of each point");

		const gui::ActionResult clicked = fx.automation.click(on(fx.btn));
		const gui::point pointer = fx.system.getCursor().getPosition();
		CHECK(clicked.ok && fabsf(pointer.x - 80.f) <= half && fabsf(pointer.y - 44.f) <= half
				&& fx.clicks->getText() == "1",
			"non-dyadic scale: a click lands on the button's centre");
	}

	// A finger that went down on a window lifts whatever became of it: the
	// window may be hidden by then, and the next finger must still work.
	void test_touch_ends_on_hidden_window()
	{
		InputFixture fx;
		if (!fx.load()) return;

		CHECK(fx.automation.touch(1, gui::touch_began, on(fx.btn)).ok, "touch end: a finger goes down on the button");
		fx.btn->setVisible(false);
		const gui::ActionResult moved = fx.automation.touch(1, gui::touch_moved, on(fx.btn));
		const gui::ActionResult ended = fx.automation.touch(1, gui::touch_ended, on(fx.btn));
		if (!CHECK(moved.ok && ended.ok, "touch end: it moves and lifts though the button is hidden now"))
			printf("  moved: %s; ended: %s\n", moved.error.c_str(), ended.error.c_str());

		// the system let go of the first finger: a new one taps the check box
		CHECK(fx.automation.touch(2, gui::touch_began, on(fx.check)).ok
				&& fx.automation.touch(2, gui::touch_ended, on(fx.check)).ok && fx.check->isChecked(),
			"touch end: the next finger taps the check box");

		// a finger taken away from a hidden window is let go as well
		fx.btn->setVisible(true);
		CHECK(fx.automation.touch(3, gui::touch_began, on(fx.btn)).ok, "touch cancel: a finger goes down on the button");
		fx.btn->setVisible(false);
		CHECK(fx.automation.touch(3, gui::touch_cancelled, on(fx.btn)).ok, "touch cancel: and is taken away");
		CHECK(fx.automation.touch(4, gui::touch_began, on(fx.check)).ok
				&& fx.automation.touch(4, gui::touch_ended, on(fx.check)).ok && !fx.check->isChecked(),
			"touch cancel: the next finger taps the check box again");

		// a finger only goes down on a window it can reach
		expectError(fx.automation.touch(5, gui::touch_began, on(fx.btn)), "Root.Btn is hidden",
			"touch: a finger does not go down on a hidden window");
	}

	void test_root_window_target()
	{
		InputFixture fx;
		if (!fx.load()) return;

		// the root window has a node id like any window, so a client may aim at it
		gui::WindowBase& top = fx.system.getRootWindow();
		CHECK(fx.automation.move(on(&top)).ok, "root target: the pointer moves to its middle");
		CHECK(fx.automation.click(on(&top)).ok, "root target: a click there goes through");
		CHECK(fx.automation.touch(0, gui::touch_began, on(&top)).ok
				&& fx.automation.touch(0, gui::touch_ended, on(&top)).ok,
			"root target: so does a tap");
		// where no window is, a press goes to the root window itself
		CHECK(fx.automation.click(on(&top, 900.f, 700.f)).ok, "root target: a click on its empty part goes through");
	}

	void test_no_screen_size()
	{
		// a host that gave the renderer no size, minimised for one
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation automation(fx.system);
		fx.renderer.setOriginalSize(gui::Size(0.f, 0.f));
		const std::string why = "no GUI units on the screen yet: the renderer's original size or viewport is empty";
		expectError(automation.click(at(10.f, 10.f)), why, "no screen size: a click has nowhere to go");
		expectError(automation.touch(0, gui::touch_began, on(fx.button)), why, "no screen size: nor has a finger");
	}

	void test_keys_and_text()
	{
		InputFixture fx;
		if (!fx.load()) return;

		CHECK(fx.automation.click(on(fx.edit)).ok && fx.system.getWindowWithFocus() == fx.edit,
			"keys and text: a click focuses the edit box");
		CHECK(fx.automation.text("ab").ok, "keys and text: text is typed");
		CHECK(fx.automation.key(gui::EventArgs::K_BACK).ok, "keys and text: a key is pressed");
		if (!CHECK(fx.edit->getText() == "a", "keys and text: ab, then Backspace, leaves a"))
			printf("  text: %s\n", fx.edit->getText().c_str());

		// UTF-8 goes in as characters, not as bytes
		fx.automation.text("\xC3\xA9\xF0\x9F\x98\x80");
		if (!CHECK(fx.edit->getText() == "a\xC3\xA9\xF0\x9F\x98\x80", "keys and text: UTF-8 text is typed as characters"))
			printf("  text: %s\n", fx.edit->getText().c_str());

		// a key held down and let go: Shift+Left selects, typing replaces
		fx.automation.keyDown(gui::EventArgs::K_SHIFT);
		fx.automation.key(gui::EventArgs::K_LEFT);
		fx.automation.keyUp(gui::EventArgs::K_SHIFT);
		fx.automation.text("x");
		if (!CHECK(fx.edit->getText() == "a\xC3\xA9x", "keys and text: Shift held over Left selects one character"))
			printf("  text: %s\n", fx.edit->getText().c_str());

		// composed text shows until it ends
		fx.automation.compose("k");
		CHECK(fx.edit->getText() == "a\xC3\xA9x", "keys and text: composed text is not the box's text");
		CHECK(fx.automation.compose("").ok, "keys and text: no text ends the composing");
	}

	void test_double_click_count_2()
	{
		InputFixture fx;
		if (!fx.load()) return;

		const gui::ActionResult result = fx.automation.click(on(fx.btn), gui::button_left, 2);
		if (!CHECK(result.ok && fx.doubles->getText() == "1", "double click: onMouseDouble fired once"))
			printf("  ok: %s; doubles: %s\n", result.ok ? "yes" : "no", fx.doubles->getText().c_str());
	}

	void test_touch_scrolls()
	{
		InputFixture fx;
		if (!fx.load()) return;

		gui::WindowBase* page = fx.pane->getTarget();
		if (!CHECK(page != nullptr, "touch scrolls: the pane shows its page")) return;
		const float before = page->getArea().m_top;
		const gui::Rect box = fx.automation.screenBox(*fx.pane);
		const float x = box.m_left + floorf(box.getWidth() / 2);
		const float y = box.m_top + floorf(box.getHeight() / 2);

		CHECK(fx.automation.touch(0, gui::touch_began, on(fx.pane)).ok, "touch scrolls: a finger goes down on the pane");
		for (int step = 1; step <= 10; ++step)
			fx.automation.touch(0, gui::touch_moved, at(x, y - 10.f * static_cast<float>(step)));
		CHECK(fx.automation.touch(0, gui::touch_ended, at(x, y - 100.f)).ok, "touch scrolls: and lifts");
		// the first 10 units take the finger past the slop; the page follows the other 90
		const float after = page->getArea().m_top;
		if (!CHECK(fabsf(after - (before - 90.f)) < 0.5f, "touch scrolls: the page went up with the finger"))
			printf("  page top: %g before, %g after\n", static_cast<double>(before), static_cast<double>(after));
	}

	void test_buttons_wheel_navigate()
	{
		InputFixture fx;
		if (!fx.load()) return;

		// a press and a release of their own, where the pointer is
		CHECK(fx.automation.move(on(fx.btn)).ok, "buttons: the pointer moves onto the button");
		CHECK(fx.automation.buttonDown(gui::button_left).ok && fx.automation.buttonUp(gui::button_left).ok
				&& fx.clicks->getText() == "1",
			"buttons: down and up click the button");
		expectError(fx.automation.buttonDown(3), "unknown mouse button 3", "buttons: there are three buttons");
		expectError(fx.automation.click(on(fx.btn), gui::button_left, 3), "a click is 1 or 2 presses, not 3",
			"buttons: a click is single or double");

		// the wheel scrolls the pane under the pointer
		gui::WindowBase* page = fx.pane->getTarget();
		if (!CHECK(page != nullptr, "wheel: the pane shows its page")) return;
		const float before = page->getArea().m_top;
		fx.automation.move(on(fx.pane));
		CHECK(fx.automation.wheel(-1).ok && page->getArea().m_top < before, "wheel: turned down, the page goes up");

		// accept works the focused check box as Space does
		fx.check->setInputFocus(true);
		CHECK(fx.automation.navigate(gui::nav_accept).ok && fx.check->isChecked(), "navigate: accept ticks the check box");
	}

	void test_key_names()
	{
		gui::EventArgs::Keys key = gui::EventArgs::K_CANCEL;
		CHECK(gui::keyFromName("RETURN", key) && key == gui::EventArgs::K_RETURN, "key names: RETURN");
		CHECK(gui::keyFromName("PAGEDOWN", key) && key == gui::EventArgs::K_NEXT, "key names: PAGEDOWN");
		CHECK(gui::keyFromName("a", key) && key == gui::EventArgs::K_A, "key names: a lower-case letter");
		CHECK(gui::keyFromName("Z", key) && key == gui::EventArgs::K_Z, "key names: an upper-case letter");
		CHECK(gui::keyFromName("7", key) && key == gui::EventArgs::K_7, "key names: a digit is its key");
		CHECK(gui::keyFromName("13", key) && key == gui::EventArgs::K_RETURN, "key names: a decimal key code");

#ifdef __APPLE__
		const gui::EventArgs::Keys command = gui::EventArgs::K_LWIN, word = gui::EventArgs::K_MENU;
#else
		const gui::EventArgs::Keys command = gui::EventArgs::K_CONTROL, word = gui::EventArgs::K_CONTROL;
#endif
		CHECK(gui::keyFromName("COMMAND", key) && key == command, "key names: COMMAND is this platform's");
		CHECK(gui::keyFromName("WORD", key) && key == word, "key names: WORD is this platform's");

		// a system's own shortcut keys, as a browser on a Mac sets them
		{
			InputFixture fx;
			fx.system.setShortcutKeys(gui::WIN, gui::MENU);
			CHECK(gui::keyFromName("COMMAND", key, &fx.system) && key == gui::EventArgs::K_LWIN, "key names: COMMAND follows the system");
			CHECK(gui::keyFromName("WORD", key, &fx.system) && key == gui::EventArgs::K_MENU, "key names: WORD follows the system");
			fx.system.setShortcutKeys(gui::CONTROL, gui::CONTROL);
			CHECK(gui::keyFromName("COMMAND", key, &fx.system) && key == gui::EventArgs::K_CONTROL,
				"key names: COMMAND is Control elsewhere");
		}

		const char* const bad[] = { "NOPE", "", "return", "256", "00", "-5", "1x", "ab" };
		for (const char* name : bad)
		{
			key = gui::EventArgs::K_CANCEL;
			const std::string what = std::string("key names: '") + name + "' is no key";
			CHECK(!gui::keyFromName(name, key) && key == gui::EventArgs::K_CANCEL, what.c_str());
		}
	}
}

int main(int argc, char** argv)
{
	if (argc < 3)
	{
		printf("usage: automation_test <bin/data directory> <tests/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';
	g_testRoot = argv[2];
	if (g_testRoot.empty() || g_testRoot[g_testRoot.size() - 1] != '/')
		g_testRoot += '/';

	test_node_ids_stable_and_unique();
	test_ids_not_reused_after_destroy();
	test_observer_sees_add_remove_destroy();
	test_destroying_a_subtree();
	test_focus_seen_while_destroyed();
	test_second_automation_stays_detached();
	test_detaching_forgets_ids();
	test_detached_system_calls_nothing();
	test_screen_box_and_path();
	test_click_counts();
	test_click_hidden_fails();
	test_click_disabled_fails();
	test_click_covered_names_cover();
	test_click_offset();
	test_click_ignored_fails();
	test_click_out_of_view_fails();
	test_scaled_host();
	test_non_dyadic_scale();
	test_touch_ends_on_hidden_window();
	test_no_screen_size();
	test_root_window_target();
	test_keys_and_text();
	test_double_click_count_2();
	test_touch_scrolls();
	test_buttons_wheel_navigate();
	test_key_names();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
