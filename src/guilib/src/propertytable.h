#pragma once

// Every window property registered with props (properties.h), as styles and
// animation see it: a small id, the kind of value it holds, what may be done
// with it, and get and set through a StyleValue. A property registered once
// is styleable and animatable with no further code.

#include <cstddef>
#include <deque>
#include <string>
#include <unordered_map>

#include <props/props.h>

#include "stylevalue.h"

namespace gui
{
	class WindowBase;

	typedef unsigned short PropId;
	const PropId InvalidProp = 0xFFFF;

	/// What a property allows. A registration's attribute string sets them:
	/// "animate=no", "layout=yes", "inherit=yes", "render=yes", "scalar=both".
	enum PropFlags : unsigned char
	{
		PropAnimatable = 1,		///< a track may drive it: any writable property not marked animate=no
		PropAffectsLayout = 2,	///< its setter queues a layout solve
		PropInherited = 4,		///< reserved: children take the parent's value
		PropRenderOnly = 8,		///< changes how the window draws and nothing else
		PropReadOnly = 16,
		PropScalarBoth = 32		///< a Point whose text may be one number for both axes
	};

	struct PropertyEntry
	{
		const props::property* prop = nullptr;
		props::class_info owner;	///< the class that registered it
		std::string name;
		ValueKind kind = ValueKind::Text;
		unsigned char flags = 0;
		bool hasMin = false, hasMax = false;
		float min = 0.f, max = 0.f;	///< the "min" and "max" attributes
	};

	/// A property of one object, with the object already cast to the class
	/// that registered the property: get and set walk no base chain. Valid
	/// while the object lives.
	struct BoundProp
	{
		PropId id = InvalidProp;
		props::object_ref object;
	};

	class PropertyTable
	{
	public:
		/// One table per process, as the props registry is. It keeps
		/// pointers to the registry's properties: every registration must
		/// run before the first find().
		static PropertyTable& instance();

		/// The id of the property `name` of wnd's class or one of its
		/// bases, interned on first use. A property has one id whichever
		/// derived class it is reached through. InvalidProp when no class
		/// in the chain has the name.
		PropId find(WindowBase& wnd, const std::string& name);
		PropId find(const props::class_info& cls, const std::string& name);
		/// id must be one find() returned.
		const PropertyEntry& entry(PropId id) const { return m_entries[id]; }

		/// An empty object for InvalidProp and for a window whose class
		/// does not have the property.
		BoundProp bind(PropId id, WindowBase& wnd) const;
		bool get(const BoundProp& p, StyleValue& out) const;
		/// Calls the property's setter. False for a read-only property, a
		/// value of another kind, or text the property's type cannot read.
		bool set(const BoundProp& p, const StyleValue& v) const;

		std::size_t size() const { return m_entries.size(); }

	private:
		PropertyTable() {}
		PropId intern(const props::property& p);

		std::deque<PropertyEntry> m_entries;	// a deque: entry() references stay valid
		std::unordered_map<const props::property*, PropId> m_ids;
	};
}
