// VirtualList: keeps row windows only for the items in sight, hands them
// over as the list scrolls (filling only the rows that change items),
// selects by index with the mouse and the keys, scrolls the selection into
// sight, lays a grid out in columns, follows a new item count, and lets a
// script fill the rows through On_BindItem.
// Argument: the bin/data directory.

#include "guilib.h"
#include "src/button.h"
#include "src/eventtypes.h"
#include "src/label.h"
#include "src/properties.h"
#include "src/propertytable.h"
#include "src/scrollpane.h"
#include "src/slider.h"
#include "src/states.h"
#include "src/virtuallist.h"
#include "test_support.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace test_support;
using K = gui::EventArgs;

namespace
{
	std::string g_root;
	// the height of a row of guitest/shop_item.xml
	const float H = 84.f;

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;

		gui::ScrollPane* pane = nullptr;
		gui::VirtualList* list = nullptr;
		std::vector<int> bound;	// every index the binder was asked for

		explicit Fixture(const char* layout = "guitest/shop.xml")
			: fs(std::make_shared<DiskFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
			log.quiet = true;
			renderer.setOriginalSize(renderer.getViewportSize());
			gui::event resized = { 0 };
			resized.type = gui::event_viewport_resize;
			system.handle_event(resized);

			system.loadXml(layout);
			pane = dynamic_cast<gui::ScrollPane*>(system.getRootWindow().child("Pane").get());
			list = pane ? dynamic_cast<gui::VirtualList*>(pane->getTarget()) : nullptr;
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		void useBinder()
		{
			list->setBinder([this](gui::WindowBase& row, int index)
			{
				bound.push_back(index);
				if (auto name = std::dynamic_pointer_cast<gui::Label>(row.child("Name")))
					name->setText("Good " + std::to_string(index));
			});
			bound.clear();
		}

		std::string nameIn(int index) const
		{
			gui::WindowBase* row = list->getItemWindow(index);
			if (!row)
				return std::string();
			auto name = std::dynamic_pointer_cast<gui::Label>(row->child("Name"));
			return name ? name->getText() : std::string();
		}

		gui::ScrollBar* bar() const
		{
			return dynamic_cast<gui::ScrollBar*>(pane->child("scrollbar").get());
		}

		// scrolls the list so that `offset` of it is at the pane's top
		void scrollTo(float offset)
		{
			const float range = list->getSize().height - pane->getSize().height;
			bar()->setScrollPosition(offset / range);
		}

		void key(K::Keys k)
		{
			gui::event e = { 0 };
			e.type = gui::event_keyboard | gui::event_key_down;
			e.keyboard.key = k;
			system.handle_event(e);
			e.type = gui::event_keyboard | gui::event_key_up;
			system.handle_event(e);
		}

		void click(float x, float y)
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_move;
			e.mouse.x = (int)x;
			e.mouse.y = (int)y;
			system.handle_event(e);
			e = gui::event{};
			e.type = gui::event_mouse | gui::mouse_button | gui::event_key_down;
			e.mouse.button = gui::button_left;
			system.handle_event(e);
			e.type = gui::event_mouse | gui::mouse_button | gui::event_key_up;
			system.handle_event(e);
		}

		void mouse(float x, float y, int button_state = -1)
		{
			gui::event e = { 0 };
			e.type = gui::event_mouse | gui::mouse_move;
			e.mouse.x = (int)x;
			e.mouse.y = (int)y;
			system.handle_event(e);
			if (button_state < 0)
				return;
			e = gui::event{};
			e.type = gui::event_mouse | gui::mouse_button | (button_state ? gui::event_key_down : gui::event_key_up);
			e.mouse.button = gui::button_left;
			system.handle_event(e);
		}

		size_t windowsInList() const
		{
			size_t n = 0;
			std::vector<const gui::WindowBase*> todo{ list };
			while (!todo.empty())
			{
				const gui::WindowBase* w = todo.back();
				todo.pop_back();
				++n;
				for (const auto& c : w->getChildren())
					todo.push_back(c.get());
			}
			return n;
		}
	};

	void test_rows_for_the_view_only()
	{
		Fixture fx;
		CHECK(fx.list != nullptr, "shop.xml has a VirtualList in its pane");
		if (!fx.list)
			return;
		fx.useBinder();
		fx.list->setItemCount(10000);

		// 336 units of 84-unit rows: four rows in sight
		CHECK(fx.list->getItemHeight() == H, "rows take the template's height");
		CHECK(fx.list->getSize().height == H * 10000.f, "the list is as tall as all of its rows");
		CHECK(fx.list->getShownCount() == 4, "four rows in sight");
		CHECK(fx.list->getRowWindowCount() <= 5, "no more row windows than the view holds");
		CHECK(fx.windowsInList() < 120, "the windows of a few rows, not of 10 000");
		CHECK(fx.nameIn(0) == "Good 0" && fx.nameIn(3) == "Good 3", "the binder filled the rows in sight");
		CHECK(fx.list->getItemWindow(4) == nullptr, "an item out of sight has no window");

		fx.system.draw();
		const int made = fx.list->getRowWindowCount();

		// to the end: the same windows show the last items
		fx.scrollTo(H * 10000.f - 4.f * H);
		CHECK(fx.list->getFirstShown() == 9996, "the last four items are in sight at the end");
		CHECK(fx.nameIn(9999) == "Good 9999", "the last item is filled");
		CHECK(fx.list->getRowWindowCount() == made, "scrolling makes no new windows");
		fx.system.draw();
	}

	void test_scroll_rebinds_only_new_items()
	{
		Fixture fx;
		fx.useBinder();
		fx.list->setItemCount(1000);
		fx.bound.clear();

		// one row down: one item leaves, one comes in
		fx.scrollTo(H);
		CHECK(fx.list->getFirstShown() == 1, "one row down shows item 1 first");
		CHECK(fx.bound.size() == 1 && fx.bound[0] == 4, "only the item that came in is filled");

		// half a row more: items 1 to 5 are partly in sight
		fx.bound.clear();
		fx.scrollTo(1.5f * H);
		CHECK(fx.list->getShownCount() == 5, "a row cut at each end makes five in sight");
		CHECK(fx.bound.size() == 1 && fx.bound[0] == 5, "the row cut at the bottom is filled");

		// refresh() fills every row in sight again
		fx.bound.clear();
		fx.list->refresh();
		CHECK(fx.bound.size() == 5, "refresh fills every row in sight");
		fx.bound.clear();
		fx.list->refreshItem(3);
		fx.list->refreshItem(500);
		CHECK(fx.bound.size() == 1 && fx.bound[0] == 3, "refreshItem fills one row, and none out of sight");
	}

	void test_selection_and_keys()
	{
		Fixture fx;
		fx.useBinder();
		fx.list->setItemCount(10000);

		fx.list->setSelectedIndex(5000);
		CHECK(fx.list->getSelectedIndex() == 5000, "item 5000 is selected");
		gui::WindowBase* row = fx.list->getItemWindow(5000);
		CHECK(row != nullptr, "selecting an item scrolls it into sight");
		CHECK(row && row->hasState(gui::State::Checked), "the selected item's row is Checked");
		gui::WindowBase* other = fx.list->getItemWindow(fx.list->getFirstShown() == 5000 ? 5001 : 4999);
		CHECK(other && !other->hasState(gui::State::Checked), "the other rows are not");

		fx.system.queryInputFocus(fx.list);
		fx.key(K::K_DOWN);
		CHECK(fx.list->getSelectedIndex() == 5001, "Down selects the next item");
		CHECK(fx.list->getItemWindow(5001) != nullptr, "and keeps it in sight");
		CHECK(row && !row->hasState(gui::State::Checked), "the row left behind is no longer Checked");
		fx.key(K::K_END);
		CHECK(fx.list->getSelectedIndex() == 9999, "End selects the last item");
		CHECK(fx.list->getItemWindow(9999) != nullptr, "the last item is in sight");
		fx.key(K::K_HOME);
		CHECK(fx.list->getSelectedIndex() == 0, "Home selects the first");
		CHECK(fx.list->getFirstShown() == 0, "the list is back at its top");
		fx.key(K::K_NEXT);
		// a page is the pane's four rows less one
		CHECK(fx.list->getSelectedIndex() == 3, "Page Down moves a page");

		// a count that leaves the selection out drops it
		fx.list->setItemCount(3);
		CHECK(fx.list->getSelectedIndex() == -1, "a selection past the new end is dropped");
		CHECK(fx.list->getSize().height == 3 * H, "the list shrinks to its rows");
		CHECK(fx.list->getShownCount() == 3, "three rows show");
		CHECK(fx.list->getItemWindow(4) == nullptr, "the rows past the end are gone");
		fx.list->setItemCount(0);
		CHECK(fx.list->getShownCount() == 0, "an empty list shows no rows");
		fx.system.draw();
	}

	// A change of the rows' size moves the windows in sight even when the
	// same items stay in sight.
	void test_resize()
	{
		Fixture fx;
		fx.useBinder();
		fx.list->setItemCount(100);
		fx.system.draw();
		fx.list->setSize(gui::Size(300.f, fx.list->getSize().height));
		gui::WindowBase* row = fx.list->getItemWindow(0);
		CHECK(row && row->getSize().width == 300.f, "a narrower list makes its rows narrower");
		fx.list->setItemHeight(60.f);
		row = fx.list->getItemWindow(1);
		CHECK(row && row->getArea().m_top == 60.f && row->getSize().height == 60.f, "a new row height moves and sizes the rows");
		CHECK(fx.list->getSize().height == 6000.f, "and the list's height");
		fx.bound.clear();
		fx.system.draw();
		fx.system.draw();
		CHECK(fx.bound.empty(), "a frame with nothing moved fills no row");
	}

	void test_mouse()
	{
		Fixture fx;
		fx.useBinder();
		fx.list->setItemCount(100);
		fx.system.draw();

		// on row 2, away from its Buy button
		fx.click(20.f, 2 * H + 30.f);
		CHECK(fx.list->getSelectedIndex() == 2, "a click on a row selects its item");

		// the Buy button of the row showing item 3 knows its item
		gui::WindowBase* row = fx.list->getItemWindow(3);
		gui::WindowBase* buy = row ? row->child("Buy").get() : nullptr;
		CHECK(buy != nullptr, "the row has its Buy button");
		CHECK(fx.list->getItemIndex(buy) == 3, "a window in a row tells its item");
		CHECK(fx.list->getItemIndex(fx.list) == -1, "the list itself is in no row");
		fx.click(300.f, 3 * H + 30.f);
		CHECK(fx.list->getSelectedIndex() == 2, "the Buy button takes its own click");

		// scrolled, the same place is another item
		fx.scrollTo(H * 50.f);
		fx.system.draw();
		fx.click(20.f, 30.f);
		CHECK(fx.list->getSelectedIndex() == 50, "a click after scrolling selects the item under it");
	}

	void test_grid()
	{
		Fixture fx;
		fx.useBinder();
		fx.list->setColumns(3);
		fx.list->setColumnWidth(120.f);
		fx.list->setItemHeight(80.f);
		fx.list->setItemCount(1000);

		const gui::Rect area = fx.list->getItemArea(4);
		CHECK(area.m_left == 120.f && area.m_top == 80.f, "item 4 is in the second row, second column");
		CHECK(area.getWidth() == 120.f && area.getHeight() == 80.f, "a cell is a column wide and a row tall");
		// 336 units of 80-unit rows: five rows of three, the last cut
		CHECK(fx.list->getShownCount() == 15, "five rows of three in sight");
		CHECK(fx.list->getSize().height == 334.f * 80.f, "334 rows for 1000 items");
		gui::WindowBase* row = fx.list->getItemWindow(4);
		CHECK(row && row->getArea() == area, "the window of item 4 sits in its cell");

		fx.system.queryInputFocus(fx.list);
		fx.list->setSelectedIndex(4);
		fx.key(K::K_RIGHT);
		CHECK(fx.list->getSelectedIndex() == 5, "Right moves along the row");
		fx.key(K::K_DOWN);
		CHECK(fx.list->getSelectedIndex() == 8, "Down moves a row: three items");
		fx.list->setSelectedIndex(999);
		CHECK(fx.list->getItemWindow(999) != nullptr, "the last item, alone in its row, is in sight");
		fx.system.draw();
	}

	void test_script_binding()
	{
		Fixture fx("guitest/layout/virtuallist_script.xml");
		CHECK(fx.list != nullptr, "the script layout has a VirtualList");
		if (!fx.list)
			return;
		CHECK(fx.list->getItemCount() == 500, "ItemCount comes from the layout");
		CHECK(fx.list->getItemHeight() == 40.f, "ItemHeight comes from the layout");
		CHECK(fx.nameIn(0) == "Lua good 0", "On_BindItem fills a row");
		fx.scrollTo(40.f * 100.f);
		CHECK(fx.nameIn(100) == "Lua good 100", "and the rows that come in on scrolling");

		fx.system.queryInputFocus(fx.list);
		fx.list->setSelectedIndex(102);
		fx.key(K::K_RETURN);
		auto clicked = std::dynamic_pointer_cast<gui::Label>(fx.system.getRootWindow().child("Clicked"));
		CHECK(clicked && clicked->getText() == "clicked 102", "Return sends On_ItemClicked with the index");
		fx.system.draw();
	}

	// A binder may change the list it fills. The pass under way stops, and
	// the next one fills the rows again from what the list is now.
	void test_binder_changes_list()
	{
		{
			Fixture fx;
			fx.list->setItemCount(100);
			fx.system.draw();
			bool once = false;
			fx.list->setBinder([&](gui::WindowBase&, int)
			{
				if (!once)
				{
					once = true;
					fx.list->setItemTemplate("guitest/tooltip.xml");
				}
			});
			fx.system.draw();
			gui::WindowBase* row = fx.list->getItemWindow(0);
			CHECK(row && row->getSize().height == 22.f, "a template set by the binder makes the rows");
			CHECK(fx.list->getSize().height == 2200.f, "and sizes the list");
		}
		{
			Fixture fx;
			fx.list->setItemCount(100);
			fx.system.draw();
			std::vector<int> seen;
			fx.list->setBinder([&](gui::WindowBase&, int index)
			{
				seen.push_back(index);
				if (fx.list->getItemCount() == 100)
					fx.list->setItemCount(2);
			});
			fx.system.draw();
			CHECK(fx.list->getSize().height == 2 * H, "a count set by the binder sizes the list");
			CHECK(fx.list->getShownCount() == 2 && fx.list->getItemWindow(2) == nullptr, "and shows only its items");
			bool past = false;
			for (size_t i = 1; i < seen.size(); ++i)
				past = past || seen[i] >= 2;
			CHECK(!past, "no item past the new count is filled");
		}
		{
			Fixture fx;
			fx.list->setItemCount(100);
			fx.system.draw();
			int second = 0;
			fx.list->setBinder([&](gui::WindowBase&, int)
			{
				fx.list->setBinder([&](gui::WindowBase&, int) { ++second; });
			});
			fx.system.draw();
			CHECK(second >= 4, "a binder set by the binder fills the rows");
		}
	}

	// The focus in a row that starts showing another item, or hides, goes
	// back to the list: a key must not work a Buy button for another good.
	void test_focus_leaves_reused_rows()
	{
		Fixture fx;
		fx.useBinder();
		fx.list->setItemCount(100);
		fx.system.draw();
		gui::WindowBase* row = fx.list->getItemWindow(0);
		gui::WindowBase* buy = row ? row->child("Buy").get() : nullptr;
		if (!CHECK(buy != nullptr, "item 0's row has a Buy button"))
			return;
		fx.system.queryInputFocus(buy);
		CHECK(fx.system.getWindowWithFocus() == buy, "the Buy button of item 0 has the focus");
		// item 1 is in sight before and after: its row keeps the focus
		gui::WindowBase* row1 = fx.list->getItemWindow(1);
		gui::WindowBase* buy1 = row1 ? row1->child("Buy").get() : nullptr;
		fx.system.queryInputFocus(buy1);
		fx.scrollTo(H * 0.5f);
		CHECK(buy1 && fx.system.getWindowWithFocus() == buy1, "a row that keeps its item keeps the focus");
		// two rows down, item 1's row goes to another item
		fx.scrollTo(H * 2.f);
		CHECK(fx.list->getItemWindow(1) == nullptr, "item 1 is out of sight");
		CHECK(fx.system.getWindowWithFocus() == fx.list, "the focus goes back to the list");
		fx.system.draw();
	}

	void test_cancel_pending_input()
	{
		Fixture fx;
		fx.useBinder();
		fx.list->setItemCount(100);
		fx.system.draw();
		auto button = [&](int index) {
			auto* row = fx.list->getItemWindow(index);
			return row ? dynamic_cast<gui::Button*>(row->child("Buy").get()) : nullptr;
		};
		auto* first = button(0);
		auto* next = button(1);
		if (!CHECK(first && next, "two Buy buttons"))
			return;
		int bought = -1;
		struct : gui::events::listener
		{
		} shopper;
		shopper.subscribe<gui::events::ClickEvent>([&](gui::events::ClickEvent) { bought = fx.list->getItemIndex(first); }, first);

		fx.mouse(300.f, 30.f, 1);
		CHECK(fx.system.getCaptureWindow() == first, "pressing Buy captures the mouse");
		fx.scrollTo(H);
		fx.system.draw();
		CHECK(fx.list->getItemIndex(first) == 4 && !fx.system.isInputCaptured(), "recycling Buy cancels its capture");
		fx.mouse(300.f, 3 * H + 30.f, 0);
		CHECK(bought == -1, "the old press cannot buy another item");
		fx.click(300.f, 3 * H + 30.f);
		CHECK(bought == 4, "a new click buys the item in the recycled row");

		fx.scrollTo(0.f);
		fx.system.draw();
		int clicks = 0;
		struct : gui::events::listener
		{
		} listener;
		listener.subscribe<gui::events::ClickEvent>([&](gui::events::ClickEvent) { ++clicks; }, next);
		fx.system.queryInputFocus(first);
		gui::event key = { 0 };
		key.type = gui::event_keyboard | gui::event_key_down;
		key.keyboard.key = K::K_SPACE;
		fx.system.handle_event(key);
		fx.key(K::K_TAB);
		CHECK(fx.system.getWindowWithFocus() == next, "Tab focuses the next Buy button");
		key.type = gui::event_keyboard | gui::event_key_up;
		fx.system.handle_event(key);
		CHECK(clicks == 0 && first->getState() != gui::Button::Pushed, "a Space press ends when focus moves");
		fx.key(K::K_SPACE);
		CHECK(clicks == 1, "the next button accepts its own Space press");
		fx.pane->setVisible(false);
		fx.key(K::K_SPACE);
		CHECK(clicks == 1 && !fx.system.getWindowWithFocus(), "hiding the pane releases keyboard focus");
		CHECK(!fx.system.queryInputFocus(next), "a hidden child cannot reclaim focus");
	}

	// Follow item identities across a sequence of overlapping and disjoint
	// views. A press stays canceled even if its item scrolls back into view.
	void test_seeded_shop_input()
	{
		Fixture fx;
		fx.useBinder();
		constexpr int rows = 4;
		constexpr int count = 20;
		fx.list->setItemCount(count);
		fx.system.draw();

		const auto buy = [&](int index) {
			auto* row = fx.list->getItemWindow(index);
			return row ? row->child("Buy").get() : nullptr;
		};
		std::vector<int> purchases;
		gui::events::listener listener;
		for (int i = 0; i < rows; ++i)
		{
			auto* button = buy(i);
			if (!CHECK(button, "shop: each row has a Buy button"))
				return;
			listener.subscribe<gui::events::ClickEvent>([&, button](gui::events::ClickEvent) { purchases.push_back(fx.list->getItemIndex(button)); }, button);
		}

		constexpr unsigned seed = 8404;
		std::mt19937 rng(seed);
		int top = 0;
		for (int step = 0; step < 128; ++step)
		{
			const int item = top + static_cast<int>(rng() % rows);
			const bool keyboard = rng() % 2 == 0;
			auto* button = buy(item);
			auto expect = [&](bool ok, const char* what) {
				if (CHECK(ok, what))
					return true;
				printf("  seed=%u step=%d input=%s item=%d top=%d clicks=%zu last=%d\n", seed, step, keyboard ? "Space" : "mouse", item, top,
					purchases.size(), purchases.empty() ? -1 : purchases.back());
				return false;
			};
			purchases.clear();
			if (!expect(button, "shop: the chosen item is visible"))
				return;
			gui::event key = { 0 };
			key.type = gui::event_keyboard | gui::event_key_down;
			key.keyboard.key = K::K_SPACE;
			if (keyboard)
			{
				fx.system.queryInputFocus(button);
				fx.system.handle_event(key);
			}
			else
				fx.mouse(300.f, 30.f + H * static_cast<float>(item - top), 1);

			bool active = true;
			const int moves = static_cast<int>(rng() % 4);
			for (int move = 0; move <= moves; ++move)
			{
				if (move)
				{
					const int shift = rng() % 2 == 0 ? 1 : -1;
					top = rng() % 3 == 0 ? static_cast<int>(rng() % (count - rows + 1)) : std::clamp(top + shift, 0, count - rows);
					fx.scrollTo(H * static_cast<float>(top));
					fx.system.draw();
					active = active && item >= top && item < top + rows;
				}
				if (!expect(fx.system.getWindowWithFocus() == (active ? button : fx.list), "shop: focus stays with the item until it leaves"))
					return;
				if (!expect(fx.system.getCaptureWindow() == (active && !keyboard ? button : nullptr), "shop: only a live mouse press holds capture"))
					return;
				if (!expect(purchases.empty(), "shop: no purchase before release"))
					return;
			}

			if (keyboard)
			{
				key.type = gui::event_keyboard | gui::event_key_up;
				fx.system.handle_event(key);
			}
			else
			{
				// Aim at the same physical button even if it now sells a different item.
				const int row = fx.list->getItemIndex(button) - top;
				fx.mouse(300.f, 30.f + H * static_cast<float>(row), 0);
			}
			if (!expect(!fx.system.isInputCaptured(), "shop: release ends capture"))
				return;
			const bool boughtItem = purchases.size() == 1 && purchases.front() == item;
			if (!expect(active ? boughtItem : purchases.empty(), "shop: only a continuous press buys its original item"))
				return;
		}
	}

	// The rows are filled before the window tree is drawn: a binder may add
	// windows anywhere, and a list nobody sees fills nothing.
	void test_fill_before_draw()
	{
		Fixture fx;
		fx.useBinder();
		fx.list->setItemCount(100);
		fx.system.draw();
		gui::WindowBase& root = fx.system.getRootWindow();
		int added = 0;
		fx.list->setBinder([&](gui::WindowBase&, int)
		{
			if (fx.system.loadXml(root, "guitest/tooltip.xml"))
				++added;
		});
		// setBinder filled the rows in sight already
		const size_t before = root.getChildren().size();
		added = 0;
		for (int i = 1; i <= 20; ++i)
		{
			fx.scrollTo(H * (float)i * 3.f);
			fx.system.draw();
		}
		CHECK(added > 0 && root.getChildren().size() == before + (size_t)added, "windows a binder adds to the root are all there");

		std::vector<int> seen;
		fx.list->setBinder([&](gui::WindowBase&, int index) { seen.push_back(index); });
		fx.pane->setVisible(false);
		seen.clear();
		fx.list->setItemHeight(40.f);
		fx.system.draw();
		CHECK(seen.empty(), "a hidden list fills no row as frames are drawn");
		fx.pane->setVisible(true);
		fx.system.draw();
		CHECK(!seen.empty(), "shown again, it fills the rows in sight");
	}

	// A click is a press and a release on the same item.
	void test_press_and_release()
	{
		Fixture fx;
		fx.useBinder();
		fx.list->setColumns(3);
		fx.list->setColumnWidth(120.f);
		fx.list->setItemCount(100);
		fx.system.draw();
		int clicks = 0;
		struct : gui::events::listener {} l;
		l.subscribe<gui::events::ClickEvent>([&](gui::events::ClickEvent) { ++clicks; }, fx.list);
		fx.list->setSelectedIndex(1);
		// the strip right of the third column is the list's, and no item
		fx.mouse(370.f, 30.f, 1);
		fx.mouse(180.f, 30.f, 0);
		CHECK(fx.list->getSelectedIndex() == 1, "a press by no item keeps the selection");
		CHECK(clicks == 0, "a release on the selected item after a press elsewhere is no click");
		fx.mouse(180.f, 30.f, 1);
		fx.mouse(180.f, 30.f, 0);
		CHECK(clicks == 1, "a press and release on it is");
		fx.mouse(180.f, 30.f, 1);
		fx.mouse(600.f, 30.f, 0);
		fx.mouse(600.f, 30.f, 1);
		fx.mouse(180.f, 30.f, 0);
		CHECK(clicks == 1 && !fx.system.isInputCaptured(), "separate gestures never join into a row click");
		fx.mouse(180.f, 30.f, 1);
		fx.system.queryCaptureInput(nullptr);
		fx.mouse(180.f, 30.f, 0);
		CHECK(clicks == 1, "losing capture cancels the press");
	}

	// A binder that resizes the list: the rows take the new width on the
	// next pass, not when the list is next resized.
	void test_resize_during_fill()
	{
		Fixture fx;
		fx.list->setItemCount(100);
		fx.system.draw();
		bool once = false;
		fx.list->setBinder([&](gui::WindowBase&, int)
		{
			if (!once)
			{
				once = true;
				fx.list->setSize(gui::Size(300.f, fx.list->getSize().height));
			}
		});
		fx.system.draw();
		gui::WindowBase* first = fx.list->getItemWindow(0);
		gui::WindowBase* last = fx.list->getItemWindow(3);
		CHECK(first && first->getSize().width == 300.f && last && last->getSize().width == 300.f,
			"rows take the width the binder gave the list");
	}

	void test_property_registry()
	{
		Fixture fx;
		gui::PropertyTable& t = gui::PropertyTable::instance();
		const props::object_ref owner = gui::windowProperties(*fx.list);
		const props::property* count = t.entry(t.find(*fx.list, "ItemCount")).prop;
		const props::property* height = t.entry(t.find(*fx.list, "ItemHeight")).prop;
		if (!CHECK(count && height, "ItemCount and ItemHeight are properties"))
			return;
		CHECK(gui::setPropertyText(*count, owner, "42") && fx.list->getItemCount() == 42, "ItemCount set from text");
		CHECK(!gui::setPropertyText(*count, owner, "-1"), "and not below 0");
		CHECK(gui::propertyText(*height, owner) == "84", "ItemHeight reads the template's height");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: virtuallist_test <bin/data>\n");
		return 2;
	}
	g_root = argv[1];
	if (!g_root.empty() && g_root.back() != '/')
		g_root += '/';

	test_rows_for_the_view_only();
	test_scroll_rebinds_only_new_items();
	test_selection_and_keys();
	test_resize();
	test_binder_changes_list();
	test_focus_leaves_reused_rows();
	test_cancel_pending_input();
	test_seeded_shop_input();
	test_fill_before_draw();
	test_press_and_release();
	test_resize_during_fill();
	test_mouse();
	test_grid();
	test_script_binding();
	test_property_registry();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
