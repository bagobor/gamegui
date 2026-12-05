#pragma once

#include "rect.h"
#include "system.h"	// EventArgs, touch_phase, nav_code, button_left

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace gui
{
	class WindowBase;

	/// What an input call did: ok, or refused with the reason.
	struct ActionResult
	{
		bool ok = true;
		std::string error;
	};

	/// Where input goes: a window, or a point in GUI units from the top
	/// left of the screen (at) when window is null. A window target is the
	/// middle of its screenBox(), each half size rounded down, or offset
	/// from its top left corner when hasOffset is set.
	struct Target
	{
		WindowBase* window = nullptr;
		point at;
		bool hasOffset = false;
		point offset;
	};

	/// Told when a window joins or leaves a parent, or is destroyed.
	class TreeObserver
	{
	public:
		virtual ~TreeObserver() {}

		/// child now has parent, and is its child number index.
		virtual void childAdded(WindowBase& parent, WindowBase& child, size_t index) = 0;
		/// child has left parent; it may join another or be destroyed next.
		virtual void childRemoved(WindowBase& parent, WindowBase& child) = 0;
		/// wnd is being destroyed: its derived parts are gone, and only its
		/// address and name can still be used. A window destroyed with its
		/// parent reports no childRemoved first.
		virtual void destroyed(WindowBase& wnd) = 0;
	};

	/// The automation core: an in-process API to inspect and drive a GUI,
	/// for the replay script and the DevTools server. It attaches itself to
	/// the system it is given and detaches when destroyed, so it must not
	/// outlive that system.
	///
	/// One Automation per System. A second one made while another is
	/// attached logs an error and stays detached: its hooks never fire, so
	/// its listeners hear nothing, and it gives out no ids.
	///
	/// Node ids: each window gets an id the first time nodeId() sees it,
	/// stable until the window is destroyed and never reused. Ids start at
	/// 2; kDocumentId (1) is the document node above the root window. Ids
	/// live only while the automation is attached: detached, it would not
	/// hear of a window's destruction, so nodeId() gives 0 and window()
	/// null, and losing its place in the system (System::attachAutomation)
	/// drops every id it gave out.
	///
	/// Tree listeners hear every hook the system's windows report.
	class Automation : public TreeObserver
	{
	public:
		static constexpr int kDocumentId = 1;

		explicit Automation(System& sys);
		~Automation() override;
		Automation(const Automation&) = delete;
		Automation& operator=(const Automation&) = delete;

		/// The window's id, given to it now if it has none; 0 while
		/// detached.
		int nodeId(WindowBase& wnd);
		/// The window with this id; null for an id never given, a window
		/// since destroyed, or any id while detached.
		WindowBase* window(int id) const;

		/// The windows the selector matches inside root (the root window
		/// when null), in document order: every match when all, else the
		/// first. The grammar is in selector.h. A selector that does not
		/// parse finds nothing and sets error to "column N: ..."; one that
		/// parses clears it.
		std::vector<WindowBase*> query(const std::string& selector, WindowBase* root, bool all, std::string& error);

		/// The window's path as System::find takes it: the names from the
		/// window at the top (a child of the root window) down to it,
		/// joined by dots, as in "Root.Btn". The root window's path is its
		/// own name.
		std::string pathOf(const WindowBase& wnd) const;
		/// The window's area in GUI units from the top left of the screen.
		Rect screenBox(const WindowBase& wnd) const;

		// Input, sent through System::handle_event as a host sends it.
		//
		// Targets are in GUI units, whatever the host. A host's mouse and
		// touch positions are in its viewport's units, which System scales
		// by the renderer's original size over the viewport; Automation
		// undoes that scale before it sends a position, and puts the
		// mouse on whole units of the host's, as a host's mouse is.
		//
		// A window target is checked first, where the pointer will land.
		// If a check fails, nothing is sent and the result says why:
		//   "<path> is hidden"       it, or a window it is in, is hidden,
		//                            or it is out of the root window's tree
		//   "<path> is disabled"     it, or a window it is in, is disabled
		//   "<path> ignores input"   it, or a window it is in, has
		//                            IgnoreInputEvents set
		//   "<path> is not under the point <x> <y>"
		//                            the point is outside it (an offset
		//                            past its edge)
		//   "<path> is out of view"  the point is outside a window it is in:
		//                            scrolled or clipped out of sight
		//   "<path> is covered by <path>"
		//                            another window on top takes the point
		//                            (System::getTargetWindow). A window
		//                            holding the mouse capture takes a
		//                            press wherever it lands; the check
		//                            does not look at the capture.
		// A point target is not checked. A call with an argument out of
		// range (a mouse button, a click count, a touch phase or a pad
		// code), or made while the renderer has no original size or
		// viewport, is refused and sends nothing.

		/// Moves the pointer to the target.
		ActionResult move(const Target& target);
		/// Moves the pointer to the target and presses and releases button
		/// (button_left, button_middle or button_right) there. count 2 is
		/// a double click as a host that reports its own sends it: press,
		/// release, mouse_dbclick, release.
		ActionResult click(const Target& target, int button = button_left, int count = 1);
		/// A mouse button going down, or up, where the pointer is.
		ActionResult buttonDown(int button);
		ActionResult buttonUp(int button);
		/// The wheel turning where the pointer is: delta as mouse_wheel
		/// takes it, below 0 to scroll down.
		ActionResult wheel(int delta);
		/// A key pressed and released.
		ActionResult key(EventArgs::Keys k);
		/// A key going down, or up: a modifier held across other input.
		ActionResult keyDown(EventArgs::Keys k);
		ActionResult keyUp(EventArgs::Keys k);
		/// Types text, one event_char per character. A byte that is not
		/// UTF-8 types U+FFFD.
		ActionResult text(const std::string& utf8);
		/// Text an input method is composing at the caret, replacing what
		/// it composed before (System::handleComposition); empty ends the
		/// composing.
		ActionResult compose(const std::string& utf8);
		/// A finger going down, moving, lifting or taken away at the
		/// target (System::handleTouch). id tells fingers apart. Only a
		/// finger going down is checked: one already down moves, lifts or
		/// is taken away at the target's point whatever became of it.
		ActionResult touch(int id, touch_phase phase, const Target& target);
		/// A pad's step one way, or its accept or cancel button pressed and
		/// released.
		ActionResult navigate(nav_code code);

		/// listener hears every hook until removed. Adding one twice adds
		/// it once; either call may come from inside a hook.
		void addTreeListener(TreeObserver* listener);
		void removeTreeListener(TreeObserver* listener);

		// TreeObserver, called by the system's windows: passed on to the
		// listeners. destroyed() drops the window's id after the listeners
		// heard it, so they can still look the id up.
		void childAdded(WindowBase& parent, WindowBase& child, size_t index) override;
		void childRemoved(WindowBase& parent, WindowBase& child) override;
		void destroyed(WindowBase& wnd) override;

	private:
		friend class System;

		bool attached() const;
		// The system took this automation's place away: drop every id.
		void detached();

		template <class Call> void notify(Call call);

		// Where a target points, before the pointer is put on whole units.
		point targetPoint(const Target& target) const;
		// The checks a window target must pass for input at pt, in GUI
		// units; a point target passes.
		ActionResult actionable(const Target& target, const point& pt) const;
		// The target's point in the host's units (host), on the host unit
		// nearest to it, and where the system's pointer lands from there in
		// GUI units (landed). Unchecked.
		ActionResult hostPoint(const Target& target, point& host, point& landed) const;
		// hostPoint, checked where the pointer lands.
		ActionResult aim(const Target& target, point& host) const;

		System& m_system;

		int m_nextId = kDocumentId + 1;
		std::unordered_map<WindowBase*, int> m_ids;
		std::unordered_map<int, WindowBase*> m_windows;

		// a listener removed during notify() leaves a null slot until it ends
		std::vector<TreeObserver*> m_listeners;
		int m_notifying = 0;
	};
}
