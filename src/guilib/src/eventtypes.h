#pragma once

#include <string>

namespace gui
{
	class WindowBase;
	namespace events
	{
		struct ResizeEvent {};
		struct ClickEvent {};
		struct TrackEvent {};
		struct SizedEvent {};
		struct MovedEvent {};
		/// A Checkbox the user toggled, or a RadioButton the user checked
		/// (not setChecked).
		struct StateChangedEvent {};
		/// A TabContainer whose tab the user changed (not setSelected).
		struct TabChangedEvent {};
		/// An Editbox whose text the user is done with: Return was pressed
		/// or it lost the focus.
		struct TextAcceptedEvent {};
		/// A window being destroyed: sent from its destructor, so only its
		/// address is left to compare.
		struct DestroyedEvent {};

		struct NamedEvent
		{
			NamedEvent(const std::string& name, WindowBase* sender)
				: m_name(name), m_sender(sender) {}

			std::string m_name;
			WindowBase* m_sender;
		};
	}
}
