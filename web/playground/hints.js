// Completion for layout XML, from schema.json (window types, their
// properties, events and templates). What is offered depends on where the
// cursor is in the tree: window types under <Children>, a type's properties
// under its <Properties>, and so on.

const SECTIONS = ["Properties", "Events", "Children", "Style"];

// The schema lists names as strings, as objects with a name, or as the keys
// of an object; all three read the same here.
function names(list) {
	if (!list)
		return [];
	if (Array.isArray(list))
		return list.map((item) => typeof item === "string" ? item : item && item.name).filter(Boolean);
	return Object.keys(list);
}

export function layoutHints(schema) {
	const types = schema.windowTypes || {};
	const typeNames = Object.keys(types);
	const values = schema.propertyValues || {};

	const properties = (type) => [...new Set([...names(types[type] && types[type].properties), ...names(schema.commonProperties)])];
	const events = (type) => [...new Set([...names(types[type] && types[type].events), ...names(schema.commonEvents)])];

	// The open elements around the cursor, innermost first.
	function ancestors(cm, token) {
		const inner = CodeMirror.innerMode(cm.getMode(), token.state).state;
		const chain = [];
		for (let context = inner.context; context; context = context.prev)
			chain.push(context.tagName);
		return chain;
	}

	function children(chain) {
		const [parent, grandparent] = chain;
		if (parent === undefined)
			return ["root"];
		if (parent === "root")
			return ["Children", "Properties", "Events"];
		if (parent === "Children")
			return typeNames;
		if (parent === "Properties" || parent === "Style")
			return properties(grandparent);
		if (parent === "Events")
			return events(grandparent);
		if (types[parent])
			return SECTIONS;
		return [];
	}

	return function hint(cm) {
		if (cm.getMode().name !== "xml")
			return null;
		const cursor = cm.getCursor();
		const token = cm.getTokenAt(cursor);
		const inner = CodeMirror.innerMode(cm.getMode(), token.state).state;
		const chain = ancestors(cm, token);
		const line = cm.getLine(cursor.line);
		const before = line.slice(0, cursor.ch);

		let list = [];
		let from = cursor.ch;
		let wrap = (text) => text;

		const openTag = before.match(/<([\w.]*)$/);
		const attribute = before.match(/<(\w+)(?:\s+[\w:]+="[^"]*")*\s+([\w:]*)$/);
		const attributeValue = before.match(/<(\w+)[^<>]*\s([\w:]+)="([^"]*)$/);
		const text = before.match(/<(\w+)(?:\s[^<>]*)?>([^<>]*)$/);

		if (openTag) {
			// The tag being typed is not among its own ancestors yet.
			from = cursor.ch - openTag[1].length;
			list = children(chain);
		} else if (attributeValue) {
			const [, tag, name, typed] = attributeValue;
			from = cursor.ch - typed.length;
			if (name === "file" && types[tag]) {
				const own = types[tag].template;
				list = [...new Set([own, ...names(schema.templates)].filter(Boolean))];
			} else if (name === "state" && tag === "Style") {
				// several states, a space apart: complete the last
				const word = typed.match(/[\w]*$/)[0];
				from = cursor.ch - word.length;
				list = names(schema.styleStates);
			}
		} else if (attribute) {
			const [, tag, typed] = attribute;
			from = cursor.ch - typed.length;
			if (types[tag]) {
				list = names(schema.windowAttributes || ["name", "file"]);
				wrap = (name) => name + '=""';
			} else if (tag === "Style") {
				list = ["state"];
				wrap = (name) => name + '=""';
			}
		} else if (text && inner.tagName == null) {
			// Inside a property element: its fixed values, if it has any.
			const [, tag, typed] = text;
			const word = typed.match(/[\w.]*$/)[0];
			from = cursor.ch - word.length;
			list = tag === "Font" ? names(schema.fonts) : names(values[tag]);
		}

		const typed = line.slice(from, cursor.ch).toLowerCase();
		const matches = list.filter((item) => item.toLowerCase().startsWith(typed));
		if (!matches.length)
			return null;
		return {
			list: matches.map((item) => ({ text: wrap(item), displayText: item })),
			from: CodeMirror.Pos(cursor.line, from),
			to: cursor,
		};
	};
}
