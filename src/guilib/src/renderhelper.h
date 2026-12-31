#pragma once

#include "font.h"
#include "imageops.h"
#include "renderer.h"
#include "texteffects.h"

#include <cassert>
#include <string>

namespace gui
{
	class RenderHelper
	{
	public:
		RenderHelper(Renderer& r) : m_render(r) {}
		~RenderHelper() {}

		void setGlassSettings(float tint, float blur, float refraction)
		{
			m_render.setGlassSettings(tint, blur, refraction);
		}

		void setGlassReflection(float strength) { m_render.setGlassReflection(strength); }

		void drawImage(const Image* img, Rect& dest, Rect& clip, Color col, ImageOps h, ImageOps v)
		{
			assert(img);
			m_render.draw(*img, dest, 0.f, clip, ColorRect(col), h, v);
		}
		/// effects may be null (in script: left out or nil) for plain text.
		/// They are drawn inside clip, and reach past the glyphs by up to
		/// effects->extent(): leave that much room in clip around area.
		void drawText(Font* font, std::string text, Rect& area, Rect& clip, TextFormatting fmt, Color col,
			const TextEffects* effects = nullptr)
		{
			if(font && !text.empty())
				font->drawText(text, area, 0.f, clip, fmt, ColorRect(col), 1.f, 1.f,
					effects && effects->any() ? effects : nullptr);
		}

	protected:
		Renderer& m_render;
	};
}
