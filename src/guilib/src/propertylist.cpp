#include "stdafx.h"

#include "propertylist.h"

#include "system.h"
#include "label.h"
#include "editbox.h"
#include "checkbox.h"
#include "properties.h"
#include "utils.h"

#include <algorithm>
#include <cctype>

namespace gui
{
	PropertyList::PropertyList(System& sys, const std::string& name) :
		WindowBase(sys, name)
	{
		registerWindowProperties();
		// a column as high as its rows
		setLayoutDirection(LayoutColumn);
		SizeRule fit;
		fit.kind = SizeRule::Fit;
		setLayoutHeight(fit);
		setLayoutGap(2.f);
	}

	PropertyList::~PropertyList()
	{
		watchTarget(false);
		// the rows go with the list; their editors must not commit on the way
		for (Row& r : m_rows)
		{
			if (r.edit) unsubscribe<events::TextAcceptedEvent>(r.edit);
			if (r.check) unsubscribe<events::StateChangedEvent>(r.check);
		}
	}

	void PropertyList::setTarget(WindowBase* target)
	{
		watchTarget(false);
		m_target = target ? std::static_pointer_cast<WindowBase>(target->shared_from_this()) : std::weak_ptr<WindowBase>();
		watchTarget(true);
		rebuild();
	}

	WindowBase* PropertyList::getTarget() const
	{
		return m_target.lock().get();
	}

	void PropertyList::setLabelWidth(float width)
	{
		if (!(width >= 0.f)) return;
		m_labelWidth = width;
		SizeRule fixed;
		fixed.kind = SizeRule::Fixed;
		fixed.value = width;
		for (Row& r : m_rows)
			r.name->setLayoutWidth(fixed);
	}

	void PropertyList::watchTarget(bool watch)
	{
		if (!watch)
		{
			if (m_watched)
			{
				unsubscribe<events::SizedEvent>(m_watched);
				unsubscribe<events::MovedEvent>(m_watched);
				m_watched = nullptr;
			}
			return;
		}
		m_watched = m_target.lock().get();
		if (m_watched)
		{
			subscribe<events::SizedEvent, PropertyList>(&PropertyList::onTargetChanged, m_watched);
			subscribe<events::MovedEvent, PropertyList>(&PropertyList::onTargetMoved, m_watched);
		}
	}

	void PropertyList::onTargetChanged(const events::SizedEvent&) { refresh(); }
	void PropertyList::onTargetMoved(const events::MovedEvent&) { refresh(); }

	void PropertyList::clearRows()
	{
		for (Row& r : m_rows)
		{
			// unsubscribed first: removing a focused text box takes its focus,
			// which would otherwise commit it
			if (r.edit) unsubscribe<events::TextAcceptedEvent>(r.edit);
			if (r.check) unsubscribe<events::StateChangedEvent>(r.check);
			remove(r.row->ptr());
		}
		m_rows.clear();
	}

	void PropertyList::rebuild()
	{
		clearRows();
		window_ptr target = m_target.lock();
		if (target)
		{
			props::object_ref obj = windowProperties(*target);
			// all of them, the base classes' too, in alphabetical order
			std::vector<const props::property*> list;
			obj.type().for_each([&list](const props::property& p) { list.push_back(&p); });
			std::stable_sort(list.begin(), list.end(), [](const props::property* a, const props::property* b) {
				return std::lexicographical_compare(a->name.begin(), a->name.end(), b->name.begin(), b->name.end(),
					[](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
			});
			for (const props::property* p : list) addRow(*p);
		}
		refresh();
		m_system.updateLayouts();
	}

	void PropertyList::addRow(const props::property& p)
	{
		Row r;
		r.prop = &p;

		SizeRule grow;
		grow.kind = SizeRule::Grow;
		SizeRule fixed;
		fixed.kind = SizeRule::Fixed;
		fixed.value = m_labelWidth;
		SizeRule height;
		height.kind = SizeRule::Fixed;
		height.value = m_rowHeight;

		r.row = m_system.createWindow(this, "_Row" + p.name, "WindowBase");
		r.row->setLayoutDirection(LayoutRow);
		r.row->setLayoutGap(6.f);
		r.row->setLayoutWidth(grow);
		r.row->setLayoutHeight(height);

		r.name = static_cast<Label*>(m_system.loadXml(*r.row, "base\\label.xml"));
		if (r.name)
		{
			r.name->setName("_Name");
			r.name->setTextFormatting(LeftAligned);
			r.name->setText(p.name);
			r.name->setLayoutWidth(fixed);
			r.name->setLayoutHeight(grow);
			r.name->setIgnoreInputEvents(true);
		}

		WindowBase* editor = nullptr;
		const size_t index = m_rows.size();
		if (p.is_read_only())
		{
			r.value = static_cast<Label*>(m_system.loadXml(*r.row, "base\\label.xml"));
			if (r.value) r.value->setTextFormatting(LeftAligned);
			editor = r.value;
		}
		else if (p.value_type == typeid(bool))
		{
			r.check = static_cast<Checkbox*>(m_system.loadXml(*r.row, "base\\checkbox.xml"));
			if (r.check)
			{
				subscribe<events::StateChangedEvent>(
					std::function<void(events::StateChangedEvent)>([this, index](events::StateChangedEvent) { commit(index); }),
					r.check);
			}
			editor = r.check;
		}
		else
		{
			r.edit = static_cast<Editbox*>(m_system.loadXml(*r.row, "base\\editbox.xml"));
			if (r.edit)
			{
				subscribe<events::TextAcceptedEvent>(
					std::function<void(events::TextAcceptedEvent)>([this, index](events::TextAcceptedEvent) { commit(index); }),
					r.edit);
			}
			editor = r.edit;
		}
		if (editor)
		{
			editor->setName("_Value");
			editor->setLayoutWidth(grow);
			editor->setLayoutHeight(grow);
		}
		m_rows.push_back(r);
	}

	void PropertyList::refreshRow(Row& r)
	{
		window_ptr target = m_target.lock();
		if (!target) return;
		const props::object_ref obj = windowProperties(*target);
		const std::string text = propertyText(*r.prop, obj);
		if (r.value)
			r.value->setText(text);
		else if (r.check)
			r.check->setChecked(text == "1");
		else if (r.edit && r.edit->getText() != text)
			r.edit->setText(text);
	}

	void PropertyList::refresh()
	{
		if (m_target.expired())
		{
			if (!m_rows.empty()) clearRows();
			return;
		}
		const WindowBase* focused = m_system.getWindowWithFocus();
		for (Row& r : m_rows)
		{
			// text being typed is kept
			if (r.edit && r.edit == focused) continue;
			refreshRow(r);
		}
	}

	void PropertyList::commit(size_t index)
	{
		if (index >= m_rows.size()) return;
		window_ptr target = m_target.lock();
		if (!target)
		{
			refresh();
			return;
		}
		Row& r = m_rows[index];
		const props::object_ref obj = windowProperties(*target);
		bool ok = false;
		if (r.check)
			ok = r.prop->set(obj, std::string(r.check->isChecked() ? "1" : "0"));
		else if (r.edit)
			ok = r.prop->set(obj, r.edit->getText());
		if (!ok)
		{
			m_system.logEvent(log::warning, "PropertyList: " + r.prop->name + " does not take the text \""
				+ (r.edit ? r.edit->getText() : std::string()) + "\", the value is kept");
		}
		// the edited row too: it shows the value as the property keeps it
		refreshRow(r);
		refresh();
	}

	const PropertyList::Row* PropertyList::findRow(const std::string& property) const
	{
		for (const Row& r : m_rows)
		{
			if (r.prop->name == property) return &r;
		}
		return nullptr;
	}

	std::vector<std::string> PropertyList::getPropertyNames() const
	{
		std::vector<std::string> names;
		names.reserve(m_rows.size());
		for (const Row& r : m_rows) names.push_back(r.prop->name);
		return names;
	}

	std::string PropertyList::getValue(const std::string& property) const
	{
		const Row* r = findRow(property);
		if (!r) return std::string();
		if (r->value) return r->value->getText();
		if (r->check) return r->check->isChecked() ? "1" : "0";
		if (r->edit) return r->edit->getText();
		return std::string();
	}

	bool PropertyList::setValue(const std::string& property, const std::string& text)
	{
		const Row* r = findRow(property);
		window_ptr target = m_target.lock();
		if (!r || !target || r->prop->is_read_only()) return false;
		const bool ok = r->prop->set(windowProperties(*target), text);
		refresh();
		// a text box being typed in was skipped; this one shows the result
		if (r->edit) refreshRow(const_cast<Row&>(*r));
		return ok;
	}

	void PropertyList::init(xml::node& node)
	{
		WindowBase::init(node);
		xml::node setting = node("LabelWidth");
		if (!setting.empty())
		{
			float width = 0.f;
			if (StringToLength(setting.first_child().value(), width))
				setLabelWidth(width);
			else
				m_system.logEvent(log::warning, std::string("PropertyList: LabelWidth \"") + setting.first_child().value()
					+ "\" is not a number >= 0, the value is kept");
		}
	}
}
