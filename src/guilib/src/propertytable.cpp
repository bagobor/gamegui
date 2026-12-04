#include "stdafx.h"
#include "propertytable.h"

#include <cstdlib>
#include <typeinfo>

#include "properties.h"
#include "window.h"

namespace gui
{
	namespace
	{
		/// The text an attribute string such as "min=0;animate=no" gives `key`.
		bool attributeText(const std::string& attribs, const char* key, std::string& out)
		{
			const std::string want = std::string(key) + "=";
			size_t pos = 0;
			while (pos < attribs.size())
			{
				size_t end = attribs.find(';', pos);
				if (end == std::string::npos) end = attribs.size();
				if (attribs.compare(pos, want.size(), want) == 0)
				{
					out = attribs.substr(pos + want.size(), end - pos - want.size());
					return true;
				}
				pos = end + 1;
			}
			return false;
		}

		bool attributeIs(const std::string& attribs, const char* key, const char* value)
		{
			std::string text;
			return attributeText(attribs, key, text) && text == value;
		}

		bool attributeNumber(const std::string& attribs, const char* key, float& out)
		{
			std::string text;
			if (!attributeText(attribs, key, text)) return false;
			char* stop = nullptr;
			const float v = std::strtof(text.c_str(), &stop);
			if (stop == text.c_str() || *stop) return false;
			out = v;
			return true;
		}

		bool isIntType(const std::type_info& t)
		{
			return t == typeid(int) || t == typeid(unsigned) || t == typeid(size_t) || t == typeid(long);
		}

		ValueKind kindOf(const props::property& p)
		{
			const std::type_info& t = p.value_type;
			if (t == typeid(float) || t == typeid(double)) return ValueKind::Float;
			if (isIntType(t)) return ValueKind::Int;
			if (t == typeid(bool)) return ValueKind::Bool;
			if (t == typeid(Color)) return ValueKind::Color;
			if (t == typeid(point)) return ValueKind::Point;
			if (t == typeid(Size)) return ValueKind::Size;
			if (t == typeid(Rect)) return ValueKind::Rect;
			if (t == typeid(SizeRule)) return ValueKind::SizeRule;
			if (t == typeid(std::string))
			{
				if (attributeIs(p.atributes, "kind", "image")) return ValueKind::Image;
				if (attributeIs(p.atributes, "kind", "font")) return ValueKind::Font;
				return ValueKind::String;
			}
			// the enums properties.h gives a text form
			if (t == typeid(LayoutDirection) || t == typeid(TextFormatting) || t == typeid(ChildAlignFlags)) return ValueKind::Enum;
			return ValueKind::Text;
		}

		template <typename V>
		bool read(const BoundProp& p, const props::property& prop, V& out)
		{
			return prop.try_get(p.object, out);
		}
	}

	PropertyTable& PropertyTable::instance()
	{
		static PropertyTable table;
		return table;
	}

	PropId PropertyTable::intern(const props::property& p)
	{
		const std::unordered_map<const props::property*, PropId>::const_iterator it = m_ids.find(&p);
		if (it != m_ids.end()) return it->second;
		if (m_entries.size() >= InvalidProp) return InvalidProp;

		PropertyEntry e;
		e.prop = &p;
		e.owner = props::registry::type_of(p.owner_type);
		e.name = p.name;
		e.kind = kindOf(p);
		if (p.is_read_only())
			e.flags |= PropReadOnly;
		else if (!attributeIs(p.atributes, "animate", "no"))
			e.flags |= PropAnimatable;
		if (attributeIs(p.atributes, "layout", "yes")) e.flags |= PropAffectsLayout;
		if (attributeIs(p.atributes, "inherit", "yes")) e.flags |= PropInherited;
		if (attributeIs(p.atributes, "render", "yes")) e.flags |= PropRenderOnly;
		if (e.kind == ValueKind::Point && attributeIs(p.atributes, "scalar", "both")) e.flags |= PropScalarBoth;
		e.hasMin = attributeNumber(p.atributes, "min", e.min);
		e.hasMax = attributeNumber(p.atributes, "max", e.max);

		const PropId id = static_cast<PropId>(m_entries.size());
		m_entries.push_back(e);
		m_ids[&p] = id;
		return id;
	}

	PropId PropertyTable::find(const props::class_info& cls, const std::string& name)
	{
		if (!cls) return InvalidProp;
		const props::property& p = cls.get(std::string_view(name));
		// the registry answers an unknown name with its one empty property
		if (&p == &props::class_record_t::empty_property()) return InvalidProp;
		return intern(p);
	}

	PropId PropertyTable::find(WindowBase& wnd, const std::string& name)
	{
		return find(windowProperties(wnd).type(), name);
	}

	BoundProp PropertyTable::bind(PropId id, WindowBase& wnd) const
	{
		BoundProp out;
		if (id >= m_entries.size()) return out;
		const PropertyEntry& e = m_entries[id];
		const props::object_ref whole = windowProperties(wnd);
		// once here, so that no get or set walks the base chain again
		const void* asOwner = props::aux::upcast(whole.record(), e.prop->owner_type, whole.data());
		if (!asOwner) return out;
		out.id = id;
		out.object = e.owner.bind(const_cast<void*>(asOwner));
		return out;
	}

	bool PropertyTable::get(const BoundProp& p, StyleValue& out) const
	{
		if (p.id >= m_entries.size() || !p.object) return false;
		const PropertyEntry& e = m_entries[p.id];
		const props::property& prop = *e.prop;
		switch (e.kind)
		{
		case ValueKind::Float:
		{
			// a double property reads through its text form
			float v = 0.f;
			if (!read(p, prop, v)) return false;
			out = StyleValue::of(v);
			return true;
		}
		case ValueKind::Int:
		{
			// exact types first: any other goes through the text form
			const std::type_info& t = prop.value_type;
			long v = 0;
			if (t == typeid(int)) { int x = 0; if (!read(p, prop, x)) return false; v = x; }
			else if (t == typeid(unsigned)) { unsigned x = 0; if (!read(p, prop, x)) return false; v = static_cast<long>(x); }
			else if (t == typeid(size_t)) { size_t x = 0; if (!read(p, prop, x)) return false; v = static_cast<long>(x); }
			else if (!read(p, prop, v)) return false;
			out = StyleValue::of(static_cast<int>(v));
			return true;
		}
		case ValueKind::Bool: { bool v = false; if (!read(p, prop, v)) return false; out = StyleValue::of(v); return true; }
		case ValueKind::Color: { Color v; if (!read(p, prop, v)) return false; out = StyleValue::of(v); return true; }
		case ValueKind::Point: { point v; if (!read(p, prop, v)) return false; out = StyleValue::of(v); return true; }
		case ValueKind::Size: { Size v; if (!read(p, prop, v)) return false; out = StyleValue::of(v); return true; }
		case ValueKind::Rect: { Rect v; if (!read(p, prop, v)) return false; out = StyleValue::of(v); return true; }
		case ValueKind::SizeRule: { SizeRule v; if (!read(p, prop, v)) return false; out = StyleValue::of(v); return true; }
		default:
		{
			// a string as it is, an enum or any other type as its text form
			std::string v;
			if (!read(p, prop, v)) return false;
			out = StyleValue::text(e.kind, v);
			return true;
		}
		}
	}

	bool PropertyTable::set(const BoundProp& p, const StyleValue& v) const
	{
		if (p.id >= m_entries.size() || !p.object) return false;
		const PropertyEntry& e = m_entries[p.id];
		if ((e.flags & PropReadOnly) || v.kind() != e.kind) return false;
		const props::property& prop = *e.prop;
		switch (e.kind)
		{
		case ValueKind::Float: return prop.set(p.object, v.asFloat());
		case ValueKind::Int:
		{
			const std::type_info& t = prop.value_type;
			const int x = v.asInt();
			if (t == typeid(int)) return prop.set(p.object, x);
			if (x < 0) return false;
			if (t == typeid(unsigned)) return prop.set(p.object, static_cast<unsigned>(x));
			if (t == typeid(size_t)) return prop.set(p.object, static_cast<size_t>(x));
			return prop.set(p.object, static_cast<long>(x));
		}
		case ValueKind::Bool: return prop.set(p.object, v.asBool());
		case ValueKind::Color: return prop.set(p.object, v.asColor());
		case ValueKind::Point: return prop.set(p.object, v.asPoint());
		case ValueKind::Size: return prop.set(p.object, v.asSize());
		case ValueKind::Rect: return prop.set(p.object, v.asRect());
		case ValueKind::SizeRule: return prop.set(p.object, v.asSizeRule());
		default: return prop.set(p.object, v.asText());
		}
	}
}
