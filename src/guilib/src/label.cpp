#include "stdafx.h"

#include "label.h"

#include "system.h"
#include "windowmanager.h"
#include "utils.h"
#include "font.h"

#include <cwctype>

namespace gui
{
	Label::Label(System& sys, const std::string& name) :
		WindowBase(sys, name),
		m_format(LeftAligned),
		m_spacing(1.f),
		m_centred(true)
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

	namespace
	{
		bool isSpace(wchar_t c)
		{
			return c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' || c == 0xA0 || c == 0x3000;
		}

		/// The start of line that fits width with the ellipsis after it.
		std::wstring cutLine(Font& font, const std::wstring& line, float width, const std::wstring& dots)
		{
			const std::vector<bool> bounds = graphemeBounds(line);
			// where the pixel falls is a first guess: kerning against the
			// ellipsis, or right-to-left text, can ask for less
			size_t n = (std::min)(font.getCharAtPixel(line, width - font.getTextExtent(dots)), line.length());
			for (;;)
			{
				while (!bounds[n]) --n;
				// no space before the ellipsis
				while (n > 0 && isSpace(line[n - 1])) --n;
				while (!bounds[n]) --n;
				const std::wstring cut = line.substr(0, n) + dots;
				if (n == 0 || font.getTextExtent(cut) <= width)
					return cut;
				--n;
			}
		}
	}

	void Label::setOverflowName(const std::string& name)
	{
		setOverflow(name == "ellipsis" ? OverflowEllipsis : OverflowClip);
	}

	bool Label::isTextCut()
	{
		if (m_overflow != OverflowEllipsis || !m_font)
			return false;
		Font::SpacingScope spacing(m_font.get(), m_spacing);
		fittedText(m_area.getSize());
		return m_fitCut;
	}

	const std::wstring& Label::fittedText(const Size& area)
	{
		const std::wstring& text = wideText();
		if (m_overflow != OverflowEllipsis || !m_font || text.empty())
			return text;

		if (m_fitValid && m_fitSource == m_text && m_fitArea == area && m_fitFormat == m_format
			&& m_fitFont == m_font.get() && m_fitSpacing == m_spacing)
			return m_fitCut ? m_fitted : text;
		m_fitValid = true;
		m_fitSource = m_text;
		m_fitArea = area;
		m_fitFormat = m_format;
		m_fitFont = m_font.get();
		m_fitSpacing = m_spacing;
		m_fitCut = false;
		m_fitted.clear();

		Font& font = *m_font;
		// three full stops for a font without the ellipsis
		const std::wstring dots = font.isCodepointAvailable(0x2026) ? std::wstring(1, (wchar_t)0x2026) : std::wstring(L"...");

		if (m_format < WordWrapLeftAligned)
		{
			// each line of the text on its own
			size_t start = 0;
			for (;;)
			{
				const size_t end = text.find(L'\n', start);
				const size_t stop = end == std::wstring::npos ? text.size() : end;
				const std::wstring line = text.substr(start, stop - start);
				if (font.getTextExtent(line) <= area.width)
					m_fitted += line;
				else
				{
					m_fitted += cutLine(font, line, area.width, dots);
					m_fitCut = true;
				}
				if (end == std::wstring::npos)
					break;
				m_fitted += L'\n';
				start = end + 1;
			}
			return m_fitCut ? m_fitted : text;
		}

		// wrapped text: the lines the height has room for, at least one
		const float lineHeight = font.getLineSpacing();
		const size_t room = lineHeight > 0.f ? (std::max)((size_t)1, (size_t)((area.height + 0.5f) / lineHeight)) : 1;
		const Rect format(0.f, 0.f, area.width, 0.f);
		if (font.getFormattedLineCount(text, format, m_format) <= room)
			return text;

		// the longest start of the text that, with the ellipsis, wraps into
		// no more lines than that
		const std::vector<bool> bounds = graphemeBounds(text);
		std::vector<size_t> cuts;
		for (size_t i = 0; i < bounds.size(); ++i)
			if (bounds[i])
				cuts.push_back(i);
		size_t lo = 0;
		size_t hi = cuts.size() - 1;
		while (lo < hi)
		{
			const size_t mid = (lo + hi + 1) / 2;
			if (font.getFormattedLineCount(text.substr(0, cuts[mid]) + dots, format, m_format) <= room)
				lo = mid;
			else
				hi = mid - 1;
		}
		size_t n = cuts[lo];
		while (n > 0 && isSpace(text[n - 1])) --n;
		m_fitted = text.substr(0, n) + dots;
		m_fitCut = true;
		return m_fitted;
	}

	void Label::render(const Rect& finalRect, const Rect& finalClip)
	{
		if(!m_font) return;
		Font::SpacingScope spacing(m_font.get(), m_spacing);

		// the font takes wide text: convert once, not in each call below
		const std::wstring& text = fittedText(finalRect.getSize());
		Rect rc(finalRect);
		if(m_centred)
		{
			size_t count = m_font->getFormattedLineCount(text, rc, m_format);
			float height = m_font->getLineSpacing() * count;
			float offset = (rc.getHeight() - height) / 2;
			rc.offset(point(0.f, offset + m_system.getWindowManager().getTextOffset()));
		}
		if (m_shadow_enabled) {
			Rect shadow_rect = rc;
			shadow_rect.offset(m_shadow_offset);
			// the colour the text does not have
			const Color& shadow = m_system.getWindowManager().getTextInBackColor() ? m_foreColor : m_backColor;
			m_font->drawText(text, shadow_rect, 1.f, finalClip, m_format, shadow, m_shadow_scale.width, m_shadow_scale.height);
		}
		// a label is usually as small as its text: let the effects reach past
		// it, while the glyphs stay clipped as they are without effects
		if (const TextEffects* effects = textEffects())
			m_font->drawTextEffects(text, rc, 1.f, textEffectsClip(finalRect), m_format, getTextColor(), 1.f, 1.f, effects);
		m_font->drawText(text, rc, 1.f, finalClip, m_format, getTextColor(), 1.f, 1.f);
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

		setting = node("Overflow");
		if(!setting.empty())
		{
			setOverflowName(setting.first_child().value());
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
