# Roadmap: closing the gaps against Godot's GUI

Date: 2026-12-03. Base: master `f0f673a3`.

The comparison with Godot's `Control` system found gaps in text input, keyboard and gamepad
navigation, widget breadth, layout, styling, localisation and accessibility. This roadmap orders
the work so that the smallest changes to controls the library already has come first. Each step is
one pull request unless it says otherwise.

Sizes: **S** is under about 200 lines of library code, **M** is several hundred lines or a new host
interface, **L** is more than one pull request.

Every step ends the same way: lines in `bin/data/guitest/controls.script` that drive the new
behaviour, a check in `tests/controls_test.cpp` or `tests/script_test.cpp`, the property in
`docs/window-types.md` and `web/playground/schema.json`, and a README picture when the change is
visible.

## Status

Phases 1 and 2 are done on branch `feat/controls-input`, one commit per step. Phases 3 and 4 are
not started. The table under "What the source says today" describes master before this branch.

| Step | Commit | Differs from the plan below |
| --- | --- | --- |
| 1 Edit box selection and word movement | `31627ca2` | |
| 2 Clipboard | `2f0da200` | Scripts get no access to the clipboard: a layout from an untrusted source must neither read what the user copied nor replace it |
| 3 Placeholder and ellipsis | `809328b9` | |
| 4 Disabled state | `ace3522a` | A disabled window disables all that is in it |
| 5 Keyboard on the remaining controls | `2293bc47` | |
| 6 Focus mark | `d93c9823` | |
| 7 Tab order | `7ae74e7e` | |
| 8 Markup bold and italic | `dc0c8a70` | Styled faces are separate fonts made by the library (`<name>#bold`), not Skribidi family members. The `.font` files name the DejaVu Sans Bold that already ships; italic is synthesised |
| 9 Undo, input methods, multi-line | `5da3f35b` | The edit box stays hand written. `skb_editor` has no password mask, lays text out through its own rich layout beside `Font::drawText`, and cannot use the shaper's fallback fonts. The multi-line box scrolls itself; `base\textbox.xml` adds a scroll bar, not a scroll pane |
| 10 Touch | `85e14acb` | Scroll panes scroll by drag, and the lists inside them with them. A multi-line edit box keeps the finger to select text |
| 11 Gamepad navigation | `672e60fd` | Adds `System::setArrowKeyNavigation`, off by default, and scrolls a tab stop into sight when Tab or a step reaches it in a scroll pane |

Not covered by an automated check: a real input method, a real touch screen and a real gamepad.
GLFW 3.4 reports no composed text and no touches, so `guitest` gets both from replay lines only;
the gamepad polling in `guitest` and in the web playground was written against the GLFW and
browser documentation and not run with a pad.

## What the source says today

| Gap | State on master | Where |
| --- | --- | --- |
| Edit box keys | Left, Right, Home, End, Delete, Backspace, Return. Each key press clears the selection. No Shift selection, word jumps, select all, or double-click word select | `editbox.cpp:218` |
| Clipboard | No host interface, no copy, cut or paste | `system.h` has only `log` and `filesystem` |
| Undo, IME, multi-line | None. The pinned Skribidi ships `skb_editor.h` with undo, IME composition, selection rules per platform and wrapped layouts; the library does not use it | `editbox.cpp`, `_deps/skribidi-src/include/skribidi/skb_editor.h` |
| Disabled controls | `Enabled=false` only stops the window from taking the focus. The mouse still reaches it and nothing draws differently. `Button` parses a `Disabled` state that nothing sets | `system.cpp:582`, `button.cpp:237` |
| Keyboard focus mark | Edit box, combo box and key binder have a `<Focused>` image. Button, check box, slider and lists show nothing | skin XML |
| Keyboard on controls | Button and check box take Space and Enter. Slider, scroll bar, scroll pane, list box, categorized list, combo box and menu take none | `slider.cpp`, `list.cpp`, `combobox.cpp`, `menu.cpp` |
| Tab order | Tab walks the siblings of the focused window and wraps. It does not enter or leave a container | `system.cpp:638` |
| Markup bold and italic | `[b]` and `[i]` set `isBold` and `isItalic` on the chunk; the renderer ignores both. Markup text wraps a little past its right edge | `ActiveText.cpp:233`, `markuptext.cpp` |
| Text overflow | A label that does not fit is clipped; no ellipsis | `label.cpp` |
| Placeholder text | None | `editbox.cpp` |
| Gamepad, touch | None (issue #30 covers gamepad) | `system.h:279` input API |
| Widgets | No radio button, spin box, tab control, tree | `factory.cpp` |
| Layout | Rows and columns. Clay v0.14 has no wrap and no grid | `layout.cpp` |
| Styles, animation | State transitions only. Issues #31 and #33; design draft in worktree `gamegui-styles-wt` awaits approval | |
| Localisation | None (issue #2 lists localisation lists as not started) | |
| Accessibility | None | |

## Phase 1: small fixes to existing controls

Ordered by size. Steps 1 to 6 do not depend on each other.

### 1. Edit box: keyboard selection and word movement (S)

- Shift with Left, Right, Home, End extends the selection from an anchor. Without Shift the
  selection clears, as now.
- Ctrl+Left and Ctrl+Right (Alt on macOS) jump by word, using libunibreak's word breaks; the
  library already links it for grapheme clusters.
- Ctrl+A (Cmd+A on macOS) selects all. A double click selects the word under the cursor.
- The host tells the library which modifier is the command key: one setter on `System`, default by
  platform.
- Done when the replay script selects, extends and replaces text by keyboard alone, and the
  password box still shows one mask per character.

### 2. Clipboard (S)

- New host interface `clipboard` beside `filesystem` in `system.h`: `getText()` and
  `setText(utf8)`. With no host object the library keeps an in-process buffer, so copy and paste
  still work inside one GUI and in tests.
- Edit box: Ctrl/Cmd+C, X, V. Paste goes through the numeric check and `MaxLength` and replaces
  the selection. A password box does not copy or cut. A read-only box copies only.
- `guitest` implements it with `glfwGetClipboardString` and `glfwSetClipboardString`. The web
  playground keeps the in-process buffer.
- Script: `gui.clipboard` read and write, behind the sandbox's existing rules.

### 3. Placeholder text and label ellipsis (S)

- `Editbox`: `Placeholder` text drawn in the scheme's muted text colour while the box is empty.
- `Label`: `Overflow` = `clip` (today's behaviour, the default) or `ellipsis`. One-line labels cut
  at a grapheme cluster and append U+2026; word-wrapped labels put it on the last line that fits.
- The full text is available to the tooltip, so a script can show it on hover.

### 4. Disabled state (S to M)

- A window with `Enabled=false`, or with a disabled ancestor, takes no mouse, wheel or keyboard
  input and no focus. Hit testing stops at it, so clicks do not fall through to what lies behind.
- `visualState()` (from the state transitions work) reports `Disabled`, so the change animates
  like the other states.
- Material skin: content at 38% and container at 12% of the on-surface colour, the Material 3
  tokens. Classic skin: the existing images drawn at half alpha unless the skin names a
  `Disabled` image.
- Covers Button, ImageButton, Checkbox, Editbox, Combobox, Slider, ScrollBar, ListBox, Menu items.

### 5. Keyboard on the remaining controls (M, can split per control)

- Slider: arrows step, Page Up and Page Down step by a tenth, Home and End jump. Mouse wheel too.
- ScrollBar and ScrollPane: arrows, Page Up, Page Down, Home, End when focused.
- ListBox and CategorizedList: Up, Down, Home, End, Page Up, Page Down move the selection and
  scroll it into view; Enter raises the same event as a double click; Left and Right fold a
  category.
- Combobox: Down opens the list, Up and Down move, Enter accepts, Escape closes and restores.
- Menu: Up and Down move the highlight, Enter clicks, Escape closes.
- These controls become tab stops by default in their templates.

### 6. Keyboard focus mark (S)

- The system records whether the focus last moved by keyboard or by mouse. A control draws its
  focus mark only after a keyboard move, as browsers do with `:focus-visible`.
- Material skin: a 3 thick primary outline as a distance field layer on Button, Checkbox, Slider
  handle, ListBox, Combobox. Classic skin: a dotted rectangle image.
- Depends on step 5 for the controls that cannot take focus today.

### 7. Tab order across containers (S)

- Tab walks the tab stops of the whole tree in document order, inside the top-most frame window
  or modal window that holds the focus, and wraps there. Hidden and disabled windows are skipped.
- Optional `TabIndex` overrides document order among siblings.
- This is the base that gamepad navigation (step 11) builds on.

### 8. Markup: bold, italic, and the wrap bug (M)

- `.font` files gain `Bold`, `Italic` and `BoldItalic` face attributes. The shaper registers them
  with Skribidi under the same family with `SKB_WEIGHT_BOLD` and `SKB_STYLE_ITALIC`, and markup
  chunks ask for the face by weight and style.
- With no face given, the font synthesises one: `FT_Outline_Embolden` for bold, a 12° shear for
  italic.
- Fix the wrap that runs past the right edge in the same pull request, since both touch chunk
  measuring.
- The sample ships DejaVu Sans only. Bold and Oblique faces of DejaVu are in the same upstream
  release; adding two font files to `bin/data/font` is a choice for the owner.

## Phase 2: input the controls cannot reach today

### 9. Edit box on `skb_editor`: undo, IME, multi-line (L)

The pinned Skribidi already has an editor model with undo and redo, IME composition text,
per-platform caret rules, and wrapped layouts. Writing undo and IME by hand in `editbox.cpp` would
duplicate it.

- 9a. Port `Editbox` onto `skb_editor` with no change in behaviour. The replay lines from steps 1
  and 2 and the grapheme tests from PR 42 guard the port. Password masking, the numeric check and
  `MaxLength` stay in `Editbox`, applied to each change before it reaches the editor.
- 9b. Undo and redo: Ctrl/Cmd+Z, Shift+Z, Ctrl+Y.
- 9c. IME: `System::handleComposition(text, caret)`, `handleCompositionEnd()`, and
  `getTextInputRect()` so the host can place the candidate window. GLFW 3.4 has no preedit
  callback, so `guitest` needs a platform shim or a newer GLFW; check before starting.
- 9d. `MultiLine` on `Editbox`: Enter inserts a line, Up and Down move the caret, the box scrolls
  vertically. A separate `TextBox` template wraps it in a scroll pane.

Risk: PR 42 took nine review rounds to get surrogate pairs, clusters and the password mask right.
The port must keep those tests green before 9b starts.

### 10. Touch (M)

- `System::handleTouch(id, phase, x, y)`. The first touch drives the existing mouse path.
- ScrollPane and lists scroll by drag with inertia; a drag past a threshold cancels the press on
  the control under the finger.

### 11. Directional and gamepad navigation (M, issue #30)

- `System::handleNavigation(direction)` and `handleAction(accept | cancel)`. The host maps a
  D-pad, a stick or arrow keys to them.
- The next window is the nearest tab stop in that direction by geometry, inside the same scope as
  step 7. `FocusUp`, `FocusDown`, `FocusLeft`, `FocusRight` name a window to override it.
- Accept sends what Space sends today; cancel sends Escape.
- Needs steps 5, 6 and 7.

## Phase 3: new controls and layouts

| Step | Control | Size | Built from |
| --- | --- | --- | --- |
| 12 | RadioButton with a `Group` name | S | Checkbox |
| 13 | SpinBox | S | numeric Editbox and two ImageButtons |
| 14 | TabControl | M | a row layout of buttons and one visible Panel |
| 15 | Wrap layout (`Layout=wrap`) | M | own pass over a row layout's children; Clay v0.14 has no wrap |
| 16 | Grid layout (`Layout=grid`, `Columns`) | M | rows that share column widths |
| 17 | Tree | L | CategorizedList generalised to any depth, with step 5's keys |

Colour picker, file dialog and graph view stay out: a game that needs one builds it from these
parts, and a file dialog needs a directory listing the `filesystem` interface does not have.

## Phase 4: systems

- **18. Styles and property animation (L, issues #31 and #33).** The design draft in
  `gamegui-styles-wt` waits for approval. Steps 4 and 6 report their looks through
  `visualState()`, so the style cascade picks up `Disabled` and keyboard focus without rework.
- **19. Localisation (M).** A string table per locale; `Text="@key"` in XML and `gui.tr(key)` in
  script. Changing the locale resolves every bound text again and runs the layouts. Row layouts
  and `Align` mirror for right-to-left locales. Closes the localisation part of issue #2.
- **20. Accessibility (L).** AccessKit's C API: the window tree mapped to roles, names, values
  and actions. Needs the focus model from steps 5 to 7 and the disabled state from step 4. Last,
  because the host must own a native window handle and three platform adapters.

Data binding (issue #32) is not in this list: Godot has none, so it is not a gap against it.

## Open choices

1. Step 8 font files: ship DejaVu Sans Bold and Oblique in `bin/data/font`, or rely on synthesised
   faces in the sample.
2. Step 9: port to `skb_editor` (recommended) or grow the hand-written edit box. The second keeps
   the code the reviews hardened but repeats work Skribidi has done.
3. Step 4: whether a disabled parent disables its children by inheritance (recommended, as Qt
   does) or only itself.
