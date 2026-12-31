#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include "base.h"

#include <memory>

#include "rect.h"
#include "color.h"
#include "texteffects.h"
#include "input.h"
#include "events.h"
#include "scriptobject.h"
#include "align.h"
#include "renderer.h"
#include "layout.h"
#include "transition.h"
#include "states.h"

#include "scriptbridge.h"

#if defined(_MSC_VER)
#	pragma warning(push)
#	pragma warning(disable : 4251)
#endif

namespace xml
{
	class node;
}

namespace gui
{
	class System;
	class ScriptSystem;
	struct LayoutAccess;
	struct StyleData;

	/// A text box as a host mirrors it in a native text field. UTF-16 offsets.
	struct TextInputState
	{
		std::string text;			// UTF-8; a password box gives one '*' per unit instead
		size_t selectionStart = 0;	// equal to selectionEnd when nothing is selected
		size_t selectionEnd = 0;
		size_t caret = 0;			// selectionStart or selectionEnd
		bool multiLine = false;		// Return breaks the line
		bool numeric = false;		// digits only
		bool password = false;
	};

	namespace events
	{
		struct NamedEvent;
		struct ClickEvent;
		struct TrackEvent;
		struct SizedEvent;
	}

	class WindowBase :
		public TreeNode<WindowBase>,
		public ScriptObject<WindowBase>,
		public events::sender
	{
	public:
		typedef WindowBase self_t;
		WindowBase(System& sys, const std::string& name = std::string());
		virtual ~WindowBase();

		static const char* GetType() { return "WindowBase"; }
		virtual const char* getType() const { return self_t::GetType(); }

		void suspendLayout() { m_suspended = true; onSuspendLayout(); }
		void resumeLayout() { m_suspended = false; onResumeLayout(); invalidateLayout(); }
		/// A suspended layout root is not solved; it stays queued until resumeLayout().
		bool isLayoutSuspended() const { return m_suspended; }

		// Layout: how this window places its children (direction, padding,
		// gap, child alignment) and how its parent's layout sizes it (width,
		// height, ignore). Every setter queues a solve; see layout.h.
		const LayoutSpec& getLayoutSpec() const { return m_layout; }
		void setLayoutSpec(const LayoutSpec& spec);
		void setLayoutDirection(LayoutDirection d);
		LayoutDirection getLayoutDirection() const { return m_layout.direction; }
		/// Gap and padding take finite values >= 0; any other logs a warning
		/// and changes nothing (setLayoutSpec keeps the old gap or padding).
		void setLayoutGap(float gap);
		float getLayoutGap() const { return m_layout.gap; }
		void setLayoutPadding(const Rect& p);
		Rect getLayoutPadding() const { return m_layout.padding; }
		void setChildAlign(unsigned int flags);
		unsigned int getChildAlign() const { return m_layout.childAlign; }
		// the same, for the property registry (see ChildAlignFlags)
		void setChildAlignFlags(ChildAlignFlags flags) { setChildAlign(flags.bits); }
		ChildAlignFlags getChildAlignFlags() const { ChildAlignFlags f; f.bits = m_layout.childAlign; return f; }
		void setLayoutWidth(const SizeRule& r);
		const SizeRule& getLayoutWidth() const { return m_layout.width; }
		void setLayoutHeight(const SizeRule& r);
		const SizeRule& getLayoutHeight() const { return m_layout.height; }
		void setLayoutIgnore(bool ignore);
		bool getLayoutIgnore() const { return m_layout.ignore; }
		/// Sets a layout property from its XML text, as <Properties> does:
		/// "Layout", "Padding", "Gap", "ChildAlign", "Width", "Height" or
		/// "LayoutIgnore". A value that can't be read logs a warning and
		/// changes nothing. Returns whether the value was set.
		bool setLayoutProperty(const std::string& property, const std::string& value);

		/// Places its children: a direction is set and the type allows it.
		bool isLayoutContainer() const;
		/// Placed by its parent: the parent is a layout container and this
		/// window is visible, not ignored and not sticked.
		bool isLaidOutByParent() const;
		/// The topmost layout container reached through isLaidOutByParent(),
		/// starting with this window; nullptr when no layout covers it.
		WindowBase* getLayoutRoot();
		/// Queues this window's layout to be solved at the next flush.
		void invalidateLayout();
		/// Solves now: invalidateLayout() and System::updateLayouts().
		void updateLayout();

		/// Lists, which place their own children, return false.
		virtual bool canBeLayoutContainer() const { return true; }
		// A layout container that draws nothing of its own (a plain WindowBase
		// row or column, with no On_Draw handler or after-render callback) is
		// only a grouping: it lets the shadow or glow of its
		// children's skin images reach past it, as far as it may reach itself.
		// Their bodies still clip to it.
		bool letsChildrenBleed() const;
		// Where the skin images of this window could reach at the last draw().
		const Rect& getBleedRegion() const { return m_bleedRegion; }
		/// Space a layout leaves free inside this window, added to the padding.
		virtual Rect getLayoutInsets() const { return Rect(0, 0, 0, 0); }
		/// The size `fit` gives this window as a leaf: its current size here.
		virtual Size getPreferredSize() { return getSize(); }
		/// its preferred height changes with its width (wrapped text)
		virtual bool preferredHeightFollowsWidth() const { return false; }

		void setArea(const Rect& rc);
		const Rect& getArea(void) const { return m_area; }

		void setPosition(const point& pt);
		const point getPosition(void) const { return m_area.getPosition(); }
		void setSize(const Size& sz);
		const Size getSize(void) const { return m_area.getSize(); }

		/// Called by System::draw() before the window tree is walked, for a
		/// window that System::subscribeDraw() was given: the last chance
		/// to bring what it shows up to date. A VirtualList hands its row
		/// windows to the items in sight here.
		virtual void prepareDraw() {}
		void setVisible(bool visible);
		bool getVisible() const { return m_visible; }

		/// A disabled window takes no mouse, wheel or keyboard input and no
		/// focus, and neither does any window inside it; a press on it goes
		/// nowhere, not to the window behind. It is drawn fainter (the
		/// scheme's disabled opacity) unless its skin has a look for it.
		void setEnabled(bool enable);
		/// The window's own setting.
		bool getEnabled() const { return m_enabled; }
		/// Whether the window takes input: enabled itself, and every window
		/// it is in.
		bool isEnabled() const;

		/// The State bits set on this window. The library keeps its own:
		/// Focused and Disabled here (Disabled while isEnabled() is false,
		/// so a window inside a disabled one has it too), Hovered by the
		/// system or by a control that draws a hovered look, and Pressed,
		/// Checked and Open by the controls that have them.
		unsigned short getStateMask() const { return m_stateMask; }
		/// True when every one of `bits` is set.
		bool hasState(unsigned short bits) const { return (m_stateMask & bits) == bits; }
		/// Sets or clears `bits`. An application sets State::User1 to
		/// User4; each of the other bits has one owner in the library, which
		/// sets it again at its next change. (Not named setState:
		/// Button::setState(States) would hide it.)
		void setStateBits(unsigned short bits, bool on);
		/// States forced from outside (Chrome DevTools' :hov box): the
		/// style engine matches them as if set, and nothing else sees them,
		/// getStateMask() included. They stay until set again.
		unsigned short getForcedStates() const { return m_forcedStates; }
		void setForcedStates(unsigned short bits);
		/// What the style engine matches: the state bits and the forced ones.
		unsigned short styleStateMask() const { return (unsigned short)(m_stateMask | m_forcedStates); }
		/// True for a control that sets State::Hovered itself, from the look
		/// it draws; the system leaves the bit of such a window alone.
		bool ownsHover() const { return m_ownsHover; }
		/// The system that made the window.
		System& getSystem() const { return m_system; }

		// Style classes, as a sheet's .class selectors match them. A change
		// applies at the next style flush. See docs/styles.md.
		void addClass(const std::string& name);
		void removeClass(const std::string& name);
		/// With spaces in name: true when the window has every word.
		bool hasClass(const std::string& name) const;
		/// Sorted, one space apart.
		std::string getClasses() const;
		/// Space separated; sorted and without repeats when kept.
		void setClasses(const std::string& spaceSeparated);
		/// True while the style engine keeps data for the window: it has a
		/// class or a sheet's rule matches it.
		bool hasStyleData() const { return m_style != nullptr; }
		/// The style engine has the window in its queue.
		bool styleQueued() const { return m_styleSlot != 0; }
		/// Renames the window; a sheet's #name rules match it at the next
		/// flush.
		void setName(const std::string& name);
		/// Declared here with setName, so that both name one class.
		const std::string& getName() const { return TreeNode<WindowBase>::getName(); }
		/// True while the system's animator runs a track on this window.
		bool hasTracks() const { return m_hasTracks; }

		// The render-only properties change how this window and everything
		// in it draws, and nothing else: the area stays, no layout solve
		// runs, no On_Moved and no On_Sized. A change draws the window and
		// the windows in it again. See docs/animation.md.
		/// Multiplies the colours of every quad of the window and of what
		/// is in it. White by default.
		Color getModulate() const { return m_renderProps ? m_renderProps->modulate : Color(1.f, 1.f, 1.f, 1.f); }
		void setModulate(Color c);
		/// Modulate's alpha, kept within 0..1.
		float getOpacity() const { return m_renderProps ? m_renderProps->modulate.getAlpha() : 1.f; }
		void setOpacity(float alpha);
		/// Moves the drawing, in GUI units.
		point getTranslate() const { return m_renderProps ? m_renderProps->translate : point(0.f, 0.f); }
		void setTranslate(point t);
		/// Scales the drawing about the pivot. A number below 0 counts as
		/// 0, and nothing of a window scaled to 0 draws.
		point getScale() const { return m_renderProps ? m_renderProps->scale : point(1.f, 1.f); }
		void setScale(point s);
		/// The point Scale leaves in place, as a share of the size: 0.5 0.5,
		/// the centre, by default.
		point getPivot() const { return m_renderProps ? m_renderProps->pivot : point(0.5f, 0.5f); }
		void setPivot(point share);
		/// Input follows the layout rectangle unless this is set: then the
		/// window and what is in it take the pointer where they draw.
		bool getTransformInput() const { return m_renderProps && m_renderProps->transformInput; }
		void setTransformInput(bool on);
		/// Whether the window stores a render-only property: it does not
		/// while every one of them has its default. For tests.
		bool hasRenderProps() const { return m_renderProps != nullptr; }

		void setBackColor(Color cl)
		{
			m_backColor = cl;
			invalidate();
		}
		Color getBackColor() const { return m_backColor; }
		void setForeColor(Color cl)
		{
			m_foreColor = cl;
			invalidate();
		}
		Color getForeColor() const { return m_foreColor; }
		/// The colour the window's own text is drawn in: the forecolor, or the
		/// backcolor where the scheme asks for it (<Text color="backcolor">).
		Color getTextColor() const;

		/// Outline, glow and soft shadow drawn under the window's text, from
		/// the font's distance field. Null when the window sets none.
		const TextEffects* textEffects() const { return m_textEffects.any() ? &m_textEffects : nullptr; }
		const TextEffects& getTextEffects() const { return m_textEffects; }
		void setTextEffects(const TextEffects& effects) { m_textEffects = effects; invalidate(); }

		Color getTextOutlineColor() const { return m_textEffects.outlineColor; }
		void setTextOutlineColor(Color cl) { m_textEffects.outlineColor = cl; invalidate(); }
		float getTextOutlineWidth() const { return m_textEffects.outlineWidth; }
		void setTextOutlineWidth(float width) { m_textEffects.outlineWidth = width; invalidate(); }
		Color getTextGlowColor() const { return m_textEffects.glowColor; }
		void setTextGlowColor(Color cl) { m_textEffects.glowColor = cl; invalidate(); }
		float getTextGlowSize() const { return m_textEffects.glowSize; }
		void setTextGlowSize(float size) { m_textEffects.glowSize = size; invalidate(); }
		Color getTextShadowColor() const { return m_textEffects.shadowColor; }
		void setTextShadowColor(Color cl) { m_textEffects.shadowColor = cl; invalidate(); }
		point getTextShadowOffset() const { return m_textEffects.shadowOffset; }
		void setTextShadowOffset(point offset) { m_textEffects.shadowOffset = offset; invalidate(); }
		float getTextShadowSoftness() const { return m_textEffects.shadowSoftness; }
		void setTextShadowSoftness(float softness) { m_textEffects.shadowSoftness = softness; invalidate(); }

		/// The clip for text effects drawn at dest: they may reach past the
		/// window, as far as the clip its parent gave it.
		Rect textEffectsClip(const Rect& dest) const;

		void setUserData(size_t ptr) { m_userData = ptr; }
		size_t getUserData() const { return m_userData; }

		void moveToFront(WindowBase* child);
		void bringToBack(WindowBase* child);
		void moveToFront();
		void bringToBack();
		virtual void rise();

		void setAlwaysOnTop(bool status) { m_alwaysOnTop = status; if(status) moveToFront(); }
		bool getAlwaysOnTop() const { return m_alwaysOnTop; }

		void setDisableRise(bool disable) { m_disableRise = disable; }
		bool getDisableRise() const { return m_disableRise; }

		WindowBase* findChildWindow(const std::string& name);
		/// The path System::find takes to this window: the names from the
		/// window at the top (a child of the root window) down to this one,
		/// joined by dots, as in "Root.Btn". The root window's path is its
		/// own name. Out of the root window's tree, the path starts at the
		/// window with no parent.
		std::string getPath() const;
		WindowBase const* getParent() const { return m_parent; }
		void addChildWindow(WindowBase* wnd);

		void setInputFocus(bool query);
		void resetInputFocus() { if (m_focus) invalidate(); m_focus = false; setStateBits(State::Focused, false); }
		bool hasInputFocus() const { return m_focus; }
		bool isTabStop() const { return m_tabstop; }
		/// Whether Tab moves the input focus to this window.
		void setTabStop(bool stop) { m_tabstop = stop; }
		/// Where Tab reaches the window: those with an index above 0 come
		/// first, lowest first, and the rest follow in the order of the
		/// layout.
		int getTabIndex() const { return m_tabIndex; }
		void setTabIndex(int index) { m_tabIndex = index; }

		/// Where a step of a D-pad or a stick takes the focus from this
		/// window (System::handleNavigation), in place of the nearest tab
		/// stop that way: the name of a window beside it, or its path from
		/// a window around both. The window's own name keeps the focus on
		/// it. direction: 0 left, 1 right, 2 up, 3 down.
		const std::string& getFocusLink(int direction) const;
		void setFocusLink(int direction, const std::string& name);
		const std::string& getFocusLeft() const { return getFocusLink(0); }
		const std::string& getFocusRight() const { return getFocusLink(1); }
		const std::string& getFocusUp() const { return getFocusLink(2); }
		const std::string& getFocusDown() const { return getFocusLink(3); }
		void setFocusLeft(const std::string& name) { setFocusLink(0, name); }
		void setFocusRight(const std::string& name) { setFocusLink(1, name); }
		void setFocusUp(const std::string& name) { setFocusLink(2, name); }
		void setFocusDown(const std::string& name) { setFocusLink(3, name); }
		/// A window Tab stays inside: a frame window. Tab goes round the
		/// tab stops of the scope the focus is in and enters no other.
		virtual bool isTabScope() const { return false; }
		/// Whether Tab looks for tab stops among the window's children. A
		/// control built of parts (a combo box and its button) says no.
		virtual bool tabsInside() const { return true; }

		bool hitTest(const point& pt);
		bool isCursorInside() const;

		bool isDraggable() const { return m_draggable; }
		void setDraggable(bool drag) { m_draggable = drag;}
		bool isAcceptDrop() const { return m_acceptDrop; }
		void setAcceptDrop(bool drop) { m_acceptDrop = drop;}

		void setIgnoreInputEvents(bool ignore) { m_ignoreInputEvents = ignore;}
		bool getIgnoreInputEvents() const { return m_ignoreInputEvents; }

		/// Marks this window's look as changed: its next draw() calls render()
		/// instead of drawing the quads the last one made again. Every change
		/// to what render() reads must call it, except the window's rect, its
		/// clip and its visual state (see draw()). Only this window: a child
		/// draws from its own state.
		virtual void invalidate();
		virtual void render(const Rect& /*dest*/, const Rect& /*clip*/) {}

		/// Whether draw() may reuse the quads render() made last time (see
		/// System::setDrawCacheMode). On by default; the XML property
		/// "CacheDraw" sets it. Turn it off for a window whose render() reads
		/// state that does not call invalidate() when it changes: it then
		/// renders every frame, still into its cache, so System::draw can
		/// tell whether the frame changed.
		void setCacheDraw(bool cache) { m_cacheDraw = cache; }
		bool getCacheDraw() const { return m_cacheDraw; }
		/// Forgets the cached quads of this window and every window in it,
		/// giving their memory back.
		void releaseDrawCaches();
		/// Bytes the cached quads of this window and every window in it hold,
		/// and how many windows hold any.
		void collectDrawCacheBytes(std::size_t& bytes, std::size_t& windows) const;

		/// Draws the window and every window in it: render(), or the quads
		/// the last render() made when nothing they came from has changed
		/// (see System::setDrawCacheMode), then the children, the On_Draw
		/// handler and the after-render callback, which run every frame.
		void draw(const point& offset, const Rect& clip);

		// events
		virtual bool onMouseEnter(void);
		virtual bool onMouseLeave(void);
		virtual bool onMouseMove(void);
		virtual bool onMouseWheel(int delta);
		virtual bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state);
		virtual bool onMouseDouble(EventArgs::MouseButtons btn);
		virtual bool onChar(const wchar_t* text);
		virtual bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state);
		/// Text an input method is composing, with the caret inside it
		/// (in wchar_t units); empty text ends the composing. True from a
		/// window that shows it.
		virtual bool onComposition(const std::wstring& /*text*/, size_t /*caret*/) { return false; }
		/// Where the window's caret is, in screen GUI units, for the host
		/// to place the input method's candidate window. False from a
		/// window with no caret.
		virtual bool getTextInputRect(Rect& /*out*/) { return false; }
		/// True from a window the user types text into.
		virtual bool wantsTextInput() const { return false; }
		/// Text and selection; false from a window with none.
		virtual bool getTextInputState(TextInputState& /*out*/) { return false; }
		/// getTextInputState without the text: only the kind flags.
		virtual bool getTextInputKind(TextInputState& /*out*/) { return false; }
		/// Replaces units [start, end), caret after. False if the window refuses it.
		virtual bool replaceTextInput(size_t /*start*/, size_t /*end*/, const std::wstring& /*units*/) { return false; }
		/// Selects anchor..caret (UTF-16 units).
		virtual bool setTextInputSelection(size_t /*anchor*/, size_t /*caret*/) { return false; }
		/// True from a window that scrolls what it shows when a finger
		/// drags over it or over a window inside it.
		virtual bool scrollsByTouch() const { return false; }
		/// A finger dragged this far, in GUI units. True if the window
		/// scrolled by it; false at the end of what it shows.
		virtual bool onTouchScroll(float /*dx*/, float /*dy*/) { return false; }
		/// True from a control that a pressed pointer drags (a thumb, text
		/// being selected): a finger that starts on it scrolls nothing.
		virtual bool dragsWithPointer() const { return false; }
		/// A key the focused window inside this one made no use of. The
		/// windows around the focus are asked from the inside out, so a
		/// scroll pane pages while a button in it has the focus.
		virtual bool onUnusedKey(EventArgs::Keys /*key*/, EventArgs::ButtonState /*state*/) { return false; }
		/// Ctrl+Tab (Ctrl+Shift+Tab: `backward`), offered to the focused
		/// window and the windows around it, from the inside out, before
		/// the focused window sees the key. Return true to take it (a tab
		/// container switches tabs); then Tab moves no focus.
		virtual bool onCtrlTab(bool /*backward*/, EventArgs::ButtonState /*state*/) { return false; }
		/// A step of a D-pad or a stick while the window has the focus,
		/// given as the arrow key that points the same way. Return true
		/// when the window moved something of its own (a slider its thumb,
		/// a list its selection); on false the focus moves on that way.
		virtual bool onNavigate(EventArgs::Keys /*arrow*/) { return false; }
		/// For a control whose arrow keys do what a pad's steps do (a
		/// slider, a list), from its onKeyboardButton. With the system's
		/// arrow-key navigation on, an arrow is that step: 'used' is what
		/// onNavigate made of it, so an arrow the control has no use for
		/// is left to move the focus. Returns false, and leaves the key to
		/// the control, for any other key and with the navigation off.
		bool arrowKeyAsStep(EventArgs::Keys key, EventArgs::ButtonState state, bool& used);
		/// The accept button of a pad going down or up while the window
		/// has the focus. On false the window gets it as the Space key.
		virtual bool onAccept(EventArgs::ButtonState /*state*/) { return false; }
		/// A window inside this one took the focus by Tab or by a step of
		/// a pad: a window that scrolls brings it into sight.
		virtual void showDescendant(WindowBase& /*wnd*/) {}
		virtual bool onCaptureGained(void);
		virtual bool onCaptureLost(void);
		virtual bool onLoad(void);
		virtual bool onSized(bool update = true);
		virtual bool onMoved(void);
		virtual bool onTick(float delta);
		virtual bool onTooltipShow();
		virtual bool onTooltipHide();
		virtual bool onSuspendLayout();
		virtual bool onResumeLayout();
		virtual bool onFocusGained();
		virtual bool onFocusLost(WindowBase* newFocus);

		// loading from XML
		virtual void init(xml::node& node);
		virtual void parseEventHandlers(xml::node& node);

		point transformToWndCoord(const point& global) const; // translate to parent coords!
		point transformToRootCoord(const point& local);

		bool pushSelf(lua_State* state) override;

		void subscribeNamedEvent(std::string name, WindowBase* source, luabridge::LuaRef script_callback);
		void unsubscribeNamedEvent(std::string name, WindowBase* source);
		void sendNamedEvent(std::string name);
		void onNamedEvent(events::NamedEvent& e);

		void addScriptEventHandler(std::string name, std::string handler);
		void callHandler(EventArgs* arg);

		void startTick(void);
		void stopTick(void);
		/// For the window's own animations: ticks onTick without starting or
		/// stopping On_Tick, which is the scripts' (startTick).
		void startAnimationTick(void);
		void stopAnimationTick(void);

		/// How long a change of the window's look takes to show, in seconds,
		/// and its curve (see Easing::parse). The scheme's <Transitions>
		/// sets the default; a control's imagery node ("transition" and
		/// "easing" attributes) or these setters override it. 0 switches at
		/// once. Only controls that report a visualState() animate.
		void setTransition(float seconds);
		float getTransition() const;
		bool setTransitionEasing(const std::string& easing);
		const Easing& getTransitionEasing() const;
		/// True while a change of look is still showing.
		bool isTransitioning() const { return m_transition.isRunning(); }
		/// True while the window fades between its enabled and disabled
		/// looks (see isEnabled). The fade starts in the first frame drawn
		/// after the change and takes as long as the window's transition.
		bool isEnabledFading() const { return m_enabledFade.isRunning(); }
		/// How far the change of look has come: 0 at its start, 1 when the
		/// new look shows fully.
		float shownWeight() const { return m_transition.weight(); }

		bool isUnsubscribePending() { if(m_unsubscribePending) {m_unsubscribePending = false; return true;} return false; }

		bool hasTooltip(void) const { return m_tooltip; }
		void enableTooltip(bool b) { m_tooltip = b; }

		std::string getEventScript(const std::string& ev);
		virtual bool onGameEvent(const std::string& ev);

		bool isChildrenOf(const WindowBase* wnd);

		void setAfterRenderCallback(AfterRenderCallbackFunc func)
		{
			m_afterRenderCallback = func;
		}

	protected:
		void executeScript(const std::string& env, const std::string& script);
		WindowBase& operator=(const WindowBase&) { return *this; }

		void align();
		void stick();

		void callAfterRenderCallback(const Rect& dest, const Rect& clip);

		// Animated changes of look. A control numbers its looks, as it likes,
		// in visualState(); the window notices each change before it draws
		// and eases from the old look to the new one. render() draws
		// shownFrom() under shownTo(), the latter shownWeight() opaque,
		// usually with Renderer::drawBlend.
		/// The control's look now. 0 for a window that has only one.
		virtual int visualState() { return 0; }
		/// True for a control that draws its disabled state itself: the
		/// window is then not drawn fainter as well.
		virtual bool drawsDisabledLook() const { return false; }
		/// Whether the window shows that it has the focus itself (an edit
		/// box's frame does): it then gets no focus mark from the scheme.
		virtual bool drawsFocusLook() const { return false; }
		/// The part of the window the focus mark goes round, given where
		/// the window is drawn: all of it unless a control says otherwise.
		virtual Rect focusMarkArea(const Rect& dest) const { return dest; }
		/// Starts a transition when visualState() has changed. draw() calls
		/// it; a control may call it on an event, so the change shows in
		/// isTransitioning() before the next frame.
		void syncVisualState();
		int shownFrom() const { return m_transition.isRunning() ? m_transition.from() : m_transition.to(); }
		int shownTo() const { return m_transition.to(); }
		/// Reads "transition" and "easing" from a control's imagery node.
		void initTransition(xml::node& imagery);

		// a child added or removed changes this window's layout
		void onChildAdd(node_ptr& node) override;
		void onChildRemove(node_ptr& node) override;
		// tell the system's automation, when one is attached
		void onChildAdded(WindowBase& child, size_t index) final;
		void onChildRemoved(WindowBase& child) final;
		void onChildMoved(WindowBase& child, size_t index) final;
		// put into a disabled window, or taken out of one: a control that
		// overrides it calls this one too
		void onParentChange(WindowBase* old_parent) override;

	private:
		// Sets State::Disabled here and inside to match isEnabled().
		void syncDisabledBits(bool parentDisabled);
		// render(), or the cached quads: see draw()
		void drawSelf(const Rect& dest, const Rect& clip);
		// draw() for a visible window. bleed: see m_bleedRegion; null for
		// the region the parent gives, worked out where draw() always did
		void drawBody(const point& offset, const Rect& clip, const Rect* bleed);
		// draw() for a window with render-only properties
		void drawTransformed(const point& offset, const Rect& clip);

		// The render-only properties, kept apart: few windows set one.
		struct RenderProps
		{
			Color modulate = Color(1.f, 1.f, 1.f, 1.f);
			point translate = point(0.f, 0.f);
			point scale = point(1.f, 1.f);
			point pivot = point(0.5f, 0.5f);
			bool transformInput = false;
			// what the last draw() set on the renderer; its id changes
			// when what it holds does
			RenderTransform composed;

			bool isWhite() const
			{
				return modulate.getAlpha() == 1.f && modulate.getRed() == 1.f && modulate.getGreen() == 1.f && modulate.getBlue() == 1.f;
			}
			// draws as a window without any does
			bool drawsPlain() const { return isWhite() && translate.x == 0.f && translate.y == 0.f && scale.x == 1.f && scale.y == 1.f; }
			bool isDefault() const { return drawsPlain() && pivot.x == 0.5f && pivot.y == 0.5f && !transformInput; }
		};
		RenderProps& renderProps();
		// after a change: gives the storage up at the defaults; draws again
		void renderPropsChanged();
		// A point in the space of m_area, as drawn, to where the layout has
		// it, through Translate and Scale; and the other way. False, and
		// the point untouched, for a window scaled to nothing.
		bool drawnToLayout(point& p) const;
		// hitTest and transformToWndCoord while a window of the system has
		// TransformInput; kept out of line so the usual path stays a loop
		bool hitTestMapped(const point& pt) const;
		point mappedToWndCoord(const point& global) const;
		void layoutToDrawn(point& p) const;

		friend struct LayoutAccess;
		friend class Animator;	// sets m_hasTracks
		friend class WindowHandle;
		// what the handles to this window watch; made with the first one
		std::shared_ptr<void> m_handleToken;
		/// What placeByLayout() changed, for notifyLaidOut().
		enum { LayoutMoved = 1, LayoutResized = 2 };
		/// The first half of a solve's apply: records the sizes the solve
		/// gave and sets the area. Runs no handler, so a solve places its
		/// whole tree before anyone is told. Returns LayoutMoved/LayoutResized.
		unsigned int placeByLayout(const Rect& rc);
		/// The second half: onMoved() and onSized(), and SizedEvent when the
		/// size changed. A root is told as setSize() would tell it, so its
		/// Align and Stick anchors move it. Size changes this window's own
		/// handlers make meanwhile queue no solve; any other window's do.
		void notifyLaidOut(unsigned int changes, bool root);
		/// Reads the layout properties; true if there was any.
		bool initLayout(xml::node& node);
		/// One layout property from its XML text, without queuing a solve.
		/// Logs a warning and keeps the value when it can't be read.
		bool readLayoutProperty(const std::string& property, const std::string& value);
		/// False, with a warning, unless the gap or padding is finite and >= 0.
		bool checkLayoutGap(float gap);
		bool checkLayoutPadding(const Rect& p);
		/// Queues a solve when the size differs from the one the layout
		/// last gave or solved at; called from onSized().
		void checkLayoutSize();

	protected:
		bool			m_suspended;

		Rect			m_area;
		Rect			m_alignmentRect;
		unsigned int	m_alignment;
		Rect			m_stickRect;
		unsigned int	m_stick;

		bool			m_visible;
		bool			m_enabled;
		Color			m_backColor;
		Color			m_foreColor;
		TextEffects		m_textEffects;
		Rect			m_parentClip;	//!< the clip the parent gave the last draw()
		Rect			m_bleedRegion;	//!< how far its skin images could reach at the last draw()

		size_t			m_userData;

		bool			m_alwaysOnTop;
		bool			m_focus;
		bool			m_ignoreInputEvents;
		bool			m_tabstop;
		int				m_tabIndex = 0;
		// the four focus links; none on most windows
		std::shared_ptr<std::array<std::string, 4> > m_focusLinks;
		bool			m_draggable;
		bool			m_acceptDrop;
		bool			m_tooltip;
		bool			m_unsubscribePending;
		// who asked for ticks: a script (startTick) and the window's own
		// animations; it stays subscribed while either still wants them
		bool			m_scriptTick = false;
		bool			m_animationTick = false;
		// the window's look moving from one visualState() to the next
		StateTransition	m_transition;
		bool			m_visualKnown = false;	// a visualState() was seen
		bool			m_ownsHover = false;	// the control sets State::Hovered itself
		bool			m_hasTracks = false;	// the animator runs a track on it
		// null while every render-only property has its default
		std::unique_ptr<RenderProps>	m_renderProps;
		unsigned short	m_stateMask = 0;	// State bits
		unsigned short m_forcedStates = 0; // State bits forced for styles alone
		std::uint32_t	m_styleSlot = 0;	// the style engine's: 0, or where the window is in its queue
		friend class StyleEngine;
		StyleData*		m_style = nullptr;	// the style engine's; null for an unstyled window
		// 0 enabled, 1 disabled: the window fades between the two
		StateTransition	m_enabledFade;
		float			shownOpacity() const;
		void			renderWithMark(const Rect& dest, const Rect& clip);
		bool			m_customDuration = false;	// set here, not by the scheme
		bool			m_customEasing = false;
		size_t			m_lastDrawn = 0;	// System::getDrawCount() when last drawn
		bool			m_customDraw;
		bool			m_invalidated;
		bool			m_cacheDraw = true;
		// the quads the last render() made: see draw()
		DrawCache		m_drawCache;

		bool			m_disableRise;

		LayoutSpec		m_layout;
		Size			m_layoutSolvedSize;		//!< as a container: the size of its last solve
		Size			m_layoutAppliedSize;	//!< as a child: the size the layout last gave it
		bool			m_notifyingLayout;		//!< notifyLaidOut() is running for this window

		std::string		m_drawhandler;
		System&			m_system;
		AfterRenderCallbackFunc m_afterRenderCallback;

		typedef std::pair<std::string, WindowBase*> NamedEventEntry;
		typedef std::map<NamedEventEntry, luabridge::LuaRef> NamedEventsMap;
		NamedEventsMap m_scriptevents;

		typedef std::unordered_map<std::string, std::string> HandlerMap;
		HandlerMap		m_handlers;
	};

	typedef std::shared_ptr<WindowBase> window_ptr;

	template <typename T> struct window_caster
	{
		static T* apply (WindowBase* w)
		{
			return dynamic_cast <T*> (w);
		}
	};
}

#if defined(_MSC_VER)
#	pragma warning(pop)
#endif
