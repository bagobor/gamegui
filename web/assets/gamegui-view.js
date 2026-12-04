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
		case "stopped":
			// An engine that never started is create()'s or restart()'s to report.
			if (this.bootFailed(m.text))
				break;
			this.stopped = true;
			this.canvas.style.cursor = "";
			this.failReplies();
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
		const resting = !this.hovered && document.activeElement !== this.canvas && time - this.lastInput > 3000;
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
		if (document.activeElement === this.canvas && navigator.getGamepads) {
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
			this.touch();
			c.focus({ preventScroll: true });
			c.setPointerCapture(e.pointerId);
			if (e.pointerType === "touch") {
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
				return;
			}
			this.send({ op: "mouseMove", ...this.point(e) });
			this.send({ op: "mouseButton", button: e.button, down: 0 });
			if (e.pointerType !== "mouse")
				this.leave();
		});
		c.addEventListener("pointercancel", (e) => {
			if (e.pointerType === "touch") {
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
			if (document.activeElement !== c && !e.ctrlKey)
				return;	// the page scrolls until the preview is clicked
			this.touch();
			if (e.deltaY !== 0)
				this.send({ op: "mouseWheel", delta: e.deltaY < 0 ? 1 : -1 });
			e.preventDefault();
		}, { passive: false });

		c.addEventListener("keydown", (e) => {
			this.touch();
			if (e.key === "Escape") {
				// Escape goes to the GUI and also hands the keyboard back to
				// the page, so Tab is never trapped in the canvas.
				this.send({ op: "key", key: e.keyCode, down: 1 });
				c.blur();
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
			if (!shortcut && [...e.key].length === 1)
				this.send({ op: "char", code: e.key.codePointAt(0) });
			e.preventDefault();
		});
		c.addEventListener("paste", (e) => {
			const text = e.clipboardData ? e.clipboardData.getData("text/plain") : "";
			if (text)
				this.send({ op: "paste", text });
			e.preventDefault();
		});
		c.addEventListener("keyup", (e) => {
			this.send({ op: "key", key: keyCodeOf(e), down: 0 });
		});
		// A finger scrolls the page until the preview is tapped, as the wheel
		// does; from then on it drags what is under it. Pinching still zooms.
		c.addEventListener("focus", () => { c.style.touchAction = "pinch-zoom"; });
		c.addEventListener("blur", () => {
			c.style.touchAction = "";
			this.send({ op: "blur" });
		});
	}

	leave() {
		this.hovered = false;
		// Off the view: whatever was hovered gets its mouse-leave.
		this.send({ op: "mouseMove", x: -1000, y: -1000 });
	}
}
