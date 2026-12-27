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
		const char* getType() const override { return self_t::GetType(); }

		void render(const Rect& finalRect, const Rect& finalClip) override;

		bool isChecked() const { return m_checked; }
		virtual void setChecked(bool check);

		bool onMouseEnter() override;
		bool onMouseLeave() override;
		bool onMouseMove() override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onFocusLost(WindowBase* newFocus) override;
		bool onCaptureLost() override;

		void init(xml::node& node) override;

		/// The box, the space after it and the text; as tall as the taller
		/// of the box and the text. The box keeps its image's shape at that
		/// height, the way render() draws it.
		Size getPreferredSize() override;

	protected:
		/// A click or Space/Return: a check box toggles and raises
		/// On_StateChanged. A radio button checks itself instead.
		virtual void activate();
		/// Raises On_StateChanged and sends StateChangedEvent.
		void notifyStateChanged();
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
		EventArgs::Keys m_activationKey{};

		/// Sets Checked, Hovered and Pressed to what visualState() shows.
		/// Called wherever one of the three can change.
		void syncStateBits();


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
