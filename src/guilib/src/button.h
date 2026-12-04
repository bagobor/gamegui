#pragma once

#include "label.h"

namespace gui
{
	class Image;
	class Imageset;
	typedef std::shared_ptr<Imageset> ImagesetPtr;

	class Button : public Label
	{
	public:
		enum States
		{
			Normal,
			Hovered,
			Pushed,
			Disabled
		};

		struct StateImagery
		{
			//TODO: add color
			const Image* backImg;
			const Image* leftImg;
			const Image* rightImg;
		};

	public:
		typedef Button self_t;
		Button(System& sys, const std::string& name = std::string());
		virtual ~Button(void);

		static const char* GetType() { return "Button"; }
		virtual const char* getType() const { return self_t::GetType(); }

		virtual void render(const Rect& finalRect, const Rect& finalClip);

		virtual bool onMouseEnter(void);
		virtual bool onMouseLeave(void);
		virtual bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state);
		virtual bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state);
		virtual bool onCaptureLost(void);

		virtual void init(xml::node& node);

		/// The caption's width plus padding on both sides; the height stays.
		virtual Size getPreferredSize();

		States getState() const { return m_state; }

	protected:
		States getStateByString(const std::string& type);
		/// Moves to st; the window animates the change (see visualState).
		void setState(States st);
		/// A disabled button shows its Disabled images when the skin has
		/// them, and otherwise its normal ones, fainter: never a hover.
		int visualState() override
		{
			if (!isEnabled())
				return hasLook(Disabled) ? Disabled : Normal;
			return m_state;
		}
		bool drawsDisabledLook() const override { return hasLook(Disabled); }
		/// Whether the skin has images for the state.
		virtual bool hasLook(int st) const { return m_states.count(st) != 0; }
		const StateImagery& imagery(int st) const;

	protected:
		typedef std::map<unsigned int, StateImagery> StateMap; 

		StateMap m_states;		
		ImagesetPtr m_imgset;
		States m_state;
	};

	class  ImageButton : public Button
	{
	public:
		typedef ImageButton self_t;
		ImageButton(System& sys, const std::string& name = std::string());
		virtual ~ImageButton();

		static const char* GetType() { return "ImageButton"; }
		virtual const char* getType() const { return self_t::GetType(); }

		virtual void render(const Rect& finalRect, const Rect& finalClip);

		virtual void init(xml::node& node);

		/// An image button keeps its size: it has no caption to fit.
		virtual Size getPreferredSize() { return WindowBase::getPreferredSize(); }

		void setStateImage(States state, const Image* image) { m_stateimg[state] = image; invalidate(); }
		const Image* getStateImage(States state) { return m_stateimg[state]; }

	protected:
		const Image* stateImage(int st) const;
		bool hasLook(int st) const override { return stateImage(st) != nullptr; }

		typedef std::map<unsigned int, const Image*> StateImages; 
		StateImages m_stateimg;
	};

	class  Thumb : public ImageButton
	{
	public:
		typedef Thumb self_t;
		Thumb(System& sys, const std::string& name = std::string());
		virtual ~Thumb(void);

		static const char* GetType() { return "Thumb"; }
		virtual const char* getType() const { return self_t::GetType(); }

		float getProgress() const;
		void setProgress(float p);

		void setTrackarea(const Rect& rc);
		const Rect& getTrackarea() const { return m_trackarea; }

		/// The axis it is dragged along.
		bool isHorizontal() const { return m_horiz; }
		virtual bool dragsWithPointer() const { return true; }

		virtual bool onMouseMove();
		virtual bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state);

		virtual void render(const Rect& finalRect, const Rect& finalClip);

		virtual void init(xml::node& node);

	protected:
		bool m_movable;
		bool m_horiz;
		point m_offset;
		Rect m_trackarea;
	};

	class  ScrollThumb : public Thumb
	{
	public:
		typedef ScrollThumb self_t;
		ScrollThumb(System& sys, const std::string& name = std::string());
		virtual ~ScrollThumb(void);

		static const char* GetType() { return "ScrollThumb"; }
		virtual const char* getType() const { return self_t::GetType(); }
		
		virtual void render(const Rect& finalRect, const Rect& finalClip);

		virtual void init(xml::node& node);
	};
}