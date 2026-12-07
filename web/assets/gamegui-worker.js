// The gamegui engine (app/web/playground.cpp, compiled to WebAssembly) in a
// worker. gamegui-view.js on the page sends it files, input and frame
// requests, and gets pixels and log lines back. Messages are handled strictly
// in the order they arrive.

let module = null;
let api = null;
let layout = null;
let scale = 0;
let loadLog = null;	// the lines logged while a layout loads

function log(level, text) {
	if (loadLog)
		loadLog.push({ level, text });
	self.postMessage({ op: "log", level, text });
}

async function start(engine) {
	importScripts(engine + "playground.js");
	module = await self.createGameGui({
		locateFile: (file) => engine + file,
		onGuiLog: log,
		print: (text) => log(1, text),
		printErr: (text) => log(2, text),
	});
	const c = module.cwrap;
	api = {
		init: c("gg_init", "number", ["number", "number", "number"]),
		resize: c("gg_resize", null, ["number", "number"]),
		setFile: c("gg_set_file", null, ["string", "string"]),
		removeFile: c("gg_remove_file", null, ["string"]),
		getFile: c("gg_get_file", "string", ["string"]),
		hasFile: c("gg_has_file", "number", ["string"]),
		load: c("gg_load", "number", ["string", "number"]),
		errorCount: c("gg_error_count", "number", []),
		frame: c("gg_frame", "number", ["number"]),
		frameWidth: c("gg_frame_width", "number", []),
		frameHeight: c("gg_frame_height", "number", []),
		mouseMove: c("gg_mouse_move", null, ["number", "number"]),
		mouseButton: c("gg_mouse_button", null, ["number", "number"]),
		mouseWheel: c("gg_mouse_wheel", null, ["number"]),
		touch: c("gg_touch", null, ["number", "number", "number", "number"]),
		nav: c("gg_nav", null, ["number", "number"]),
		key: c("gg_key", null, ["number", "number"]),
		char: c("gg_char", null, ["number"]),
		composition: c("gg_composition", "number", ["string", "number"]),
		compositionEnd: c("gg_composition_end", null, []),
		blur: c("gg_blur", null, []),
		setKeys: c("gg_set_keys", null, ["number"]),
		paste: c("gg_paste", null, ["string"]),
		takeClipboard: c("gg_take_clipboard", "string", []),
		textInput: c("gg_text_input", "string", []),
		textEdit: c("gg_text_edit", null, ["number", "number", "string", "number", "number", "number"]),
		textSelect: c("gg_text_select", null, ["number", "number", "number"]),
		textReveal: c("gg_text_reveal", "number", ["number"]),
	};
	// Command and Option on Apple systems, Control elsewhere
	api.setKeys(/Mac|iPhone|iPad/.test(self.navigator && self.navigator.platform || "") ? 1 : 0);
	self.postMessage({ op: "ready" });
}

/// Posts the text input state when it changed.
function textInput() {
	const json = api.textInput();
	if (json)
		self.postMessage({ op: "text", json });
}

/// Hands text the GUI copied to the page, which owns the clipboard.
function copied() {
	const text = api.takeClipboard();
	// nothing copied reads as an empty string
	if (text)
		self.postMessage({ op: "clipboard", text });
}

function frame(m) {
	const before = performance.now();
	const pixels = api.frame(m.dt);
	const ms = performance.now() - before;
	const width = pixels ? api.frameWidth() : 0;
	const height = pixels ? api.frameHeight() : 0;
	const size = width * height * 4;
	if (!size) {
		self.postMessage({ op: "frame", width: 0, height: 0, ms });
		textInput();
		return;
	}
	// The page hands the last frame's buffer back, so a frame costs a copy
	// and no allocation.
	const out = m.buffer && m.buffer.byteLength === size
		? new Uint8ClampedArray(m.buffer)
		: new Uint8ClampedArray(size);
	out.set(module.HEAPU8.subarray(pixels, pixels + size));
	self.postMessage({ op: "frame", width, height, ms, pixels: out.buffer }, [out.buffer]);
	textInput();
}

function handle(m) {
	switch (m.op) {
	case "start":
		return start(m.engine);
	case "size":
		// Fonts rasterise at the pixel density the GUI starts with, so a new
		// density starts it again.
		if (m.scale !== scale) {
			scale = m.scale;
			// A GUI that could not start has said why in the log.
			if (api.init(m.width, m.height, scale) && layout)
				api.load(layout, 1);
		} else {
			api.resize(m.width, m.height);
		}
		break;
	case "file":
		api.setFile(m.name, m.text);
		break;
	case "unfile":
		api.removeFile(m.name);
		break;
	case "read":
		self.postMessage({ op: "reply", id: m.id, text: api.getFile(m.name) });
		break;
	case "has":
		self.postMessage({ op: "reply", id: m.id, has: api.hasFile(m.name) !== 0 });
		break;
	case "load": {
		layout = m.layout;
		const errorsBefore = api.errorCount();
		const before = performance.now();
		// A frame asked for earlier has run by now, so these lines are the
		// load's own and not the layout's that was showing.
		const lines = loadLog = [];
		const ok = api.load(layout, m.complete ? 1 : 0) !== 0;
		loadLog = null;
		self.postMessage({
			op: "reply", id: m.id, ok,
			errors: api.errorCount() - errorsBefore,
			ms: performance.now() - before,
			log: lines,
		});
		break;
	}
	case "frame":
		frame(m);
		break;
	case "mouseMove": api.mouseMove(m.x, m.y); break;
	case "mouseButton": api.mouseButton(m.button, m.down); break;
	case "mouseWheel": api.mouseWheel(m.delta); break;
	case "touch": api.touch(m.id, m.phase, m.x, m.y); break;
	case "nav": api.nav(m.code, m.down); break;
	case "key":
		api.key(m.key, m.down);
		// only a copy or cut key press of the user's reaches the page's clipboard
		if (m.copies)
			copied();
		else
			api.takeClipboard();
		break;
	case "paste": api.paste(m.text); break;
	case "char": api.char(m.code); break;
	case "composition": api.composition(m.text, m.caret); break;
	case "compositionEnd": api.compositionEnd(); break;
	case "blur": api.blur(); break;
	case "textEdit": api.textEdit(m.start, m.end, m.text, m.anchor, m.caret, m.seq); break;
	case "textSelect": api.textSelect(m.anchor, m.caret, m.seq); break;
	case "textReveal":
		self.postMessage({ op: "reply", id: m.id, rest: api.textReveal(m.bottom) });
		break;
	}
}

let queue = Promise.resolve();
let stopped = false;

self.onmessage = (e) => {
	queue = queue.then(() => {
		if (!stopped)
			return handle(e.data);
	}).catch((error) => {
		// A trap inside the module leaves it unusable; say so once.
		stopped = true;
		self.postMessage({ op: "stopped", text: String(error && error.message || error) });
	});
};
