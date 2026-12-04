#include "stdafx.h"

#include "editbox.h"

#include "system.h"
#include "windowmanager.h"
#include "renderer.h"
#include "font.h"
#include "utils.h"
#include "eventtypes.h"

#include "../xml/xml.h"

#include <algorithm>
#include <vector>

#include <cctype>

#include "graphemebreak.h"
#include "wordbreak.h"

namespace gui
{
	namespace
	{
		bool isLead(wchar_t c) { return (unsigned)c >= 0xD800 && (unsigned)c <= 0xDBFF; }

		/// One flag per offset 0..length: true where a grapheme cluster
		/// starts or the text ends (Unicode's extended grapheme clusters, so
		/// a surrogate pair, a letter with its combining marks, a flag, an
		/// emoji with its skin tone or a ZWJ sequence is one character).
		std::vector<bool> clusterBounds(const std::wstring& text)
		{
			const size_t len = text.length();
			std::vector<bool> bounds(len + 1, false);
			bounds[0] = bounds[len] = true;
			if (len < 2)
				return bounds;
			std::vector<utf16_t> units(text.begin(), text.end());
			std::vector<char> brks(len);
			set_graphemebreaks_utf16(units.data(), len, nullptr, brks.data());
			// brks[i] is the break after unit i
			for (size_t i = 0; i + 1 < len; ++i)
				bounds[i + 1] = brks[i] == GRAPHEMEBREAK_BREAK;
			return bounds;
		}

		/// The caret position one character (grapheme cluster) before pos.
		size_t prevPos(const std::wstring& text, size_t pos)
		{
			if (pos > text.length()) return text.length();
			const std::vector<bool> bounds = clusterBounds(text);
			while (pos > 0 && !bounds[--pos]) {}
			return pos;
		}

		/// The caret position one character after pos.
		size_t nextPos(const std::wstring& text, size_t pos)
		{
			if (pos >= text.length()) return text.length();
			const std::vector<bool> bounds = clusterBounds(text);
			while (!bounds[++pos]) {}
			return pos;
		}

		/// pos moved to the start of the character it falls inside.
		size_t snapPos(const std::wstring& text, size_t pos)
		{
			if (pos >= text.length()) return pos;
			const std::vector<bool> bounds = clusterBounds(text);
			while (!bounds[pos]) --pos;
			return pos;
		}

		/// pos moved to the end of the character it falls inside.
		size_t ceilPos(const std::wstring& text, size_t pos)
		{
			if (pos >= text.length()) return text.length();
			const std::vector<bool> bounds = clusterBounds(text);
			while (!bounds[pos]) ++pos;
			return pos;
		}

		/// One flag per offset 0..length: true where a word, a run of
		/// spaces or a punctuation mark starts or the text ends (Unicode's
		/// word boundaries).
		std::vector<bool> wordBounds(const std::wstring& text)
		{
			const size_t len = text.length();
			std::vector<bool> bounds(len + 1, false);
			bounds[0] = bounds[len] = true;
			if (len < 2)
				return bounds;
			std::vector<utf16_t> units(text.begin(), text.end());
			std::vector<char> brks(len);
			set_wordbreaks_utf16(units.data(), len, nullptr, brks.data());
			// brks[i] is the break after unit i
			for (size_t i = 0; i + 1 < len; ++i)
				bounds[i + 1] = brks[i] == WORDBREAK_BREAK;
			return bounds;
		}

		/// False for spaces and punctuation: a stretch between two word
		/// boundaries made of these alone is not a word to stop at.
		bool isWordUnit(wchar_t c)
		{
			const unsigned u = (unsigned)c;
			if (u < 0x80)
				return isalnum((int)u) || u == '_';
			// no-break space, general punctuation, CJK symbols and punctuation
			return !(u == 0xA0 || (u >= 0x2000 && u <= 0x206F) || (u >= 0x3000 && u <= 0x303F));
		}

		bool hasWordUnit(const std::wstring& text, size_t from, size_t to)
		{
			for (size_t i = from; i < to; ++i)
				if (isWordUnit(text[i]))
					return true;
			return false;
		}

		/// The end of the word at or after pos.
		size_t nextWordPos(const std::wstring& text, size_t pos)
		{
			const size_t len = text.length();
			if (pos >= len) return len;
			const std::vector<bool> bounds = wordBounds(text);
			while (pos < len)
			{
				size_t end = pos + 1;
				while (!bounds[end]) ++end;
				const bool word = hasWordUnit(text, pos, end);
				pos = end;
				if (word) break;
			}
			return pos;
		}

		/// The start of the word at or before pos.
		size_t prevWordPos(const std::wstring& text, size_t pos)
		{
			pos = (std::min)(pos, text.length());
			const std::vector<bool> bounds = wordBounds(text);
			while (pos > 0)
			{
				size_t start = pos - 1;
				while (!bounds[start]) --start;
				const bool word = hasWordUnit(text, start, pos);
				pos = start;
				if (word) break;
			}
			return pos;
		}

		/// The stretch between two word boundaries that holds pos (the last
		/// one for a pos at the end of the text).
		void wordAt(const std::wstring& text, size_t pos, size_t& start, size_t& end)
		{
			const size_t len = text.length();
			start = end = 0;
			if (!len) return;
			const std::vector<bool> bounds = wordBounds(text);
			pos = (std::min)(pos, len - 1);
			start = pos;
			while (!bounds[start]) --start;
			end = pos + 1;
			while (!bounds[end]) ++end;
		}

		/// Typed text as the UTF-16 units the box stores: a code point past
		/// U+FFFF arrives as one unit where wchar_t is 32 bits wide.
		std::wstring toUnits(const wchar_t* text)
		{
			std::wstring out;
			for (; text && *text; ++text)
			{
				const unsigned c = (unsigned)*text;
				if (c > 0xFFFF && c <= 0x10FFFF)
				{
					out += (wchar_t)(0xD800 + ((c - 0x10000) >> 10));
					out += (wchar_t)(0xDC00 + ((c - 0x10000) & 0x3FF));
				}
				else if (c <= 0xFFFF)
					out += (wchar_t)c;
			}
			return out;
		}

		/// Shortens text to at most length units without splitting a
		/// character.
		void cutText(std::wstring& text, size_t length)
		{
			if (text.length() <= length)
				return;
			text.resize(snapPos(text, length));
		}
	}

	Editbox::Editbox(System& sys, const std::string& name) :
		Label(sys, name),
		m_backImg(0),
		m_leftImg(0),
		m_rightImg(0),
		m_caretImg(0),
		m_selectImg(0),
		m_focusImg(0),
		m_caretPos(0),
		m_selectionStart(0),
		m_selectionEnd(0),
		m_dragPos(0),
		m_selecting(false),
		m_maxLength(65535),
		m_editOffset(0.f),
		m_readOnly(false),
		m_maskChar(L'*'),
		m_password(false),
		m_numeric(false)
	{
	}

	Editbox::~Editbox(void)
	{
	}

	void Editbox::setText(const std::string& text)
	{
		invalidate();
		// the old selection may lie past the end of the new text
		clearSelection();
		m_editText = UTF8ToUTF16(text);
		cutText(m_editText, m_maxLength);
		m_text = UTF16ToUTF8(m_editText);
		// new text starts unscrolled: an offset kept from the old text (or
		// from a narrower box) could leave the new one wholly out of view
		m_editOffset = 0.f;
		setCaretPos(m_editText.length());
	}

	std::string Editbox::getText() const
	{
		return UTF16ToUTF8(m_editText);
	}

	void Editbox::setNumeric(bool status) 
	{
		if (status == m_numeric) return;
		m_numeric = status;
		// only text a numeric box could not hold is cleared
		if (m_numeric && !ValidateNumeric(m_editText))
			setText("");
		invalidate();
	}

	bool Editbox::onMouseMove(void)
	{
		if(m_selecting)
		{
			size_t end = getTextIndexAtPoint(m_system.getCursor().getPosition());
			setCaretPos(end);
			setSelection(m_dragPos, end);
			invalidate();
		}
		return true;
	}

	bool Editbox::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
	{
		if(state == EventArgs::Down)
		{
			setInputFocus(true);
			m_system.queryCaptureInput(this);
			// with Shift the selection reaches from where it started (or from
			// the caret) to the click
			const bool extend = m_system.isSysKeyPressed(SHIFT);
			m_dragPos = extend ? selectionAnchor() : getTextIndexAtPoint(m_system.getCursor().getPosition());
			clearSelection();
			m_selecting = true;
			const size_t at = getTextIndexAtPoint(m_system.getCursor().getPosition());
			setCaretPos(at);
			if (extend)
				setSelection(m_dragPos, at);
			invalidate();
		}
		else
		{
			if(m_selecting)
			{
				m_selecting = false;
				size_t end = getTextIndexAtPoint(m_system.getCursor().getPosition());
				setCaretPos(end);
				setSelection(m_dragPos, end);

				m_system.queryCaptureInput(0);
				invalidate();
			}		
		}
		return true;
	}

	bool Editbox::onMouseDouble(EventArgs::MouseButtons btn)
	{
		if (btn != EventArgs::Left)
			return Label::onMouseDouble(btn);

		// the press before it started a drag selection: the release that
		// follows must not put it back
		if (m_selecting)
		{
			m_selecting = false;
			m_system.queryCaptureInput(0);
		}

		size_t start = 0;
		size_t end = m_editText.length();
		// a password box gives no word boundaries away
		if (!m_password)
			wordAt(m_editText, getTextIndexAtPoint(m_system.getCursor().getPosition()), start, end);
		setCaretPos(end);
		setSelection(start, end);
		Label::onMouseDouble(btn);
		return true;
	}

	bool Editbox::onCaptureLost(void)
	{
		if(m_selecting)
		{
			size_t end = getTextIndexAtPoint(m_system.getCursor().getPosition());
			setCaretPos(end);
			setSelection(m_dragPos, end);
		}
		invalidate();
		m_selecting = false;
		return true;
	}

	size_t Editbox::selectionAnchor() const
	{
		if (m_selectionStart == m_selectionEnd)
			return m_caretPos;
		return m_caretPos == m_selectionStart ? m_selectionEnd : m_selectionStart;
	}

	void Editbox::moveCaret(size_t to, bool extend)
	{
		if (extend)
		{
			const size_t anchor = selectionAnchor();
			setCaretPos(to);
			setSelection(anchor, m_caretPos);
		}
		else
		{
			clearSelection();
			setCaretPos(to);
		}
	}

	size_t Editbox::wordTarget(bool forward) const
	{
		// a password box gives no word boundaries away
		if (m_password)
			return forward ? m_editText.length() : 0;
		return forward ? nextWordPos(m_editText, m_caretPos) : prevWordPos(m_editText, m_caretPos);
	}

	void Editbox::selectAll()
	{
		setCaretPos(m_editText.length());
		setSelection(0, m_editText.length());
	}

	bool Editbox::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if(state == EventArgs::Down)
		{
			const bool shift = m_system.isSysKeyPressed(SHIFT);
			const bool command = m_system.isCommandKeyPressed();
			const bool word = m_system.isWordKeyPressed();
			// where the command key is not the word key (Apple keyboards),
			// the command key and an arrow are Home and End
			const bool toEdge = command && m_system.getCommandKey() != m_system.getWordKey();
			const bool selected = m_selectionStart != m_selectionEnd;
			const bool classic = m_system.getCommandKey() == CONTROL;

			switch(key)
			{
			case EventArgs::K_LEFT:
				if (toEdge)
					moveCaret(0, shift);
				else if (word)
					moveCaret(wordTarget(false), shift);
				// a plain arrow leaves the caret at the selection's edge
				else if (selected && !shift)
					moveCaret(m_selectionStart, false);
				else
					moveCaret(prevPos(m_editText, m_caretPos), shift);
				break;
			case EventArgs::K_RIGHT:
				if (toEdge)
					moveCaret(m_editText.length(), shift);
				else if (word)
					moveCaret(wordTarget(true), shift);
				else if (selected && !shift)
					moveCaret(m_selectionEnd, false);
				else
					moveCaret(nextPos(m_editText, m_caretPos), shift);
				break;
			case EventArgs::K_HOME:
				moveCaret(0, shift);
				break;
			case EventArgs::K_END:
				moveCaret(m_editText.length(), shift);
				break;
			case EventArgs::K_A:
				if (command)
					selectAll();
				break;
			case EventArgs::K_C:
				if (command)
					copy();
				break;
			case EventArgs::K_X:
				if (command)
					cut();
				break;
			case EventArgs::K_V:
				if (command)
					paste();
				break;
			case EventArgs::K_INSERT:
				// the older shortcuts of keyboards whose command key is Control
				if (classic && command)
					copy();
				else if (classic && shift)
					paste();
				break;
			case EventArgs::K_DELETE:
				if (classic && shift && selected)
					cut();
				else if (!m_readOnly)
				{
					// with the word key, up to the end of the word
					if (word && !selected)
						setSelection(m_caretPos, wordTarget(true));
					handleDelete();
					clampCaret();
					clearSelection();
				}
				break;
			case EventArgs::K_BACK:
				if (!m_readOnly)
				{
					if (word && !selected)
						setSelection(wordTarget(false), m_caretPos);
					handleBackspace();
					clampCaret();
					clearSelection();
				}
				break;
			case EventArgs::K_RETURN:
				// a read-only box has nothing the user could accept
				if (!m_readOnly)
					send(events::TextAcceptedEvent());
				break;
			default:
				break;
			};
		}
		return Label::onKeyboardButton(key, state);
	}

	bool Editbox::onFocusGained()
	{
		if (!m_caretShown)
			invalidate();
		m_caretShown = true;
		m_caretTime = 0.f;
		if (m_caretBlink > 0.f)
			startAnimationTick();
		return Label::onFocusGained();
	}

	bool Editbox::onTick(float delta)
	{
		const bool handled = Label::onTick(delta);
		if (m_caretBlink > 0.f && m_focus && !m_readOnly)
		{
			m_caretTime += delta;
			bool toggled = false;
			while (m_caretTime >= m_caretBlink)
			{
				m_caretTime -= m_caretBlink;
				m_caretShown = !m_caretShown;
				toggled = true;
			}
			if (toggled)
				invalidate();
			// WindowBase stops the tick once no transition runs
			startAnimationTick();
		}
		return handled;
	}

	void Editbox::setCaretBlink(float seconds)
	{
		m_caretBlink = seconds > 0.f ? seconds : 0.f;
		m_caretTime = 0.f;
		if (!m_caretShown)
			invalidate();
		m_caretShown = true;
		if (m_caretBlink > 0.f && m_focus)
			startAnimationTick();
	}

	bool Editbox::onFocusLost(WindowBase* newFocus)
	{
		if (!m_readOnly && newFocus != this)
			send(events::TextAcceptedEvent());
		return Label::onFocusLost(newFocus);
	}

	bool Editbox::ValidateNumeric(const std::wstring& text) const
	{
		if(text.empty())
			return true;

		static const wchar_t * mask = L"0123456789";
		return text.find_first_not_of(mask) == std::wstring::npos;
	}

	bool Editbox::onChar(const wchar_t* text)
	{
		if (m_readOnly)
			return true;

		const std::wstring units = toUnits(text);
		if(m_numeric)
		{
			if(!ValidateNumeric(units))
				return true;
		}

		// a character that does not fit leaves the text and the selection as
		// they are: it can be longer than the selection it replaces
		// a lone lead surrogate (a host that sends a pair one unit at a time)
		// needs room for its trail too, or half a character would be left
		const size_t len = m_selectionEnd - m_selectionStart;
		const size_t need = units.length() + (units.length() == 1 && isLead(units[0]) ? 1 : 0);
		if (units.empty() || m_editText.length() - len + need > m_maxLength)
		{
			invalidate();
			return Label::onChar(text);
		}
		replaceSelection(units);
		invalidate();
		return Label::onChar(text);
	}

	void Editbox::replaceSelection(const std::wstring& units)
	{
		const size_t len = m_selectionEnd - m_selectionStart;
		// where the selection was: removing it can join its neighbours into
		// one character (two lone flag letters), and the caret would snap
		// to the start of that
		size_t at = (std::min)(snapPos(m_editText, m_caretPos), m_editText.length());
		if(len > 0)
		{
			at = m_selectionStart;
			m_editText.erase(m_selectionStart, len);
		}
		clearSelection();
		m_editText.insert(at, units);
		// after what was typed, even when it joins the next character (a
		// ZWJ between two emoji): setCaretPos alone would move to its start
		setCaretPos(ceilPos(m_editText, at + units.length()));
	}

	void Editbox::copy()
	{
		// a password box would hand its text to anything that reads the clipboard
		if (m_password || m_selectionStart == m_selectionEnd)
			return;
		m_system.setClipboardText(UTF16ToUTF8(m_editText.substr(m_selectionStart, m_selectionEnd - m_selectionStart)));
	}

	void Editbox::cut()
	{
		if (m_readOnly || m_password || m_selectionStart == m_selectionEnd)
			return;
		copy();
		handleDelete();
		clampCaret();
		clearSelection();
	}

	void Editbox::paste()
	{
		if (m_readOnly)
			return;

		// one line: a line break or a tab becomes a space, other control
		// characters are dropped
		std::wstring units;
		for (wchar_t c : UTF8ToUTF16(m_system.getClipboardText()))
		{
			if (c == L'\r')
				continue;
			if (c == L'\n' || c == L'\t' || c == 0x2028 || c == 0x2029)
				units += L' ';
			else if ((unsigned)c >= 0x20 && c != 0x7F)
				units += c;
		}
		if (units.empty() || (m_numeric && !ValidateNumeric(units)))
			return;

		// what fits is pasted, cut at a character
		const size_t kept = m_editText.length() - (m_selectionEnd - m_selectionStart);
		if (kept >= m_maxLength)
			return;
		cutText(units, m_maxLength - kept);
		if (units.empty())
			return;

		replaceSelection(units);
		invalidate();
		Label::onChar(L"");
	}

	bool Editbox::onSized(bool update)
	{
		Label::onSized();
		setCaretPos(m_caretPos);
		invalidate();
		return true;
	}

	void Editbox::clearSelection()
	{
		m_selectionStart = 0;
		m_selectionEnd = 0;
		invalidate();
	}

	void Editbox::setSelection(size_t start, size_t end)
	{
		// scripts can pass any offsets: keep them inside the text, and
		// select every character they touch, not part of one
		start = (std::min)(start, m_editText.length());
		end = (std::min)(end, m_editText.length());
		if (start > end)
			std::swap(start, end);
		m_selectionStart = snapPos(m_editText, start);
		// an empty selection stays empty
		m_selectionEnd = start == end ? m_selectionStart : ceilPos(m_editText, end);

		invalidate();
	}

	size_t Editbox::getTextIndexAtPoint(const point& pt)
	{
		size_t ret = 0;
		if(m_font)
		{
			point local = transformToWndCoord(pt);
			local -= m_area.getPosition();
			local.x -= m_editOffset;
			const size_t shown = m_font->getCharAtPixel(shownText(), local.x);
			// back to an offset into the edited text: in a password box each
			// mask stands for one character, which may be several units
			if (!m_password)
				ret = shown;
			else
			{
				const std::vector<bool> bounds = clusterBounds(m_editText);
				for (size_t i = 0; i < shown && ret < m_editText.length(); ++i)
					while (!bounds[++ret]) {}
			}
		}
		return snapPos(m_editText, ret);
	}

	std::wstring Editbox::shownText() const
	{
		if (!m_password)
			return m_editText;
		return std::wstring(shownPos(m_editText.length()), m_maskChar);
	}

	size_t Editbox::shownPos(size_t pos) const
	{
		if (!m_password)
			return pos;
		pos = (std::min)(pos, m_editText.length());
		// one mask per character
		const std::vector<bool> bounds = clusterBounds(m_editText);
		return (size_t)std::count(bounds.begin() + 1, bounds.begin() + pos + 1, true);
	}

	void Editbox::clampCaret()
	{
		if(m_caretPos > m_editText.length())
			setCaretPos(m_editText.length());
	}

	void Editbox::handleDelete()
	{
		size_t len = m_selectionEnd - m_selectionStart;
		if(len > 0)
		{
			m_editText.erase(m_selectionStart, len);
			setCaretPos(m_selectionStart);
		}
		else
		{
			const size_t at = snapPos(m_editText, m_caretPos);
			if(at < m_editText.length())
				m_editText.erase(at, nextPos(m_editText, at) - at);
		}
		invalidate();
		Label::onChar(L"");
	}
	void Editbox::handleBackspace()
	{
		size_t len = m_selectionEnd - m_selectionStart;
		if(len > 0)
		{
			m_editText.erase(m_selectionStart, len);
			setCaretPos(m_selectionStart);
		}
		else
		{
			const size_t end = (std::min)(snapPos(m_editText, m_caretPos), m_editText.length());
			if(end > 0)
			{
				const size_t start = prevPos(m_editText, end);
				m_editText.erase(start, end - start);
				setCaretPos(start);
			}
		}
		invalidate();
		Label::onChar(L"");
	}

	void Editbox::setCaretPos(size_t offset)
	{
		// a caret that moves shows
		if (m_caretBlink > 0.f)
		{
			if (!m_caretShown)
				invalidate();
			m_caretShown = true;
			m_caretTime = 0.f;
		}
		// inside the text and off the middle of a character (scripts can
		// pass any offset); the caret moves even when the box cannot be measured yet
		// (no width, no font): only the scrolling waits
		offset = snapPos(m_editText, (std::min)(offset, m_editText.length()));
		m_caretPos = offset;
		if(m_area.getWidth() <= 0.f)
			return;

		// An edit box that was never given a font has nothing to measure.
		if(!m_font)
			return;

		if(offset == 0)
		{
			m_editOffset = 0.f;
			invalidate();
			return;
		}
		const std::wstring outtext = shownText();
		float cursor = m_font->getFormattedTextExtent(outtext.substr(0, shownPos(offset)), Rect(), m_format);
		float width = m_area.getWidth() - 6.f;
		// the caret right of the box: scroll the text left until it shows
		if(cursor + m_editOffset > width)
			m_editOffset = width - cursor;
		// the caret left of the box: scroll right until it shows
		if(cursor + m_editOffset < 0.f)
			m_editOffset = -cursor;
		// no empty space after scrolled text: a box that grew, or text that
		// got shorter, scrolls back as far as the text allows
		if(m_editOffset < 0.f)
		{
			float total = m_font->getFormattedTextExtent(outtext, Rect(), m_format);
			if(total + m_editOffset < width)
				m_editOffset = (std::min)(0.f, width - total);
		}
		invalidate();
	}

	void Editbox::setMaxLength(size_t l)
	{
		clearSelection();
		m_maxLength = l;
		cutText(m_editText, m_maxLength);
		// through setCaretPos, so a shorter text scrolls back into view
		setCaretPos((std::min)(m_caretPos, m_editText.length()));
		invalidate();
	}

	void Editbox::render(const Rect& finalRect, const Rect& finalClip)
	{
		Font::SpacingScope spacing(m_font.get(), m_spacing);
		float left = 0;
		float right = 0;
		Rect componentRect;
		Size imgSize;

		Renderer& r = m_system.getRenderer();

		// left image
		if (m_leftImg)
		{
			// calculate final destination area
			imgSize = m_leftImg->size();
			componentRect = finalRect;
			componentRect.m_right = componentRect.m_left + imgSize.width;
			left  = imgSize.width;

			// draw this element.
			r.draw(*m_leftImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
		// right image
		if (m_rightImg)
		{
			imgSize = m_rightImg->size();
			componentRect = finalRect;
			componentRect.m_left = finalRect.m_right - imgSize.width;
			right = imgSize.width;

			// draw this element.
			r.draw(*m_rightImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
		// center image
		if (m_backImg)
		{
			componentRect = finalRect;
			componentRect.m_left += left;
			componentRect.m_right -= right;
	        
			// draw this element.
			r.drawBlend(shownFrom() ? m_focusImg : m_backImg, shownTo() ? m_focusImg : m_backImg, shownWeight(), componentRect, 1.f, finalClip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
		}

		if(!m_font) return;

		//TODO: draw separately selected and unselected text
		Rect dest(finalRect);
		dest.m_top += 1.f;
		dest.m_bottom -= 1.f;

		const std::wstring outtext = shownText();
		
		Rect clip(finalClip);
		
		dest.setWidth(m_font->getFormattedTextExtent(outtext, Rect(), m_format));
		dest.offset(point(m_editOffset, 0.f));
		dest.offset(point(4.f, 0.f));

		clip.setWidth(finalClip.getWidth() - 6.f);
		clip.offset(point(4.f, 0.f));
		clip.m_top += 1.f;
		clip.m_bottom -= 1.f;

		// selection
		if(m_selectionEnd != m_selectionStart)
		{
			float starts = 0.f;
			float stops = 0.f;
			if(m_selectionStart > 0)
			{
				std::wstring tmp = outtext.substr(0, shownPos(m_selectionStart));
				starts = m_font->getFormattedTextExtent(tmp, Rect(), m_format);
			}
			std::wstring tmp1 = outtext.substr(0, shownPos(m_selectionEnd));
			stops = m_font->getFormattedTextExtent(tmp1, Rect(), m_format);
			
			if(m_selectImg)
			{
				imgSize = m_selectImg->size();
				
				Rect selrect(dest);
				selrect.m_left += starts;
				selrect.m_right = dest.m_left + stops;
				
				//HACK: little tuning
				selrect.setHeight(clip.getHeight()-1);
				selrect.offset(point(0.f, 1));
				
				r.draw(*m_selectImg, selrect, 1.f, finalClip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
			}
		}

		{
			Rect rc(dest);
			float height = m_font->getLineSpacing();
			float offset = (rc.getHeight() - height) / 2;
			rc.offset(point(0.f, offset));

			m_font->drawText(outtext, rc, 1.0f, clip, m_format, m_foreColor, 1.f, 1.f, textEffects());
		}	

		if(m_caretImg && m_focus && !m_readOnly && m_caretShown)
		{
			float x = 0.f;
			if(m_caretPos)
			{
				std::wstring tmp = outtext.substr(0, shownPos(m_caretPos));
				x = m_font->getFormattedTextExtent(tmp, Rect(), m_format);
			}
			imgSize = m_caretImg->size();
			Rect caretrect(dest);
			caretrect.m_left += x;
			caretrect.setSize(imgSize);
			//caretrect.offset(point(0.f, 2.f));

			float height = m_font->getLineSpacing();
			float offset = (clip.getHeight() - caretrect.getHeight()) / 2;
			caretrect.offset(point(0.f, offset));

			r.draw(*m_caretImg, caretrect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
	}

	void Editbox::init(xml::node& node)
	{
		Label::init(node);
		
		m_format = LeftAligned; // override static text settings (required)

		xml::node setting = node("ReadOnly");
		if(!setting.empty())
		{
			m_readOnly = StringToBool(setting.first_child().value());
		}
		setting = node("Password");
		if(!setting.empty())
		{
			m_password = StringToBool(setting.first_child().value());
		}
		setting = node("Numeric");
		if(!setting.empty())
		{
			m_numeric = StringToBool(setting.first_child().value());
		}
		setting = node("CaretBlink");
		if(!setting.empty())
		{
			setCaretBlink((float)atof(setting.first_child().value()));
		}
		setting = node("MaxLength");
		if(!setting.empty())
		{
			m_maxLength = (size_t)atoi(setting.first_child().value());
		}	
		setting = node("Text"); // override static text settings (required)
		if(!setting.empty())
		{
			setText(setting.first_child().value());
		}

		xml::node frame = node("FrameImagery");
		if(!frame.empty())
		{
			initTransition(frame);
			std::string setname = frame["imageset"].value();
			m_imgset = m_system.getWindowManager().loadImageset(setname);
			if(m_imgset)
			{
				const Imageset& set = *m_imgset;
				m_backImg = set[frame("Background")["Image"].value()];
				m_leftImg = set[frame("Left")["Image"].value()];
				m_rightImg = set[frame("Right")["Image"].value()];
				m_caretImg = set[frame("Caret")["Image"].value()];
				m_selectImg = set[frame("Selection")["Image"].value()];
				m_focusImg = set[frame("Focused")["Image"].value()];
			}
		}
	}

	KeyBinder::KeyBinder(System& sys, const std::string& name) :
		Label(sys, name),
		m_backImg(0),
		m_leftImg(0),
		m_rightImg(0),
		m_focusImg(0),
		m_active(false)
	{
	}

	KeyBinder::~KeyBinder(void)
	{
	}

	bool KeyBinder::onMouseMove(void)
	{
		return true;
	}

	bool KeyBinder::onMouseWheel(int delta)
	{
		if(m_active)
		{
			BinderEventArgs a;
			a.name = "On_KeyBind";
			a.isWheel = true;
			a.mwheel = delta;
			a.systemkey = m_system.GetSystemKeys();
			callHandler(&a);
			m_system.LeaveExclusiveInputMode();
			m_active = false;
		}
		return true;
	}

	bool KeyBinder::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
	{
		if(m_active)
		{
			if(state == EventArgs::Up)
			{
				BinderEventArgs a;
				a.name = "On_KeyBind";
				a.isMouse = true;
				a.mbutton = btn;
				a.systemkey = m_system.GetSystemKeys();
				callHandler(&a);
				m_system.LeaveExclusiveInputMode();
				m_active = false;
			}
		}
		else
		{
			if(btn == EventArgs::Left && state == EventArgs::Up)
			{
				// acquire input
				m_active = true;
				m_system.EnterExclusiveInputMode(this);
			}
		}
		return true;
	}

	bool KeyBinder::onMouseDouble(EventArgs::MouseButtons btn)
	{
		BinderEventArgs a;
		a.name = "On_KeyBind";
		a.isMouse = true;
		a.doubleClick = true;
		a.mbutton = btn;
		a.systemkey = m_system.GetSystemKeys();
		callHandler(&a);
		m_system.LeaveExclusiveInputMode();
		m_active = false;
		return true;
	}

	bool KeyBinder::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if(m_active)
		{
			if( key == EventArgs::K_LMENU ||
				key == EventArgs::K_LSHIFT ||
				key == EventArgs::K_LCONTROL)
				return true;

			if(state == EventArgs::Up)
			{
				BinderEventArgs a;
				a.name = "On_KeyBind";
				a.isKbd = true;
				a.kbutton = key;
				a.systemkey = m_system.GetSystemKeys();
				callHandler(&a);
				m_system.LeaveExclusiveInputMode();
				m_active = false;
			}
		}
		return true;
	}

	bool KeyBinder::onChar(const wchar_t* /*text*/)
	{
		return true;
	}

	void KeyBinder::render(const Rect& finalRect, const Rect& finalClip)
	{
		Font::SpacingScope spacing(m_font.get(), m_spacing);
		float left = 0;
		float right = 0;
		Rect componentRect;
		Size imgSize;

		Renderer& r = m_system.getRenderer();

		// left image
		if (m_leftImg)
		{
			// calculate final destination area
			imgSize = m_leftImg->size();
			componentRect = finalRect;
			componentRect.m_right = componentRect.m_left + imgSize.width;
			left  = imgSize.width;

			// draw this element.
			r.draw(*m_leftImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
		// right image
		if (m_rightImg)
		{
			imgSize = m_rightImg->size();
			componentRect = finalRect;
			componentRect.m_left = finalRect.m_right - imgSize.width;
			right = imgSize.width;

			// draw this element.
			r.draw(*m_rightImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
		// center image
		if (m_backImg)
		{
			componentRect = finalRect;
			componentRect.m_left += left;
			componentRect.m_right -= right;
	        
			// draw this element.
			r.drawBlend(shownFrom() ? m_focusImg : m_backImg, shownTo() ? m_focusImg : m_backImg, shownWeight(), componentRect, 1.f, finalClip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
		}

		if(m_font)
		{
			Rect dest(finalRect);
			dest.m_top += 1.f;
			dest.m_bottom -= 1.f;
			
			Rect clip(finalClip);
			
			dest.setWidth(m_font->getFormattedTextExtent(m_text, Rect(), m_format));
			dest.offset(point(4.f, 0.f));

			clip.setWidth(finalClip.getWidth() - 6.f);
			clip.offset(point(4.f, 0.f));
			clip.m_top += 1.f;
			clip.m_bottom -= 1.f;
			
			// centre the line vertically, as the edit box does
			dest.offset(point(0.f, (dest.getHeight() - m_font->getLineSpacing()) / 2));
			m_font->drawText(m_text, dest, 1.0f, clip, m_format, m_foreColor, 1.f, 1.f, textEffects());
		}
	}

	void KeyBinder::init(xml::node& node)
	{
		Label::init(node);
		
		m_format = LeftAligned; // override static text settings (required)
		m_tabstop = false;

		xml::node setting = node("Text"); // override static text settings (required)
		if(!setting.empty())
		{
			setText(setting.first_child().value());
		}

		xml::node frame = node("FrameImagery");
		if(!frame.empty())
		{
			initTransition(frame);
			std::string setname = frame["imageset"].value();
			m_imgset = m_system.getWindowManager().loadImageset(setname);
			if(m_imgset)
			{
				const Imageset& set = *m_imgset;
				m_backImg = set[frame("Background")["Image"].value()];
				m_leftImg = set[frame("Left")["Image"].value()];
				m_rightImg = set[frame("Right")["Image"].value()];
				m_focusImg = set[frame("Focused")["Image"].value()];
			}
		}
	}
}
