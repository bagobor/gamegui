#pragma once

namespace gui
{
	/*!
	\brief
	Class that holds the size (width & height) of something.
	*/
	class  Size
	{
	public:
		Size(float w = 0, float h = 0) : width(w), height(h) {}

		bool operator==(const Size& other) const;
		bool operator!=(const Size& other) const;

		float width, height;
	};

	inline bool Size::operator==(const Size& other) const
	{
		return width == other.width && height == other.height;
	}

	inline bool Size::operator!=(const Size& other) const
	{
		return !operator==(other);
	}

	inline Size operator*(const Size& lhs,const Size& rhs)
	{
		return Size(lhs.width * rhs.width, lhs.height * rhs.height);
	}

	inline Size operator/(const Size& lhs,const Size& rhs)
	{
		return Size(lhs.width / rhs.width, lhs.height / rhs.height);
	}
}
