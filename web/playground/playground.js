// The playground page: an editor for a layout (XML) and its script (Luau) on
// one side, the library drawing them on the other. Every edit reloads the
// layout in the preview.

import { GameGuiView } from "../assets/gamegui-view.js";
import { layoutHints } from "./hints.js";

const FILES = { xml: "playground/layout.xml", lua: "playground/layout.lua" };
const STORE = "gamegui-playground";
const RELOAD_DELAY = 250;	// ms after the last keystroke

// Examples marked `packed` are read out of the data the library ships with.
const EXAMPLES = [
	{ id: "hello", title: "Hello window" },
	{ id: "controls", title: "Slider, progress bars, check boxes" },
	{ id: "list", title: "List box filled from script" },
	{ id: "effects", title: "Text outline, glow and shadow" },
	{ id: "gallery", title: "Every control (the library's test gallery)", packed: "guitest/test" },
];

const $ = (id) => document.getElementById(id);
const statusEl = $("status");
const logEl = $("log");
const logLines = $("log-lines");
const logSummary = $("log-summary");
const stageNote = $("stage-note");
const meter = $("meter");
const picker = $("example");

let view = null;
let example = EXAMPLES[0];
let pristine = { xml: "", lua: "" };	// the example as it was loaded
let lastGood = null;					// the last source the library loaded
let reloadTimer = 0;
let reloadSeq = 0;
let reloading = false;
let entries = [];						// log lines of the layout now showing
let schema = null;					// schema.json: what the library knows
const fileKnown = new Map();			// template name -> whether the library has it
const marks = { xml: null, lua: null };

// --- editor ------------------------------------------------------------

const docs = {
	xml: CodeMirror.Doc("", "application/xml"),
	lua: CodeMirror.Doc("", "text/x-lua"),
};
let active = "xml";

const editor = CodeMirror($("editor"), {
	value: docs.xml,
	theme: "gamegui",
	lineNumbers: true,
	indentUnit: 4,
	tabSize: 4,
	indentWithTabs: true,
	autoCloseTags: true,
	matchTags: { bothTags: true },
	matchBrackets: true,
	styleActiveLine: true,
	extraKeys: {
		"Ctrl-Space": "autocomplete",
		"Ctrl-Enter": () => reload(),
		"Cmd-Enter": () => reload(),
		// Tab indents; Esc then Tab leaves the editor, so it is no keyboard trap.
		"Esc": (cm) => cm.getInputField().blur(),
	},
	hintOptions: { hint: () => null, completeSingle: false },
});

function showTab(which) {
	active = which;
	editor.swapDoc(docs[which]);
	for (const name of ["xml", "lua"]) {
		const tab = $("tab-" + name);
		tab.setAttribute("aria-selected", String(name === which));
		tab.tabIndex = name === which ? 0 : -1;
	}
	$("editor").setAttribute("aria-labelledby", "tab-" + which);
	editor.focus();
}

for (const name of ["xml", "lua"]) {
	const tab = $("tab-" + name);
	tab.addEventListener("click", () => showTab(name));
	tab.addEventListener("keydown", (e) => {
		if (e.key !== "ArrowLeft" && e.key !== "ArrowRight")
			return;
		const other = name === "xml" ? "lua" : "xml";
		showTab(other);
		$("tab-" + other).focus();
	});
}

function setSource(source) {
	docs.xml.setValue(source.xml);
	docs.lua.setValue(source.lua);
	docs.xml.clearHistory();
	docs.lua.clearHistory();
}

function source() {
	return { xml: docs.xml.getValue(), lua: docs.lua.getValue() };
}

function markLine(which, line, kind = "line-error") {
	clearMark(which);
	if (line == null)
		return;
	const doc = docs[which];
	const at = Math.max(0, Math.min(doc.lineCount() - 1, line - 1));
	marks[which] = { handle: doc.addLineClass(at, "background", kind), kind };
}

function clearMark(which) {
	if (marks[which]) {
		docs[which].removeLineClass(marks[which].handle, "background", marks[which].kind);
		marks[which] = null;
	}
}

// --- status and log ----------------------------------------------------

function setStatus(text, kind = "") {
	statusEl.textContent = text;
	statusEl.dataset.kind = kind;
}

const LEVELS = ["system", "message", "warning", "error", "error"];

function addLog(level, text) {
	if (level < 1)
		return;	// the library's own start-up chatter
	entries.push({ level, text });
	if (reloading)
		return;	// shown in one go when the reload ends
	// A line that arrives between reloads comes from a handler that just ran.
	renderLog();
	if (level >= 3) {
		setStatus(text, "error");
		logEl.open = true;
	}
}

function renderLog() {
	logLines.textContent = "";
	for (const { level, text } of entries.slice(-200)) {
		const li = document.createElement("li");
		li.className = LEVELS[level] || "message";
		li.textContent = text;
		logLines.appendChild(li);
	}
	const errors = entries.filter((e) => e.level >= 3).length;
	const warnings = entries.filter((e) => e.level === 2).length;
	const parts = [];
	if (errors) parts.push(errors === 1 ? "1 error" : errors + " errors");
	if (warnings) parts.push(warnings === 1 ? "1 warning" : warnings + " warnings");
	logSummary.textContent = parts.length ? "Log: " + parts.join(", ")
		: entries.length ? "Log: " + entries.length + (entries.length === 1 ? " line" : " lines")
		: "Log: nothing to report";
	logEl.dataset.kind = errors ? "error" : warnings ? "warning" : "";
	logLines.scrollTop = logLines.scrollHeight;
}

// --- reload ------------------------------------------------------------

// Where the XML stops being well formed, or null if it is fine. The library
// would say so too, but only after dropping the layout that is showing.
function xmlProblem(text) {
	const parsed = new DOMParser().parseFromString(text, "application/xml");
	const error = parsed.querySelector("parsererror");
	if (!error)
		return null;
	// Chrome and Safari put the message in a <div> between two headings.
	const raw = (error.querySelector("div") || error).textContent.replace(/\s+/g, " ").trim();
	// Chrome and Safari: "error on line 5 at column 3: ..."; Firefox:
	// "XML Parsing Error: ... Line Number 5, Column 3:".
	const where = raw.match(/line (\d+) at column \d+: (.*?)[:.]*$/i);
	if (where)
		return { line: Number(where[1]), text: where[2] };
	const firefox = raw.match(/^XML Parsing Error: (.*?) Location:.*Line Number (\d+)/i);
	if (firefox)
		return { line: Number(firefox[2]), text: firefox[1] };
	return { line: null, text: raw };
}

// A script error names its chunk and line: `...layout.lua:12: unexpected`.
function luaLine(text) {
	const where = text.match(/layout(?:\.lua)?"?\]?:(\d+):/);
	return where ? Number(where[1]) : null;
}

// What the library skips without a word: an element under <Children> that is
// not a window type, and a `file` that is not there. Each is { line, text }.
async function skipped(text) {
	if (!schema)
		return [];
	const parsed = new DOMParser().parseFromString(text, "application/xml");
	// Elements in document order line up with the tags in the text, once
	// comments (which may quote tags) are blanked out.
	const bare = text.replace(/<!--[\s\S]*?-->/g, (c) => c.replace(/[^\n]/g, " "));
	const lines = [];
	for (const tag of bare.matchAll(/<[A-Za-z_][\w.-]*/g))
		lines.push(bare.slice(0, tag.index).split("\n").length);

	const found = [];
	const walker = parsed.createTreeWalker(parsed, NodeFilter.SHOW_ELEMENT);
	for (let i = 0, el = walker.nextNode(); el; el = walker.nextNode(), i++) {
		const inChildren = el.parentElement && el.parentElement.tagName === "Children";
		if (inChildren && !schema.windowTypes[el.tagName]) {
			found.push({ line: lines[i], text: "<" + el.tagName + "> is not a window type, so the library skips it" });
			continue;
		}
		const file = inChildren && el.getAttribute("file");
		if (file) {
			if (!fileKnown.has(file))
				fileKnown.set(file, (await view.getFile(file)) !== "");
			if (!fileKnown.get(file))
				found.push({ line: lines[i], text: "There is no file " + file + ", so the library skips <" + el.tagName + ">" });
		}
	}
	return found;
}

function scheduleReload() {
	clearTimeout(reloadTimer);
	reloadTimer = setTimeout(reload, RELOAD_DELAY);
}

async function reload() {
	clearTimeout(reloadTimer);
	if (!view)
		return;
	const current = source();
	save(current);

	const problem = xmlProblem(current.xml);
	if (problem) {
		markLine("xml", problem.line);
		setStatus((problem.line ? "layout.xml, line " + problem.line + ": " : "layout.xml: ")
			+ problem.text + ". The preview keeps the last layout that loaded.", "error");
		return;
	}
	clearMark("xml");
	clearMark("lua");

	const seq = ++reloadSeq;
	reloading = true;
	entries = [];
	view.setFile(FILES.xml, current.xml);
	view.setFile(FILES.lua, current.lua);
	const result = await view.load(FILES.xml);
	if (seq !== reloadSeq) {
		entries = [];	// a newer edit is on its way; its log lines come next
		return;
	}
	reloading = false;

	const firstError = entries.find((e) => e.level >= 3);
	if (firstError) {
		const line = luaLine(firstError.text);
		if (line)
			markLine("lua", line);
	}
	renderLog();

	if (!result.ok) {
		// The library dropped the old windows before it found the problem:
		// put back the last source that worked, and keep this log.
		const kept = entries;
		if (lastGood) {
			view.setFile(FILES.xml, lastGood.xml);
			view.setFile(FILES.lua, lastGood.lua);
			reloading = true;
			await view.load(FILES.xml);
			reloading = false;
			entries = kept;
			renderLog();
		}
		setStatus((firstError ? firstError.text : "The layout did not load")
			+ (lastGood ? ". The preview keeps the last layout that loaded." : ""), "error");
		logEl.open = true;
		return;
	}

	lastGood = current;
	const warnings = await skipped(current.xml);
	if (seq !== reloadSeq)
		return;
	for (const warning of warnings)
		entries.push({ level: 2, text: "layout.xml, line " + warning.line + ": " + warning.text });
	if (warnings.length) {
		markLine("xml", warnings[0].line, "line-warning");
		renderLog();
	}
	if (firstError) {
		setStatus(firstError.text, "error");
		logEl.open = true;
	} else if (warnings.length) {
		setStatus("Line " + warnings[0].line + ": " + warnings[0].text, "warning");
	} else {
		setStatus("Reloaded in " + Math.max(1, Math.round(result.ms)) + " ms", "ok");
	}
}

// --- examples, persistence, sharing -------------------------------------

async function fetchText(url) {
	const response = await fetch(url);
	if (!response.ok)
		throw new Error(url + ": " + response.status);
	return response.text();
}

async function loadExample(entry) {
	if (entry.packed) {
		return {
			xml: await view.getFile(entry.packed + ".xml"),
			lua: await view.getFile(entry.packed + ".lua"),
		};
	}
	const [xml, lua] = await Promise.all([
		fetchText("examples/" + entry.id + ".xml"),
		fetchText("examples/" + entry.id + ".lua"),
	]);
	return { xml, lua };
}

async function openExample(entry) {
	example = entry;
	picker.value = entry.id;
	pristine = await loadExample(entry);
	setSource(pristine);
	showTab("xml");
	await reload();
}

function save(current) {
	try {
		localStorage.setItem(STORE, JSON.stringify({ example: example.id, ...current }));
	} catch {
		// private browsing or a full store: the page works without it
	}
}

function saved() {
	try {
		const value = JSON.parse(localStorage.getItem(STORE) || "null");
		if (value && typeof value.xml === "string" && typeof value.lua === "string")
			return value;
	} catch {
		// unreadable: start from the first example
	}
	return null;
}

// A shared link carries the source in its fragment, deflated when the browser
// can: #z=<deflate, base64url> or #s=<utf-8, base64url>.
function toBase64Url(bytes) {
	let binary = "";
	for (let i = 0; i < bytes.length; i += 8192)
		binary += String.fromCharCode(...bytes.subarray(i, i + 8192));
	return btoa(binary).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}
const fromBase64Url = (text) => Uint8Array.from(atob(text.replace(/-/g, "+").replace(/_/g, "/")), (c) => c.charCodeAt(0));

async function pipe(bytes, stream) {
	const out = new Response(new Blob([bytes]).stream().pipeThrough(stream));
	return new Uint8Array(await out.arrayBuffer());
}

async function shareLink(current) {
	const bytes = new TextEncoder().encode(JSON.stringify(current));
	const url = new URL(location.href);
	url.hash = typeof CompressionStream === "function"
		? "z=" + toBase64Url(await pipe(bytes, new CompressionStream("deflate-raw")))
		: "s=" + toBase64Url(bytes);
	return url.href;
}

async function sharedSource() {
	const hash = location.hash.slice(1);
	try {
		if (hash.startsWith("example=")) {
			const entry = EXAMPLES.find((e) => e.id === hash.slice(8));
			return entry ? { entry } : null;
		}
		let bytes;
		if (hash.startsWith("z="))
			bytes = await pipe(fromBase64Url(hash.slice(2)), new DecompressionStream("deflate-raw"));
		else if (hash.startsWith("s="))
			bytes = fromBase64Url(hash.slice(2));
		else
			return null;
		const value = JSON.parse(new TextDecoder().decode(bytes));
		if (typeof value.xml === "string")
			return { xml: value.xml, lua: typeof value.lua === "string" ? value.lua : "" };
	} catch {
		setStatus("The link's layout could not be read, so this is the first example.", "error");
	}
	return null;
}

for (const entry of EXAMPLES) {
	const option = document.createElement("option");
	option.value = entry.id;
	option.textContent = entry.title;
	picker.appendChild(option);
}
picker.addEventListener("change", () => {
	const entry = EXAMPLES.find((e) => e.id === picker.value);
	history.replaceState(null, "", location.pathname + location.search);
	openExample(entry).catch(fail);
});

$("revert").addEventListener("click", () => {
	// setValue is one undo step, so Ctrl+Z brings the edits back
	docs.xml.setValue(pristine.xml);
	docs.lua.setValue(pristine.lua);
	reload();
});

$("share").addEventListener("click", async () => {
	const link = await shareLink(source());
	history.replaceState(null, "", link);
	try {
		await navigator.clipboard.writeText(link);
		setStatus("Link copied", "ok");
	} catch {
		setStatus("The link is in the address bar", "ok");
	}
});

// --- splitter ------------------------------------------------------------

const bench = $("bench");
const splitter = $("splitter");

function setSplit(fraction) {
	const clamped = Math.max(0.2, Math.min(0.8, fraction));
	bench.style.setProperty("--split", clamped.toFixed(4));
	splitter.setAttribute("aria-valuenow", String(Math.round(clamped * 100)));
	try { localStorage.setItem(STORE + "-split", String(clamped)); } catch { /* see save() */ }
	editor.refresh();
}

splitter.setAttribute("aria-valuemin", "20");
splitter.setAttribute("aria-valuemax", "80");
setSplit(Number(localStorage.getItem(STORE + "-split")) || 0.46);

splitter.addEventListener("pointerdown", (e) => {
	splitter.setPointerCapture(e.pointerId);
	bench.classList.add("dragging");
	e.preventDefault();
});
splitter.addEventListener("pointermove", (e) => {
	if (!splitter.hasPointerCapture(e.pointerId))
		return;
	const rect = bench.getBoundingClientRect();
	setSplit((e.clientX - rect.left) / rect.width);
});
const endDrag = () => bench.classList.remove("dragging");
splitter.addEventListener("pointerup", endDrag);
splitter.addEventListener("pointercancel", endDrag);
splitter.addEventListener("keydown", (e) => {
	const now = Number(bench.style.getPropertyValue("--split"));
	if (e.key === "ArrowLeft") setSplit(now - 0.02);
	else if (e.key === "ArrowRight") setSplit(now + 0.02);
	else return;
	e.preventDefault();
});

// --- start -----------------------------------------------------------------

function fail(error) {
	console.error(error);
	stageNote.hidden = false;
	stageNote.textContent = "The preview could not start: " + (error && error.message || error)
		+ ". It needs a browser with WebAssembly; the editor still works.";
	setStatus("No preview", "error");
}

async function start() {
	// Something to read while the library downloads.
	const stored = saved();
	const first = EXAMPLES.find((e) => stored && e.id === stored.example) || EXAMPLES[0];
	if (stored) {
		example = first;
		picker.value = first.id;
		setSource(stored);
	}

	fetchText("schema.json").then((text) => {
		schema = JSON.parse(text);
		const hint = layoutHints(schema);
		editor.setOption("hintOptions", { hint, completeSingle: false });
		editor.on("inputRead", (cm, change) => {
			if (active === "xml" && change.text.length === 1 && change.text[0] === "<")
				cm.showHint();
		});
	}).catch((error) => console.warn("No completion:", error));

	view = await GameGuiView.create($("preview"), {
		engine: "../engine/",
		onLog: addLog,
		onStopped: (text) => {
			stageNote.hidden = false;
			stageNote.textContent = "The library stopped (" + text + "). Reload the page to start it again; your layout is saved.";
			setStatus("Stopped", "error");
		},
	});
	setInterval(() => {
		meter.textContent = view.frameMs ? view.frameMs.toFixed(1) + " ms a frame" : "";
	}, 500);

	const shared = await sharedSource();
	if (shared && shared.entry) {
		await openExample(shared.entry);
	} else if (shared) {
		pristine = await loadExample(example);
		setSource(shared);
		await reload();
	} else if (stored) {
		pristine = await loadExample(example);
		await reload();
	} else {
		await openExample(EXAMPLES[0]);
	}

	// From here on every edit reloads.
	for (const doc of Object.values(docs))
		doc.on("change", scheduleReload);
}

start().catch(fail);
