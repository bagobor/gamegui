// Layouts: the size grammar and its parsers, then window trees loaded from
// bin/data/guitest/layout and solved on the null device. Argument: the
// bin/data directory.

#include "guilib.h"
#include "src/eventtypes.h"
#include "src/layout.h"
#include "src/utils.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string label(const char* what, const std::string& input)
	{
		return std::string(what) + " \"" + input + "\"";
	}

	void parsesTo(const std::string& input, gui::SizeRule::Kind kind, float value, float mn, float mx)
	{
		gui::SizeRule r;
		bool ok = gui::StringToSizeRule(input, r);
		CHECK(ok, label("parses", input).c_str());
		if (!ok)
			return;
		bool same = r.kind == kind && r.value == value && r.min == mn && r.max == mx;
		if (!same)
			printf("  \"%s\": kind %d value %g min %g max %g\n", input.c_str(), (int)r.kind, r.value, r.min, r.max);
		CHECK(same, label("value of", input).c_str());

		// Round trip through the string form.
		gui::SizeRule back;
		std::string text = gui::SizeRuleToString(r);
		CHECK(gui::StringToSizeRule(text, back) && back == r, label("round trip of", input).c_str());
	}

	void rejects(const std::string& input)
	{
		gui::SizeRule r;
		r.kind = gui::SizeRule::Grow;
		r.value = 3.f;
		r.min = 4.f;
		r.max = 5.f;
		const gui::SizeRule before = r;
		CHECK(!gui::StringToSizeRule(input, r), label("rejects", input).c_str());
		CHECK(r == before, label("leaves the rule alone on", input).c_str());
	}

	void test_parsers()
	{
		using K = gui::SizeRule;
		parsesTo("120", K::Fixed, 120.f, 0.f, 0.f);
		parsesTo("fixed 40", K::Fixed, 40.f, 0.f, 0.f);
		parsesTo("fit", K::Fit, 0.f, 0.f, 0.f);
		parsesTo("fit 70", K::Fit, 0.f, 70.f, 0.f);
		parsesTo("fit 70 200", K::Fit, 0.f, 70.f, 200.f);
		parsesTo("grow", K::Grow, 0.f, 0.f, 0.f);
		parsesTo("grow 100 300", K::Grow, 0.f, 100.f, 300.f);
		parsesTo("25%", K::Percent, 25.f, 0.f, 0.f);
		parsesTo(" 50 % ", K::Percent, 50.f, 0.f, 0.f);
		parsesTo("auto", K::Auto, 0.f, 0.f, 0.f);
		// case and whitespace
		parsesTo("  GROW\t10  ", K::Grow, 0.f, 10.f, 0.f);
		parsesTo("Fixed 12.5", K::Fixed, 12.5f, 0.f, 0.f);
		parsesTo("AUTO", K::Auto, 0.f, 0.f, 0.f);

		rejects("");
		rejects("wide");
		rejects("-5");
		rejects("120%");
		rejects("fit x");
		rejects("grow 300 100");
		rejects("fixed");
		rejects("auto 5");
		rejects("fit 1 2 3");
		rejects("%");
		rejects("nan");

		// Direction
		gui::LayoutDirection d = gui::LayoutNone;
		CHECK(gui::StringToLayoutDirection("row", d) && d == gui::LayoutRow, "direction row");
		CHECK(gui::StringToLayoutDirection("column", d) && d == gui::LayoutColumn, "direction column");
		CHECK(gui::StringToLayoutDirection("none", d) && d == gui::LayoutNone, "direction none");
		CHECK(gui::StringToLayoutDirection("Row", d) && d == gui::LayoutRow, "direction Row");
		CHECK(!gui::StringToLayoutDirection("grid", d) && d == gui::LayoutRow, "direction grid rejected, value kept");
		for (gui::LayoutDirection each : { gui::LayoutNone, gui::LayoutRow, gui::LayoutColumn })
		{
			gui::LayoutDirection back = each == gui::LayoutRow ? gui::LayoutColumn : gui::LayoutRow;
			CHECK(gui::StringToLayoutDirection(gui::LayoutDirectionToString(each), back) && back == each, "direction round trip");
		}

		// Padding
		gui::Rect p(9, 9, 9, 9);
		CHECK(gui::StringToPadding("8", p) && p == gui::Rect(8, 8, 8, 8), "padding 8");
		CHECK(gui::StringToPadding("1 2 3 4", p) && p.m_left == 1 && p.m_top == 2 && p.m_right == 3 && p.m_bottom == 4, "padding 1 2 3 4");
		const gui::Rect kept = p;
		CHECK(!gui::StringToPadding("1 2", p) && p == kept, "padding 1 2 rejected");
		CHECK(!gui::StringToPadding("a", p) && p == kept, "padding a rejected");
		CHECK(!gui::StringToPadding("-1", p) && p == kept, "padding -1 rejected");
		CHECK(!gui::StringToPadding("-0", p) && p == kept, "padding -0 rejected");
		CHECK(!gui::StringToPadding("0x10", p) && p == kept, "padding 0x10 rejected");

		// Gap
		float gap = 3.f;
		CHECK(gui::StringToLength(" 8 ", gap) && gap == 8.f, "length 8");
		CHECK(!gui::StringToLength("-0", gap) && gap == 8.f, "length -0 rejected");
		CHECK(!gui::StringToLength("0x8", gap) && gap == 8.f, "length 0x8 rejected");
		CHECK(!gui::StringToLength("1 2", gap) && gap == 8.f, "length 1 2 rejected");
	}

	// ---------------------------------------------------------------------
	// Trees solved on the null device

	std::string g_root;

	/// One gui::System on its own device and renderer.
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

		/// Loads a file from guitest/layout into the root window.
		bool load(const char* file)
		{
			std::string path = std::string("guitest/layout/") + file;
			return CHECK(system.loadXml(path) != nullptr, (std::string("loads ") + path).c_str());
		}

		gui::WindowBase* find(const char* path)
		{
			gui::WindowBase* w = system.find(path);
			CHECK(w != nullptr, (std::string("finds ") + path).c_str());
			return w;
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}
	};

	/// Area as left, top, width, height.
	bool areaIs(gui::WindowBase* w, float x, float y, float width, float height, const char* name)
	{
		if (!w)
			return CHECK(false, name);
		const gui::Rect& a = w->getArea();
		bool same = a.m_left == x && a.m_top == y && a.getWidth() == width && a.getHeight() == height;
		if (!same)
			printf("  %s: %s is (%g, %g, %g, %g), expected (%g, %g, %g, %g)\n", name, w->getName().c_str(),
				a.m_left, a.m_top, a.getWidth(), a.getHeight(), x, y, width, height);
		return CHECK(same, name);
	}

	bool finite(gui::WindowBase* w)
	{
		if (!w) return false;
		const gui::Rect& a = w->getArea();
		return std::isfinite(a.m_left) && std::isfinite(a.m_top) && std::isfinite(a.m_right) && std::isfinite(a.m_bottom);
	}

	void test_row_basic()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		f.system.updateLayouts();
		areaIs(f.find("Row.A"), 10, 10, 50, 20, "row_basic A");
		areaIs(f.find("Row.B"), 65, 10, 170, 20, "row_basic B");
		areaIs(f.find("Row.C"), 240, 10, 50, 20, "row_basic C");
		areaIs(f.find("Row"), 0, 0, 300, 100, "row_basic root keeps its area");
	}

	void test_column_align()
	{
		Fixture f;
		if (!f.load("column_align.xml")) return;
		f.system.updateLayouts();
		areaIs(f.find("Column.Child"), 50, 80, 100, 40, "column_align");
	}

	void test_child_align_right_bottom()
	{
		Fixture f;
		if (!f.load("align_right_bottom.xml")) return;
		f.system.updateLayouts();
		areaIs(f.find("Row.Child"), 160, 70, 40, 30, "child_align_right_bottom");
	}

	void test_nested_parent_relative()
	{
		Fixture f;
		if (!f.load("nested.xml")) return;
		f.system.updateLayouts();
		areaIs(f.find("Column.Inner"), 10, 10, 280, 28, "nested_parent_relative row");
		areaIs(f.find("Column.Inner.Leaf"), 4, 4, 20, 20, "nested_parent_relative leaf");
	}

	void test_fit_root()
	{
		Fixture f;
		if (!f.load("fit_root.xml")) return;
		f.system.updateLayouts();
		areaIs(f.find("Fit"), 30, 40, 60, 24, "fit_root size");
		areaIs(f.find("Fit.A"), 4, 4, 30, 10, "fit_root A");
		areaIs(f.find("Fit.B"), 36, 4, 20, 16, "fit_root B");
	}

	void test_percent_and_minmax()
	{
		Fixture f;
		if (!f.load("percent_minmax.xml")) return;
		f.system.updateLayouts();
		areaIs(f.find("Row.Quarter"), 0, 0, 100, 10, "percent_and_minmax 25%");
		areaIs(f.find("Row.Capped"), 100, 0, 120, 10, "percent_and_minmax grow max 120");
		areaIs(f.find("Row.Free"), 220, 0, 180, 10, "percent_and_minmax grow");
	}

	void test_skips()
	{
		Fixture f;
		if (!f.load("skips.xml")) return;
		f.system.updateLayouts();
		areaIs(f.find("Row.N1"), 10, 10, 30, 20, "skips N1 at the padding edge");
		areaIs(f.find("Row.N2"), 40, 10, 30, 20, "skips N2 next to N1");
		areaIs(f.find("Row.Ignored"), 77, 66, 10, 10, "skips ignored child keeps its area");
		areaIs(f.find("Row.Sticked"), 300 - 10 - 3, 2, 10, 10, "skips sticked child stays sticked");
		areaIs(f.find("Row.Hidden"), 0, 0, 40, 20, "skips hidden child untouched");
	}

	void test_auto_container_fits()
	{
		Fixture f;
		if (!f.load("auto_container.xml")) return;
		f.system.updateLayouts();
		areaIs(f.find("Row.Col"), 0, 0, 50, 34, "auto_container_fits");
		areaIs(f.find("Row.Col.B"), 0, 14, 50, 20, "auto_container_fits B");
	}

	void test_leaf_with_children_untouched()
	{
		Fixture f;
		if (!f.load("leaf_children.xml")) return;
		f.system.updateLayouts();
		areaIs(f.find("Row.Leaf"), 5, 5, 50, 50, "leaf_with_children_untouched leaf");
		areaIs(f.find("Row.Leaf.Grand"), 5, 6, 10, 10, "leaf_with_children_untouched grandchild");
	}

	void collectAreas(gui::WindowBase& w, std::vector<std::pair<gui::WindowBase*, gui::Rect>>& out)
	{
		out.push_back(std::make_pair(&w, w.getArea()));
		for (auto& child : w.getChildren())
			collectAreas(*child, out);
	}

	/// Loads a sample the way the app does: a <root> file into the root
	/// window, a file holding one window (a template) as a child of it.
	gui::WindowBase* loadSample(gui::System& system, const std::string& file)
	{
		std::ifstream in(g_root + "/" + file);
		std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		// the first element, after the <?xml ?> line and any comments
		size_t at = 0;
		while ((at = text.find('<', at)) != std::string::npos)
		{
			if (text.compare(at, 4, "<!--") == 0)
				at = text.find("-->", at);
			else if (text.compare(at, 2, "<?") == 0)
				at = text.find("?>", at);
			else
				break;
			if (at == std::string::npos) break;
		}
		const size_t end = at == std::string::npos ? at : text.find_first_of(" \t\r\n/>", at + 1);
		if (at != std::string::npos && text.compare(at + 1, end - at - 1, "root") == 0)
			return system.loadXml(file);
		return system.loadXml(system.getRootWindow(), file);
	}

	void test_non_layout_tree_untouched()
	{
		Fixture f;
		f.log.quiet = true;
		if (!CHECK(f.system.loadXml("guitest/test.xml") != nullptr, "non_layout_tree_untouched loads")) return;
		f.system.updateLayouts();   // whatever loading left behind
		std::vector<std::pair<gui::WindowBase*, gui::Rect>> before, after;
		collectAreas(f.system.getRootWindow(), before);
		CHECK(f.system.pendingLayoutCount() == 0, "non_layout_tree_untouched nothing queued");
		f.system.updateLayouts();
		collectAreas(f.system.getRootWindow(), after);
		bool same = before.size() == after.size();
		for (size_t i = 0; same && i < before.size(); ++i)
			same = before[i].first == after[i].first && before[i].second == after[i].second;
		CHECK(same, "non_layout_tree_untouched areas identical");
		CHECK(before.size() > 20, "non_layout_tree_untouched has a tree");
	}

	/// Layout is optional: files written before it (no Layout, Width, Height,
	/// Padding, Gap, ChildAlign or LayoutIgnore anywhere) queue nothing and
	/// are never solved, however they are loaded, drawn or shown.
	void test_files_without_layout_never_solve()
	{
		const char* files[] = { "guitest/interface_main.xml", "guitest/debug_menu.xml",
			"guitest/tooltip.xml", "guitest/testfr.xml" };
		for (const char* file : files)
		{
			Fixture f;
			f.log.quiet = true;
			const std::string name = std::string("files_without_layout ") + file;
			if (!CHECK(loadSample(f.system, file) != nullptr, (name + " loads").c_str())) continue;
			std::vector<std::pair<gui::WindowBase*, gui::Rect>> windows;
			collectAreas(f.system.getRootWindow(), windows);
			bool none = true;
			for (auto& w : windows)
				none = none && !w.first->isLayoutContainer() && !w.first->isLaidOutByParent();
			CHECK(none, (name + " has no layout").c_str());
			// what layout code runs anyway: resizes, hiding and showing, frames
			for (auto& w : windows)
			{
				w.first->setSize(w.first->getSize());
				if (w.first != &f.system.getRootWindow())
				{
					const bool visible = w.first->getVisible();
					w.first->setVisible(!visible);
					w.first->setVisible(visible);
				}
			}
			f.system.draw();
			CHECK(f.system.pendingLayoutCount() == 0, (name + " queues nothing").c_str());
			CHECK(f.system.layoutSolveCount() == 0, (name + " is never solved").c_str());
		}
	}

	/// Every sample file loads, lays out and draws with no error and no
	/// warning: the gallery's own files and every layout fixture, but the
	/// two that are there to warn (a value that can't be read, a Layout on
	/// a list).
	void test_every_sample_loads_clean()
	{
		std::vector<std::string> files;
		for (const char* dir : { "guitest", "guitest/layout" })
			for (const auto& entry : std::filesystem::directory_iterator(g_root + "/" + dir))
				if (entry.path().extension() == ".xml" && entry.path().filename() != "bad_property.xml"
					&& entry.path().filename() != "list_leaf.xml")
					files.push_back(std::string(dir) + "/" + entry.path().filename().string());
		std::sort(files.begin(), files.end());
		CHECK(files.size() >= 20, "every_sample finds the samples");
		for (const std::string& file : files)
		{
			Fixture f;
			f.log.quiet = true;
			const bool loaded = loadSample(f.system, file) != nullptr;
			f.system.draw();
			f.system.draw();
			std::string problems;
			for (const std::string& e : f.log.errors) problems += "\n    error: " + e;
			for (const std::string& w : f.log.warnings) problems += "\n    warning: " + w;
			CHECK(loaded && problems.empty(), ("every_sample " + file + problems).c_str());
		}
	}

	void test_align_suppressed()
	{
		Fixture f;
		if (!f.load("align_suppressed.xml")) return;
		f.system.updateLayouts();
		gui::WindowBase* row = f.find("Row");
		areaIs(f.find("Row.Aligned"), 10, 10, 30, 20, "align_suppressed after the solve");
		if (!row) return;
		row->setSize(gui::Size(300, 50));
		areaIs(f.find("Row.Aligned"), 10, 10, 30, 20, "align_suppressed after setSize");
		f.system.updateLayouts();
		areaIs(f.find("Row.Aligned"), 10, 10, 30, 20, "align_suppressed after the next solve");
	}

	void test_bad_property_logs()
	{
		Fixture f;
		if (!f.load("bad_property.xml")) return;
		bool warned = false;
		for (const std::string& w : f.log.warnings)
			if (w.find("Width") != std::string::npos && w.find("Bad") != std::string::npos)
				warned = true;
		CHECK(warned, "bad_property_logs a warning names the window and the property");
		gui::WindowBase* bad = f.find("Row.Bad");
		CHECK(bad && bad->getLayoutWidth().kind == gui::SizeRule::Auto, "bad_property_logs rule stays Auto");
	}

	void test_zero_and_overflow()
	{
		Fixture f;
		if (!f.load("zero_overflow.xml")) return;
		f.system.updateLayouts();
		CHECK(finite(f.find("Zero.Grow")), "zero_and_overflow grow child in a zero container");
		CHECK(finite(f.find("Small.A")) && finite(f.find("Small.B")), "zero_and_overflow overflowing children");
		areaIs(f.find("Small.B"), 50, 0, 50, 50, "zero_and_overflow overflow keeps going");
	}

	void test_two_systems()
	{
		Fixture a;
		Fixture b;
		if (!a.load("row_basic.xml") || !b.load("column_align.xml")) return;
		a.system.updateLayouts();
		b.system.updateLayouts();
		areaIs(a.find("Row.B"), 65, 10, 170, 20, "two_systems A first");
		areaIs(b.find("Column.Child"), 50, 80, 100, 40, "two_systems B");
		gui::WindowBase* row = a.find("Row");
		if (!row) return;
		row->setSize(gui::Size(400, 100));
		row->updateLayout();
		areaIs(a.find("Row.B"), 65, 10, 270, 20, "two_systems A after a resize");
		areaIs(a.find("Row.C"), 340, 10, 50, 20, "two_systems A C after a resize");
		areaIs(b.find("Column.Child"), 50, 80, 100, 40, "two_systems B untouched");
	}

	void test_many_children()
	{
		Fixture f;
		gui::WindowBase* column = f.system.createWindow(&f.system.getRootWindow(), "Many", "WindowBase");
		if (!CHECK(column != nullptr, "many_children container")) return;
		gui::SizeRule fit;
		fit.kind = gui::SizeRule::Fit;
		column->setLayoutDirection(gui::LayoutColumn);
		column->setLayoutWidth(fit);
		column->setLayoutHeight(fit);
		gui::WindowBase* last = nullptr;
		for (int i = 0; i < 1500; ++i)
		{
			last = f.system.createWindow(column, "c" + std::to_string(i), "WindowBase");
			if (last) last->setSize(gui::Size(10, 2));
		}
		f.system.updateLayouts();
		areaIs(last, 0, 2998, 10, 2, "many_children last child");
		CHECK(column->getSize() == gui::Size(10, 3000), "many_children column fits");
	}

	// ---------------------------------------------------------------------
	// Automatic invalidation: no explicit updateLayouts() unless stated.

	/// One frame on the null device; draw() flushes the layouts first.
	void frame(Fixture& f)
	{
		f.system.draw();
	}

	/// Counts the SizedEvents a set of windows send.
	struct SizedCounter : gui::events::listener
	{
		int count = 0;
		void watch(gui::WindowBase* w)
		{
			if (w)
				subscribe<gui::events::SizedEvent>([this](gui::events::SizedEvent) { ++count; }, w);
		}
	};

	void checkRowBasic(Fixture& f, const char* name)
	{
		std::string n(name);
		areaIs(f.find("Row.A"), 10, 10, 50, 20, (n + " A").c_str());
		areaIs(f.find("Row.B"), 65, 10, 170, 20, (n + " B").c_str());
		areaIs(f.find("Row.C"), 240, 10, 50, 20, (n + " C").c_str());
	}

	void test_solved_on_load()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		checkRowBasic(f, "solved_on_load");
		CHECK(f.system.pendingLayoutCount() == 0, "solved_on_load nothing left queued");
	}

	void test_resize_resolves()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		f.find("Row")->setSize(gui::Size(400, 100));
		frame(f);
		areaIs(f.find("Row.B"), 65, 10, 270, 20, "resize_resolves B");
		areaIs(f.find("Row.C"), 340, 10, 50, 20, "resize_resolves C");
	}

	void test_move_does_not_dirty()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		CHECK(f.system.pendingLayoutCount() == 0, "move_does_not_dirty clean before");
		f.find("Row")->setPosition(gui::point(25, 35));
		CHECK(f.system.pendingLayoutCount() == 0, "move_does_not_dirty clean after setPosition");
		f.find("Row")->setArea(gui::Rect(gui::point(5, 6), gui::Size(300, 100)));
		CHECK(f.system.pendingLayoutCount() == 0, "move_does_not_dirty clean after setArea at the same size");
	}

	void test_hide_show()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		gui::WindowBase* a = f.find("Row.A");
		a->setVisible(false);
		frame(f);
		areaIs(f.find("Row.B"), 10, 10, 225, 20, "hide_show B at the padding edge");
		a->setVisible(false);
		CHECK(f.system.pendingLayoutCount() == 0, "hide_show hiding again queues nothing");
		a->setVisible(true);
		frame(f);
		checkRowBasic(f, "hide_show shown again");
	}

	void test_add_remove_child()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		gui::WindowBase* row = f.find("Row");
		gui::window_ptr d = f.system.getWindowManager().createWindow("WindowBase", "D");
		d->setSize(gui::Size(30, 20));
		row->add(d);
		frame(f);
		areaIs(f.find("Row.B"), 65, 10, 135, 20, "add_remove_child B shrinks");
		areaIs(f.find("Row.C"), 205, 10, 50, 20, "add_remove_child C");
		areaIs(d.get(), 260, 10, 30, 20, "add_remove_child D after C");
		row->remove(d);
		frame(f);
		checkRowBasic(f, "add_remove_child removed");
	}

	void test_child_resized_outside()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		f.find("Row.C")->setSize(gui::Size(80, 20));
		frame(f);
		areaIs(f.find("Row.B"), 65, 10, 140, 20, "child_resized_outside B");
		areaIs(f.find("Row.C"), 210, 10, 80, 20, "child_resized_outside C");
	}

	void test_setter_invalidates()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		f.find("Row")->setLayoutGap(20);
		frame(f);
		areaIs(f.find("Row.B"), 80, 10, 140, 20, "setter_invalidates B");
		areaIs(f.find("Row.C"), 240, 10, 50, 20, "setter_invalidates C");

		// every other setter queues a solve too
		gui::WindowBase* row = f.find("Row");
		gui::WindowBase* b = f.find("Row.B");
		gui::SizeRule fixed;
		fixed.kind = gui::SizeRule::Fixed;
		fixed.value = 30;
		struct Step { const char* name; std::function<void()> change; };
		const Step steps[] = {
			{ "setLayoutPadding", [&] { row->setLayoutPadding(gui::Rect(1, 2, 3, 4)); } },
			{ "setChildAlign", [&] { row->setChildAlign(gui::Right | gui::Bottom); } },
			{ "setLayoutWidth", [&] { b->setLayoutWidth(fixed); } },
			{ "setLayoutHeight", [&] { b->setLayoutHeight(fixed); } },
			{ "setLayoutIgnore", [&] { b->setLayoutIgnore(true); } },
			{ "setLayoutDirection", [&] { row->setLayoutDirection(gui::LayoutColumn); } },
			{ "setLayoutSpec", [&] { row->setLayoutSpec(gui::LayoutSpec()); } },
		};
		for (const Step& step : steps)
		{
			step.change();
			CHECK(f.system.pendingLayoutCount() > 0, (std::string("setter_invalidates ") + step.name).c_str());
			frame(f);
		}
	}

	void test_suspend_resume()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		gui::WindowBase* row = f.find("Row");
		row->suspendLayout();
		row->setLayoutGap(20);
		frame(f);
		checkRowBasic(f, "suspend_resume unchanged while suspended");
		CHECK(f.system.pendingLayoutCount() > 0, "suspend_resume stays queued");
		row->resumeLayout();
		frame(f);
		areaIs(f.find("Row.B"), 80, 10, 140, 20, "suspend_resume updated");
		CHECK(f.system.pendingLayoutCount() == 0, "suspend_resume queue empty");
	}

	// A suspended container inside the root keeps its children where they
	// are, whether its own change or one elsewhere under the root is queued.
	void test_suspend_nested()
	{
		Fixture f;
		if (!f.load("nested.xml")) return;
		gui::WindowBase* column = f.find("Column");
		gui::WindowBase* inner = f.find("Column.Inner");
		gui::WindowBase* leaf = f.find("Column.Inner.Leaf");
		if (!CHECK(column && inner && leaf, "suspend_nested windows")) return;
		areaIs(leaf, 4, 4, 20, 20, "suspend_nested before");
		inner->suspendLayout();
		inner->setLayoutPadding(gui::Rect(8, 8, 8, 8));
		frame(f);
		areaIs(leaf, 4, 4, 20, 20, "suspend_nested unchanged while suspended");
		CHECK(f.system.pendingLayoutCount() > 0, "suspend_nested stays queued");
		column->setLayoutPadding(gui::Rect(12, 12, 12, 12));
		frame(f);
		CHECK(inner->getArea().m_left == 12.f, "suspend_nested the root is still solved");
		areaIs(leaf, 4, 4, 20, 20, "suspend_nested children keep their places");
		inner->resumeLayout();
		frame(f);
		areaIs(leaf, 8, 8, 20, 20, "suspend_nested updated");
		CHECK(f.system.pendingLayoutCount() == 0, "suspend_nested queue empty");
	}

	void test_list_as_leaf()
	{
		Fixture f;
		if (!f.load("list_leaf.xml")) return;
		gui::ListBox* list = dynamic_cast<gui::ListBox*>(f.find("Column.List"));
		gui::WindowBase* below = f.find("Column.Below");
		if (!CHECK(list && below, "list_as_leaf windows")) return;
		const float before = below->getArea().m_top;
		CHECK(before == list->getSize().height + 4, "list_as_leaf sibling below the list");
		for (int i = 0; i < 5; ++i)
			list->addItem("item " + std::to_string(i));
		frame(f);
		const float after = below->getArea().m_top;
		CHECK(after > before, "list_as_leaf sibling moved down");
		CHECK(after == list->getArea().m_bottom + 4, "list_as_leaf sibling follows the list");

		bool warned = false;
		for (const std::string& w : f.log.warnings)
			if (w.find("RowList") != std::string::npos && w.find("Layout") != std::string::npos)
				warned = true;
		CHECK(warned, "list_as_leaf Layout on a list logs a warning");
		gui::WindowBase* rowList = f.find("RowList");
		CHECK(rowList && !rowList->isLayoutContainer(), "list_as_leaf a list is not a container");
	}

	void test_reparent_before_flush()
	{
		Fixture f;
		if (!f.load("reparent.xml")) return;
		gui::WindowBase* row1 = f.find("Row1");
		gui::WindowBase* row2 = f.find("Row2");
		gui::window_ptr a = f.find("Row1.A")->ptr();
		a->invalidateLayout();
		row1->remove(a);
		row2->add(a);
		frame(f);
		areaIs(f.find("Row1.B"), 10, 10, 225, 20, "reparent_before_flush old row B");
		areaIs(f.find("Row1.C"), 240, 10, 50, 20, "reparent_before_flush old row C");
		areaIs(f.find("Row2.E"), 65, 10, 115, 20, "reparent_before_flush new row E");
		areaIs(a.get(), 240, 10, 50, 20, "reparent_before_flush moved child");

		// A container made from code and never attached.
		{
			gui::window_ptr loose = f.system.getWindowManager().createWindow("WindowBase", "Loose");
			gui::window_ptr child = f.system.getWindowManager().createWindow("WindowBase", "LooseChild");
			loose->setSize(gui::Size(100, 20));
			loose->setLayoutDirection(gui::LayoutRow);
			loose->setLayoutPadding(gui::Rect(5, 5, 5, 5));
			child->setSize(gui::Size(10, 10));
			loose->add(child);
			loose->updateLayout();
			areaIs(child.get(), 5, 5, 10, 10, "reparent_before_flush unattached container");
			child->setSize(gui::Size(12, 10));   // queued, then destroyed with its parent
		}
		CHECK(f.system.pendingLayoutCount() == 0, "reparent_before_flush destroyed windows leave the queue");
		frame(f);
	}

	void test_destroy_during_apply()
	{
		Fixture f;
		if (!f.load("row_basic.xml")) return;
		gui::WindowBase* row = f.find("Row");
		gui::window_ptr c = f.find("Row.C")->ptr();
		gui::WindowBase* cRaw = c.get();
		std::weak_ptr<gui::WindowBase> cWeak = c;
		c.reset();

		struct Remover : gui::events::listener
		{
			gui::WindowBase* row = nullptr;
			gui::WindowBase* victim = nullptr;
			int calls = 0;
		} remover;
		remover.row = row;
		remover.victim = cRaw;
		remover.subscribe<gui::events::SizedEvent>([&remover](gui::events::SizedEvent) {
			++remover.calls;
			if (remover.victim && remover.victim->getParent() == remover.row)
				remover.row->remove(remover.victim->ptr());
			remover.victim = nullptr;
		}, f.find("Row.B"));

		row->setSize(gui::Size(400, 100));
		frame(f);
		CHECK(remover.calls >= 1, "destroy_during_apply handler ran");
		CHECK(cWeak.expired(), "destroy_during_apply removed child destroyed");
		frame(f);
		areaIs(f.find("Row.A"), 10, 10, 50, 20, "destroy_during_apply A");
		areaIs(f.find("Row.B"), 65, 10, 325, 20, "destroy_during_apply B takes the space");
	}

	void test_no_work_when_clean()
	{
		Fixture f;
		if (!f.load("nested.xml")) return;
		SizedCounter counter;
		counter.watch(f.find("Column"));
		counter.watch(f.find("Column.Inner"));
		counter.watch(f.find("Column.Inner.Leaf"));
		frame(f);
		CHECK(f.system.pendingLayoutCount() == 0, "no_work_when_clean nothing queued after a frame");
		counter.count = 0;
		frame(f);
		CHECK(counter.count == 0, "no_work_when_clean no window resized by a clean frame");
		f.find("Column")->setSize(gui::Size(320, 200));
		counter.count = 0;
		frame(f);
		CHECK(counter.count == 1, "no_work_when_clean a resize resizes only what changed");
		areaIs(f.find("Column.Inner"), 10, 10, 300, 28, "no_work_when_clean inner row followed");
	}

	bool warnedWith(Fixture& f, const char* text)
	{
		for (const std::string& w : f.log.warnings)
			if (w.find(text) != std::string::npos)
				return true;
		return false;
	}

	void test_handler_resizes_sibling()
	{
		// a handler run by the apply resizes a sibling placed earlier
		{
			Fixture f;
			if (!f.load("row_basic.xml")) return;
			gui::WindowBase* a = f.find("Row.A");
			struct : gui::events::listener {} l;
			bool done = false;
			l.subscribe<gui::events::SizedEvent>([&](gui::events::SizedEvent) {
				if (!done) { done = true; a->setSize(gui::Size(80, 20)); }
			}, f.find("Row.B"));
			f.find("Row")->setSize(gui::Size(400, 100));
			frame(f);
			CHECK(done, "handler_resizes_sibling handler ran");
			CHECK(f.system.pendingLayoutCount() == 0, "handler_resizes_sibling earlier: settled in one flush");
			areaIs(a, 10, 10, 80, 20, "handler_resizes_sibling earlier A keeps the handler's size");
			areaIs(f.find("Row.B"), 95, 10, 240, 20, "handler_resizes_sibling earlier B made room");
			areaIs(f.find("Row.C"), 340, 10, 50, 20, "handler_resizes_sibling earlier C");
		}
		// ... and one placed later
		{
			Fixture f;
			if (!f.load("row_basic.xml")) return;
			gui::WindowBase* c = f.find("Row.C");
			struct : gui::events::listener {} l;
			bool done = false;
			l.subscribe<gui::events::SizedEvent>([&](gui::events::SizedEvent) {
				if (!done) { done = true; c->setSize(gui::Size(80, 20)); }
			}, f.find("Row.B"));
			f.find("Row")->setSize(gui::Size(400, 100));
			frame(f);
			CHECK(f.system.pendingLayoutCount() == 0, "handler_resizes_sibling later: settled in one flush");
			areaIs(f.find("Row.B"), 65, 10, 240, 20, "handler_resizes_sibling later B made room");
			areaIs(c, 310, 10, 80, 20, "handler_resizes_sibling later C keeps the handler's size");
		}
		// a handler that never settles ends with the warning, not a hang
		{
			Fixture f;
			f.log.quiet = true;
			if (!f.load("row_basic.xml")) return;
			gui::WindowBase* a = f.find("Row.A");
			struct : gui::events::listener {} l;
			int calls = 0;
			l.subscribe<gui::events::SizedEvent>([&](gui::events::SizedEvent) {
				++calls;
				a->setSize(gui::Size(a->getSize().width == 50 ? 80.f : 50.f, 20));
			}, f.find("Row.B"));
			f.find("Row")->setSize(gui::Size(400, 100));
			frame(f);
			CHECK(calls >= 8 && calls < 100, "handler_resizes_sibling toggling: bounded passes");
			CHECK(warnedWith(f, "kept changing"), "handler_resizes_sibling toggling: warns");
		}
	}

	void test_fit_root_anchors()
	{
		Fixture f;
		if (!f.load("fit_align.xml")) return;
		const gui::Size screen = f.system.getRootWindow().getSize();
		gui::WindowBase* right = f.find("FitRight");
		gui::WindowBase* bottom = f.find("FitBottom");
		gui::WindowBase* stuck = f.find("FitStick");
		gui::WindowBase* plainRight = f.find("PlainRight");
		gui::WindowBase* plainBottom = f.find("PlainBottom");
		if (!right || !bottom || !stuck || !plainRight || !plainBottom) return;

		// the reference: plain windows given the same size by setSize
		plainRight->setSize(gui::Size(60, 10));
		plainBottom->setSize(gui::Size(10, 60));
		areaIs(plainRight, 441, 80, 60, 10, "fit_root_anchors plain right keeps its margin");
		areaIs(plainBottom, 80, 441, 10, 60, "fit_root_anchors plain bottom keeps its margin");

		areaIs(right, 441, 40, 60, 10, "fit_root_anchors right");
		areaIs(bottom, 40, 441, 10, 60, "fit_root_anchors bottom");
		areaIs(stuck, screen.width - 7 - 60, screen.height - 9 - 10, 60, 10, "fit_root_anchors stick");

		// growth after the first solve
		f.find("FitRight.A")->setSize(gui::Size(100, 10));
		f.find("FitBottom.A")->setSize(gui::Size(10, 100));
		f.find("FitStick.A")->setSize(gui::Size(100, 30));
		frame(f);
		areaIs(right, 401, 40, 100, 10, "fit_root_anchors right grown");
		areaIs(bottom, 40, 401, 10, 100, "fit_root_anchors bottom grown");
		areaIs(stuck, screen.width - 7 - 100, screen.height - 9 - 30, 100, 30, "fit_root_anchors stick grown");
		areaIs(f.find("FitRight.A"), 0, 0, 100, 10, "fit_root_anchors child stays root-relative");
	}

	/// A plain row lets the shadows of its buttons reach past it, as far as
	/// the row itself may reach; a framed Panel row, or a non-layout group,
	/// still holds them inside its own rectangle.
	void test_group_lets_shadows_bleed()
	{
		Fixture f;
		gui::WindowBase& root = f.system.getRootWindow();
		auto rect = [](const gui::Rect& r) { return r.m_left == 0 && r.m_top == 0 && r.m_right == 300 && r.m_bottom == 200; };
		auto rowRect = [](const gui::Rect& r) { return r.m_left == 10 && r.m_top == 10 && r.m_right == 110 && r.m_bottom == 30; };

		gui::WindowBase* host = f.system.createWindow(&root, "Host", "WindowBase");
		host->setArea(gui::Rect(0, 0, 300, 200));

		const char* types[] = { "WindowBase", "Panel", "WindowBase" };
		const bool layout[] = { true, true, false };
		const bool bleeds[] = { true, false, false };
		for (int i = 0; i < 3; ++i)
		{
			const std::string n = "Group" + std::to_string(i);
			gui::WindowBase* group = f.system.createWindow(host, n, types[i]);
			group->setArea(gui::Rect(10, 10, 110, 30));
			if (layout[i])
			{
				group->setLayoutDirection(gui::LayoutRow);
				gui::SizeRule fixed; fixed.kind = gui::SizeRule::Fixed;
				fixed.value = 100; group->setLayoutWidth(fixed);
				fixed.value = 20; group->setLayoutHeight(fixed);
			}
			gui::WindowBase* button = f.system.createWindow(group, n + "Button", "WindowBase");
			button->setSize(gui::Size(40, 20));
			frame(f);

			CHECK(group->letsChildrenBleed() == bleeds[i], ("bleed_flag_" + n).c_str());
			const gui::Rect& seen = button->getBleedRegion();
			if (bleeds[i])
				CHECK(rect(seen), ("bleed_reaches_parent_" + n).c_str());
			else
				CHECK(rowRect(seen), ("bleed_held_by_group_" + n).c_str());
			// whatever happens to the shadow, the group itself is unchanged
			CHECK(rect(group->getBleedRegion()), ("group_region_" + n).c_str());
			group->setVisible(false);
		}

		// a row that draws on itself (here an after-render callback; an
		// On_Draw handler counts the same) is more than a grouping
		gui::WindowBase* drawn = f.system.createWindow(host, "Drawn", "WindowBase");
		drawn->setLayoutDirection(gui::LayoutRow);
		CHECK(drawn->letsChildrenBleed(), "bleed_flag_drawn before a callback");
		drawn->setAfterRenderCallback([](gui::WindowBase*, const gui::Rect&, const gui::Rect&) {});
		CHECK(!drawn->letsChildrenBleed(), "bleed_flag_drawn with a callback");
	}

	void test_nested_single_pass()
	{
		Fixture f;
		gui::WindowBase* outer = f.system.createWindow(&f.system.getRootWindow(), "Outer", "WindowBase");
		if (!CHECK(outer != nullptr, "nested_single_pass outer")) return;
		outer->setPosition(gui::point(10, 20));
		gui::SizeRule fit;
		fit.kind = gui::SizeRule::Fit;
		outer->setLayoutDirection(gui::LayoutColumn);
		outer->setLayoutWidth(fit);
		outer->setLayoutHeight(fit);
		gui::WindowBase* inner = f.system.createWindow(outer, "Inner", "WindowBase");
		inner->setLayoutDirection(gui::LayoutRow);
		inner->setLayoutPadding(gui::Rect(4, 4, 4, 4));
		gui::WindowBase* leaf = f.system.createWindow(inner, "Leaf", "WindowBase");
		leaf->setSize(gui::Size(20, 20));

		gui::Rect innerSeen, leafSeen;
		int sized = 0;
		struct : gui::events::listener {} l;
		l.subscribe<gui::events::SizedEvent>([&](gui::events::SizedEvent) {
			++sized;
			innerSeen = inner->getArea();
			leafSeen = leaf->getArea();
		}, outer);

		const size_t before = f.system.layoutSolveCount();
		f.system.updateLayouts();
		CHECK(f.system.layoutSolveCount() - before == 1, "nested_single_pass one solve");
		CHECK(f.system.pendingLayoutCount() == 0, "nested_single_pass nothing left queued");
		areaIs(outer, 10, 20, 28, 28, "nested_single_pass outer fits");
		areaIs(inner, 0, 0, 28, 28, "nested_single_pass inner");
		areaIs(leaf, 4, 4, 20, 20, "nested_single_pass leaf");
		CHECK(sized == 1, "nested_single_pass outer resized once");
		CHECK(innerSeen == inner->getArea(), "nested_single_pass handler saw the inner child's final area");
		CHECK(leafSeen == leaf->getArea(), "nested_single_pass handler saw the leaf's final area");

		// a loaded file, solved by loadXml
		Fixture g;
		const size_t loadedBefore = g.system.layoutSolveCount();
		if (!g.load("nested.xml")) return;
		CHECK(g.system.layoutSolveCount() - loadedBefore == 1, "nested_single_pass loaded nested.xml in one solve");
	}

	// ---------------------------------------------------------------------
	// Natural sizes and frame window insets

	gui::FontPtr fontOf(Fixture& f, gui::WindowBase* w)
	{
		gui::Label* label = dynamic_cast<gui::Label*>(w);
		if (!label || label->getFontName().empty())
			return gui::FontPtr();
		return f.system.getWindowManager().loadFont(label->getFontName());
	}

	bool sizeIs(gui::WindowBase* w, float width, float height, const char* name)
	{
		if (!w)
			return CHECK(false, name);
		const gui::Size s = w->getSize();
		bool same = s.width == width && s.height == height;
		if (!same)
			printf("  %s: %s is %g x %g, expected %g x %g\n", name, w->getName().c_str(), s.width, s.height, width, height);
		return CHECK(same, name);
	}

	void test_label_fit()
	{
		Fixture f;
		if (!f.load("text_fit.xml")) return;
		gui::WindowBase* hello = f.find("Row.Hello");
		gui::FontPtr font = fontOf(f, hello);
		if (!CHECK(font != nullptr, "label_fit the label has a font")) return;
		const float width = std::ceil(font->getTextExtent(std::string("Hello")));
		const float line = std::ceil(font->getLineSpacing());
		CHECK(width > 0.f && line > 0.f, "label_fit the font measures");
		sizeIs(hello, width, line, "label_fit one line");
		CHECK(hello->getPreferredSize() == gui::Size(width, line), "label_fit preferredSize");

		const float wide = std::ceil((std::max)(font->getTextExtent(std::string("a")), font->getTextExtent(std::string("bb"))));
		sizeIs(f.find("Column.Lines"), wide, std::ceil(2.f * font->getLineSpacing()), "label_fit two lines");
		sizeIs(f.find("Column.NoFont"), 33, 22, "null_font keeps its size");
		sizeIs(f.find("Column.Empty"), 44, 11, "label_fit empty text keeps its size");
	}

	// A wrapping label is as tall as its wrapped lines.
	void test_label_wrap_fit()
	{
		Fixture f;
		if (!f.load("text_fit.xml")) return;
		gui::Label* label = dynamic_cast<gui::Label*>(f.find("Column.Lines"));
		gui::FontPtr font = label ? fontOf(f, label) : gui::FontPtr();
		if (!CHECK(label && font, "label_wrap_fit the label has a font")) return;
		const std::string text = "aaa bbb ccc ddd";
		const float wrapAt = std::ceil(font->getTextExtent(std::string("aaa bbb"))) - 1.f;
		gui::SizeRule fixed;
		fixed.kind = gui::SizeRule::Fixed;
		fixed.value = wrapAt;
		label->setTextFormatting(gui::WordWrapLeftAligned);
		label->setLayoutWidth(fixed);
		label->setText(text);
		frame(f);
		const size_t lines = font->getFormattedLineCount(text, gui::Rect(0, 0, wrapAt, 0), gui::WordWrapLeftAligned);
		CHECK(lines > 1, "label_wrap_fit the text wraps");
		sizeIs(label, wrapAt, std::ceil(font->getLineSpacing() * (float)lines), "label_wrap_fit as tall as its lines");
	}

	void test_label_text_change()
	{
		Fixture f;
		if (!f.load("text_fit.xml")) return;
		gui::Label* hello = dynamic_cast<gui::Label*>(f.find("Row.Hello"));
		gui::WindowBase* spacer = f.find("Row.Spacer");
		if (!CHECK(hello && spacer, "label_text_change windows")) return;
		const float labelBefore = hello->getSize().width;
		const float spacerBefore = spacer->getSize().width;
		CHECK(labelBefore + spacerBefore == 400.f, "label_text_change the row is full");
		hello->setText("Hello, world");
		frame(f);
		const float grew = hello->getSize().width - labelBefore;
		CHECK(grew > 0.f, "label_text_change the label is wider");
		CHECK(spacer->getSize().width == spacerBefore - grew, "label_text_change the grow sibling shrank by as much");
		CHECK(spacer->getArea().m_left == hello->getSize().width, "label_text_change the sibling follows");
	}

	void test_button_fit()
	{
		Fixture f;
		if (!f.load("text_fit.xml")) return;
		gui::WindowBase* ok = f.find("Controls.Ok");
		gui::WindowBase* longer = f.find("Controls.Long");
		gui::FontPtr font = fontOf(f, longer);
		if (!CHECK(ok && longer && font, "button_fit windows")) return;
		sizeIs(ok, 70, 28, "button_fit short caption takes the minimum");
		CHECK(longer->getSize().width > font->getTextExtent(std::string("A much longer caption")), "button_fit wider than its text");
		CHECK(longer->getSize().height == 28.f, "button_fit keeps the template height");
		CHECK(longer->getArea().m_left == 74.f, "button_fit placed after the first with the gap");
	}

	void test_checkbox_fit()
	{
		Fixture f;
		if (!f.load("text_fit.xml")) return;
		gui::WindowBase* check = f.find("Controls.Check");
		gui::FontPtr font = fontOf(f, check);
		if (!CHECK(check && font, "checkbox_fit windows")) return;
		const float text = font->getTextExtent(std::string("Check me"));
		CHECK(check->getSize().width > text + 4.f, "checkbox_fit the box and its spacing are included");
		CHECK(check->getSize().width != 100.f, "checkbox_fit not the template width");
	}

	void test_editbox_keeps_size()
	{
		Fixture f;
		if (!f.load("text_fit.xml")) return;
		sizeIs(f.find("Controls.Edit"), 120, 24, "editbox_keeps_size");
	}

	void test_frame_insets()
	{
		Fixture f;
		if (!f.load("frame.xml")) return;
		gui::FrameWindow* framed = dynamic_cast<gui::FrameWindow*>(f.find("Framed"));
		if (!CHECK(framed != nullptr, "frame_insets frame window")) return;
		const float caption = framed->getCaptionHeight();
		CHECK(caption > 0.f, "frame_insets the caption has a height");
		CHECK(framed->getLayoutInsets().m_top == caption, "frame_insets inset by the caption");
		areaIs(f.find("Framed.Child"), 0, caption, 50, 20, "frame_insets child below the caption");
	}

	void test_frame_template_buttons()
	{
		Fixture f;
		if (!f.load("frame.xml")) return;
		for (const char* name : { "Close", "Resize" })
		{
			gui::WindowBase* laid = f.find((std::string("Framed.") + name).c_str());
			gui::WindowBase* plain = f.find((std::string("Plain.") + name).c_str());
			if (!laid || !plain) continue;
			bool same = laid->getArea() == plain->getArea();
			if (!same)
			{
				const gui::Rect& a = laid->getArea();
				const gui::Rect& b = plain->getArea();
				printf("  %s: (%g %g %g %g) vs (%g %g %g %g)\n", name, a.m_left, a.m_top, a.m_right, a.m_bottom,
					b.m_left, b.m_top, b.m_right, b.m_bottom);
			}
			CHECK(same, (std::string("frame_template_buttons ") + name).c_str());
		}
		// and after a resize
		f.find("Framed")->setSize(gui::Size(360, 260));
		f.find("Plain")->setSize(gui::Size(360, 260));
		frame(f);
		CHECK(f.find("Framed.Close")->getArea() == f.find("Plain.Close")->getArea(), "frame_template_buttons Close after a resize");
		CHECK(f.find("Framed.Resize")->getArea() == f.find("Plain.Resize")->getArea(), "frame_template_buttons Resize after a resize");
	}

	void test_scrollpane_fit_column()
	{
		Fixture f;
		if (!f.load("scrollpane.xml")) return;
		gui::ScrollPane* pane = dynamic_cast<gui::ScrollPane*>(f.find("Pane"));
		gui::WindowBase* list = f.find("Pane.List");
		gui::ScrollBar* bar = dynamic_cast<gui::ScrollBar*>(f.find("Pane.scrollbar"));
		if (!CHECK(pane && list && bar, "scrollpane_fit_column windows")) return;
		sizeIs(list, 180, 300 + 10, "scrollpane_fit_column target fits ten rows and its padding");
		pane->setTarget(list);
		CHECK(bar->getDocumentSize() == 310.f, "scrollpane_fit_column the scroll bar knows the document");

		// a row added later: the target grows, and tells the pane
		gui::window_ptr extra = f.system.getWindowManager().createWindow("WindowBase", "I10");
		extra->setSize(gui::Size(100, 30));
		list->add(extra);
		frame(f);
		sizeIs(list, 180, 340, "scrollpane_fit_column target grew");
		CHECK(bar->getDocumentSize() == 340.f, "scrollpane_fit_column the scroll bar followed");
	}

	// ---------------------------------------------------------------------
	// Script bindings. 'this' is the panel "Host".

	const char* const s_scriptChecks = R"lua(
		-- nothing set yet: the defaults
		assert(this.layout == "none", "layout default")
		assert(this.gap == 0, "gap default")
		assert(this.childAlign == "left | top", "childAlign default: " .. this.childAlign)
		assert(this.layoutWidth == "auto" and this.layoutHeight == "auto", "size rules default")
		assert(this.layoutIgnore == false, "layoutIgnore default")

		-- a row built from a script
		local a, b, c = this:find("A"), this:find("B"), this:find("C")
		this.layout = "row"
		this.gap = 5
		this.padding = Rect(10, 10, 10, 10)
		this.childAlign = "left | vcenter"
		b.layoutWidth = "grow"
		-- the areas are stale until a solve
		assert(b.area.width == 1, "area is stale before updateLayout")
		this:updateLayout()
		assert(a.area.left == 10 and a.area.top == 40 and a.area.width == 50, "A placed")
		assert(b.area.left == 65 and b.area.width == 170 and b.area.top == 40, "B grew")
		assert(c.area.left == 240 and c.area.width == 50, "C after B")

		-- read back
		assert(this.layout == "row", "layout read back")
		assert(this.gap == 5, "gap read back")
		local p = this.padding
		assert(p.left == 10 and p.top == 10 and p.right == 10 and p.bottom == 10, "padding read back")
		assert(this.childAlign == "left | vcenter", "childAlign read back: " .. this.childAlign)
		assert(b.layoutWidth == "grow", "layoutWidth read back: " .. b.layoutWidth)
		b.layoutHeight = "fit 10 40"
		assert(b.layoutHeight == "fit 10 40", "layoutHeight read back: " .. b.layoutHeight)
		b.layoutHeight = "auto"

		-- values that can't be read change nothing
		b.layoutWidth = "nonsense"
		assert(b.layoutWidth == "grow", "layoutWidth kept")
		this.layout = "grid"
		assert(this.layout == "row", "layout kept")
		this.childAlign = "sideways"
		assert(this.childAlign == "left | vcenter", "childAlign kept")
		this.gap = -3
		assert(this.gap == 5, "negative gap refused")

		-- ignore takes a child out; a column the other way
		c.layoutIgnore = true
		assert(c.layoutIgnore == true, "layoutIgnore read back")
		this.layout = "column"
		this.childAlign = "hcenter | top"
		this:updateLayout()
		assert(a.area.top == 10 and b.area.top == 35, "column: A then B")
		assert(a.area.left == 125, "column: A centred")
		assert(b.area.left == 10 and b.area.width == 280, "column: grow across the column fills it")
		assert(c.area.left == 240, "the ignored child stays")

		-- natural size
		local caption = gui:find("Caption")
		local pref = caption.preferredSize
		assert(pref.width > 10 and pref.height > 0, "a label's preferredSize")
		assert(a.preferredSize.width == 50, "a plain window's preferredSize is its size")
	)lua";

	void test_script_bindings()
	{
		Fixture f;
		if (!f.load("script_row.xml")) return;
		gui::WindowBase* host = f.find("Host");
		if (!host) return;
		const size_t warningsBefore = f.log.warnings.size();
		bool ok = f.system.getScriptSystem().ExecuteString(s_scriptChecks, host, "layout_script");
		if (!ok)
			printf("  %s\n", f.system.getScriptSystem().GetLastError().c_str());
		CHECK(ok, "script_bindings Luau assertions");
		CHECK(f.log.warnings.size() >= warningsBefore + 4, "script_bindings unreadable values warn");
	}

	const char* const s_numericSetterChecks = R"lua(
		this.padding = Rect(1, 2, 3, 4)
		local function paddingIs(l, t, r, b)
			local p = this.padding
			return p.left == l and p.top == t and p.right == r and p.bottom == b
		end
		assert(paddingIs(1, 2, 3, 4), "padding set")
		this.padding = Rect(-1, 0, 0, 0)
		assert(paddingIs(1, 2, 3, 4), "negative padding refused")
		this.padding = Rect(0, 0/0, 0, 0)
		assert(paddingIs(1, 2, 3, 4), "NaN padding refused")
		this.padding = Rect(0, 0, math.huge, 0)
		assert(paddingIs(1, 2, 3, 4), "infinite padding refused")

		this.gap = 1e-7
		assert(this.gap > 0 and math.abs(this.gap - 1e-7) < 1e-12, "a tiny gap is kept exactly: " .. this.gap)
		this.gap = 2.125
		assert(this.gap == 2.125, "gap set")
		this.gap = 0/0
		assert(this.gap == 2.125, "NaN gap refused")
		this.gap = math.huge
		assert(this.gap == 2.125, "infinite gap refused")
		this.gap = -1
		assert(this.gap == 2.125, "negative gap refused")
	)lua";

	void test_script_numeric_setters()
	{
		Fixture f;
		if (!f.load("script_row.xml")) return;
		gui::WindowBase* host = f.find("Host");
		if (!host) return;
		const size_t warningsBefore = f.log.warnings.size();
		bool ok = f.system.getScriptSystem().ExecuteString(s_numericSetterChecks, host, "layout_numeric");
		if (!ok)
			printf("  %s\n", f.system.getScriptSystem().GetLastError().c_str());
		CHECK(ok, "script_numeric_setters Luau assertions");
		CHECK(f.log.warnings.size() >= warningsBefore + 6, "script_numeric_setters refused values warn");

		// the C++ setters refuse the same values
		host->setLayoutGap(3.f);
		host->setLayoutGap(-2.f);
		CHECK(host->getLayoutGap() == 3.f, "script_numeric_setters setLayoutGap refuses a negative gap");
		host->setLayoutPadding(gui::Rect(5, 5, 5, 5));
		host->setLayoutPadding(gui::Rect(5, -5, 5, 5));
		CHECK(host->getLayoutPadding() == gui::Rect(5, 5, 5, 5), "script_numeric_setters setLayoutPadding refuses a negative side");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: layout_test <bin/data directory>\n");
		return 1;
	}

	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_parsers();

	// Task 3: explicit solves
	test_row_basic();
	test_column_align();
	test_child_align_right_bottom();
	test_nested_parent_relative();
	test_fit_root();
	test_percent_and_minmax();
	test_skips();
	test_auto_container_fits();
	test_leaf_with_children_untouched();
	test_non_layout_tree_untouched();
	test_files_without_layout_never_solve();
	test_every_sample_loads_clean();
	test_align_suppressed();
	test_bad_property_logs();
	test_zero_and_overflow();
	test_two_systems();
	test_many_children();

	// Task 4: automatic invalidation, flushed by draw() and loadXml()
	test_solved_on_load();
	test_resize_resolves();
	test_move_does_not_dirty();
	test_hide_show();
	test_add_remove_child();
	test_child_resized_outside();
	test_setter_invalidates();
	test_suspend_resume();
	test_suspend_nested();
	test_list_as_leaf();
	test_reparent_before_flush();
	test_destroy_during_apply();
	test_no_work_when_clean();
	test_handler_resizes_sibling();
	test_fit_root_anchors();
	test_nested_single_pass();
	test_group_lets_shadows_bleed();

	// Task 5: natural sizes and frame window insets
	test_label_fit();
	test_label_wrap_fit();
	test_label_text_change();
	test_button_fit();
	test_checkbox_fit();
	test_editbox_keeps_size();
	test_frame_insets();
	test_frame_template_buttons();
	test_scrollpane_fit_column();

	// Task 6: script bindings
	test_script_bindings();
	test_script_numeric_setters();

	if (g_failures)
	{
		printf("%d check(s) failed\n", g_failures);
		return 1;
	}
	printf("layout_test: all %d checks passed\n", g_checks);
	return 0;
}
