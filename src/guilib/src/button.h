#pragma once

#include "label.h"
#include "transition.h"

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

		virtual bool onTick(float delta);

		/// How long a change of state takes to show, in seconds, and its
		/// curve (see Easing::parse). The scheme's <Transitions> sets the
		/// default, the <States> node's "transition" and "easing" attributes
		/// override it; 0 switches at once.
		void setTransition(float seconds);
		float getTransition() const { return m_transition.getDuration(); }
		bool setTransitionEasing(const std::string& easing);
		const Easing& getTransitionEasing() const { return m_transition.getEasing(); }
		/// True while a change of state is still showing.
		bool isTransitioning() const { return m_transition.isRunning(); }

	protected:
		States getStateByString(const std::string& type);
		/// Moves to st, animating the change when a transition is set.
		void setState(States st);
		/// The state the drawing comes from, and how much of m_state shows
		/// over it (1 when no change is under way).
		States shownFrom() const { return m_transition.isRunning() ? (States)m_transition.from() : m_state; }
		float shownWeight() const { return m_transition.weight(); }
		const StateImagery& imagery(States st) const;
		/// Reads "transition" and "easing" from a <States> node.
		void initTransition(xml::node& states);

	protected:
		typedef std::map<unsigned int, StateImagery> StateMap; 

		StateMap m_states;		
		ImagesetPtr m_imgset;
		States m_state;
		StateTransition m_transition;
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

		void setStateImage(States state, const Image* image) { m_stateimg[state] = image; }
		const Image* getStateImage(States state) { return m_stateimg[state]; }

	protected:
		const Image* stateImage(States st) const;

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