#pragma once
#include "window.h"
#include "textformatting.h"

namespace gui
{
	class Font;
	typedef std::shared_ptr<Font> FontPtr;

	class  Label :	public WindowBase
	{
	public:
		typedef Label self_t;
		Label(System& sys, const std::string& name = std::string());
		virtual ~Label();

		static const char* GetType() { return "Label"; }
		const char* getType() const override { return self_t::GetType(); }

		void setFont(const std::string& font);
		const std::string&	getFontName() const;

		void setFont(FontPtr font);
		
		virtual void setText(const std::string& text);
		virtual std::string getText() const { return m_text; }
		virtual void appendText(const std::string& text);

		void setTextFormatting(TextFormatting fmt)
		{
			m_format = fmt;
			invalidate();
			invalidateLayout(); // a wrapping format changes the measured height
		}
		bool preferredHeightFollowsWidth() const override { return m_format >= WordWrapLeftAligned; }
		TextFormatting getTextFormatting() const { return m_format; }

		void setSpacing(float spacing);
		float getSpacing() const { return m_spacing; }

		void render(const Rect& finalRect, const Rect& finalClip) override;
		void init(xml::node& node) override;

		/// The text's extent: the widest line by the font, and the lines'
		/// height. The current size when there is no font or no text.
		Size getPreferredSize() override;

	protected:
		/// Measures m_text with m_font, rounded up to whole pixels. False
		/// when there is no font or no text.
		bool measureText(Size& out);

		FontPtr m_font;
		std::string m_text;
		/// m_text as the font draws it. Converted again only when m_text has
		/// changed, which is checked against a copy because derived classes
		/// assign m_text directly.
		const std::wstring& wideText();
		std::wstring m_wtext;
		std::string m_wtextSource;
		TextFormatting m_format;
		float m_spacing;

		point m_shadow_offset;
		Size m_shadow_scale;

		bool m_shadow_enabled;
		
		bool m_centred;
	};
}
