// What a long list of rich rows costs: the heap, the windows, the time to
// make it and to draw and scroll it, for a shop of N goods (10 000 unless
// given) each drawn by guitest/shop_item.xml (a framed panel; a rarity slot,
// the good's icon and icons for its damage type and skill tree; name,
// description and price labels with gold, silver and copper coins; a Buy
// button).
//
//   ListBox      one Label per good, with ListBox::addItem
//   BaseList     one shop_item window tree per good, in a BaseList
//   VirtualList  row windows for the goods in sight only, filled from the
//                game's own data by a binder
//
// Not a test: it checks nothing and is not run by ctest.
// Arguments: the bin/data directory, then N.

#include "guilib.h"
#include "src/imagebox.h"
#include "src/memorystats.h"
#include "src/label.h"
#include "src/list.h"
#include "src/scrollpane.h"
#include "src/slider.h"
#include "src/virtuallist.h"
#include "test_support.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#if defined(__APPLE__)
#	include <malloc/malloc.h>
#elif defined(__GLIBC__)
#	include <malloc.h>
#endif

using namespace test_support;

namespace
{
	std::string g_root;

	// bytes the process has allocated and not freed
	size_t heapInUse()
	{
#if defined(__APPLE__)
		malloc_statistics_t stats;
		malloc_zone_statistics(nullptr, &stats);
		return stats.size_in_use;
#elif defined(__GLIBC__)
		struct mallinfo2 mi = mallinfo2();
		return mi.uordblks + mi.hblkhd;
#else
		return 0;
#endif
	}

	double now()
	{
		using namespace std::chrono;
		return duration<double>(steady_clock::now().time_since_epoch()).count();
	}

	size_t countWindows(const gui::WindowBase& wnd)
	{
		size_t n = 1;
		for (const auto& child : wnd.getChildren())
			n += countWindows(*child);
		return n;
	}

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
			log.quiet = true;
		}
	};

	// the game's own data about its goods
	struct Good
	{
		std::string name;
		std::string description;
		int price;
	};

	std::vector<Good> makeGoods(int n)
	{
		std::vector<Good> goods;
		goods.reserve((size_t)n);
		for (int i = 0; i < n; ++i)
			goods.push_back({ "Good #" + std::to_string(i), "A fine thing, number " + std::to_string(i), 10 + (i * 7919) % 99990 });
		return goods;
	}

	void setText(gui::WindowBase& row, const char* path, const std::string& text)
	{
		if (auto label = std::dynamic_pointer_cast<gui::Label>(row.find(path)))
			label->setText(text);
	}

	void fill(gui::WindowBase& row, const Good& good)
	{
		static const char* kinds[] = { "Sword", "Shield", "Potion", "Scroll", "Ring", "Helmet", "Bow", "Arrow" };
		setText(row, "Name", good.name);
		setText(row, "Description", good.description);
		setText(row, "Price.Gold", std::to_string(good.price / 10000));
		setText(row, "Price.Silver", std::to_string(good.price / 100 % 100));
		setText(row, "Price.Copper", std::to_string(good.price % 100));
		if (auto icon = std::dynamic_pointer_cast<gui::ImageBox>(row.child("Icon")))
			icon->setImage(kinds[good.price % 8]);
	}

	struct Result
	{
		const char* name;
		size_t heap = 0;
		size_t windows = 0;
		double make = 0.;
		double firstDraw = 0.;
		double scroll = 0.;		// per scroll step and draw, over the whole list
		int steps = 0;
	};

	// Scrolls the pane from top to bottom a third of its height at a time,
	// drawing each step.
	void scrollThrough(Fixture& fx, gui::ScrollPane& pane, Result& r)
	{
		gui::WindowBase* target = pane.getTarget();
		gui::ScrollBar* bar = dynamic_cast<gui::ScrollBar*>(pane.child("scrollbar").get());
		if (!target || !bar)
			return;
		const float range = target->getSize().height - pane.getSize().height;
		const float step = pane.getSize().height / 3.f;
		const double t0 = now();
		int steps = 0;
		for (float at = step; range > 0.f && at <= range + step; at += step)
		{
			bar->setScrollPosition((std::min)(at, range) / range);
			fx.system.draw();
			++steps;
		}
		r.scroll = steps ? (now() - t0) / steps : 0.;
		r.steps = steps;
	}

	// The first row loads what every row shares (fonts, imagesets): a
	// cost paid once, whatever the count, kept out of the measure.
	size_t warmUp(Fixture& fx)
	{
		const size_t before = heapInUse();
		gui::WindowBase* row = fx.system.loadXml(fx.system.getRootWindow(), "guitest/shop_item.xml");
		fx.system.draw();
		if (row)
			fx.system.getRootWindow().remove(row->ptr());
		fx.system.draw();
		return heapInUse() - before;
	}

	size_t g_shared = 0;
	gui::MemoryStats g_sharedStats;

	gui::ScrollPane* pane(Fixture& fx)
	{
		return dynamic_cast<gui::ScrollPane*>(fx.system.getRootWindow().child("Pane").get());
	}

	Result runListBox(int n, const std::vector<Good>& goods)
	{
		Result r;
		r.name = "ListBox (text)";
		Fixture fx;
		fx.system.loadXml("guitest/shop_baselist.xml");
		g_shared = warmUp(fx);
		g_sharedStats = fx.system.getMemoryStats();
		const size_t before = heapInUse();
		const double t0 = now();
		// a ListBox made the way a script makes one, in place of the BaseList
		gui::ScrollPane* p = pane(fx);
		gui::WindowBase* box = fx.system.loadXml(*p, "base/listbox.xml");
		gui::ListBox* list = dynamic_cast<gui::ListBox*>(box);
		box->setSize(gui::Size(362.f, 1.f));
		p->setTarget(box);
		list->suspendLayout();
		for (int i = 0; i < n; ++i)
			list->addItem(goods[(size_t)i].name);
		list->resumeLayout();
		r.make = now() - t0;
		r.heap = heapInUse() - before;
		r.windows = countWindows(*box);
		const double t1 = now();
		fx.system.draw();
		r.firstDraw = now() - t1;
		scrollThrough(fx, *p, r);
		return r;
	}

	Result runBaseList(int n, const std::vector<Good>& goods)
	{
		Result r;
		r.name = "BaseList (shop rows)";
		Fixture fx;
		fx.system.loadXml("guitest/shop_baselist.xml");
		warmUp(fx);
		gui::ScrollPane* p = pane(fx);
		gui::WindowBase* list = p->getTarget();
		const size_t before = heapInUse();
		const double t0 = now();
		list->suspendLayout();
		for (int i = 0; i < n; ++i)
		{
			gui::WindowBase* row = fx.system.loadXml(*list, "guitest/shop_item.xml");
			if (row)
				fill(*row, goods[(size_t)i]);
		}
		list->resumeLayout();
		r.make = now() - t0;
		r.heap = heapInUse() - before;
		r.windows = countWindows(*list);
		const double t1 = now();
		fx.system.draw();
		r.firstDraw = now() - t1;
		scrollThrough(fx, *p, r);
		return r;
	}

	Result runVirtualList(int n, const std::vector<Good>& goods)
	{
		Result r;
		r.name = "VirtualList (shop rows)";
		Fixture fx;
		fx.system.loadXml("guitest/shop.xml");
		warmUp(fx);
		gui::ScrollPane* p = pane(fx);
		gui::VirtualList* list = dynamic_cast<gui::VirtualList*>(p->getTarget());
		const size_t before = heapInUse();
		const double t0 = now();
		list->setBinder([&goods](gui::WindowBase& row, int index) { fill(row, goods[(size_t)index]); });
		list->setItemCount(n);
		r.make = now() - t0;
		r.heap = heapInUse() - before;
		r.windows = countWindows(*list);
		const double t1 = now();
		fx.system.draw();
		r.firstDraw = now() - t1;
		scrollThrough(fx, *p, r);
		return r;
	}

	void print(const Result& r, int n)
	{
		printf("%-24s %9.2f MB %8.0f B/item %8zu windows %9.1f ms make %8.2f ms draw %8.3f ms/scroll (%d steps)\n",
			r.name, (double)r.heap / (1024. * 1024.), (double)r.heap / n, r.windows,
			r.make * 1000., r.firstDraw * 1000., r.scroll * 1000., r.steps);
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: list_memory_bench <bin/data> [items]\n");
		return 2;
	}
	g_root = argv[1];
	if (!g_root.empty() && g_root.back() != '/')
		g_root += '/';
	const int n = argc > 2 ? atoi(argv[2]) : 10000;

	const size_t beforeGoods = heapInUse();
	const std::vector<Good> goods = makeGoods(n);
	printf("%d goods; the game's own data about them: %.2f MB\n", n,
		(double)(heapInUse() - beforeGoods) / (1024. * 1024.));

	const Result listBox = runListBox(n, goods);
	printf("loaded once for any number of rows (fonts, imagesets): %.2f MB, not counted below\n",
		(double)g_shared / (1024. * 1024.));
	const double mb = 1024. * 1024.;
	printf("  the GUI's own count: fonts %.2f MB (%zu), textures %.2f MB (%zu), imagesets %.2f MB, script %.2f MB\n",
		(double)g_sharedStats.fonts.bytes / mb, g_sharedStats.fonts.count,
		(double)g_sharedStats.textures.bytes / mb, g_sharedStats.textures.count,
		(double)g_sharedStats.imagesets.bytes / mb, (double)g_sharedStats.scriptBytes / mb);
	print(listBox, n);
	print(runBaseList(n, goods), n);
	print(runVirtualList(n, goods), n);
	return 0;
}
