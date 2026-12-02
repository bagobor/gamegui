#pragma once
#include <cfloat>

#include "vector.h"
#include "size.h"




namespace gui
{
	/*!
	\brief
	Class encapsulating operations on a Rectangle
	*/
	class  Rect
	{
	public:
		Rect() : m_left(0), m_top(0), m_right(0), m_bottom(0) {}
		Rect(float left, float top, float right, float bottom);
		Rect(const point& pos, const Size& sz);

		point	getPosition() const;
		float	getWidth() const;
		float	getHeight() const;
		Size	getSize() const;

		void	setPosition(const point& pt);
		void	setWidth(float width);
		void	setHeight(float height);
		void	setSize(const Size& size);

		Rect	getIntersection(const Rect& rect) const;
		Rect&	offset(const point& pt);
		bool	isPointInRect(const point& pt) const;
		Rect&	constrainSizeMax(const Size& sz);
		Rect&	constrainSizeMin(const Size& sz);

		Rect&	constrainSize(const Size& max_sz, const Size& min_sz);

		Rect&	scale(const Size& size);
		Rect&	scale_u(float scalar);

		bool	empty(void) const;

		bool	operator==(const Rect& rhs) const;
		bool	operator!=(const Rect& rhs) const;
		Rect operator*(float scalar) const;
		const Rect& operator*=(float scalar);
		const Rect& operator*=(const Size& sz);

		float	m_left, m_top, m_right, m_bottom;
	};

	// The constructors and the intersection run once per drawn quad: inline.
	inline Rect::Rect(float left, float top, float right, float bottom)
		: m_left(left)
		, m_top(top)
		, m_right(right)
		, m_bottom(bottom)
	{
	}

	inline Rect::Rect(const point& pos, const Size& sz)
		: m_left(pos.x)
		, m_top(pos.y)
		, m_right(pos.x + sz.width)
		, m_bottom(pos.y + sz.height)
	{
	}

	/// The intersection of 'this' with 'rect': an empty Rect when they do not overlap.
	inline Rect Rect::getIntersection(const Rect& rect) const
	{
		// check for total exclusion
		if ((m_right > rect.m_left) &&
			(m_left < rect.m_right) &&
			(m_bottom > rect.m_top) &&
			(m_top < rect.m_bottom))
		{
			float left = (m_left > rect.m_left) ? m_left : rect.m_left;
			float right = (m_right < rect.m_right) ? m_right : rect.m_right;
			float top = (m_top > rect.m_top) ? m_top : rect.m_top;
			float bottom = (m_bottom < rect.m_bottom) ? m_bottom : rect.m_bottom;

			return Rect(left, top, right, bottom);
		}
		return Rect();
	}

	inline Rect& Rect::offset(const point& pt)
	{
		m_left		+= pt.x;
		m_right		+= pt.x;
		m_top		+= pt.y;
		m_bottom	+= pt.y;
		return *this;
	}

	inline Rect& Rect::scale(const Size& size)
	{
		const float scaleX = 1 / size.width;
		const float scaleY = 1 / size.height;
		m_left *= scaleX;
		m_right *= scaleX;
		m_top *= scaleY;
		m_bottom *= scaleY;

		return *this;
	}

	inline point Rect::getPosition() const
	{
		return point(m_left, m_top);
	}
	inline float Rect::getWidth() const
	{
		return m_right - m_left;
	}
	inline float Rect::getHeight() const
	{
		return m_bottom - m_top;
	}
	inline Size Rect::getSize() const
	{
		return Size(getWidth(), getHeight());
	}
	inline void Rect::setWidth(float width)
	{
		m_right = m_left + width;
	}
	inline void Rect::setHeight(float height)
	{
		m_bottom = m_top + height;
	}
	inline void Rect::setSize(const Size& size)
	{
		setWidth(size.width);
		setHeight(size.height);
	}

	inline bool Rect::empty(void) const
	{
		//const float FLT_EPSILON  = 1e-5;
		return !(getWidth() > FLT_EPSILON && getHeight() > FLT_EPSILON);
	}

	inline bool	Rect::operator==(const Rect& rhs) const
	{
		return ((m_left == rhs.m_left) && (m_right == rhs.m_right) && (m_top == rhs.m_top) && (m_bottom == rhs.m_bottom));
	}

	inline bool	Rect::operator!=(const Rect& rhs) const
	{
		return !operator==(rhs);
	}
	inline Rect Rect::operator*(float scalar) const
	{
		return Rect(m_left * scalar, m_top * scalar, m_right * scalar, m_bottom * scalar);
	}
	inline const Rect& Rect::operator*=(float scalar)
	{
		m_left *= scalar;
		m_top *= scalar;
		m_right *= scalar;
		m_bottom *= scalar;
		return *this;
	}
	inline const Rect& Rect::operator*=(const Size& sz)
	{
		return  scale(sz);
	}
}
