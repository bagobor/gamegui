#pragma once

#include "window.h"
#include "eventtypes.h"

namespace props { class property; }

namespace gui
{
	class Label;
	class Editbox;
	class Checkbox;

	/// Shows the properties of another window, one row each in alphabetical
	/// order: the name, then a checkbox for a bool, a text box for anything
	/// else, or plain text for a read-only property. Edits are applied when a checkbox is toggled, or
	/// when Return is pressed in a text box or it loses focus; text the
	/// property cannot take is replaced by the current value again.
	///
	/// The properties come from registerWindowProperties() (properties.h):
	/// a window of a class with none registered shows those of WindowBase.
	/// The list is a column whose height fits its rows, so it is usually the
	/// target of a ScrollPane.
	class PropertyList : public WindowBase
	{
	public:
		typedef PropertyList self_t;
		PropertyList(System& sys, const std::string& name = std::string());
		virtual ~PropertyList();

		static const char* GetType() { return "PropertyList"; }
		virtual const char* getType() const { return self_t::GetType(); }

		/// The window to show; null clears the list. The list keeps no
		/// ownership: a target that is destroyed leaves it empty.
		void setTarget(WindowBase* target);
		WindowBase* getTarget() const;

		/// Reads every value from the target again. Done after each edit and
		/// when the target moves or is resized; call it after changing the
		/// target some other way. A text box being typed in keeps its text.
		void refresh();

		/// Width of the name column, in pixels.
		float getLabelWidth() const { return m_labelWidth; }
		void setLabelWidth(float width);

		/// Names of the rows, in order: alphabetical, base classes' included.
		std::vector<std::string> getPropertyNames() const;
		/// The text a row shows; empty when there is no such row.
		std::string getValue(const std::string& property) const;
		/// Sets a property from text the way an edit does, then refreshes.
		/// Returns false when there is no such row, it is read-only, or the
		/// property does not take the text.
		bool setValue(const std::string& property, const std::string& text);

		virtual void init(xml::node& node);

	protected:
		struct Row
		{
			const props::property* prop = nullptr;
			WindowBase* row = nullptr;
			Label* name = nullptr;
			Label* value = nullptr;   // read-only
			Editbox* edit = nullptr;
			Checkbox* check = nullptr;
		};

		void rebuild();
		void clearRows();
		void addRow(const props::property& p);
		void commit(size_t row);
		void refreshRow(Row& r);
		const Row* findRow(const std::string& property) const;
		void watchTarget(bool watch);

		void onTargetChanged(const events::SizedEvent&);
		void onTargetMoved(const events::MovedEvent&);

	protected:
		std::weak_ptr<WindowBase> m_target;
		// what the list subscribed to, kept to unsubscribe even once it is gone
		WindowBase* m_watched = nullptr;
		std::vector<Row> m_rows;
		float m_labelWidth = 110.f;
		float m_rowHeight = 22.f;
	};
}
