// A canvas that shows a gamegui layout. The library itself, compiled to
// WebAssembly, runs in a worker (gamegui-worker.js) and draws each frame on
// the CPU; this file copies the pixels to the canvas and passes the input on.
//
//   const view = await GameGuiView.create(canvas, { engine: "engine/" });
//   view.setFile("playground/layout.xml", xml);
//   const { ok } = await view.load("playground/layout.xml");

const KEYS_LEFT_TO_THE_PAGE = new Set(["F5", "F11", "F12"]);

export class GameGuiView {
	/// options.engine: URL of the directory with playground.js/.wasm/.data.
	/// options.onLog(level, text): GUI log lines (3 and up are errors).
	/// options.onStopped(text): the engine crashed and will not answer again.
	/// options.maxScale: cap on buffer pixels per CSS pixel (default 2).
	static create(canvas, options = {}) {
		const view = new GameGuiView(canvas, options);
		return new Promise((resolve, reject) => {
			view.whenReady = () => {
				view.start();
				resolve(view);
			};
			view.worker.onerror = (e) => reject(new Error(e.message || "The engine did not start"));
			view.worker.postMessage({
				op: "start",
				engine: new URL(options.engine || "engine/", location.href).href,
			});
		});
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
		this.skipped = 0;
		this.waiting = false;	// a frame was asked for and has not come back
		this.spare = null;		// the last frame's buffer, on its way back
		this.replies = new Map();
		this.nextId = 1;
		this.frameWaiters = [];

		this.worker = new Worker(new URL("gamegui-worker.js", import.meta.url));
		this.worker.onmessage = (e) => this.receive(e.data);
	}

	send(message, transfer) {
		this.worker.postMessage(message, transfer || []);
	}

	ask(message) {
		return new Promise((resolve) => {
			const id = this.nextId++;
			this.replies.set(id, resolve);
			this.send({ ...message, id });
		});
	}

	receive(m) {
		switch (m.op) {
		case "ready":
			this.whenReady();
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
		case "frame":
			this.show(m);
			break;
		case "stopped":
			this.stopped = true;
			this.canvas.style.cursor = "";
			for (const resolve of this.replies.values())
				resolve({ ok: false, errors: 1, text: "" });
			this.replies.clear();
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

	setFile(name, text) { this.send({ op: "file", name, text }); }
	removeFile(name) { this.send({ op: "unfile", name }); }

	/// A text file as the GUI sees it: one set here, or one packed with the build.
	async getFile(name) { return (await this.ask({ op: "read", name })).text; }

	/// Drops every window and script, then loads the layout. Resolves to
	/// { ok, errors, ms }: whether it loaded, and how many errors the GUI
	/// logged doing it (they arrive through onLog first). options.complete
	/// also loads the fonts and imagesets again.
	load(layout, options = {}) {
		this.touch();
		return this.ask({ op: "load", layout, complete: !!options.complete });
	}

	/// Resolves when a frame asked for from now on has been shown.
	nextFrame() {
		this.touch();
		return new Promise((resolve) => this.frameWaiters.push({ resolve, armed: false }));
	}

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
		this.waiting = true;
		for (const waiter of this.frameWaiters)
			waiter.armed = true;
		const buffer = this.spare;
		this.spare = null;
		this.send({ op: "frame", dt, buffer }, buffer ? [buffer] : []);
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

		c.addEventListener("pointermove", (e) => {
			this.touch();
			this.hovered = true;
			this.send({ op: "mouseMove", ...this.point(e) });
		});
		c.addEventListener("pointerdown", (e) => {
			this.touch();
			c.focus({ preventScroll: true });
			c.setPointerCapture(e.pointerId);
			this.send({ op: "mouseMove", ...this.point(e) });
			this.send({ op: "mouseButton", button: e.button, down: 1 });
			e.preventDefault();
		});
		c.addEventListener("pointerup", (e) => {
			this.touch();
			this.send({ op: "mouseMove", ...this.point(e) });
			this.send({ op: "mouseButton", button: e.button, down: 0 });
			// A finger leaves no cursor behind to hover with.
			if (e.pointerType !== "mouse")
				this.leave();
		});
		c.addEventListener("pointercancel", () => {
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
			if (e.metaKey || e.ctrlKey || KEYS_LEFT_TO_THE_PAGE.has(e.key))
				return;
			this.send({ op: "key", key: e.keyCode, down: 1 });
			if ([...e.key].length === 1)
				this.send({ op: "char", code: e.key.codePointAt(0) });
			e.preventDefault();
		});
		c.addEventListener("keyup", (e) => {
			this.send({ op: "key", key: e.keyCode, down: 0 });
		});
		c.addEventListener("blur", () => this.send({ op: "blur" }));
	}

	leave() {
		this.hovered = false;
		// Off the view: whatever was hovered gets its mouse-leave.
		this.send({ op: "mouseMove", x: -1000, y: -1000 });
	}
}
