#pragma once
#include "label.h"

#include <vector>

namespace gui
{
	class Image;
	class Imageset;
	typedef std::shared_ptr<Imageset> ImagesetPtr;

	class ScrollBar;
	namespace events { struct TrackEvent; }

	class  Editbox : public Label
	{
	public:
		typedef Editbox self_t;
		Editbox(System& sys, const std::string& name = std::string());
		virtual ~Editbox();

		static const char* GetType() { return "Editbox"; }
		const char* getType() const override { return self_t::GetType(); }

		void render(const Rect& finalRect, const Rect& finalClip) override;

		void setText(const std::string& text) override;
		std::string getText() const override;
		/// Label's version would change m_text, which the box does not draw.
		void appendText(const std::string& text) override { setText(getText() + text); }

		void setMaxLength(size_t l);
		size_t getMaxLength() const { return m_maxLength; }

		void setPassword(bool passw)
		{
			m_password = passw;
			// the masks are not as wide as the text: scroll for them
			setCaretPos(m_caretPos);
			invalidate();
		}
		bool getPassword() const { return m_password; }

		bool onMouseMove() override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		/// Selects the word under the cursor (the whole text in a password box).
		bool onMouseDouble(EventArgs::MouseButtons btn) override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onChar(const wchar_t* text) override;
		bool onFocusLost(WindowBase* newFocus) override;
		bool onFocusGained() override;
		bool onCaptureLost() override;
		bool onTick(float delta) override;
		bool onSized(bool update = true) override;
		bool onLoad() override;
		/// Scrolls a multi-line box that has more lines than it shows.
		bool onMouseWheel(int delta) override;
		/// Shows the text an input method is composing at the caret,
		/// underlined; it is no part of the box's text until it is typed.
		/// A read-only, a password or a numeric box refuses it.
		bool onComposition(const std::wstring& text, size_t caret) override;
		bool getTextInputRect(Rect& out) override;
		bool wantsTextInput() const override { return !m_readOnly; }
		/// False for a read-only box.
		bool getTextInputState(TextInputState& out) override;
		bool getTextInputKind(TextInputState& out) override;
		/// Filters like typing: lines, numeric and MaxLength rules apply.
		bool replaceTextInput(size_t start, size_t end, const std::wstring& units) override;
		bool setTextInputSelection(size_t anchor, size_t caret) override;
		/// A drag over a box selects its text.
		bool dragsWithPointer() const override { return true; }

		/// Takes the last change back: typed characters go a word at a
		/// time, a paste or a cut as one. Nothing in a read-only box.
		void undo();
		/// Makes the change undo() took back again.
		void redo();
		bool canUndo() const { return !m_readOnly && !m_undo.empty(); }
		bool canRedo() const { return !m_readOnly && !m_redo.empty(); }

		/// A multi-line box wraps its text to its width, breaks the line
		/// on Return and scrolls up and down. A password or a numeric box
		/// stays on one line.
		void setMultiLine(bool multi);
		bool getMultiLine() const { return m_multiLine; }
		/// The first line shown, counted from 0, of a multi-line box.
		size_t getFirstLine();
		size_t getLineCount();

		void clearSelection();
		void setSelection(size_t start, size_t end);
		void setCaretPos(size_t offset);
		/// Selects the whole text and puts the caret at its end.
		void selectAll();

		/// Puts the selected text on the system's clipboard. A password box
		/// copies nothing, and neither does a box with no selection.
		void copy();
		/// copy(), then removes the selection. Nothing in a read-only or a
		/// password box.
		void cut();
		/// Puts the clipboard's text in place of the selection, or at the
		/// caret. Line breaks and tabs become spaces, a numeric box refuses
		/// text that is not all digits, and text past MaxLength is cut off
		/// at a character. Nothing in a read-only box.
		void paste();

		/// Text an empty box shows in a muted colour, to say what belongs in
		/// it. It is no part of the box's text.
		void setPlaceholder(const std::string& text) { m_placeholder = text; invalidate(); }
		const std::string& getPlaceholder() const { return m_placeholder; }

		/// A read-only box shows, selects and scrolls its text; the user
		/// cannot change it.
		void setReadOnly(bool readOnly) { if (m_readOnly != readOnly) invalidate(); m_readOnly = readOnly; }
		bool getReadOnly() const { return m_readOnly; }

		bool isNumeric() const { return m_numeric; }
		void setNumeric(bool status);

		/// Seconds the caret shows, then hides as long, while the box has the
		/// focus; it shows again on every edit or move. 0 (the default)
		/// keeps it shown.
		void setCaretBlink(float seconds);
		float getCaretBlink() const { return m_caretBlink; }

		bool ValidateNumeric(const std::wstring& text) const;

		void init(xml::node& node) override;

		/// Keeps its size in a layout: its text does not decide it.
		Size getPreferredSize() override { return WindowBase::getPreferredSize(); }

	protected:
		/// 1 while the box has the input focus and a frame to show it
		int visualState() override { return m_focus && m_focusImg ? 1 : 0; }
		bool drawsFocusLook() const override { return m_focusImg != nullptr; }

		enum EditKind { EditNone, EditType, EditErase, EditOther };

		size_t	getTextIndexAtPoint(const point& pt);
		void	clampCaret();
		/// Moves the caret; with extend the selection follows it from the
		/// end it was not at, without it the selection is dropped.
		void	moveCaret(size_t to, bool extend);
		/// The selection's end the caret is not at; the caret with none.
		size_t	selectionAnchor() const;
		/// Where the word key and an arrow take the caret.
		size_t	wordTarget(bool forward) const;
		void	handleDelete();
		void	handleBackspace();
		/// Puts units in place of the selection, or at the caret, and the
		/// caret after them. The caller has checked that they fit.
		void	replaceSelection(const std::wstring& units, EditKind kind = EditOther);
		/// The caret's top left corner inside the box, and its height.
		void	caretPlace(point& at, float& height);
		/// The start or the end of the caret's line in a multi-line box.
		size_t	lineEdge(bool end);
		void	renderLines(const Rect& finalRect, const Rect& finalClip);

		/// The text as drawn: in a password box one mask per character (a
		/// grapheme cluster, such as an emoji sequence, is one).
		std::wstring shownText() const;
		/// A preedit replaces the selection on screen or starts at the caret.
		size_t compositionStart() const { return m_selectionStart != m_selectionEnd ? m_selectionStart : m_caretPos; }
		/// Account for password masks when mapping offsets into the visible text.
		size_t	shownPos(size_t pos) const;
		/// Where the caret is drawn, as an offset into shownText(): inside
		/// the text being composed while there is some.
		size_t	shownCaret() const;

		/// Keeps the text as it is for undo(), before a change of this
		/// kind. Typing joins the typing before it, erasing the erasing.
		void	rememberForUndo(EditKind kind);
		struct EditState
		{
			std::wstring text;
			size_t caret = 0, selectionStart = 0, selectionEnd = 0;
		};
		void	restore(const EditState& state);
		/// Typed text, a line break or a committed composition.
		void	insertTyped(const std::wstring& units);

		/// Room kept free above and below the lines of a multi-line box.
		static constexpr float LinesMargin = 5.f;
		/// True for a box that lays its text out in lines.
		bool	multi() const { return m_multiLine && !m_password && !m_numeric; }
		/// A line of a multi-line box: the characters [begin, end) of
		/// shownText(). The break it ends at (a line feed, the space it
		/// wrapped at) lies between end and the next line's begin.
		struct Line { size_t begin = 0, end = 0; };
		const std::vector<Line>& lines();
		size_t	lineAt(size_t shown);
		float	lineX(const Line& line, size_t shown);
		// the line the caret is on reads right to left
		bool	readsRightToLeft();
		// where, from the line's left edge, the characters [from, to) of the
		// shown text are on the line that starts at 'begin'
		void	selectedStretches(const std::wstring& line, size_t begin, size_t from, size_t to,
					std::vector<std::pair<float, float> >& out);
		float	lineHeight() const;
		/// The height the lines are shown in, and the width they wrap to.
		float	viewHeight() const;
		float	wrapWidth() const;
		/// The caret one line (or 'by' lines) up or down, kept in its column.
		void	moveCaretByLines(long by, bool extend);
		void	scrollTo(float offset);
		void	updateScrollBar();
		void	onTrack(const events::TrackEvent& e);

	protected:
		ImagesetPtr m_imgset;
		const Image*	m_backImg;
		const Image*	m_leftImg;
		const Image*	m_rightImg;
		const Image*	m_caretImg;
		const Image*	m_selectImg;
		const Image*	m_focusImg;	// optional: the frame while the box has the input focus

		size_t	m_caretPos;
		size_t	m_selectionStart;
		size_t	m_selectionEnd;
		size_t	m_dragPos;
		bool	m_selecting;
		size_t	m_maxLength;
		float	m_editOffset;
		std::wstring m_editText;	// the text being edited; Label::m_text is not kept in step
		bool	m_readOnly;
		wchar_t m_maskChar;
		bool	m_password;
		bool	m_numeric;
		float	m_caretBlink = 0.f;
		float	m_caretTime = 0.f;
		bool	m_caretShown = true;
		std::string m_placeholder;

		std::vector<EditState> m_undo;
		std::vector<EditState> m_redo;
		EditKind m_lastEdit = EditNone;
		size_t	m_lastEditCaret = 0;

		std::wstring m_composition;	// text an input method is composing at the caret
		size_t	m_compCaret = 0;	// the caret inside it

		bool	m_multiLine = false;
		float	m_scrollY = 0.f;	// how far a multi-line box is scrolled down
		float	m_goalX = -1.f;		// the column Up and Down keep; -1 for none
		ScrollBar* m_scroll = nullptr;	// optional child "scrollbar" of a multi-line box
		std::vector<Line> m_lines;	// lines of m_linesText at m_linesWidth
		std::wstring m_linesText;
		float	m_linesWidth = -1.f;
		const Font* m_linesFont = nullptr;
		float	m_linesSpacing = 0.f;
		bool	m_linesValid = false;
		bool	m_barSync = false;	// the box is moving the bar itself
	};

	class  KeyBinder : public Label
	{
	public:
		typedef KeyBinder self_t;
		KeyBinder(System& sys, const std::string& name = std::string());
		virtual ~KeyBinder();

		static const char* GetType() { return "KeyBinder"; }
		const char* getType() const override { return self_t::GetType(); }

		void render(const Rect& finalRect, const Rect& finalClip) override;

		bool onMouseMove() override;
		bool onMouseWheel(int delta) override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onMouseDouble(EventArgs::MouseButtons btn) override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onChar(const wchar_t* text) override;

		void init(xml::node& node) override;

		/// Keeps its size in a layout: its text does not decide it.
		Size getPreferredSize() override { return WindowBase::getPreferredSize(); }

	protected:
		/// 1 while a key is awaited or the binder has the input focus,
		/// when there is a frame to show it
		int visualState() override;
		bool drawsFocusLook() const override { return m_focusImg != nullptr; }

		ImagesetPtr		m_imgset;
		const Image*	m_backImg;
		const Image*	m_leftImg;
		const Image*	m_rightImg;
		const Image*	m_focusImg;	// optional: the frame while a key is awaited
	};
}
