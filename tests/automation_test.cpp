// The automation core: node ids and tree change hooks. Each window gets an
// id the first time automation sees it, stable while it lives and never
// reused; a destroyed window's id resolves to nothing. Tree listeners hear
// every window joining or leaving a parent and every window destroyed. A
// system with no automation attached calls nothing, and takes one only.
// Arguments: the bin/data directory, then the tests/data directory.

#include "guilib.h"
#include "src/automation.h"
#include "test_support.h"

#include <algorithm>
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

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
