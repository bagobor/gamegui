#pragma once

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
		/// A Checkbox the user toggled (not setChecked).
		struct StateChangedEvent {};
		/// An Editbox whose text the user is done with: Return was pressed
		/// or it lost the focus.
		struct TextAcceptedEvent {};

		struct NamedEvent
		{
			NamedEvent(const std::string& name, WindowBase* sender) 
				: m_name(name), m_sender(sender) {}

			std::string m_name;
			WindowBase* m_sender;
		};
	}
}
