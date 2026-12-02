#include "stdafx.h"
#include "layout.h"

#include "window.h"
#include "system.h"
#include "clay_shim.h"

#include <cmath>

namespace gui
{
	/// The one way into WindowBase's private apply methods.
	struct LayoutAccess
	{
		static unsigned int place(WindowBase& wnd, const Rect& area) { return wnd.placeByLayout(area); }
		static void notify(WindowBase& wnd, unsigned int changes, bool root) { wnd.notifyLaidOut(changes, root); }
	};

	namespace
	{
		/// One window taking part in a solve, in depth-first order.
		struct Entry
		{
			window_ptr wnd;
			int parent;        // index of the parent's entry; -1 for the root
			int subtree;       // number of entries below this one
			gg_layout_node node;
		};

		gg_layout_axis axis(int kind, float value = 0.f, float mn = 0.f, float mx = 0.f)
		{
			gg_layout_axis a;
			a.kind = kind;
			a.value = value;
			a.min = mn;
			a.max = mx;
			return a;
		}

		float clampRule(float v, const SizeRule& r)
		{
			if (r.max > 0.f && v > r.max) v = r.max;
			if (r.min > 0.f && v < r.min) v = r.min;
			return v;
		}

		/// A child's rule on one axis, with Auto resolved and a leaf's Fit
		/// turned into a fixed size.
		gg_layout_axis childAxis(const SizeRule& r, bool container, float current, float preferred)
		{
			switch (r.kind)
			{
			case SizeRule::Fixed:
				return axis(GG_SIZE_FIXED, r.value);
			case SizeRule::Fit:
				if (container)
					return axis(GG_SIZE_FIT, 0.f, r.min, r.max);
				return axis(GG_SIZE_FIXED, clampRule(preferred, r));
			case SizeRule::Grow:
				return axis(GG_SIZE_GROW, 0.f, r.min, r.max);
			case SizeRule::Percent:
				return axis(GG_SIZE_PERCENT, r.value / 100.f);
			case SizeRule::Auto:
			default:
				if (container)
					return axis(GG_SIZE_FIT);
				return axis(GG_SIZE_FIXED, current);
			}
		}

		/// A root keeps its size unless it fits its content on that axis.
		gg_layout_axis rootAxis(const SizeRule& r, float current)
		{
			if (r.kind == SizeRule::Fit)
				return axis(GG_SIZE_FIT, 0.f, r.min, r.max);
			return axis(GG_SIZE_FIXED, current);
		}

		int alignOf(unsigned int flags, unsigned int center, unsigned int end)
		{
			if (flags & center) return GG_ALIGN_CENTER;
			if (flags & end) return GG_ALIGN_END;
			return GG_ALIGN_START;
		}

		/// Direction, padding (with the window's insets), gap and alignment.
		void containerPart(WindowBase& wnd, gg_layout_node& node)
		{
			const LayoutSpec& spec = wnd.getLayoutSpec();
			const Rect insets = wnd.getLayoutInsets();
			node.padLeft = spec.padding.m_left + insets.m_left;
			node.padTop = spec.padding.m_top + insets.m_top;
			node.padRight = spec.padding.m_right + insets.m_right;
			node.padBottom = spec.padding.m_bottom + insets.m_bottom;
			node.gap = spec.gap;
			node.direction = spec.direction == LayoutColumn ? GG_DIR_COLUMN : GG_DIR_ROW;
			node.alignX = alignOf(spec.childAlign, HCenter, Right);
			node.alignY = alignOf(spec.childAlign, VCenter, Bottom);
		}

		/// Adds the children `container` places, and theirs, below entry `at`.
		void collect(std::vector<Entry>& entries, int at)
		{
			WindowBase& container = *entries[at].wnd;
			for (const window_ptr& child : container.getChildren())
			{
				if (!child || !child->isLaidOutByParent())
					continue;

				Entry e;
				e.wnd = child;
				e.parent = at;
				e.subtree = 0;
				memset(&e.node, 0, sizeof(e.node));

				// a suspended container keeps its size and its children
				// their places until it resumes
				const bool isContainer = child->isLayoutContainer() && !child->isLayoutSuspended();
				const LayoutSpec& spec = child->getLayoutSpec();
				const Size current = child->getSize();
				Size preferred = current;
				if (!isContainer && (spec.width.kind == SizeRule::Fit || spec.height.kind == SizeRule::Fit))
					preferred = child->getPreferredSize();
				e.node.width = childAxis(spec.width, isContainer, current.width, preferred.width);
				e.node.height = childAxis(spec.height, isContainer, current.height, preferred.height);
				if (isContainer)
					containerPart(*child, e.node);

				const int index = (int)entries.size();
				entries.push_back(e);
				if (isContainer)
					collect(entries, index);
				entries[at].subtree += 1 + entries[index].subtree;
			}
		}

		void emit(const std::vector<Entry>& entries, int at)
		{
			gg_layout_open(at, &entries[at].node);
			const int end = at + 1 + entries[at].subtree;
			for (int n = at + 1; n < end; n += 1 + entries[n].subtree)
				emit(entries, n);
			gg_layout_close();
		}

		void forwardError(const char* text, int length, void* user)
		{
			if (!user || !text) return;
			static_cast<System*>(user)->logEvent(log::error,
				std::string("Layout solver: ") + std::string(text, length > 0 ? (size_t)length : 0));
		}

		/// Clay's edges rounded to whole pixels; non-finite values become 0.
		float pixel(float v)
		{
			return std::isfinite(v) ? std::floor(v + 0.5f) : 0.f;
		}

		window_ptr hold(WindowBase& wnd)
		{
			return std::static_pointer_cast<WindowBase>(wnd.weak_from_this().lock());
		}
	}

	bool SolveLayout(WindowBase& rootWnd, System& sys)
	{
		window_ptr root = hold(rootWnd);
		if (!root || !root->isLayoutContainer())
			return true;

		std::vector<Entry> entries;
		{
			Entry e;
			e.wnd = root;
			e.parent = -1;
			e.subtree = 0;
			memset(&e.node, 0, sizeof(e.node));
			const LayoutSpec& spec = root->getLayoutSpec();
			const Size current = root->getSize();
			e.node.width = rootAxis(spec.width, current.width);
			e.node.height = rootAxis(spec.height, current.height);
			containerPart(*root, e.node);
			entries.push_back(e);
		}
		collect(entries, 0);

		// The shim has one error handler: point it at this system for the
		// solve only, so no other (or destroyed) system ever receives it.
		gg_layout_set_error_handler(forwardError, &sys);
		const gg_layout_node& rn = entries[0].node;
		if (!gg_layout_begin(rn.width.kind == GG_SIZE_FIXED ? rn.width.value : 0.f,
				rn.height.kind == GG_SIZE_FIXED ? rn.height.value : 0.f, (int)entries.size()))
		{
			gg_layout_set_error_handler(nullptr, nullptr);
			sys.logEvent(log::error, std::string("Layout of '") + root->getName() + "' was not solved: out of memory");
			return false;
		}
		emit(entries, 0);
		gg_layout_end();

		// Root-relative edges, rounded.
		std::vector<Rect> rects(entries.size());
		std::vector<bool> found(entries.size(), false);
		bool missing = false;
		for (size_t n = 0; n < entries.size(); ++n)
		{
			float r[4];
			if (!gg_layout_rect((int)n, r))
			{
				missing = true;
				continue;
			}
			found[n] = true;
			rects[n] = Rect(pixel(r[0]), pixel(r[1]), pixel(r[0] + r[2]), pixel(r[1] + r[3]));
		}
		gg_layout_set_error_handler(nullptr, nullptr);

		if (missing)
			sys.logEvent(log::warning, std::string("Layout of '") + root->getName() + "': the solver lost some windows; they keep their areas");
		if (!found[0])
			return false;

		// Two halves. First every area is set and every solved size recorded,
		// with no handler run: the tree is consistent before anyone hears of
		// it, and the onSized() cascade of a parent finds its nested
		// containers already solved, so the first solve settles in one pass.
		// Then the windows are told, parents before their children; a size
		// a handler changes from here on is queued for the next pass.
		std::vector<unsigned int> changes(entries.size(), 0);
		// leaves whose fitted height was measured at a width this solve changes
		std::vector<bool> remeasure(entries.size(), false);
		{
			// A root that fits its content takes that size at its current
			// position; telling it moves it to its Align or Stick anchor.
			const LayoutSpec& spec = root->getLayoutSpec();
			Rect area = root->getArea();
			if (spec.width.kind == SizeRule::Fit)
				area.m_right = area.m_left + rects[0].getWidth();
			if (spec.height.kind == SizeRule::Fit)
				area.m_bottom = area.m_top + rects[0].getHeight();
			changes[0] = LayoutAccess::place(*root, area);
		}
		for (size_t n = 1; n < entries.size(); ++n)
		{
			const Entry& e = entries[n];
			const int p = e.parent;
			if (!found[n] || !found[p])
				continue;
			Rect area(rects[n]);
			area.offset(point(-rects[p].m_left, -rects[p].m_top));
			remeasure[n] = e.wnd->preferredHeightFollowsWidth()
				&& e.wnd->getLayoutHeight().kind == SizeRule::Fit
				&& area.getWidth() != e.wnd->getSize().width;
			changes[n] = LayoutAccess::place(*e.wnd, area);
		}

		// Handlers may move or remove windows: only a window still placed by
		// the same parent is told.
		LayoutAccess::notify(*root, changes[0], true);
		for (size_t n = 1; n < entries.size(); ++n)
		{
			const Entry& e = entries[n];
			if (!changes[n])
				continue;
			if (e.wnd->getParent() != entries[e.parent].wnd.get() || !e.wnd->isLaidOutByParent())
				continue;
			LayoutAccess::notify(*e.wnd, changes[n], false);
			// measured again at its new width by the next pass
			if (remeasure[n])
				e.wnd->invalidateLayout();
		}
		return true;
	}
}
