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

		/// Text too wide for a line of the label, or with more wrapped lines
		/// than the label is high, is clipped (the default) or ends in an
		/// ellipsis. Plain labels only: buttons and boxes draw their own text.
		void setOverflow(TextOverflow overflow) { m_overflow = overflow; invalidate(); }
		TextOverflow getOverflow() const { return m_overflow; }
		/// The same as text: "clip" or "ellipsis".
		void setOverflowName(const std::string& name);
		std::string getOverflowName() const { return m_overflow == OverflowEllipsis ? "ellipsis" : "clip"; }
		/// Whether the label, at its size now, shows less than its text (a
		/// tooltip can then show all of it). False for a label that clips.
		bool isTextCut();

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
		/// wideText() as it is drawn in an area of this size: cut and ended
		/// with an ellipsis where the label asks for that and the text does
		/// not fit. The caller holds the label's Font::SpacingScope.
		const std::wstring& fittedText(const Size& area);
		TextOverflow m_overflow = OverflowClip;
		// the last answer of fittedText and what it was made from
		std::wstring m_fitted;
		std::string m_fitSource;
		Size m_fitArea;
		TextFormatting m_fitFormat = LeftAligned;
		const Font* m_fitFont = nullptr;
		float m_fitSpacing = 0.f;
		bool m_fitValid = false;
		bool m_fitCut = false;
		TextFormatting m_format;
		float m_spacing;

		point m_shadow_offset;
		Size m_shadow_scale;

		bool m_shadow_enabled;
		
		bool m_centred;
	};
}
