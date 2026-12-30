#include "stdafx.h"

#include "editbox.h"

#include "system.h"
#include "windowmanager.h"
#include "renderer.h"
#include "font.h"
#include "utils.h"
#include "eventtypes.h"
#include "slider.h"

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

		/// Where the characters (grapheme clusters) of the text start.
		std::vector<bool> clusterBounds(const std::wstring& text)
		{
			return graphemeBounds(text);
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

		/// Draws a frame image made for a box of one line in a taller box:
		/// its top and bottom halves keep their height and the row between
		/// them fills the rest, so that the frame's lines stay as thin as
		/// they were drawn.
		void drawTall(Renderer& r, const Image& img, const Rect& dest, const Rect& clip, const Color& color, ImageOps horz)
		{
			const float height = img.size().height;
			const float half = floorf(height / 2.f);
			const float between = dest.getHeight() - height;
			if (between <= 0.5f || half < 1.f)
			{
				r.draw(img, dest, 1.f, clip, color, horz, ImageOps::Stretch);
				return;
			}
			Rect part(dest);
			part.m_bottom = dest.m_top + height;
			r.draw(img, part, 1.f, clip.getIntersection(Rect(dest.m_left, dest.m_top, dest.m_right, dest.m_top + half)),
				color, horz, ImageOps::Stretch);
			part.m_bottom = dest.m_bottom;
			part.m_top = dest.m_bottom - height;
			r.draw(img, part, 1.f, clip.getIntersection(Rect(dest.m_left, dest.m_top + half + between, dest.m_right, dest.m_bottom)),
				color, horz, ImageOps::Stretch);
			// the image drawn so tall that the one unit under its middle covers the room between
			const float scale = between + 1.f;
			part.m_top = dest.m_top + half - half * scale;
			part.m_bottom = part.m_top + height * scale;
			r.draw(img, part, 1.f, clip.getIntersection(Rect(dest.m_left, dest.m_top + half, dest.m_right, dest.m_top + half + between)),
				color, horz, ImageOps::Stretch);
		}

		/// How many changes undo() can take back.
		const size_t MaxUndo = 100;

		/// Line breaks as the one line feed a multi-line box keeps.
		std::wstring feedLines(const std::wstring& text)
		{
			std::wstring out;
			out.reserve(text.length());
			for (size_t i = 0; i < text.length(); ++i)
			{
				const wchar_t c = text[i];
				if (c == L'\r')
				{
					if (i + 1 >= text.length() || text[i + 1] != L'\n')
						out += L'\n';
				}
				else if (c == 0x2028 || c == 0x2029)
					out += L'\n';
				else
					out += c;
			}
			return out;
		}
	}

	Editbox::Editbox(System& sys, const std::string& name) :
		Label(sys, name),
		m_backImg(nullptr),
		m_leftImg(nullptr),
		m_rightImg(nullptr),
		m_caretImg(nullptr),
		m_selectImg(nullptr),
		m_focusImg(nullptr),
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
		if (multi())
			m_editText = feedLines(m_editText);
		cutText(m_editText, m_maxLength);
		m_text = UTF16ToUTF8(m_editText);
		// text set from outside is no change the user could take back
		m_undo.clear();
		m_redo.clear();
		m_lastEdit = EditNone;
		m_composition.clear();
		// new text starts unscrolled: an offset kept from the old text (or
		// from a narrower box) could leave the new one wholly out of view
		m_editOffset = 0.f;
		m_scrollY = 0.f;
		// a line box shows its start, as a document does; one line its end
		setCaretPos(multi() ? 0 : m_editText.length());
	}

	std::string Editbox::getText() const
	{
		return UTF16ToUTF8(m_editText);
	}

	void Editbox::setNumeric(bool status)
	{
		if (status == m_numeric) return;
		m_numeric = status;
		if (m_numeric && !ValidateNumeric(m_editText))
			setText("");
		else if (m_numeric)
		{
			const auto invalid = [this](const EditState& state) { return !ValidateNumeric(state.text); };
			m_undo.erase(std::remove_if(m_undo.begin(), m_undo.end(), invalid), m_undo.end());
			m_redo.erase(std::remove_if(m_redo.begin(), m_redo.end(), invalid), m_redo.end());
			m_lastEdit = EditNone;
		}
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

	bool Editbox::onMouseButton(EventArgs::MouseButtons /*btn*/, EventArgs::ButtonState state)
	{
		if(state == EventArgs::Down)
		{
			m_composition.clear();
			m_lastEdit = EditNone;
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

				m_system.queryCaptureInput(nullptr);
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
			m_system.queryCaptureInput(nullptr);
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
		// what is typed after the caret moved is a change of its own
		m_lastEdit = EditNone;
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
		// true for a key the box acted on: it goes to no window above
		bool used = false;
		if(state == EventArgs::Down)
		{
			// the input method has the keys while it composes
			if (!m_composition.empty())
				return true;

			const bool shift = m_system.isSysKeyPressed(SHIFT);
			const bool command = m_system.isCommandKeyPressed();
			const bool word = m_system.isWordKeyPressed();
			// where the command key is not the word key (Apple keyboards),
			// the command key and an arrow are Home and End
			const bool toEdge = command && m_system.getCommandKey() != m_system.getWordKey();
			const bool selected = m_selectionStart != m_selectionEnd;
			const bool classic = m_system.getCommandKey() == CONTROL;
			const bool inLines = multi();

			switch(key)
			{
			case EventArgs::K_LEFT:
			case EventArgs::K_RIGHT:
			{
				// towards the end of the text: Right, or Left where the line
				// reads right to left
				const bool forward = (key == EventArgs::K_RIGHT) != readsRightToLeft();
				if (toEdge)
					moveCaret(inLines ? lineEdge(forward) : (forward ? m_editText.length() : 0), shift);
				else if (word)
					moveCaret(wordTarget(forward), shift);
				// a plain arrow leaves the caret at the selection's edge
				else if (selected && !shift)
					moveCaret(forward ? m_selectionEnd : m_selectionStart, false);
				else
					moveCaret(forward ? nextPos(m_editText, m_caretPos) : prevPos(m_editText, m_caretPos), shift);
				used = true;
				break;
			}
			case EventArgs::K_UP:
			case EventArgs::K_DOWN:
				if (inLines)
				{
					if (toEdge)
						moveCaret(key == EventArgs::K_UP ? 0 : m_editText.length(), shift);
					else
						moveCaretByLines(key == EventArgs::K_UP ? -1 : 1, shift);
					used = true;
				}
				break;
			case EventArgs::K_PRIOR:
			case EventArgs::K_NEXT:
				if (inLines)
				{
					const float h = lineHeight();
					const long page = h > 0.f ? (std::max)(1L, (long)(viewHeight() / h) - 1) : 1;
					moveCaretByLines(key == EventArgs::K_PRIOR ? -page : page, shift);
					// the box turns the page with the caret
					scrollTo(m_scrollY + (key == EventArgs::K_PRIOR ? -page : page) * h);
					used = true;
				}
				break;
			case EventArgs::K_HOME:
				moveCaret(inLines && !command ? lineEdge(false) : 0, shift);
				used = true;
				break;
			case EventArgs::K_END:
				moveCaret(inLines && !command ? lineEdge(true) : m_editText.length(), shift);
				used = true;
				break;
			case EventArgs::K_A:
				if (command)
				{
					selectAll();
					used = true;
				}
				break;
			case EventArgs::K_C:
				if (command)
				{
					copy();
					used = true;
				}
				break;
			case EventArgs::K_X:
				if (command)
				{
					cut();
					used = true;
				}
				break;
			case EventArgs::K_V:
				if (command)
				{
					paste();
					used = true;
				}
				break;
			case EventArgs::K_Z:
				if (command)
				{
					if (shift)
						redo();
					else
						undo();
					used = true;
				}
				break;
			case EventArgs::K_Y:
				// redo where the command key is Control
				if (command && classic)
				{
					redo();
					used = true;
				}
				break;
			case EventArgs::K_INSERT:
				// the older shortcuts of keyboards whose command key is Control
				if (classic && (command || shift))
				{
					if (command)
						copy();
					else
						paste();
					used = true;
				}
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
				used = true;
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
				used = true;
				break;
			case EventArgs::K_RETURN:
				// in lines Return breaks the line, and with the command key
				// it says the text is done
				if (inLines && !command)
				{
					if (!m_readOnly)
					{
						insertTyped(L"\n");
						invalidate();
						Label::onChar(L"\n");
					}
					used = true;
				}
				// a read-only box has nothing the user could accept
				else if (!m_readOnly)
					send(events::TextAcceptedEvent());
				break;
			default:
				break;
			};
		}
		return Label::onKeyboardButton(key, state) || used;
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
		// text still being composed is the input method's: it is not kept
		if (!m_composition.empty())
		{
			m_composition.clear();
			invalidate();
		}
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

		// typed text ends the composing: it is what was composed
		m_composition.clear();

		const std::wstring units = toUnits(text);
		if(m_numeric)
		{
			if(!ValidateNumeric(units))
				return true;
		}

		insertTyped(units);
		invalidate();
		Label::onChar(text);
		return true;
	}

	void Editbox::insertTyped(const std::wstring& units)
	{
		// a character that does not fit leaves the text and the selection as
		// they are: it can be longer than the selection it replaces
		// a lone lead surrogate (a host that sends a pair one unit at a time)
		// needs room for its trail too, or half a character would be left
		const size_t len = m_selectionEnd - m_selectionStart;
		const size_t need = units.length() + (units.length() == 1 && isLead(units[0]) ? 1 : 0);
		if (units.empty() || m_editText.length() - len + need > m_maxLength)
			return;
		replaceSelection(units, EditType);
		// undo takes typing back a word at a time: what follows a space
		// or a line break is a change of its own
		if (units.find_first_not_of(L" \t\n") == std::wstring::npos)
			m_lastEdit = EditNone;
	}

	void Editbox::replaceSelection(const std::wstring& units, EditKind kind)
	{
		rememberForUndo(kind);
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
		m_lastEditCaret = m_caretPos;
	}

	void Editbox::rememberForUndo(EditKind kind)
	{
		// typing goes on from typing, erasing from erasing, as long as
		// the caret stayed where the last change left it
		const bool joins = kind != EditOther && kind == m_lastEdit && !m_undo.empty()
			&& m_caretPos == m_lastEditCaret && m_selectionStart == m_selectionEnd;
		if (!joins)
		{
			EditState state;
			state.text = m_editText;
			state.caret = m_caretPos;
			state.selectionStart = m_selectionStart;
			state.selectionEnd = m_selectionEnd;
			m_undo.push_back(std::move(state));
			if (m_undo.size() > MaxUndo)
				m_undo.erase(m_undo.begin());
		}
		m_redo.clear();
		m_lastEdit = kind;
	}

	void Editbox::restore(const EditState& state)
	{
		m_composition.clear();
		m_editText = state.text;
		// MaxLength may have shrunk since
		cutText(m_editText, m_maxLength);
		clearSelection();
		setCaretPos(state.caret);
		if (state.selectionStart != state.selectionEnd)
			setSelection(state.selectionStart, state.selectionEnd);
		m_lastEdit = EditNone;
		invalidate();
		Label::onChar(L"");
	}

	void Editbox::undo()
	{
		if (!canUndo())
			return;
		EditState now;
		now.text = m_editText;
		now.caret = m_caretPos;
		now.selectionStart = m_selectionStart;
		now.selectionEnd = m_selectionEnd;
		m_redo.push_back(std::move(now));
		const EditState back = std::move(m_undo.back());
		m_undo.pop_back();
		restore(back);
	}

	void Editbox::redo()
	{
		if (!canRedo())
			return;
		EditState now;
		now.text = m_editText;
		now.caret = m_caretPos;
		now.selectionStart = m_selectionStart;
		now.selectionEnd = m_selectionEnd;
		m_undo.push_back(std::move(now));
		const EditState again = std::move(m_redo.back());
		m_redo.pop_back();
		restore(again);
	}

	bool Editbox::onComposition(const std::wstring& text, size_t caret)
	{
		if (m_readOnly || m_password || m_numeric)
			return false;

		std::wstring units;
		for (wchar_t c : text)
			if ((unsigned)c >= 0x20 && c != 0x7F)
				units += c;
		caret = (std::min)(caret, units.length());

		// Only committed characters replace the selection and enter the undo history.
		m_composition = units;
		m_compCaret = snapPos(m_composition, caret);
		// scrolls to the caret inside the composed text
		setCaretPos(m_caretPos);
		invalidate();
		return true;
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
		// characters are dropped. A box with lines keeps the line breaks.
		const bool inLines = multi();
		std::wstring units;
		for (wchar_t c : feedLines(UTF8ToUTF16(m_system.getClipboardText())))
		{
			if (c == L'\n' && inLines)
				units += c;
			else if (c == L'\n' || c == L'\t')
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

		m_composition.clear();
		replaceSelection(units);
		invalidate();
		Label::onChar(L"");
	}

	bool Editbox::onSized(bool /*update*/)
	{
		Label::onSized();
		if (m_scroll)
		{
			// the bar runs down the right edge, whatever the box is resized to
			const float width = m_scroll->getSize().width;
			const Rect bar(m_area.getWidth() - width, 0.f, m_area.getWidth(), m_area.getHeight());
			if (bar != m_scroll->getArea())
				m_scroll->setArea(bar);
		}
		m_linesValid = false;
		setCaretPos(m_caretPos);
		invalidate();
		return true;
	}

	bool Editbox::onLoad()
	{
		window_ptr scroll = child("scrollbar");
		m_scroll = scroll ? dynamic_cast<ScrollBar*>(scroll.get()) : nullptr;
		if (m_scroll)
		{
			subscribe<events::TrackEvent, Editbox> (&Editbox::onTrack, m_scroll);
			m_scroll->setAlwaysOnTop(true);
			onSized();
		}
		return Label::onLoad();
	}

	void Editbox::setMultiLine(bool multiLine)
	{
		if (m_multiLine == multiLine)
			return;
		m_multiLine = multiLine;
		m_linesValid = false;
		m_editOffset = 0.f;
		m_scrollY = 0.f;
		// one line holds no line feed
		if (!multi() && m_editText.find(L'\n') != std::wstring::npos)
		{
			std::replace(m_editText.begin(), m_editText.end(), L'\n', L' ');
			m_undo.clear();
			m_redo.clear();
		}
		setCaretPos(m_caretPos);
		invalidate();
	}

	float Editbox::lineHeight() const
	{
		if (!m_font)
			return 0.f;
		Font::SpacingScope spacing(m_font.get(), m_spacing);
		return m_font->getLineSpacing();
	}

	float Editbox::viewHeight() const
	{
		return (std::max)(0.f, m_area.getHeight() - 2.f * LinesMargin);
	}

	float Editbox::wrapWidth() const
	{
		const float bar = m_scroll && m_scroll->getVisible() ? m_scroll->getSize().width : 0.f;
		return (std::max)(8.f, m_area.getWidth() - 10.f - bar);
	}

	const std::vector<Editbox::Line>& Editbox::lines()
	{
		const float width = wrapWidth();
		const float spacing = lineHeight();
		std::wstring shown = shownText();
		if (!m_linesValid || m_linesFont != m_font.get() || m_linesWidth != width
			|| m_linesSpacing != spacing || m_linesText != shown)
		{
			m_lines.clear();
			if (m_font)
			{
				std::vector<std::pair<size_t, size_t> > found;
				m_font->breakLines(shown, width, found);
				for (const std::pair<size_t, size_t>& l : found)
				{
					Line line;
					line.begin = l.first;
					line.end = l.second;
					m_lines.push_back(line);
				}
			}
			if (m_lines.empty())
			{
				Line all;
				all.end = shown.length();
				m_lines.push_back(all);
			}
			m_linesText.swap(shown);
			m_linesFont = m_font.get();
			m_linesWidth = width;
			m_linesSpacing = spacing;
			m_linesValid = true;
		}
		return m_lines;
	}

	size_t Editbox::lineAt(size_t shown)
	{
		const std::vector<Line>& all = lines();
		size_t line = all.size() - 1;
		while (line > 0 && all[line].begin > shown)
			--line;
		return line;
	}

	float Editbox::lineX(const Line& line, size_t shown)
	{
		const size_t to = (std::min)((std::max)(shown, line.begin), line.end);
		if (!m_font)
			return 0.f;
		return m_font->getCaretX(m_linesText.substr(line.begin, line.end - line.begin), to - line.begin);
	}

	bool Editbox::readsRightToLeft()
	{
		// a password box's masks read left to right
		if (!m_font || m_password)
			return false;
		if (!multi())
			return m_font->isRightToLeft(m_editText);
		// the line the caret is on, as it is drawn: wrapped lines are laid
		// out each on its own
		const Line& line = lines()[lineAt(m_caretPos)];
		return m_font->isRightToLeft(m_linesText.substr(line.begin, line.end - line.begin));
	}

	void Editbox::selectedStretches(const std::wstring& line, size_t begin, size_t from, size_t to,
		std::vector<std::pair<float, float> >& out)
	{
		out.clear();
		if (to > from && to > begin)
			m_font->getTextSpans(line, from > begin ? from - begin : 0, to - begin, out);
	}

	size_t Editbox::lineEdge(bool end)
	{
		const std::vector<Line>& all = lines();
		const Line& line = all[lineAt(m_caretPos)];
		return end ? line.end : line.begin;
	}

	size_t Editbox::getLineCount()
	{
		return multi() ? lines().size() : 1;
	}

	size_t Editbox::getFirstLine()
	{
		const float h = lineHeight();
		return multi() && h > 0.f ? (size_t)(m_scrollY / h + 0.5f) : 0;
	}

	void Editbox::moveCaretByLines(long by, bool extend)
	{
		if (!m_font)
			return;
		const std::vector<Line>& all = lines();
		const long current = (long)lineAt(m_caretPos);
		const float goal = m_goalX >= 0.f ? m_goalX : lineX(all[current], m_caretPos);
		const long target = current + by;
		size_t to;
		// past the first or the last line: to the text's start or end
		if (target < 0)
			to = 0;
		else if (target >= (long)all.size())
			to = m_editText.length();
		else
		{
			const Line line = all[target];
			to = line.begin + m_font->getCharAtPixel(m_linesText.substr(line.begin, line.end - line.begin), goal);
		}
		moveCaret(to, extend);
		// the column the caret left stays the one it goes back to
		m_goalX = goal;
	}

	void Editbox::scrollTo(float offset)
	{
		const float total = lines().size() * lineHeight();
		const float range = (std::max)(0.f, total - viewHeight());
		offset = (std::min)((std::max)(offset, 0.f), range);
		if (offset != m_scrollY)
		{
			m_scrollY = offset;
			invalidate();
		}
		updateScrollBar();
	}

	void Editbox::updateScrollBar()
	{
		if (!m_scroll || m_barSync)
			return;
		const float total = lines().size() * lineHeight();
		const float range = total - viewHeight();
		m_barSync = true;
		// the bar is as high as the box: its document is the text and the
		// box's own margins
		m_scroll->setDocumentSize(total + m_area.getHeight() - viewHeight());
		m_scroll->setScrollPosition(range > 0.f ? m_scrollY / range : 0.f);
		m_barSync = false;
	}

	void Editbox::onTrack(const events::TrackEvent&)
	{
		if (!m_scroll || m_barSync || !multi())
			return;
		const float total = lines().size() * lineHeight();
		const float range = (std::max)(0.f, total - viewHeight());
		const float offset = m_scroll->getScrollPosition() * range;
		if (offset != m_scrollY)
		{
			m_scrollY = offset;
			invalidate();
		}
	}

	bool Editbox::onMouseWheel(int delta)
	{
		if (multi() && delta != 0)
		{
			const float total = lines().size() * lineHeight();
			if (total > viewHeight())
			{
				scrollTo(m_scrollY + (delta < 0 ? 3.f : -3.f) * lineHeight());
				return true;
			}
		}
		return Label::onMouseWheel(delta);
	}

	void Editbox::caretPlace(point& at, float& height)
	{
		at = point(4.f, 0.f);
		height = lineHeight();
		if (!m_font)
			return;
		if (multi())
		{
			const size_t caret = shownCaret();
			const size_t line = lineAt(caret);
			at.x += lineX(lines()[line], caret);
			at.y = LinesMargin - m_scrollY + line * height;
			return;
		}
		at.x += m_editOffset + m_font->getCaretX(shownText(), shownCaret());
		at.y = (m_area.getHeight() - height) / 2.f;
	}

	bool Editbox::getTextInputRect(Rect& out)
	{
		if (!m_font || m_readOnly)
			return false;
		point at;
		float height = 0.f;
		caretPlace(at, height);
		// inside the box, when the caret is scrolled out of it
		at.x = (std::min)((std::max)(at.x, 0.f), m_area.getWidth());
		at.y = (std::min)((std::max)(at.y, 0.f), (std::max)(0.f, m_area.getHeight() - height));
		const point screen = transformToRootCoord(m_area.getPosition() + at);
		out = Rect(screen.x, screen.y, screen.x + 1.f, screen.y + height);
		return true;
	}

	bool Editbox::getTextInputState(TextInputState& out)
	{
		if (m_readOnly)
			return false;
		// composed text stays in the host's field
		out.text = m_password ? std::string(m_editText.length(), '*') : UTF16ToUTF8(m_editText);
		const bool selected = m_selectionStart != m_selectionEnd;
		out.selectionStart = selected ? m_selectionStart : m_caretPos;
		out.selectionEnd = selected ? m_selectionEnd : m_caretPos;
		out.caret = m_caretPos;
		return getTextInputKind(out);
	}

	bool Editbox::getTextInputKind(TextInputState& out)
	{
		if (m_readOnly)
			return false;
		out.multiLine = multi();
		out.numeric = m_numeric;
		out.password = m_password;
		return true;
	}

	bool Editbox::replaceTextInput(size_t start, size_t end, const std::wstring& text)
	{
		if (m_readOnly)
			return false;
		start = (std::min)(start, m_editText.length());
		end = (std::min)((std::max)(start, end), m_editText.length());
		// keep an empty range empty; widen others to whole characters
		end = start == end ? snapPos(m_editText, start) : ceilPos(m_editText, end);
		start = snapPos(m_editText, start);

		// filter as typing or paste would
		const bool inLines = multi();
		std::wstring units;
		for (wchar_t c : feedLines(text))
		{
			if (c == L'\n' && inLines)
				units += c;
			else if (c == L'\n' || c == L'\t')
				units += L' ';
			else if ((unsigned)c >= 0x20 && c != 0x7F)
				units += c;
		}
		if (m_numeric && !ValidateNumeric(units))
			return false;
		const size_t kept = m_editText.length() - (end - start);
		if (kept + units.length() > m_maxLength)
			return false;
		if (start == end && units.empty())
			return true;

		m_composition.clear();
		// one typed character or a deletion joins the undo step before it;
		// a replaced range or a longer insert (a suggested word) stands alone
		const bool oneChar = units.length() == 1 || (units.length() == 2 && isLead(units[0]));
		const EditKind kind = units.empty() ? EditErase : (start == end && oneChar) ? EditType : EditOther;
		if (start != end)
		{
			m_selectionStart = start;
			m_selectionEnd = end;
			m_caretPos = end;
		}
		else
		{
			clearSelection();
			m_caretPos = start;
		}
		if (kind == EditErase)
		{
			rememberForUndo(kind);
			m_editText.erase(start, end - start);
			clearSelection();
			setCaretPos(start);
			m_lastEditCaret = m_caretPos;
		}
		else
		{
			replaceSelection(units, kind);
			if (kind == EditType && units.find_first_not_of(L" \t\n") == std::wstring::npos)
				m_lastEdit = EditNone;
		}
		invalidate();
		Label::onChar(L"");
		return true;
	}

	bool Editbox::setTextInputSelection(size_t anchor, size_t caret)
	{
		if (m_readOnly)
			return false;
		anchor = (std::min)(anchor, m_editText.length());
		caret = (std::min)(caret, m_editText.length());
		m_composition.clear();
		clearSelection();
		if (anchor != caret)
			setSelection(anchor, caret);
		// caret at the field's end of the snapped selection
		const size_t at = caret < anchor ? m_selectionStart : (anchor == caret ? caret : m_selectionEnd);
		setCaretPos(at);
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
			size_t shown = 0;
			if (multi())
			{
				const std::vector<Line>& all = lines();
				const float h = lineHeight();
				long row = h > 0.f ? (long)floorf((local.y - LinesMargin + m_scrollY) / h) : 0;
				row = (std::min)((std::max)(row, 0L), (long)all.size() - 1);
				const Line& line = all[row];
				shown = line.begin + m_font->getCharAtPixel(m_linesText.substr(line.begin, line.end - line.begin), local.x - 4.f);
			}
			else
			{
				local.x -= m_editOffset;
				shown = m_font->getCharAtPixel(shownText(), local.x);
			}
			// back to an offset into the edited text: in a password box each
			// mask stands for one character, which may be several units
			if (!m_password)
			{
				const size_t composed = m_composition.length();
				const size_t start = compositionStart();
				if (composed && shown > start)
					shown = shown <= start + composed ? start : shown - composed + (m_selectionEnd - m_selectionStart);
				ret = shown;
			}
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
		{
			if (m_composition.empty())
				return m_editText;
			std::wstring shown = m_editText;
			shown.replace(compositionStart(), m_selectionEnd - m_selectionStart, m_composition);
			return shown;
		}
		return std::wstring(shownPos(m_editText.length()), m_maskChar);
	}

	size_t Editbox::shownCaret() const
	{
		if (!m_password && !m_composition.empty())
			return compositionStart() + m_compCaret;
		return shownPos(m_caretPos);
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
			rememberForUndo(EditErase);
			m_editText.erase(m_selectionStart, len);
			setCaretPos(m_selectionStart);
		}
		else
		{
			const size_t at = snapPos(m_editText, m_caretPos);
			if(at < m_editText.length())
			{
				rememberForUndo(EditErase);
				m_editText.erase(at, nextPos(m_editText, at) - at);
				// the lines after it move up: the box scrolls with them
				setCaretPos(at);
			}
		}
		m_lastEditCaret = m_caretPos;
		invalidate();
		Label::onChar(L"");
	}
	void Editbox::handleBackspace()
	{
		size_t len = m_selectionEnd - m_selectionStart;
		if(len > 0)
		{
			rememberForUndo(EditErase);
			m_editText.erase(m_selectionStart, len);
			setCaretPos(m_selectionStart);
		}
		else
		{
			const size_t end = (std::min)(snapPos(m_editText, m_caretPos), m_editText.length());
			if(end > 0)
			{
				rememberForUndo(EditErase);
				const size_t start = prevPos(m_editText, end);
				m_editText.erase(start, end - start);
				setCaretPos(start);
			}
		}
		m_lastEditCaret = m_caretPos;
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
		m_goalX = -1.f;
		if(m_area.getWidth() <= 0.f)
			return;

		// An edit box that was never given a font has nothing to measure.
		if(!m_font)
			return;

		if (multi())
		{
			// the caret's line above or below what shows: scroll to it
			m_editOffset = 0.f;
			const float h = lineHeight();
			const float top = lineAt(shownCaret()) * h;
			float scroll = m_scrollY;
			if (top + h > scroll + viewHeight())
				scroll = top + h - viewHeight();
			if (top < scroll)
				scroll = top;
			scrollTo(scroll);
			invalidate();
			return;
		}

		const std::wstring outtext = shownText();
		float cursor = m_font->getCaretX(outtext, shownCaret());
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
		if (m_editText.length() > m_maxLength)
		{
			m_undo.clear();
			m_redo.clear();
		}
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
		// a frame of three images side by side is drawn for one line: a box
		// of several keeps its top and bottom edges and grows in between
		const bool tall = multi() && (m_leftImg || m_rightImg);

		// left image
		if (m_leftImg)
		{
			// calculate final destination area
			imgSize = m_leftImg->size();
			componentRect = finalRect;
			componentRect.m_right = componentRect.m_left + imgSize.width;
			left  = imgSize.width;

			// draw this element.
			if (tall)
				drawTall(r, *m_leftImg, componentRect, finalClip, m_backColor, ImageOps::Stretch);
			else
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
			if (tall)
				drawTall(r, *m_rightImg, componentRect, finalClip, m_backColor, ImageOps::Stretch);
			else
				r.draw(*m_rightImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
		// center image
		if (m_backImg)
		{
			componentRect = finalRect;
			componentRect.m_left += left;
			componentRect.m_right -= right;

			// draw this element.
			if (tall)
				drawTall(r, *m_backImg, componentRect, finalClip, m_backColor, ImageOps::Tile);
			else
				r.drawBlend(shownFrom() ? m_focusImg : m_backImg, shownTo() ? m_focusImg : m_backImg, shownWeight(), componentRect, 1.f, finalClip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
		}

		if(!m_font) return;

		if (multi())
		{
			renderLines(finalRect, finalClip);
			return;
		}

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
		std::vector<std::pair<float, float> > stretches;
		if (m_selectImg && m_composition.empty() && m_selectionEnd != m_selectionStart)
		{
			selectedStretches(outtext, 0, shownPos(m_selectionStart), shownPos(m_selectionEnd), stretches);
			for (const std::pair<float, float>& stretch : stretches)
			{
				Rect selrect(dest);
				selrect.m_left += stretch.first;
				selrect.m_right = dest.m_left + stretch.second;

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

			m_font->drawText(outtext, rc, 1.0f, clip, m_format, getTextColor(), 1.f, 1.f, textEffects());

			// text being composed is underlined
			if (!m_composition.empty() && !m_password && m_caretImg)
			{
				const size_t from = compositionStart();
				const float y = rc.m_top + m_font->getBaseline() + 1.f;
				selectedStretches(outtext, 0, from, from + m_composition.length(), stretches);
				for (const std::pair<float, float>& stretch : stretches)
					r.draw(*m_caretImg, Rect(dest.m_left + stretch.first, y, dest.m_left + stretch.second, y + 1.f), 1.f, clip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
			}

			// an empty box says what belongs in it
			if (outtext.empty() && !m_placeholder.empty())
			{
				Color muted = getTextColor();
				muted.setAlpha(muted.getAlpha() * 0.5f);
				const std::wstring hint = UTF8ToUTF16(m_placeholder);
				Rect place(rc);
				place.setWidth(m_font->getFormattedTextExtent(hint, Rect(), m_format));
				place.setPosition(point(finalRect.m_left + 4.f, place.m_top));
				m_font->drawText(hint, place, 1.0f, clip, m_format,
					m_system.getSchemeColor("placeholderText", muted), 1.f, 1.f);
			}
		}

		if(m_caretImg && m_focus && !m_readOnly && m_caretShown)
		{
			const float x = m_font->getCaretX(outtext, shownCaret());
			imgSize = m_caretImg->size();
			Rect caretrect(dest);
			caretrect.m_left += x;
			caretrect.setSize(imgSize);
			//caretrect.offset(point(0.f, 2.f));

			float offset = (clip.getHeight() - caretrect.getHeight()) / 2;
			caretrect.offset(point(0.f, offset));

			r.draw(*m_caretImg, caretrect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
	}

	void Editbox::renderLines(const Rect& finalRect, const Rect& finalClip)
	{
		Renderer& r = m_system.getRenderer();
		const std::vector<Line>& all = lines();
		const std::wstring& text = m_linesText;
		const float h = m_font->getLineSpacing();
		const float view = viewHeight();
		const float left = finalRect.m_left + 4.f;
		const float top = finalRect.m_top + LinesMargin - m_scrollY;
		const float width = wrapWidth();
		const Rect clip = finalClip.getIntersection(
			Rect(left, finalRect.m_top + LinesMargin, left + width + 2.f, finalRect.m_top + LinesMargin + view));
		if (h <= 0.f || clip.getWidth() <= 0.f || clip.getHeight() <= 0.f)
			return;

		const size_t first = (size_t)(m_scrollY / h);
		const size_t last = (std::min)(all.size(), (size_t)((m_scrollY + view) / h) + 1);
		const size_t selected = m_composition.empty() ? m_selectionStart : 0;
		const size_t selectedEnd = m_composition.empty() ? m_selectionEnd : 0;
		const size_t composed = compositionStart();
		const size_t composedEnd = composed + m_composition.length();

		std::vector<std::pair<float, float> > stretches;
		for (size_t i = first; i < last; ++i)
		{
			const Line& line = all[i];
			const float y = top + i * h;
			// where the next line starts: the break between the two belongs to this one
			const size_t next = i + 1 < all.size() ? all[i + 1].begin : text.length() + 1;

			if (m_selectImg && selectedEnd > selected && selected < next && selectedEnd > line.begin)
			{
				const std::wstring part = text.substr(line.begin, line.end - line.begin);
				selectedStretches(part, line.begin, selected, selectedEnd, stretches);
				// a selected line break shows as a little room after the
				// line's end, which is its left where it reads right to left
				if (selectedEnd >= next && i + 1 < all.size())
				{
					const float end = lineX(line, line.end);
					if (!m_font->isRightToLeft(part))
						stretches.push_back(std::make_pair(end, end + h * 0.3f));
					else
						// in the margin left of the text, which 'clip' leaves out
						r.draw(*m_selectImg, Rect(left + end - h * 0.3f, y, left + end, y + h), 1.f,
							finalClip.getIntersection(Rect(finalRect.m_left, clip.m_top, clip.m_right, clip.m_bottom)),
							m_backColor, ImageOps::Tile, ImageOps::Stretch);
				}
				for (const std::pair<float, float>& stretch : stretches)
					r.draw(*m_selectImg, Rect(left + stretch.first, y, left + stretch.second, y + h), 1.f, clip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
			}

			if (line.end > line.begin)
			{
				const std::wstring part = text.substr(line.begin, line.end - line.begin);
				const Rect rc(left, y, left + width, y + h);
				m_font->drawText(part, rc, 1.0f, clip, LeftAligned, getTextColor(), 1.f, 1.f, textEffects());
			}

			// text being composed is underlined
			if (m_caretImg && composedEnd > composed && composed < line.end && composedEnd > line.begin)
			{
				const float under = y + m_font->getBaseline() + 1.f;
				selectedStretches(text.substr(line.begin, line.end - line.begin), line.begin, composed, composedEnd, stretches);
				for (const std::pair<float, float>& stretch : stretches)
					r.draw(*m_caretImg, Rect(left + stretch.first, under, left + stretch.second, under + 1.f), 1.f, clip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
			}
		}

		// an empty box says what belongs in it
		if (text.empty() && !m_placeholder.empty())
		{
			Color muted = getTextColor();
			muted.setAlpha(muted.getAlpha() * 0.5f);
			const Rect place(left, finalRect.m_top + LinesMargin, left + width, finalRect.m_top + LinesMargin + view);
			m_font->drawText(UTF8ToUTF16(m_placeholder), place, 1.0f, clip, WordWrapLeftAligned,
				m_system.getSchemeColor("placeholderText", muted), 1.f, 1.f);
		}

		if (m_caretImg && m_focus && !m_readOnly && m_caretShown)
		{
			const size_t caret = shownCaret();
			const size_t row = lineAt(caret);
			const Size size = m_caretImg->size();
			const float x = left + lineX(all[row], caret);
			const float y = top + row * h + (h - size.height) / 2.f;
			r.draw(*m_caretImg, Rect(x, y, x + size.width, y + size.height), 1.f, clip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
	}

	void Editbox::init(xml::node& node)
	{
		Label::init(node);

		m_format = LeftAligned; // override static text settings (required)

		// before the text: a box with lines keeps its line breaks
		xml::node lined = node("MultiLine");
		if(!lined.empty())
		{
			m_multiLine = StringToBool(lined.first_child().value());
		}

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
		setting = node("Placeholder");
		if(!setting.empty())
		{
			m_placeholder = setting.first_child().value();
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

	KeyBinder::KeyBinder(System& sys, const std::string& name)
		: Label(sys, name)
		, m_backImg(nullptr)
		, m_leftImg(nullptr)
		, m_rightImg(nullptr)
		, m_focusImg(nullptr)
	{
	}

	KeyBinder::~KeyBinder(void)
	{
	}

	int KeyBinder::visualState()
	{
		return (m_system.hasExclusiveInput(this) || m_focus) && m_focusImg ? 1 : 0;
	}

	bool KeyBinder::onMouseMove(void)
	{
		return true;
	}

	bool KeyBinder::onMouseWheel(int delta)
	{
		if (m_system.hasExclusiveInput(this))
		{
			BinderEventArgs a;
			a.name = "On_KeyBind";
			a.isWheel = true;
			a.mwheel = delta;
			a.systemkey = m_system.GetSystemKeys();
			callHandler(&a);
			m_system.LeaveExclusiveInputMode();
		}
		return true;
	}

	bool KeyBinder::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
	{
		if (m_system.hasExclusiveInput(this))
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
			}
		}
		else
		{
			if(btn == EventArgs::Left && state == EventArgs::Up)
			{
				// acquire input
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
		return true;
	}

	bool KeyBinder::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if (m_system.hasExclusiveInput(this))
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
			m_font->drawText(m_text, dest, 1.0f, clip, m_format, getTextColor(), 1.f, 1.f, textEffects());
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
