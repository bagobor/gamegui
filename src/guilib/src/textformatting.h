#pragma once

namespace gui
{
	enum TextFormatting
	{
		LeftAligned,
		RightAligned,
		Centred,
		Justified,
		WordWrapLeftAligned,
		WordWrapRightAligned,
		WordWrapCentred,
		WordWrapJustified
	};

	/// What a label does with text that does not fit it.
	enum TextOverflow
	{
		/// draws what fits and clips the rest
		OverflowClip,
		/// ends the last line that fits with an ellipsis
		OverflowEllipsis
	};
}
