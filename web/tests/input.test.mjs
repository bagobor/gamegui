import assert from "node:assert/strict";
import { test } from "node:test";
import { GameGuiView } from "../assets/gamegui-view.js";

// Exercise the same field events a touch keyboard sends, including the
// selection before the change and the browser's final caret.
function edit(before, start, end, inputType, value, caret, password = false) {
	const events = {};
	const field = {
		value: before, selectionStart: start, selectionEnd: end,
		setAttribute() {}, addEventListener(name, listener) { events[name] = listener; },
	};
	globalThis.document = { createElement: () => field, body: { appendChild() {} } };
	const sent = [];
	const view = Object.create(GameGuiView.prototype);
	view.hide = () => {};
	view.send = (msg) => sent.push(msg);
	view.makeField({ password });
	view.fieldSent = 0;
	view.fieldValue = field.value = before;
	events.beforeinput?.({ inputType });
	field.value = value;
	field.selectionStart = field.selectionEnd = caret;
	events.input({ inputType });
	assert.equal(sent.length, 1);
	const msg = sent[0];
	assert.equal(msg.op, "textEdit");
	assert.equal(msg.caret, caret);
	assert.equal(msg.anchor, caret);
	return [msg.start, msg.end, msg.text];
}

test("password deletion uses the edit position within identical mask characters", () => {
	assert.deepEqual(edit("***", 2, 2, "deleteContentBackward", "**", 1, true), [1, 2, ""]);
	assert.deepEqual(edit("***", 1, 1, "deleteContentForward", "**", 1, true), [1, 2, ""]);
	assert.deepEqual(edit("*****", 1, 3, "deleteByCut", "***", 1, true), [1, 3, ""]);
});

test("typing a literal asterisk can replace an identically masked password character", () => {
	assert.deepEqual(edit("***", 1, 2, "insertText", "***", 2, true), [1, 2, "*"]);
	assert.deepEqual(edit("***", 1, 1, "insertText", "****", 2, true), [1, 1, "*"]);
});

test("password autofill can replace the entire value without a selection", () => {
	assert.deepEqual(edit("***", 3, 3, "insertReplacementText", "new", 3, true), [0, 3, "new"]);
});

test("a changed combining mark or emoji modifier preserves the full character", () => {
	assert.deepEqual(edit("aéb", 1, 3, "insertText", "aèb", 3), [1, 3, "è"]);
	assert.deepEqual(edit("👍🏻!", 0, 4, "insertText", "👍🏿!", 4), [0, 4, "👍🏿"]);
	assert.deepEqual(edit("👍🏻!", 0, 4, "insertText", "👋🏻!", 4), [0, 4, "👋🏻"]);
	assert.deepEqual(edit("é", 2, 2, "deleteContentBackward", "e", 1), [0, 2, "e"]);
	assert.deepEqual(edit("e", 1, 1, "insertText", "é", 2), [0, 1, "é"]);
});

test("ordinary typing and deletion keep their narrow undo ranges", () => {
	assert.deepEqual(edit("abc", 1, 1, "insertText", "aXbc", 2), [1, 1, "X"]);
	assert.deepEqual(edit("a👍b", 3, 3, "deleteContentBackward", "ab", 1), [1, 3, ""]);
});
