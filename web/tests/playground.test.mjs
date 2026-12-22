import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { setImmediate } from "node:timers/promises";
import { GameGuiView } from "../assets/gamegui-view.js";

const read = (path) => readFileSync(new URL(path, import.meta.url), "utf8");

test("the editor knows every registered window type and its templates", () => {
	const schema = JSON.parse(read("../playground/schema.json"));
	const manager = read("../../src/guilib/src/windowmanager.cpp");
	const names = [...manager.matchAll(/registerCreator<(\w+)>/g)].map((m) => m[1]);
	assert.ok(names.length > 0);
	assert.deepEqual(Object.keys(schema.windowTypes).sort(), names.sort());
	for (const name of names) {
		const file = schema.windowTypes[name].template;
		if (!file) continue;
		assert.ok(schema.templates.includes(file), file);
		assert.equal(schema.templateTypes[file], name);
		read("../../bin/data/" + file.replaceAll("\\", "/"));
	}
});

// Simulate a first visit while the WebAssembly engine is still loading.
async function startup(t, delay) {
	const docs = [];
	const storage = new Map();
	const files = new Map();
	let finish;
	const loading = new Promise((resolve) => { finish = resolve; });
	const view = {
		setFile: (name, value) => files.set(name, value), frameWait: () => 0,
		load: async () => ({ ok: true, ms: 1, log: [] }),
	};
	t.mock.method(GameGuiView, "create", async () => {
		if (delay === "engine")
			await loading;
		return view;
	});
	t.mock.method(globalThis, "setInterval", () => {});
	const element = () => ({
		addEventListener() {}, setAttribute() {}, appendChild() {}, querySelector() { return null; },
		style: { setProperty() {} }, dataset: {},
	});
	globalThis.document = { getElementById: element, createElement: element };
	globalThis.window = { addEventListener() {} };
	globalThis.localStorage = { getItem: (key) => storage.get(key), setItem: (key, value) => storage.set(key, value) };
	globalThis.location = { hash: "" };
	globalThis.NodeFilter = { SHOW_ELEMENT: 1 };
	globalThis.DOMParser = class {
		parseFromString() { return { querySelector() { return null; }, createTreeWalker: () => ({ nextNode: () => null }) }; }
	};
	globalThis.fetch = async (url) => {
		if (delay === "example" && url.endsWith(".xml"))
			await loading;
		return { ok: true, text: async () => url.endsWith(".json") ? "{}" : "<root/>" };
	};
	globalThis.CodeMirror = () => ({ setOption() {}, refresh() {}, swapDoc() {}, on() {} });
	CodeMirror.Doc = () => {
		let value = "";
		const doc = {
			on(name, fn) { this[name] = fn; },
			getValue: () => value,
			setValue(v, origin = "setValue") { value = v; this.change?.(this, { origin }); },
			clearHistory() {},
		};
		docs.push(doc);
		return doc;
	};

	await import("../playground/playground.js?" + delay);
	await setImmediate();
	const xml = "<root><Children/></root>";
	const lua = "print(123)";
	docs[0].setValue(xml, "paste");
	docs[1].setValue(lua, "+input");
	finish();
	await setImmediate();
	assert.deepEqual(docs.map((doc) => doc.getValue()), [xml, lua]);
	assert.equal(files.get("playground/layout.xml"), xml);
	assert.equal(files.get("playground/layout.lua"), lua);
	const saved = JSON.parse(storage.get("gamegui-playground"));
	assert.equal(saved.xml, xml);
	assert.equal(saved.lua, lua);
	assert.ok(saved.edited);
}

test("edits during engine startup reach storage and the preview", (t) => startup(t, "engine"));
test("edits while downloading the first example survive its arrival", (t) => startup(t, "example"));
