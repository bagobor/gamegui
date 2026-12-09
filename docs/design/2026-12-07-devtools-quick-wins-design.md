# DevTools quick wins: forced states, expandable Console values, screencast

Approved 2026-12-07. Builds on the DevTools server (docs/devtools.md) and on PR 67
(fix/devtools-console), which this branch first stacked on; #67 is merged and the branch now
builds on master.

## Why

Chrome DevTools against gamegui covers Elements, Styles, the Console and screenshots. Three gaps
cost the most in daily use:

- You can't see a hover or pressed style without holding the mouse over the control.
- The Console prints a table or a window as one line of text, so you can't look inside it.
- The frontend's left pane stays blank: you can't see the GUI from DevTools, and a headless guitest
  has no view at all.

## Goals

1. **Forced states.** The Styles pane's ":hov" box forces window states. Each window gets a
   forced set of states, kept apart from the bits the controls own. The style engine matches
   against the real states plus the forced ones, and the controls' own logic never sees them.
   - Mapping: `hover` → Hovered, `active` → Pressed, `focus` and `focus-visible` → Focused,
     `checked` → Checked, `disabled` → Disabled. Other names are ignored.
   - A frontend that disconnects drops the states it forced.
2. **Expandable Console values.** `Runtime.evaluate` returns a handle (objectId) for a table,
   a window or other userdata, with a short preview such as `{a: 1, b: 2}`.
   - `Runtime.getProperties` lists a table's keys and values, or a window's properties and
     children.
   - The server frees handles on `Runtime.releaseObject`, on `Runtime.releaseObjectGroup` and
     when the frontend disconnects.
   - ScriptSystem gets a small API to keep a value and list its fields.
3. **Screencast.** `Page.startScreencast` makes the left pane show the running GUI. Input from
   the pane already reaches the GUI through the Input domain.
   - A frame goes out only when the GUI changed since the last one and the frontend
     acknowledged the previous frame. An idle GUI costs no readback.
   - Frames are PNG, downscaled to the size the frontend asks for, and encoded off the main
     thread.
   - Frames include the Elements highlight, unlike screenshots.

## Non-goals

- Console autocomplete after `obj.`: the frontend gets the names by running a JavaScript
  function in the page (`Runtime.callFunctionOn`), and Luau can't run it.
- Matched style rules in the Styles pane (`matchedCSSRules` stays empty, as today).
- JPEG frames: that would add a dependency (AGENTS.md: no new dependencies unless the task
  needs one).
- Touch emulation from the screencast (`Input.emulateTouchFromMouseEvent`).

## Anti-goals

- A frame readback every vsync while nothing on screen changes.
- A frontend that never releases its handles growing the Lua registry without bound.
- Forced states leaking into control behaviour, such as a forced `pressed` firing a click.

## Approaches considered

- **Forced states.** One option was to set the real state bits. The controls reset those on
  their next change, so the forced state would vanish on the next mouse move. Chosen: a
  separate forced mask that only the style engine reads.
- **Value handles.** One option was to re-evaluate the expression on each expand. That runs
  side effects again and breaks for values with no path. Chosen: Lua registry references,
  grouped by objectGroup. Windows are addressed by their DOM node id, so they need no
  reference.
- **Frame source.** Chrome's own screencast uses JPEG. Chosen: PNG through the existing libpng
  encoder, with downscaling, change gating and ack flow control to keep the cost down.

## Left to the builder

- Exact preview formatting, the downscale filter, and where the encode thread lives, within
  the plan's interfaces.
