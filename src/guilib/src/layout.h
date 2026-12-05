#pragma once

#include <vector>

#include "align.h"
#include "rect.h"

namespace gui
{
	/// How a window places its children.
	enum LayoutDirection { LayoutNone, LayoutRow, LayoutColumn };

	/// The size of a window on one axis inside its parent's layout.
	struct SizeRule
	{
		enum Kind { Auto, Fixed, Fit, Grow, Percent };
		Kind  kind = Auto;
		float value = 0.f;           // Fixed: pixels; Percent: 0..100
		float min = 0.f, max = 0.f;  // Fit/Grow clamps; 0 = unset

		bool operator==(const SizeRule& other) const
		{
			return kind == other.kind && value == other.value && min == other.min && max == other.max;
		}
		bool operator!=(const SizeRule& other) const { return !operator==(other); }
	};

	/// A window's ChildAlign flags as a type of their own, so that the
	/// property has the XML's text form ("hcenter | vcenter") and not a
	/// number's.
	struct ChildAlignFlags
	{
		unsigned int bits = Left | Top;
		bool operator==(const ChildAlignFlags& other) const { return bits == other.bits; }
		bool operator!=(const ChildAlignFlags& other) const { return bits != other.bits; }
	};

	/// A window's layout properties: how it places its children, and how its
	/// parent's layout sizes it.
	struct LayoutSpec
	{
		LayoutDirection direction = LayoutNone;
		Rect  padding = Rect(0, 0, 0, 0);   // m_left/m_top/m_right/m_bottom used as four insets
		float gap = 0.f;
		unsigned int childAlign = Left | Top;   // Align flags
		SizeRule width, height;
		bool ignore = false;
	};

	class WindowBase;
	class System;

	/// Solves the layout rooted at `root` and applies the rectangles to the
	/// windows it places (and the root's size on its `fit` axes). Returns
	/// false if the solver failed; the windows are then left as they were.
	/// Called by System::updateLayouts().
	bool SolveLayout(WindowBase& root, System& sys);
}
