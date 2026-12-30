# Host input

The library reads no keyboard or mouse itself. The application that hosts it turns its platform's
input into `gui::event` values and passes them to `System::handle_event`. This page lists what the
library expects and the settings that depend on the platform. The `guitest` sample
(`app/guitest/ui_application.cpp`) shows every one of them with GLFW.

## Events

| Event | Fields | Sent when |
| --- | --- | --- |
| `event_mouse \| mouse_move` | `mouse.x`, `mouse.y` | The cursor moves; positions are in window pixels |
| `event_mouse \| mouse_button \| event_key_down` or `event_key_up` | `mouse.button` | A button goes down or up |
| `event_mouse \| mouse_dbclick` | `mouse.button` | A double click, from a platform that reports them (see below) |
| `event_mouse \| mouse_wheel` | `mouse.delta` | The wheel turns |
| `event_keyboard \| event_key_down` or `event_key_up` | `keyboard.key` | A key goes down or up. Keys are named by Windows virtual-key code (`EventArgs::Keys`). A held key repeats as more key-down events |
| `event_char` | `text.code` | Typed text, one Unicode code point per event |
| `event_touch` | `touch.id`, `touch.phase`, `touch.x`, `touch.y` | A finger went down, moved, lifted or was taken away (see [Touch](#touch)) |
| `event_navigate` | `navigate.code` | A step of a D-pad or a stick, or a pad's accept or cancel button (see [Gamepad](#gamepad)) |
| `event_focus` | | The host window lost the keyboard. The library drops its focus, its mouse capture and every held modifier |
| `event_viewport_resize` | | The render device's viewport changed |

Send the modifier keys too (`K_SHIFT`, `K_CONTROL`, `K_MENU` for Alt or Option, `K_LWIN` or `K_RWIN`
for Command or the Windows key): the library tracks which are held from their key-down and key-up
events.

## Removing windows in a handler

A handler may take any window out of the tree, its own included: a button closes the dialog it
sits in, a row deletes itself. While `handle_event`, one of the `handle…` calls, `System::tick`,
`startDrag` or `stopDrag` runs, the system keeps a removed window alive until that call returns,
because the handler and the code that called it may still be running in the window. In that time
the system treats the window as gone:

- it is offered no more of the event, and neither is a window around it that was removed;
- the focus, the capture, the hover and exclusive input read as empty if they were in it;
- a window removed during a tick is not ticked;
- a drag of it ends without `On_DragStopped`, and it takes no drop.

When the call returns, the window is destroyed, unless the host or a script still holds a pointer to
it. A handler that takes a window out and puts it back, in the same place or another, keeps it and
what it held. `System::isLeaving` tells whether a window is waiting to go this way.

Outside those calls a removed window is destroyed as soon as its last owner lets go. The same
holds for one a host removes from a handler it called itself, such as a direct
`window->onMouseButton(...)`.

## Where a key goes

`handle_event` returns whether a window used the event, so the host knows which keys are left for
the game. A key is offered in this order, and stops at the first window that uses it:

1. the context menu while it is shown (the arrows, Home, End, Return, Space and Escape);
2. the window with the keyboard focus, unless it is disabled;
3. the windows around the focused one, from the inside out, through `onUnusedKey`. A
   `ScrollPane` scrolls this way while a button inside it has the focus.

With no focused window the key goes to the root window's `On_KeyboardButton` handler. A press of
the mouse gives the focus to the window pressed if it is a tab stop, and otherwise to the nearest
tab stop around it: the thumb of a slider gives it to the slider. Each control's keys are listed
with the control in [Window types](window-types.md).

Tab and Shift+Tab move the focus between tab stops when a window has it, and `handle_event`
returns true for a Tab that moved it. With no focused window Tab is the game's.
Ctrl+Tab and Ctrl+Shift+Tab are first offered to the focused window and the windows around it,
from the inside out, through `onCtrlTab`, ahead of the order above: a tab container around the
focus switches tabs even when the focused control takes every key, as a key binder does. When no
window takes it, Ctrl+Tab is a Tab. A window that has all the input, or an open context menu, gets
it as an ordinary key.

A key press also turns the [focus mark](window-types.md#keyboard-focus) on and a mouse press turns
it off. A game played with a gamepad alone calls `System::showFocusMark(true)` once it knows.

An edit box uses the keys that move its caret or change its text, and reports them as used.

## Input methods

An input method composes text in steps before it is final: kana that become kanji, a dead key that
waits for its letter. The host shows the unfinished text in the focused box by passing it on:

| Call | When |
| --- | --- |
| `System::handleComposition(text, caret)` | The composed text changed. `text` is UTF-8 and replaces what was composed before; `caret` is the caret inside it, counted in characters, or -1 for its end. Returns false when the focused window shows no composed text (no focus, a password box): keep the input method off then |
| `System::handleCompositionEnd()` | The composing ended. Send the final text, if any, as `event_char` events |
| `System::getTextInputRect(rect)` | Before the input method shows its candidate window: the focused caret, in GUI units from the top left of the screen. False when the focus is on no text |
| `System::wantsTextInput()` | True while the focus is on a box the user can type in: show an on-screen keyboard (see [On-screen keyboards](#on-screen-keyboards)), or start the platform's text input, then |

The input method handles keys during composition. The box previews the replacement over
the selection and keeps the original text until the host sends the committed characters.
Calling `handleCompositionEnd()` without sending characters leaves the selection and undo history
intact. A click or loss of focus drops the preview, so end the platform's composition then too.

SDL maps onto this one to one (`SDL_EVENT_TEXT_EDITING`, `SDL_EVENT_TEXT_INPUT`,
`SDL_SetTextInputArea`, `SDL_StartTextInput`). A browser page forwards `compositionupdate` and
`compositionend`. GLFW 3.4 reports no composed text. On macOS the `guitest` sample asks Cocoa
itself ([ime_cocoa.mm](../app/guitest/ime_cocoa.mm)); on Windows and Linux it shows only the final
characters. Its replay scripts feed composed text with a `compose` line.

A canvas in a browser takes no input method and no dead keys. While `wantsTextInput()` is true the
[web playground](../web/assets/gamegui-view.js) gives a physical keyboard to a hidden field: keys
go to the GUI as before, characters come from the field's `input` events, and its composition
events feed the two calls above.

## Other languages

What a player types shows only if a font has it. A font names others for the characters it lacks
([`Fallback`](window-types.md#how-values-are-written)); the shipped fonts use the system's. An edit box places its caret
and selection by the shaped glyphs, and on a right-to-left line Left moves forward and Right
back. Within a line of mixed directions the arrows move in the line's reading order.

## On-screen keyboards

A phone's keyboard does more than send keys. It reads the words around the caret, replaces a
word it corrected, offers the next word, and deletes by ranges; Android keyboards report most keys
as "unidentified". It works on a text field of the platform's own, so the host keeps a hidden one
in step with the focused box and passes the field's edits back:

| Call | When |
| --- | --- |
| `System::getTextInputState(state)` | After every frame, or whenever the GUI may have changed: the focused box's text, its selection and caret, and whether it is numeric, a password box or a box of lines. Copy it into the field. False when the focus is on no text: hide the keyboard |
| `System::replaceTextInput(start, end, text)` | Replace `[start, end)` with UTF-8 `text`. Use the pre-edit selection and edit operation to identify the range, especially for masked text. Expand both sides of a text diff to whole characters. If the box returns false, copy its state back into the field |
| `System::setTextInputSelection(anchor, caret)` | The field's caret or selection moved |
| `System::getTextInputAreas(areas)` | Where the boxes the user can type into are, with the kind of each and which one has the focus, followed by the parts of later windows that cover them. Test a tap against the last entry under it: a cover means no keyboard |
| `System::revealTextInput(visibleBottom)` | The keyboard came up and covers the screen below `visibleBottom`. Scroll panes around the focused box scroll its caret above that line. The call returns how far the caret is still covered: pan the view up by that much |

Offsets count UTF-16 units, as browsers, Android and iOS count them, and never split a character.
A password box gives one `*` per unit instead of its text; the field still takes edits by range.
The box takes from the field what it would take typed: no line breaks in a box of one line, only
digits in a numeric box, no more than `MaxLength` allows. An edit by range is an undo step as
typing is: letters typed one after another join, a corrected word is a step of its own.

Show the keyboard to suit the box: a number pad for a numeric box, no autocorrect in a password
box, a Return key that breaks the line in a box of lines and says "done" elsewhere. Pass Return
in a box of one line, Escape and Tab to the GUI as keys.

A browser opens the keyboard only for a field focused inside the handler of the tap itself, before
the GUI has seen the tap. The page therefore looks the point up in `getTextInputAreas` and focuses
its field at once. The [web playground](../web/assets/gamegui-view.js) does all of this for a
finger on the preview; a mouse and a keyboard work the canvas as before.

## Touch

A finger is sent as `event_touch`, or straight to `System::handleTouch(id, phase, x, y)`. `id`
tells the fingers apart, `phase` is `touch_began`, `touch_moved`, `touch_ended` or
`touch_cancelled`, and the position is in window pixels as the mouse position is. Send
`touch_cancelled` when the platform takes the finger away (a system gesture, a call coming in):
it clicks nothing.

The first finger down works the pointer. It presses what is under it as the left mouse button
does, and when it lifts the button comes up and the pointer leaves, so no window is left looking
hovered. A second finger does nothing while the first is down. Send either touch events or the
mouse events a platform makes up from touches, not both.

A finger that drags up or down over a [scroll pane](window-types.md#scrollpane) scrolls it:

- Until the finger has gone 8 units from where it went down (`System::setTouchSlop`) the pointer
  stays put, and a finger that lifts inside that distance is a tap.
- Past it, going up or down, the press is taken back: the button under the finger springs up and
  is not clicked, and the pane's content follows the finger. A finger going sideways drags the
  pointer as a mouse would.
- Lifted while it moves, the content coasts on and slows to a stop; a finger down stops it.
  `System::isTouchScrolling()` tells whether a pane is following a finger or coasting.

The coasting runs in `System::tick`, so keep ticking and drawing while `isTouchScrolling()` is
true. A slider's thumb, a scroll bar and an edit box keep the finger to themselves: the thumb is
dragged and the text selected, also inside a pane. A window being dragged to be dropped elsewhere
goes with the finger too.

A window of your own scrolls under a finger when it overrides `scrollsByTouch()` and
`onTouchScroll(dx, dy)`, and keeps a drag to itself when `dragsWithPointer()` returns true.

GLFW 3.4 reports no touches, so the `guitest` sample is fed them by `touch` lines in its replay
scripts. The web playground sends a finger on the preview as touch events.

## Gamepad

The library reads no gamepad. The host turns the pad into steps and two buttons and sends those:

| Call | Event | Send it when |
| --- | --- | --- |
| `System::handleNavigation(direction)` | `event_navigate \| event_key_down`, `navigate.code` = `nav_left`, `nav_right`, `nav_up` or `nav_down` | The D-pad is pressed or the stick is pushed one way. Send it again while it is held, at the rate you want the focus to move: the samples wait 0.4 s and then step eight times a second |
| `System::handleAction(nav_accept, down)` | `navigate.code` = `nav_accept` with `event_key_down` or `event_key_up` | The accept button goes down or up. Send both: a button is clicked when accept comes up |
| `System::handleAction(nav_cancel, down)` | `navigate.code` = `nav_cancel`, likewise | The cancel button goes down or up |

A step goes to the focused window first. A slider moves its thumb along its length, a list its
selection until it is at its last item, an open combo box moves in its list, a scroll pane with the
focus scrolls until it is at its end. A step the window has no use for moves the focus to the
nearest tab stop that way:

- Tab stops in the same round as Tab goes (the frame window the focus is in) are looked at, by
  where they are on the screen. Hidden and disabled windows are passed by.
- A window the focused one points at (their sides overlap across the direction) goes before one
  off to a side, however near. With none, the nearest one that way is taken.
- Up and down inside a scroll pane the windows in the pane come first, and the pane scrolls to
  show the one that took the focus. With no window further that way the pane scrolls a step.
- A window says where a step goes from it with the `FocusLeft`, `FocusRight`, `FocusUp` and
  `FocusDown` properties: the name of a window beside it, or a path from a window around both. Its
  own name keeps the focus on it.

At the edge nothing moves and the call returns false, as it does with no focused window. A game
gives the focus to its menu when it opens one, with `System::focusNext()` or
`setInputFocus(true)`; the samples do so on the first step. A step turns the focus mark on.

Accept works the focused window as the Space key does (a button is clicked, a check box ticked)
and opens a combo box or takes the item selected in its open list. Cancel is the Escape key. An
open context menu has the steps and both buttons. While a window has all the input
(`EnterExclusiveInputMode`: a key binder waiting for a key), steps and buttons do nothing and the
calls return false.

Arrow keys stay with the focused window and with a scroll pane around it. With
`System::setArrowKeyNavigation(true)` an arrow key the focused window has no use for moves the
focus as a step does, before the pane scrolls. A slider, a list and a scroll pane with the focus
then take the arrows as they take steps: an arrow across a slider, or past the end of a list or a
pane, moves the focus on. `System::focusToward(direction)` moves the focus
without asking the focused window, and `focusTarget(window, direction)` tells where a step would
go.

A control of your own takes steps by overriding `onNavigate(arrow)`, which gets the step as the
arrow key that points the same way, and the accept button with `onAccept(state)`.

The `guitest` sample steers with the first gamepad GLFW knows a mapping for (D-pad or left stick,
A to accept, B to cancel), and the web playground with a pad of the browser's standard mapping
while the preview has the keyboard. Replay scripts send `nav` lines.

## Shortcut keys

Controls ask the system for two modifiers by role:

| Role | Used for | Apple systems | Elsewhere |
| --- | --- | --- | --- |
| command | Select all, and other shortcuts | Command (`gui::WIN`) | Control (`gui::CONTROL`) |
| word | Moving and deleting by words | Option (`gui::MENU`) | Control (`gui::CONTROL`) |

The defaults follow the platform the library was compiled for. A host that knows better, such as a
browser page that runs on a Mac, calls `System::setShortcutKeys(command, word)`. Where the two
differ, the command key with Left or Right acts as Home or End, as it does in macOS text fields.

Control held together with Alt is neither: Windows and browsers report AltGr that way, and AltGr
types characters. A Polish `ą` (AltGr and A) is typed, and selects nothing.

## Double clicks

Windows reports a double click as its own message; GLFW, SDL and browsers report presses. For the
second kind call `System::setDoubleClickTime(seconds)`, 0.4 in the sample. The library then treats a
second press of the same button within that time and within 4 units of the first as a double click
too: the control gets `onMouseButton` and then `onMouseDouble`. A third press starts a new pair.
With the default of 0 only a `mouse_dbclick` event makes a double click.

An automation in lockstep (`Automation::setTimeMode(TimeMode::Lockstep)`, which
[DevTools](devtools.md#lockstep) sets for tests) sets the double-click time to 0, so two clicks a
step apart stay two clicks, and puts the old time back in real time. A double click then comes
from a click with count 2, which sends a `mouse_dbclick` for its second press.

## Clipboard

Copy, cut and paste go through `gui::clipboard`, two functions over UTF-8 text:

```cpp
struct MyClipboard : gui::clipboard
{
	std::string getText() override;                  // what a paste inserts
	void setText(const std::string& text) override;  // what a copy or a cut put there
};

system.setClipboard(std::make_shared<MyClipboard>());
```

A system that is given none keeps the copied text itself, so copy and paste still work between the
boxes of one GUI. The sample uses `glfwGetClipboardString` and `glfwSetClipboardString`, and leaves
the system clipboard alone while it replays a script.

Scripts have no access to the clipboard: a layout from an untrusted source could otherwise read
whatever the user last copied, or replace it with text of its own. Only the user's copy, cut and
paste keys reach it. A host that trusts its scripts can bind `System::setClipboardText` and
`Editbox::copy`, `cut` and `paste` itself.

In the browser the page owns the clipboard. The playground passes the text of the browser's `paste`
event to the engine, and writes what the GUI copies with `navigator.clipboard.writeText`, and only
right after a copy or cut key press in the preview.
