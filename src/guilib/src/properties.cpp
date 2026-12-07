#include "stdafx.h"
#include "properties.h"

#include <algorithm>
#include <cctype>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <ostream>
#include <istream>
#include <typeinfo>

#include "vector.h"
#include "size.h"
#include "rect.h"
#include "color.h"
#include "utils.h"
#include "font.h"

#include "window.h"
#include "panel.h"
#include "label.h"
#include "imagebox.h"
#include "editbox.h"
#include "button.h"
#include "checkbox.h"
#include "radiobutton.h"
#include "tabcontainer.h"
#include "framewindow.h"
#include "progress.h"
#include "slider.h"
#include "scrollpane.h"
#include "list.h"
#include "virtuallist.h"
#include "combobox.h"
#include "markuptext.h"
#include "propertylist.h"
#include "menu.h"
#include "tooltip.h"
#include "dragcontainer.h"

namespace gui
{
	namespace
	{
		/// The rest of the stream, which a value's text form takes whole.
		std::string readAll(std::istream& is)
		{
			return std::string(std::istreambuf_iterator<char>(is), std::istreambuf_iterator<char>());
		}

		// the C locale's decimal point, when it is not '.'
		const char* localePoint()
		{
			const char* dot = std::localeconv()->decimal_point;
			return (dot && std::strcmp(dot, ".") != 0) ? dot : nullptr;
		}

		/// Reads between `least` and `most` finite numbers separated by
		/// spaces, and nothing else. Returns how many, or 0 on bad text.
		size_t parseNumbers(const std::string& s, float* out, size_t least, size_t most)
		{
			size_t count = 0;
			const char* p = s.c_str();
			for (;;)
			{
				while (*p == ' ' || *p == '\t') ++p;
				if (!*p) break;
				if (count == most) return 0;
				char* end = nullptr;
				const float v = static_cast<float>(readNumber(p, &end));
				if (end == p || !std::isfinite(v)) return 0;
				if (*end && *end != ' ' && *end != '\t') return 0;
				out[count++] = v;
				p = end;
			}
			return count >= least ? count : 0;
		}

		/// Short text for a number: "0.5", "12", "-3.25", with as many
		/// digits as reading it back to the same float takes.
		std::string shortNumber(float v)
		{
			char buff[32];
			snprintf(buff, sizeof(buff), "%g", v);
			if (static_cast<float>(std::strtod(buff, nullptr)) != v)
				snprintf(buff, sizeof(buff), "%.9g", v);
			std::string text(buff);
			// snprintf writes the C locale's point
			if (const char* dot = localePoint())
			{
				const size_t at = text.find(dot);
				if (at != std::string::npos)
					text.replace(at, std::strlen(dot), ".");
			}
			return text;
		}

		std::ostream& writeNumbers(std::ostream& os, std::initializer_list<float> values)
		{
			bool first = true;
			for (float v : values)
			{
				if (!first) os << ' ';
				os << shortNumber(v);
				first = false;
			}
			return os;
		}
	}

	std::ostream& operator<<(std::ostream& os, const point& v) { return writeNumbers(os, { v.x, v.y }); }
	std::istream& operator>>(std::istream& is, point& v)
	{
		float n[2];
		if (parseNumbers(readAll(is), n, 2, 2)) v = point(n[0], n[1]);
		else is.setstate(std::ios::failbit);
		return is;
	}

	std::ostream& operator<<(std::ostream& os, const Size& v) { return writeNumbers(os, { v.width, v.height }); }
	std::istream& operator>>(std::istream& is, Size& v)
	{
		float n[2];
		if (parseNumbers(readAll(is), n, 2, 2)) v = Size(n[0], n[1]);
		else is.setstate(std::ios::failbit);
		return is;
	}

	std::ostream& operator<<(std::ostream& os, const Rect& v)
	{
		return writeNumbers(os, { v.m_left, v.m_top, v.m_right, v.m_bottom });
	}
	std::istream& operator>>(std::istream& is, Rect& v)
	{
		// the one Rect property is Padding: read as its XML is
		if (!StringToPadding(readAll(is), v)) is.setstate(std::ios::failbit);
		return is;
	}

	std::ostream& operator<<(std::ostream& os, const Color& v)
	{
		return writeNumbers(os, { v.getRed(), v.getGreen(), v.getBlue(), v.getAlpha() });
	}
	std::istream& operator>>(std::istream& is, Color& v)
	{
		float n[4] = { 0.f, 0.f, 0.f, 1.f };
		if (parseNumbers(readAll(is), n, 3, 4)) v = Color(n[0], n[1], n[2], n[3]);
		else is.setstate(std::ios::failbit);
		return is;
	}

	std::ostream& operator<<(std::ostream& os, const SizeRule& v) { return os << SizeRuleToString(v); }
	std::istream& operator>>(std::istream& is, SizeRule& v)
	{
		if (!StringToSizeRule(readAll(is), v)) is.setstate(std::ios::failbit);
		return is;
	}

	std::ostream& operator<<(std::ostream& os, const ChildAlignFlags& v) { return os << AlignmentToString(v.bits); }
	std::istream& operator>>(std::istream& is, ChildAlignFlags& v)
	{
		// as the XML reads it: words it does not know count for nothing,
		// and a text with no known word is refused
		const unsigned int bits = StringToAlignment(readAll(is));
		if (bits) v.bits = bits;
		else is.setstate(std::ios::failbit);
		return is;
	}

	std::ostream& operator<<(std::ostream& os, LayoutDirection v) { return os << LayoutDirectionToString(v); }
	std::istream& operator>>(std::istream& is, LayoutDirection& v)
	{
		if (!StringToLayoutDirection(readAll(is), v)) is.setstate(std::ios::failbit);
		return is;
	}

	namespace
	{
		const char* const formattingNames[] = {
			"LeftAligned", "RightAligned", "Centred", "Justified",
			"WordWrapLeftAligned", "WordWrapRightAligned", "WordWrapCentred", "WordWrapJustified"
		};
	}

	std::ostream& operator<<(std::ostream& os, TextFormatting v)
	{
		const size_t i = static_cast<size_t>(v);
		return os << (i < std::size(formattingNames) ? formattingNames[i] : "LeftAligned");
	}
	std::istream& operator>>(std::istream& is, TextFormatting& v)
	{
		const std::string text = readAll(is);
		for (size_t i = 0; i < std::size(formattingNames); ++i)
		{
			if (text == formattingNames[i])
			{
				v = static_cast<TextFormatting>(i);
				return is;
			}
		}
		is.setstate(std::ios::failbit);
		return is;
	}

	namespace
	{
		void registerAll()
		{
			using props::registry;

			registry::class_<WindowBase>("WindowBase")
				.reg("Type", &WindowBase::getType)
				.reg("Name", &WindowBase::getName, &WindowBase::setName, "animate=no")
				.reg("Visible", &WindowBase::getVisible, &WindowBase::setVisible)
				.reg("Enabled", &WindowBase::getEnabled, &WindowBase::setEnabled)
				.reg("TabStop", &WindowBase::isTabStop, &WindowBase::setTabStop)
				.reg("TabIndex", &WindowBase::getTabIndex, &WindowBase::setTabIndex)
				.reg("FocusLeft", &WindowBase::getFocusLeft, &WindowBase::setFocusLeft, "help=window a pad step left goes to")
				.reg("FocusRight", &WindowBase::getFocusRight, &WindowBase::setFocusRight, "help=window a pad step right goes to")
				.reg("FocusUp", &WindowBase::getFocusUp, &WindowBase::setFocusUp, "help=window a pad step up goes to")
				.reg("FocusDown", &WindowBase::getFocusDown, &WindowBase::setFocusDown, "help=window a pad step down goes to")
				.reg("Pos", &WindowBase::getPosition, &WindowBase::setPosition, "help=x y")
				.reg("Size", &WindowBase::getSize, &WindowBase::setSize, "help=width height")
				.reg("Backcolor", &WindowBase::getBackColor, &WindowBase::setBackColor, "help=red green blue alpha, each 0..1")
				.reg("Forecolor", &WindowBase::getForeColor, &WindowBase::setForeColor, "help=red green blue alpha, each 0..1")
				.reg("AlwaysOnTop", &WindowBase::getAlwaysOnTop, &WindowBase::setAlwaysOnTop)
				.reg("Draggable", &WindowBase::isDraggable, &WindowBase::setDraggable)
				.reg("AcceptDrop", &WindowBase::isAcceptDrop, &WindowBase::setAcceptDrop)
				.reg("IgnoreInputEvents", &WindowBase::getIgnoreInputEvents, &WindowBase::setIgnoreInputEvents)
				.reg("Layout", &WindowBase::getLayoutDirection, &WindowBase::setLayoutDirection, "layout=yes;help=none, row or column")
				.reg("Gap", &WindowBase::getLayoutGap, &WindowBase::setLayoutGap, "min=0;layout=yes")
				.reg("Padding", &WindowBase::getLayoutPadding, &WindowBase::setLayoutPadding, "min=0;layout=yes;help=left top right bottom, or one for all")
				.reg("Width", &WindowBase::getLayoutWidth, &WindowBase::setLayoutWidth, "min=0;layout=yes;help=fit, grow, <n>, <n>% or auto")
				.reg("Height", &WindowBase::getLayoutHeight, &WindowBase::setLayoutHeight, "min=0;layout=yes;help=fit, grow, <n>, <n>% or auto")
				.reg("LayoutIgnore", &WindowBase::getLayoutIgnore, &WindowBase::setLayoutIgnore, "layout=yes")
				.reg("ChildAlign", &WindowBase::getChildAlignFlags, &WindowBase::setChildAlignFlags, "layout=yes;help=left, right or hcenter with top, bottom or vcenter")
				.reg("TextOutlineColor", &WindowBase::getTextOutlineColor, &WindowBase::setTextOutlineColor, "help=red green blue alpha, each 0..1")
				.reg("TextOutlineWidth", &WindowBase::getTextOutlineWidth, &WindowBase::setTextOutlineWidth, "min=0")
				.reg("TextGlowColor", &WindowBase::getTextGlowColor, &WindowBase::setTextGlowColor, "help=red green blue alpha, each 0..1")
				.reg("TextGlowSize", &WindowBase::getTextGlowSize, &WindowBase::setTextGlowSize, "min=0")
				.reg("TextShadowColor", &WindowBase::getTextShadowColor, &WindowBase::setTextShadowColor, "help=red green blue alpha, each 0..1")
				.reg("TextShadowOffset", &WindowBase::getTextShadowOffset, &WindowBase::setTextShadowOffset, "help=x y")
				.reg("TextShadowSoftness", &WindowBase::getTextShadowSoftness, &WindowBase::setTextShadowSoftness, "min=0")
				.reg("Transition", &WindowBase::getTransition, &WindowBase::setTransition, "min=0;max=59.999;animate=no;help=seconds, under 60")
				.reg("Modulate", &WindowBase::getModulate, &WindowBase::setModulate, "render=yes;help=red green blue alpha, each 0..1")
				.reg("Opacity", &WindowBase::getOpacity, &WindowBase::setOpacity, "min=0;max=1;render=yes")
				.reg("Translate", &WindowBase::getTranslate, &WindowBase::setTranslate, "render=yes;help=x y")
				.reg("Scale", &WindowBase::getScale, &WindowBase::setScale, "min=0;scalar=both;render=yes;help=x y, or one number for both")
				.reg("Pivot", &WindowBase::getPivot, &WindowBase::setPivot, "render=yes;help=x y, as shares of the size")
				.reg("TransformInput", &WindowBase::getTransformInput, &WindowBase::setTransformInput, "animate=no;render=yes");

			registry::class_<Panel>("Panel").base<WindowBase>();
			registry::class_<ImageBox>("ImageBox").base<WindowBase>()
				.reg("imageset", &ImageBox::getImageset, &ImageBox::setImageset)
				.reg("Image", &ImageBox::getImage, &ImageBox::setImage, "kind=image")
				.reg("VertFormatting", &ImageBox::getVertFormat, &ImageBox::setVertFormat)
				.reg("HorzFormatting", &ImageBox::getHorzFormat, &ImageBox::setHorzFormat);

			void (Label::*setFontName)(const std::string&) = &Label::setFont;
			registry::class_<Label>("Label").base<WindowBase>()
				.reg("Text", &Label::getText, &Label::setText)
				.reg("Font", &Label::getFontName, setFontName, "kind=font")
				.reg("Formatting", &Label::getTextFormatting, &Label::setTextFormatting)
				.reg("Spacing", &Label::getSpacing, &Label::setSpacing)
				.reg("Overflow", &Label::getOverflowName, &Label::setOverflowName);

			registry::class_<Button>("Button").base<Label>();
			registry::class_<ImageButton>("ImageButton").base<Button>();
			registry::class_<Thumb>("Thumb").base<ImageButton>();
			registry::class_<ScrollThumb>("ScrollThumb").base<Thumb>();
			registry::class_<Checkbox>("Checkbox").base<Label>()
				.reg("Checked", &Checkbox::isChecked, &Checkbox::setChecked);
			registry::class_<RadioButton>("RadioButton").base<Checkbox>()
				.reg("Group", &RadioButton::getGroup, &RadioButton::setGroup, "animate=no");
			registry::class_<Editbox>("Editbox").base<Label>()
				.reg("MaxLength", &Editbox::getMaxLength, &Editbox::setMaxLength, "animate=no")
				.reg("Password", &Editbox::getPassword, &Editbox::setPassword, "animate=no")
				.reg("Numeric", &Editbox::isNumeric, &Editbox::setNumeric, "animate=no")
				.reg("ReadOnly", &Editbox::getReadOnly, &Editbox::setReadOnly, "animate=no")
				.reg("Placeholder", &Editbox::getPlaceholder, &Editbox::setPlaceholder)
				.reg("MultiLine", &Editbox::getMultiLine, &Editbox::setMultiLine, "animate=no")
				.reg("CaretBlink", &Editbox::getCaretBlink, &Editbox::setCaretBlink);
			registry::class_<Combobox>("Combobox").base<Editbox>();
			registry::class_<KeyBinder>("KeyBinder").base<Label>();

			registry::class_<Slider>("Slider").base<WindowBase>()
				.reg("Position", &Slider::getScrollPosition, &Slider::setScrollPosition)
				.reg("Step", &Slider::getStepSize, &Slider::setStepSize)
				.reg("Document", &Slider::getDocumentSize, &Slider::setDocumentSize);
			registry::class_<ScrollBar>("ScrollBar").base<Slider>();

			registry::class_<FrameWindow>("FrameWindow").base<Panel>()
				.reg("Title", &FrameWindow::getCaption, &FrameWindow::setCaption)
				.reg("CaptionColor", &FrameWindow::getCaptionColor, &FrameWindow::setCaptionColor)
				.reg("Formatting", &FrameWindow::getCaptionFormatting, &FrameWindow::setCaptionFormatting)
				.reg("Movable", &FrameWindow::getMovable, &FrameWindow::setMovable)
				.reg("ClampToScreen", &FrameWindow::getClamp, &FrameWindow::setClamp);

			registry::class_<Progress>("Progress").base<Label>()
				.reg("Progress", &Progress::getProgress, &Progress::setProgress, "min=0;max=1");
			registry::class_<ProgressBar>("ProgressBar").base<Progress>();
			registry::class_<ImageBar>("ImageBar").base<Progress>();

			registry::class_<ScrollPane>("ScrollPane").base<WindowBase>();
			void (TabContainer::*setTabFont)(const std::string&) = &TabContainer::setFont;
			registry::class_<TabContainer>("TabContainer").base<Panel>()
				.reg("Selected", &TabContainer::getSelected, &TabContainer::setSelected, "min=-1;animate=no")
				.reg("Font", &TabContainer::getFontName, setTabFont, "kind=font")
				.reg("HeaderHeight", &TabContainer::getHeaderHeight, &TabContainer::setHeaderHeight, "min=0")
				.reg("TabPadding", &TabContainer::getTabPadding, &TabContainer::setTabPadding, "min=0")
				.reg("PagePadding", &TabContainer::getPagePadding, &TabContainer::setPagePadding, "min=0");
			registry::class_<BaseList>("BaseList").base<Panel>();
			registry::class_<ListBox>("ListBox").base<BaseList>();
			registry::class_<CategorizedList>("CategorizedList").base<BaseList>();
			registry::class_<VirtualList>("VirtualList").base<Panel>()
				.reg("ItemTemplate", &VirtualList::getItemTemplate, &VirtualList::setItemTemplate)
				.reg("ItemCount", &VirtualList::getItemCount, &VirtualList::setItemCount, "min=0")
				.reg("ItemHeight", &VirtualList::getItemHeight, &VirtualList::setItemHeight, "min=0")
				.reg("Columns", &VirtualList::getColumns, &VirtualList::setColumns, "min=1")
				.reg("ColumnWidth", &VirtualList::getColumnWidth, &VirtualList::setColumnWidth, "min=0");
			registry::class_<MarkupBase>("MarkupBase").base<Label>();
			registry::class_<MarkupText>("MarkupText").base<MarkupBase>();

			registry::class_<Menu>("Menu").base<Panel>();
			registry::class_<Tooltip>("Tooltip").base<WindowBase>();
			registry::class_<DragContainer>("DragContainer").base<WindowBase>();

			registry::class_<PropertyList>("PropertyList").base<WindowBase>()
				.reg("LabelWidth", &PropertyList::getLabelWidth, &PropertyList::setLabelWidth, "min=0");
		}
	}

	void registerWindowProperties()
	{
		static std::once_flag once;
		std::call_once(once, registerAll);
	}

	std::string numberText(float v)
	{
		return shortNumber(v);
	}

	double readNumber(const char* text, char** end)
	{
		const char* dot = localePoint();
		if (!dot)
			return std::strtod(text, end);
		// the space strtod skips, then the characters a number may have, its
		// '.' given as the locale's point; the locale's own point is not one
		// of them. The copy ends at the space after the number: a text of
		// many numbers is not copied whole for each.
		const size_t dotLen = std::strlen(dot);
		std::string copy;
		const char* p = text;
		for (; *p && std::isspace(static_cast<unsigned char>(*p)); ++p)
			copy += *p;
		for (; *p; ++p)
		{
			const char c = *p;
			if (c == '.')
				copy += dot;
			else if (std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '-')
				copy += c;
			else
				break;
		}
		char* stop = nullptr;
		const double v = std::strtod(copy.c_str(), &stop);
		if (end)
		{
			// back from the copy to the text: each point stood for one '.'
			const size_t used = static_cast<size_t>(stop - copy.c_str());
			size_t i = 0, j = 0;
			while (j < used)
			{
				if (text[i] == '.') j += dotLen;
				else ++j;
				++i;
			}
			*end = const_cast<char*>(text + i);
		}
		return v;
	}

	props::object_ref windowProperties(WindowBase& wnd)
	{
		const props::class_info own = props::registry::type_of(typeid(wnd));
		// a class's properties are bound to the whole object, which
		// dynamic_cast<void*> finds whatever the static type
		if (own) return own.bind(dynamic_cast<void*>(&wnd));
		return props::registry::type_of<WindowBase>().bind(static_cast<void*>(&wnd));
	}

	std::string propertyText(const props::property& p, const props::object_ref& owner)
	{
		if (p.value_type == typeid(float))
		{
			float v = 0.f;
			return p.try_get(owner, v) ? shortNumber(v) : std::string();
		}
		std::string text;
		p.try_get(owner, text);
		return text;
	}

	namespace
	{
		/// The number an attribute such as "min=0;max=1" gives `key`.
		bool attribute(const std::string& attribs, const char* key, double& out)
		{
			const std::string want = std::string(key) + "=";
			size_t pos = 0;
			while (pos < attribs.size())
			{
				size_t end = attribs.find(';', pos);
				if (end == std::string::npos) end = attribs.size();
				if (attribs.compare(pos, want.size(), want) == 0)
				{
					const std::string value = attribs.substr(pos + want.size(), end - pos - want.size());
					char* stop = nullptr;
					out = readNumber(value.c_str(), &stop);
					return stop != value.c_str() && !*stop;
				}
				pos = end + 1;
			}
			return false;
		}

		bool isNumberType(const std::type_info& t)
		{
			return t == typeid(float) || t == typeid(double) || t == typeid(int)
				|| t == typeid(unsigned) || t == typeid(size_t) || t == typeid(long);
		}

		/// Whether two texts give the same value: the same words, letter
		/// case aside, or the same numbers.
		bool sameValue(const std::string& a, const std::string& b)
		{
			if (a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
				[](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); }))
				return true;
			float na[4], nb[4];
			const size_t ca = parseNumbers(a, na, 1, 4);
			if (!ca || ca != parseNumbers(b, nb, 1, 4)) return false;
			for (size_t i = 0; i < ca; ++i)
			{
				if (std::fabs(na[i] - nb[i]) > 1e-6f * (std::max)(1.f, std::fabs(na[i]))) return false;
			}
			return true;
		}
	}

	bool setPropertyText(const props::property& p, const props::object_ref& owner, const std::string& text)
	{
		if (p.is_read_only()) return false;
		// space around the text is not part of a value, except a string's:
		// props reads none in front of one
		std::string value = text;
		if (p.value_type != typeid(std::string))
		{
			const char* const space = " \t\r\n";
			const size_t first = value.find_first_not_of(space);
			value = first == std::string::npos ? std::string() : value.substr(first, value.find_last_not_of(space) - first + 1);
		}
		if (p.value_type == typeid(bool))
		{
			if (value == "true") value = "1";
			else if (value == "false") value = "0";
		}
		if (isNumberType(p.value_type))
		{
			const char* start = value.c_str();
			char* stop = nullptr;
			const double v = readNumber(start, &stop);
			double limit = 0.0;
			if (stop != start && !*stop)
			{
				// props reads "nan" and "inf", and a NaN passes any range test
				if (!std::isfinite(v)) return false;
				if (attribute(p.atributes, "min", limit) && v < limit) return false;
				if (attribute(p.atributes, "max", limit) && v > limit) return false;
			}
		}
		const std::string before = propertyText(p, owner);
		if (!p.set(owner, value)) return false;
		// a setter that keeps the value it has refused the text
		const std::string after = propertyText(p, owner);
		return after != before || sameValue(value, before);
	}

	const props::property* findProperty(const props::object_ref& obj, const std::string& name)
	{
		const props::property& exact = obj.type().get(name);
		if (exact)
			return &exact;
		const auto sameLetter = [](char a, char b) {
			return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
		};
		const props::property* found = nullptr;
		obj.type().for_each([&found, &name, &sameLetter](const props::property& p) {
			if (!found && p.name.size() == name.size() && std::equal(p.name.begin(), p.name.end(), name.begin(), sameLetter))
				found = &p;
		});
		return found;
	}
}
