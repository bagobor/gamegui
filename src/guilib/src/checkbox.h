#pragma once
#include "label.h"

namespace gui
{
	class Image;
	class Imageset;
	typedef std::shared_ptr<Imageset> ImagesetPtr;

	class  Checkbox : public Label
	{
	public:
		typedef Checkbox self_t;
		Checkbox(System& sys, const std::string& name = std::string());
		virtual ~Checkbox();
		
		static const char* GetType() { return "Checkbox"; }
		virtual const char* getType() const { return self_t::GetType(); }

		virtual void render(const Rect& finalRect, const Rect& finalClip);

		bool isChecked() const { return m_checked; }
		void setChecked(bool check);

		virtual bool onMouseEnter();
		virtual bool onMouseLeave();
		virtual bool onMouseMove();
		virtual bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state);
		virtual bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state);

		virtual void init(xml::node& node);

		/// The box, the space after it and the text; as tall as the taller
		/// of the box and the text. The box keeps its image's shape at that
		/// height, the way render() draws it.
		virtual Size getPreferredSize();

	protected:
		/// checked (1), hovered (2), held down with the cursor on it (4)
		int visualState() override;
		/// Width of a box image drawn `height` tall, its shape kept.
		static float BoxWidth(const Size& image, float height);
		/// The box image for a visualState().
		const Image* boxImage(int state) const;

		/// Space between the box and the text, as render() draws it.
		static constexpr float TextSpacing = 4.f;

		bool m_checked;
		bool m_hovered;
		bool m_pushed;

	private:
		/// Sets Checked, Hovered and Pressed to what visualState() shows.
		/// Called wherever one of the three can change.
		void syncStateBits();

	protected:

		ImagesetPtr m_imgset;
		const Image* m_imgUnchecked;
		const Image* m_imgChecked;
		const Image* m_imgUncheckedHovered;
		const Image* m_imgCheckedHovered;
		// optional: while the mouse button is held on the box
		const Image* m_imgUncheckedPushed;
		const Image* m_imgCheckedPushed;
	};
}