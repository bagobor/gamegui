#pragma once

#include <cstddef>
#include <memory>

namespace gui
{
	class WindowBase;

	/// A reference to a window that does not keep it alive and is checked
	/// before each use: get() is null once the window is destroyed.
	///
	/// The check follows a token the window owns and lets go at the end of
	/// its destructor, so it holds for any window, whoever owns it. While
	/// the destructor runs the handle still names the window: its listeners
	/// and the automation see what the window was (the focus, say) as they
	/// are told it goes. Only the WindowBase part is left of it by then.
	class WindowHandle
	{
	public:
		WindowHandle() = default;
		WindowHandle(std::nullptr_t) {}
		WindowHandle(WindowBase* wnd);

		/// The window, or null when it is gone.
		WindowBase* get() const { return m_alive.expired() ? nullptr : m_wnd; }
		explicit operator bool() const { return get() != nullptr; }

		void reset() { *this = WindowHandle(); }

	private:
		WindowBase* m_wnd = nullptr;
		std::weak_ptr<void> m_alive;
	};
}
