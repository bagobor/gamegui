#pragma once

#include "color.h"
#include "rect.h"
#include "selector.h"
#include "system.h"	// EventArgs, touch_phase, nav_code, button_left, event

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace gui
{
	class Renderer;
	class WindowBase;

	/// What an input call did: ok, or refused with the reason.
	struct ActionResult
	{
		bool ok = true;
		std::string error;
	};

	/// Where input goes: a window, or a point in GUI units from the top
	/// left of the screen (at) when window is null. A window target is the
	/// middle of its screenBox(), each half size rounded down, or offset
	/// from its top left corner when hasOffset is set.
	///
	/// force, as Playwright's: the input goes to the window's point with
	/// none of the checks (Automation::move lists them), whether the window
	/// is hidden, disabled, covered or out of view, and the GUI does with it
	/// what it does with a host's. A forced target still needs its window:
	/// a null one (what Automation::window gives for a window since
	/// destroyed) is refused with "a forced target has no window", and one
	/// out of the root window's tree with "<path> is not in the root
	/// window's tree" (but for a finger already down: see touch).
	struct Target
	{
		WindowBase* window = nullptr;
		point at;
		bool hasOffset = false;
		point offset;
		bool force = false;
	};

	/// How the GUI's clock moves (Automation::setTimeMode).
	enum class TimeMode
	{
		/// by the host's delta, as with no automation
		Real,
		/// only by the steps a client asks for, each of a fixed delta
		Lockstep
	};

	/// What a wait waits for (Automation::wait). selector picks the first
	/// window it matches in the whole GUI, in document order, every time
	/// the wait is checked; Idle reads no selector.
	struct WaitCondition
	{
		enum Kind
		{
			Attached,		///< the selector matches a window
			Detached,		///< it matches none
			Visible,		///< it matches a window that is shown (isShown)
			Hidden,			///< it matches none, or one that is not shown
			Enabled,		///< it matches a window that is enabled
			Disabled,		///< it matches one that is disabled
			Focused,		///< it matches the window with the focus
			PropertyEquals,	///< it matches one whose property's text is value (the name in any letter case)
			LuaTruthy,		///< the Luau expression lua is truthy (see wait)
			Idle			///< Automation::isIdle(), once a frame is drawn (see wait)
		};

		Kind kind = Attached;
		std::string selector;
		std::string property;
		std::string value;
		std::string lua;
	};

	/// How a wait ended: its condition held, its frames ran out, or it
	/// failed (it could not run, or its Lua check raised an error).
	enum class WaitOutcome
	{
		Held,
		TimedOut,
		Failed,
	};

	/// Told how a wait ended. detail is the state the wait saw last, or
	/// why it failed.
	using WaitDone = std::function<void(WaitOutcome outcome, const std::string& detail)>;

	/// Told when a window joins or leaves a parent, changes its place among
	/// its siblings, or is destroyed.
	class TreeObserver
	{
	public:
		virtual ~TreeObserver() {}

		/// child now has parent, and is its child number index.
		virtual void childAdded(WindowBase& parent, WindowBase& child, size_t index) = 0;
		/// child has left parent; it may join another or be destroyed next.
		virtual void childRemoved(WindowBase& parent, WindowBase& child) = 0;
		/// child, still parent's, changed its place among the children and
		/// is now child number index, the others keeping their order: a
		/// window brought to the front or sent to the back. A reorder that
		/// moves two (the tooltip's rise, a swap) reports two moves, each
		/// as it is made. One that leaves a child where it was reports
		/// nothing. By default, nothing is done with it.
		virtual void childMoved(WindowBase& /*parent*/, WindowBase& /*child*/, size_t /*index*/) {}
		/// wnd is being destroyed: its derived parts are gone, and only its
		/// address, its name and whether it has a parent can still be used
		/// (a parent it still names may be half destroyed too). A window
		/// destroyed with its parent reports no childRemoved first, and
		/// System::reset destroys the root window, which has none.
		virtual void destroyed(WindowBase& wnd) = 0;
	};

	/// The automation core: an in-process API to inspect and drive a GUI,
	/// for the replay script and the DevTools server. It attaches itself to
	/// the system it is given and detaches when destroyed, so it must not
	/// outlive that system.
	///
	/// One Automation per System. A second one made while another is
	/// attached logs an error and stays detached: its hooks never fire, so
	/// its listeners hear nothing, it gives out no ids, and it refuses
	/// waits and steps.
	///
	/// Node ids: each window gets an id the first time nodeId() sees it,
	/// stable until the window is destroyed and never reused. Ids start at
	/// 2; kDocumentId (1) is the document node above the root window. Ids
	/// live only while the automation is attached: detached, it would not
	/// hear of a window's destruction, so nodeId() gives 0 and window()
	/// null, and losing its place in the system (System::attachAutomation)
	/// drops every id it gave out.
	///
	/// Tree listeners hear every hook the system's windows report.
	class Automation : public TreeObserver
	{
	public:
		static constexpr int kDocumentId = 1;

		explicit Automation(System& sys);
		~Automation() override;
		Automation(const Automation&) = delete;
		Automation& operator=(const Automation&) = delete;

		/// The window's id, given to it now if it has none; 0 while
		/// detached.
		int nodeId(WindowBase& wnd);
		/// The window with this id; null for an id never given, a window
		/// since destroyed, or any id while detached.
		WindowBase* window(int id) const;

		/// The windows the selector matches inside root (the root window
		/// when null), in document order: every match when all, else the
		/// first. The grammar is in selector.h. A selector that does not
		/// parse finds nothing and sets error to "column N: ..."; one that
		/// parses clears it.
		std::vector<WindowBase*> query(const std::string& selector, WindowBase* root, bool all, std::string& error);

		/// The window's path as System::find takes it (WindowBase::getPath,
		/// which the console's text of a window uses too): the names from
		/// the window at the top (a child of the root window) down to it,
		/// joined by dots, as in "Root.Btn". The root window's path is its
		/// own name.
		std::string pathOf(const WindowBase& wnd) const;
		/// The window's area in GUI units from the top left of the screen.
		Rect screenBox(const WindowBase& wnd) const;

		// Input, sent through System::handle_event as a host sends it.
		//
		// Targets are in GUI units, whatever the host. A host's mouse and
		// touch positions are in its viewport's units, which System scales
		// by the renderer's original size over the viewport; Automation
		// undoes that scale before it sends a position, and puts the
		// mouse on whole units of the host's, as a host's mouse is.
		//
		// A window target is checked first, where the pointer will land.
		// If a check fails, nothing is sent and the result says why:
		//   "<path> is hidden"       it, or a window it is in, is hidden,
		//                            or it is out of the root window's tree
		//   "<path> is disabled"     it, or a window it is in, is disabled
		//   "<path> ignores input"   it, or a window it is in, has
		//                            IgnoreInputEvents set
		//   "<path> is not under the point <x> <y>"
		//                            the point is outside it (an offset
		//                            past its edge)
		//   "<path> is out of view"  the point is outside a window it is in:
		//                            scrolled or clipped out of sight
		//   "<path> is covered by <path>"
		//                            another window on top takes the point
		//                            (System::getTargetWindow). A window
		//                            holding the mouse capture takes a
		//                            press wherever it lands; the check
		//                            does not look at the capture.
		// A point target is not checked, nor is a forced one
		// (Target::force) beyond having a window in the root window's
		// tree. A call with an argument out of range (a mouse button, a
		// click count, a touch phase or a pad code), or made while the
		// renderer has no original size or viewport, is refused and sends
		// nothing.

		/// Moves the pointer to the target.
		ActionResult move(const Target& target);
		/// Moves the pointer to the target and presses and releases button
		/// (button_left, button_middle or button_right) there. count 2 is
		/// a double click as a host that reports its own sends it: press,
		/// release, mouse_dbclick, release.
		ActionResult click(const Target& target, int button = button_left, int count = 1);
		/// A mouse button going down, or up, where the pointer is. A press
		/// with count 2 is the second press of a double click, as a host
		/// that reports its own sends it: mouse_dbclick in place of the
		/// press (click's count 2 sends the same).
		ActionResult buttonDown(int button, int count = 1);
		ActionResult buttonUp(int button);
		/// The wheel turning where the pointer is: delta as mouse_wheel
		/// takes it, below 0 to scroll down.
		ActionResult wheel(int delta);
		/// A key pressed and released.
		ActionResult key(EventArgs::Keys k);
		/// A key going down, or up: a modifier held across other input.
		ActionResult keyDown(EventArgs::Keys k);
		ActionResult keyUp(EventArgs::Keys k);
		/// Types text, one event_char per character. A byte that is not
		/// UTF-8 types U+FFFD.
		ActionResult text(const std::string& utf8);
		/// Text an input method is composing at the caret, replacing what
		/// it composed before (System::handleComposition); empty ends the
		/// composing.
		ActionResult compose(const std::string& utf8);
		/// A finger going down, moving, lifting or taken away at the
		/// target (System::handleTouch). id tells fingers apart. Only a
		/// finger going down is checked: one already down moves, lifts or
		/// is taken away at the target's point whatever became of it.
		ActionResult touch(int id, touch_phase phase, const Target& target);
		/// A pad's step one way, or its accept or cancel button pressed and
		/// released.
		ActionResult navigate(nav_code code);
		/// Gives wnd the focus (System::queryInputFocus), whether or not it
		/// is a tab stop. Refused with "<path> is hidden" when
		/// it, or a window it is in, is hidden, or it is out of the root
		/// window's tree; "<path> is disabled" when it, or a window it is
		/// in, is disabled; "<path> did not take the focus" when the focus
		/// went elsewhere.
		ActionResult focus(WindowBase& wnd);

		/// Where a target points in GUI units: its point, or its window's
		/// middle or offset, before the pointer is put on whole units.
		/// Unchecked.
		point targetPoint(const Target& target) const;

		// Time. In lockstep the system's clock moves only by steps of
		// timeStep() seconds, one in each host frame (System::tick) while
		// any is pending; a frame with none ticks with 0, whatever the
		// host's delta. Each input call above that goes through runs one
		// step (the calls a StepBatch holds run one between them), step()
		// runs more, and a pending wait runs one in each frame until it
		// ends. In real time the clock moves by the host's delta.

		/// Lockstep turns the system's double-click timer off
		/// (System::setDoubleClickTime 0), so that two clicks a step apart
		/// stay two clicks; real time puts back the time it had. seconds is
		/// lockstep's step; one that is not above 0 keeps the step there
		/// was. While detached it changes nothing.
		void setTimeMode(TimeMode mode, float seconds = 1.f / 60.f);
		TimeMode timeMode() const { return m_timeMode; }
		float timeStep() const { return m_timeStep; }
		/// Runs frames more steps, one in each host frame. In real time it
		/// counts host frames, which tick with the host's delta. While
		/// detached it adds none: no tick would run them.
		void step(unsigned frames);
		/// Steps still to run: at least 1 in lockstep while a wait is
		/// pending.
		unsigned pendingSteps() const;
		/// Steps asked for so far, by step() and by input calls in
		/// lockstep, and steps run so far, one in each tick that took one
		/// of them. The steps asked for by the time stepsAsked() gave n
		/// have all run once stepsRun() reaches n: a DevTools connection
		/// holds its next command until then. A wait's own steps count in
		/// neither, nor do steps a detached automation was asked for.
		uint64_t stepsAsked() const { return m_stepsAsked; }
		uint64_t stepsRun() const { return m_stepsRun; }
		/// Takes back up to n of the steps asked for that have not run, for
		/// an asker that is gone (a DevTools connection that closed): they
		/// never run. pendingSteps() and stepsAsked() drop by the steps
		/// taken back, as though they had never been asked for, so whoever
		/// waits for steps asked after them must wait for that many fewer.
		/// Returns how many it took back: no more than are pending.
		unsigned withdrawSteps(unsigned n);

		/// Makes the input calls made while it lives one action: in lockstep
		/// each call that goes through runs no step of its own, and the
		/// outermost scope runs one step when it ends if any call went
		/// through, none if none did. One event a client sends (the
		/// DevTools' Input events, with the modifier keys around them and
		/// the move before a press) is one step, as one host event is.
		/// Scopes nest; it must not outlive the automation.
		class StepBatch
		{
		public:
			explicit StepBatch(Automation& a);
			~StepBatch();
			StepBatch(const StepBatch&) = delete;
			StepBatch& operator=(const StepBatch&) = delete;

		private:
			Automation& m_automation;
		};
		/// The delta System::tick ticks with, for the host's: called first
		/// thing in each tick.
		float tickDelta(float hostDelta);
		/// Checks every pending wait: called last thing in each tick.
		void afterTick();

		/// Waits for cond, checked after each tick for up to timeoutFrames
		/// ticks (at least one): done(Held, state) once it holds,
		/// done(TimedOut, state) when the frames run out. state is what the
		/// wait saw last: the matched window's path and state, as in
		/// "Root.Btn: visible, disabled" (with ", focused" and a property's
		/// text when they count), "<selector>: matches nothing",
		/// "<selector>: no longer exists" once a window it matched is gone,
		/// "idle", or what still moves, as in "<path> is transitioning".
		/// An Idle wait holds only once the system has drawn a frame since
		/// the wait began (System::getDrawCount), as some looks start to
		/// change in the first frame drawn after the change; for a host
		/// that had drawn none when it began, a tick is enough. A wait holds
		/// no window: each check runs the selector again, so a window
		/// destroyed meanwhile is simply not matched, and a new one is.
		/// A LuaTruthy wait reads no selector: each check evaluates lua
		/// (ScriptSystem::Evaluate, given 0.1 s at most, so a check that
		/// never ends cannot hang the tick), and it holds when the value is
		/// neither nil nor false; its state is "<lua>: <value>". One whose
		/// evaluation fails, or runs past its 0.1 s, ends at once:
		/// done(Failed, "<lua>: <error>"). The 0.1 s are wall time, so near
		/// the limit the outcome depends on the machine: an expression that
		/// takes 0.08 s here may fail on a slower one. Keep the expression a
		/// quick read of state, and do longer work in a script before the
		/// wait.
		/// Returns the wait's id. A wait that cannot run (a selector that
		/// does not parse, any wait while detached) calls done(Failed, why)
		/// before it returns, and its id is 0. done may call wait,
		/// cancelWait and step.
		int wait(const WaitCondition& cond, unsigned timeoutFrames, WaitDone done);
		/// Drops a pending wait: its done is never called. An id that is
		/// not pending is ignored.
		void cancelWait(int id);

		/// Nothing on the screen is moving by itself: no window's change of
		/// look is showing (isTransitioning), no window fades between
		/// enabled and disabled (isEnabledFading), no touch scroll coasts
		/// and no layout waits for System::updateLayouts. A tooltip still
		/// to show and a caret's blink do not count. A snapshot: a look
		/// changed since the last frame drawn, which starts to move in the
		/// next one, is not seen yet. An Idle wait waits for that frame.
		bool isIdle() const;

		// Highlight and pick. System::render draws the overlay over the GUI
		// and under the cursor (drawOverlay): the highlighted window's
		// screenBox() filled with one colour and outlined with another, one
		// GUI unit wide inside the box, while that window is shown in the
		// root window's tree and has a width and a height. With no highlight
		// set it draws nothing. A highlighted window that is destroyed is
		// highlighted no more.

		/// Highlights wnd, or none when it is null. Ignored while detached:
		/// the automation would not hear of the window's destruction.
		void setHighlight(WindowBase* wnd, const Color& fill, const Color& border);
		void clearHighlight();
		WindowBase* highlighted() const { return m_highlight; }

		/// Pick mode, the frontend's "select an element". While it is on,
		/// a mouse move highlights the window under the pointer (the root
		/// window over none), at the GUI point the system puts its pointer
		/// on, and calls hovered when that window changes; the move goes on
		/// to the GUI. The next left press calls picked with the window
		/// under the pointer and goes no further, nor does its release, nor
		/// a left double click a host reports after it (its second press)
		/// and that one's release; pick mode then ends. Other events pass.
		/// Ending, by a pick or by setPickMode(false), clears the highlight:
		/// a picked that wants one sets it. hovered may set its own colours
		/// with setHighlight. Either callback may be null. Turned on again
		/// while on, it takes the new callbacks and forgets the window
		/// hovered, so the next move names it to the new hovered. Ignored
		/// while detached.
		void setPickMode(bool on, std::function<void(WindowBase*)> hovered, std::function<void(WindowBase*)> picked);
		bool pickMode() const { return m_picking; }

		/// Called by System::handle_event first with each host event: true
		/// when pick mode takes it, and the system then ignores it.
		bool handlePickEvent(const event& e);
		/// Called by System::render after the GUI and before the cursor.
		void drawOverlay(Renderer& render);
		/// Whether drawOverlay would now draw other than it last drew:
		/// System::draw counts that as a change of the frame.
		bool overlayChanged() const;
		/// Whether drawOverlay drew a box the last time it ran.
		bool overlayShown() const { return m_overlayDrawn.shown; }

		// Frame capture. The host reads back the frames it draws; the
		// automation asks it for one.

		/// A frame handed back: when ok, its pixels, width x height of them,
		/// four bytes (RGBA) each, the top row first.
		using FramePixels = std::function<void(bool ok, const std::vector<unsigned char>& rgba, int width, int height)>;
		/// host is called once for each capture asked for, with the
		/// FramePixels to call back once: with the first frame the host
		/// draws in full after the call (System::render), or ok false. Null
		/// for none.
		void setFrameCapture(std::function<void(FramePixels)> host);
		/// Asks the host for a frame; done is called when the host calls
		/// back. False, with done not called, when the host has no capture.
		/// While any capture is pending drawOverlay draws nothing, so
		/// captured frames never show the highlight; one asked for
		/// withOverlay (a screencast's) leaves it, and its frame shows it.
		/// A host that calls back after the automation is gone calls
		/// nothing.
		bool captureFrame(FramePixels done, bool withOverlay = false);

		/// listener hears every hook until removed. Adding one twice adds
		/// it once; either call may come from inside a hook.
		void addTreeListener(TreeObserver* listener);
		void removeTreeListener(TreeObserver* listener);

		// The log tee. Every message the system logs (System::logEvent,
		// and a script's log:msg and the like) goes to the host's log as
		// before, and then, unchanged, to each log listener. A script's
		// print goes to the host's log as a message and to each print
		// listener, but to no log listener: a client that hears both sees
		// it once. A message logged or printed while a listener of either
		// kind is being told reaches the host's log alone, so a listener
		// that logs cannot loop. Listeners are told in the order they were
		// added; one may remove itself or another, and one added meanwhile
		// hears the next message. A detached automation's listeners hear
		// nothing.

		/// Returns the listener's id, above 0.
		int addLogListener(std::function<void(log::level, const std::string&)> listener);
		/// An id that is not a log listener's is ignored.
		void removeLogListener(int id);
		/// Returns the listener's id, above 0.
		int addPrintListener(std::function<void(const std::string&)> listener);
		/// An id that is not a print listener's is ignored.
		void removePrintListener(int id);

		// TreeObserver, called by the system's windows: passed on to the
		// listeners. destroyed() drops the window's id, and its highlight,
		// after the listeners heard it, so they can still look the id up.
		void childAdded(WindowBase& parent, WindowBase& child, size_t index) override;
		void childRemoved(WindowBase& parent, WindowBase& child) override;
		void childMoved(WindowBase& parent, WindowBase& child, size_t index) override;
		void destroyed(WindowBase& wnd) override;

	private:
		friend class System;

		bool attached() const;
		// The system took this automation's place away: drop every id, end
		// pick mode, clear the highlight, and leave the time real.
		void detached();

		// An input call that went through runs one step in lockstep.
		ActionResult acted(const ActionResult& result);

		// Called by the system with each message it logs, and each line a
		// script prints, after the host's log has it.
		void logged(log::level level, const std::string& message);
		void printed(const std::string& text);

		template <class Call> void notify(Call call);

		// The checks a window target must pass for input at pt, in GUI
		// units; a point target passes, and a forced one needs only to be
		// in the root window's tree.
		ActionResult actionable(const Target& target, const point& pt) const;
		// The target's point in the host's units (host), on the host unit
		// nearest to it, and where the system's pointer lands from there in
		// GUI units (landed). Unchecked, but a forced target needs a
		// window.
		ActionResult hostPoint(const Target& target, point& host, point& landed) const;
		// hostPoint, checked where the pointer lands.
		ActionResult aim(const Target& target, point& host) const;

		System& m_system;

		int m_nextId = kDocumentId + 1;
		std::unordered_map<WindowBase*, int> m_ids;
		std::unordered_map<int, WindowBase*> m_windows;

		// a listener removed during notify() leaves a null slot until it ends
		std::vector<TreeObserver*> m_listeners;
		int m_notifying = 0;

		struct Wait
		{
			WaitCondition cond;
			Selector selector;		// cond.selector, parsed
			unsigned timeoutFrames = 0;
			size_t drawCount = 0;	// System::getDrawCount() when it began
			unsigned frames = 0;	// checks so far
			bool matched = false;	// the selector matched a window when it began or at a check
			WaitDone done;
		};
		// Whether the wait's condition holds now, with what it saw in
		// detail; failed, when the wait must end at once (a Lua error). A
		// Lua check may reach host code that cancels waits, this one too:
		// w may be gone when it returns.
		bool holds(Wait& w, std::string& detail, bool& failed);
		// What is still moving, as an Idle wait reports it; empty when idle.
		std::string busy() const;

		TimeMode m_timeMode = TimeMode::Real;
		float m_timeStep = 1.f / 60.f;
		unsigned m_steps = 0;
		uint64_t m_stepsAsked = 0;
		uint64_t m_stepsRun = 0;
		// StepBatch scopes open, and whether a call went through in them
		unsigned m_batchDepth = 0;
		bool m_batchActed = false;
		// the system's double-click time before lockstep turned it off
		float m_savedDoubleClickTime = 0.f;

		int m_nextWaitId = 1;
		// by id, which is the order they were made in
		std::map<int, Wait> m_waits;

		// what drawOverlay draws: a box and its colours, or nothing
		struct Overlay
		{
			bool shown = false;
			Rect box;
			Color fill, border;
			bool operator==(const Overlay& o) const
			{
				return shown == o.shown && (!shown || (box == o.box && fill == o.fill && border == o.border));
			}
		};
		// what drawOverlay would draw now
		Overlay overlay() const;
		// pick mode off: no window hovered, no callbacks, no highlight
		void endPick();

		WindowBase* m_highlight = nullptr;
		Color m_highlightFill, m_highlightBorder;
		Overlay m_overlayDrawn;

		bool m_picking = false;
		// the window last hovered in pick mode
		WindowBase* m_pickHover = nullptr;
		std::function<void(WindowBase*)> m_onHovered, m_onPicked;
		// the left release after the press that picked goes no further
		bool m_swallowLeftUp = false;
		// nor does a left double click right after it, a host's second
		// press, until another left press comes
		bool m_swallowDbClick = false;

		int m_nextListenerId = 1;
		// by id, which is the order they were added in
		std::map<int, std::function<void(log::level, const std::string&)>> m_logListeners;
		std::map<int, std::function<void(const std::string&)>> m_printListeners;
		// a listener is being told: what it logs or prints goes no further
		bool m_telling = false;

		std::function<void(FramePixels)> m_frameCapture;
		// captures asked for and not handed back yet, shared with the
		// callbacks the host holds, which may outlive the automation
		std::shared_ptr<unsigned> m_capturesPending = std::make_shared<unsigned>(0u);
		// the captures withOverlay pending: counted apart, as they hide
		// nothing. Nothing reads the count; the callbacks hold it as
		// m_capturesPending's are held, to tell that the automation is gone
		std::shared_ptr<unsigned> m_overlayCaptures = std::make_shared<unsigned>(0u);
	};
}
