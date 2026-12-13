// The automation core: node ids and tree change hooks. Each window gets an
// id the first time automation sees it, stable while it lives and never
// reused; a destroyed window's id resolves to nothing. Tree listeners hear
// every window joining or leaving a parent and every window destroyed. A
// system with no automation attached calls nothing, and takes one only.
// Input: clicks, keys, text and touches at a window or a point; a window
// target that is hidden, disabled or under another window gets nothing and
// an error that names it, unless it is forced; a forced one still needs its
// window.
// Time: in lockstep the clock moves only by steps, so the same calls give
// the same state however fast the host runs. Waits: a condition checked
// after each tick until it holds or its frames run out, with the state last
// seen; idle when no transition runs.
// Overlay: a highlighted window's box is drawn over the GUI, and nothing
// while none is set; pick mode highlights the window under the pointer and
// takes the left press that picks it; a captured frame never shows the
// highlight.
// Scripts: Luau evaluated as the console runs it (a window told by its type
// and path, out of the root window's tree too; a runaway stopped with the
// GUI still running; a run inside another stopped by the outer's time), Lua
// waits (one cancelled while it is checked), print to the host's log and the
// print listeners, and the log tee (a listener that throws leaves it working).
// Arguments: the bin/data directory, then the tests/data directory.

#include "guilib.h"
#include "src/automation.h"
#include "src/button.h"
#include "src/checkbox.h"
#include "src/dragcontainer.h"
#include "src/editbox.h"
#include "src/keynames.h"
#include "src/label.h"
#include "src/menu.h"
#include "src/scrollpane.h"
#include "src/tooltip.h"
#include "test_support.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <random>
#include <stdexcept>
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

		void childMoved(gui::WindowBase& parent, gui::WindowBase& child, size_t index) override
		{
			events.push_back("moved " + parent.getName() + " " + child.getName() + " " + std::to_string(index));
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

	// The names of wnd's children, in order.
	std::vector<std::string> childNames(const gui::WindowBase& wnd)
	{
		std::vector<std::string> names;
		for (const gui::window_ptr& child : wnd.getChildren())
			names.push_back(child->getName());
		return names;
	}

	// R7: a child that changes its place among its siblings, with no add
	// or remove (bringToBack, moveToFront, a frame window's rise, the drag
	// container's, the menu's and the tooltip's), is reported with its new
	// index; one left where it was reports nothing.
	void test_observer_sees_child_moved()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation automation(fx.system);
		gui::WindowBase* a = fx.system.createWindow(fx.panel, "A", "Label");
		gui::WindowBase* b = fx.system.createWindow(fx.panel, "B", "Label");
		gui::WindowBase* c = fx.system.createWindow(fx.panel, "C", "Label");
		if (!CHECK(a && b && c && childNames(*fx.panel) == std::vector<std::string>({ "Edit", "A", "B", "C" }),
				"moved: the panel holds Edit, A, B, C"))
			return;
		RecordingObserver rec;
		automation.addTreeListener(&rec);

		auto expect = [&](const std::vector<std::string>& events, const std::vector<std::string>& order, const char* what) {
			if (!CHECK(rec.events == events && childNames(*fx.panel) == order, what))
				print_events(rec.events);
			rec.events.clear();
		};

		fx.panel->bringToBack(c);
		expect({ "moved Panel C 0" }, { "C", "Edit", "A", "B" }, "moved: bringToBack puts C first");
		fx.panel->bringToBack(c);
		expect({}, { "C", "Edit", "A", "B" }, "moved: bringToBack of the first child reports nothing");
		fx.panel->moveToFront(fx.edit);
		expect({ "moved Panel Edit 3" }, { "C", "A", "B", "Edit" }, "moved: moveToFront puts Edit last");
		fx.panel->moveToFront(fx.edit);
		expect({}, { "C", "A", "B", "Edit" }, "moved: moveToFront of the last child reports nothing");
		a->setAlwaysOnTop(true);
		expect({ "moved Panel A 3" }, { "C", "B", "Edit", "A" }, "moved: always on top moves A to the front");
		fx.panel->moveToFront(c);
		expect({ "moved Panel C 2" }, { "B", "Edit", "C", "A" }, "moved: moveToFront stops below a window always on top");
		fx.panel->bringToBack(a);
		expect({}, { "B", "Edit", "C", "A" }, "moved: a window always on top is not sent back");

		// a frame window's rise is its parent's moveToFront
		gui::WindowBase* frame = fx.system.createWindow(fx.panel, "F", "FrameWindow");
		if (!CHECK(frame != nullptr, "moved: a frame window is created")) return;
		fx.panel->bringToBack(frame);
		rec.events.clear();
		frame->rise();
		if (!CHECK(std::find(rec.events.begin(), rec.events.end(), "moved Panel F 3") != rec.events.end() &&
					childNames(*fx.panel) == std::vector<std::string>({ "B", "Edit", "C", "F", "A" }),
				"moved: a frame window's rise moves it below the window always on top"))
			print_events(rec.events);
		rec.events.clear();

		// the system's own windows rise to the top of the root window
		const std::string root = fx.root.getName();
		gui::WindowBase* drag = fx.system.getDragContainer();
		gui::WindowBase* menu = fx.system.getMenu();
		gui::WindowBase* tooltip = fx.system.getTooltip();
		if (!CHECK(drag && menu && tooltip, "moved: the system has a drag container, a menu and a tooltip")) return;
		auto riseCheck = [&](gui::WindowBase* wnd, const char* what) {
			rec.events.clear();
			const bool last = fx.root.getChildren().back().get() == wnd;
			wnd->rise();
			const size_t end = fx.root.getChildren().size() - 1;
			const std::vector<std::string> expected = last ? std::vector<std::string>()
				: std::vector<std::string>({ "moved " + root + " " + wnd->getName() + " " + std::to_string(end) });
			if (!CHECK(rec.events == expected && fx.root.getChildren().back().get() == wnd, what))
				print_events(rec.events);
		};
		riseCheck(drag, "moved: the drag container rises to the top");
		riseCheck(drag, "moved: and again reports nothing");
		riseCheck(menu, "moved: the menu rises to the top");

		// the tooltip changes places with the window on top: two moves
		std::vector<std::string> before = childNames(fx.root);
		const size_t at = static_cast<size_t>(std::find(before.begin(), before.end(), tooltip->getName()) - before.begin());
		const size_t end = before.size() - 1;
		if (!CHECK(at < end, "moved: the tooltip is not on top")) return;
		rec.events.clear();
		tooltip->rise();
		const std::vector<std::string> swapped = { "moved " + root + " " + before[end] + " " + std::to_string(at),
			"moved " + root + " " + tooltip->getName() + " " + std::to_string(end) };
		std::swap(before[at], before[end]);
		if (!CHECK(rec.events == swapped && childNames(fx.root) == before, "moved: the tooltip's rise is two moves, a swap"))
			print_events(rec.events);
	}

	void test_second_automation_stays_detached()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation first(fx.system);
		RecordingObserver firstRec;
		first.addTreeListener(&firstRec);
		{
			// the error is expected: collected, not printed
			fx.log.quietErrors = true;
			gui::Automation second(fx.system);
			fx.log.quietErrors = false;
			CHECK(fx.system.automation() == &first, "one per system: the first stays attached");
			CHECK(fx.log.errors.size() == 1 && fx.log.errors[0] == "Automation: this system already has one attached; "
					"the new one stays detached, hears nothing and gives out no ids",
				"one per system: the second logs an error");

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

	// A NullDevice that keeps the quads drawn at once (renderImmediate), as
	// the cursor and the automation's overlay draw over the GUI, and how
	// many of them came before the GUI's own render().
	struct CountingDevice : NullDevice
	{
		std::vector<gui::QuadInfo> immediate;
		size_t immediateBeforeRender = 0;

		void renderImmediate(const gui::QuadInfo& q, gui::Texture*, bool) override
		{
			immediate.push_back(q);
		}

		void render(const gui::Batches& batches, const gui::Quads& all, size_t num_batches, gui::Size scale) override
		{
			immediateBeforeRender = immediate.size();
			NullDevice::render(batches, all, num_batches, scale);
		}
	};

	// A system as a host runs it, with an automation attached.
	struct HostFixture
	{
		CollectingLog log;
		CountingDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;
		gui::Automation automation;

		/// originalPerViewport: GUI units per unit of the viewport the host's
		/// events are in; 1 as most hosts set it, 0.5 for a viewport twice
		/// the original size.
		explicit HostFixture(float originalPerViewport = 1.f)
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

		~HostFixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}
	};

	// automation/input.xml: a panel Root at 20 20 with a button Btn that
	// counts its clicks in Clicks and its double clicks in Doubles, an edit
	// box, a check box, a scroll pane with a button Far out of its view and
	// a hidden frame window Cover over the button.
	struct InputFixture : HostFixture
	{
		gui::WindowBase* root = nullptr;
		gui::WindowBase* btn = nullptr;
		gui::Label* clicks = nullptr;
		gui::Label* doubles = nullptr;
		gui::Editbox* edit = nullptr;
		gui::Checkbox* check = nullptr;
		gui::ScrollPane* pane = nullptr;
		gui::WindowBase* farButton = nullptr;
		gui::WindowBase* cover = nullptr;

		explicit InputFixture(float originalPerViewport = 1.f)
			: HostFixture(originalPerViewport)
		{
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

	gui::Target forced(gui::WindowBase* wnd)
	{
		gui::Target t = on(wnd);
		t.force = true;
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

	// A forced target skips the checks: the input goes out as a host's
	// would, and the GUI does with it what it does with a host's. A disabled
	// button takes the press and runs no handler; a hidden or covered one is
	// not refused either.
	void test_forced_click_skips_checks()
	{
		InputFixture fx;
		if (!fx.load()) return;

		fx.btn->setEnabled(false);
		// a press, wherever it goes, puts the focus mark away
		fx.system.showFocusMark(true);
		const gui::ActionResult disabled = fx.automation.click(forced(fx.btn));
		const gui::point pointer = fx.system.getCursor().getPosition();
		if (!CHECK(disabled.ok && pointer == gui::point(80.f, 44.f) && !fx.system.isFocusMarkShown(),
				"forced click disabled: the move and the press go out"))
			printf("  ok: %s; error: %s; pointer at %g %g\n", disabled.ok ? "yes" : "no", disabled.error.c_str(),
				static_cast<double>(pointer.x), static_cast<double>(pointer.y));
		CHECK(fx.clicks->getText() == "0", "forced click disabled: the button ignores it");
		fx.btn->setEnabled(true);

		fx.btn->setVisible(false);
		CHECK(fx.automation.click(forced(fx.btn)).ok && fx.clicks->getText() == "0",
			"forced click hidden: not refused, and a hidden button takes no click");
		fx.btn->setVisible(true);

		fx.cover->setVisible(true);
		// a movable frame window takes the mouse capture while it is pressed
		const bool moved = fx.automation.move(forced(fx.btn)).ok;
		fx.automation.buttonDown(gui::button_left);
		const bool coverPressed = fx.system.getCaptureWindow() == fx.cover;
		fx.automation.buttonUp(gui::button_left);
		CHECK(moved && coverPressed && fx.clicks->getText() == "0",
			"forced move covered: not refused, and a press there goes to the cover");
		CHECK(fx.automation.click(forced(fx.btn)).ok && fx.clicks->getText() == "0",
			"forced click covered: not refused, and the button under the cover gets no click");
		fx.cover->setVisible(false);

		CHECK(fx.automation.click(forced(fx.farButton)).ok, "forced click out of view: not refused");
		CHECK(fx.automation.click(forced(fx.btn)).ok && fx.clicks->getText() == "1", "forced click: a free button is clicked");
	}

	// A forced target still needs its window: none (what a destroyed
	// window's id gives), or one out of the root window's tree, is refused
	// and sends nothing.
	void test_forced_click_needs_window()
	{
		InputFixture fx;
		if (!fx.load()) return;

		const int id = fx.automation.nodeId(*fx.check);
		destroy(fx.check);
		fx.check = nullptr;
		gui::Target gone;
		gone.window = fx.automation.window(id);
		gone.force = true;
		CHECK(!gone.window, "forced, destroyed: its id gives no window");
		const gui::point before = fx.system.getCursor().getPosition();
		expectError(fx.automation.click(gone), "a forced target has no window", "forced, destroyed: a click is refused");
		expectError(fx.automation.touch(1, gui::touch_moved, gone), "a forced target has no window",
			"forced, destroyed: so is a finger that moves");
		CHECK(fx.system.getCursor().getPosition() == before, "forced, destroyed: the pointer stays where it was");

		// out of the tree, kept alive here
		const gui::window_ptr kept = fx.btn->ptr();
		fx.root->remove(kept);
		expectError(fx.automation.click(forced(fx.btn)), "Btn is not in the root window's tree",
			"forced, out of the tree: a click is refused");
		CHECK(fx.clicks->getText() == "0", "forced, out of the tree: nothing was clicked");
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
	// to every 1920 host pixels, so the 1024 pixel viewport holds 426.7
	// units. The pointer goes to the host pixel nearest the point aimed at,
	// never a whole one short of it.
	void test_non_dyadic_scale()
	{
		InputFixture fx(800.f / 1920.f);
		if (!fx.load()) return;
		// half a host pixel, in GUI units
		const gui::Size original = fx.renderer.getOriginalSize();
		const float half = original.width / fx.renderer.getViewportSize().width / 2.f + 1e-3f;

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
		// the second press of a double click, as a host with double clicks
		// of its own sends it
		CHECK(fx.automation.buttonDown(gui::button_left).ok && fx.automation.buttonUp(gui::button_left).ok &&
				fx.automation.buttonDown(gui::button_left, 2).ok && fx.automation.buttonUp(gui::button_left).ok &&
				fx.doubles->getText() == "1",
			"buttons: a press with count 2 is a double click");
		expectError(fx.automation.buttonDown(gui::button_left, 3), "a press is the first or second of a click, not 3",
			"buttons: a press is a click's first or second");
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

	// focus: the focus to a window through System::queryInputFocus, tab
	// stop or not; refused for one that hands it on, a hidden or disabled
	// one, and one out of the root window's tree.
	void test_focus()
	{
		HostFixture fx;
		if (!CHECK(fx.system.loadXml("automation/focus.xml") != nullptr, "loads automation/focus.xml"))
			return;
		gui::WindowBase* root = fx.system.find("Root");
		gui::WindowBase* taker = fx.system.find("Root.Taker");
		gui::WindowBase* passer = fx.system.find("Root.Passer");
		if (!CHECK(root && taker && passer, "focus: the layout has its edit boxes"))
			return;
		gui::Automation& a = fx.automation;
		CHECK(a.focus(*taker).ok && fx.system.getWindowWithFocus() == taker, "focus: the edit box takes it");
		CHECK(a.focus(*taker).ok && fx.system.getWindowWithFocus() == taker, "focus: again, and it keeps it");
		expectError(a.focus(*passer), "Root.Passer did not take the focus", "focus: a window that hands it on");
		CHECK(fx.system.getWindowWithFocus() == taker, "focus: Passer handed it to Taker");

		passer->setVisible(false);
		expectError(a.focus(*passer), "Root.Passer is hidden", "focus: a hidden window");
		passer->setVisible(true);
		root->setEnabled(false);
		expectError(a.focus(*taker), "Root.Taker is disabled", "focus: a window in a disabled panel");
		root->setEnabled(true);

		// out of the tree, kept alive here
		const gui::window_ptr kept = root->ptr();
		fx.system.getRootWindow().remove(kept);
		expectError(a.focus(*taker), "Root.Taker is hidden", "focus: a window out of the root window's tree");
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

	// one lockstep step, in seconds, as the system's clock adds it up
	const double kStep = static_cast<double>(1.f / 60.f);

	// automation/time.xml: a panel Root with a button Btn whose change of
	// look takes 0.2 s and that counts its clicks in Clicks and its double
	// clicks in Doubles, an edit box Edit whose caret blinks, a button Tip
	// with a tooltip that counts its showings in Tips, and a label Late,
	// hidden, that its own script shows once 0.1 s have ticked.
	struct TimeFixture : HostFixture
	{
		gui::Button* btn = nullptr;
		gui::Label* clicks = nullptr;
		gui::Label* doubles = nullptr;
		gui::Editbox* edit = nullptr;
		gui::WindowBase* tip = nullptr;
		gui::Label* tips = nullptr;
		gui::WindowBase* late = nullptr;

		TimeFixture()
		{
			// a host whose platform reports no double clicks turns the library's timer on
			system.setDoubleClickTime(0.4f);
		}

		bool load()
		{
			if (!CHECK(system.loadXml("automation/time.xml") != nullptr, "loads automation/time.xml"))
				return false;
			btn = dynamic_cast<gui::Button*>(system.find("Root.Btn"));
			clicks = dynamic_cast<gui::Label*>(system.find("Root.Clicks"));
			doubles = dynamic_cast<gui::Label*>(system.find("Root.Doubles"));
			edit = dynamic_cast<gui::Editbox*>(system.find("Root.Edit"));
			tip = system.find("Root.Tip");
			tips = dynamic_cast<gui::Label*>(system.find("Root.Tips"));
			late = system.find("Root.Late");
			// drawn once, the windows know their looks: a change from here on is animated
			system.draw();
			return CHECK(btn && clicks && doubles && edit && tip && tips && late, "the time layout has its windows");
		}

		// one host frame: a tick of the host's delta, then a draw
		void frame(float hostDelta)
		{
			system.tick(hostDelta);
			system.draw();
		}
	};

	// How a wait ended.
	struct WaitRecord
	{
		bool done = false;
		bool ok = false;
		gui::WaitOutcome outcome = gui::WaitOutcome::Held;
		int calls = 0;
		std::string detail;

		gui::WaitDone callback()
		{
			return [this](gui::WaitOutcome how, const std::string& state) {
				done = true;
				ok = how == gui::WaitOutcome::Held;
				outcome = how;
				detail = state;
				++calls;
			};
		}
	};

	gui::WaitCondition condition(gui::WaitCondition::Kind kind, const std::string& selector)
	{
		gui::WaitCondition c;
		c.kind = kind;
		c.selector = selector;
		return c;
	}

	// Host frames until the wait is done, at most limit of them: how many ran.
	int framesUntil(TimeFixture& fx, const WaitRecord& rec, int limit, float hostDelta = 0.016f)
	{
		int frames = 0;
		while (!rec.done && frames < limit)
		{
			fx.frame(hostDelta);
			++frames;
		}
		return frames;
	}

	// In lockstep the host's frames move nothing by themselves: a click runs
	// one step, and the button's transition stands where that step left it.
	void test_lockstep_freezes()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);
		CHECK(fx.automation.timeMode() == gui::TimeMode::Lockstep && fx.automation.timeStep() == 1.f / 60.f
				&& fx.automation.pendingSteps() == 0,
			"lockstep: steps of 1/60 s, none pending");

		const double start = fx.system.getClock();
		const gui::ActionResult clicked = fx.automation.click(on(fx.btn));
		CHECK(clicked.ok && fx.btn->isTransitioning() && fx.automation.pendingSteps() == 1,
			"lockstep: a click starts the button's transition and runs one step");
		fx.frame(0.016f);
		const float weight = fx.btn->shownWeight();
		CHECK(fx.automation.pendingSteps() == 0 && fx.system.getClock() - start == kStep,
			"lockstep: the next frame runs the step");

		for (int i = 0; i < 1000; ++i)
			fx.frame(0.016f);
		if (!CHECK(fx.btn->isTransitioning() && weight > 0.f && fx.btn->shownWeight() == weight,
				"lockstep: 1000 frames later the transition stands where the step left it"))
			printf("  weight %g after the step, %g now\n", static_cast<double>(weight), static_cast<double>(fx.btn->shownWeight()));
		CHECK(fx.system.getClock() - start == kStep, "lockstep: and the clock has not moved");
	}

	// The tooltip's delay is time too.
	void test_lockstep_tooltip()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);
		CHECK(fx.automation.move(on(fx.tip)).ok, "tooltip: the pointer rests on the button");
		for (int i = 0; i < 1000; ++i)
			fx.frame(0.016f);
		CHECK(fx.tips->getText() == "0", "tooltip: 1000 frames with no steps show no tooltip");
		fx.automation.step(130);
		for (int i = 0; i < 130; ++i)
			fx.frame(0.016f);
		CHECK(fx.tips->getText() == "1", "tooltip: its 2 s delay ran out in steps");
	}

	void test_lockstep_step_exact()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);
		const double start = fx.system.getClock();
		fx.automation.step(12);
		CHECK(fx.automation.pendingSteps() == 12, "step exact: 12 steps pending");

		std::mt19937 random(7);
		std::uniform_real_distribution<float> hostDelta(0.001f, 0.1f);
		for (int i = 0; i < 12; ++i)
			fx.frame(hostDelta(random));
		const double ran = fx.system.getClock() - start;
		if (!CHECK(fx.automation.pendingSteps() == 0 && ran == 12.0 * kStep && fabs(ran - 12.0 / 60.0) < 1e-6,
				"step exact: 12 frames of any length run 12/60 s"))
			printf("  the clock moved %.9f s\n", ran);
		fx.frame(0.05f);
		CHECK(fx.system.getClock() - start == ran, "step exact: with no step left the clock stands");

		// a step that is not above 0 keeps the one there was
		fx.automation.setTimeMode(gui::TimeMode::Lockstep, 0.f);
		CHECK(fx.automation.timeStep() == 1.f / 60.f, "step exact: a step of 0 is not taken");
		fx.automation.setTimeMode(gui::TimeMode::Lockstep, 0.05f);
		fx.automation.step(1);
		fx.frame(0.016f);
		CHECK(fx.automation.timeStep() == 0.05f && fabs(fx.system.getClock() - start - ran - 0.05) < 1e-9,
			"step exact: a step of 0.05 s runs 0.05 s");

		// in real time the clock moves by the host's delta, and step counts frames
		fx.automation.setTimeMode(gui::TimeMode::Real);
		const double before = fx.system.getClock();
		fx.automation.step(2);
		fx.frame(0.03f);
		CHECK(fabs(fx.system.getClock() - before - 0.03) < 1e-6 && fx.automation.pendingSteps() == 1,
			"real time: the host's delta moves the clock, and a step counts a frame");
	}

	// The same commands give the same frame however fast the host runs.
	void test_transition_same_state_every_run()
	{
		const float hostDeltas[2] = { 0.004f, 0.1f };
		const int frames[2] = { 50, 7 };
		float weights[2] = { -1.f, -2.f };
		bool moving[2] = { false, false };
		for (int run = 0; run < 2; ++run)
		{
			TimeFixture fx;
			if (!fx.load()) return;
			fx.automation.setTimeMode(gui::TimeMode::Lockstep);
			fx.automation.click(on(fx.btn));
			fx.automation.step(6);
			for (int i = 0; i < frames[run]; ++i)
				fx.frame(hostDeltas[run]);
			weights[run] = fx.btn->shownWeight();
			moving[run] = fx.btn->isTransitioning();
		}
		if (!CHECK(moving[0] && moving[1] && weights[0] == weights[1],
				"same state: 50 frames of 4 ms and 7 of 100 ms leave the transition at the same point"))
			printf("  weights %g and %g\n", static_cast<double>(weights[0]), static_cast<double>(weights[1]));
	}

	void test_no_double_click_in_lockstep()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);
		CHECK(fx.system.getDoubleClickTime() == 0.f, "no double click: lockstep turns the timer off");

		const gui::ActionResult first = fx.automation.click(on(fx.btn));
		fx.frame(0.016f);
		const gui::ActionResult second = fx.automation.click(on(fx.btn));
		fx.frame(0.016f);
		if (!CHECK(first.ok && second.ok && fx.clicks->getText() == "2" && fx.doubles->getText() == "0",
				"no double click: two clicks a step apart are two clicks"))
			printf("  clicks %s, doubles %s\n", fx.clicks->getText().c_str(), fx.doubles->getText().c_str());
		CHECK(fx.automation.click(on(fx.btn), gui::button_left, 2).ok && fx.doubles->getText() == "1",
			"no double click: a click of count 2 is one");

		// lockstep again keeps the time it saved first
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);
		fx.automation.setTimeMode(gui::TimeMode::Real);
		CHECK(fx.system.getDoubleClickTime() == 0.4f, "no double click: real time puts the timer back");
		fx.automation.click(on(fx.btn));
		fx.automation.click(on(fx.btn));
		CHECK(fx.doubles->getText() == "2", "no double click: and two quick clicks are a double click again");

		// an automation that goes while in lockstep gives the timer back too
		Fixture plain;
		plain.system.setDoubleClickTime(0.4f);
		{
			gui::Automation gone(plain.system);
			gone.setTimeMode(gui::TimeMode::Lockstep);
			CHECK(plain.system.getDoubleClickTime() == 0.f, "no double click: another automation in lockstep");
		}
		CHECK(plain.system.getDoubleClickTime() == 0.4f, "no double click: destroyed, it puts the timer back");
	}

	// In lockstep each input call that goes through runs one step.
	void test_lockstep_input_steps()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		CHECK(fx.automation.click(on(fx.btn)).ok && fx.automation.pendingSteps() == 0, "input steps: none in real time");

		fx.automation.setTimeMode(gui::TimeMode::Lockstep);
		struct Call
		{
			const char* name;
			std::function<gui::ActionResult()> run;
		};
		gui::Automation& a = fx.automation;
		gui::WindowBase* btn = fx.btn;
		const Call calls[] = {
			{ "move", [&] { return a.move(on(btn)); } },
			{ "click", [&] { return a.click(on(btn)); } },
			{ "buttonDown", [&] { return a.buttonDown(gui::button_left); } },
			{ "buttonUp", [&] { return a.buttonUp(gui::button_left); } },
			{ "wheel", [&] { return a.wheel(-1); } },
			{ "key", [&] { return a.key(gui::EventArgs::K_TAB); } },
			{ "keyDown", [&] { return a.keyDown(gui::EventArgs::K_SHIFT); } },
			{ "keyUp", [&] { return a.keyUp(gui::EventArgs::K_SHIFT); } },
			{ "text", [&] { return a.text("a"); } },
			{ "compose", [&] { return a.compose(""); } },
			{ "touch began", [&] { return a.touch(1, gui::touch_began, on(btn)); } },
			{ "touch ended", [&] { return a.touch(1, gui::touch_ended, on(btn)); } },
			{ "navigate", [&] { return a.navigate(gui::nav_down); } },
			{ "focus", [&] { return a.focus(*btn); } },
		};
		for (const Call& call : calls)
		{
			const unsigned before = a.pendingSteps();
			const gui::ActionResult result = call.run();
			if (!CHECK(result.ok && a.pendingSteps() == before + 1, (std::string("input steps: ") + call.name + " runs one").c_str()))
				printf("  error: %s; steps %u, then %u\n", result.error.c_str(), before, a.pendingSteps());
		}

		const unsigned before = a.pendingSteps();
		fx.btn->setVisible(false);
		CHECK(!a.click(on(fx.btn)).ok && !a.buttonDown(7).ok && a.pendingSteps() == before,
			"input steps: a refused call runs none");
	}

	// A step batch: the input calls made while one lives run one step
	// between them, when the outermost scope ends, and none when none went
	// through. A DevTools input event (the modifier keys around it, the
	// move before a press) is one batch.
	void test_step_batch()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		gui::Automation& a = fx.automation;
		a.setTimeMode(gui::TimeMode::Lockstep);
		uint64_t asked = a.stepsAsked();
		{
			gui::Automation::StepBatch outer(a);
			{
				gui::Automation::StepBatch inner(a);
				CHECK(a.keyDown(gui::EventArgs::K_SHIFT).ok && a.click(on(fx.btn)).ok, "step batch: the calls go through");
			}
			CHECK(a.stepsAsked() == asked, "step batch: an inner scope that ends runs none");
			a.keyUp(gui::EventArgs::K_SHIFT);
			CHECK(a.stepsAsked() == asked && a.pendingSteps() == 0, "step batch: none while the outer scope lives");
		}
		CHECK(a.stepsAsked() == asked + 1 && a.pendingSteps() == 1, "step batch: one step when the outer scope ends");
		CHECK(a.click(on(fx.btn)).ok && a.stepsAsked() == asked + 2, "step batch: a call after the scope runs its own step");

		asked = a.stepsAsked();
		fx.btn->setVisible(false);
		{
			gui::Automation::StepBatch batch(a);
			CHECK(!a.click(on(fx.btn)).ok, "step batch: a refused call");
		}
		CHECK(a.stepsAsked() == asked, "step batch: none when no call went through");
		{
			gui::Automation::StepBatch batch(a);
		}
		CHECK(a.stepsAsked() == asked, "step batch: none for an empty scope");
		fx.btn->setVisible(true);

		a.setTimeMode(gui::TimeMode::Real);
		{
			gui::Automation::StepBatch batch(a);
			a.click(on(fx.btn));
		}
		CHECK(a.stepsAsked() == asked, "step batch: none in real time");
	}

	// The steps asked for and the steps run, counted: a client that asked
	// for steps knows they ran once stepsRun() reaches what stepsAsked()
	// said after it asked. A wait's own steps count in neither.
	void test_steps_counted()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		gui::Automation& a = fx.automation;
		CHECK(a.stepsAsked() == 0 && a.stepsRun() == 0, "steps counted: none at first");

		a.setTimeMode(gui::TimeMode::Lockstep);
		a.step(3);
		CHECK(a.click(on(fx.btn)).ok, "steps counted: a click in lockstep");
		const uint64_t asked = a.stepsAsked();
		CHECK(asked == 4 && a.stepsRun() == 0, "steps counted: step(3) and a click ask for 4");
		fx.frame(0.016f);
		CHECK(a.stepsRun() == 1, "steps counted: a frame runs one");
		for (int i = 0; i < 10; ++i)
			fx.frame(0.016f);
		CHECK(a.stepsRun() == asked && a.stepsAsked() == asked, "steps counted: all ran, and no more");

		// a wait steps by itself in lockstep, and counts in neither
		WaitRecord rec;
		CHECK(a.wait(condition(gui::WaitCondition::Attached, "#Nope"), 5, rec.callback()) > 0, "steps counted: a wait starts");
		const double clock = fx.system.getClock();
		while (!rec.done && fx.system.getClock() - clock < 1.0)
			fx.frame(0.016f);
		CHECK(rec.done && fx.system.getClock() > clock && a.stepsAsked() == asked && a.stepsRun() == asked,
			"steps counted: the wait's steps are not counted");

		// in real time step() counts host frames: they count too
		a.setTimeMode(gui::TimeMode::Real);
		a.step(2);
		fx.frame(0.016f);
		fx.frame(0.016f);
		CHECK(a.stepsAsked() == asked + 2 && a.stepsRun() == asked + 2, "steps counted: real-time steps count");
	}

	// Steps taken back (their asker is gone) never run: the clock moves by
	// the others alone, and the counts drop as though they were never asked.
	void test_withdraw_steps()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		gui::Automation& a = fx.automation;
		a.setTimeMode(gui::TimeMode::Lockstep);
		const double start = fx.system.getClock();
		a.step(5);
		fx.frame(0.016f);
		fx.frame(0.016f);
		CHECK(a.stepsRun() == 2 && a.pendingSteps() == 3, "withdraw: two of five steps ran");

		CHECK(a.withdrawSteps(2) == 2 && a.pendingSteps() == 1 && a.stepsAsked() == 3 && a.stepsRun() == 2,
			"withdraw: two taken back, one left, three asked for in all");
		for (int i = 0; i < 4; ++i)
			fx.frame(0.016f);
		CHECK(a.pendingSteps() == 0 && a.stepsRun() == 3 && a.stepsAsked() == 3 && fabs(fx.system.getClock() - start - 3 * kStep) < 1e-9,
			"withdraw: three steps ran in all");

		a.step(2);
		CHECK(a.withdrawSteps(5) == 2 && a.pendingSteps() == 0 && a.stepsAsked() == 3, "withdraw: no more than are pending");
		CHECK(a.withdrawSteps(1) == 0 && a.stepsAsked() == 3, "withdraw: none pending, none taken");
	}

	// Every kind of condition, met.
	void test_wait_kinds()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.tip->setEnabled(false);
		fx.edit->setInputFocus(true);
		// Late stays hidden here
		fx.late->stopTick();
		// in real time: the frame drawn starts their changes of look, a second ends them
		fx.frame(0.f);
		fx.frame(1.f);
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);

		struct Case
		{
			gui::WaitCondition cond;
			std::string detail;
			WaitRecord rec;
		};
		gui::WaitCondition text = condition(gui::WaitCondition::PropertyEquals, "#Clicks");
		text.property = "Text";
		text.value = "0";
		Case cases[] = {
			{ condition(gui::WaitCondition::Attached, "#Btn"), "Root.Btn: visible, enabled", {} },
			{ condition(gui::WaitCondition::Detached, "#Nope"), "#Nope: matches nothing", {} },
			{ condition(gui::WaitCondition::Visible, "Button#Btn"), "Root.Btn: visible, enabled", {} },
			{ condition(gui::WaitCondition::Hidden, "#Late"), "Root.Late: hidden, enabled", {} },
			{ condition(gui::WaitCondition::Hidden, "#Nope"), "#Nope: matches nothing", {} },
			{ condition(gui::WaitCondition::Enabled, "#Btn"), "Root.Btn: visible, enabled", {} },
			{ condition(gui::WaitCondition::Disabled, "#Tip"), "Root.Tip: visible, disabled", {} },
			{ condition(gui::WaitCondition::Focused, "Editbox"), "Root.Edit: visible, enabled, focused", {} },
			{ text, "Root.Clicks: visible, enabled, Text = \"0\"", {} },
			{ condition(gui::WaitCondition::Idle, ""), "idle", {} },
		};
		// two frames for Idle: it waits for a frame drawn after it began
		for (Case& c : cases)
			CHECK(fx.automation.wait(c.cond, c.cond.kind == gui::WaitCondition::Idle ? 2 : 1, c.rec.callback()) > 0,
				"wait kinds: a wait starts");
		CHECK(fx.automation.pendingSteps() == 1, "wait kinds: the waits keep one step pending");
		fx.frame(0.016f);
		fx.frame(0.016f);
		for (const Case& c : cases)
		{
			if (!CHECK(c.rec.done && c.rec.ok && c.rec.calls == 1 && c.rec.detail == c.detail,
					("wait kinds: " + c.detail).c_str()))
				printf("  done %d, ok %d, detail: %s\n", c.rec.done, c.rec.ok, c.rec.detail.c_str());
		}
		CHECK(fx.automation.pendingSteps() == 0 && fx.system.getClock() == 1.0 + 2 * kStep,
			"wait kinds: they took a step, and Idle another");
	}

	void test_wait_visible_completes()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		if (!CHECK(!fx.late->getVisible(), "wait visible: Late starts hidden")) return;
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);

		WaitRecord rec;
		const int id = fx.automation.wait(condition(gui::WaitCondition::Visible, "#Late"), 30, rec.callback());
		CHECK(id > 0 && !rec.done && fx.automation.pendingSteps() == 1, "wait visible: it waits, with a step pending");
		// the host's frames are short, but each one runs a step of 1/60 s
		const int frames = framesUntil(fx, rec, 30, 0.001f);
		if (!CHECK(rec.done && rec.ok && rec.calls == 1 && frames >= 6 && frames <= 7,
				"wait visible: done once the script showed Late after 0.1 s, within 7 steps"))
			printf("  done %d, ok %d after %d frames: %s\n", rec.done, rec.ok, frames, rec.detail.c_str());
		CHECK(rec.detail == "Root.Late: visible, enabled", "wait visible: the detail is what it saw");
		CHECK(fx.late->getVisible() && fx.system.getClock() == frames * kStep, "wait visible: every frame was one step");
		fx.frame(0.016f);
		CHECK(fx.automation.pendingSteps() == 0 && fx.system.getClock() == frames * kStep, "wait visible: then time stands");
	}

	void test_wait_times_out_with_state()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.btn->setEnabled(false);
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);

		WaitRecord rec;
		fx.automation.wait(condition(gui::WaitCondition::Enabled, "#Btn"), 5, rec.callback());
		const int frames = framesUntil(fx, rec, 20);
		if (!CHECK(rec.done && !rec.ok && rec.calls == 1 && frames == 5 && rec.detail == "Root.Btn: visible, disabled",
				"timeout: after 5 frames, with the state last seen"))
			printf("  done %d, ok %d after %d frames: %s\n", rec.done, rec.ok, frames, rec.detail.c_str());

		WaitRecord nothing;
		fx.automation.wait(condition(gui::WaitCondition::Visible, "#Nope"), 3, nothing.callback());
		framesUntil(fx, nothing, 20);
		CHECK(nothing.done && nothing.outcome == gui::WaitOutcome::TimedOut && nothing.detail == "#Nope: matches nothing",
			"timeout: a selector that never matched says so");

		gui::WaitCondition text = condition(gui::WaitCondition::PropertyEquals, "#Clicks");
		text.property = "Text";
		text.value = "5";
		WaitRecord other;
		fx.automation.wait(text, 2, other.callback());
		framesUntil(fx, other, 20);
		CHECK(other.done && !other.ok && other.detail == "Root.Clicks: visible, enabled, Text = \"0\"",
			"timeout: a property's text other than the one waited for");

		// the name in any letter case, as the props registry spells it in the state
		text.property = "tEXT";
		WaitRecord anyCase;
		fx.automation.wait(text, 2, anyCase.callback());
		framesUntil(fx, anyCase, 20);
		if (!CHECK(anyCase.done && !anyCase.ok && anyCase.detail == "Root.Clicks: visible, enabled, Text = \"0\"",
				"timeout: a property named in another letter case"))
			printf("  detail: %s\n", anyCase.detail.c_str());

		text.property = "Nope";
		WaitRecord missing;
		fx.automation.wait(text, 2, missing.callback());
		framesUntil(fx, missing, 20);
		CHECK(missing.done && !missing.ok && missing.detail == "Root.Clicks: visible, enabled, no property Nope",
			"timeout: a property the window does not have");
	}

	// A wait names no window, only a selector: a window destroyed while it
	// waits is simply not found again.
	void test_wait_target_destroyed()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.btn->setEnabled(false);
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);

		WaitRecord enabled, detached;
		fx.automation.wait(condition(gui::WaitCondition::Enabled, "#Btn"), 10, enabled.callback());
		fx.automation.wait(condition(gui::WaitCondition::Detached, "#Btn"), 10, detached.callback());
		fx.frame(0.016f);
		CHECK(!enabled.done && !detached.done, "destroyed: both waits see the disabled button");

		destroy(fx.btn);
		fx.btn = nullptr;
		const int frames = framesUntil(fx, enabled, 20);
		CHECK(detached.done && detached.ok && detached.detail == "#Btn: no longer exists",
			"destroyed: a Detached wait is done");
		if (!CHECK(enabled.done && !enabled.ok && enabled.detail == "#Btn: no longer exists" && frames == 9,
				"destroyed: the Enabled wait waits out its frames, then says the button is gone"))
			printf("  done %d, ok %d after %d more frames: %s\n", enabled.done, enabled.ok, frames, enabled.detail.c_str());

		// a window that comes back under the selector is found afresh
		fx.tip->setEnabled(false);
		WaitRecord back;
		fx.automation.wait(condition(gui::WaitCondition::Enabled, "#Tip"), 10, back.callback());
		fx.frame(0.016f);
		destroy(fx.tip);
		fx.tip = nullptr;
		fx.frame(0.016f);
		CHECK(!back.done, "destroyed: a wait for a window that went keeps waiting");
		CHECK(fx.system.createWindow(fx.system.find("Root"), "Tip", "Button") != nullptr, "destroyed: a new Tip is made");
		fx.frame(0.016f);
		CHECK(back.done && back.ok && back.detail == "Root.Tip: visible, enabled", "destroyed: and the wait finds the new one");

		// a window there when the wait began, gone before its first check
		WaitRecord early;
		fx.automation.wait(condition(gui::WaitCondition::Visible, "#Late"), 1, early.callback());
		destroy(fx.late);
		fx.late = nullptr;
		fx.frame(0.016f);
		if (!CHECK(early.done && !early.ok && early.detail == "#Late: no longer exists",
				"destroyed: a window gone before the first check no longer exists"))
			printf("  done %d, ok %d: %s\n", early.done, early.ok, early.detail.c_str());
	}

	// Only the attached automation's ticks run: a detached one refuses
	// waits and steps rather than take them and never end them.
	void test_detached_refuses_waits_and_steps()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.log.quietErrors = true;
		gui::Automation second(fx.system);
		fx.log.quietErrors = false;
		CHECK(fx.log.errors.size() == 1, "detached waits: the second automation stays detached");
		fx.log.errors.clear();

		const std::string notAttached = "this automation is not attached to its system";
		WaitRecord rec;
		const int id = second.wait(condition(gui::WaitCondition::Attached, "#Btn"), 10, rec.callback());
		if (!CHECK(id == 0 && rec.done && !rec.ok && rec.calls == 1 && rec.detail == notAttached,
				"detached waits: a wait is refused at once"))
			printf("  id %d, done %d: %s\n", id, rec.done, rec.detail.c_str());
		second.step(5);
		CHECK(second.pendingSteps() == 0, "detached waits: steps are not taken");

		// the same for one whose place was taken away
		fx.system.attachAutomation(nullptr);
		WaitRecord gone;
		CHECK(fx.automation.wait(condition(gui::WaitCondition::Idle, ""), 10, gone.callback()) == 0
				&& gone.done && gone.outcome == gui::WaitOutcome::Failed && gone.detail == notAttached,
			"detached waits: refused by one detached from its system");
		fx.automation.step(5);
		CHECK(fx.automation.pendingSteps() == 0, "detached waits: and its steps too");
		fx.system.attachAutomation(&fx.automation);
	}

	void test_wait_refused_and_cancelled()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);

		// a wait that cannot run ends before wait() returns
		WaitRecord bad;
		const int badId = fx.automation.wait(condition(gui::WaitCondition::Attached, "#"), 10, bad.callback());
		if (!CHECK(badId == 0 && bad.done && bad.outcome == gui::WaitOutcome::Failed && bad.detail.compare(0, 10, "#: column ") == 0,
				"refused: a selector that does not parse"))
			printf("  id %d: %s\n", badId, bad.detail.c_str());
		CHECK(fx.automation.pendingSteps() == 0, "refused: it keeps no step pending");

		// a cancelled wait is never heard of again, and time stands without it
		WaitRecord cancelled;
		const int id = fx.automation.wait(condition(gui::WaitCondition::Visible, "#Late"), 30, cancelled.callback());
		fx.frame(0.016f);
		fx.automation.cancelWait(id);
		CHECK(fx.automation.pendingSteps() == 0, "cancelled: no step pending");
		for (int i = 0; i < 20; ++i)
			fx.frame(0.016f);
		CHECK(!cancelled.done && fx.system.getClock() == kStep, "cancelled: not called, and the clock stood");
		fx.automation.cancelWait(id);
		fx.automation.cancelWait(12345);

		// a done may start a wait, cancel one and step
		WaitRecord first, second, third;
		int thirdId = 0;
		fx.automation.wait(condition(gui::WaitCondition::Attached, "#Btn"), 5, [&](gui::WaitOutcome outcome, const std::string& detail) {
			first.callback()(outcome, detail);
			fx.automation.cancelWait(thirdId);
			fx.automation.wait(condition(gui::WaitCondition::Attached, "#Tip"), 5, second.callback());
			fx.automation.step(3);
		});
		thirdId = fx.automation.wait(condition(gui::WaitCondition::Attached, "#Btn"), 5, third.callback());
		fx.frame(0.016f);
		CHECK(first.done && first.ok && !third.done && !second.done && fx.automation.pendingSteps() == 3,
			"re-entry: the first done cancelled the third, started the second and asked for 3 steps");
		fx.frame(0.016f);
		CHECK(second.done && second.ok && !third.done && fx.automation.pendingSteps() == 2,
			"re-entry: the second is done on the next frame");
	}

	gui::WaitCondition luaCondition(const std::string& lua)
	{
		gui::WaitCondition c;
		c.kind = gui::WaitCondition::LuaTruthy;
		c.lua = lua;
		return c;
	}

	// A Lua wait holds once its expression is truthy (not nil, not false).
	// One that fails as it runs, or runs too long, ends the wait at once.
	void test_wait_lua()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);

		WaitRecord truthy;
		const std::string clicked = "gui:find('Root.Clicks').text == '0'";
		CHECK(fx.automation.wait(luaCondition(clicked), 5, truthy.callback()) > 0, "lua wait: starts");
		fx.frame(0.016f);
		if (!CHECK(truthy.done && truthy.ok && truthy.detail == clicked + ": true", "lua wait: truthy at the first check"))
			printf("  done %d, ok %d: %s\n", truthy.done, truthy.ok, truthy.detail.c_str());

		// falsy (nil) for two frames, then truthy
		WaitRecord later;
		fx.automation.wait(luaCondition("WaitReady"), 10, later.callback());
		fx.frame(0.016f);
		fx.frame(0.016f);
		CHECK(!later.done && fx.automation.pendingSteps() == 1, "lua wait: nil holds nothing, and the wait goes on");
		if (!CHECK(fx.system.getScriptSystem().ExecuteString("WaitReady = 'yes'", "wait_ready"), "lua wait: a script sets it"))
			printf("  %s\n", fx.system.getScriptSystem().GetLastError().c_str());
		fx.frame(0.016f);
		if (!CHECK(later.done && later.ok && later.detail == "WaitReady: yes", "lua wait: truthy once a script set it"))
			printf("  done %d, ok %d: %s\n", later.done, later.ok, later.detail.c_str());

		// false to the end
		WaitRecord never;
		fx.automation.wait(luaCondition("1 > 2"), 3, never.callback());
		const int frames = framesUntil(fx, never, 10);
		if (!CHECK(never.done && never.outcome == gui::WaitOutcome::TimedOut && frames == 3 && never.detail == "1 > 2: false",
				"lua wait: false until it times out"))
			printf("  done %d after %d frames, ok %d: %s\n", never.done, frames, never.ok, never.detail.c_str());

		// an error ends it at once, with the error
		WaitRecord broken;
		fx.automation.wait(luaCondition("nil + 1"), 30, broken.callback());
		fx.frame(0.016f);
		if (!CHECK(broken.done && broken.outcome == gui::WaitOutcome::Failed && broken.detail.compare(0, 9, "nil + 1: ") == 0
				&& broken.detail.find("attempt to perform arithmetic") != std::string::npos,
				"lua wait: an error fails it at once"))
			printf("  done %d, ok %d: %s\n", broken.done, broken.ok, broken.detail.c_str());

		// so does a check that runs too long
		WaitRecord runaway;
		fx.automation.wait(luaCondition("(function() while true do end end)()"), 30, runaway.callback());
		fx.frame(0.016f);
		if (!CHECK(runaway.done && runaway.outcome == gui::WaitOutcome::Failed && runaway.detail.find("took longer than 0.1 s") != std::string::npos,
				"lua wait: a check past its time fails it at once"))
			printf("  done %d, ok %d: %s\n", runaway.done, runaway.ok, runaway.detail.c_str());

		// an error whose text reads like a value is still a failure
		WaitRecord nilError;
		fx.automation.wait(luaCondition("error('nil', 0)"), 30, nilError.callback());
		fx.frame(0.016f);
		if (!CHECK(nilError.done && nilError.outcome == gui::WaitOutcome::Failed && nilError.detail == "error('nil', 0): nil",
				"lua wait: an error with the text nil fails it at once"))
			printf("  done %d, ok %d: %s\n", nilError.done, nilError.ok, nilError.detail.c_str());
		CHECK(fx.automation.pendingSteps() == 0, "lua wait: none left pending");
	}

	// A Lua wait's check may reach host code that cancels the wait (a print
	// listener here) while the check runs: its done is never called, and
	// the wait is gone. One cancelled before its turn is not checked.
	void test_wait_lua_cancelled_while_checked()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.log.quiet = true;
		fx.system.getScriptSystem().setPrintEcho(false);
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);

		WaitRecord cancelled, later;
		int cancelledId = 0, laterId = 0, prints = 0;
		fx.automation.addPrintListener([&](const std::string& text) {
			++prints;
			if (text == "cancel")
			{
				fx.automation.cancelWait(cancelledId);
				fx.automation.cancelWait(laterId);
			}
		});
		// truthy: a check that went on with the wait would call its done
		cancelledId = fx.automation.wait(luaCondition("(function() print('cancel') return true end)()"), 5,
			cancelled.callback());
		laterId = fx.automation.wait(luaCondition("(function() print('later') return true end)()"), 5, later.callback());
		fx.frame(0.016f);
		if (!CHECK(prints == 1 && !cancelled.done && cancelled.calls == 0 && !later.done,
				"lua wait cancelled while checked: no done for it, and the other cancelled one never checked"))
			printf("  prints %d, done %d (calls %d): %s; later done %d\n", prints, cancelled.done, cancelled.calls,
				cancelled.detail.c_str(), later.done);
		CHECK(fx.automation.pendingSteps() == 0, "lua wait cancelled while checked: none left pending");
		fx.frame(0.016f);
		CHECK(prints == 1 && cancelled.calls == 0 && later.calls == 0, "lua wait cancelled while checked: never checked again");
	}

	// ScriptSystem::Evaluate tells a window by its type and path; a
	// runaway evaluation leaves the GUI and its handlers running.
	void test_evaluate_window()
	{
		HostFixture fx;
		if (!CHECK(fx.system.loadXml("automation/selectors.xml") != nullptr, "loads automation/selectors.xml"))
			return;
		gui::ScriptSystem& scripts = fx.system.getScriptSystem();
		const gui::EvalResult ok = scripts.Evaluate("gui:find('Left.Ok')", "console");
		if (!CHECK(ok.ok && ok.type == "userdata" && ok.text == "Button Left.Ok", "evaluate window: Button Left.Ok"))
			printf("  ok %d, type %s, text \"%s\", error \"%s\"\n", ok.ok, ok.type.c_str(), ok.text.c_str(), ok.error.c_str());
		const gui::EvalResult hint = scripts.Evaluate("gui:find('Hint')", "console");
		CHECK(hint.ok && hint.text == "Label Hint", "evaluate window: a child of the root window, by its name alone");
		const gui::EvalResult none = scripts.Evaluate("gui:find('Left.Nope')", "console");
		CHECK(none.ok && none.type == "nil", "evaluate window: none found is nil");
	}

	void test_evaluate_runaway_keeps_gui()
	{
		InputFixture fx;
		if (!fx.load()) return;
		gui::ScriptSystem& scripts = fx.system.getScriptSystem();
		const gui::EvalResult stopped = scripts.Evaluate("while true do end", "console", 0.2);
		if (!CHECK(!stopped.ok && stopped.error.find("took longer than 0.2 s") != std::string::npos,
				"runaway: stopped after 0.2 s"))
			printf("  ok %d: %s\n", stopped.ok, stopped.error.c_str());
		CHECK(fx.automation.click(on(fx.btn)).ok && fx.clicks->getText() == "1", "runaway: a click still runs the button's handler");
		const gui::EvalResult text = scripts.Evaluate("gui:find('Root.Clicks').text", "console");
		CHECK(text.ok && text.type == "string" && text.text == "1", "runaway: and the console still reads the GUI");
		fx.system.tick(0.016f);
		fx.system.draw();
		fx.system.render();
	}

	// An evaluation inside another (a print listener's here) stops by the
	// outer one's deadline when that comes first, and says so.
	void test_nested_evaluate_keeps_outer_deadline()
	{
		HostFixture fx;
		fx.log.quiet = true;
		gui::ScriptSystem& scripts = fx.system.getScriptSystem();
		scripts.setPrintEcho(false);
		gui::EvalResult inner;
		fx.automation.addPrintListener([&](const std::string&) { inner = scripts.Evaluate("while true do end", "inner", 2.0); });
		const auto started = std::chrono::steady_clock::now();
		scripts.Evaluate("print('go')", "outer", 0.2);
		const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
		if (!CHECK(!inner.ok && inner.error.find("took longer than 0.2 s") != std::string::npos && took < 1.5,
				"nested evaluate: the inner run stops at the outer's 0.2 s, not its own 2 s"))
			printf("  inner ok %d: %s; %g s\n", inner.ok, inner.error.c_str(), took);
		const gui::EvalResult after = scripts.Evaluate("1 + 1", "console");
		CHECK(after.ok && after.text == "2", "nested evaluate: the next run has its own time");
	}

	// A window out of the root window's tree has one path, in the console's
	// text of it and in the automation: from the window with no parent.
	void test_path_outside_root_tree()
	{
		HostFixture fx;
		if (!CHECK(fx.system.loadXml("automation/selectors.xml") != nullptr, "loads automation/selectors.xml"))
			return;
		gui::ScriptSystem& scripts = fx.system.getScriptSystem();
		gui::WindowBase* ok = fx.system.find("Left.Ok");
		gui::WindowBase* left = fx.system.find("Left");
		if (!CHECK(ok && left && scripts.ExecuteString("Kept = gui:find('Left.Ok')", "keep"), "path outside: the button is kept"))
			return;
		// out of the tree, kept alive here
		const gui::window_ptr kept = left->ptr();
		fx.system.getRootWindow().remove(kept);
		const gui::EvalResult told = scripts.Evaluate("Kept", "console");
		if (!CHECK(fx.automation.pathOf(*ok) == "Left.Ok" && told.ok && told.text == "Button Left.Ok",
				"path outside: the console and the automation both say Left.Ok"))
			printf("  pathOf %s, console \"%s\"\n", fx.automation.pathOf(*ok).c_str(), told.text.c_str());
		scripts.ExecuteString("Kept = nil", "unkeep");
	}

	bool has(const std::vector<std::string>& lines, const std::string& line)
	{
		return std::find(lines.begin(), lines.end(), line) != lines.end();
	}

	// print in a layout's script, or in the console, goes to the host's log
	// as a message and to the print listeners, never to the log listeners.
	void test_print_goes_to_log()
	{
		HostFixture fx;
		fx.log.quiet = true;
		fx.system.getScriptSystem().setPrintEcho(false);
		std::vector<std::string> printed, logged;
		const int printId = fx.automation.addPrintListener([&](const std::string& text) { printed.push_back(text); });
		fx.automation.addLogListener([&](gui::log::level, const std::string& message) { logged.push_back(message); });
		if (!CHECK(fx.system.loadXml("automation/print.xml") != nullptr, "loads automation/print.xml")) return;
		CHECK(has(fx.log.messages, "a\t1") && !has(fx.log.warnings, "a\t1"), "print: the host's log has a\\t1 as a message");
		CHECK(printed.size() == 1 && printed[0] == "a\t1", "print: the print listener heard it");
		CHECK(!logged.empty() && !has(logged, "a\t1"), "print: the log listener heard the load, not the print");

		fx.system.getScriptSystem().Evaluate("print('from the console', nil, true)", "console");
		CHECK(printed.size() == 2 && printed[1] == "from the console\tnil\ttrue" && fx.log.messages.back() == printed[1],
			"print: the console's print too");

		fx.automation.removePrintListener(printId);
		fx.system.getScriptSystem().Evaluate("print('unheard')", "console");
		CHECK(printed.size() == 2 && fx.log.messages.back() == "unheard", "print: a removed listener hears no more");
	}

	// Every message the system logs reaches the host's log as before and
	// each log listener as it is.
	void test_log_tee_passes_on()
	{
		HostFixture fx;
		fx.log.quiet = true;
		struct Heard
		{
			gui::log::level level;
			std::string text;
		};
		std::vector<Heard> heard;
		const int id = fx.automation.addLogListener([&](gui::log::level level, const std::string& text) { heard.push_back({ level, text }); });
		CHECK(id > 0, "tee: a listener gets an id");

		fx.system.logEvent(gui::log::warning, "tee: a warning");
		CHECK(heard.size() == 1 && heard[0].level == gui::log::warning && heard[0].text == "tee: a warning"
				&& has(fx.log.warnings, "tee: a warning"),
			"tee: the listener and the host's log both have a warning");
		if (!CHECK(fx.system.getScriptSystem().ExecuteString("log:msg('tee: from a script')", "tee_script"), "tee: a script logs"))
			printf("  %s\n", fx.system.getScriptSystem().GetLastError().c_str());
		CHECK(heard.size() == 2 && heard[1].level == gui::log::message && heard[1].text == "tee: from a script"
				&& has(fx.log.messages, "tee: from a script"),
			"tee: a script's log:msg reaches both");

		// in the order added; another kind's id is not this kind's
		std::vector<int> order;
		const int first = fx.automation.addLogListener([&](gui::log::level, const std::string&) { order.push_back(1); });
		const int second = fx.automation.addLogListener([&](gui::log::level, const std::string&) { order.push_back(2); });
		const int printer = fx.automation.addPrintListener([](const std::string&) {});
		CHECK(first != second && printer != first && printer != second && printer != id, "tee: every id is new");
		fx.automation.removeLogListener(printer);
		fx.system.logEvent(gui::log::message, "tee: ordered");
		CHECK(order.size() == 2 && order[0] == 1 && order[1] == 2, "tee: told in the order added, a print id removes no log listener");

		fx.automation.removeLogListener(id);
		fx.automation.removeLogListener(first);
		fx.automation.removeLogListener(second);
		fx.automation.removeLogListener(12345);
		const size_t before = heard.size();
		fx.log.quietErrors = true;
		fx.system.logEvent(gui::log::error, "tee: after removal");
		fx.log.errors.clear();
		fx.log.quietErrors = false;
		CHECK(heard.size() == before && order.size() == 2, "tee: removed listeners hear no more");

		// one that removes itself while told, one that logs while told
		int selfId = 0, selfCalls = 0, loggerCalls = 0;
		selfId = fx.automation.addLogListener([&](gui::log::level, const std::string&) {
			++selfCalls;
			fx.automation.removeLogListener(selfId);
		});
		fx.automation.addLogListener([&](gui::log::level, const std::string&) {
			++loggerCalls;
			fx.system.logEvent(gui::log::message, "tee: logged by a listener");
		});
		fx.system.logEvent(gui::log::message, "tee: once");
		CHECK(selfCalls == 1 && loggerCalls == 1 && has(fx.log.messages, "tee: logged by a listener"),
			"tee: what a listener logs reaches the host's log, and no listener");
		fx.system.logEvent(gui::log::message, "tee: twice");
		CHECK(selfCalls == 1 && loggerCalls == 2, "tee: one that removed itself is not told again");

		// a detached automation's listeners hear nothing
		fx.system.attachAutomation(nullptr);
		fx.system.logEvent(gui::log::message, "tee: detached");
		CHECK(loggerCalls == 2 && fx.log.messages.back() == "tee: detached", "tee: detached, only the host's log has it");
		fx.system.attachAutomation(&fx.automation);
	}

	// A listener that throws: the exception reaches whoever logged or
	// printed, and the listeners of both kinds hear the next message.
	void test_throwing_listener_keeps_tee()
	{
		HostFixture fx;
		fx.log.quiet = true;
		gui::ScriptSystem& scripts = fx.system.getScriptSystem();
		scripts.setPrintEcho(false);
		std::vector<std::string> logged, printed;
		const int thrower = fx.automation.addLogListener([](gui::log::level, const std::string&) {
			throw std::runtime_error("a listener failed");
		});
		fx.automation.addLogListener([&](gui::log::level, const std::string& message) { logged.push_back(message); });
		fx.automation.addPrintListener([&](const std::string& text) { printed.push_back(text); });

		bool caught = false;
		try
		{
			fx.system.logEvent(gui::log::message, "tee: thrown");
		}
		catch (const std::runtime_error&)
		{
			caught = true;
		}
		CHECK(caught && logged.empty(), "throwing listener: its exception reaches the caller, the next listener is not told");

		fx.automation.removeLogListener(thrower);
		fx.system.logEvent(gui::log::message, "tee: after the throw");
		scripts.Evaluate("print('printed after the throw')", "console");
		if (!CHECK(logged.size() == 1 && logged[0] == "tee: after the throw" && printed.size() == 1
				&& printed[0] == "printed after the throw",
				"throwing listener: log and print listeners hear the next message"))
			printf("  logged %zu, printed %zu\n", logged.size(), printed.size());
	}

	// Idle: no transition runs. A tooltip waiting to show and a blinking
	// caret do not count.
	void test_idle_after_transition()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);
		CHECK(fx.automation.isIdle(), "idle: at rest");

		// The button clicked, until it shows its hover look in full: leaving
		// it then starts its change of look of 0.2 s, the longest here. (Left
		// at once, it would go back the way it came, in no time.)
		WaitRecord settled;
		CHECK(fx.automation.click(on(fx.btn)).ok
				&& fx.automation.wait(condition(gui::WaitCondition::Idle, ""), 60, settled.callback()) > 0,
			"idle: the button clicked");
		framesUntil(fx, settled, 60);
		CHECK(settled.done && settled.ok && !fx.btn->isTransitioning(), "idle: the button shows its hover look in full");

		CHECK(fx.automation.click(on(fx.edit)).ok && fx.automation.move(on(fx.tip)).ok,
			"idle: the edit box clicked, the pointer rests on Tip");
		CHECK(!fx.automation.isIdle() && fx.btn->isTransitioning(), "idle: not while their looks change");

		WaitRecord busy;
		fx.automation.wait(condition(gui::WaitCondition::Idle, ""), 2, busy.callback());
		bool moving = true;
		WaitRecord rec;
		fx.automation.wait(condition(gui::WaitCondition::Idle, ""), 60, [&](gui::WaitOutcome outcome, const std::string& detail) {
			rec.callback()(outcome, detail);
			moving = fx.btn->isTransitioning() || fx.edit->isTransitioning() || fx.tip->isTransitioning();
		});
		const int frames = framesUntil(fx, rec, 60);
		if (!CHECK(busy.done && !busy.ok && busy.detail == "Root.Btn is transitioning",
				"idle: a wait that ran out names a window still changing its look"))
			printf("  detail: %s\n", busy.detail.c_str());
		if (!CHECK(rec.done && rec.ok && rec.detail == "idle" && !moving, "idle: done once no transition runs"))
			printf("  done %d, ok %d after %d frames: %s\n", rec.done, rec.ok, frames, rec.detail.c_str());
		// Btn's 0.2 s runs out in 12 steps of 1/60 s, or 13 where the float
		// steps add up a hair short; the 0.15 s changes of Edit and Tip were
		// over by the 10th
		if (!CHECK(frames >= 12 && frames <= 13, "idle: not before the button's change of look could end"))
			printf("  %d frames\n", frames);
		CHECK(fx.system.getWindowWithFocus() == fx.edit && fx.edit->getCaretBlink() > 0.f,
			"idle: the caret blinks on and did not hold it up");
		CHECK(fx.tips->getText() == "0", "idle: nor did the tooltip still to show");
	}

	// A window turned disabled fades to its disabled look from the next
	// frame drawn: an Idle wait waits for that frame, then for the fade.
	// isIdle() is a snapshot and does not wait.
	void test_idle_waits_for_disabled_fade()
	{
		TimeFixture fx;
		if (!fx.load()) return;
		fx.automation.setTimeMode(gui::TimeMode::Lockstep);
		gui::WindowBase& label = *fx.clicks;
		CHECK(fx.automation.isIdle() && !label.isEnabledFading(), "disabled fade: at rest");

		label.setEnabled(false);
		CHECK(fx.automation.isIdle() && !label.isEnabledFading(), "disabled fade: the snapshot sees no fade before a frame is drawn");
		WaitRecord undrawn;
		fx.automation.wait(condition(gui::WaitCondition::Idle, ""), 1, undrawn.callback());
		bool fading = true;
		WaitRecord rec;
		fx.automation.wait(condition(gui::WaitCondition::Idle, ""), 60, [&](gui::WaitOutcome outcome, const std::string& detail) {
			rec.callback()(outcome, detail);
			fading = label.isEnabledFading();
		});

		// the host ticks first: no frame drawn since the waits began
		fx.system.tick(0.016f);
		CHECK(!rec.done, "disabled fade: the wait is not done on a tick with no frame drawn");
		if (!CHECK(undrawn.done && !undrawn.ok && undrawn.detail == "no frame drawn since the wait began",
				"disabled fade: a wait that ran out then says so"))
			printf("  detail: %s\n", undrawn.detail.c_str());

		// the frame drawn starts the fade
		fx.system.draw();
		CHECK(label.isEnabledFading() && !label.isTransitioning() && !fx.automation.isIdle(),
			"disabled fade: drawn, the label fades, with no state transition");
		WaitRecord busy;
		fx.automation.wait(condition(gui::WaitCondition::Idle, ""), 2, busy.callback());

		const int frames = framesUntil(fx, rec, 60);
		if (!CHECK(busy.done && !busy.ok && busy.detail == "Root.Clicks is fading between enabled and disabled",
				"disabled fade: a wait that ran out meanwhile names the fading label"))
			printf("  detail: %s\n", busy.detail.c_str());
		if (!CHECK(rec.done && rec.ok && !fading && frames >= 8 && frames <= 10,
				"disabled fade: done once the 0.15 s fade has run out in steps"))
			printf("  done %d, ok %d after %d more frames: %s\n", rec.done, rec.ok, frames, rec.detail.c_str());
	}

	// A host that has drawn nothing yet, as a test that only ticks: an
	// Idle wait does not wait for a frame drawn.
	void test_idle_wait_never_drawn()
	{
		HostFixture fx;
		if (!CHECK(fx.system.getDrawCount() == 0, "never drawn: no frame yet")) return;
		WaitRecord rec;
		fx.automation.wait(condition(gui::WaitCondition::Idle, ""), 1, rec.callback());
		fx.system.tick(0.016f);
		if (!CHECK(rec.done && rec.ok && rec.detail == "idle", "never drawn: idle after one tick"))
			printf("  done %d, ok %d: %s\n", rec.done, rec.ok, rec.detail.c_str());
	}

	gui::Rect rectOf(const gui::QuadInfo& q)
	{
		return gui::Rect(q.positions[0].x, q.positions[0].y, q.positions[3].x, q.positions[3].y);
	}

	bool coloured(const gui::QuadInfo& q, const gui::Color& c)
	{
		const unsigned long argb = c.getARGB();
		return q.topLeftCol == argb && q.topRightCol == argb && q.bottomLeftCol == argb && q.bottomRightCol == argb;
	}

	// One host frame drawn: the GUI batched, then rendered.
	void drawFrame(HostFixture& fx)
	{
		fx.device.immediate.clear();
		fx.device.immediateBeforeRender = 0;
		fx.system.draw();
		fx.system.render();
	}

	const gui::Color kFill(1.f, 0.f, 0.f, 0.5f);
	const gui::Color kBorder(0.f, 0.f, 1.f, 1.f);

	// With no highlight set the automation draws nothing: a frame shows
	// what it would show with no automation at all.
	void test_no_highlight_draws_nothing()
	{
		InputFixture fx;
		if (!fx.load()) return;
		fx.system.getCursor().setType("CursorNormal");

		// the cursor's quads alone, with no automation attached
		fx.system.attachAutomation(nullptr);
		drawFrame(fx);
		const size_t cursor = fx.device.immediate.size();
		if (!CHECK(cursor > 0, "no highlight: the cursor draws at once")) return;
		fx.system.attachAutomation(&fx.automation);

		drawFrame(fx);
		CHECK(fx.automation.highlighted() == nullptr && fx.device.immediate.size() == cursor,
			"no highlight: an automation with none set draws nothing more");

		fx.automation.setHighlight(fx.btn, kFill, kBorder);
		fx.automation.clearHighlight();
		drawFrame(fx);
		CHECK(fx.automation.highlighted() == nullptr && fx.device.immediate.size() == cursor,
			"no highlight: nor once one is cleared");

		fx.automation.setPickMode(true, nullptr, nullptr);
		drawFrame(fx);
		CHECK(fx.device.immediate.size() == cursor, "no highlight: nor in pick mode before the pointer moves");
		fx.automation.setPickMode(false, nullptr, nullptr);
	}

	// A highlight fills the window's screen box and outlines it, one unit
	// wide inside the box, over the GUI and under the cursor.
	void test_highlight_draws_box()
	{
		InputFixture fx;
		if (!fx.load()) return;
		fx.automation.setHighlight(fx.btn, kFill, kBorder);
		if (!CHECK(fx.automation.highlighted() == fx.btn, "highlight: the button is highlighted")) return;

		drawFrame(fx);
		const std::vector<gui::QuadInfo>& q = fx.device.immediate;
		const gui::Rect box = fx.automation.screenBox(*fx.btn);
		if (!CHECK(q.size() == 5 && fx.device.immediateBeforeRender == 0,
				"highlight: a fill and four sides, drawn after the GUI"))
		{
			printf("  %zu quads, %zu before the GUI\n", q.size(), fx.device.immediateBeforeRender);
			return;
		}
		CHECK(rectOf(q[0]) == box && coloured(q[0], kFill), "highlight: the fill covers the screen box");
		const float l = box.m_left, t = box.m_top, r = box.m_right, b = box.m_bottom;
		const gui::Rect sides[] = {
			gui::Rect(l, t, r, t + 1.f),
			gui::Rect(l, b - 1.f, r, b),
			gui::Rect(l, t + 1.f, l + 1.f, b - 1.f),
			gui::Rect(r - 1.f, t + 1.f, r, b - 1.f),
		};
		for (size_t i = 0; i < 4; ++i)
		{
			if (!CHECK(rectOf(q[i + 1]) == sides[i] && coloured(q[i + 1], kBorder), "highlight: a side of the outline"))
			{
				const gui::Rect got = rectOf(q[i + 1]);
				printf("  side %zu at %g %g %g %g\n", i, static_cast<double>(got.m_left), static_cast<double>(got.m_top),
					static_cast<double>(got.m_right), static_cast<double>(got.m_bottom));
			}
		}

		// the cursor goes over it
		fx.system.getCursor().setType("CursorNormal");
		drawFrame(fx);
		CHECK(q.size() > 5 && rectOf(q[0]) == box && rectOf(q[5]) != box, "highlight: the cursor is drawn after it");

		// a window not shown has no box on the screen
		fx.system.getCursor().setType("");
		fx.btn->setVisible(false);
		drawFrame(fx);
		CHECK(q.empty() && fx.automation.highlighted() == fx.btn, "highlight: not drawn while its window is hidden");
	}

	bool finite(const gui::QuadInfo& q)
	{
		for (const gui::QuadInfo::vec2& p : q.positions)
		{
			if (!std::isfinite(p.x) || !std::isfinite(p.y))
				return false;
		}
		const gui::Rect& t = q.texPosition;
		return std::isfinite(t.m_left) && std::isfinite(t.m_top) && std::isfinite(t.m_right) && std::isfinite(t.m_bottom);
	}

	// A window with no height or no width has an empty box: nothing is
	// drawn for it, and an empty fill draws nothing at all.
	void test_highlight_empty_box()
	{
		InputFixture fx;
		if (!fx.load()) return;
		fx.renderer.immediateFill(gui::Rect(10.f, 10.f, 50.f, 10.f), kFill);
		fx.renderer.immediateFill(gui::Rect(10.f, 10.f, 10.f, 50.f), kFill);
		CHECK(fx.device.immediate.empty(), "empty box: an empty fill draws nothing");

		const gui::Size sizes[] = { gui::Size(100.f, 0.f), gui::Size(0.f, 28.f) };
		for (const gui::Size& size : sizes)
		{
			fx.btn->setSize(size);
			fx.automation.setHighlight(fx.btn, kFill, kBorder);
			drawFrame(fx);
			bool allFinite = true;
			for (const gui::QuadInfo& q : fx.device.immediate)
				allFinite = allFinite && finite(q);
			if (!CHECK(fx.device.immediate.empty() && allFinite, "empty box: a highlight with no height or width draws nothing"))
				printf("  %g x %g: %zu quads, finite %d\n", static_cast<double>(size.width), static_cast<double>(size.height),
					fx.device.immediate.size(), allFinite);
		}
		fx.automation.clearHighlight();
	}

	// A highlighted window that is destroyed is highlighted no more: the
	// automation keeps no pointer to it.
	void test_highlight_cleared_on_destroy()
	{
		InputFixture fx;
		if (!fx.load()) return;
		fx.automation.setHighlight(fx.btn, kFill, kBorder);
		destroy(fx.btn);
		fx.btn = nullptr;
		CHECK(fx.automation.highlighted() == nullptr, "destroyed highlight: cleared");
		drawFrame(fx);
		CHECK(fx.device.immediate.empty(), "destroyed highlight: nothing drawn");

		// the window hovered in pick mode, the same
		std::vector<gui::WindowBase*> hovered;
		fx.automation.setPickMode(true, [&](gui::WindowBase* w) { hovered.push_back(w); }, nullptr);
		CHECK(fx.automation.move(on(fx.check)).ok && hovered.size() == 1 && hovered[0] == fx.check,
			"destroyed highlight: the check box hovered");
		const gui::point where = fx.system.getCursor().getPosition();
		destroy(fx.check);
		fx.check = nullptr;
		CHECK(fx.automation.highlighted() == nullptr, "destroyed highlight: the hovered window's highlight is cleared");
		// the same point again: what is there now is hovered afresh
		CHECK(fx.automation.move(at(where.x, where.y)).ok && hovered.size() == 2 && hovered[1] == fx.root
				&& fx.automation.highlighted() == fx.root,
			"destroyed highlight: and what is under the pointer now is hovered");
		fx.automation.setPickMode(false, nullptr, nullptr);

		// nor does a detached automation hold one
		fx.automation.setHighlight(fx.edit, kFill, kBorder);
		fx.system.attachAutomation(nullptr);
		CHECK(fx.automation.highlighted() == nullptr, "destroyed highlight: detaching clears it");
		fx.automation.setHighlight(fx.edit, kFill, kBorder);
		CHECK(fx.automation.highlighted() == nullptr, "destroyed highlight: and a detached one sets none");
		fx.system.attachAutomation(&fx.automation);
	}

	// Pick mode: a move highlights the window under the pointer and says
	// so; a left press picks it and goes no further, nor does its release.
	void test_pick_mode_hover_and_pick()
	{
		InputFixture fx;
		if (!fx.load()) return;
		// a press or a release that reached the GUI would move the focus
		if (!CHECK(fx.automation.click(on(fx.edit)).ok && fx.system.getWindowWithFocus() == fx.edit,
				"pick: the edit box has the focus"))
			return;
		std::vector<gui::WindowBase*> hovered, picked;
		fx.automation.setPickMode(true,
			[&](gui::WindowBase* w) { hovered.push_back(w); },
			[&](gui::WindowBase* w) { picked.push_back(w); });
		CHECK(fx.automation.pickMode(), "pick: on");

		CHECK(fx.automation.move(on(fx.btn)).ok && hovered.size() == 1 && hovered[0] == fx.btn
				&& fx.automation.highlighted() == fx.btn,
			"pick: the button hovered is highlighted");
		CHECK(fx.system.getCursor().getPosition() == gui::point(80.f, 44.f), "pick: the move still moves the pointer");
		fx.automation.move(on(fx.btn, 3.f, 3.f));
		CHECK(hovered.size() == 1, "pick: moving over the same window says nothing more");
		fx.automation.move(at(5.f, 5.f));
		CHECK(hovered.size() == 2 && hovered[1] == &fx.system.getRootWindow()
				&& fx.automation.highlighted() == &fx.system.getRootWindow(),
			"pick: over no window, the root window");

		CHECK(fx.automation.click(on(fx.btn)).ok, "pick: the button clicked");
		CHECK(picked.size() == 1 && picked[0] == fx.btn, "pick: the press picks the button");
		CHECK(fx.clicks->getText() == "0" && fx.system.getWindowWithFocus() == fx.edit,
			"pick: neither the press nor its release reaches the GUI");
		CHECK(!fx.automation.pickMode() && fx.automation.highlighted() == nullptr, "pick: pick mode ends, with no highlight left");

		CHECK(fx.automation.click(on(fx.btn)).ok && fx.clicks->getText() == "1" && picked.size() == 1,
			"pick: the next click reaches the button");

		// a picked that highlights what it picked keeps it
		fx.automation.setPickMode(true, nullptr, [&](gui::WindowBase* w) { fx.automation.setHighlight(w, kFill, kBorder); });
		fx.automation.click(on(fx.edit));
		CHECK(!fx.automation.pickMode() && fx.automation.highlighted() == fx.edit, "pick: picked may set a highlight");
		fx.automation.clearHighlight();

		// turned off, it leaves no highlight; other buttons pass through
		fx.automation.setPickMode(true, nullptr, nullptr);
		fx.automation.move(on(fx.btn));
		fx.automation.click(on(fx.btn), gui::button_right);
		CHECK(fx.automation.pickMode() && fx.automation.highlighted() == fx.btn, "pick: a right click picks nothing");
		fx.automation.setPickMode(false, nullptr, nullptr);
		CHECK(!fx.automation.pickMode() && fx.automation.highlighted() == nullptr, "pick: turned off, no highlight left");

		// a release whose press went to the GUI before pick mode began passes
		CHECK(fx.automation.move(on(fx.btn)).ok && fx.automation.buttonDown(gui::button_left).ok, "pick: a press on the button");
		fx.automation.setPickMode(true, nullptr, nullptr);
		fx.automation.buttonUp(gui::button_left);
		CHECK(fx.clicks->getText() == "2", "pick: its release still clicks the button");
		fx.automation.setPickMode(false, nullptr, nullptr);
	}

	// Pick mode turned on again while it is on (a second frontend enters
	// inspect mode) forgets the window hovered: the next move names it to
	// the new callback, even over the same window.
	void test_pick_mode_rearmed_hovers_again()
	{
		InputFixture fx;
		if (!fx.load()) return;
		std::vector<gui::WindowBase*> first, second;
		fx.automation.setPickMode(true, [&](gui::WindowBase* w) { first.push_back(w); }, nullptr);
		fx.automation.move(on(fx.btn));
		CHECK(first.size() == 1 && first[0] == fx.btn, "pick again: the first callback hears the button");
		fx.automation.setPickMode(true, [&](gui::WindowBase* w) { second.push_back(w); }, nullptr);
		fx.automation.move(on(fx.btn, 3.f, 3.f));
		CHECK(second.size() == 1 && second[0] == fx.btn && first.size() == 1 && fx.automation.highlighted() == fx.btn,
			"pick again: a move over the same button names it to the new callback");
		fx.automation.move(on(fx.btn, 4.f, 4.f));
		CHECK(second.size() == 1, "pick again: and then says nothing more over it");
		fx.automation.setPickMode(false, nullptr, nullptr);
	}

	// A host that reports its own double clicks sends press, release,
	// double click, release. When the press picks, none of the four reaches
	// the GUI; a double click after a press of its own passes as before.
	void test_pick_swallows_host_double_click()
	{
		InputFixture fx;
		if (!fx.load()) return;
		if (!CHECK(fx.automation.click(on(fx.edit)).ok && fx.system.getWindowWithFocus() == fx.edit,
				"pick double: the edit box has the focus"))
			return;
		std::vector<gui::WindowBase*> picked;
		fx.automation.setPickMode(true, nullptr, [&](gui::WindowBase* w) { picked.push_back(w); });
		CHECK(fx.automation.click(on(fx.btn), gui::button_left, 2).ok, "pick double: the button double clicked");
		CHECK(picked.size() == 1 && picked[0] == fx.btn, "pick double: the first press picks the button");
		if (!CHECK(fx.clicks->getText() == "0" && fx.doubles->getText() == "0" && fx.system.getWindowWithFocus() == fx.edit,
				"pick double: nothing of the double click reaches the GUI"))
			printf("  clicks %s, doubles %s\n", fx.clicks->getText().c_str(), fx.doubles->getText().c_str());

		CHECK(fx.automation.click(on(fx.btn), gui::button_left, 2).ok && fx.clicks->getText() == "1"
				&& fx.doubles->getText() == "1" && picked.size() == 1,
			"pick double: the next double click reaches the button");

		// a pick, then a press of its own: the double click after that is the
		// GUI's again
		fx.automation.setPickMode(true, nullptr, nullptr);
		fx.automation.click(on(fx.btn));
		fx.automation.click(on(fx.btn));
		gui::event dbclick = {};
		dbclick.type = gui::event_mouse | gui::mouse_dbclick;
		dbclick.mouse.button = gui::button_left;
		fx.system.handle_event(dbclick);
		if (!CHECK(fx.clicks->getText() == "2" && fx.doubles->getText() == "2",
				"pick double: a double click after a later press passes"))
			printf("  clicks %s, doubles %s\n", fx.clicks->getText().c_str(), fx.doubles->getText().c_str());
	}

	// Pick mode hits the GUI point the system puts its pointer on, however
	// the host's units scale to the GUI's.
	void test_pick_on_scaled_host()
	{
		const float scales[] = { 0.5f, 2.f, 800.f / 1920.f };
		for (float scale : scales)
		{
			InputFixture fx(scale);
			if (!fx.load()) return;
			gui::WindowBase* last = nullptr;
			fx.automation.setPickMode(true, [&](gui::WindowBase* w) { last = w; }, nullptr);
			const gui::Rect box = fx.automation.screenBox(*fx.btn);
			int misses = 0;
			// points across the button's left and top edges
			for (int i = -4; i <= 4; ++i)
			{
				const float d = 0.3f * static_cast<float>(i);
				const gui::point points[] = { gui::point(box.m_left + d, box.m_top + 10.f), gui::point(box.m_left + 30.f, box.m_top + d) };
				for (const gui::point& p : points)
				{
					fx.automation.move(at(5.f, 5.f));
					fx.automation.move(at(p.x, p.y));
					gui::WindowBase* under = fx.system.getTargetWindow(fx.system.getCursor().getPosition());
					if (!under)
						under = &fx.system.getRootWindow();
					if (last != under && ++misses == 1)
						printf("  scale %g at %g %g: hovered %s, the system's pointer is over %s\n", static_cast<double>(scale),
							static_cast<double>(p.x), static_cast<double>(p.y), last ? last->getName().c_str() : "nothing",
							under->getName().c_str());
				}
			}
			CHECK(misses == 0, "pick on a scaled host: the window hovered is the one under the system's pointer");
			fx.automation.setPickMode(false, nullptr, nullptr);
		}
	}

	// A fake host that reads back the frame it draws after a capture is
	// asked for, as guitest does after its render.
	struct FakeCapture
	{
		std::vector<gui::Automation::FramePixels> pending;
		size_t overlayQuadsInCapture = 99;

		std::function<void(gui::Automation::FramePixels)> hook()
		{
			return [this](gui::Automation::FramePixels done) { pending.push_back(done); };
		}

		// the frame just drawn, handed to whoever asked
		void readBack(const CountingDevice& device)
		{
			std::vector<gui::Automation::FramePixels> asked;
			asked.swap(pending);
			overlayQuadsInCapture = device.immediate.size();
			const std::vector<unsigned char> red = { 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255 };
			for (const gui::Automation::FramePixels& done : asked)
				done(true, red, 2, 2);
		}
	};

	// A frame captured while a highlight is on shows the GUI without it;
	// the frame after shows it again.
	void test_capture_hides_highlight()
	{
		InputFixture fx;
		if (!fx.load()) return;
		bool called = false;
		CHECK(!fx.automation.captureFrame([&](bool, const std::vector<unsigned char>&, int, int) { called = true; }) && !called,
			"capture: refused with no host capture");

		FakeCapture host;
		fx.automation.setFrameCapture(host.hook());
		fx.automation.setHighlight(fx.btn, kFill, kBorder);
		int calls = 0;
		bool ok = false;
		int width = 0, height = 0;
		size_t bytes = 0;
		if (!CHECK(fx.automation.captureFrame([&](bool success, const std::vector<unsigned char>& rgba, int w, int h) {
				++calls;
				ok = success;
				bytes = rgba.size();
				width = w;
				height = h;
			}) && host.pending.size() == 1 && calls == 0,
			"capture: the host is asked, and nothing is handed back yet"))
			return;

		drawFrame(fx);
		host.readBack(fx.device);
		CHECK(host.overlayQuadsInCapture == 0, "capture: the captured frame has no highlight in it");
		CHECK(calls == 1 && ok && width == 2 && height == 2 && bytes == 16, "capture: done gets the host's pixels");
		CHECK(fx.automation.highlighted() == fx.btn, "capture: the highlight stays set");

		drawFrame(fx);
		CHECK(fx.device.immediate.size() == 5, "capture: the frame after shows the highlight again");

		// a host that calls back twice is heard once
		fx.automation.captureFrame([&](bool, const std::vector<unsigned char>&, int, int) { ++calls; });
		if (!CHECK(host.pending.size() == 1, "capture: asked again")) return;
		gui::Automation::FramePixels kept = host.pending.back();
		drawFrame(fx);
		host.readBack(fx.device);
		kept(true, std::vector<unsigned char>(), 0, 0);
		drawFrame(fx);
		CHECK(calls == 2 && fx.device.immediate.size() == 5, "capture: a second call back is ignored");
		fx.automation.clearHighlight();

		// pick mode's highlight of the window under the pointer, the same
		fx.automation.setPickMode(true, nullptr, nullptr);
		fx.automation.move(on(fx.btn));
		drawFrame(fx);
		if (!CHECK(fx.automation.highlighted() == fx.btn && fx.device.immediate.size() == 5, "capture: pick mode hovers the button"))
			return;
		fx.automation.captureFrame(nullptr);
		drawFrame(fx);
		host.readBack(fx.device);
		CHECK(host.overlayQuadsInCapture == 0, "capture: a frame captured in pick mode has no highlight in it");
		drawFrame(fx);
		CHECK(fx.device.immediate.size() == 5, "capture: and the frame after shows pick mode's again");
		fx.automation.setPickMode(false, nullptr, nullptr);
	}

	// A host that drops a request without calling it back, as one that
	// lets go of its capture does, answers nothing: the highlight shows
	// again all the same.
	void test_capture_dropped_unanswered()
	{
		InputFixture fx;
		if (!fx.load()) return;
		std::shared_ptr<std::vector<gui::Automation::FramePixels>> held = std::make_shared<std::vector<gui::Automation::FramePixels>>();
		std::weak_ptr<std::vector<gui::Automation::FramePixels>> watch = held;
		fx.automation.setFrameCapture([held](gui::Automation::FramePixels done) { held->push_back(done); });
		held.reset();
		fx.automation.setHighlight(fx.btn, kFill, kBorder);

		int calls = 0;
		fx.automation.captureFrame([&](bool, const std::vector<unsigned char>&, int, int) { ++calls; });
		fx.automation.captureFrame([&](bool, const std::vector<unsigned char>&, int, int) { ++calls; });
		drawFrame(fx);
		CHECK(fx.device.immediate.empty(), "dropped capture: no highlight while two are asked for");

		// one dropped by the host, one by letting go of the capture
		if (!CHECK(!watch.expired() && watch.lock()->size() == 2, "dropped capture: the host holds both")) return;
		watch.lock()->pop_back();
		drawFrame(fx);
		CHECK(fx.device.immediate.empty(), "dropped capture: one still pending hides it");
		fx.automation.setFrameCapture(nullptr);
		CHECK(watch.expired(), "dropped capture: the host's capture is gone");
		drawFrame(fx);
		CHECK(fx.device.immediate.size() == 5 && calls == 0, "dropped capture: both dropped, the highlight shows, done not called");
	}

	// A host that calls back after the automation is gone calls nothing.
	void test_capture_outlives_automation()
	{
		Fixture fx;
		if (!fx.load()) return;
		gui::Automation::FramePixels late;
		int calls = 0;
		{
			gui::Automation automation(fx.system);
			automation.setFrameCapture([&](gui::Automation::FramePixels done) { late = done; });
			CHECK(automation.captureFrame([&](bool, const std::vector<unsigned char>&, int, int) { ++calls; }),
				"late capture: asked");
		}
		if (!CHECK(static_cast<bool>(late), "late capture: the host holds the request")) return;
		late(true, std::vector<unsigned char>(4, 0), 1, 1);
		CHECK(calls == 0, "late capture: answered after the automation went, it calls nothing");
	}

	// System::frameVersion counts the frames that changed; a capture that
	// asks for the highlight (a screencast's) keeps it on the screen.
	void test_frame_version_and_overlay_capture()
	{
		InputFixture fx;
		if (!fx.load())
			return;
		fx.system.setDrawCacheMode(gui::System::DrawCacheOn);
		drawFrame(fx);
		drawFrame(fx);
		const uint64_t still = fx.system.frameVersion();
		fx.system.draw();
		fx.system.render();
		fx.system.draw();
		fx.system.render();
		CHECK(fx.system.frameVersion() == still, "frame version: unchanged frames count nothing");

		fx.automation.setHighlight(fx.btn, kFill, kBorder);
		CHECK(fx.system.draw() && fx.system.frameVersion() == still + 1, "frame version: a changed frame counts one");
		fx.system.render();

		FakeCapture host;
		fx.automation.setFrameCapture(host.hook());
		fx.automation.captureFrame(nullptr, true);
		CHECK(!fx.system.draw() && fx.automation.overlayShown(), "overlay capture: the highlight stays, the frame unchanged");
		fx.system.render();
		host.readBack(fx.device);
		CHECK(!fx.system.draw() && fx.system.frameVersion() == still + 1, "overlay capture: done, still unchanged");
		fx.system.render();
	}

	// A host that keeps the last image while System::draw says nothing
	// changed must still show the highlight come and go.
	void test_overlay_changes_the_frame()
	{
		InputFixture fx;
		if (!fx.load()) return;
		fx.system.setDrawCacheMode(gui::System::DrawCacheOn);
		drawFrame(fx);
		drawFrame(fx);
		if (!CHECK(!fx.system.draw(), "overlay change: a frame like the last is unchanged")) return;
		fx.system.render();

		fx.automation.setHighlight(fx.btn, kFill, kBorder);
		CHECK(fx.system.draw(), "overlay change: a highlight set changes the frame");
		fx.system.render();
		CHECK(!fx.system.draw(), "overlay change: drawn, the next frame is unchanged");
		fx.system.render();

		FakeCapture host;
		fx.automation.setFrameCapture(host.hook());
		fx.automation.captureFrame(nullptr);
		CHECK(fx.system.draw(), "overlay change: a capture asked for hides it: a change");
		fx.system.render();
		host.readBack(fx.device);
		CHECK(fx.system.draw(), "overlay change: the capture done shows it again: a change");
		fx.system.render();

		fx.automation.clearHighlight();
		CHECK(fx.system.draw(), "overlay change: a highlight cleared changes the frame");
		fx.system.render();
		CHECK(!fx.system.draw(), "overlay change: then it is unchanged again");
		fx.system.render();
	}

	// An automation that leaves while its highlight is on the screen takes
	// the highlight with it: the next frame is a change, so a host that
	// keeps the last image does not keep the box in it.
	void test_detach_changes_the_frame()
	{
		InputFixture fx;
		if (!fx.load()) return;
		fx.system.setDrawCacheMode(gui::System::DrawCacheOn);
		drawFrame(fx);

		fx.automation.setHighlight(fx.btn, kFill, kBorder);
		drawFrame(fx);
		if (!CHECK(fx.device.immediate.size() == 5 && !fx.system.draw(), "detach: the highlight drawn, and the frame steady"))
			return;
		fx.system.render();
		fx.system.attachAutomation(nullptr);
		CHECK(fx.system.draw(), "detach: the frame after detaching is a change");
		fx.system.render();
		CHECK(!fx.system.draw(), "detach: and the one after that is not");
		fx.system.render();

		// the same when it is destroyed
		{
			gui::Automation other(fx.system);
			other.setHighlight(fx.btn, kFill, kBorder);
			drawFrame(fx);
			if (!CHECK(fx.device.immediate.size() == 5 && !fx.system.draw(), "detach: another one's highlight drawn"))
				return;
			fx.system.render();
		}
		CHECK(fx.system.draw(), "detach: the frame after it is destroyed is a change");
		fx.system.render();
		CHECK(!fx.system.draw(), "detach: and the one after that is not");
		fx.system.render();

		// one that showed nothing changes nothing when it goes
		{
			gui::Automation quiet(fx.system);
			drawFrame(fx);
		}
		CHECK(!fx.system.draw(), "detach: one with no highlight leaves the frame as it was");
		fx.system.render();
		fx.system.attachAutomation(&fx.automation);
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
	test_observer_sees_child_moved();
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
	test_forced_click_skips_checks();
	test_forced_click_needs_window();
	test_scaled_host();
	test_non_dyadic_scale();
	test_touch_ends_on_hidden_window();
	test_no_screen_size();
	test_root_window_target();
	test_keys_and_text();
	test_double_click_count_2();
	test_touch_scrolls();
	test_buttons_wheel_navigate();
	test_focus();
	test_key_names();
	test_lockstep_freezes();
	test_lockstep_tooltip();
	test_lockstep_step_exact();
	test_transition_same_state_every_run();
	test_no_double_click_in_lockstep();
	test_lockstep_input_steps();
	test_step_batch();
	test_steps_counted();
	test_withdraw_steps();
	test_wait_kinds();
	test_wait_visible_completes();
	test_wait_times_out_with_state();
	test_wait_target_destroyed();
	test_wait_refused_and_cancelled();
	test_wait_lua();
	test_wait_lua_cancelled_while_checked();
	test_detached_refuses_waits_and_steps();
	test_idle_after_transition();
	test_idle_waits_for_disabled_fade();
	test_idle_wait_never_drawn();
	test_no_highlight_draws_nothing();
	test_highlight_draws_box();
	test_highlight_empty_box();
	test_highlight_cleared_on_destroy();
	test_pick_mode_hover_and_pick();
	test_pick_mode_rearmed_hovers_again();
	test_pick_swallows_host_double_click();
	test_pick_on_scaled_host();
	test_capture_hides_highlight();
	test_capture_dropped_unanswered();
	test_capture_outlives_automation();
	test_overlay_changes_the_frame();
	test_frame_version_and_overlay_capture();
	test_detach_changes_the_frame();
	test_evaluate_window();
	test_evaluate_runaway_keeps_gui();
	test_nested_evaluate_keeps_outer_deadline();
	test_path_outside_root_tree();
	test_print_goes_to_log();
	test_log_tee_passes_on();
	test_throwing_listener_keeps_tee();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
