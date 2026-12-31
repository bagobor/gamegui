#pragma once

#include "button.h"

namespace gui
{
	class Slider : public WindowBase
	{
	public:
		typedef Slider self_t;
		Slider(System& sys, const std::string& name = std::string());
		virtual ~Slider();

		static const char* GetType() { return "Slider"; }
		const char* getType() const override { return self_t::GetType(); }

		float getScrollPosition() const;
		void setScrollPosition(float p);

		float getStepSize() const { return m_step; }
		void setStepSize(float p) { m_step = p; }

		float getDocumentSize() const;
		void setDocumentSize(float p);

		/// A number for the host's or a script's own use, such as what the
		/// low end of the slider stands for. The slider does not read it.
		float getUserValue() const { return m_user; }
		void setUserValue(float v) { m_user = v; }

		bool onLoad() override;
		bool onSized(bool update = true) override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		void init(xml::node& node) override;
		void render(const Rect& finalRect, const Rect& finalClip) override;

		void onTrack(const events::TrackEvent& e);

		/// Moves the thumb for an arrow, Page Up, Page Down, Home or End.
		/// Returns whether the key is one of those the control uses.
		virtual bool keyScroll(EventArgs::Keys key, EventArgs::ButtonState state);
		// the thumb and a scroll bar's buttons are the control's own
		bool tabsInside() const override { return false; }
		bool dragsWithPointer() const override { return true; }
		bool onNavigate(EventArgs::Keys arrow) override;
		/// What one arrow key moves the thumb by, 0 to 1.
		virtual float keyStep() const { return m_step > 0.f ? m_step : 0.05f; }
		/// What Page Up and Page Down move it by.
		virtual float pageStep() const { return keyStep() * 5.f; }

	protected:
		virtual void updateThumb();

	protected:
		Thumb* m_thumb;
		// optional: the track, drawn either side of the thumb
		ImagesetPtr m_trackImgset;
		const Image* m_activeImg;
		const Image* m_inactiveImg;
		const Image* m_stopImg;	// marks the far end of the track
		float m_pos;
		float m_doc;
		float m_step;
		float m_user = 0.f;
	};

	class ScrollBar : public Slider
	{
	public:
		typedef ScrollBar self_t;
		ScrollBar(System& sys, const std::string& name = std::string());
		virtual ~ScrollBar();

		static const char* GetType() { return "ScrollBar"; }
		const char* getType() const override { return self_t::GetType(); }

		bool onLoad() override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onMouseWheel(int delta) override;
		void init(xml::node& node) override;

		bool keyScroll(EventArgs::Keys key, EventArgs::ButtonState state) override;
		float keyStep() const override { return m_step > 0.f ? m_step : 0.1f; }
		float pageStep() const override;
		bool isHorizontal() const { return m_horiz; }
		/// Whether the document is longer than the bar: there is somewhere to scroll.
		bool canScroll() const;

		void render(const Rect& finalRect, const Rect& finalClip) override;

		void onIncClick(const events::ClickEvent& e);
		void onDecClick(const events::ClickEvent& e);

	protected:
		void updateThumb() override;

	protected:
		Button* m_incBtn;
		Button* m_decBtn;

		const Image* m_backImg;
		const Image* m_leftImg;
		const Image* m_rightImg;

		ImagesetPtr m_imgset;

		bool m_horiz;
	};
}
