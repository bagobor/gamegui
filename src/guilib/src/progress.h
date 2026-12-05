#pragma once

#include "label.h"

namespace gui
{
	class Image;
	class Imageset;
	typedef std::shared_ptr<Imageset> ImagesetPtr;

	class Progress : public Label
	{
	public:
		typedef Progress self_t;
		Progress(System& sys, const std::string& name = std::string());
		virtual ~Progress();

		static const char* GetType() { return "Progress"; }
		const char* getType() const override { return self_t::GetType(); }

		void render(const Rect& finalRect, const Rect& finalClip) override;

		float getProgress() const { return m_progress; }
		void setProgress(float val)
		{
			m_progress = val;
			invalidate();
		}

		void init(xml::node& node) override;

		/// Keeps its size in a layout: its text does not decide it.
		Size getPreferredSize() override { return WindowBase::getPreferredSize(); }

	protected:
		float m_progress;
	};

	class ProgressBar : public Progress
	{
	public:
		typedef ProgressBar self_t;
		ProgressBar(System& sys, const std::string& name = std::string());
		virtual ~ProgressBar();

		static const char* GetType() { return "ProgressBar"; }
		const char* getType() const override { return self_t::GetType(); }

		void render(const Rect& finalRect, const Rect& finalClip) override;

		void init(xml::node& node) override;

	protected:
		ImagesetPtr m_imgset;
		
		// progress imagery
		const Image*	m_leftImg;
		const Image*	m_rightImg;
		const Image*	m_backImg;
		const Image*	m_trackImg;	// optional: drawn over the whole control, under the bar
		const Image*	m_stopImg;	// optional: marks the end of the track
		float			m_trackGap;	// between the bar and the rest of the track

		bool m_signed;
	};

	class  ImageBar : public Progress
	{
	public:
		typedef ImageBar self_t;
		ImageBar(System& sys, const std::string& name = std::string());
		virtual ~ImageBar(void);

		static const char* GetType() { return "ImageBar"; }
		const char* getType() const override { return self_t::GetType(); }

		void render(const Rect& finalRect, const Rect& finalClip) override;

		void init(xml::node& node) override;

	protected:
		ImagesetPtr m_imgset;
		
		// progress imagery
		const Image*	m_backImg;
		const Image*	m_foreImg;
	};
}