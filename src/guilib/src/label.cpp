#include "stdafx.h"

#include "label.h"

#include "system.h"
#include "windowmanager.h"
#include "utils.h"
#include "font.h"

namespace gui
{
	Label::Label(System& sys, const std::string& name) :
		WindowBase(sys, name),
		m_centred(true),
		m_format(LeftAligned),
		m_spacing(1.f)
	{
		m_shadow_offset = point(1, 1);
		m_shadow_scale = Size(1.0f, 1.0f);
		m_shadow_enabled = false;
	}

	Label::~Label(void)
	{
	}

	void Label::setText(const std::string& text)
	{
		m_text = text;
		if (!m_centred)
		{
			// the wide text is kept: drawing does not convert it again
			Font::SpacingScope spacing(m_font.get(), m_spacing);
			size_t count = m_font->getFormattedLineCount(wideText(), m_area, m_format);
			float height = m_font->getLineSpacing() * (float)count;
			m_area.setHeight(height);
		}
		invalidate();
		invalidateLayout();
	}

	void Label::setSpacing(float spacing)
	{
		// the label's own: the font is shared with other windows
		m_spacing = spacing;
		invalidate();
		invalidateLayout();
	}

	void Label::appendText(const std::string& text)
	{
		m_text += text;
		if (!m_centred)
		{
			// the wide text is kept: drawing does not convert it again
			Font::SpacingScope spacing(m_font.get(), m_spacing);
			size_t count = m_font->getFormattedLineCount(wideText(), m_area, m_format);
			float height = m_font->getLineSpacing() * (float)count;
			m_area.setHeight(height);
		}
		invalidate();
		invalidateLayout();
	}

	bool Label::measureText(Size& out)
	{
		if (!m_font || m_text.empty())
			return false;
		Font::SpacingScope spacing(m_font.get(), m_spacing);

		const std::wstring& text = wideText();
		float width = 0.f;
		size_t lines = 0;
		size_t start = 0;
		for (;;)
		{
			const size_t end = text.find(L'\n', start);
			const size_t stop = end == std::wstring::npos ? text.size() : end;
			width = (std::max)(width, m_font->getTextExtent(text.substr(start, stop - start)));
			++lines;
			if (end == std::wstring::npos)
				break;
			start = end + 1;
		}
		// a wrapping format breaks lines at the window's width (a solve that
		// changes it measures again), unless the layout fits the width to the
		// text: then only a max narrower than the text wraps it
		if (m_format >= WordWrapLeftAligned)
		{
			const SizeRule& rule = getLayoutWidth();
			float wrapAt = m_area.getWidth();
			if (rule.kind == SizeRule::Fit)
				wrapAt = rule.max > 0.f && rule.max < width ? rule.max : 0.f;
			if (wrapAt > 0.f)
			{
				lines = m_font->getFormattedLineCount(text, Rect(0.f, 0.f, wrapAt, 0.f), m_format);
				width = (std::min)(width, wrapAt);
			}
		}
		out = Size(std::ceil(width), std::ceil(m_font->getLineSpacing() * (float)lines));
		return true;
	}

	Size Label::getPreferredSize()
	{
		Size text;
		if (!measureText(text))
			return WindowBase::getPreferredSize();
		return text;
	}

	const std::wstring& Label::wideText()
	{
		if (m_wtextSource != m_text)
		{
			UTF8ToUTF16(m_text, m_wtext);
			m_wtextSource = m_text;
		}
		return m_wtext;
	}

	void Label::render(const Rect& finalRect, const Rect& finalClip)
	{
		if(!m_font) return;
		Font::SpacingScope spacing(m_font.get(), m_spacing);

		// the font takes wide text: convert once, not in each call below
		const std::wstring& text = wideText();
		Rect rc(finalRect);
		if(m_centred)
		{
			size_t count = m_font->getFormattedLineCount(text, rc, m_format);
			float height = m_font->getLineSpacing() * count;
			float offset = (rc.getHeight() - height) / 2;
			rc.offset(point(0.f, offset));
		}
		if (m_shadow_enabled) {
			Rect shadow_rect = rc;
			shadow_rect.offset(m_shadow_offset);
			m_font->drawText(text, shadow_rect, 1.f, finalClip, m_format, m_backColor, m_shadow_scale.width, m_shadow_scale.height);
		}
		// a label is usually as small as its text: let the effects reach past
		// it, while the glyphs stay clipped as they are without effects
		if (const TextEffects* effects = textEffects())
			m_font->drawTextEffects(text, rc, 1.f, textEffectsClip(finalRect), m_format, m_foreColor, 1.f, 1.f, effects);
		m_font->drawText(text, rc, 1.f, finalClip, m_format, m_foreColor, 1.f, 1.f);
	}

	void Label::setFont(const std::string& font_name)
	{
		if(font_name.empty()) return;

		auto font  = m_system.getWindowManager().loadFont(font_name);
		if (!font) return;

		m_font = font;
		invalidate();
		invalidateLayout();
	}

	void Label::setFont(FontPtr font)
	{
		m_font = font;
		invalidate();
		invalidateLayout();
	}

	const std::string&	Label::getFontName() const { 
		static std::string empty_string;
		return m_font ? m_font->getName() : empty_string;
	}

	void Label::init(xml::node& node)
	{
		WindowBase::init(node);

		xml::node setting = node("Font");
		if(!setting.empty())
		{
			m_font = m_system.getWindowManager().loadFont(setting.first_child().value());
			m_shadow_enabled = setting["shadow"].as_bool();
			m_shadow_scale = StringToSize(setting["shadow_scale"].value());
			m_shadow_offset = StringToPoint(setting["shadow_offset"].value());
		}

		setting = node("Formatting");
		if(!setting.empty())
		{
			m_format = StringToFormatType(setting.first_child().value());
		}

		setting = node("Spacing");
		if(!setting.empty())
		{
			m_spacing = (float)atof(setting.first_child().value());
		}

		setting = node("Centred");
		if(!setting.empty())
		{
			m_centred = StringToBool(setting.first_child().value());
		}

		setting = node("Text");
		if(!setting.empty())
		{
			m_text = setting.first_child().value();
		}
	}
}