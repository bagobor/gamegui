#pragma once
#include "label.h"

namespace gui
{
	class Image;
	class Imageset;
	typedef std::shared_ptr<Imageset> ImagesetPtr;

	class  Editbox : public Label
	{
	public:
		typedef Editbox self_t;
		Editbox(System& sys, const std::string& name = std::string());
		virtual ~Editbox();

		static const char* GetType() { return "Editbox"; }
		virtual const char* getType() const { return self_t::GetType(); }

		virtual void render(const Rect& finalRect, const Rect& finalClip);

		virtual void setText(const std::string& text);
		virtual std::string getText() const;
		/// Label's version would change m_text, which the box does not draw.
		virtual void appendText(const std::string& text) { setText(getText() + text); }

		void setMaxLength(size_t l);
		size_t getMaxLength() const { return m_maxLength; };
		
		void setPassword(bool passw) 
		{
			m_password = passw;
			// the masks are not as wide as the text: scroll for them
			setCaretPos(m_caretPos);
			invalidate();
		}
		bool getPassword() const { return m_password; }

		virtual bool onMouseMove();
		virtual bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state);
		/// Selects the word under the cursor (the whole text in a password box).
		virtual bool onMouseDouble(EventArgs::MouseButtons btn);
		virtual bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state);
		virtual bool onChar(const wchar_t* text);
		virtual bool onFocusLost(WindowBase* newFocus);
		virtual bool onFocusGained();
		virtual bool onCaptureLost();
		bool onTick(float delta) override;
		virtual bool onSized(bool update = true);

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

		virtual void init(xml::node& node);

		/// Keeps its size in a layout: its text does not decide it.
		virtual Size getPreferredSize() { return WindowBase::getPreferredSize(); }

	protected:
		/// 1 while the box has the input focus and a frame to show it
		int visualState() override { return m_focus && m_focusImg ? 1 : 0; }
		bool drawsFocusLook() const override { return m_focusImg != nullptr; }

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
		void	replaceSelection(const std::wstring& units);

		/// The text as drawn: in a password box one mask per character (a
		/// grapheme cluster, such as an emoji sequence, is one).
		std::wstring shownText() const;
		/// A caret offset into m_editText as an offset into shownText().
		size_t	shownPos(size_t pos) const;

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
	};

	class  KeyBinder : public Label
	{
	public:
		typedef KeyBinder self_t;
		KeyBinder(System& sys, const std::string& name = std::string());
		virtual ~KeyBinder();

		static const char* GetType() { return "KeyBinder"; }
		virtual const char* getType() const { return self_t::GetType(); }

		virtual void render(const Rect& finalRect, const Rect& finalClip);
		
		virtual bool onMouseMove();
		virtual bool onMouseWheel(int delta);
		virtual bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state);
		virtual bool onMouseDouble(EventArgs::MouseButtons btn);
		virtual bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state);
		virtual bool onChar(const wchar_t* text);

		virtual void init(xml::node& node);

		/// Keeps its size in a layout: its text does not decide it.
		virtual Size getPreferredSize() { return WindowBase::getPreferredSize(); }
		
	protected:
		/// 1 while a key is awaited or the binder has the input focus,
		/// when there is a frame to show it
		int visualState() override { return (m_active || m_focus) && m_focusImg ? 1 : 0; }
		bool drawsFocusLook() const override { return m_focusImg != nullptr; }

		ImagesetPtr		m_imgset;
		const Image*	m_backImg;
		const Image*	m_leftImg;
		const Image*	m_rightImg;
		const Image*	m_focusImg;	// optional: the frame while a key is awaited

		bool			m_active;
	};
}