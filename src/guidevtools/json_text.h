#pragma once
// Private to guidevtools: text from the GUI made fit for JSON, and measured
// as the frontend measures it.

#include <cstddef>
#include <string>

namespace gui::devtools
{
	/// text with every part that is not UTF-8 replaced by U+FFFD: a stray
	/// byte, a sequence cut short, an overlong form, a surrogate, a code
	/// point past U+10FFFF. Each maximal part that could begin a character
	/// becomes one U+FFFD, as Unicode advises (and as browsers decode), so
	/// "\xE2\x82" gives one and "\xC0\xAF" two. Valid text comes back as it
	/// was. Every string from the GUI goes into a reply through here:
	/// toText would repair it anyway, but a string repaired at its source
	/// is the same in every reply and event, and in what the DevTools
	/// compares and measures (utf16Length).
	inline std::string jsonSafe(const std::string& text)
	{
		static const char kReplacement[] = "\xEF\xBF\xBD";
		std::string out;
		out.reserve(text.size());
		const size_t n = text.size();
		size_t i = 0;
		while (i < n)
		{
			const unsigned char lead = static_cast<unsigned char>(text[i]);
			if (lead < 0x80)
			{
				out += static_cast<char>(lead);
				++i;
				continue;
			}
			// the length of the sequence lead begins, and the range its
			// second byte must be in (the rest are 0x80..0xBF)
			size_t length = 0;
			unsigned char low = 0x80;
			unsigned char high = 0xBF;
			if (lead >= 0xC2 && lead <= 0xDF)
				length = 2;
			else if (lead >= 0xE0 && lead <= 0xEF)
			{
				length = 3;
				if (lead == 0xE0)
					low = 0xA0;		// no overlong forms
				else if (lead == 0xED)
					high = 0x9F;	// no surrogates
			}
			else if (lead >= 0xF0 && lead <= 0xF4)
			{
				length = 4;
				if (lead == 0xF0)
					low = 0x90;		// no overlong forms
				else if (lead == 0xF4)
					high = 0x8F;	// nothing past U+10FFFF
			}
			if (length == 0)
			{
				// a continuation byte, or a lead no character begins with
				out += kReplacement;
				++i;
				continue;
			}
			size_t taken = 1;
			while (taken < length && i + taken < n)
			{
				const unsigned char next = static_cast<unsigned char>(text[i + taken]);
				const unsigned char min = taken == 1 ? low : static_cast<unsigned char>(0x80);
				const unsigned char max = taken == 1 ? high : static_cast<unsigned char>(0xBF);
				if (next < min || next > max)
					break;
				++taken;
			}
			if (taken == length)
				out.append(text, i, length);
			else
				out += kReplacement;
			i += taken;
		}
		return out;
	}

	/// The length of UTF-8 text in UTF-16 code units, as the frontend's
	/// JavaScript counts a column: one for each character, two for one past
	/// U+FFFF. text is valid UTF-8 (jsonSafe's).
	inline size_t utf16Length(const std::string& text)
	{
		size_t units = 0;
		for (const char c : text)
		{
			const unsigned char byte = static_cast<unsigned char>(c);
			if (byte < 0x80 || byte >= 0xC0)
				units += byte >= 0xF0 ? 2 : 1;	// a character's first byte
		}
		return units;
	}
}
