#include "stdafx.h"
#include "properties.h"

#include <cmath>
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
#include "framewindow.h"
#include "progress.h"
#include "slider.h"
#include "scrollpane.h"
#include "list.h"
#include "combobox.h"
#include "markuptext.h"
#include "propertylist.h"

namespace gui
{
	namespace
	{
		/// The rest of the stream, which a value's text form takes whole.
		std::string readAll(std::istream& is)
		{
			return std::string(std::istreambuf_iterator<char>(is), std::istreambuf_iterator<char>());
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
				const float v = std::strtof(p, &end);
				if (end == p || !std::isfinite(v)) return 0;
				if (*end && *end != ' ' && *end != '\t') return 0;
				out[count++] = v;
				p = end;
			}
			return count >= least ? count : 0;
		}

		/// Short text for a number: "0.5", "12", "-3.25".
		std::string shortNumber(float v)
		{
			char buff[32];
			snprintf(buff, sizeof(buff), "%g", v);
			return buff;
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
		float n[4];
		if (parseNumbers(readAll(is), n, 4, 4)) v = Rect(n[0], n[1], n[2], n[3]);
		else is.setstate(std::ios::failbit);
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
				.reg("Name", &WindowBase::getName, &WindowBase::setName)
				.reg("Visible", &WindowBase::getVisible, &WindowBase::setVisible)
				.reg("Enabled", &WindowBase::getEnabled, &WindowBase::setEnabled)
				.reg("Pos", &WindowBase::getPosition, &WindowBase::setPosition, "help=x y")
				.reg("Size", &WindowBase::getSize, &WindowBase::setSize, "help=width height")
				.reg("Backcolor", &WindowBase::getBackColor, &WindowBase::setBackColor, "help=red green blue alpha, each 0..1")
				.reg("Forecolor", &WindowBase::getForeColor, &WindowBase::setForeColor, "help=red green blue alpha, each 0..1")
				.reg("AlwaysOnTop", &WindowBase::getAlwaysOnTop, &WindowBase::setAlwaysOnTop)
				.reg("Draggable", &WindowBase::isDraggable, &WindowBase::setDraggable)
				.reg("AcceptDrop", &WindowBase::isAcceptDrop, &WindowBase::setAcceptDrop)
				.reg("IgnoreInputEvents", &WindowBase::getIgnoreInputEvents, &WindowBase::setIgnoreInputEvents)
				.reg("Layout", &WindowBase::getLayoutDirection, &WindowBase::setLayoutDirection, "help=none, row or column")
				.reg("Gap", &WindowBase::getLayoutGap, &WindowBase::setLayoutGap, "min=0")
				.reg("Padding", &WindowBase::getLayoutPadding, &WindowBase::setLayoutPadding, "help=left top right bottom")
				.reg("Width", &WindowBase::getLayoutWidth, &WindowBase::setLayoutWidth, "help=fit, grow, <n>, <n>% or auto")
				.reg("Height", &WindowBase::getLayoutHeight, &WindowBase::setLayoutHeight, "help=fit, grow, <n>, <n>% or auto")
				.reg("LayoutIgnore", &WindowBase::getLayoutIgnore, &WindowBase::setLayoutIgnore)
				.reg("Transition", &WindowBase::getTransition, &WindowBase::setTransition, "min=0;help=seconds");

			registry::class_<Panel>("Panel").base<WindowBase>();
			registry::class_<ImageBox>("ImageBox").base<WindowBase>()
				.reg("Imageset", &ImageBox::getImageset, &ImageBox::setImageset)
				.reg("Image", &ImageBox::getImage, &ImageBox::setImage)
				.reg("VertFormatting", &ImageBox::getVertFormat, &ImageBox::setVertFormat)
				.reg("HorzFormatting", &ImageBox::getHorzFormat, &ImageBox::setHorzFormat);

			void (Label::*setFontName)(const std::string&) = &Label::setFont;
			registry::class_<Label>("Label").base<WindowBase>()
				.reg("Text", &Label::getText, &Label::setText)
				.reg("Font", &Label::getFontName, setFontName)
				.reg("Formatting", &Label::getTextFormatting, &Label::setTextFormatting)
				.reg("Spacing", &Label::getSpacing, &Label::setSpacing);

			registry::class_<Button>("Button").base<Label>();
			registry::class_<ImageButton>("ImageButton").base<Button>();
			registry::class_<Thumb>("Thumb").base<ImageButton>();
			registry::class_<ScrollThumb>("ScrollThumb").base<Thumb>();
			registry::class_<Checkbox>("Checkbox").base<Label>()
				.reg("Checked", &Checkbox::isChecked, &Checkbox::setChecked);
			registry::class_<Editbox>("Editbox").base<Label>()
				.reg("MaxLength", &Editbox::getMaxLength, &Editbox::setMaxLength)
				.reg("Password", &Editbox::getPassword, &Editbox::setPassword)
				.reg("Numeric", &Editbox::isNumeric, &Editbox::setNumeric);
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
			registry::class_<BaseList>("BaseList").base<Panel>();
			registry::class_<ListBox>("ListBox").base<BaseList>();
			registry::class_<CategorizedList>("CategorizedList").base<BaseList>();
			registry::class_<MarkupBase>("MarkupBase").base<Label>();
			registry::class_<MarkupText>("MarkupText").base<MarkupBase>();

			registry::class_<PropertyList>("PropertyList").base<WindowBase>()
				.reg("LabelWidth", &PropertyList::getLabelWidth, &PropertyList::setLabelWidth, "min=0");
		}
	}

	void registerWindowProperties()
	{
		static std::once_flag once;
		std::call_once(once, registerAll);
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
}
