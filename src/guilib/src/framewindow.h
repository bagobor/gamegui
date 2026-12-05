#pragma once

#include "panel.h"
#include "textformatting.h"

namespace gui
{
	class Font;
	typedef std::shared_ptr<Font> FontPtr;
	class Imageset;
	typedef std::shared_ptr<Imageset> ImagesetPtr;

	class  FrameWindow : public Panel
	{
	public:
		typedef FrameWindow self_t;
		FrameWindow(System& sys, const std::string& name = std::string());
		virtual ~FrameWindow();

		static const char* GetType() { return "FrameWindow"; }
		const char* getType() const override { return self_t::GetType(); }

		void rise() override;
		bool isTabScope() const override { return true; }
		
		void render(const Rect& finalRect, const Rect& finalClip) override;
		void setFont(const std::string& font);
		
		void setCaption(const std::string& text)
		{
			m_text = text;
			invalidate();
		}
		const std::string& getCaption() const { return m_text; }

		void setCaptionColor(const Color& col) 
		{
			m_captionColor = col; 
			invalidate();
		}
		const Color& getCaptionColor() const { return m_captionColor; }

		void setMovable(bool movable) { m_movable = movable; }
		bool getMovable() const { return m_movable; }

		void setClamp(bool clamp) { m_clampToScreen = clamp; }
		bool getClamp() const { return m_clampToScreen; }

		void setCaptionFormatting(TextFormatting fmt) 
		{
			m_format = fmt;
			invalidate();
		}
		TextFormatting getCaptionFormatting() const { return m_format; }

		bool onMouseMove() override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onCaptureLost() override;

		void init(xml::node& node) override;

		/// The caption bar's height: its tallest piece of imagery, 0 without.
		float getCaptionHeight() const;
		/// A layout in a frame window starts below the caption.
		Rect getLayoutInsets() const override { return Rect(0.f, getCaptionHeight(), 0.f, 0.f); }

	protected:
		ImagesetPtr m_captionImgset;
		FontPtr m_font;
		std::string m_text;
		TextFormatting m_format;
		Color m_captionColor;

		// caption imagery
		const Image*	m_captionLeftImg;
		const Image*	m_captionRightImg;
		const Image*	m_captionBackImg;

		bool m_tracking;
		point m_offset;

		bool m_movable;
		bool m_clampToScreen;
	};
}