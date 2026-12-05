// The automation core: node ids and tree change hooks. Each window gets an
// id the first time automation sees it, stable while it lives and never
// reused; a destroyed window's id resolves to nothing. Tree listeners hear
// every window joining or leaving a parent and every window destroyed. A
// system with no automation attached calls nothing.
// Arguments: the bin/data directory, then the tests/data directory.

#include "guilib.h"
#include "src/automation.h"
#include "test_support.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;
	std::string g_testRoot;

	// bin/data, with the layouts under automation/ read from tests/data
	struct TestDataFilesystem : DiskFilesystem
	{
		using DiskFilesystem::DiskFilesystem;

		std::string load_text(const std::string& filename) override
		{
			if (filename.compare(0, 11, "automation/") == 0)
			{
				std::string out;
				FILE* fp = fopen((g_testRoot + filename).c_str(), "rb");
				if (!fp) return out;
				char buffer[4096];
				size_t n;
				while ((n = fread(buffer, 1, sizeof(buffer), fp)) > 0)
					out.append(buffer, n);
				fclose(fp);
				return out;
			}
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
		gui::WindowBase& root;
		gui::WindowBase* button = nullptr;
		gui::WindowBase* label = nullptr;
		gui::WindowBase* panel = nullptr;
		gui::WindowBase* edit = nullptr;

		Fixture()
			: fs(std::make_shared<TestDataFilesystem>(g_root))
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
	test_detached_system_calls_nothing();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
