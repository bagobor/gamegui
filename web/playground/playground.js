// The playground page: an editor for a layout (XML) and its script (Luau) on
// one side, the library drawing them on the other. Every edit reloads the
// layout in the preview.

import { GameGuiView } from "../assets/gamegui-view.js";
import { layoutHints } from "./hints.js";

const FILES = { xml: "playground/layout.xml", lua: "playground/layout.lua" };
const STORE = "gamegui-playground";
const RELOAD_DELAY = 250;	// ms after the last keystroke
const LOAD_TIMEOUT = 8000;	// ms before a library that has not answered is given up on

// Examples marked `packed` are read out of the data the library ships with.
const EXAMPLES = [
	{ id: "hello", title: "Hello window" },
	{ id: "controls", title: "Slider, progress bars, check boxes" },
	{ id: "list", title: "List box filled from script" },
	{ id: "effects", title: "Text outline, glow and shadow" },
	{ id: "layout", title: "Rows and columns placed by layout properties" },
	{ id: "gallery", title: "Every control (the library's test gallery)", packed: "guitest/test" },
];
// The layout the reader wrote, as it was when a link's layout or an example
// took its place.
const PREVIOUS = { id: "previous", title: "Your previous layout" };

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
let busy = false;						// a reload is under way
let reloadAgain = false;				// an edit arrived while one was
let reloading = false;					// log lines wait for the load to end
let fromLink = false;					// the source came from a link and is unedited
let linked = null;						// that source
let answered = null;					// the last source the library answered for
let earlyEdit = false;					// the reader typed before the initial layout arrived
let ready = false;						// start() is through
let opening = 0;						// requests to open a layout: the latest wins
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
}

for (const name of ["xml", "lua"]) {
	const tab = $("tab-" + name);
	tab.addEventListener("click", () => {
		showTab(name);
		editor.focus();
	});
	tab.addEventListener("keydown", (e) => {
		if (e.key !== "ArrowLeft" && e.key !== "ArrowRight")
			return;
		const other = name === "xml" ? "lua" : "xml";
		showTab(other);
		$("tab-" + other).focus();
	});
}

// Puts a source in the editor, which is not an edit: start() tells them apart.
function setSource(source) {
	docs.xml.setValue(source.xml);
	docs.lua.setValue(source.lua);
	docs.xml.clearHistory();
	docs.lua.clearHistory();
}

function source() {
	return { xml: docs.xml.getValue(), lua: docs.lua.getValue() };
}

const same = (a, b) => !!a && !!b && a.xml === b.xml && a.lua === b.lua;
const message = (error) => error && error.message || String(error);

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
// null means the library did not say which files it has: a handler of the
// layout never returns.
async function skipped(text) {
	if (!schema)
		return [];
	const parsed = new DOMParser().parseFromString(text, "application/xml");
	// Elements in document order line up with the tags in the text, once
	// what may quote tags (comments, CDATA sections, processing instructions)
	// is blanked out.
	const bare = text.replace(/<!--[\s\S]*?-->|<!\[CDATA\[[\s\S]*?\]\]>|<\?[\s\S]*?\?>/g, (c) => c.replace(/[^\n]/g, " "));
	const lines = [];
	for (const tag of bare.matchAll(/<[A-Za-z_][\w.-]*/g))
		lines.push(bare.slice(0, tag.index).split("\n").length);

	const found = [];
	const walker = parsed.createTreeWalker(parsed, NodeFilter.SHOW_ELEMENT);
	for (let i = 0, el = walker.nextNode(); el; el = walker.nextNode(), i++) {
		const inChildren = el.parentElement && el.parentElement.tagName === "Children";
		if (inChildren && !Object.hasOwn(schema.windowTypes, el.tagName)) {
			found.push({ line: lines[i], text: "<" + el.tagName + "> is not a window type, so the library skips it" });
			continue;
		}
		const file = inChildren && el.getAttribute("file");
		if (file) {
			if (!fileKnown.has(file)) {
				const has = await answer(view.hasFile(file));
				if (has === null)
					return null;
				if (view.stopped)
					return found;	// no answer, which says nothing about the file
				fileKnown.set(file, has);
			}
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

// What the library answers, or null if it has not within LOAD_TIMEOUT: a
// script of the layout never returns, and nothing can interrupt it.
async function answer(question) {
	let timer;
	const late = new Promise((resolve) => { timer = setTimeout(resolve, LOAD_TIMEOUT, null); });
	const result = await Promise.race([question, late]);
	clearTimeout(timer);
	return result;
}

// Loads the layout the page last set.
const load = () => answer(view.load(FILES.xml));

// A frame that does not come back: a handler of the layout showing never
// returned.
const held = () => view.frameWait() > LOAD_TIMEOUT;

// The layout showing holds the library up: it is not one to show again, or
// to run the next time the page opens.
function disown() {
	if (!lastGood)
		return;
	if (same(lastGood, answered))
		answered = null;
	if (same(lastGood, source()))
		keep(lastGood, true);
	lastGood = null;
}

// Starts the library again if it stopped, or if the layout showing holds it up.
async function revive() {
	const stuck = held();
	if (stuck)
		disown();
	if (stuck || view.stopped) {
		await view.restart();
		stageNote.hidden = true;
	}
}

async function reload() {
	clearTimeout(reloadTimer);
	if (!view)
		return;
	// One at a time: a log line belongs to the load that is under way.
	if (busy) {
		reloadAgain = true;
		return;
	}
	busy = true;
	try {
		do {
			reloadAgain = false;
			await reloadNow();
		} while (reloadAgain);
	} catch (error) {
		console.error(error);
		setStatus("The layout was not reloaded: " + message(error) + ". The next edit tries again.", "error");
	} finally {
		busy = false;
		reloading = false;
	}
}

async function reloadNow() {
	const current = source();

	const problem = xmlProblem(current.xml);
	if (problem) {
		keep(current);
		markLine("xml", problem.line);
		setStatus((problem.line ? "layout.xml, line " + problem.line + ": " : "layout.xml: ")
			+ problem.text + ". The preview keeps the last layout that loaded.", "error");
		return;
	}
	clearMark("xml");
	clearMark("lua");

	await revive();

	// Kept as not loaded until the library answers: a layout that hangs or
	// stops it must not run again the next time the page opens. One it has
	// answered for before needs no such mark.
	if (!same(current, answered))
		keep(current, true);
	reloading = true;
	entries = [];
	view.setFile(FILES.xml, current.xml);
	view.setFile(FILES.lua, current.lua);
	const sent = performance.now();
	const result = await load();
	reloading = false;
	if (!result) {
		// A frame asked for before the load has not come back either: it is
		// the layout showing that holds the library up, so this one gets its
		// turn without it.
		if (lastGood && view.frameWait() > performance.now() - sent) {
			disown();
			await view.restart();
			return reloadNow();
		}
		await recover();
		return;
	}
	if (result.stopped)
		return; // onStopped has said so
	answered = current;
	keep(current);
	// The load's own lines: a frame of the layout that was showing may have
	// logged in the meantime, and those lines are not this layout's.
	entries = (result.log || entries).filter((e) => e.level >= 1);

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
			const restored = await load();
			reloading = false;
			if (!restored) {
				await recover();
				return;
			}
			if (restored.stopped)
				return; // onStopped has said so
			entries = kept;
			renderLog();
		}
		setStatus((firstError ? firstError.text : "The layout did not load")
			+ (lastGood ? ". The preview keeps the last layout that loaded." : ""), "error");
		logEl.open = true;
		return;
	}

	const warnings = await skipped(current.xml);
	if (!warnings) {
		// It loaded, and then a frame of it did not come back.
		answered = null;
		keep(current, true);
		await recover();
		return;
	}
	lastGood = current;
	for (const warning of warnings)
		entries.push({ level: 2, text: "layout.xml, line " + warning.line + ": " + warning.text });
	if (warnings.length)
		markLine("xml", warnings[0].line, "line-warning");
	renderLog();
	if (firstError) {
		setStatus(firstError.text, "error");
		logEl.open = true;
	} else if (warnings.length) {
		setStatus("Line " + warnings[0].line + ": " + warnings[0].text, "warning");
	} else {
		setStatus("Reloaded in " + Math.max(1, Math.round(result.ms)) + " ms", "ok");
	}
}

// The library is stuck in a script, which nothing can interrupt from outside:
// start it again and show the last layout that loaded.
async function recover() {
	await view.restart();
	let shown = false;
	if (lastGood) {
		view.setFile(FILES.xml, lastGood.xml);
		view.setFile(FILES.lua, lastGood.lua);
		reloading = true;
		const again = await load();
		reloading = false;
		shown = !!again && again.ok;
		if (!again) {
			// Now that one does not return either: there is nothing to show.
			lastGood = null;
			await view.restart();
		}
	}
	const text = "The layout did not load within " + LOAD_TIMEOUT / 1000
		+ " seconds (a script that never returns?), so the library was started again";
	entries = [{ level: 3, text }];
	renderLog();
	setStatus(text + (shown ? ". The preview keeps the last layout that loaded." : "."), "error");
	logEl.open = true;
}

// --- examples, persistence, sharing -------------------------------------

async function fetchText(url) {
	const response = await fetch(url);
	if (!response.ok)
		throw new Error(url + ": " + response.status);
	return response.text();
}

async function loadExample(entry) {
	if (entry === PREVIOUS) {
		const mine = saved(STORE + "-previous");
		return { xml: mine ? mine.xml : "", lua: mine ? mine.lua : "" };
	}
	if (entry.packed) {
		// The library holds this one, so it has to be running to hand it over.
		await revive();
		const xml = await answer(view.getFile(entry.packed + ".xml"));
		const lua = xml && await answer(view.getFile(entry.packed + ".lua"));
		if (!xml || lua == null || view.stopped)
			throw new Error("the library did not hand over " + entry.packed + ".xml");
		return { xml, lua };
	}
	const [xml, lua] = await Promise.all([
		fetchText("examples/" + entry.id + ".xml"),
		fetchText("examples/" + entry.id + ".lua"),
	]);
	return { xml, lua };
}

// Opens an example. `how` says what becomes of the layout it replaces: "pick"
// is the reader's choice in the list, and keeps a layout they wrote within
// reach; "link" leaves the store alone until the first edit (see keep()).
async function openExample(entry, how = "") {
	const turn = ++opening;
	const text = await loadExample(entry).catch((error) => {
		if (turn === opening)
			throw error;
	});
	if (turn !== opening)
		return;	// another layout was asked for in the meantime
	if (!ready && earlyEdit && how !== "pick") {
		if (entry === example)
			pristine = text;	// Revert still needs the example that finished loading
		return;
	}
	if (how === "pick") {
		moveOn();
		history.replaceState(null, "", location.pathname + location.search);
	}
	fromLink = how === "link";
	if (fromLink)
		linked = text;
	example = entry;
	picker.value = entry.id;
	pristine = text;
	$("revert").disabled = false;
	setSource(pristine);
	showTab("xml");
	await reload();
}

// The example's own text, for Revert. The reader's layout does not wait on
// it: without it there is nothing to revert to, and that is all.
async function ownText() {
	try {
		pristine = await loadExample(example);
	} catch (error) {
		console.warn(error);
		$("revert").disabled = true;
	}
}

function notOpened(error) {
	console.error(error);
	picker.value = example.id;
	setStatus("The layout could not be opened: " + message(error), "error");
}

// The browser may deny the page its storage, and reading it then throws as
// writing does: the page works without it.
function recall(key) {
	try {
		return localStorage.getItem(key);
	} catch {
		return null;
	}
}

function remember(key, value) {
	try {
		localStorage.setItem(key, value);
	} catch {
		// denied, or the store is full
	}
}

// unloaded marks a source the library has not answered for yet; edited, one
// that is not its example's own text.
function save(current, unloaded = false) {
	remember(STORE, JSON.stringify({
		example: example.id, ...current, edited: !same(current, pristine),
		...(unloaded ? { unloaded: true } : {}),
	}));
}

// A link's layout is not the reader's own until they edit it: until then it
// leaves what they had in the store alone.
function keep(current, unloaded = false) {
	if (!fromLink)
		save(current, unloaded);
}

function saved(key = STORE) {
	try {
		const value = JSON.parse(recall(key) || "null");
		if (value && typeof value.xml === "string" && typeof value.lua === "string")
			return value;
	} catch {
		// unreadable: start from the first example
	}
	return null;
}

// What the reader wrote moves to the example list when another layout takes
// its place in the store, unless it is the link's own layout.
function keepPrevious() {
	const mine = saved();
	if (!mine || mine.edited === false || same(mine, linked))
		return;
	remember(STORE + "-previous", JSON.stringify(mine));
	offerPrevious();
}

function offerPrevious() {
	if (!saved(STORE + "-previous") || picker.querySelector('option[value="' + PREVIOUS.id + '"]'))
		return;
	const option = document.createElement("option");
	option.value = PREVIOUS.id;
	option.textContent = PREVIOUS.title;
	picker.appendChild(option);
}

// The reader moves on from a link's layout: it is theirs from here.
function leaveLink() {
	if (fromLink) {
		fromLink = false;
		keepPrevious();
	}
}

// The reader picks another layout. The one in the editor is in the store
// already, short of the last keystrokes, unless it is a link's.
function moveOn() {
	if (fromLink) {
		leaveLink();
		return;
	}
	const mine = saved();
	save(source(), !!mine && !!mine.unloaded);
	keepPrevious();
}

function edited() {
	leaveLink();
	// A link left in the address bar would put its layout back over these
	// edits when the page is next loaded.
	if (location.hash)
		history.replaceState(null, "", location.pathname + location.search);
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

// What the link in the address bar carries: { entry } for an example,
// { xml, lua } for a layout, null if there is no link. Throws if there is one
// that cannot be read.
async function sharedSource() {
	const hash = location.hash.slice(1);
	if (hash.startsWith("example=")) {
		const entry = EXAMPLES.find((e) => e.id === hash.slice(8));
		if (!entry)
			throw new Error("no example " + hash.slice(8));
		return { entry };
	}
	let bytes;
	if (hash.startsWith("z="))
		bytes = await pipe(fromBase64Url(hash.slice(2)), new DecompressionStream("deflate-raw"));
	else if (hash.startsWith("s="))
		bytes = fromBase64Url(hash.slice(2));
	else
		return null;
	const value = JSON.parse(new TextDecoder().decode(bytes));
	if (!value || typeof value.xml !== "string")
		throw new Error("no layout in the link");
	return { xml: value.xml, lua: typeof value.lua === "string" ? value.lua : "" };
}

// Shows a link's layout, which is not saved until it is edited.
async function openShared(shared) {
	if (shared.entry)
		return openExample(shared.entry, "link");
	++opening;
	fromLink = true;
	linked = shared;
	setSource(shared);
	showTab("xml");
	await reload();
}

function unreadableLink() {
	history.replaceState(null, "", location.pathname + location.search);
	setStatus("The link's layout could not be read, so it was not opened.", "warning");
}

// A link pasted into the address bar of the open page changes the fragment
// only, and the browser loads nothing for that.
window.addEventListener("hashchange", async () => {
	if (!ready)
		return;	// start() reads the link itself
	let shared;
	try {
		shared = await sharedSource();
	} catch {
		unreadableLink();
		return;
	}
	if (shared)
		openShared(shared).catch(notOpened);
});

for (const entry of EXAMPLES) {
	const option = document.createElement("option");
	option.value = entry.id;
	option.textContent = entry.title;
	picker.appendChild(option);
}
picker.addEventListener("change", () => {
	const entry = picker.value === PREVIOUS.id ? PREVIOUS : EXAMPLES.find((e) => e.id === picker.value);
	openExample(entry, "pick").catch(notOpened);
});

$("revert").addEventListener("click", () => {
	// setValue is one undo step, so Ctrl+Z brings the edits back
	docs.xml.setValue(pristine.xml);
	docs.lua.setValue(pristine.lua);
	edited();
	reload();
});

$("share").addEventListener("click", async () => {
	const link = await shareLink(source());
	try {
		await navigator.clipboard.writeText(link);
		setStatus("Link copied", "ok");
	} catch {
		// No clipboard: the address bar holds the link until the next edit.
		history.replaceState(null, "", link);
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
	remember(STORE + "-split", String(clamped));
	editor.refresh();
}

splitter.setAttribute("aria-valuemin", "20");
splitter.setAttribute("aria-valuemax", "80");
setSplit(Number(recall(STORE + "-split")) || 0.46);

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
	offerPrevious();
	const stored = saved();
	const first = [...EXAMPLES, PREVIOUS].find((e) => stored && e.id === stored.example
		&& picker.querySelector('option[value="' + e.id + '"]')) || EXAMPLES[0];
	if (stored) {
		example = first;
		picker.value = first.id;
		setSource(stored);
		if (!stored.unloaded)
			answered = { xml: stored.xml, lua: stored.lua };
	}

	// Watch both documents before waiting for the engine or the first
	// example. A delayed download must never overwrite a reader's edits.
	for (const doc of Object.values(docs)) {
		doc.on("change", (_, change) => {
			if (change.origin === "setValue")
				return;
			edited();
			if (ready) {
				scheduleReload();
			} else {
				earlyEdit = true;
				keep(source());
			}
		});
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
			stageNote.textContent = "The library stopped (" + text + "). The next edit starts it again; your layout is saved.";
			setStatus("Stopped", "error");
		},
	});
	setInterval(() => {
		meter.textContent = view.frameMs ? view.frameMs.toFixed(1) + " ms a frame" : "";
		// Between reloads nothing else would notice a handler that never returns.
		if (!busy && lastGood && held()) {
			disown();
			setStatus("The layout has not answered for " + LOAD_TIMEOUT / 1000
				+ " seconds (a handler that never returns?). The next edit starts the library again.", "error");
		}
	}, 500);

	let shared = null;
	let unreadable = false;
	try {
		shared = await sharedSource();
	} catch {
		unreadable = true;
	}
	// The library runs: a layout that cannot be opened is no reason to give
	// the page up, and the next one may well open.
	try {
		if (earlyEdit) {
			await ownText();
		} else if (shared) {
			if (!shared.entry)
				await ownText();
			if (!earlyEdit)
				await openShared(shared);
		} else if (stored && stored.unloaded) {
			// The library never answered for this source: it hung or stopped.
			await ownText();
			setStatus("This layout did not finish loading last time, so it has not been run. The next edit, or Ctrl+Enter, loads it.", "warning");
		} else if (stored) {
			await ownText();
			if (!earlyEdit)
				await reload();
		} else {
			await openExample(EXAMPLES[0]);
		}
		if (unreadable)
			unreadableLink();
	} catch (error) {
		notOpened(error);
	}

	ready = true;
	if (earlyEdit)
		await reload();
}

start().catch(fail);
