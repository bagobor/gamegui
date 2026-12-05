# DevTools protocol: the GameGUI domain

gamegui's DevTools server speaks a subset of the Chrome DevTools Protocol, and adds a domain of its
own, `GameGUI`, for test clients and agents. Chrome's frontend never calls it. This page lists its
methods. The examples come from the replies `tests/devtools_gamegui_test.cpp` receives, on the layout
`tests/data/automation/input.xml`. Each example comes from its own run, so one node id can name a
different window in each.

## Connecting

Start the sample with `--devtools`:

```sh
build/guitest --headless --renderer software --devtools 0
```

It prints `DevTools listening on ws://127.0.0.1:<port>/0`. Open a WebSocket at that address (port 0
picks a free port). With `--devtools-token <t>` the address is `ws://127.0.0.1:<port>/<t>/0`. A host
of its own makes a `gui::DevTools` for its `gui::System`, starts it, and calls `update()` once a
frame.

Each command is one text message, and each gets one reply with the same `id`:

```json
{"id":1000,"method":"GameGUI.query","params":{"selector":"Button"}}
{"id":1000,"result":{"nodeIds":[2]}}
```

A connection's commands run in the order it sent them. A command that asks for steps (an action in
lockstep, `step`) holds its reply, and the connection's later commands, until those steps ran.

## Conventions

**Units.** Boxes, points and offsets are GUI units from the top left of the screen, as the layouts
use them, whatever the host's window or pixel scale. A whole number comes as an integer.

**Node ids.** `query` hands them out. They are the DOM domain's node ids: an id stays with its window
until the window is destroyed, and is never given to another. Id 1 is the document above the root
window, and no GameGUI method takes it.

**Selectors.** `selector` params take the automation's selectors (`src/guilib/src/selector.h`),
matched over the whole GUI in document order:

| Form | Matches |
| --- | --- |
| `path:Root.Btn` | the window at that dotted path; it stands alone |
| `Button` | windows whose type is exactly `Button` |
| `#Ok` | windows named `Ok` |
| `[Text="OK"]`, `[Text*="O"]` | windows whose property has that text, or contains it |
| `:visible`, `:enabled`, `:focused` | shown, enabled, holding the focus |
| `:has-text("s")` | the `Text` property contains `s` |
| `A B`, `A > B` | `B` inside `A` at any depth, `B` a child of `A` |
| `:nth(n)` | the nth match, from 0; it comes last |

Simple parts join with no space: `Button#Ok:enabled`.

**Visible and enabled.** A window is visible when it and every window it is in are visible, and
enabled when it and every window it is in are enabled. A window's own `Visible` and `Enabled`
properties can read `1` while it is hidden or disabled with its panel.

**Key names.** `key`, `name` and `modifiers` take a letter or a digit, one of `RETURN BACK DELETE TAB
ESCAPE SPACE LEFT RIGHT UP DOWN HOME END PAGEUP PAGEDOWN SHIFT CONTROL ALT WIN`, `COMMAND` (the
modifier for shortcuts), `WORD` (the modifier that moves the caret by words), or a key code from 10
to 255. Letter case does not matter. `COMMAND` and `WORD` are the system's
(`System::setShortcutKeys`): by default Command and Option on Apple systems, Control elsewhere.

**Time.** In real time the GUI's clock follows the host. In lockstep (`setTimePolicy`) it moves only
by steps: each action that goes through runs one step, whatever it sends (the modifier keys around
a key, the move before a click), and `step` runs more. The action's reply goes out after its step
ran. A refused action runs none.

### Targets

`click`, `move` and `touch` take one target:

| Params | Target |
| --- | --- |
| `nodeId` | the node with that id |
| `selector` | the selector's first match |
| `x`, `y` | a point |

A node target is its box's middle, each half size rounded down, or `offset: {x, y}` from its top
left. Before the input goes out, the automation checks the node at that point and refuses it with
-32000:

| Message | Reason |
| --- | --- |
| `<path> is hidden` | it, or a window it is in, is hidden, or it is out of the root window's tree |
| `<path> is disabled` | it, or a window it is in, is disabled |
| `<path> ignores input` | it, or a window it is in, has `IgnoreInputEvents` set |
| `<path> is not under the point <x> <y>` | the offset is past its edge |
| `<path> is out of view` | a window it is in clips the point: a scroll pane, for one |
| `<path> is covered by <path>` | another window on top takes the point |

`force: true` skips the checks, as Playwright's `force` does: the input goes to the node's point and
the GUI does with it what it does with a host's. A forced target still needs its window, so a node
since destroyed is refused all the same, and one out of the root window's tree is refused with
`<path> is not in the root window's tree`. A point is never checked, and `force` changes nothing for
one.

`nodeId` is checked first, before anything is sent, forced or not.

### Errors

| Code | When | Message |
| --- | --- | --- |
| -32601 | no such method | `'GameGUI.foo' wasn't found` |
| -32602 | a param is missing, of the wrong type or out of range | `selector is missing`, `count must be from 1 to 2`, `force must be a boolean` |
| -32602 | params that do not go together | `nodeId and selector: give one of them` |
| -32602 | a selector that does not parse | `#(: column 2: expected a name after '#'` |
| -32000 | a node id never handed out | `no node with id 99999` |
| -32000 | a node since destroyed | `node 3 no longer exists` |
| -32000 | the document's id | `node 1 is the document, not a window` |
| -32000 | a selector that matches nothing | `#Nothing: matches nothing` |
| -32000 | the automation refused the action | see [Targets](#targets) and each method |
| -32000 | a wait ran out of frames | `timed out after 3 frames: Root.Btn: visible, enabled` |
| -32000 | a wait, while the host has attached another automation to the system | `this automation is not attached to its system` |
| -32000 | an action in lockstep, or a `step`, whose automation was detached before its steps ran | `the automation was detached from its system before the steps ran` |
| -32603 | a host's frame capture threw | what it threw, or `unknown exception` |

## Nodes

### query

Finds nodes by a selector.

| Param | Default | |
| --- | --- | --- |
| `selector` | required | |
| `all` | `false` | every match, or the first only |

Reply: `{nodeIds}`, in document order; `[]` when nothing matches.

Errors: -32602 for a selector that does not parse, with the parser's reason.

```json
{"id":1001,"method":"GameGUI.query","params":{"all":true,"selector":"Button"}}
{"id":1001,"result":{"nodeIds":[2,3]}}
```

### describe

A node's type, name, path, box and state, and the text of every property its class registers.

| Param | Default | |
| --- | --- | --- |
| `nodeId` | required | |

Reply: `{type, name, path, box: {x, y, width, height}, visible, enabled, focused, properties:
{<name>: <text>}}`. `focused` is true for the window with the system's focus.

Errors: the node errors.

```json
{"id":1000,"method":"GameGUI.describe","params":{"nodeId":2}}
{"id":1000,"result":{"box":{"height":28,"width":100,"x":30,"y":30},"enabled":true,"focused":false,"name":"Btn","path":"Root.Btn","properties":{"AcceptDrop":"0","AlwaysOnTop":"0","Backcolor":"1 1 1 1","Draggable":"0","Enabled":"1","FocusDown":"","FocusLeft":"","FocusRight":"","FocusUp":"","Font":"Default","Forecolor":"0.11 0.11 0.11 1","Formatting":"Centred","Gap":"0","Height":"auto","IgnoreInputEvents":"0","Layout":"none","LayoutIgnore":"0","Name":"Btn","Overflow":"clip","Padding":"0 0 0 0","Pos":"10 10","Size":"100 28","Spacing":"1","TabIndex":"0","TabStop":"1","Text":"Click","Transition":"0.15","Type":"Button","Visible":"1","Width":"auto"},"type":"Button","visible":true}}
```

### getTree

A subtree as one JSON object: a test's snapshot, or an agent's view of the screen.

| Param | Default | |
| --- | --- | --- |
| `selector` | `""` | the subtree's top: the selector's first match, or the root window for `""` |
| `depth` | `-1` | levels below the top; -1 for all, 0 for the top alone |
| `properties` | `false` | every property's text in each node |

Reply: the top node, `{nodeId, type, name, box, visible, enabled, text, properties, children}`.
`text` is there when the window's class has a `Text` property, and `properties` when asked for.
Every node has `children`, empty below the depth.

Errors: -32602 for a selector that does not parse; -32000 when it matches nothing.

```json
{"id":1000,"method":"GameGUI.getTree","params":{"depth":1,"selector":"#Root"}}
{"id":1000,"result":{"box":{"height":400,"width":560,"x":20,"y":20},"children":[
  {"box":{"height":28,"width":100,"x":30,"y":30},"children":[],"enabled":true,"name":"Btn","nodeId":3,"text":"Click","type":"Button","visible":true},
  {"box":{"height":20,"width":60,"x":140,"y":34},"children":[],"enabled":true,"name":"Clicks","nodeId":4,"text":"0","type":"Label","visible":true},
  {"box":{"height":20,"width":60,"x":210,"y":34},"children":[],"enabled":true,"name":"Doubles","nodeId":5,"text":"0","type":"Label","visible":true},
  {"box":{"height":24,"width":200,"x":30,"y":80},"children":[],"enabled":true,"name":"Edit","nodeId":6,"text":"","type":"Editbox","visible":true},
  {"box":{"height":18,"width":128,"x":30,"y":120},"children":[],"enabled":true,"name":"Check","nodeId":7,"text":"Check","type":"Checkbox","visible":true},
  {"box":{"height":150,"width":200,"x":320,"y":30},"children":[],"enabled":true,"name":"Pane","nodeId":8,"type":"ScrollPane","visible":true},
  {"box":{"height":48,"width":140,"x":20,"y":20},"children":[],"enabled":true,"name":"Cover","nodeId":9,"type":"FrameWindow","visible":false}
],"enabled":true,"name":"Root","nodeId":2,"type":"Panel","visible":true}}
```

### getProperty

A property's text, as a `PropertyList` shows it. Booleans read `0` and `1`.

| Param | Default | |
| --- | --- | --- |
| `nodeId` | required | |
| `name` | required | the property's name, in any letter case |

Reply: `{value}`.

Errors: the node errors; -32000 `<Type> has no property <name>`.

```json
{"id":1001,"method":"GameGUI.getProperty","params":{"name":"pos","nodeId":2}}
{"id":1001,"result":{"value":"120 14"}}
```

### setProperty

Sets a property from text, as a `PropertyList` edit does. Connections that hold the node in their
DOM tree get `DOM.attributeModified`, and those that enabled CSS get `CSS.styleSheetChanged`.

| Param | Default | |
| --- | --- | --- |
| `nodeId` | required | |
| `name` | required | the property's name, in any letter case |
| `value` | required | text; a JSON number or boolean is refused |

Reply: `{value}`, the property's text once set, as the property gives it back.

Errors: the node errors, and -32000:

| Message | Reason |
| --- | --- |
| `<Type> has no property <name>` | |
| `<name> is read-only: it stays "<text>"` | |
| `<name> does not take "<value>": it stays "<text>"` | the property refused the text |

```json
{"id":1002,"method":"GameGUI.setProperty","params":{"name":"Transition","nodeId":2,"value":"0.50"}}
{"id":1002,"result":{"value":"0.5"}}
```

## Actions

Each action replies `{}` once its input went out (in lockstep, once its step ran), or -32000 with
the automation's reason. In lockstep, an action whose automation the host detached
(`System::attachAutomation` with another) before its step ran replies -32000 `the automation was
detached from its system before the steps ran`.

### click

Moves the pointer to the target and clicks there.

| Param | Default | |
| --- | --- | --- |
| `nodeId`, `selector`, or `x` and `y` | required | the [target](#targets) |
| `offset` | the node's middle | `{x, y}` from the node's top left |
| `button` | `"left"` | `left`, `middle` or `right` |
| `count` | `1` | `2` is a double click: press, release, double-click press, release |
| `force` | `false` | skip the checks |

Errors: the target's.

```json
{"id":1005,"method":"GameGUI.click","params":{"offset":{"x":200,"y":2},"selector":"#Btn"}}
{"error":{"code":-32000,"message":"Root.Btn is not under the point 230 32"},"id":1005}
```

### move

Moves the pointer to the target.

| Param | Default | |
| --- | --- | --- |
| `nodeId`, `selector`, or `x` and `y` | required | the [target](#targets) |
| `offset` | the node's middle | `{x, y}` from the node's top left |
| `force` | `false` | skip the checks |

Errors: the target's.

```json
{"id":1003,"method":"GameGUI.move","params":{"force":true,"selector":"#Cover"}}
{"id":1003,"result":{}}
```

### press

Presses and releases a key in the window with the focus, the modifiers held down around it. The
modifiers go up after the key, also when it is refused. A modifier the client already holds (an
`Input.dispatchKeyEvent` key down) stays down.

| Param | Default | |
| --- | --- | --- |
| `key` | required | a [key name](#conventions) |
| `modifiers` | `[]` | names of modifier keys: `Shift`, `Control`, `Alt`, `Win`, `Command`, `Word` |

Errors: -32602 for a name that is no key, or a modifier that is no modifier key.

```json
{"id":1001,"method":"GameGUI.press","params":{"key":"LEFT","modifiers":["Shift"]}}
{"id":1001,"result":{}}
```

### type

Types text into the window with the focus, one character at a time.

| Param | Default | |
| --- | --- | --- |
| `text` | required | |

Errors: -32602 for a `text` that is missing or not a string.

```json
{"id":1000,"method":"GameGUI.type","params":{"text":"héllo"}}
{"id":1000,"result":{}}
```

### key

Presses and releases one key, with no modifiers and no text: `BACK` deletes, a digit's key types
nothing.

| Param | Default | |
| --- | --- | --- |
| `name` | required | a [key name](#conventions) |

Errors: -32602 for a name that is no key.

```json
{"id":1003,"method":"GameGUI.key","params":{"name":"Backspace"}}
{"error":{"code":-32602,"message":"name \"Backspace\" is no key: give a letter, a digit, a name such as RETURN, BACK or LEFT, or a key code from 10 to 255"},"id":1003}
```

### touch

A finger going down, moving, lifting or taken away. The system follows one finger: the first one
down works the pointer, and a tap (down and up on a button) clicks it.

| Param | Default | |
| --- | --- | --- |
| `id` | required | the finger, 0 or above |
| `phase` | required | `down`, `move`, `up` or `cancel` (taken away, no click) |
| `nodeId`, `selector`, or `x` and `y` | required | the [target](#targets) |
| `offset` | the node's middle | `{x, y}` from the node's top left |
| `force` | `false` | skip the checks |

Only `down` is checked: a finger already down moves, lifts or is taken away at the target's point
whatever became of the node. The fingers a connection leaves down are taken away when it closes.
To lift a finger whose node was destroyed, give a point.

Errors: the target's.

```json
{"id":1002,"method":"GameGUI.touch","params":{"id":1,"phase":"down","x":80,"y":44}}
{"id":1002,"result":{}}
```

### navigate

A pad's step one way, or its accept or cancel button pressed and released.

| Param | Default | |
| --- | --- | --- |
| `direction` | required | `left`, `right`, `up`, `down`, `accept` or `cancel` |

Errors: -32602 for a `direction` that is missing or not in that list.

```json
{"id":1000,"method":"GameGUI.navigate","params":{"direction":"accept"}}
{"id":1000,"result":{}}
```

### focus

Gives the focus to a node (`System::queryInputFocus`).

| Param | Default | |
| --- | --- | --- |
| `nodeId` or `selector` | required | |

Errors: the node errors, and -32000:

| Message | Reason |
| --- | --- |
| `<path> is hidden` | it, or a window it is in, is hidden, or it is out of the root window's tree |
| `<path> is disabled` | it, or a window it is in, is disabled |
| `<path> did not take the focus` | a handler gave the focus to another window |

```json
{"id":1003,"method":"GameGUI.focus","params":{"selector":"#Edit"}}
{"error":{"code":-32000,"message":"Root.Edit is disabled"},"id":1003}
```

## Waits

A wait checks its condition after each tick of the GUI, for up to `timeoutFrames` ticks, and
replies `{}` once the condition holds. When the frames run out it replies -32000 `timed out after
<n> frames: <state>`, with the state it saw last. In lockstep a pending wait runs one step a
frame, so the GUI moves while the client waits.

Each check runs the selector again: a window destroyed during the wait is not matched, and a new
one that matches is. The state reads `<path>: visible, enabled` (with `, focused`, and with
`, <Property> = "<text>"` for a property wait), `<selector>: matches nothing`, or `<selector>: no
longer exists` once a window it matched is gone.

### waitFor

| Param | Default | |
| --- | --- | --- |
| `selector` | required unless `lua` | the window: the selector's first match |
| `state` | `"attached"` | `attached`, `detached`, `visible`, `hidden`, `enabled`, `disabled` or `focused` |
| `property` | | a property's name, in any letter case; needs `equals`, and takes no `state` |
| `equals` | | the text the property must have |
| `lua` | | a Luau expression; takes no `selector`, `state`, `property` or `equals` |
| `timeoutFrames` | `600` | 1 or more |

`hidden` holds when nothing matches, too. A `lua` wait evaluates the expression at each check as
the console does (`ScriptSystem::Evaluate`, with the `gui` global), and holds when the value is
neither `nil` nor `false`. Each check may run 0.1 s at most. An expression that fails, or runs
longer, ends the wait at once with -32000 `the expression failed: <lua>: <error>`.

Errors: -32602 for params that do not go together, or a selector that does not parse; -32000 for a
timeout or a failed expression, and -32000 `this automation is not attached to its system` when the
host has attached another automation to its system (`System::attachAutomation`).

```json
{"id":1002,"method":"GameGUI.waitFor","params":{"equals":"9","property":"Text","selector":"#Clicks","timeoutFrames":2}}
{"error":{"code":-32000,"message":"timed out after 2 frames: Root.Clicks: visible, enabled, Text = \"0\""},"id":1002}
```

### waitForIdle

Waits until nothing on the screen moves by itself: no window's change of look is showing, no
window fades between enabled and disabled, no touch scroll coasts, no layout waits. A tooltip still
to show and a caret's blink do not count. Some looks start to change in the first frame drawn
after the change, so the wait holds only once the host has drawn a frame since it began. For a host
that had drawn none when the wait began, a tick is enough.

| Param | Default | |
| --- | --- | --- |
| `timeoutFrames` | `600` | 1 or more |

Errors: -32000 for a timeout, whose state names what still moves, as in `<path> is transitioning`;
-32000 `this automation is not attached to its system` when the host has attached another
automation to its system, as for `waitFor`.

```json
{"id":1001,"method":"GameGUI.waitForIdle","params":{"timeoutFrames":2}}
{"error":{"code":-32000,"message":"timed out after 2 frames: no frame drawn since the wait began"},"id":1001}
```

## Time

### setTimePolicy

| Param | Default | |
| --- | --- | --- |
| `mode` | required | `real` or `lockstep` |
| `step` | `0.0166667` (1/60 s) | lockstep's step in seconds, from 0.0001 to 60 |

Lockstep turns the double-click timer off, so two clicks a step apart stay two clicks; real time
puts it back. Lockstep a connection asked for ends when it closes, unless the host set lockstep
before.

Reply: `{}`.

Errors: -32602 for a `mode` that is missing or not `real` or `lockstep`, or a `step` out of its
range.

```json
{"id":1001,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep","step":0.02}}
{"id":1001,"result":{}}
```

### step

Runs frames more steps, one in each host frame, and replies once they ran. The connection's next
commands wait for them too. In real time it counts host frames.

| Param | Default | |
| --- | --- | --- |
| `frames` | required | 0 or more |

Reply: `{}`, once the steps ran.

Errors: -32602 for `frames` missing, not an integer, or out of range; -32000 `the automation is
detached from its system: no steps run` when the host gave its system another automation
(`System::attachAutomation`), as no step would run; -32000 `the automation was detached from its
system before the steps ran` when the host does so after the step was asked for and before its
frames ran.

```json
{"id":1001,"method":"GameGUI.step","params":{"frames":3}}
{"id":1001,"result":{}}
```

The reply comes after the third host frame. A `describe` sent after `step {frames: 5}` gets
its reply after the fifth, behind the step's.

## Screenshots and exit

### screenshot

The next frame the host draws in full, as a PNG. The highlight of `Overlay.highlightNode` never
shows in it.

| Param | Default | |
| --- | --- | --- |
| `nodeId` | | cut the frame to the node's box |

Reply: `{data, width, height}`: the PNG in base64, and its size in pixels. A node's box is cut at
the renderer's pixel scale read when the frame comes, so a 20 x 20 box at scale 2 gives 40 x 40
pixels. The part of the box off the frame is left out.

Errors: the node errors, and -32000:

| Message | Reason |
| --- | --- |
| `<path> has no width or height: nothing to capture` | the node's box is empty |
| `the clip holds no pixel of the <w>x<h> frame` | the node's box is off the frame |
| `this host cannot capture frames` | the host set no frame capture |
| `the host could not read the frame back` | |
| `the host dropped the frame` | the host let go of the capture without an answer |

A capture hook that throws is -32603 with what it threw, or `unknown exception` for something that
is no `std::exception`.

```json
{"id":1000,"method":"GameGUI.screenshot","params":{}}
{"id":1000,"result":{"data":"iVBORw0KGgoAAAANSUhEUgAAAAQAAAADCAYAAAC09K7GAAAAAXNSR0IArs4c6QAAABpJREFUCJljZGBI+c/IwMAAwywMjAwoAEMAAENwAXJsvoGZAAAAAElFTkSuQmCC","height":3,"width":4}}
```

The test's host hands back a 4 x 3 frame.

### exit

Asks the host to quit. The reply goes out first; the host reads the code through
`DevTools::exitRequested` and decides when to stop. `guitest` ends the frame it is in and exits
with the code. A host that destroys its `gui::DevTools` right away loses no reply: the server
writes what it was sent before it closes, for 1 s at most.

| Param | Default | |
| --- | --- | --- |
| `code` | `0` | the exit code, from 0 to 255 |

Reply: `{}`.

Errors: -32602 for a code that is not an integer from 0 to 255.

```json
{"id":1000,"method":"GameGUI.exit","params":{"code":3}}
{"id":1000,"result":{}}
```
