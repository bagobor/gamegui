#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace gui
{
	class System;
	class WindowBase;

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

		System& m_system;

		int m_nextId = kDocumentId + 1;
		std::unordered_map<WindowBase*, int> m_ids;
		std::unordered_map<int, WindowBase*> m_windows;

		// a listener removed during notify() leaves a null slot until it ends
		std::vector<TreeObserver*> m_listeners;
		int m_notifying = 0;
	};
}
