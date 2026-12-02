// The Clay shim on its own: trees built through clay_shim.h, rectangles read
// back. No gui::System, no windows.

#include "src/clay_shim.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace
{
	int g_failures = 0;

	void check(bool cond, const std::string& name)
	{
		if (!cond)
		{
			++g_failures;
			printf("FAIL: %s\n", name.c_str());
		}
	}

	bool near(float a, float b)
	{
		return std::fabs(a - b) < 0.01f;
	}

	void checkRect(int index, float x, float y, float w, float h, const std::string& name)
	{
		float r[4] = { -1.f, -1.f, -1.f, -1.f };
		if (!gg_layout_rect(index, r))
		{
			check(false, name + ": not found");
			return;
		}
		bool ok = near(r[0], x) && near(r[1], y) && near(r[2], w) && near(r[3], h);
		if (!ok)
			printf("  %s: got (%g, %g, %g, %g), want (%g, %g, %g, %g)\n", name.c_str(), r[0], r[1], r[2], r[3], x, y, w, h);
		check(ok, name);
	}

	float rectWidth(int index)
	{
		float r[4] = { 0, 0, -1.f, 0 };
		gg_layout_rect(index, r);
		return r[2];
	}

	gg_layout_axis fixed(float px)
	{
		gg_layout_axis a = { GG_SIZE_FIXED, px, 0.f, 0.f };
		return a;
	}

	gg_layout_axis fit(float mn = 0.f, float mx = 0.f)
	{
		gg_layout_axis a = { GG_SIZE_FIT, 0.f, mn, mx };
		return a;
	}

	gg_layout_axis grow(float mn = 0.f, float mx = 0.f)
	{
		gg_layout_axis a = { GG_SIZE_GROW, 0.f, mn, mx };
		return a;
	}

	gg_layout_axis percent(float p)
	{
		gg_layout_axis a = { GG_SIZE_PERCENT, p, 0.f, 0.f };
		return a;
	}

	gg_layout_node node(gg_layout_axis w, gg_layout_axis h, int direction = GG_DIR_ROW, float pad = 0.f, float gap = 0.f)
	{
		gg_layout_node n = {};
		n.width = w;
		n.height = h;
		n.padLeft = n.padTop = n.padRight = n.padBottom = pad;
		n.gap = gap;
		n.direction = direction;
		n.alignX = GG_ALIGN_START;
		n.alignY = GG_ALIGN_START;
		return n;
	}

	void leaf(int index, gg_layout_node n)
	{
		gg_layout_open(index, &n);
		gg_layout_close();
	}

	std::string g_lastError;
	void onError(const char* text, int length, void*)
	{
		g_lastError.assign(text, (size_t)length);
		printf("[clay] %s\n", g_lastError.c_str());
	}

	void row_fixed_and_grow()
	{
		check(gg_layout_begin(300.f, 100.f, 4) != 0, "row_fixed_and_grow: begin");
		gg_layout_node root = node(fixed(300), fixed(100), GG_DIR_ROW, 10.f, 5.f);
		gg_layout_open(0, &root);
		leaf(1, node(fixed(50), fixed(20)));
		leaf(2, node(grow(), fixed(20)));
		leaf(3, node(fixed(50), fixed(20)));
		gg_layout_close();
		gg_layout_end();
		checkRect(0, 0, 0, 300, 100, "row_fixed_and_grow: root");
		checkRect(1, 10, 10, 50, 20, "row_fixed_and_grow: A");
		checkRect(2, 65, 10, 170, 20, "row_fixed_and_grow: B");
		checkRect(3, 240, 10, 50, 20, "row_fixed_and_grow: C");
	}

	void column_center()
	{
		gg_layout_begin(200.f, 200.f, 2);
		gg_layout_node root = node(fixed(200), fixed(200), GG_DIR_COLUMN);
		root.alignX = GG_ALIGN_CENTER;
		root.alignY = GG_ALIGN_CENTER;
		gg_layout_open(0, &root);
		leaf(1, node(fixed(100), fixed(40)));
		gg_layout_close();
		gg_layout_end();
		checkRect(1, 50, 80, 100, 40, "column_center");
	}

	void fit_root()
	{
		gg_layout_begin(0.f, 0.f, 3);
		gg_layout_node root = node(fit(), fit(), GG_DIR_ROW, 4.f, 2.f);
		gg_layout_open(0, &root);
		leaf(1, node(fixed(30), fixed(10)));
		leaf(2, node(fixed(20), fixed(16)));
		gg_layout_close();
		gg_layout_end();
		checkRect(0, 0, 0, 60, 24, "fit_root: root");
		checkRect(1, 4, 4, 30, 10, "fit_root: first");
		checkRect(2, 36, 4, 20, 16, "fit_root: second");
	}

	void percent_rule()
	{
		gg_layout_begin(200.f, 50.f, 3);
		gg_layout_node root = node(fixed(200), fixed(50));
		gg_layout_open(0, &root);
		leaf(1, node(percent(0.25f), fixed(10)));
		leaf(2, node(grow(), fixed(10)));
		gg_layout_close();
		gg_layout_end();
		check(near(rectWidth(1), 50.f), "percent: 25% is 50");
		check(near(rectWidth(2), 150.f), "percent: grow takes the rest");
	}

	void min_max()
	{
		gg_layout_begin(400.f, 50.f, 2);
		gg_layout_node root = node(fixed(400), fixed(50));
		gg_layout_open(0, &root);
		leaf(1, node(grow(0.f, 120.f), fixed(10)));
		gg_layout_close();
		gg_layout_end();
		check(near(rectWidth(1), 120.f), "min_max: grow stops at max");

		gg_layout_begin(40.f, 50.f, 3);
		root = node(fixed(40), fixed(50));
		gg_layout_open(0, &root);
		gg_layout_node box = node(fit(80.f), fit());
		gg_layout_open(1, &box);
		leaf(2, node(fixed(30), fixed(10)));
		gg_layout_close();
		gg_layout_close();
		gg_layout_end();
		check(near(rectWidth(1), 80.f), "min_max: fit keeps its min even when the parent is smaller");
	}

	void nested()
	{
		gg_layout_begin(200.f, 100.f, 4);
		gg_layout_node root = node(fixed(200), fixed(100), GG_DIR_ROW, 10.f);
		gg_layout_open(0, &root);
		gg_layout_node col = node(fit(), fit(), GG_DIR_COLUMN, 5.f, 4.f);
		gg_layout_open(1, &col);
		leaf(2, node(fixed(20), fixed(10)));
		leaf(3, node(fixed(30), fixed(10)));
		gg_layout_close();
		gg_layout_close();
		gg_layout_end();
		checkRect(1, 10, 10, 40, 34, "nested: column");
		checkRect(2, 15, 15, 20, 10, "nested: first leaf, root-relative");
		checkRect(3, 15, 29, 30, 10, "nested: second leaf, root-relative");
	}

	void capacity_grows()
	{
		const int children = 1500;
		check(gg_layout_begin(0.f, 0.f, children + 1) != 0, "capacity_grows: begin");
		gg_layout_node root = node(fit(), fit(), GG_DIR_COLUMN);
		gg_layout_open(children, &root);
		for (int i = 0; i < children; ++i)
			leaf(i, node(fixed(10), fixed(2)));
		gg_layout_close();
		gg_layout_end();
		check(gg_layout_capacity() >= children + 2, "capacity_grows: capacity");
		checkRect(children - 1, 0, 2998, 10, 2, "capacity_grows: last child");
		checkRect(children, 0, 0, 10, 3000, "capacity_grows: root");
	}

	void reuse_across_solves()
	{
		gg_layout_begin(100.f, 50.f, 2);
		gg_layout_node root = node(fixed(100), fixed(50));
		gg_layout_open(0, &root);
		leaf(1, node(fixed(20), fixed(10)));
		gg_layout_close();
		gg_layout_end();
		checkRect(1, 0, 0, 20, 10, "reuse_across_solves: first solve");

		gg_layout_begin(120.f, 60.f, 2);
		root = node(fixed(120), fixed(60), GG_DIR_ROW, 5.f);
		gg_layout_open(0, &root);
		leaf(1, node(fixed(40), fixed(12)));
		gg_layout_close();
		gg_layout_end();
		checkRect(0, 0, 0, 120, 60, "reuse_across_solves: second root");
		checkRect(1, 5, 5, 40, 12, "reuse_across_solves: second solve");
	}

	void not_found()
	{
		gg_layout_begin(100.f, 50.f, 3);
		gg_layout_node root = node(fixed(100), fixed(50));
		gg_layout_open(0, &root);
		leaf(1, node(fixed(20), fixed(10)));
		leaf(2, node(fixed(20), fixed(10)));
		gg_layout_close();
		gg_layout_end();

		float out[4] = { 7.f, 7.f, 7.f, 7.f };
		check(gg_layout_rect(9999, out) == 0, "not_found: unknown index");
		check(out[0] == 7.f && out[3] == 7.f, "not_found: out untouched");

		// Index 2 existed in the previous solve but not in this one.
		gg_layout_begin(100.f, 50.f, 2);
		gg_layout_open(0, &root);
		leaf(1, node(fixed(20), fixed(10)));
		gg_layout_close();
		gg_layout_end();
		check(gg_layout_rect(2, out) == 0, "not_found: index from an earlier solve");
		check(gg_layout_rect(1, out) != 0, "not_found: index of this solve");
	}

	void shutdown_restart()
	{
		gg_layout_shutdown();
		float out[4];
		check(gg_layout_rect(0, out) == 0, "shutdown_restart: nothing after shutdown");
		check(gg_layout_begin(80.f, 40.f, 2) != 0, "shutdown_restart: begin");
		gg_layout_node root = node(fixed(80), fixed(40), GG_DIR_ROW, 3.f);
		gg_layout_open(0, &root);
		leaf(1, node(fixed(10), fixed(10)));
		gg_layout_close();
		gg_layout_end();
		checkRect(1, 3, 3, 10, 10, "shutdown_restart: solve after restart");
		check(gg_layout_capacity() >= 1024, "shutdown_restart: capacity");
	}

	bool finite(int index)
	{
		float r[4];
		if (!gg_layout_rect(index, r))
			return false;
		for (float v : r)
			if (!std::isfinite(v))
				return false;
		return true;
	}

	/// A column of `count` nodes: the root at `base`, leaves 10 x 2 after it.
	void solveColumn(int base, int count)
	{
		gg_layout_begin(0.f, 0.f, count);
		gg_layout_node root = node(fit(), fit(), GG_DIR_COLUMN);
		gg_layout_open(base, &root);
		for (int i = 1; i < count; ++i)
			leaf(base + i, node(fixed(10), fixed(2)));
		gg_layout_close();
		gg_layout_end();
	}

	void steady_tree_keeps_context()
	{
		// between half the capacity and the capacity: ids are reused, so
		// nothing has to be re-created after the first solve
		gg_layout_shutdown();
		const int before = gg_layout_context_generation();
		const int count = 600;
		for (int pass = 0; pass < 20; ++pass)
		{
			solveColumn(0, count);
			checkRect(count - 1, 0, (count - 2) * 2.f, 10, 2, "steady_tree_keeps_context: last leaf, pass " + std::to_string(pass));
		}
		const int created = gg_layout_context_generation() - before;
		if (created != 1)
			printf("  steady_tree_keeps_context: %d contexts created\n", created);
		check(created == 1, "steady_tree_keeps_context: one context for 20 solves");
	}

	void fresh_indices_stay_correct()
	{
		// every solve uses ids never seen before: the id table must be
		// renewed in time, and every solve still comes out right
		gg_layout_shutdown();
		const int count = 300;
		for (int pass = 0; pass < 60; ++pass)
		{
			const int base = pass * count;
			solveColumn(base, count);
			const std::string tag = ", pass " + std::to_string(pass);
			checkRect(base, 0, 0, 10, (count - 1) * 2.f, "fresh_indices_stay_correct: root" + tag);
			checkRect(base + 1, 0, 0, 10, 2, "fresh_indices_stay_correct: first leaf" + tag);
			checkRect(base + count - 1, 0, (count - 2) * 2.f, 10, 2, "fresh_indices_stay_correct: last leaf" + tag);
			float out[4];
			if (pass > 0)
				check(gg_layout_rect(base - 1, out) == 0, "fresh_indices_stay_correct: the last solve's ids are gone" + tag);
		}
		check(gg_layout_context_generation() > 1, "fresh_indices_stay_correct: the id table was renewed");
	}

	void overflow_no_nan()
	{
		gg_layout_begin(20.f, 20.f, 3);
		gg_layout_node root = node(fixed(20), fixed(20));
		gg_layout_open(0, &root);
		leaf(1, node(fixed(50), fixed(50)));
		leaf(2, node(fixed(50), fixed(50)));
		gg_layout_close();
		gg_layout_end();
		check(finite(0) && finite(1) && finite(2), "overflow_no_nan: children wider than the container");

		gg_layout_begin(0.f, 0.f, 2);
		root = node(fixed(0), fixed(0));
		gg_layout_open(0, &root);
		leaf(1, node(grow(), grow()));
		gg_layout_close();
		gg_layout_end();
		check(finite(0) && finite(1), "overflow_no_nan: zero-size container with a grow child");
	}
}

int main()
{
	gg_layout_set_error_handler(onError, nullptr);

	row_fixed_and_grow();
	column_center();
	fit_root();
	percent_rule();
	min_max();
	nested();
	capacity_grows();
	reuse_across_solves();
	not_found();
	shutdown_restart();
	overflow_no_nan();
	steady_tree_keeps_context();
	fresh_indices_stay_correct();

	gg_layout_shutdown();
	check(g_lastError.empty(), "no Clay errors");

	if (g_failures)
	{
		printf("%d check(s) failed\n", g_failures);
		return 1;
	}
	printf("clay_shim_test: all checks passed\n");
	return 0;
}
