#pragma once

#include "vector.h"

#include <memory>
#include <string>


namespace gui
{
	class Imageset;
	typedef std::shared_ptr<Imageset> ImagesetPtr;

	class Image;
	class Renderer;

	class  Cursor
	{
	public:
		explicit Cursor(Renderer& r);
		~Cursor();

		void setImageset(ImagesetPtr set) { m_cursors = set; }
		void setType(std::string curname);
		std::string getType() const;
		const Image* getImage() const { return m_currentCursor; }
		void render();

		void setPosition(point pt);
		point getPosition() const;
		bool hasPosition() const { return m_hasPosition; }

		bool isVisible() const { return m_visible; }
		void setVisible(bool visible)  { m_visible = visible; }
		void hide() { m_visible = false; }
		void show() { m_visible = true; }

	protected:
		Cursor& operator=(const Cursor&) { return *this; }
		bool			m_visible;
		bool m_hasPosition = false;
		ImagesetPtr		m_cursors;
		point			m_cursorPos;
		point			m_renderPos;
		const Image*	m_currentCursor;
		Renderer&		m_render;
	};
}
