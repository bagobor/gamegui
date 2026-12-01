#pragma once

#include "color.h"
#include "rect.h"

#include <algorithm>
#include <cmath>

namespace gui
{
	/// Effects drawn under a text's glyphs from the font's distance field:
	/// a soft shadow, a glow and an outline, in that order, then the glyphs.
	/// Each one is drawn when its colour is not fully transparent. Sizes are
	/// in GUI units; together an effect reaches at most Font::getEffectReach()
	/// beyond the glyph outline, and is clamped to that.
	struct TextEffects
	{
		TextEffects()
			: outlineColor(0.f, 0.f, 0.f, 0.f), outlineWidth(1.f),
			  glowColor(0.f, 0.f, 0.f, 0.f), glowSize(4.f),
			  shadowColor(0.f, 0.f, 0.f, 0.f), shadowOffset(2.f, 2.f), shadowSoftness(1.5f)
		{
		}

		Color outlineColor;
		float outlineWidth;		//!< how far the outline reaches past the glyph

		Color glowColor;
		float glowSize;			//!< how far the glow fades out, past the outline

		Color shadowColor;
		point shadowOffset;
		float shadowSoftness;	//!< blur radius; 0 gives a hard edge

		bool hasOutline() const { return outlineColor.getAlpha() > 0.f && outlineWidth > 0.f; }
		bool hasGlow() const { return glowColor.getAlpha() > 0.f && glowSize > 0.f; }
		bool hasShadow() const { return shadowColor.getAlpha() > 0.f; }
		bool any() const { return hasOutline() || hasGlow() || hasShadow(); }

		/// How far past the glyphs the effects reach, in GUI units, before
		/// the font's limit.
		float extent() const
		{
			// (std::max) because this header reaches files where windows.h
			// still defines max as a macro
			const float outline = hasOutline() ? outlineWidth : 0.f;
			float e = outline;
			if (hasGlow())
				e = (std::max)(e, outline + glowSize);
			if (hasShadow())
				e = (std::max)(e, outline + shadowSoftness + (std::max)(std::fabs(shadowOffset.x), std::fabs(shadowOffset.y)));
			return e;
		}
	};
}
