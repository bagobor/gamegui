// A canvas that shows a gamegui layout. The library itself, compiled to
// WebAssembly, runs in a worker (gamegui-worker.js) and draws each frame on
// the CPU; this file copies the pixels to the canvas and passes the input on.
//
//   const view = await GameGuiView.create(canvas, { engine: "engine/" });
//   view.setFile("playground/layout.xml", xml);
//   const { ok } = await view.load("playground/layout.xml");

const KEYS_LEFT_TO_THE_PAGE = new Set(["F5", "F11", "F12"]);
// Shortcuts the GUI takes while the preview has the keyboard: editing and
// moving in a text box. Every other one stays the browser's. Paste is not
// here: the browser's paste event brings the text.
const SHORTCUTS_FOR_THE_GUI = new Set(["a", "c", "x", "z", "y", "insert",
	"arrowleft", "arrowright", "arrowup", "arrowdown", "home", "end", "backspace", "delete"]);
const MODIFIERS = new Set(["Shift", "Control", "Alt", "Meta"]);

// What a question gets when the engine has stopped or was started again.
const NO_ANSWER = Object.freeze({ ok: false, errors: 1, text: "", has: false, stopped: true });

/// The key as the engine names it: a Windows virtual-key code, which is what
/// keyCode holds, but for the right Command key, which reports the code of
/// the menu key.
function keyCodeOf(e) {
	return e.key === "Meta" ? 91 : e.keyCode;
}

const graphemes = typeof Intl.Segmenter === "function" ? new Intl.Segmenter() : null;

// The engine widens a deletion to whole graphemes. Keep the matching parts
// of the replacement too, including a shared base letter or emoji modifier.
function editRange(before, now, password, selection, caret) {
	const most = Math.min(before.length, now.length);
	let head = 0;
	while (head < most && now[head] === before[head])
		++head;
	// In a masked field several positions can produce the same diff.
	// Keep the edit around the original selection and the resulting caret.
	if (password) {
		const inserted = Math.max(now.length - before.length, 0);
		head = Math.min(head, selection?.start ?? Math.max(0, caret - inserted), caret);
	}
	let tail = 0;
	while (tail < most - head && now[now.length - 1 - tail] === before[before.length - 1 - tail])
		++tail;

	if (password) {
		tail = Math.min(tail, before.length - (selection?.end ?? 0), now.length - caret);
	} else if (/[^\x00-\x7f]/.test(before) || /[^\x00-\x7f]/.test(now)) {
		if (!graphemes)
			return { start: 0, end: before.length, text: now };
		const oldChars = graphemes.segment(before);
		const newChars = graphemes.segment(now);
		const boundary = (chars, pos) => !pos || (chars.containing(pos)?.index ?? pos) === pos;
		while (head && (!boundary(oldChars, head) || !boundary(newChars, head)))
			--head;
		while (tail && (!boundary(oldChars, before.length - tail) || !boundary(newChars, now.length - tail)))
			--tail;
	}
	return { start: head, end: before.length - tail, text: now.slice(head, now.length - tail) };
}

export class GameGuiView {
	/// options.engine: URL of the directory with playground.js/.wasm/.data.
	/// options.onLog(level, text): GUI log lines (3 and up are errors).
	/// options.onStopped(text): the engine crashed; restart() starts another.
	/// options.maxScale: cap on buffer pixels per CSS pixel (default 2).
	/// Rejects if the engine cannot start: its files are missing, or the
	/// browser lacks what the WebAssembly module needs.
	static async create(canvas, options = {}) {
		const view = new GameGuiView(canvas, options);
		await view.boot();
		view.start();
		return view;
	}

	constructor(canvas, options) {
		this.canvas = canvas;
		this.context = canvas.getContext("2d");
		this.onLog = options.onLog || null;
		this.onStopped = options.onStopped || null;
		this.maxScale = options.maxScale || 2;
		this.width = 0;
		this.height = 0;
		this.scale = 0;
		this.lastTime = 0;
		this.lastInput = 0;
		this.frameMs = 0;
		this.frames = 0;
		this.visible = true;
		this.hovered = false;
		this.padWay = -1;		// the direction a gamepad holds: 0 left, 1 right, 2 up, 3 down
		this.padRepeat = 0;		// seconds until a held direction steps again
		this.padDown = {};		// accept (4) and cancel (5) as last sent
		this.skipped = 0;
		this.waiting = false;	// a frame was asked for and has not come back
		this.asked = 0;			// when it was asked for
		this.spare = null;		// the last frame's buffer, on its way back
		this.replies = new Map();
		this.nextId = 1;
		this.frameWaiters = [];

		// Phone keyboards need a real field focused in the tap handler: a
		// hidden field over the caret mirrors the box and sends edits back.
		this.textState = null;	// the engine's last word on its text boxes
		this.field = null;		// the hidden field, while it has the keyboard
		this.fieldKind = "";
		this.fieldValue = "";	// the field's text as the engine has it
		this.fieldSent = 0;		// the last edit sent from the field
		this.composing = false;	// an input method composes in the field
		this.fieldPending = false;	// the field waits for its box's text
		this.tap = null;		// where the finger that may tap went down

		// A canvas takes no input method: while a box has the focus, a
		// second hidden field has the physical keyboard.
		this.keys = null;
		this.pointer = "mouse";	// what last pressed on the preview

		this.engine = new URL(options.engine || "engine/", location.href).href;
		this.files = new Map();  // what setFile() holds, for an engine started again
		this.stopped = false;
		this.booting = null;     // { resolve, reject } while the engine starts
		this.spawn();
	}

	spawn() {
		const worker = new Worker(new URL("gamegui-worker.js", import.meta.url));
		// a worker that was replaced may still have messages on their way
		worker.onmessage = (e) => {
			if (worker === this.worker)
				this.receive(e.data);
		};
		worker.onerror = (e) => {
			if (worker === this.worker)
				this.bootFailed(e.message || "The engine did not start");
		};
		this.worker = worker;
	}

	/// Starts the engine in the worker; settles when it is ready or has failed.
	boot() {
		return new Promise((resolve, reject) => {
			this.booting = { resolve, reject };
			this.send({ op: "start", engine: this.engine });
		});
	}

	bootFailed(text) {
		if (!this.booting)
			return false;
		const { reject } = this.booting;
		this.booting = null;
		this.stopped = true;
		reject(new Error(text));
		return true;
	}

	/// Starts the engine again after it stopped, or hung in a script that
	/// never returns. The files set earlier are set again; loading the layout
	/// is left to the caller.
	async restart() {
		this.worker.terminate();
		this.failReplies();
		this.resetText();
		this.stopped = false;
		this.waiting = false;
		this.spare = null;
		this.spawn();
		await this.boot();
		this.canvas.style.cursor = "none";
		this.send({ op: "size", width: this.width, height: this.height, scale: this.scale });
		for (const [name, text] of this.files)
			this.send({ op: "file", name, text });
		this.touch();
	}

	// Questions the engine will not answer any more get an answer that says so.
	failReplies() {
		for (const resolve of this.replies.values())
			resolve(NO_ANSWER);
		this.replies.clear();
	}

	send(message, transfer) {
		this.worker.postMessage(message, transfer || []);
	}

	ask(message) {
		if (this.stopped)
			return Promise.resolve(NO_ANSWER);
		return new Promise((resolve) => {
			const id = this.nextId++;
			this.replies.set(id, resolve);
			this.send({ ...message, id });
		});
	}

	receive(m) {
		switch (m.op) {
		case "ready":
			if (this.booting) {
				this.booting.resolve();
				this.booting = null;
			}
			break;
		case "log":
			if (this.onLog)
				this.onLog(m.level, m.text);
			break;
		case "reply": {
			const resolve = this.replies.get(m.id);
			this.replies.delete(m.id);
			if (resolve)
				resolve(m);
			break;
		}
		case "clipboard":
			// The GUI copied text. Outside a secure page, or without the
			// user's leave, the browser refuses: the GUI's own copy still
			// pastes inside the preview.
			if (performance.now() <= (this.copyUntil || 0)
				&& navigator.clipboard && navigator.clipboard.writeText)
				navigator.clipboard.writeText(m.text).catch(() => {});
			this.copyUntil = 0;
			break;
		case "frame":
			this.show(m);
			break;
		case "text":
			this.textState = JSON.parse(m.json);
			this.syncField();
			this.syncKeys();
			break;
		case "stopped":
			// An engine that never started is create()'s or restart()'s to report.
			if (this.bootFailed(m.text))
				break;
			this.stopped = true;
			this.canvas.style.cursor = "";
			this.failReplies();
			this.resetText();
			if (this.onStopped)
				this.onStopped(m.text);
			break;
		}
	}

	start() {
		// The GUI draws its own cursor, which changes shape over what it is on.
		this.canvas.style.cursor = "none";
		this.fit();
		new ResizeObserver(() => this.fit()).observe(this.canvas);
		// devicePixelRatio changes when the window moves to another display
		// or the page is zoomed; fit() notices on the next resize or here.
		window.addEventListener("resize", () => this.fit());
		new IntersectionObserver((entries) => {
			this.visible = entries[entries.length - 1].isIntersecting;
		}).observe(this.canvas);

		this.listen();
		const tick = (time) => {
			this.draw(time);
			requestAnimationFrame(tick);
		};
		requestAnimationFrame(tick);
	}

	/// Matches the GUI's size to the canvas element's. A new pixel density
	/// rebuilds the GUI, because fonts rasterise at the density they start with.
	fit() {
		const width = Math.max(1, Math.floor(this.canvas.clientWidth));
		const height = Math.max(1, Math.floor(this.canvas.clientHeight));
		const scale = Math.min(window.devicePixelRatio || 1, this.maxScale);
		if (scale === this.scale && width === this.width && height === this.height)
			return;
		this.scale = scale;
		this.width = width;
		this.height = height;
		this.send({ op: "size", width, height, scale });
		this.touch();
	}

	setFile(name, text) {
		this.files.set(name, text);
		this.send({ op: "file", name, text });
	}

	removeFile(name) {
		this.files.delete(name);
		this.send({ op: "unfile", name });
	}

	/// A text file as the GUI sees it: one set here, or one packed with the build.
	async getFile(name) { return (await this.ask({ op: "read", name })).text; }

	/// Whether the GUI can read the file, empty or not.
	async hasFile(name) { return (await this.ask({ op: "has", name })).has; }

	/// Drops every window and script, then loads the layout. Resolves to
	/// { ok, errors, ms, log }: whether it loaded, how many errors the GUI
	/// logged doing it, and every line it logged, as { level, text } (they
	/// arrive through onLog first, among lines of the frames before the
	/// load). options.complete also loads the fonts and imagesets again.
	/// A script that never returns leaves this unanswered: see restart().
	load(layout, options = {}) {
		this.touch();
		return this.ask({ op: "load", layout, complete: !!options.complete });
	}

	/// Resolves when a frame asked for from now on has been shown.
	nextFrame() {
		this.touch();
		return new Promise((resolve) => this.frameWaiters.push({ resolve, armed: false }));
	}

	/// How long the frame asked for has been on its way, in ms; 0 if none is.
	/// A handler of the layout that never returns keeps it from coming back.
	frameWait() { return this.waiting ? performance.now() - this.asked : 0; }

	touch() { this.lastInput = performance.now(); }

	draw(time) {
		if (this.waiting || this.stopped)
			return;
		if (!this.visible || document.hidden) {
			this.lastTime = 0;
			return;
		}
		// At rest the GUI still ticks (carets blink, scripts animate), but a
		// page nobody is pointing at need not redraw sixty times a second.
		const focused = this.hasKeyboard() || (this.field && document.activeElement === this.field);
		const resting = !this.hovered && !focused && time - this.lastInput > 3000;
		if (resting && ++this.skipped < 4)
			return;
		this.skipped = 0;

		const dt = this.lastTime ? Math.min((time - this.lastTime) / 1000, 0.25) : 0;
		this.lastTime = time;
		this.pollPad(dt);
		this.waiting = true;
		this.asked = performance.now();
		for (const waiter of this.frameWaiters)
			waiter.armed = true;
		const buffer = this.spare;
		this.spare = null;
		this.send({ op: "frame", dt, buffer }, buffer ? [buffer] : []);
	}

	/// The first gamepad steers the preview that has the keyboard: the
	/// D-pad and the left stick step from control to control, the bottom
	/// face button accepts and the right one cancels. A direction that is
	/// held steps again after 0.4 s and then eight times a second.
	pollPad(dt) {
		let pad = null;
		if (this.hasKeyboard() && navigator.getGamepads) {
			for (const p of navigator.getGamepads()) {
				if (p && p.connected && p.mapping === "standard") {
					pad = p;
					break;
				}
			}
		}
		if (!pad) {
			// a pad that went away, or a preview that lost the keyboard,
			// lets go of the buttons that were held
			this.padWay = -1;
			for (const code of [4, 5]) {
				if (this.padDown[code]) {
					this.padDown[code] = false;
					this.send({ op: "nav", code, down: 0 });
				}
			}
			return;
		}
		const pressed = (i) => !!(pad.buttons[i] && pad.buttons[i].pressed);
		const x = pad.axes[0] || 0, y = pad.axes[1] || 0;
		const sideways = Math.abs(x) > Math.abs(y);
		let way = -1;
		if (pressed(14) || (sideways && x < -0.6)) way = 0;
		else if (pressed(15) || (sideways && x > 0.6)) way = 1;
		else if (pressed(12) || (!sideways && y < -0.6)) way = 2;
		else if (pressed(13) || (!sideways && y > 0.6)) way = 3;

		let step = false;
		if (way !== this.padWay) {
			this.padWay = way;
			this.padRepeat = 0.4;
			step = way >= 0;
		} else if (way >= 0) {
			this.padRepeat -= dt;
			if (this.padRepeat <= 0) {
				this.padRepeat = 0.125;
				step = true;
			}
		}
		if (step) {
			this.touch();
			this.send({ op: "nav", code: way, down: 1 });
		}
		for (const [button, code] of [[0, 4], [1, 5]]) {
			const down = pressed(button);
			if (down !== !!this.padDown[code]) {
				this.padDown[code] = down;
				this.touch();
				this.send({ op: "nav", code, down: down ? 1 : 0 });
			}
		}
	}

	show(m) {
		// a click on the preview moves the keyboard to the canvas
		this.syncKeys();
		this.waiting = false;
		this.frameMs = m.ms;
		if (m.width) {
			if (this.canvas.width !== m.width || this.canvas.height !== m.height) {
				this.canvas.width = m.width;
				this.canvas.height = m.height;
			}
			this.context.putImageData(new ImageData(new Uint8ClampedArray(m.pixels), m.width, m.height), 0, 0);
			this.spare = m.pixels;
			++this.frames;
		}
		const waiters = this.frameWaiters;
		this.frameWaiters = waiters.filter((w) => !w.armed);
		for (const waiter of waiters)
			if (waiter.armed)
				waiter.resolve();
	}

	point(e) {
		const rect = this.canvas.getBoundingClientRect();
		return {
			x: Math.round((e.clientX - rect.left) * this.width / rect.width),
			y: Math.round((e.clientY - rect.top) * this.height / rect.height),
		};
	}

	listen() {
		const c = this.canvas;

		// A finger is sent as a touch: the GUI clicks with it and scrolls what
		// scrolls under it. A mouse or a pen is the pointer.
		const TOUCH_DOWN = 0, TOUCH_MOVE = 1, TOUCH_UP = 2, TOUCH_CANCEL = 3;
		const finger = (e, phase) =>
			this.send({ op: "touch", id: e.pointerId, phase, ...this.point(e) });

		c.addEventListener("pointermove", (e) => {
			this.touch();
			if (e.pointerType === "touch") {
				finger(e, TOUCH_MOVE);
				return;
			}
			this.hovered = true;
			this.send({ op: "mouseMove", ...this.point(e) });
		});
		c.addEventListener("pointerdown", (e) => {
			this.pointer = e.pointerType;
			if (e.pointerType === "touch")
				this.dropKeys();
			this.touch();
			const p = this.point(e);
			// keep the keyboard up for a finger on a text box
			if (!(e.pointerType === "touch" && this.field && this.areaAt(p)))
				c.focus({ preventScroll: true });
			c.setPointerCapture(e.pointerId);
			if (e.pointerType === "touch") {
				this.tap = e.isPrimary ? { id: e.pointerId, x: p.x, y: p.y } : null;
				finger(e, TOUCH_DOWN);
			} else {
				this.send({ op: "mouseMove", ...this.point(e) });
				this.send({ op: "mouseButton", button: e.button, down: 1 });
			}
			e.preventDefault();
		});
		c.addEventListener("pointerup", (e) => {
			this.touch();
			if (e.pointerType === "touch") {
				// A finger leaves no cursor behind to hover with: the GUI
				// takes the pointer away itself.
				finger(e, TOUCH_UP);
				this.hovered = false;
				// focus the field before returning, or iOS shows no keyboard
				const p = this.point(e);
				const tap = this.tap;
				this.tap = null;
				if (tap && tap.id === e.pointerId && Math.hypot(p.x - tap.x, p.y - tap.y) < 10) {
					const area = this.areaAt(p);
					if (area)
						this.openField(area);
				}
				return;
			}
			this.send({ op: "mouseMove", ...this.point(e) });
			this.send({ op: "mouseButton", button: e.button, down: 0 });
			if (e.pointerType !== "mouse")
				this.leave();
		});
		c.addEventListener("pointercancel", (e) => {
			if (e.pointerType === "touch") {
				this.tap = null;
				// the browser took the finger to scroll or zoom the page
				finger(e, TOUCH_CANCEL);
				this.hovered = false;
				return;
			}
			this.send({ op: "mouseButton", button: 0, down: 0 });
			this.leave();
		});
		c.addEventListener("pointerleave", (e) => {
			if (!c.hasPointerCapture(e.pointerId))
				this.leave();
		});
		c.addEventListener("contextmenu", (e) => e.preventDefault());
		c.addEventListener("wheel", (e) => {
			if (!this.hasKeyboard() && !e.ctrlKey)
				return;	// the page scrolls until the preview is clicked
			this.touch();
			if (e.deltaY !== 0)
				this.send({ op: "mouseWheel", delta: e.deltaY < 0 ? 1 : -1 });
			e.preventDefault();
		}, { passive: false });

		c.addEventListener("keydown", (e) => this.keyDown(e, true));
		c.addEventListener("paste", (e) => this.paste(e));
		c.addEventListener("keyup", (e) => {
			this.send({ op: "key", key: keyCodeOf(e), down: 0 });
		});
		// A finger scrolls the page until the preview is tapped, as the wheel
		// does; from then on it drags what is under it. Pinching still zooms.
		c.addEventListener("focus", () => { c.style.touchAction = "pinch-zoom"; });
		c.addEventListener("blur", (e) => {
			// focus moved to a field: keep GUI focus and touch-action
			if (e.relatedTarget && (e.relatedTarget === this.field || e.relatedTarget === this.keys))
				return;
			c.style.touchAction = "";
			this.send({ op: "blur" });
		});

		document.addEventListener("selectionchange", () => {
			if (this.field && document.activeElement === this.field && !this.composing)
				this.sendFieldSelection();
		});
		if (window.visualViewport)
			window.visualViewport.addEventListener("resize", () => this.revealField());
	}

	/// A key press on the canvas, or in the keyboard field: there the
	/// characters come from the field's input, which dead keys and input
	/// methods go through (typed false).
	keyDown(e, typed) {
		this.touch();
		if (e.key === "Escape") {
			// Escape goes to the GUI and also hands the keyboard back to
			// the page, so Tab is never trapped in the canvas.
			this.send({ op: "key", key: e.keyCode, down: 1 });
			e.target.blur();
			return;
		}
		if (KEYS_LEFT_TO_THE_PAGE.has(e.key))
			return;
		// AltGr types characters, and Windows reports it as Ctrl+Alt.
		const shortcut = (e.metaKey || e.ctrlKey) && !e.getModifierState("AltGraph")
			&& !MODIFIERS.has(e.key);
		if (shortcut && !SHORTCUTS_FOR_THE_GUI.has(e.key.toLowerCase()))
			return;
		// a copy or cut shortcut: what the GUI copies on this key press
		// may go to the browser's clipboard, and nothing else may
		const k = e.key.toLowerCase();
		const copies = (shortcut && (k === "c" || k === "x" || k === "insert"))
			|| (e.shiftKey && k === "delete");
		if (copies)
			this.copyUntil = performance.now() + 1000;
		this.send({ op: "key", key: keyCodeOf(e), down: 1, copies });
		const character = !shortcut && [...e.key].length === 1;
		if (character && !typed)
			return;
		if (character)
			this.send({ op: "char", code: e.key.codePointAt(0) });
		e.preventDefault();
	}

	paste(e) {
		const text = e.clipboardData ? e.clipboardData.getData("text/plain") : "";
		if (text)
			this.send({ op: "paste", text });
		e.preventDefault();
	}

	/// Whether the preview has the physical keyboard.
	hasKeyboard() {
		const active = document.activeElement;
		return active === this.canvas || (!!this.keys && active === this.keys);
	}

	/// Moves the keyboard to its field while a text box has the focus, and
	/// back to the canvas when none has.
	syncKeys() {
		const state = this.textState;
		const wanted = !!state && state.wants && !this.field && this.pointer !== "touch" && this.hasKeyboard();
		if (!wanted) {
			this.dropKeys();
			return;
		}
		// a password field keeps input methods off
		const tag = state.password ? "input" : "textarea";
		if (this.keys && this.keys.tagName.toLowerCase() !== tag)
			this.dropKeys();
		if (!this.keys)
			this.makeKeys(tag);
		// the input method's window opens at the caret
		if (!this.keysComposing)
			this.placeOver(this.keys, state.rect);
		if (document.activeElement !== this.keys)
			this.keys.focus({ preventScroll: true });
	}

	makeKeys(tag) {
		const keys = document.createElement(tag);
		if (tag === "input")
			keys.type = "password";
		keys.autocomplete = "off";
		keys.spellcheck = false;
		keys.setAttribute("autocorrect", "off");
		keys.setAttribute("autocapitalize", "off");
		keys.setAttribute("aria-label", "Keyboard input of the GUI preview");
		this.hide(keys);
		this.keysComposing = false;
		const send = (text) => {
			for (const character of text)
				this.send({ op: "char", code: character.codePointAt(0) });
		};
		const compose = () => {
			const caret = [...keys.value.slice(0, keys.selectionStart)].length;
			this.send({ op: "composition", text: keys.value, caret });
		};
		keys.addEventListener("keydown", (e) => {
			// the input method's own keys; 229 is what some browsers report
			if (e.isComposing || e.keyCode === 229 || e.key === "Dead" || e.key === "Process")
				return;
			this.keyDown(e, false);
		});
		keys.addEventListener("keyup", (e) => {
			this.send({ op: "key", key: keyCodeOf(e), down: 0 });
		});
		keys.addEventListener("paste", (e) => this.paste(e));
		keys.addEventListener("compositionstart", () => { this.keysComposing = true; });
		keys.addEventListener("input", (e) => {
			this.touch();
			// A password manager may fill a password field, whatever its
			// autocomplete says: what was not typed does not reach the GUI.
			if (tag === "input" && (!e.inputType || e.inputType === "insertReplacementText")) {
				keys.value = "";
				return;
			}
			if (this.keysComposing) {
				compose();
				return;
			}
			send(keys.value);
			keys.value = "";
		});
		keys.addEventListener("compositionend", (e) => {
			this.keysComposing = false;
			this.send({ op: "compositionEnd" });
			send(e.data || "");
			keys.value = "";
		});
		keys.addEventListener("blur", (e) => {
			if (keys !== this.keys || e.relatedTarget === this.canvas || (this.field && e.relatedTarget === this.field))
				return;
			// another tab or window: the field keeps the keyboard for the return
			if (document.activeElement === keys)
				return;
			// the page took the keyboard
			this.keys = null;
			keys.remove();
			this.canvas.style.touchAction = "";
			this.send({ op: "blur" });
		});
		document.body.appendChild(keys);
		this.keys = keys;
	}

	dropKeys() {
		const keys = this.keys;
		if (!keys)
			return;
		const hadFocus = document.activeElement === keys;
		// first, so that its blur is not taken for the page's
		this.keys = null;
		if (hadFocus)
			this.canvas.focus({ preventScroll: true });
		keys.remove();
		if (this.keysComposing)
			this.send({ op: "compositionEnd" });
		this.keysComposing = false;
	}

	/// The text box under a point, from the engine's last list, or null.
	/// The last entry under the point wins; a window over a box covers it.
	areaAt(p) {
		const areas = this.textState ? this.textState.areas : [];
		for (let i = areas.length - 1; i >= 0; --i) {
			const [x, y, w, h, flags] = areas[i];
			if (p.x >= x && p.x < x + w && p.y >= y && p.y < y + h) {
				if (flags & 16)
					return null;
				return {
					x, y, w, h, multi: !!(flags & 1), numeric: !!(flags & 2),
					password: !!(flags & 4), focused: !!(flags & 8),
				};
			}
		}
		return null;
	}

	/// Focuses a field for the box; call inside the tap handler.
	openField(kind) {
		const sameBox = this.field && kind.focused;
		const field = this.makeField(kind);
		// another box: wait for its text, hold typing until then
		if (!sameBox) {
			field.value = "";
			this.fieldValue = "";
			this.fieldPending = true;
		}
		this.placeField([kind.x, kind.y, kind.w, kind.h]);
		this.viewportHeight = window.visualViewport ? window.visualViewport.height : 0;
		if (document.activeElement !== field)
			field.focus();
		// marker: ignore states from before this tap
		this.send({ op: "textSelect", anchor: -1, caret: -1, seq: ++this.fieldSent });
	}

	/// Textarea for lines, input otherwise; reused while the kind matches.
	makeField(kind) {
		const tag = kind.multi ? "textarea" : "input";
		const name = tag + (kind.password ? ":password" : "") + (kind.numeric ? ":numeric" : "");
		if (this.field && this.fieldKind === name)
			return this.field;
		const old = this.field;
		const field = document.createElement(tag);
		if (!kind.multi)
			field.type = kind.password ? "password" : "text";
		if (kind.numeric) {
			field.inputMode = "numeric";
			field.pattern = "[0-9]*";
		}
		field.enterKeyHint = kind.multi ? "enter" : "done";
		field.autocomplete = "off";
		field.spellcheck = false;
		field.setAttribute("autocorrect", kind.password || kind.numeric ? "off" : "on");
		field.setAttribute("autocapitalize", kind.password || kind.numeric ? "off" : "sentences");
		field.setAttribute("aria-label", "Text box of the GUI preview");
		this.hide(field);
		// Equal mask characters hide which part of a password changed.
		let selection;
		if (kind.password) {
			field.addEventListener("beforeinput", (e) => {
				selection = { start: field.selectionStart, end: field.selectionEnd, type: e.inputType };
			});
		}
		field.addEventListener("input", () => {
			this.fieldInput(selection);
			selection = undefined;
		});
		field.addEventListener("compositionstart", () => { this.composing = true; });
		field.addEventListener("compositionend", () => {
			this.composing = false;
			this.fieldInput();
		});
		field.addEventListener("keydown", (e) => this.fieldKey(e, 1));
		field.addEventListener("keyup", (e) => this.fieldKey(e, 0));
		field.addEventListener("blur", (e) => {
			if (field !== this.field)
				return;
			this.dropField();
			// keyboard dismissed: the GUI loses focus unless the canvas took it
			if (e.relatedTarget !== this.canvas) {
				this.canvas.style.touchAction = "";
				this.send({ op: "blur" });
			}
		});
		document.body.appendChild(field);
		this.field = field;
		this.fieldKind = name;
		this.fieldValue = "";
		field.value = "";
		this.composing = false;
		// move focus without blurring the GUI
		if (old) {
			if (document.activeElement === old)
				field.focus();
			old.remove();
		}
		return field;
	}

	/// Invisible, at the caret so the page scrolls it into view; 16px stops
	/// iOS zoom.
	hide(field) {
		Object.assign(field.style, {
			position: "absolute", margin: "0", padding: "0", border: "0",
			outline: "none", resize: "none", overflow: "hidden", opacity: "0",
			color: "transparent", background: "transparent", caretColor: "transparent",
			fontSize: "16px", lineHeight: "1", pointerEvents: "none", whiteSpace: "pre",
		});
	}

	/// Moves the field over a GUI-unit rect.
	placeField(rect) {
		if (this.field)
			this.placeOver(this.field, rect);
	}

	placeOver(field, rect) {
		if (!rect)
			return;
		const r = this.canvas.getBoundingClientRect();
		const sx = r.width / this.width, sy = r.height / this.height;
		Object.assign(field.style, {
			left: `${r.left + window.scrollX + rect[0] * sx}px`,
			top: `${r.top + window.scrollY + rect[1] * sy}px`,
			width: `${Math.max(1, rect[2] * sx)}px`,
			height: `${Math.max(16, rect[3] * sy)}px`,
		});
	}

	/// Forgets the old engine's text boxes: a new one counts its edits from 0.
	resetText() {
		this.dropKeys();
		const hadFocus = this.field && document.activeElement === this.field;
		this.dropField();
		if (hadFocus)
			this.canvas.focus({ preventScroll: true });
		this.textState = null;
		this.fieldSent = 0;
		this.tap = null;
	}

	dropField() {
		const field = this.field;
		if (!field)
			return;
		this.field = null;
		this.fieldKind = "";
		this.composing = false;
		this.fieldPending = false;
		field.remove();
	}

	/// Copies engine state into the field unless edits are in flight or an IME composes.
	syncField() {
		const state = this.textState;
		if (!this.field || !state)
			return;
		// edits in flight
		if (state.seq < this.fieldSent)
			return;
		if (!state.wants) {
			const hadFocus = document.activeElement === this.field;
			this.dropField();
			if (hadFocus)
				this.canvas.focus({ preventScroll: true });
			return;
		}
		// Tab may move to a box of another kind
		this.makeField({ multi: state.multi, numeric: state.numeric, password: state.password });
		this.placeField(state.rect);
		if (this.composing)
			return;
		const field = this.field;
		if (this.fieldPending) {
			// insert early typing at the box's caret
			this.fieldPending = false;
			const typed = field.value;
			if (typed) {
				const caret = state.start + typed.length;
				this.fieldValue = state.text.slice(0, state.start) + typed + state.text.slice(state.end);
				field.value = this.fieldValue;
				field.setSelectionRange(caret, caret);
				this.send({
					op: "textEdit", start: state.start, end: state.end, text: typed,
					anchor: caret, caret, seq: ++this.fieldSent,
				});
				return;
			}
		}
		if (field.value !== state.text)
			field.value = state.text;
		this.fieldValue = state.text;
		const backward = state.start !== state.end && state.caret === state.start;
		if (field.selectionStart !== state.start || field.selectionEnd !== state.end)
			field.setSelectionRange(state.start, state.end, backward ? "backward" : "forward");
	}

	fieldSelection() {
		const f = this.field;
		const backward = f.selectionDirection === "backward";
		return backward
			? { anchor: f.selectionEnd, caret: f.selectionStart }
			: { anchor: f.selectionStart, caret: f.selectionEnd };
	}

	/// Sends a field change to the box as the range it replaced.
	fieldInput(selection) {
		const field = this.field;
		if (!field || this.fieldPending)
			return;
		const now = field.value, before = this.fieldValue;
		const replacedMask = selection && selection.start !== selection.end && selection.type?.startsWith("insert");
		if (now === before && !replacedMask) {
			this.sendFieldSelection();
			return;
		}
		const { anchor, caret } = this.fieldSelection();
		const edit = editRange(before, now, field.type === "password", selection, caret);
		this.fieldValue = now;
		this.touch();
		this.send({ op: "textEdit", ...edit, anchor, caret, seq: ++this.fieldSent });
	}

	sendFieldSelection() {
		if (this.fieldPending)
			return;
		const state = this.textState;
		const { anchor, caret } = this.fieldSelection();
		if (state && state.wants && state.seq >= this.fieldSent) {
			const start = Math.min(anchor, caret), end = Math.max(anchor, caret);
			if (state.start === start && state.end === end && state.caret === caret)
				return;
		}
		this.touch();
		this.send({ op: "textSelect", anchor, caret, seq: ++this.fieldSent });
	}

	/// Return (one-line box), Escape and Tab go to the GUI; Return and Escape close the keyboard.
	fieldKey(e, down) {
		const lines = this.field && this.field.tagName === "TEXTAREA";
		const key = e.key === "Enter" && !lines ? 13 : e.key === "Escape" ? 27 : e.key === "Tab" ? 9 : 0;
		if (!key || e.isComposing)
			return;
		e.preventDefault();
		this.touch();
		this.send({ op: "key", key, down });
		if (down && key !== 9) {
			this.dropField();
			this.canvas.focus({ preventScroll: true });
		}
	}

	/// Keyboard resized the viewport: GUI panes, then the page, scroll to the caret.
	async revealField() {
		const vv = window.visualViewport;
		if (!vv)
			return;
		// only a viewport that got shorter by a keyboard's height, not a
		// pinch zoom or a toolbar
		const before = this.viewportHeight || vv.height;
		this.viewportHeight = vv.height;
		if (!this.field || document.activeElement !== this.field || !this.height
			|| vv.scale > 1.01 || before - vv.height < 100)
			return;
		const r = this.canvas.getBoundingClientRect();
		const bottom = (vv.offsetTop + vv.height - r.top) * this.height / r.height;
		if (bottom <= 0 || bottom > this.height)
			return;
		const { rest } = await this.ask({ op: "textReveal", bottom });
		if (rest > 0)
			window.scrollBy(0, rest * r.height / this.height);
	}

	leave() {
		this.hovered = false;
		// Off the view: whatever was hovered gets its mouse-leave.
		this.send({ op: "mouseMove", x: -1000, y: -1000 });
	}
}
