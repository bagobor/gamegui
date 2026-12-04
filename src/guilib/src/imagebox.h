#pragma once

#include "window.h"
#include "imagesetmanager.h"
#include "imageops.h"

namespace gui
{
	class Imageset;
	typedef std::shared_ptr<Imageset> ImagesetPtr;

	class ImageBox : public WindowBase
	{
	public:
		typedef ImageBox self_t;
		ImageBox(System& sys, const std::string& name = std::string());
		virtual ~ImageBox();
		
		static const char* GetType() { return "ImageBox"; }
		const char* getType() const override { return self_t::GetType(); }

		/// The image of the same name in the new set, or none; a set that
		/// cannot be loaded leaves both as they are.
		void setImageset(const std::string& set);
		std::string getImageset() const;

		void setImage(const std::string& image);
		std::string getImage() const;

		/// A name it does not know leaves the format as it is.
		void setVertFormat(const std::string& format)
		{
			StringToImageOps(format, m_vformat);
			invalidate();
		}
		std::string getVertFormat() const { return ImageOpsToString(m_vformat); }

		void setHorzFormat(const std::string& format)
		{
			StringToImageOps(format, m_hformat);
			invalidate();
		}
		std::string getHorzFormat() const { return ImageOpsToString(m_hformat); }

		void render(const Rect& finalRect, const Rect& finalClip) override;

		void init(xml::node& node) override;

	protected:
		ImagesetPtr m_imgset;
		const Image* m_img;
		ImageOps	m_vformat;
		ImageOps	m_hformat;
	};
}