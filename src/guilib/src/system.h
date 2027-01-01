#pragma once

#include "color.h"
#include "cursor.h"
#include "input.h"
#include "scripthost.h"
#include "memorystats.h"
#include "renderer.h"
#include "windowhandle.h"

#include <cstring>
#include <memory>
#include <unordered_set>
#include <utility>

namespace gui
{
	class WindowBase;
	struct TextInputState;
	typedef std::shared_ptr<WindowBase> window_ptr;
	class RenderHelper;
	class DragContainer;
	class Tooltip;
	class Menu;
	class WindowManager;
	class Size;
	class Automation;
	class Animator;
	class StyleEngine;

	enum sys_keys {
		SHIFT	=	1,
		RSHIFT	=	2,
		CONTROL	=	4,
		RCONTROL =	8,
		MENU	=	16,
		RMENU	=	32,
		/// the Command key on Apple keyboards, the Windows key elsewhere
		WIN		=	64
	};

	struct log {
		enum level	{
			system = 0,
			message = 1,
			warning = 2,
			error = 3,
			critical = 4,
			log_levels_num = 5
		};

		virtual ~log() {}

		void wrn(const std::string& text) { write(warning, text); }
		void msg(const std::string& text) { write(message, text); }
		void err(const std::string& text) { write(error, text); }
		void crit(const std::string& text) { write(critical, text); }

		virtual void write(level /*l*/, const std::string& /*msg*/) {}
	};

	extern log s_null_log;

	/// A block of bytes a filesystem read. It owns the bytes: ptr and size
	/// are set as it is made and stay as they are.
	struct data {
		void* const ptr = nullptr;
		const size_t size = 0;

		data() = default;
		/// Copies count bytes; none make an empty block.
		data(const void* bytes, size_t count)
			: data(copyOf(bytes, count), count)
		{}
		/// Takes over a block of count bytes the host read into; no block, or
		/// no bytes, make an empty one.
		data(std::unique_ptr<char[]> bytes, size_t count)
			: ptr(count ? bytes.get() : nullptr)
			, size(ptr ? count : 0)
			, m_bytes(std::move(bytes))
		{
		}
		data(const data&) = delete;
		data& operator=(const data&) = delete;

	private:
		static std::unique_ptr<char[]> copyOf(const void* bytes, size_t count)
		{
			if (!bytes || !count)
				return nullptr;
			std::unique_ptr<char[]> copy(new char[count]);
			memcpy(copy.get(), bytes, count);
			return copy;
		}

		std::unique_ptr<char[]> m_bytes;
	};

	typedef std::shared_ptr<data> data_ptr;

	struct filesystem{
		virtual ~filesystem() {}
		/// returns zero terminated string
		virtual std::string load_text(const std::string& filename) = 0;
		virtual data_ptr load_binary(const std::string& filename) = 0;

		const std::string& get_root_dir(size_t root_index);
		// deprecated
		const std::string& root() { return get_root_dir(0); }

	protected:
		std::vector<std::string> m_roots;
	};
	typedef std::shared_ptr<filesystem> filesystem_ptr;

	/// The host's clipboard, as UTF-8 text. A System that is given none
	/// keeps the text itself: copy and paste then work inside the GUI only.
	struct clipboard {
		virtual ~clipboard() {}
		virtual std::string getText() = 0;
		virtual void setText(const std::string& text) = 0;
	};
	typedef std::shared_ptr<clipboard> clipboard_ptr;

	/// event type flags
	enum event_type {
		event_mouse = 0,
		event_keyboard = 2,
		event_char = 4,
		event_focus = 8,
		event_viewport_resize = 16,

		event_touch = 128,
		event_navigate = 4096,

		event_type_filter = event_mouse + event_keyboard + event_char + event_focus + event_viewport_resize + event_touch + event_navigate,

		mouse_move = 256, mouse_wheel=512, mouse_button=1024, mouse_dbclick=2048,
		mouse_event_filter = mouse_move + mouse_wheel + mouse_button + mouse_dbclick,

		event_key_down = 32, event_key_up = 64,
	};

	enum {button_left=0, button_middle=1, button_right=2};

	/// What a D-pad, a stick or a pad's buttons say (event_navigate).
	enum nav_code { nav_left = 0, nav_right, nav_up, nav_down, nav_accept, nav_cancel };

	/// What a finger did: it came down, moved, lifted, or the platform
	/// took it away (a system gesture, a call coming in).
	enum touch_phase { touch_began = 0, touch_moved, touch_ended, touch_cancelled };

	union event{
		//event_type type;
		int type;
		struct {
			int type;
			int x, y;
			int delta;
			int button;
		} mouse;
		struct {
			int type;
			EventArgs::Keys key;
		} keyboard;
		struct {
			int type;
			unsigned int code;
		} text;
		struct {
			int type;
		} focus;
		struct {
			int type;
			int id;			// the platform's number for the finger
			int phase;		// a touch_phase
			float x, y;		// where it is, as the mouse's position is given
		} touch;
		struct {
			int type;
			int code;		// a nav_code; accept and cancel go down and up as keys do
		} navigate;
	};

	class  System
	{
	public:
		System(Renderer& render, const std::string& scheme,
			lua_State* externalLua = nullptr, log& l = s_null_log);

		~System(void);

		void reset();
		void reset(bool complete);
		/// Drops every window; resources also drops the fonts, imagesets and
		/// textures, scripts also starts the script state afresh. Reloading a
		/// layout that is being edited wants reset(false, true): nothing of the
		/// old layout survives, and no font is rasterised again.
		void reset(bool resources, bool scripts);

		// public interface
		bool handle_event(event e);

		bool isSysKeyPressed(unsigned int key);
		size_t GetSystemKeys() { return m_systemkeys; }

		/// The modifier that makes a shortcut (select all, copy, paste) and
		/// the one that moves the caret by words, each one of sys_keys.
		/// Command and Option on Apple systems, Control for both elsewhere:
		/// a host that knows better (a browser on a Mac) sets them.
		void setShortcutKeys(unsigned int command, unsigned int word) { m_commandKey = command; m_wordKey = word; }
		unsigned int getCommandKey() const { return m_commandKey; }
		unsigned int getWordKey() const { return m_wordKey; }
		/// Control held together with Alt is no shortcut: that is how
		/// Windows and browsers report AltGr, which types characters.
		bool isCommandKeyPressed() const { return (m_systemkeys & m_commandKey) != 0 && !isAltGr(m_commandKey); }
		bool isWordKeyPressed() const { return (m_systemkeys & m_wordKey) != 0 && !isAltGr(m_wordKey); }

		/// Where copied text goes and pasted text comes from. Without one
		/// (the default, or after setClipboard(nullptr)) the system keeps the
		/// text itself.
		void setClipboard(clipboard_ptr clip) { m_clipboard = clip; }
		clipboard_ptr getClipboard() const { return m_clipboard; }
		std::string getClipboardText();
		void setClipboardText(const std::string& text);

		/// Seconds within which a second press of the same button, no more
		/// than a few units from the first, is also reported as a double
		/// click (onMouseDouble after the press). 0, the default, leaves
		/// double clicks to a host that sends mouse_dbclick itself.
		void setDoubleClickTime(float seconds) { m_doubleClickTime = seconds > 0.f ? seconds : 0.f; }
		float getDoubleClickTime() const { return m_doubleClickTime; }

		bool isInputCaptured() { return captureWnd() != nullptr; }

		Cursor& getCursor() { return m_cursor; }
		const Cursor& getCursorConst() const { return m_cursor; }
		void setShowCursor(bool visible);

		/// Writes message to the host's log, and passes it on to the
		/// attached automation's log listeners (Automation::addLogListener).
		/// An empty message is dropped.
		void logEvent(log::level level, const std::string& message);

		WindowBase* find(const std::string& name);

		void render();

		void init();

		/// Moves the GUI's clock on by delta seconds and ticks the windows
		/// that asked for it. An attached automation in lockstep sets the
		/// delta itself (Automation::tickDelta) and checks its waits after.
		void tick(float delta);
		/// Seconds ticked so far.
		double getClock() const { return m_clock; }
		/// Property animation: tracks on registered properties (animator.h).
		/// tick() steps it while a track runs.
		Animator& animator() { return *m_animator; }
		/// Cascading styles: sheets, layers, the change queue (styleengine.h).
		StyleEngine& styles() { return *m_styles; }
		/// Resolves the windows whose styles changed. updateLayouts() runs it
		/// first.
		void updateStyles();
		/// How many times draw() has run: a window not drawn in the last one
		/// was off screen.
		size_t getDrawCount() const { return m_drawCount; }
		void subscribeTick(WindowBase* wnd);
		void unsubscribeTick(WindowBase* wnd);
		/// A window that keeps what it shows up to date itself (a
		/// VirtualList fills its rows) gets WindowBase::prepareDraw() at the
		/// start of every draw(), before the window tree is walked: the
		/// handlers it runs may add, remove and move windows. A destroyed
		/// window is unsubscribed on its own.
		void subscribeDraw(WindowBase* wnd);
		void unsubscribeDraw(WindowBase* wnd);
		void setTickClear() { m_tickClear = true; }

		/// Called by a window that is being destroyed, so the system drops
		/// every non-owning pointer it still holds to that window. The
		/// attached automation hears of it first.
		void onWindowDestroyed(WindowBase* wnd);

		/// Called by a window one of whose children was taken out of it.
		/// While the system handles an event or ticks, it keeps such a
		/// window alive until that is done: the handler that removed it, and
		/// the code that called the handler, may still be running in it.
		/// Until then the system reads the window as gone (isLeaving).
		void windowRemoved(WindowBase& wnd);
		/// True for a window that a handler took out of the tree, alone or
		/// inside another, while the event being handled is not yet done.
		/// It gets no further events and is destroyed when the event ends,
		/// unless something else holds it or it was put back.
		bool isLeaving(const WindowBase* wnd) const;

		/// The automation core its windows report tree changes to; null, the
		/// default, for none. Automation's constructor attaches it and its
		/// destructor detaches it. The automation this replaces forgets the
		/// ids it gave out: it would not hear of their windows' destruction.
		void attachAutomation(Automation* a);
		Automation* automation() const { return m_automation; }

		/// Batches the GUI for render(). Returns whether the frame may look
		/// different from the last one: false when every window drew the
		/// same quads from its cache, nothing else drew, no texture changed,
		/// the cursor did not move and the automation's highlight did not
		/// change (Automation::overlayChanged), nor went with an automation
		/// that detached. An application may then skip render() and keep
		/// the last image (only where its device keeps it: not on a swap
		/// chain that discards). Always true while the draw cache is off.
		bool draw();
		/// What the last draw() returned.
		bool lastDrawChanged() const { return m_lastDrawChanged; }
		/// How many draw() calls found the frame changed: a frame that
		/// looks like the last counts nothing.
		uint64_t frameVersion() const { return m_frameVersion; }

		/// Window draw caches (WindowBase::draw): each window keeps the quads
		/// its render() made and draws them again while nothing they came
		/// from changed. Off: every window renders every frame. Verify:
		/// every window renders every frame too, and a window whose fresh
		/// quads differ from its cached ones logs an error (a change that
		/// did not call invalidate()). The environment variable
		/// GAMEGUI_DRAW_CACHE sets the mode at start: 0 or off, 1 or on,
		/// verify. On by default.
		enum DrawCacheMode { DrawCacheOff, DrawCacheOn, DrawCacheVerify };
		void setDrawCacheMode(DrawCacheMode mode);
		DrawCacheMode getDrawCacheMode() const { return m_drawCacheMode; }
		/// Makes every window render again at the next draw(): for changes
		/// the caches cannot see, such as an image changed in place.
		void invalidateDrawCaches() { m_render.invalidateDrawCaches(); }

		/// What the last draw() did with the windows that drew something.
		struct DrawCacheStats
		{
			std::size_t rendered = 0;	// render() made their quads
			std::size_t reused = 0;		// drawn from the cache
			std::size_t mismatches = 0;	// verify mode: cached quads that were wrong
		};
		const DrawCacheStats& getDrawCacheStats() const { return m_drawCacheStats; }
		/// Verify mode: wrong cached quads found since the system was made.
		std::size_t getDrawCacheMismatchTotal() const { return m_drawCacheMismatchTotal; }

		// for WindowBase::draw
		void countDrawnWindow(bool reused) { if (reused) ++m_drawCacheStats.reused; else ++m_drawCacheStats.rendered; }
		void reportDrawCacheMismatch(WindowBase& wnd, std::size_t cached, std::size_t fresh);
		DrawCache& drawCacheScratch() { return m_drawCacheScratch; }

		/// Queues a window whose layout needs solving (WindowBase::invalidateLayout).
		void invalidateLayout(WindowBase* wnd);
		/// Solves every queued layout now: each queued window is resolved to
		/// its layout root and each root is solved once. Roots queued while
		/// this runs are solved in the same call, up to 8 passes.
		void updateLayouts();
		/// Windows waiting for the next updateLayouts().
		size_t pendingLayoutCount() const { return m_dirtyLayouts.size(); }
		/// Layout roots solved since the system was made, for tests.
		size_t layoutSolveCount() const { return m_layoutSolves; }
		/// Whether a live window has TransformInput set: input then maps
		/// points through the windows' Translate and Scale. While none has,
		/// it runs the arithmetic it ran before the property existed.
		bool hasInputTransforms() const { return m_inputTransforms != 0; }
		/// WindowBase::setTransformInput counts the windows that set it.
		void countInputTransform(bool on) { if (on) ++m_inputTransforms; else if (m_inputTransforms) --m_inputTransforms; }

		WindowBase&	getRootWindow() const { return *(m_rootWindow.get()); }
		/// The root window, or null while the system is made or torn down.
		WindowBase*	findRootWindow() const { return m_rootWindow.get(); }
		window_ptr		getRootPtr();

		WindowBase* getWindowWithFocus() const { return focusWnd(); }
		/// Moves the focus as Tab does (backward as Shift+Tab does): to the
		/// next tab stop of the frame window the focus is in, or of the
		/// windows outside every frame, round from the last to the first.
		/// With no focus it goes to the first tab stop (the last, backward)
		/// of the frame window in front, or of the root without one.
		/// Returns whether the focus moved.
		bool			focusNext(bool backward = false);
		/// The tab stops Tab goes round from a window, in order.
		std::vector<WindowBase*> tabOrder(WindowBase* from) const;
		/// Whether the focused window is drawn with the scheme's focus mark.
		/// A key press turns it on and a mouse press off, so the mark shows
		/// to those who are using the keyboard. A host that is driven by a
		/// gamepad alone turns it on once.
		bool			isFocusMarkShown() const { return m_focusMark; }
		void			showFocusMark(bool show);

		/// A step of a D-pad or a stick (the event_navigate event with a
		/// direction). The focused window gets it first (a slider moves
		/// its thumb along its length, a list its selection); otherwise
		/// the focus goes to the nearest tab stop that way, inside the
		/// round Tab goes; failing that a scroll pane around the focus
		/// scrolls. With no focused window it does nothing, as Tab does,
		/// and neither does it while a window has all the input
		/// (EnterExclusiveInputMode): a key binder waiting for a key.
		/// Returns whether the interface used the step.
		bool			handleNavigation(nav_code direction);
		/// The accept or cancel button of a pad going down or up. Accept
		/// works the focused window as the Space key does, cancel is the
		/// Escape key. Send the press and the release: a button is
		/// clicked when accept comes up. A window that has all the input
		/// gets neither: a pad's button is no key for it to take.
		bool			handleAction(nav_code action, bool down);
		/// Moves the focus to the nearest tab stop in a direction (or to
		/// the window a FocusLeft, FocusRight, FocusUp or FocusDown
		/// property names), without asking the focused window first.
		/// Returns whether the focus moved.
		bool			focusToward(nav_code direction);
		/// The window focusToward would go to from a window, or none.
		WindowBase*		focusTarget(WindowBase* from, nav_code direction) const;
		/// With this on, an arrow key the focused window has no use for
		/// moves the focus as a pad's step does. Off to begin with: the
		/// arrows then scroll a pane around the focus instead.
		void			setArrowKeyNavigation(bool on) { m_arrowNavigation = on; }
		bool			getArrowKeyNavigation() const { return m_arrowNavigation; }

		/// A finger on a touch screen (the event_touch event). The first
		/// finger down works the interface as the mouse's left button does;
		/// others are ignored until it lifts. A finger dragged up or down
		/// over a window that scrolls takes its press back and scrolls
		/// instead, and what it scrolled coasts on after it lifts.
		bool			handleTouch(int id, touch_phase phase, float x, float y);
		/// How far a finger moves, in GUI units, before its press becomes
		/// a scroll. 8 at first.
		void			setTouchSlop(float units) { m_touchSlop = units > 0.f ? units : 0.f; }
		float			getTouchSlop() const { return m_touchSlop; }
		/// True while a finger scrolls a window or the window coasts on.
		bool isTouchScrolling() const { return resolve(m_touchScroller) != nullptr; }

		/// Text an input method is composing (UTF-8), for the window with
		/// the input focus to show at its caret; 'caret' is the caret
		/// inside it, counted in characters, or -1 for its end. The text
		/// replaces what was composed before. Once it is final the host
		/// ends the composing and sends the text as characters. Returns
		/// false when no window shows composed text: the host can then
		/// keep the input method off.
		bool			handleComposition(const std::string& text, int caret = -1);
		/// Ends the composing: what was composed is no longer shown.
		bool			handleCompositionEnd() { return handleComposition(std::string(), 0); }
		/// Where the focused window's caret is, in GUI units from the top
		/// left of the screen: where the host puts the input method's
		/// candidate window. False when the focus is on no text.
		bool			getTextInputRect(Rect& out);
		/// True while the focus is on a window the user types text into:
		/// a host with an on-screen keyboard shows it then.
		bool			wantsTextInput() const;

		/// Focused box's text and selection, for a host that mirrors it in a
		/// native text field. UTF-16 offsets; password boxes give masks.
		bool			getTextInputState(TextInputState& out);
		/// Replaces units [start, end) with UTF-8 text, caret after. False if the
		/// box refuses it: resync the field from getTextInputState.
		bool			replaceTextInput(size_t start, size_t end, const std::string& text);
		/// Selects anchor..caret in the focused box (UTF-16 units).
		bool			setTextInputSelection(size_t anchor, size_t caret);

		struct TextInputArea
		{
			Rect rect;		// in GUI units from the top left of the screen, clipped by what holds it
			bool multiLine = false;
			bool numeric = false;
			bool password = false;
			bool focused = false;	// the box with the input focus
			bool cover = false;		// no box: a window over one that takes taps there
		};
		/// Visible, enabled text boxes, then the parts of later windows that
		/// cover them, in the order taps reach them (the last entry under a
		/// point wins). A web page hit-tests a tap against them and focuses
		/// its field inside the tap handler, as the keyboard requires.
		void			getTextInputAreas(std::vector<TextInputArea>& out);
		/// Keyboard covers the screen below visibleBottom: scroll panes lift
		/// the caret above it. Returns how far it stays covered, for the host to pan.
		float			revealTextInput(float visibleBottom);
		/// Identifies the current pointer capture or drag, including a new
		/// capture by the same window. A disconnected input source can only
		/// cancel the gesture it started.
		uint64_t pointerGesture() const { return m_pointerGesture; }
		void cancelPointerGesture(uint64_t gesture);
		WindowBase* getCaptureWindow() const { return captureWnd(); }
		/// The window the cursor is on, if any.
		WindowBase* getMouseWindow() const { return hoverWnd(); }
		/// Tells the window under the cursor that it is hovered, or is no
		/// longer, when it has been enabled or disabled since it was told:
		/// a disabled window is not hovered. A window calls it after its
		/// enabling or its parent changes.
		void		refreshHover();
		bool			queryInputFocus(WindowBase* wnd);
		void			queryCaptureInput(WindowBase* wnd);

		/// Cancel input owned by a subtree before hiding, disabling or recycling it.
		void releaseInputFor(WindowBase& root, WindowBase* fallback = nullptr);
		bool hasExclusiveInput(const WindowBase* wnd) const { return wnd == exclusiveWnd(); }
		void			EnterExclusiveInputMode(WindowBase* wnd);
		void			LeaveExclusiveInputMode();

		Tooltip*		getTooltip() const;
		void			setTooltipDelay(float f)	{ m_ttdelay = f; }
		void			setTooltipLifetime(float f)	{ m_ttlifetime = f; }
		float			getTooltipDelay() const		{ return m_ttdelay; }
		float			getTooltipLifetime() const	{ return m_ttlifetime; }

		void			showTooltip(WindowBase* wnd);
		void			hideTooltip(WindowBase* wnd);

		DragContainer*	getDragContainer() const;
		bool			startDrag(WindowBase* wnd, point offset);
		bool			stopDrag(void);
		void			freezeDrag() { m_dragfreeze = true; }
		void			unfreezeDrag() { m_dragfreeze = false; }
		bool			isDragFrozen() const { return m_dragfreeze; }

		Menu*			getMenu(void) const;
		void			setContextMenuState(bool s) { m_isContextMenu = s; }

		Renderer&		getRenderer() { return m_render; }
		WindowManager&	getWindowManager() { return *m_windowMgr; }
		// A colour named by the scheme; see WindowManager::getSchemeColor.
		Color			getSchemeColor(const std::string& name, const Color& fallback) const;


		void			executeScript(const std::string& filename);
		void			executeScript(const std::string& filename, WindowBase* wnd);

		WindowBase*		createWindow(WindowBase* parent, const std::string& name, const std::string& type_or_path);
		WindowBase*		loadXml(WindowBase& parent, const std::string& filename);
		WindowBase*		loadXml(const std::string& filename);
		WindowBase*		getTargetWindow(const point& pt) const;

		ScriptSystem&	getScriptSystem() { return m_scriptSys; }

		// Memory held by textures, fonts, imagesets and the script heap.
		MemoryStats		getMemoryStats();

		bool			isMouseInGui() const;
		bool			isMouseInGui(float x, float y) const;

		filesystem_ptr filesystem() { return m_filesystem; }

	protected:
		bool		isAltGr(unsigned int key) const { return (key & CONTROL) != 0 && (m_systemkeys & (MENU | RMENU)) != 0; }
		bool		proceedSystemKey(EventArgs::Keys key, EventArgs::ButtonState state);
		bool		routeKey(EventArgs::Keys key, EventArgs::ButtonState state);
		WindowBase*	touchScroller() const;
		void		tickTouch(float delta);
		bool		moveFocus(WindowBase* to);
		window_ptr	loadXml_(const std::string& filename);

		void		makeLuaBinding(void);
		void		updateSize(Size& sz);

		bool handleMouseMove(int x, int y);
		bool handleMouseWheel(int diff);
		bool handleMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state);
		bool handleMouseDouble(EventArgs::MouseButtons btn);
		bool handleChar(unsigned int code);
		bool handleKeyboard(EventArgs::Keys key, EventArgs::ButtonState state);
		void handleFocusLost(void);

		void handleViewportChange();

	protected:
		int			m_touchId = -1;			// the finger that works the pointer; -1 for none
		point		m_touchStart;
		point		m_touchLast;
		point		m_touchMoved;			// how far it scrolled since the last tick
		point		m_touchVelocity;		// GUI units a second
		bool		m_touchDragging = false;	// the finger scrolls m_touchScroller
		WindowHandle m_touchScroller; // scrolled by the finger, or coasting
		WindowHandle m_touchCandidate; // what the finger scrolls if it goes on up or down
		float		m_touchSlop = 8.f;

	protected:
		Renderer&		m_render;
		std::unique_ptr<WindowManager>	m_windowMgr;
		std::unique_ptr<RenderHelper>	m_renderHelper;

		filesystem_ptr m_filesystem;
		clipboard_ptr m_clipboard;
		std::string m_clipboardText;	// the clipboard of a system with no host one

		ScriptSystem	m_scriptSys;


		Cursor		m_cursor;
		WindowHandle m_exclusiveInputWindow;

		window_ptr		m_rootWindow;
		WindowHandle m_focusWindow;
		WindowHandle m_captureWindow;
		uint64_t m_pointerGesture = 0;
		WindowHandle m_containsMouse;
		bool		m_hoverSent = false;	// m_containsMouse was told it is hovered
		// sets the window's Hovered bit, unless the control keeps it, and
		// calls onMouseEnter or onMouseLeave
		void		setMouseHover(WindowBase* wnd, bool on);
		window_ptr		m_dragContainer;
		window_ptr		m_tooltipWindow;
		window_ptr		m_menuWindow;

		bool			m_isContextMenu;
		bool			m_focusMark = false;
		bool			m_arrowNavigation = false;

		float			m_ttdelay;
		float			m_ttlifetime;
		float			m_tttime;
		bool			m_activateTooltip;

		bool	m_dragging;
		bool	m_dragfreeze;
		bool	m_dragfired;
		point	m_dragOffset;
		float	m_dragThreshold;
		WindowHandle m_dragWindow;

		bool routeMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state);

		// What a handle names, for the system's own use: null too for a
		// window that is leaving, which reads as the destroyed one it is
		// about to be.
		WindowBase* resolve(const WindowHandle& h) const
		{
			WindowBase* wnd = h.get();
			return (wnd && !m_released.empty() && isLeaving(wnd)) ? nullptr : wnd;
		}
		WindowBase* focusWnd() const { return resolve(m_focusWindow); }
		WindowBase* captureWnd() const { return resolve(m_captureWindow); }
		WindowBase* hoverWnd() const { return resolve(m_containsMouse); }
		WindowBase* dragWnd() const { return resolve(m_dragWindow); }
		WindowBase* exclusiveWnd() const { return resolve(m_exclusiveInputWindow); }

		// Alive while the system handles an event or ticks, nested ones
		// included. Windows removed from the tree meanwhile are kept in
		// m_released and let go when the outermost one ends.
		class Dispatch
		{
		public:
			explicit Dispatch(System& sys)
				: m_sys(sys)
			{
				++m_sys.m_dispatchDepth;
			}
			~Dispatch() { m_sys.endDispatch(); }
			Dispatch(const Dispatch&) = delete;
			Dispatch& operator=(const Dispatch&) = delete;

		private:
			System& m_sys;
		};
		void endDispatch();
		int m_dispatchDepth = 0;
		std::vector<window_ptr> m_released;

		// Offers an event to a window and then to each window around it,
		// until one takes it. A handler may remove any of them: the event
		// ends at a window that is gone or leaving.
		template <class Offer>
		bool bubble(WindowBase* from, Offer offer);

		float			m_doubleClickTime = 0.f;
		double			m_clock = 0.;			// seconds ticked so far
		double			m_lastPressTime = -1.;	// of a press that could start a double click
		point			m_lastPressPos;
		EventArgs::MouseButtons m_lastPressButton = EventArgs::Left;

		size_t			m_systemkeys;
#ifdef __APPLE__
		unsigned int	m_commandKey = WIN;
		unsigned int	m_wordKey = MENU;
#else
		unsigned int	m_commandKey = CONTROL;
		unsigned int	m_wordKey = CONTROL;
#endif

		log&	m_logger;
		// What scripts reach as the global log: m_logger by way of
		// logEvent, so the automation hears a script's log:msg too.
		struct ScriptLog : log
		{
			explicit ScriptLog(System& owner) : sys(owner) {}
			void write(level lv, const std::string& text) override { sys.logEvent(lv, text); }
			System& sys;
		};
		ScriptLog	m_scriptLog{ *this };
		// A line a script printed: the host's log has it as a message, the
		// automation's print listeners hear it, its log listeners do not.
		void logPrint(const std::string& text);

		Automation*	m_automation = nullptr;

		std::vector<WindowHandle> m_tickedWnd;
		std::vector<WindowHandle> m_subscribeTickWnd;
		// subscribeDraw(); while m_inPrepareDraw a destroyed window blanks
		// its slot instead of erasing it
		std::vector<WindowBase*>	m_drawPreparedWnd;
		bool						m_inPrepareDraw = false;
		void prepareWindows();
		bool						m_inTick;
		bool						m_tickClear;
		size_t						m_drawCount = 0;

		DrawCacheMode				m_drawCacheMode = DrawCacheOn;
		DrawCacheStats				m_drawCacheStats;
		std::size_t					m_drawCacheMismatchTotal = 0;
		DrawCache					m_drawCacheScratch;
		bool						m_lastDrawChanged = true;
		uint64_t m_frameVersion = 0;
		// the cursor as the last draw() saw it
		bool						m_drawnCursorVisible = false;
		point						m_drawnCursorPos;
		const Image*				m_drawnCursorImage = nullptr;
		// an automation left while the last frame showed its overlay
		bool						m_overlayDropped = false;

		std::vector<WindowBase*>	m_dirtyLayouts;
		std::unordered_set<WindowBase*>	m_dirtyLayoutSet;	// what m_dirtyLayouts holds
		bool						m_flushingLayouts;
		size_t						m_layoutSolves;
		size_t						m_inputTransforms = 0;

		// last, so it goes first: its tracks may hold script functions
		std::unique_ptr<Animator>	m_animator;
		std::unique_ptr<StyleEngine>	m_styles;
	};
}
