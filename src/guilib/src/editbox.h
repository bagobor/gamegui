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
		const char* getType() const override { return self_t::GetType(); }

		void render(const Rect& finalRect, const Rect& finalClip) override;

		void setText(const std::string& text) override;
		std::string getText() const override;
		/// Label's version would change m_text, which the box does not draw.
		void appendText(const std::string& text) override { setText(getText() + text); }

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

		bool onMouseMove() override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onChar(const wchar_t* text) override;
		bool onFocusLost(WindowBase* newFocus) override;
		bool onFocusGained() override;
		bool onCaptureLost() override;
		bool onTick(float delta) override;
		bool onSized(bool update = true) override;

		void clearSelection();
		void setSelection(size_t start, size_t end);
		void setCaretPos(size_t offset);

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

		size_t	getTextIndexAtPoint(const point& pt);	
		void	clampCaret();
		void	handleDelete();
		void	handleBackspace();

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
		int visualState() override { return (m_active || m_focus) && m_focusImg ? 1 : 0; }

		ImagesetPtr		m_imgset;
		const Image*	m_backImg;
		const Image*	m_leftImg;
		const Image*	m_rightImg;
		const Image*	m_focusImg;	// optional: the frame while a key is awaited

		bool			m_active;
	};
}