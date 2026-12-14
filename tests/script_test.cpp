// Headless check of the Luau script bindings: builds a gui::System on a
// render device that draws nothing, loads the sample layout with its scripts,
// drives a few frames and input events, and runs assertions written in Luau.
// Any error the library logs fails the test.

#include "guilib.h"
#include "src/events.h"
#include "src/menu.h"
#include "src/textshaper.h"
#include "test_support.h"

#include <algorithm>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

// AddressSanitizer, when the test is built with it (see PoisonedMemory)
#if defined(__SANITIZE_ADDRESS__)
#	define TEST_HAS_ASAN 1
#elif defined(__has_feature)
#	if __has_feature(address_sanitizer)
#		define TEST_HAS_ASAN 1
#	endif
#endif
#ifdef TEST_HAS_ASAN
#	include <sanitizer/asan_interface.h>
#endif

using namespace test_support;

namespace
{
	// Assertions on what scripts see. 'this' is the window the chunk runs for.
	const char* const s_checks = R"lua(
		assert(this ~= nil, "'this' is not set")
		assert(this.name == "TestWindow", "bound property on 'this'")

		-- name is writable on every window class, Button included
		local button = this:find("TestButton")
		assert(button ~= nil, "find TestButton")
		button.name = "RenamedButton"
		assert(button.name == "RenamedButton", "Button name is writable")
		button.name = "TestButton"
		assert(gui ~= nil and render ~= nil and log ~= nil, "globals")

		-- script-defined fields live on the window, next to the bound members
		assert(this.script_value == nil)
		this.script_value = 42
		this.script_table = { greeting = "hello" }
		assert(this.script_value == 42 and this.script_table.greeting == "hello")
		this.visible = false
		assert(this.visible == false, "bound property is still a property")
		this.visible = true

		-- windows come back as their real class, no cast needed
		local edit = this:find("TestSubWindow.TestSubEditWindow")
		assert(edit ~= nil, "find")
		assert(edit.password == true, "Editbox member through a BaseWindow pointer")
		edit.text = "typed by a script"
		assert(to_editbox(edit).text == "typed by a script")
		assert(edit.parent.name == "TestSubWindow")
		assert(edit.parent.parent.script_value == 42, "same window, same fields")

		-- value types and enumerators
		local r = Rect(1, 2, 30, 40)
		assert(r.width == 29 and r.height == 38)
		local p = Point(3, 4)
		assert(p.x == 3 and p.y == 4)
		assert(EventArgs.Up ~= nil and EventArgs.Down ~= nil and EventArgs.Up ~= EventArgs.Down)
		assert(EventArgs.Left ~= nil and Font.LeftAligned ~= nil and Button.Normal ~= nil)
		assert(Image.Stretch ~= nil)

		-- scripts may hang their own fields on value objects too
		r.note = "mine"
		assert(r.note == "mine" and Rect(0, 0, 1, 1).note == nil)
		render:drawText(gui:getWindowManager():getFont("default"), "text", r, r, Font.LeftAligned, Color(1, 0, 1, 1))

		-- text effects: none by default, set from XML or from scripts
		local plain = this:find("LabelLeft")
		assert(plain.textOutlineColor.a == 0 and plain.textGlowColor.a == 0 and plain.textShadowColor.a == 0, "no effects by default")
		local glow = gui:find("TextEffects.FxGlow")
		assert(glow ~= nil and glow.textGlowSize == 5 and glow.textGlowColor.b == 1, "glow from XML")
		local shadow = gui:find("TextEffects.FxShadow")
		assert(shadow.textShadowOffset.x == 3 and shadow.textShadowOffset.y == 3 and shadow.textShadowSoftness == 2, "shadow from XML")
		assert(gui:find("TextEffects.FxOutline").textOutlineWidth == 1.5, "outline from XML")
		plain.textOutlineColor = Color(0, 0, 0, 1)
		plain.textOutlineWidth = 2
		plain.textShadowColor = Color(0, 0, 0, 0.5)
		plain.textShadowOffset = Point(1.5, 2)
		plain.textShadowSoftness = 3
		assert(plain.textOutlineColor.a == 1 and plain.textOutlineWidth == 2, "outline from a script")
		assert(plain.textShadowOffset.x == 1.5 and plain.textShadowOffset.y == 2 and plain.textShadowSoftness == 3, "shadow from a script")

		-- text effects as a value, for render:drawText
		local fx = TextEffects()
		assert(not fx:any() and fx:extent() == 0, "a new TextEffects draws nothing")
		fx.outlineColor = Color(0, 0, 0, 1)
		fx.outlineWidth = 1.5
		fx.shadowColor = Color(0, 0, 0, 0.5)
		fx.shadowOffset = Point(2, -1)
		assert(fx:any() and fx.outlineWidth == 1.5 and fx.outlineColor.a == 1 and fx.shadowOffset.y == -1, "TextEffects fields")
		assert(fx:extent() == 1.5 + 1.5 + 2, "extent: outline, default softness, largest offset")
		local copy = TextEffects(fx)
		copy.outlineWidth = 3
		local colour = fx.outlineColor
		colour.a = 0.25
		assert(fx.outlineWidth == 1.5 and fx.outlineColor.a == 1, "copies and colours are separate values")

		-- a window's effects come back as a copy, and can be set all at once
		local all = gui:find("TextEffects.FxAll").textEffects
		assert(all.outlineWidth == 1 and all.glowSize == 4 and all.shadowSoftness == 2.5 and all.shadowOffset.y == 3, "a window's effects")
		all.glowSize = 2
		assert(gui:find("TextEffects.FxAll").textGlowSize == 4, "textEffects is a copy")
		local outlined = gui:find("TextEffects.FxOutline")
		local saved = outlined.textEffects
		outlined.textEffects = fx
		assert(outlined.textOutlineWidth == 1.5 and outlined.textShadowOffset.x == 2, "textEffects sets them all")
		outlined.textEffects = saved
		assert(outlined.textShadowColor.a == 0 and outlined.textOutlineWidth == 1.5, "and puts them back")

		-- render:drawText draws them: the first draw with effects makes the
		-- font's distance fields for those glyphs (nothing has drawn this font
		-- with effects yet); nil or effects that draw nothing make none
		local big = gui:getWindowManager():getFont("bigdefault")
		local wide = Rect(0, 0, 400, 40)
		local word = "Shield"
		render:drawText(big, word, wide, wide, Font.LeftAligned, Color(1, 1, 1, 1), nil)
		local plainBytes = gui:memoryStats().fonts.bytes
		render:drawText(big, word, wide, wide, Font.LeftAligned, Color(1, 1, 1, 1), TextEffects())
		render:drawText(big, word, wide, wide, Font.LeftAligned, Color(1, 1, 1, 1))
		assert(gui:memoryStats().fonts.bytes == plainBytes, "no fields without effects")
		render:drawText(big, word, wide, wide, Font.LeftAligned, Color(1, 1, 1, 1), fx)
		assert(gui:memoryStats().fonts.bytes > plainBytes, "render:drawText draws effects")

		-- memory statistics reach scripts
		local mem = gui:memoryStats()
		assert(mem.fonts.count > 0 and mem.fonts.bytes > 0, "font memory")
		assert(mem.imagesets.count > 0 and mem.imagesets.bytes > 0, "imageset memory")
		assert(mem.textures.count > 0 and mem.scriptBytes > 0)
		assert(mem.drawCaches.count >= 0 and mem.drawCaches.bytes >= 0, "draw cache memory")
		assert(mem.total == mem.textures.bytes + mem.cachedTextures.bytes + mem.fonts.bytes
			+ mem.imagesets.bytes + mem.drawCaches.bytes + mem.scriptBytes, "total")

		log:msg("script checks passed")
	)lua";

	// What System::getMemoryStats() must report for the loaded sample.
	// The standard libraries and the bindings are locked; scripts share one
	// environment in which they may add globals but not replace built-in ones.
	int checkSandbox(gui::System& system)
	{
		int failures = 0;
		gui::ScriptSystem& scripts = system.getScriptSystem();
		if (!scripts.isSandboxed())
		{
			printf("FAIL: the GUI's own Lua state is not sandboxed\n");
			return 1;
		}

		// Each of these must fail, and must leave the built-in as it was.
		const char* const refused[] = {
			"string.upper = nil",
			"math = nil",
			"gui = nil",
			"FrameWindow = {}",
			"_G.print = nil",
			"rawset(_G, 'print', nil)",
			"setmetatable(_G, nil)",
			"getmetatable('').__index = {}",
			"rawset = nil",
			"_G = nil; _G.print = nil",
		};
		for (const char* chunk : refused)
		{
			if (scripts.ExecuteString(chunk, "sandbox_refused"))
			{
				printf("FAIL: the sandbox allowed: %s\n", chunk);
				++failures;
			}
		}

		// Clearing _G must not uncover anything that can hide a built-in.
		scripts.ExecuteString("_G = nil", "sandbox_clear_g");
		if (scripts.ExecuteString("rawset(_G, 'print', nil)", "sandbox_refused"))
		{
			printf("FAIL: rawset hid a built-in after _G was cleared\n");
			++failures;
		}
		{
			lua_State* S = scripts.getLuaState();
			gui::pushScriptEnvironment(S);
			lua_pushvalue(S, -1);
			lua_rawsetfield(S, -2, "_G");
			lua_pop(S, 1);
		}

		const char* const allowed =
			"assert(getfenv == nil and setfenv == nil, 'getfenv and setfenv are removed')\n"
			"assert(string.upper('a') == 'A' and type(math.max) == 'function' and gui ~= nil)\n"
			"assert(print ~= nil and getmetatable('').__index == string)\n"
			"assert(getmetatable(gui) == false and getmetatable(FrameWindow) == false, 'binding metatables are hidden')\n"
			"assert(getmetatable(gui:find('TestWindow')) == false, 'window metatables are hidden')\n"
			"SandboxProbe = { n = 1 }\n"
			"local t = {} rawset(t, 'a', 1) assert(t.a == 1)\n"
			"rawset(_G, 'SandboxRaw', 2)\n";
		if (!scripts.ExecuteString(allowed, "sandbox_allowed"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}

		// Globals a script adds are seen by every later script and handler.
		if (!scripts.ExecuteString("assert(SandboxProbe.n == 1 and SandboxRaw == 2)", "sandbox_shared"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}

		// A bound property is read when a function runs, not when it was loaded
		// (as an event handler defined once in a script file and called often).
		if (!scripts.ExecuteString("function SandboxReadCursor() return gui.cursor.position.x end", "sandbox_live"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}
		const std::string readCursor = "SandboxCursorX = SandboxReadCursor()";
		lua_State* L = scripts.getLuaState();
		for (int x : { 10, 20 })
		{
			system.getCursor().setPosition(gui::point(float(x), 5.f));
			if (!scripts.ExecuteString(readCursor, "sandbox_live"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
				break;
			}
			gui::pushScriptEnvironment(L);
			lua_getfield(L, -1, "SandboxCursorX");
			const double seen = lua_tonumber(L, -1);
			lua_pop(L, 2);
			const double expected = system.getCursor().getPosition().x;
			if (seen != expected)
			{
				printf("FAIL: gui.cursor.position.x read %g, the cursor is at %g\n", seen, expected);
				++failures;
			}
		}
		return failures;
	}

	// Evaluate with keep, fields and releaseValue: the DevTools Console's
	// expandable values.
	int checkValueHandles(gui::System& system)
	{
		int failures = 0;
		gui::ScriptSystem& scripts = system.getScriptSystem();
		auto check = [&](bool ok, const char* what) {
			if (!ok)
			{
				printf("FAIL: value handles: %s\n", what);
				++failures;
			}
			return ok;
		};
		const size_t before = scripts.keptValues();
		const gui::EvalResult t = scripts.Evaluate("{b = 2, a = 1, 10, 20}", "t", 5.0, true);
		check(t.ok && t.type == "table" && t.ref != 0 && scripts.keptValues() == before + 1, "a table is kept");
		std::vector<gui::ValueField> f;
		if (check(scripts.fields(t.ref, f, false) && f.size() == 4, "a table's four fields"))
		{
			check(f[0].name == "1" && f[1].name == "2" && f[2].name == "a" && f[3].name == "b", "the array part first, then keys sorted");
			check(f[0].value.text == "10" && f[1].value.text == "20" && f[2].value.text == "1" && f[3].value.text == "2" && f[0].value.type == "number" && f[0].value.ref == 0,
				"each field described as Evaluate describes");
		}
		bool overflow = false;
		check(scripts.fields(t.ref, f, false, 2, &overflow) && overflow && f.size() == 2 && f.back().name == "2",
			"a limited listing reports overflow and preserves key order");
		check(scripts.fields(t.ref, f, false, 4, &overflow) && !overflow && f.size() == 4,
			"a complete listing does not report overflow");
		scripts.releaseValue(t.ref);
		check(!scripts.fields(t.ref, f, false) && scripts.keptValues() == before, "a released value is gone");
		scripts.releaseValue(t.ref);
		scripts.releaseValue(0);
		check(scripts.keptValues() == before, "releasing twice, or 0, changes nothing");

		check(scripts.Evaluate("1 + 1", "n", 5.0, true).ref == 0 && scripts.Evaluate("{}", "n").ref == 0,
			"a number, or a run that keeps nothing, gets no ref");

		const gui::EvalResult self = scripts.Evaluate("local t = {} t.self = t return t", "s", 5.0, true);
		if (check(scripts.fields(self.ref, f, true) && f.size() == 1, "a table that holds itself"))
		{
			check(f[0].name == "self" && f[0].value.type == "table" && f[0].value.ref != 0 && f[0].value.ref != self.ref,
				"its field gets a ref of its own, and nothing recurses");
			scripts.releaseValue(f[0].value.ref);
		}
		scripts.releaseValue(self.ref);

		const gui::EvalResult big = scripts.Evaluate("local t = {} for i = 1, 100000 do t[i] = i end return t", "big", 5.0, true);
		check(big.text == "table (500+ entries)", "a large table description has a capped entry count");
		check(scripts.fields(big.ref, f, false) && f.size() == gui::ScriptSystem::kMaxProperties && f.back().name == "500",
			"a big table gives the first kMaxProperties fields");
		scripts.releaseValue(big.ref);

		const auto start = std::chrono::steady_clock::now();
		const gui::EvalResult loop = scripts.Evaluate(
			"local p = newproxy(true) getmetatable(p).__tostring = function() while true do end end return {ok = 1, bad = p}", "loop", 5.0, true);
		const bool listed = scripts.fields(loop.ref, f, false);
		const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		if (check(listed && f.size() == 2 && took < 3.0, "a looping __tostring is cut short"))
			check(f[0].name == "bad" && !f[0].value.ok && !f[0].value.error.empty() && f[1].name == "ok" && f[1].value.text == "1",
				"the looping field is an error, the other intact");
		scripts.releaseValue(loop.ref);

		// many looping fields share one budget: the expand stays short, and
		// the fields past it say so
		const auto manyStart = std::chrono::steady_clock::now();
		const gui::EvalResult many = scripts.Evaluate("local p = newproxy(true) getmetatable(p).__tostring = function() while true do end end "
													  "local t = {} for i = 1, 5 do t[i] = p end return t",
			"loops", 5.0, true);
		const bool manyListed = scripts.fields(many.ref, f, false);
		const double manyTook = std::chrono::duration<double>(std::chrono::steady_clock::now() - manyStart).count();
		if (check(manyListed && f.size() == 5 && manyTook < 3.5, "five looping fields take one budget, not five"))
			check(!f[4].value.ok && f[4].value.error.find("out of time") != std::string::npos, "a field past the budget is not described");
		scripts.releaseValue(many.ref);

		// past the budget a string or a number is still told: no Luau runs
		// for it, though strings have a metatable
		const gui::EvalResult mixed = scripts.Evaluate("local p = newproxy(true) getmetatable(p).__tostring = function() while true do end end "
													   "return {a = p, b = 'text', c = 7, d = setmetatable({1, 2}, {__tostring = function() while true do end end})}",
			"mixed", 5.0, true);
		if (check(scripts.fields(mixed.ref, f, false) && f.size() == 4, "a looping field, two plain ones and a table with a metatable"))
		{
			check(f[1].value.ok && f[1].value.text == "text" && f[2].value.ok && f[2].value.text == "7",
				"plain fields past the budget are described");
			check(f[3].value.ok && f[3].value.text == "table (2 entries)",
				"a table with a metatable past the budget is told by its entries: no Luau runs for it");
		}
		scripts.releaseValue(mixed.ref);
		check(scripts.keptValues() == before, "nothing left kept");
		return failures;
	}

	// ScriptSystem::Evaluate, as the DevTools console runs what is typed:
	// an expression's value, a statement, an error, a loop that never ends
	// and the sandbox, which holds for it as for any script.
	int checkEvaluate(gui::System& system)
	{
		int failures = 0;
		gui::ScriptSystem& scripts = system.getScriptSystem();
		auto expect = [&](const char* source, bool ok, const char* type, const std::string& text, const char* name) {
			const gui::EvalResult r = scripts.Evaluate(source, "console");
			if (r.ok != ok || (ok && (r.type != type || r.text != text)) || (!ok && r.error.empty()))
			{
				printf("FAIL: evaluate %s: %s gave ok %d, type %s, text \"%s\", error \"%s\"\n", name, source, r.ok,
					r.type.c_str(), r.text.c_str(), r.error.c_str());
				++failures;
			}
			return r;
		};
		auto expectError = [&](const char* source, const char* part, const char* name, double timeout = 5.0) {
			const gui::EvalResult r = scripts.Evaluate(source, "console", timeout);
			if (r.ok || r.error.find(part) == std::string::npos)
			{
				printf("FAIL: evaluate %s: %s gave ok %d, error \"%s\", not one with \"%s\"\n", name, source, r.ok,
					r.error.c_str(), part);
				++failures;
			}
			return r;
		};

		// evaluate_expression
		expect("1 + 1", true, "number", "2", "expression");
		expect("'hi'", true, "string", "hi", "a string");
		expect("2 > 1", true, "boolean", "true", "a boolean");
		expect("nil", true, "nil", "nil", "nil");
		expect("{ 1, 2, x = 3 }", true, "table", "table (3 entries)", "a table");
		expect("{ 1 }", true, "table", "table (1 entry)", "a table of one");
		expect("local a = 2 return a * 3", true, "number", "6", "a chunk that returns");
		expect("1, 2", true, "number", "1", "the first of two values");
		const gui::EvalResult fn = scripts.Evaluate("string.len", "console");
		if (!fn.ok || fn.type != "function" || fn.text.compare(0, 10, "function: ") != 0)
		{
			printf("FAIL: evaluate a function: ok %d, type %s, text \"%s\"\n", fn.ok, fn.type.c_str(), fn.text.c_str());
			++failures;
		}
		// a table that cannot be told by tostring is still told by its entries
		expect("setmetatable({ 1 }, { __tostring = function() error('no') end })", true, "table", "table (1 entry)",
			"a table with a failing __tostring");
		// a value whose tostring fails is reported as that error
		expectError("local u = newproxy(true) getmetatable(u).__tostring = function() error('told no') end return u",
			"told no", "a value whose __tostring fails");

		// evaluate_statement: a statement runs in the scripts' environment
		expect("x = 5", true, "nil", "nil", "statement");
		expect("x", true, "number", "5", "the global it set");
		if (!scripts.ExecuteString("assert(x == 5, 'x is ' .. tostring(x)); EvalFromScript = 'seen'", "evaluate_shared"))
		{
			printf("FAIL: evaluate: a script does not see its global: %s\n", scripts.GetLastError().c_str());
			++failures;
		}
		expect("EvalFromScript", true, "string", "seen", "a global a script set");

		// evaluate_error
		expectError("nil + 1", "attempt to perform arithmetic", "error");
		expectError("1 +", "console", "a syntax error");
		expectError("error('raised on purpose')", "raised on purpose", "a raised error");

		// evaluate_runaway: stopped past its time, and the state goes on
		lua_State* L = scripts.getLuaState();
		const auto started = std::chrono::steady_clock::now();
		expectError("while true do end", "took longer than", "runaway", 0.2);
		const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
		if (took < 0.2 || took > 3.0)
		{
			printf("FAIL: evaluate runaway: stopped after %g s, not about 0.2 s\n", took);
			++failures;
		}
		expectError("while true do end", "evaluation took longer than 0.05 s", "the time limit named", 0.05);
		expectError("local function f() return f() + 1 end return f()", "stack overflow", "a call that recurses for ever", 0.2);
		expect("1", true, "number", "1", "after a runaway");
		if (lua_callbacks(L)->interrupt != nullptr)
		{
			printf("FAIL: evaluate: the interrupt callback stays set after it\n");
			++failures;
		}
		if (!scripts.ExecuteString("local n = 0 for i = 1, 100000 do n = n + i end assert(n > 0)", "after_runaway"))
		{
			printf("FAIL: evaluate: a script after a runaway: %s\n", scripts.GetLastError().c_str());
			++failures;
		}

		// evaluate_sandbox_holds
		expect("getfenv", true, "nil", "nil", "no getfenv");
		expect("setfenv", true, "nil", "nil", "no setfenv");
		expectError("string.len = nil", "readonly", "a library is read-only");
		expectError("rawset(_G, 'print', nil)", "built in", "a built-in cannot be hidden");
		expect("type(string.len)", true, "string", "function", "the library is as it was");

		// scripts get no clipboard: nothing on the system or an edit box
		// copies, cuts or pastes, or reads or sets the clipboard
		const char* const owners[] = { "gui", "gui:find('TestWindow.TestSubWindow.TestSubEditWindow')" };
		const char* const clipboard[] = { "setClipboardText", "getClipboardText", "clipboard", "copy", "cut", "paste" };
		for (const char* owner : owners)
		{
			for (const char* member : clipboard)
			{
				const std::string source = std::string(owner) + "." + member;
				const gui::EvalResult r = scripts.Evaluate(source, "console");
				if (!r.ok || r.type != "nil")
				{
					printf("FAIL: evaluate: %s gave ok %d, type %s, error \"%s\"\n", source.c_str(), r.ok, r.type.c_str(),
						r.error.c_str());
					++failures;
				}
			}
		}
		return failures;
	}

	// Evaluate with no state to run in reports it and runs nothing.
	int checkEvaluateNoState(const gui::filesystem_ptr& fs)
	{
		int failures = 0;
		lua_State* L = luaL_newstate();
		luaL_openlibs(L);
		gui::ScriptSystem scripts(fs, L);
		lua_close(L);
		const gui::EvalResult r = scripts.Evaluate("1", "console");
		if (r.ok || r.error.empty())
		{
			printf("FAIL: evaluate with the host's state closed: ok %d, error \"%s\"\n", r.ok, r.error.c_str());
			++failures;
		}
		return failures;
	}

	// Text is shaped with HarfBuzz and ordered with SheenBidi (Skribidi):
	// pairs kern, marks sit on their letters, right-to-left text reads from
	// the right.
	int checkTextShaping(gui::System& system)
	{
		int failures = 0;
		auto fail = [&](const char* what) { printf("FAIL: text shaping: %s\n", what); ++failures; };
		gui::Font* font = system.getWindowManager().getFont("default");
		if (!font)
		{
			fail("no default font");
			return failures;
		}
		auto width = [&](const wchar_t* text) { return font->getTextExtent(std::wstring(text)); };

		const float av = width(L"AV");
		if (!(av > 0.f && av + 0.5f < width(L"A") + width(L"V")))
			fail("A and V kern closer than apart");

		// e and a combining acute accent take the room of the e alone
		if (std::fabs(width(L"e\u0301") - width(L"e")) > 0.5f)
			fail("a combining mark adds no width");

		// Hebrew reads from the right: its last letter is drawn first
		const std::wstring hebrew(L"\u05D0\u05D1\u05D2");
		if (font->getCharAtPixel(hebrew, 1.f) != 2)
			fail("the leftmost glyph of Hebrew text is its last letter");
		if (font->getCharAtPixel(hebrew, width(hebrew.c_str()) - 1.f) != 0)
			fail("the rightmost glyph of Hebrew text is its first letter");

		// Arabic letters join: the word is narrower than its letters alone
		const float joined = width(L"\u0644\u0645\u0644\u0645");
		if (!(joined > 0.f && joined + 0.5f < 2.f * (width(L"\u0644") + width(L"\u0645"))))
			fail("Arabic letters take their joined forms");

		// a CR LF ends a line like a LF
		if (std::fabs(width(L"ab\r\ncdef") - width(L"cdef")) > 0.01f)
			fail("CR LF splits lines");

		// wrapped lines leave out the space they broke at
		const float word = std::ceil(width(L"word"));
		if (std::fabs(font->getFormattedTextExtent(std::wstring(L"word word"), gui::Rect(0, 0, word + 2.f, 0), gui::WordWrapLeftAligned) - width(L"word")) > 0.01f)
			fail("wrapping trims the space at a break");
		if (font->getFormattedLineCount(std::wstring(L"word word"), gui::Rect(0, 0, word + 2.f, 0), gui::WordWrapLeftAligned) != 2)
			fail("two words wrap to two lines");

		// a line separator ends a line even where text does not wrap, and
		// the line count says so, as drawText draws it
		if (font->getFormattedLineCount(std::wstring(L"a\u2028b"), gui::Rect(0, 0, 100.f, 0), gui::LeftAligned) != 2)
			fail("a line separator counts as a line break");

		// A font Skribidi cannot read is laid out by the font's fallback: a
		// glyph per character, wrapped at spaces.
		gui::TextShaper shaper;
		if (shaper.setFont("not a font", 10, 16.f))
			fail("Skribidi reads a font that is not one");
		shaper.setFallback([](uint32_t codepoint, float& advance) { advance = 10.f; return codepoint; });
		gui::ShapedTextPtr one = shaper.shape(L"ab cd", 5, 0.f);
		if (one->lines.size() != 1 || one->glyphs.size() != 5 || one->lines[0].advance != 50.f)
			fail("the fallback lays text out on one line");
		gui::ShapedTextPtr two = shaper.shape(L"ab cd", 5, 35.f);
		if (two->lines.size() != 2 || two->lines[0].end != 2 || two->lines[1].begin != 3
			|| two->lines[1].glyphCount != 2 || two->glyphs[2].x != 0.f || two->glyphs[2].offset != 3)
			fail("the fallback wraps at the space");
		gui::ShapedTextPtr word_split = shaper.shape(L"abcdef", 6, 25.f);
		if (word_split->lines.size() != 3)
			fail("the fallback breaks a word wider than the line");
		return failures;
	}

	// Emoji: the GUI's text is UTF-16 on every platform, so a surrogate pair
	// is one code point, and Skribidi gives emoji runs a font of the emoji
	// family, so the face's own emoji glyphs draw (DejaVu Sans has U+1F600).
	int checkEmojiShaping(const std::string& root)
	{
		int failures = 0;
		auto fail = [&](const char* what) { printf("FAIL: emoji shaping: %s\n", what); ++failures; };
		std::vector<char> data;
		if (FILE* f = fopen((root + "/font/DejaVuSans.ttf").c_str(), "rb"))
		{
			char buf[65536];
			for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;)
				data.insert(data.end(), buf, buf + n);
			fclose(f);
		}
		gui::TextShaper shaper;
		if (data.empty() || !shaper.setFont(data.data(), data.size(), 16.f))
		{
			fail("DejaVu Sans loads");
			return failures;
		}
		const wchar_t pair[] = { L'a', (wchar_t)0xD83D, (wchar_t)0xDE00, L'b' };
		gui::ShapedTextPtr shaped = shaper.shape(pair, 4, 0.f);
		if (shaped->glyphs.size() != 3)
			fail("a surrogate pair is one glyph");
		else
		{
			if (!shaped->glyphs[1].glyph || shaped->glyphs[1].advance <= 0.f)
				fail("the emoji has a glyph of the font");
			if (shaped->glyphs[0].offset != 0 || shaped->glyphs[1].offset != 1 || shaped->glyphs[2].offset != 3)
				fail("glyph offsets count UTF-16 units");
		}
		if (shaped->lines.size() != 1 || shaped->lines[0].end != 4)
			fail("the line ends after the last unit");
		// a whole code point in a 32-bit wchar_t still reads as itself
		const wchar_t whole[] = L"\U0001F600";
		gui::ShapedTextPtr one = shaper.shape(whole, wcslen(whole), 0.f);
		if (one->glyphs.size() != 1 || !one->glyphs[0].glyph)
			fail("U+1F600 is one glyph of the font");
		return failures;
	}

	int checkMemoryStats(gui::System& system)
	{
		int failures = 0;
		auto fail = [&](const char* what) { printf("FAIL: memory stats: %s\n", what); ++failures; };
		const gui::MemoryStats mem = system.getMemoryStats();
		printf("[memory] textures %zu (%zu bytes), cached %zu, fonts %zu (%zu bytes), imagesets %zu (%zu bytes), draw caches %zu (%zu bytes), script %zu bytes, total %zu\n",
			mem.textures.count, mem.textures.bytes, mem.cachedTextures.count, mem.fonts.count, mem.fonts.bytes,
			mem.imagesets.count, mem.imagesets.bytes, mem.drawCaches.count, mem.drawCaches.bytes, mem.scriptBytes, mem.total());

		// NullDevice file textures are 256x256 RGBA
		if (mem.textures.count == 0 || mem.textures.bytes != mem.textures.count * 256 * 256 * 4)
			fail("file textures");
		// the sample uses default, smalldefault and bigdefault, each once
		if (mem.fonts.count < 3)
			fail("font count");
		// every font has at least one glyph atlas texture and its font file
		if (mem.fonts.bytes < mem.fonts.count * 64 * 1024)
			fail("font bytes");
		if (mem.imagesets.count == 0 || mem.imagesets.bytes == 0)
			fail("imagesets");
		if (mem.scriptBytes == 0)
			fail("script heap");
		if (mem.total() != mem.textures.bytes + mem.cachedTextures.bytes + mem.fonts.bytes + mem.imagesets.bytes + mem.drawCaches.bytes + mem.scriptBytes)
			fail("total");

		// fonts are counted once each, however many names they are registered under
		gui::Font* font = system.getWindowManager().getFont("default");
		if (!font || font->memoryUsage() > mem.fonts.bytes)
			fail("default font");

		// Distance fields are made the first time text is drawn with effects,
		// once, and counted with the font. No window draws this font with any.
		gui::Font* small = system.getWindowManager().getFont("smalldefault");
		if (!small || small->getEffectReach() <= 0.f)
			fail("effect reach of a FreeType font");
		else
		{
			gui::TextEffects effects;
			effects.outlineColor = gui::Color(0.f, 0.f, 0.f, 1.f);
			const gui::Rect area(0.f, 0.f, 200.f, 40.f);
			// measuring lays the text out and makes its glyphs: the font
			// keeps both, so drawing it adds nothing but what effects need
			small->getTextExtent(std::string("fields"));
			const size_t before = small->memoryUsage();
			small->drawText("fields", area, 1.f, area, gui::LeftAligned, gui::ColorRect(gui::Color(1.f, 1.f, 1.f, 1.f)), 1.f, 1.f);
			if (small->memoryUsage() != before)
				fail("text without effects made fields");
			small->drawText("fields", area, 1.f, area, gui::LeftAligned, gui::ColorRect(gui::Color(1.f, 1.f, 1.f, 1.f)), 1.f, 1.f, &effects);
			const size_t with_fields = small->memoryUsage();
			if (with_fields <= before)
				fail("distance fields are not counted");
			small->drawText("fields", area, 1.f, area, gui::LeftAligned, gui::ColorRect(gui::Color(1.f, 1.f, 1.f, 1.f)), 1.f, 1.f, &effects);
			if (small->memoryUsage() != with_fields)
				fail("distance fields were made twice");
			printf("[memory] smalldefault %zu bytes, %zu with distance fields\n", before, with_fields);
		}
		return failures;
	}

	// The area the quads of one image cover, and where their edges fall.
	struct Drawn
	{
		size_t count = 0;
		float left = 1.e9f, top = 1.e9f, right = -1.e9f, bottom = -1.e9f;
		std::vector<float> xs, ys;

		static void note(std::vector<float>& edges, float v)
		{
			for (float e : edges)
				if (std::fabs(e - v) < 0.05f)
					return;
			edges.push_back(v);
		}
		bool hasX(float v) const { for (float e : xs) if (std::fabs(e - v) < 0.05f) return true; return false; }
		bool hasY(float v) const { for (float e : ys) if (std::fabs(e - v) < 0.05f) return true; return false; }
	};

	// the quads of the frame the device drew last
	Drawn collectDrawn(const NullDevice& device)
	{
		Drawn d;
		d.count = device.drawn.size();
		for (const gui::QuadInfo& q : device.drawn)
		{
			d.left = (std::min)(d.left, q.positions[0].x);
			d.top = (std::min)(d.top, q.positions[0].y);
			d.right = (std::max)(d.right, q.positions[3].x);
			d.bottom = (std::max)(d.bottom, q.positions[3].y);
			Drawn::note(d.xs, q.positions[0].x);
			Drawn::note(d.xs, q.positions[3].x);
			Drawn::note(d.ys, q.positions[0].y);
			Drawn::note(d.ys, q.positions[3].y);
		}
		return d;
	}

	Drawn drawImage(gui::Renderer& renderer, NullDevice& device, const gui::Image& image, const gui::Rect& dest, const gui::Rect& clip)
	{
		renderer.beginBatching();
		renderer.draw(image, dest, 1.f, clip, gui::ColorRect(gui::Color(1.f, 1.f, 1.f, 1.f)), gui::ImageOps::Stretch, gui::ImageOps::Stretch);
		renderer.endBatching();
		renderer.doRender();
		return collectDrawn(device);
	}

	// The default skin is made of distance field layers. A sliced layer keeps
	// its corners when the image is stretched, and an image with a bleed may
	// draw its shadow past the rect it is given, inside the bleed clip only.
	// true if one of the image's distance field layers has a shadow
	bool castsShadow(const gui::Image& image)
	{
		for (size_t i = 0; i < image.count(); ++i)
		{
			const gui::RenderImageInfo info = image.getRenderInfo(i);
			if (info.field && info.field->m_effects.hasShadow())
				return true;
		}
		return false;
	}

	int checkFieldSkin(gui::System& system, NullDevice& device)
	{
		int failures = 0;
		auto fail = [&](const char* what) { printf("FAIL: field skin: %s\n", what); ++failures; };
		gui::Renderer& renderer = system.getRenderer();
		const gui::Rect everything(-10000.f, -10000.f, 10000.f, 10000.f);

		gui::ImagesetPtr skin = system.getWindowManager().loadImageset("");
		if (!skin || skin->GetName() != "material")
		{
			fail("the default imageset is not 'material'");
			return failures;
		}

		// A button: a circle sliced at 24, so a pill at any height up to 48. In a rect 24
		// high its ends shrink to 12 units. It stands above its panel: the shape
		// is drawn twice, its shadow first, and the shadow bleeds 2 units to the
		// sides, 1 up and 3 down.
		const gui::Image* button = skin->GetImage("ButtonMiddleNormal");
		if (!button || !button->hasFieldLayers() || !button->hasBleed())
			fail("ButtonMiddleNormal is not a field image with a bleed");
		else
		{
			const gui::Rect saved = renderer.getBleedClip();
			renderer.setBleedClip(everything);
			const gui::Rect dest(100.f, 100.f, 210.f, 124.f);
			const Drawn narrow = drawImage(renderer, device, *button, dest, dest);
			// three columns; the row between the two ends has no height
			if (narrow.count != 12)
				fail("a raised pill is a shadow and a shape, each two rows of three quads");
			// the ends reach 12 units into the rect; outside it they run on
			// into the bleed
			if (!narrow.hasX(112.f) || !narrow.hasX(198.f))
				fail("pill ends are not 12 units wide");
			// the shape's rows meet half way down, the shadow's a unit lower
			if (!narrow.hasY(112.f) || !narrow.hasY(113.f))
				fail("pill rows");

			// twice as wide: the ends keep their size
			const gui::Rect wide_dest(100.f, 100.f, 320.f, 124.f);
			const Drawn wide = drawImage(renderer, device, *button, wide_dest, wide_dest);
			if (!wide.hasX(112.f) || !wide.hasX(308.f) || wide.hasX(198.f))
				fail("pill ends changed with the width");

			// the shadow falls below the button, inside the bleed
			if (narrow.bottom < 125.f)
				fail("a button at rest casts no shadow");
			if (narrow.left < 97.9f || narrow.top < 98.9f || narrow.right > 212.1f || narrow.bottom > 127.1f)
				fail("the button's shadow leaves the bleed");
			renderer.setBleedClip(saved);

			// Pressed, it is level with the panel: one shape, no shadow, no
			// bleed, so nothing leaves the rect.
			const gui::Image* pushed = skin->GetImage("ButtonMiddlePushed");
			if (!pushed || pushed->hasBleed())
				fail("ButtonMiddlePushed bleeds");
			else
			{
				const Drawn down = drawImage(renderer, device, *pushed, dest, everything);
				if (down.left < 99.9f || down.top < 99.9f || down.right > 210.1f || down.bottom > 124.1f)
					fail("an image without a bleed drew outside its rect");
				// and it keeps the pill's shape: the same 12 unit ends
				if (!down.hasX(112.f) || !down.hasX(198.f) || !down.hasY(112.f))
					fail("a pressed button changes shape");
			}
		}

		// Everything that is pressed casts a shadow at rest and none while it
		// is held down.
		struct Raised { const char* rest; const char* pushed; };
		const Raised raised[] = {
			{ "ButtonMiddleNormal", "ButtonMiddlePushed" },
			{ "CloseButton", "CloseButtonPushed" },
			{ "CheckboxUnchecked", "CheckboxUncheckedPushed" },
			{ "CheckboxChecked", "CheckboxCheckedPushed" },
			{ "VScrollThumbNormal", "VScrollThumbPushed" },
			{ "VScrollThumbFillNormal", "VScrollThumbFillPushed" },
			{ "VScrollUpNormal", "VScrollUpPushed" },
			{ "VScrollDownNormal", "VScrollDownPushed" } };
		for (const Raised& r : raised)
		{
			const gui::Image* rest = skin->GetImage(r.rest);
			const gui::Image* pushed = skin->GetImage(r.pushed);
			if (!rest || !pushed)
			{
				printf("FAIL: field skin: %s or %s is missing\n", r.rest, r.pushed);
				++failures;
				continue;
			}
			if (!castsShadow(*rest))
			{
				printf("FAIL: field skin: %s casts no shadow\n", r.rest);
				++failures;
			}
			if (castsShadow(*pushed))
			{
				printf("FAIL: field skin: %s casts a shadow\n", r.pushed);
				++failures;
			}
		}

		// A menu: its shadow bleeds 4 units to the sides, 2 up and 6 down.
		const gui::Image* menu = skin->GetImage("MenuFill");
		if (!menu || !menu->hasBleed())
			fail("MenuFill has no bleed");
		else
		{
			const gui::Rect saved = renderer.getBleedClip();
			const gui::Rect dest(100.f, 100.f, 200.f, 160.f);

			renderer.setBleedClip(everything);
			const Drawn open = drawImage(renderer, device, *menu, dest, dest);
			if (open.left > 98.f || open.right < 202.f || open.bottom < 164.f)
				fail("the shadow does not leave the rect");
			if (open.left < 95.9f || open.top < 97.9f || open.right > 204.1f || open.bottom > 166.1f)
				fail("the shadow leaves the bleed");

			// the parent's clip stops it
			renderer.setBleedClip(gui::Rect(98.f, 100.f, 500.f, 500.f));
			const Drawn fenced = drawImage(renderer, device, *menu, dest, dest);
			if (fenced.left < 97.9f || fenced.top < 99.9f || fenced.bottom < 164.f)
				fail("the bleed clip does not limit the shadow");

			// a side the clip cut inside the rect does not bleed
			renderer.setBleedClip(everything);
			const Drawn cut = drawImage(renderer, device, *menu, dest, gui::Rect(120.f, 100.f, 200.f, 160.f));
			if (cut.left < 119.9f || cut.right < 202.f)
				fail("a clipped side bled");

			renderer.setBleedClip(saved);
		}

		// what the controls' templates name on top of the bitmap skin's images
		const char* const parts[] = { "EditFrameFocused", "ProgressBarStop", "SliderActiveTrack",
			"SliderInactiveTrack", "SliderStop", "ListSelection", "DropdownFill" };
		for (const char* part : parts)
		{
			const gui::Image* image = skin->GetImage(part);
			if (!image || !image->hasFieldLayers())
			{
				printf("FAIL: field skin: %s is not a field image\n", part);
				++failures;
			}
		}

		// The scheme names the text colours that go with the skin; a name it
		// does not have gives the caller's own colour back.
		const gui::Color black(0.f, 0.f, 0.f);
		const gui::Color tip = system.getSchemeColor("tooltipText", black);
		if (tip.getRed() < 0.9f || tip.getGreen() < 0.9f || tip.getBlue() < 0.9f)
			fail("the scheme's tooltip text colour");
		// a frame window's title is white on the skin's primary caption
		const gui::Color title = system.getSchemeColor("captionText", black);
		if (title.getRed() < 0.9f || title.getGreen() < 0.9f || title.getBlue() < 0.9f)
			fail("the scheme's caption text colour");
		const gui::Color none = system.getSchemeColor("no such colour", gui::Color(0.25f, 0.5f, 0.75f));
		if (none.getRed() != 0.25f || none.getGreen() != 0.5f || none.getBlue() != 0.75f)
			fail("a colour the scheme does not have");

		// the bitmap skin is still there, under the same image names
		gui::ImagesetPtr classic = system.getWindowManager().loadImageset("skin");
		if (!classic || !classic->GetImage("ButtonMiddleNormal") || classic->GetImage("ButtonMiddleNormal")->hasFieldLayers())
			fail("the bitmap skin");
		return failures;
	}

	gui::event mouseMove(int x, int y)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_move;
		e.mouse.x = x;
		e.mouse.y = y;
		return e;
	}

	// The children a layout places in `container`, each inside its padded,
	// inset content box and clear of its siblings, all the way down.
	void checkLaidOutChildren(gui::WindowBase& container, int& failures)
	{
		const gui::LayoutSpec& spec = container.getLayoutSpec();
		const gui::Rect insets = container.getLayoutInsets();
		const gui::Size size = container.getSize();
		const gui::Rect box(spec.padding.m_left + insets.m_left, spec.padding.m_top + insets.m_top,
			size.width - spec.padding.m_right - insets.m_right, size.height - spec.padding.m_bottom - insets.m_bottom);

		std::vector<gui::WindowBase*> placed;
		for (const gui::window_ptr& child : container.getChildren())
			if (child && child->isLaidOutByParent())
				placed.push_back(child.get());

		for (size_t i = 0; i < placed.size(); ++i)
		{
			const gui::Rect a = placed[i]->getArea();
			if (a.getWidth() <= 0.f || a.getHeight() <= 0.f)
			{
				printf("FAIL: layouts: %s.%s is empty\n", container.getName().c_str(), placed[i]->getName().c_str());
				++failures;
			}
			if (a.m_left < box.m_left || a.m_top < box.m_top || a.m_right > box.m_right || a.m_bottom > box.m_bottom)
			{
				printf("FAIL: layouts: %s.%s (%g %g %g %g) is outside %s's content box (%g %g %g %g)\n",
					container.getName().c_str(), placed[i]->getName().c_str(), a.m_left, a.m_top, a.m_right, a.m_bottom,
					container.getName().c_str(), box.m_left, box.m_top, box.m_right, box.m_bottom);
				++failures;
			}
			for (size_t j = i + 1; j < placed.size(); ++j)
			{
				const gui::Rect b = placed[j]->getArea();
				if (a.m_left < b.m_right && b.m_left < a.m_right && a.m_top < b.m_bottom && b.m_top < a.m_bottom)
				{
					printf("FAIL: layouts: %s.%s overlaps %s\n", container.getName().c_str(),
						placed[i]->getName().c_str(), placed[j]->getName().c_str());
					++failures;
				}
			}
			if (placed[i]->isLayoutContainer())
				checkLaidOutChildren(*placed[i], failures);
		}
	}

	// The gallery's Layouts window places every child by its layout
	// properties, at the size it loads with and after a resize.
	int checkLayoutsWindow(gui::System& system)
	{
		int failures = 0;
		gui::WindowBase* layouts = system.find("Layouts");
		if (!layouts || !layouts->isLayoutContainer())
		{
			printf("FAIL: layouts: the Layouts window is missing or not a layout container\n");
			return 1;
		}
		const gui::Size loaded = layouts->getSize();
		checkLaidOutChildren(*layouts, failures);

		layouts->setSize(gui::Size(loaded.width + 100.f, loaded.height + 60.f));
		layouts->updateLayout();
		checkLaidOutChildren(*layouts, failures);
		gui::WindowBase* right = system.find("Layouts.Buttons.Right");
		gui::WindowBase* footer = system.find("Layouts.Footer");
		gui::WindowBase* ok = system.find("Layouts.Footer.Ok");
		if (!right || !footer || !ok)
		{
			printf("FAIL: layouts: Buttons.Right or Footer.Ok is missing\n");
			++failures;
		}
		else if (right->getParent()->getArea().m_left + right->getArea().m_right
			!= footer->getArea().m_left + ok->getArea().m_right)
		{
			printf("FAIL: layouts: the right-hand button and the footer's OK do not end at the same edge\n");
			++failures;
		}

		layouts->setSize(loaded);
		layouts->updateLayout();
		return failures;
	}

	// What the controls of the sample layout do, where a picture would not
	// show it.
	int checkControls(gui::System& system, NullDevice& device)
	{
		int failures = 0;
		auto fail = [&](const char* what) { printf("FAIL: controls: %s\n", what); ++failures; };
		gui::Renderer& renderer = system.getRenderer();

		// A check box is pressed with the left mouse button only, as a button is.
		gui::Checkbox* check = dynamic_cast<gui::Checkbox*>(system.find("TestWindow.TestCheck"));
		if (!check)
			fail("TestWindow.TestCheck is missing");
		else
		{
			// the cursor over it: the cursor reads its place in units of the
			// layout, which here are the device's
			const gui::Size layout = renderer.getOriginalSize();
			renderer.setOriginalSize(renderer.getViewportSize());
			const gui::point at = check->transformToRootCoord(check->getArea().getPosition());
			system.getCursor().setPosition(gui::point(at.x + 4.f, at.y + 4.f));
			const bool was = check->isChecked();
			check->onMouseButton(gui::EventArgs::Right, gui::EventArgs::Down);
			if (system.getCaptureWindow() == check)
				fail("the right mouse button pressed a check box");
			check->onMouseButton(gui::EventArgs::Right, gui::EventArgs::Up);
			if (check->isChecked() != was)
				fail("the right mouse button toggled a check box");
			check->onMouseButton(gui::EventArgs::Left, gui::EventArgs::Down);
			check->onMouseButton(gui::EventArgs::Left, gui::EventArgs::Up);
			if (check->isChecked() == was)
				fail("the left mouse button did not toggle a check box");
			check->setChecked(was);
			renderer.setOriginalSize(layout);
		}

		// A menu is as wide as its own items, not as the widest it ever had.
		if (gui::Menu* menu = system.getMenu())
		{
			gui::MenuItem item;
			menu->clear();
			item.text = "An item a good deal longer than the one that follows it";
			menu->addItem(item);
			const float wide = menu->getArea().getWidth();
			menu->clear();
			item.text = "Cut";
			menu->addItem(item);
			if (!(menu->getArea().getWidth() < wide))
				fail("a menu kept the width of items it no longer has");
			menu->clear();
		}
		else
			fail("the system has no menu");

		// A progress bar that its parent cuts keeps its fraction: half of a
		// bar 200 wide ends 100 along it, so nothing of the fill is seen in its
		// right half, only the track, which starts its gap of 4 after the fill.
		gui::ProgressBar* bar = dynamic_cast<gui::ProgressBar*>(system.find("TestWindow2.TestProgress"));
		if (!bar)
			fail("TestWindow2.TestProgress is missing");
		else
		{
			const float was = bar->getProgress();
			bar->setProgress(0.5f);
			renderer.beginBatching();
			bar->render(gui::Rect(100.f, 100.f, 300.f, 116.f), gui::Rect(200.f, 100.f, 300.f, 116.f));
			renderer.endBatching();
			renderer.doRender();
			const Drawn half = collectDrawn(device);
			if (!half.count || std::fabs(half.left - 204.f) > 0.1f)
				fail("a clipped progress bar is measured from what is seen of it");
			bar->setProgress(was);
		}

		// Drawing the windows leaves the bleed clip as it was found.
		const gui::Rect saved = renderer.getBleedClip();
		const gui::Rect mark(-5.f, -6.f, 7.f, 8.f);
		renderer.setBleedClip(mark);
		system.draw();
		const gui::Rect& after = renderer.getBleedClip();
		if (after.m_left != mark.m_left || after.m_top != mark.m_top || after.m_right != mark.m_right || after.m_bottom != mark.m_bottom)
			fail("drawing the windows changed the bleed clip");
		renderer.setBleedClip(saved);
		system.render();

		return failures;
	}

	gui::event mouseButton(bool down)
	{
		gui::event e = {};
		e.mouse.type = gui::event_mouse | gui::mouse_button | (down ? gui::event_key_down : gui::event_key_up);
		e.mouse.button = gui::button_left;
		return e;
	}
}

// Memory for a state whose every freed block is overwritten and kept, so a
// touch of the state after lua_close reads rubbish at once and each time.
struct PoisonedMemory
{
	std::vector<void*> freed;

	static void* alloc(void* ud, void* ptr, size_t osize, size_t nsize)
	{
		PoisonedMemory& self = *static_cast<PoisonedMemory*>(ud);
		void* fresh = nsize ? malloc(nsize) : nullptr;
		if (ptr)
		{
#ifdef TEST_HAS_ASAN
			// Luau marks the free blocks of a page it gives back as not to be
			// touched; the page is this allocator's to overwrite
			__asan_unpoison_memory_region(ptr, osize);
#endif
			if (fresh)
				memcpy(fresh, ptr, osize < nsize ? osize : nsize);
			memset(ptr, 0xDD, osize);
#ifdef TEST_HAS_ASAN
			// and from here any use of it is a report
			__asan_poison_memory_region(ptr, osize);
#endif
			self.freed.push_back(ptr);
		}
		return fresh;
	}

	~PoisonedMemory()
	{
		for (size_t i = 0; i < freed.size(); ++i)
			free(freed[i]);
	}
};

// A host may close its state before the script system that used it is reset
// or destroyed. The handlers' loaded functions are kept in that state by
// then, and giving them back to a state that is gone is a use after free.
static int checkHostStateClosedFirst(const gui::filesystem_ptr& fs, lua_State* other)
{
	int failures = 0;

	for (int way = 0; way < 2; ++way)
	{
		PoisonedMemory memory;
		lua_State* gone = lua_newstate(PoisonedMemory::alloc, &memory);
		luaL_openlibs(gone);

		{
			gui::ScriptSystem scripts(fs, gone);
			for (int run = 0; run < 4; ++run)
			{
				if (!scripts.ExecuteString("local kept = 1", "kept_handler"))
				{
					printf("FAIL: %s\n", scripts.GetLastError().c_str());
					++failures;
				}
			}

			lua_close(gone);
			if (way == 0)
			{
				scripts.reset(other);
				if (!scripts.ExecuteString("local again = 1", "kept_handler"))
				{
					printf("FAIL: after its first state was closed: %s\n", scripts.GetLastError().c_str());
					++failures;
				}
			}
			// way 1: destroyed with the closed state still set
		}
	}

	return failures;
}

// Destruction releases the script system's references in a host-owned VM.
static int checkHostValueCleanup(const gui::filesystem_ptr& fs)
{
	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	lua_newtable(L);
	const int hostRef = lua_ref(L, -1);
	lua_pop(L, 1);

	int parentRef = 0;
	int childRef = 0;
	{
		gui::ScriptSystem scripts(fs, L);
		const auto parent = scripts.Evaluate("{child = {1}}", "host_value_cleanup", 5.0, true);
		parentRef = parent.ref;
		std::vector<gui::ValueField> fields;
		if (scripts.fields(parentRef, fields, true) && fields.size() == 1)
			childRef = fields[0].value.ref;
	}

	auto isTable = [L](int ref) {
		lua_getref(L, ref);
		const bool table = lua_istable(L, -1);
		lua_pop(L, 1);
		return table;
	};
	const bool ok = parentRef && childRef && !isTable(parentRef) && !isTable(childRef) && isTable(hostRef);
	lua_close(L);
	if (!ok)
		printf("FAIL: destruction releases only the script system's references in a host VM\n");
	return ok ? 0 : 1;
}

// A state of the host's that the host made safe itself (luaL_sandbox). The
// scripts run in its globals, where Luau resolves a dotted global path when
// the bytecode is loaded, so a handler's loaded function must not be kept
// there: each run has to read the value of that run. And the state stays the
// host's, also in a script system that owned one before.
static int checkHostState(const gui::filesystem_ptr& fs)
{
	int failures = 0;

	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	lua_newtable(L);						// config
	lua_newtable(L);						// config.live
	lua_pushnumber(L, 3);
	lua_setfield(L, -2, "volume");
	lua_setfield(L, -2, "live");
	lua_setglobal(L, "config");
	luaL_sandbox(L);

	{
		gui::ScriptSystem scripts(fs, L);
		if (scripts.ownsState())
		{
			printf("FAIL: a script system given a state reports it as its own\n");
			++failures;
		}

		for (int run = 0; run < 4; ++run)
		{
			if (run == 3 && !scripts.ExecuteString("config.live.volume = 7", "set_volume"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
			}
			if (!scripts.ExecuteString("config.live.seen = config.live.volume", "read_volume"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
			}
		}

		lua_getglobal(L, "config");
		lua_getfield(L, -1, "live");
		lua_getfield(L, -1, "seen");
		const double seen = lua_tonumber(L, -1);
		lua_pop(L, 3);
		if (seen != 7)
		{
			printf("FAIL: a handler run again on a safe host state read %g, not the 7 set since\n", seen);
			++failures;
		}
	}

	{
		gui::ScriptSystem scripts(fs);
		const bool owned = scripts.ownsState();
		scripts.reset(L);
		if (!owned || scripts.ownsState())
		{
			printf("FAIL: after reset(state) the script system owns the host's state\n");
			++failures;
		}
	}

	failures += checkHostStateClosedFirst(fs, L);

	// The script systems are gone; the state must still be the host's to use.
	lua_getglobal(L, "config");
	if (!lua_istable(L, -1))
	{
		printf("FAIL: the host's state lost its globals\n");
		++failures;
	}
	lua_pop(L, 1);
	lua_close(L);

	return failures;
}

// A frame may need any number of batches: one starts at every texture or
// blend change and after every after-render callback, so a screen with a
// few thousand windows has a few thousand of them. The renderer used to
// keep room for 1000 and write past it.
static int checkManyBatches(gui::System& system, gui::Renderer& renderer, NullDevice& device, gui::WindowBase* window)
{
	gui::Font* font = system.getWindowManager().getFont("default");
	if (!font)
	{
		printf("FAIL: batches: the default font is missing\n");
		return 1;
	}

	const size_t count = 2500;
	const gui::Rect area(0.f, 0.f, 100.f, 30.f);
	const gui::ColorRect white(gui::Color(1.f, 1.f, 1.f, 1.f));

	renderer.beginBatching();
	for (size_t i = 0; i < count; ++i)
	{
		renderer.addCallback([](gui::WindowBase*, const gui::Rect&, const gui::Rect&) {}, window, area, area);
		font->drawText("A", area, 1.f, area, gui::LeftAligned, white, 1.f, 1.f);
	}
	renderer.endBatching();
	renderer.doRender();

	if (device.batchesDrawn != count || device.quadsDrawn != count || device.batchesHeld < count)
	{
		printf("FAIL: batches: %d batches with %d quads in a list of %d, expected %d of each\n",
			(int)device.batchesDrawn, (int)device.quadsDrawn, (int)device.batchesHeld, (int)count);
		return 1;
	}
	return 0;
}

// A tiled image steps over the tiles its clip cannot show. What it draws must
// be what drawing every tile one by one draws, as the renderer did before:
// the same quads, in the same order.
static int checkTiledClip(gui::Renderer& renderer, NullDevice& device)
{
	gui::Imageset set("tiles");
	const size_t tex = set.AppendTexture(renderer.createTexture(256, 256, gui::Texture::PF_RGBA8888));

	auto part = [tex](float left, float top, float right, float bottom, float x, float y)
	{
		gui::SubImage sub;
		sub.m_ordinal = tex;
		sub.m_src = gui::Rect(left, top, right, bottom);
		sub.m_crop = gui::Rect(0.f, 0.f, 0.f, 0.f);
		sub.m_offset = gui::point(x, y);
		return sub;
	};
	std::vector<gui::Image> images;
	{
		// a plain tile, as a window's fill is
		gui::Image::SubImages one { part(2.f, 2.f, 10.f, 10.f, 0.f, 0.f) };
		images.push_back(gui::Image(&set, "fill", gui::Size(8.f, 8.f), one));
		// a one-unit border piece
		gui::Image::SubImages line { part(12.f, 2.f, 13.f, 10.f, 0.f, 0.f) };
		images.push_back(gui::Image(&set, "edge", gui::Size(1.f, 8.f), line));
		// two parts side by side
		gui::Image::SubImages two { part(20.f, 2.f, 26.f, 14.f, 0.f, 0.f), part(30.f, 2.f, 40.f, 14.f, 6.f, 0.f) };
		images.push_back(gui::Image(&set, "pair", gui::Size(16.f, 12.f), two));
		// parts that reach outside the image's own size, on every side
		gui::Image::SubImages wide { part(50.f, 2.f, 70.f, 22.f, -5.f, -7.f), part(80.f, 2.f, 90.f, 12.f, 9.f, 6.f) };
		images.push_back(gui::Image(&set, "overhang", gui::Size(10.f, 10.f), wide));
	}

	const gui::ColorRect white(gui::Color(1.f, 1.f, 1.f, 1.f));
	unsigned seed = 2024;
	auto rnd = [&seed](int n) { seed = seed * 1664525u + 1013904223u; return (int)((seed >> 8) % (unsigned)n); };

	size_t drawn = 0;
	for (int i = 0; i < 3600; ++i)
	{
		const gui::Image& img = images[(size_t)rnd((int)images.size())];
		const gui::ImageOps horz = rnd(4) ? gui::ImageOps::Tile : gui::ImageOps::Stretch;
		const gui::ImageOps vert = rnd(4) ? gui::ImageOps::Tile : gui::ImageOps::Stretch;

		// areas from nothing to far larger than the clip, on and off the pixel grid
		float x = 0.25f * (float)(rnd(4000) - 2000), y = 0.25f * (float)(rnd(4000) - 2000);
		// the last cases far from the origin, where positions are coarse
		if (i >= 3000)
		{
			const float away = 30000.f * (float)(1 << rnd(8));
			x += rnd(2) ? away : -away;
			y += rnd(2) ? away : -away;
		}
		float w = 0.25f * (float)rnd(1600), h = 0.25f * (float)rnd(1600);
		// a long list's background: far taller, or wider, than anything shows
		if (rnd(6) == 0) { h = 9000.f + (float)rnd(30000); w = 0.25f * (float)rnd(160); }
		else if (rnd(30) == 0) { w = 3000.f + (float)rnd(3000); h = 0.25f * (float)rnd(160); }
		const gui::Rect dest(x, y, x + w, y + h);

		gui::Rect clip(dest);
		switch (rnd(6))
		{
		case 0: clip = gui::Rect(0.f, 0.f, 1024.f, 768.f); break;
		case 1: clip = gui::Rect(x + w * 0.4f, y + h * 0.45f, x + w * 0.4f + 37.5f, y + h * 0.45f + 61.25f); break;
		case 2: clip = gui::Rect(x - 20.f, y + h - 30.f, x + 25.f, y + h + 30.f); break;
		case 3: clip = gui::Rect(x + w + 3.f, y, x + w + 60.f, y + h); break;
		case 4: clip = gui::Rect(x + 0.5f * (float)rnd(200), y + 0.5f * (float)rnd(200), x + 0.5f * (float)rnd(900), y + 0.5f * (float)rnd(900)); break;
		default: break;
		}

		renderer.beginBatching();
		renderer.draw(img, dest, 1.f, clip, white, horz, vert);
		renderer.endBatching();
		renderer.doRender();
		const gui::Quads tiled(device.quads);

		// every tile, one by one
		gui::Size tile = img.size();
		unsigned columns = 1, rows = 1;
		bool nothing = false;
		if (horz == gui::ImageOps::Tile)
		{
			nothing = nothing || dest.getWidth() <= 0.f;
			columns = (unsigned)((dest.getWidth() + (tile.width - 1)) / tile.width);
		}
		else
			tile.width = dest.getWidth();
		if (vert == gui::ImageOps::Tile)
		{
			nothing = nothing || dest.getHeight() <= 0.f;
			rows = (unsigned)((dest.getHeight() + (tile.height - 1)) / tile.height);
		}
		else
			tile.height = dest.getHeight();

		renderer.beginBatching();
		if (!nothing)
		{
			const gui::Rect clipper(clip.getIntersection(dest));
			gui::Rect rc;
			rc.m_top = dest.m_top;
			rc.m_bottom = dest.m_top + tile.height;
			for (unsigned row = 0; row < rows; ++row)
			{
				rc.m_left = dest.m_left;
				rc.m_right = dest.m_left + tile.width;
				for (unsigned col = 0; col < columns; ++col)
				{
					renderer.draw(img, rc, 1.f, clipper, white);
					rc.m_left += tile.width;
					rc.m_right += tile.width;
				}
				rc.m_top += tile.height;
				rc.m_bottom += tile.height;
			}
		}
		renderer.endBatching();
		renderer.doRender();
		const gui::Quads& each = device.quads;

		bool same = tiled.size() == each.size();
		for (size_t q = 0; same && q < each.size(); ++q)
		{
			same = memcmp(tiled[q].positions, each[q].positions, sizeof(each[q].positions)) == 0
				&& tiled[q].texPosition == each[q].texPosition;
		}
		if (!same)
		{
			printf("FAIL: tiles: case %d (%s, %s x %s) draws %d quads, tile by tile %d, or not the same ones\n",
				i, img.name().c_str(), horz == gui::ImageOps::Tile ? "tiled" : "stretched",
				vert == gui::ImageOps::Tile ? "tiled" : "stretched", (int)tiled.size(), (int)each.size());
			return 1;
		}
		drawn += each.size();
	}

	// the cases must have drawn something to compare
	if (drawn < 10000)
	{
		printf("FAIL: tiles: only %d quads drawn over all cases\n", (int)drawn);
		return 1;
	}

	// an image without a size has no tiles: nothing drawn, and no endless count
	const gui::Rect area(0.f, 0.f, 64.f, 64.f);
	gui::Image::SubImages none { part(2.f, 2.f, 2.f, 10.f, 0.f, 0.f) };
	const gui::Image flat(&set, "flat", gui::Size(0.f, 8.f), none);
	const gui::Image thin(&set, "thin", gui::Size(8.f, 0.f), none);
	renderer.beginBatching();
	renderer.draw(flat, area, 1.f, area, white, gui::ImageOps::Tile, gui::ImageOps::Stretch);
	renderer.draw(thin, area, 1.f, area, white, gui::ImageOps::Stretch, gui::ImageOps::Tile);
	renderer.draw(flat, area, 1.f, area, white, gui::ImageOps::Tile, gui::ImageOps::Tile);
	renderer.endBatching();
	renderer.doRender();
	if (!device.quads.empty())
	{
		printf("FAIL: tiles: an image without a size drew %d quads\n", (int)device.quads.size());
		return 1;
	}
	return 0;
}

// Sending an event must not leave anything behind for a sender nobody
// listens to, and a listener's subscriptions go when it does. Every window
// sends events, and destroying each one used to walk a list kept for every
// sender that had ever sent, so tearing down a big layout took quadratic time.
namespace
{
	struct ProbeEvent { int value; };

	struct ProbeSender : gui::events::sender
	{
		void fire(int value) { send(ProbeEvent{ value }); }
	};

	struct ProbeListener : gui::events::listener
	{
		int received = 0;
		void onProbe(ProbeEvent e) { received += e.value; }
	};
}

static int checkEventSubscriptions()
{
	const int before = g_failures;
	gui::events::manager<ProbeEvent>& events = gui::events::manager<ProbeEvent>::get();

	ProbeSender watched;
	{
		ProbeListener listener;
		listener.subscribe<ProbeEvent, ProbeListener>(&ProbeListener::onProbe, &watched);
		CHECK(events.senderCount() == 1, "events: one sender after one subscription");

		std::vector<ProbeSender> others(64);
		for (ProbeSender& s : others)
			s.fire(100);
		CHECK(events.senderCount() == 1, "events: sending without listeners adds no senders");
		CHECK(listener.received == 0, "events: other senders do not reach the listener");

		watched.fire(1);
		CHECK(listener.received == 1, "events: the watched sender reaches the listener");

		ProbeListener broadcast;
		broadcast.subscribe<ProbeEvent, ProbeListener>(&ProbeListener::onProbe);
		watched.fire(2);
		CHECK(broadcast.received == 2 && listener.received == 3, "events: broadcast and concrete both delivered");
		broadcast.unsubscribe<ProbeEvent>();
		CHECK(events.senderCount() == 1, "events: unsubscribing drops the emptied broadcast list");
	}
	CHECK(events.senderCount() == 0, "events: a destroyed listener leaves no senders");
	watched.fire(4); // nobody is listening any more; must not crash

	// A handler may unsubscribe while its event is being sent: the sole
	// subscriber leaving erases the sender's list, and another listener it
	// drops is not called afterwards.
	{
		struct Quitter : gui::events::listener
		{
			gui::events::listener* drop = nullptr;
			ProbeSender* from = nullptr;
			int received = 0;
			void onProbe(ProbeEvent e)
			{
				received += e.value;
				unsubscribe<ProbeEvent>(from);
				if (drop) drop->unsubscribe<ProbeEvent>(from);
			}
		};
		Quitter alone;
		alone.from = &watched;
		alone.subscribe<ProbeEvent, Quitter>(&Quitter::onProbe, &watched);
		watched.fire(1);
		CHECK(alone.received == 1 && events.senderCount() == 0, "events: a handler unsubscribing the only listener mid-send");

		Quitter first;
		ProbeListener second;
		first.from = &watched;
		first.drop = &second;
		first.subscribe<ProbeEvent, Quitter>(&Quitter::onProbe, &watched);
		second.subscribe<ProbeEvent, ProbeListener>(&ProbeListener::onProbe, &watched);
		watched.fire(5);
		CHECK(first.received == 5 && second.received == 0, "events: a listener dropped mid-send is not called");
		CHECK(events.senderCount() == 0, "events: both gone after the send");
	}

	return g_failures - before;
}

// wnd:animate, the Animation it returns, gui:animationStats and the user
// states, run from Lua; the animator is stepped from here.
static int checkAnimation(gui::System& system, CollectingLog& log)
{
	int failures = 0;
	auto fail = [&](const std::string& what) { printf("FAIL: animation: %s\n", what.c_str()); ++failures; };
	gui::ScriptSystem& scripts = system.getScriptSystem();
	gui::Animator& animator = system.animator();

	gui::WindowBase* w = system.createWindow(&system.getRootWindow(), "AnimProbe", "Panel");
	if (!w)
	{
		fail("no probe window");
		return failures;
	}
	w->setArea(gui::Rect(700.f, 700.f, 760.f, 740.f));
	w->setBackColor(gui::Color(0.f, 0.f, 0.f, 1.f));
	auto run = [&](const std::string& chunk, const char* what) {
		if (!scripts.ExecuteString(chunk, w, "animation_test"))
		{
			fail(std::string(what) + ": " + scripts.GetLastError());
			return false;
		}
		return true;
	};
	auto about = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
	const size_t tracksBefore = animator.stats().tracks;

	// one property, by its Lua type
	run("AnimA = this:animate{ Backcolor = Color(1, 0, 0, 1), duration = 1, easing = 'linear' }\n"
		"assert(AnimA:isRunning())", "a colour track starts");
	animator.step(0.25f);
	animator.step(0.25f);
	if (!about(w->getBackColor().getRed(), 0.5f) || !about(w->getBackColor().getAlpha(), 1.f))
		fail("after half its time the colour is not half way");
	run("assert(AnimA:isRunning())\n"
		"local s = gui:animationStats()\n"
		"assert(s.tracks == " + std::to_string(tracksBefore + 1) + ", 'tracks is ' .. tostring(s.tracks))\n"
		"assert(#s.list == s.tracks, 'the list has ' .. #s.list)\n"
		"assert(s.writes >= 1 and s.layoutWrites == 0 and s.paused == 0)\n"
		"local found = false\n"
		"for _, t in ipairs(s.list) do\n"
		"	if t.window == 'AnimProbe' and t.property == 'Backcolor' and t.forever == false then found = true end\n"
		"end\n"
		"assert(found, 'the track is not in the list')", "animationStats counts and lists the track");
	run("AnimA:finish()\nassert(not AnimA:isRunning())", "finish ends it");
	if (!(w->getBackColor() == gui::Color(1.f, 0.f, 0.f, 1.f)))
		fail("finish does not give the end colour");
	run("AnimA:finish() AnimA:cancel() AnimA:restore()", "an Animation that has ended takes every call");

	// one number for both axes of Scale, the scheme's duration unless given
	run("this:animate{ Scale = 0.5, duration = 0.1 }", "a Scale track starts");
	animator.step(0.1f);
	if (!(w->getScale() == gui::point(0.5f, 0.5f)))
		fail("Scale = 0.5 does not end at 0.5 0.5");
	const float schemeDuration = system.getWindowManager().getTransitionDuration();
	run("AnimS = this:animate{ Scale = 1 }", "a track without a duration starts");
	if (schemeDuration > 0.02f)
	{
		animator.step(schemeDuration * 0.5f);
		run("assert(AnimS:isRunning(), 'it ended before the scheme\\'s duration')", "the scheme's duration applies");
	}
	animator.step(schemeDuration + 0.01f);
	run("assert(not AnimS:isRunning())", "and ends after it");
	if (!(w->getScale() == gui::point(1.f, 1.f)))
		fail("Scale = 1 does not end at 1 1");

	// onDone: true at the end, false when cancelled, once for a call with several properties
	run("DoneWith = nil\n"
		"this:animate{ Opacity = 0.5, duration = 0.1, onDone = function(finished) DoneWith = finished end }", "a track with onDone starts");
	animator.step(0.2f);
	run("assert(DoneWith == true, 'onDone got ' .. tostring(DoneWith))", "onDone runs with true at the end");
	run("DoneWith = nil\n"
		"AnimC = this:animate{ Opacity = 1, duration = 1, onDone = function(finished) DoneWith = finished end }\n"
		"AnimC:cancel()\n"
		"assert(DoneWith == false, 'onDone got ' .. tostring(DoneWith))\n"
		"assert(not AnimC:isRunning())", "onDone runs with false after cancel");
	run("DoneCount = 0 DoneAll = nil\n"
		"AnimD = this:animate{ Opacity = 0.2, Translate = Point(10, 0), duration = 0.1,\n"
		"	onDone = function(finished) DoneCount = DoneCount + 1 DoneAll = finished end }\n"
		"assert(AnimD:isRunning())", "two properties in one call start");
	animator.step(0.2f);
	run("assert(DoneCount == 1 and DoneAll == true, 'onDone ran ' .. tostring(DoneCount) .. ' times')", "onDone runs once for the call");
	if (!about(w->getOpacity(), 0.2f) || !(w->getTranslate() == gui::point(10.f, 0.f)))
		fail("both properties of one call reach their ends");
	run("DoneCount = 0 DoneAll = nil\n"
		"AnimD = this:animate{ Opacity = 1, Translate = Point(0, 0), duration = 1,\n"
		"	onDone = function(finished) DoneCount = DoneCount + 1 DoneAll = finished end }\n"
		"this:animate{ Opacity = 0.2, duration = 0.1 }", "a second call takes one property over");
	animator.step(2.f);
	run("assert(DoneCount == 1 and DoneAll == false, 'onDone ran ' .. tostring(DoneCount) .. ' times with ' .. tostring(DoneAll))",
		"onDone runs once, with false, when one of its tracks was replaced");
	// A call replaces an older track whose onDone stops every track of the
	// window, the call's first one too, while the call is still starting
	// its others: onDone runs once, after the last of them. The call counts
	// a property before it starts it, so the count cannot reach 0 early.
	run("DoneCount = 0 DoneAll = nil\n"
		"OldRan = false this:animate{ Opacity = 0.9, duration = 5, onDone = function() OldRan = true this:stopAnimations() OldLeft = gui:animationStats().tracks end }\n"
		"this:animate{ Opacity = 0.1, Translate = Point(3, 0), duration = 0.1,\n"
		"	onDone = function(finished) DoneCount = DoneCount + 1 DoneAll = finished end }\n"
		"assert(OldRan and OldLeft == " + std::to_string(tracksBefore) + ", 'the older onDone did not stop every track')\n"
		"assert(DoneCount == 0, 'onDone ran while the call was starting its tracks')",
		"an older track's onDone stops the call's tracks while it starts them");
	animator.step(0.2f);
	run("assert(DoneCount == 1 and DoneAll == false, 'onDone ran ' .. tostring(DoneCount) .. ' times with ' .. tostring(DoneAll))",
		"onDone runs once, with false, when the call's tracks are stopped while it starts");

	// onDone runs with `this` set to the window, as its handlers do: the
	// press of docs/animation.md, as written there
	run("this.scale = Point(1, 1)\n"
		"this:animate{ Scale = 0.96, duration = 0.08, easing = 'quad-out',\n"
		"	onDone = function(finished)\n"
		"		DoneThis = this:getName()\n"
		"		if finished then this:animate{ Scale = 1, duration = 0.25, easing = 'back-out' } end\n"
		"	end }", "the documented press starts");
	{
		const size_t errors = log.errors.size();
		animator.step(0.1f);
		run("assert(DoneThis == 'AnimProbe', 'this in onDone is ' .. tostring(DoneThis))", "onDone sees the window as this");
		if (!animator.hasTracks())
			fail("onDone did not start the way back");
		animator.step(0.5f);
		if (!(w->getScale() == gui::point(1.f, 1.f)))
			fail("the documented press does not come back to 1");
		if (log.errors.size() != errors)
			fail("the documented press logs an error");
	}

	// the render-only properties, set and read at once from a script
	run("this.opacity = 0.25 assert(this.opacity == 0.25)\n"
		"this.modulate = Color(1, 0.5, 0.25, 0.5) assert(this.modulate.g == 0.5 and this.opacity == 0.5)\n"
		"this.translate = Point(5, 6) assert(this.translate.x == 5 and this.translate.y == 6)\n"
		"this.scale = Point(2, 3) assert(this.scale.x == 2 and this.scale.y == 3)\n"
		"this.pivot = Point(0, 1) assert(this.pivot.x == 0 and this.pivot.y == 1)\n"
		"this.transformInput = true assert(this.transformInput == true)", "the render-only properties are script properties");
	if (!(w->getTranslate() == gui::point(5.f, 6.f)) || !(w->getScale() == gui::point(2.f, 3.f)) || !w->getTransformInput() || !about(w->getOpacity(), 0.5f))
		fail("the script's render-only values did not reach the window");
	// a fade in: the start value is there before the first tick
	run("this.opacity = 0 this:animate{ Opacity = 1, duration = 1, easing = 'linear' }", "a fade in from 0");
	animator.step(0.5f);
	if (!about(w->getOpacity(), 0.5f))
		fail("the fade in did not start from the value the script set");
	run("this:stopAnimations()\n"
		"this.modulate = Color(1, 1, 1, 1) this.translate = Point(0, 0) this.scale = Point(1, 1) this.pivot = Point(0.5, 0.5) this.transformInput = false",
		"back to the defaults");
	if (w->hasRenderProps())
		fail("the defaults set from a script do not free the storage");

	// restore, as a call and as an option
	run("AnimE = this:animate{ Translate = Point(50, 0), duration = 1, easing = 'linear' }", "a Translate track starts");
	animator.step(0.5f);
	if (!about(w->getTranslate().x, 25.f))
		fail("Translate is not half way");
	run("AnimE:restore()", "restore");
	if (!(w->getTranslate() == gui::point(0.f, 0.f)))
		fail("restore does not give the start value back");
	run("this:animate{ Translate = Point(50, 0), duration = 0.1, restore = true }", "a track that restores starts");
	animator.step(0.05f);
	if (w->getTranslate().x <= 0.f)
		fail("the restoring track does not move");
	animator.step(0.1f);
	if (!(w->getTranslate() == gui::point(0.f, 0.f)))
		fail("restore = true does not put the start value back at the end");

	// a delay, and a value in its text form
	run("this:animate{ Backcolor = '0 1 0 1', duration = 0.1, delay = 0.5 }", "a text value starts");
	animator.step(0.3f);
	if (!(w->getBackColor() == gui::Color(1.f, 0.f, 0.f, 1.f)))
		fail("a delayed track writes before its delay is over");
	animator.step(0.4f);
	if (!(w->getBackColor() == gui::Color(0.f, 1.f, 0.f, 1.f)))
		fail("a colour given as text does not arrive");

	// a property that does not exist, or a value that does not fit: one
	// warning each, and the others in the call run
	size_t warnings = log.warnings.size();
	run("AnimF = this:animate{ NoSuch = 1, Opacity = 0, duration = 0.1 }\nassert(AnimF:isRunning())", "an unknown property is left out");
	if (log.warnings.size() != warnings + 1)
		fail("an unknown property gives " + std::to_string(log.warnings.size() - warnings) + " warnings, not one");
	animator.step(0.1f);
	if (w->getOpacity() != 0.f)
		fail("Opacity does not animate beside an unknown property");
	warnings = log.warnings.size();
	run("this:animate{ Opacity = Point(1, 1), Scale = 2, duration = 0.1 }", "a value of the wrong type is left out");
	if (log.warnings.size() != warnings + 1)
		fail("a value that does not fit gives " + std::to_string(log.warnings.size() - warnings) + " warnings, not one");
	animator.step(0.1f);
	if (!(w->getScale() == gui::point(2.f, 2.f)) || w->getOpacity() != 0.f)
		fail("the property beside a misfit does not animate, or the misfit did");
	warnings = log.warnings.size();
	run("local a = this:animate{ Layout = 'diagonal', duration = 0.1 }\nassert(not a:isRunning())",
		"an enum word the property does not have is left out");
	if (log.warnings.size() != warnings + 1)
		fail("an enum word the property does not have gives " + std::to_string(log.warnings.size() - warnings) + " warnings, not one");
	warnings = log.warnings.size();
	run("local a = this:animate{ Opacity = 1, duration = 'soon', easing = 'no such curve', repeats = -3 }\n"
		"assert(a:isRunning())", "options that cannot be read are left at their defaults");
	if (log.warnings.size() != warnings + 3)
		fail("three unreadable options give " + std::to_string(log.warnings.size() - warnings) + " warnings, not three");
	run("this:stopAnimations()", "stopAnimations");
	// a whole number an int cannot hold is refused, not wrapped
	{
		const int tab = w->getTabIndex();
		warnings = log.warnings.size();
		run("local a = this:animate{ TabIndex = 3e9, duration = 0.1 }\nassert(not a:isRunning(), 'TabIndex = 3e9 runs')\n"
			"local b = this:animate{ TabIndex = -3e9, duration = 0.1 }\nassert(not b:isRunning(), 'TabIndex = -3e9 runs')",
			"a number past the int range");
		if (log.warnings.size() != warnings + 2)
			fail("two numbers past the int range give " + std::to_string(log.warnings.size() - warnings) + " warnings, not two");
		animator.step(0.2f);
		if (w->getTabIndex() != tab)
			fail("a number past the int range reached TabIndex: " + std::to_string(w->getTabIndex()));
		run("this:animate{ TabIndex = 2147483647, duration = 0.1 }", "the largest int");
		animator.step(0.2f);
		if (w->getTabIndex() != 2147483647)
			fail("the largest int does not reach TabIndex: " + std::to_string(w->getTabIndex()));
		w->setTabIndex(tab);
	}
	// a number for a size rule reads the same whatever the C locale's
	// point. Luau reads number text by that point too, so the chunk with
	// 12.5 in it is compiled first, in the C locale.
	run("function AnimWidth() return this:animate{ Width = 12.5, duration = 0.1 } end", "a function that animates Width");
	{
		const char* comma[] = { "de_DE.UTF-8", "de_DE", "fr_FR.UTF-8", "ru_RU.UTF-8", "German" };
		bool set = false;
		for (const char* name : comma)
			if (std::setlocale(LC_NUMERIC, name) && *std::localeconv()->decimal_point == ',')
			{
				set = true;
				break;
			}
		if (!set)
		{
			std::setlocale(LC_NUMERIC, "C");
			printf("no locale with a decimal comma: the size rule check is skipped\n");
		}
		else
		{
			run("AnimWidth()", "a size rule from a number, in a comma locale");
			animator.step(0.2f);
			std::setlocale(LC_NUMERIC, "C");
			const gui::SizeRule width = w->getLayoutWidth();
			if (width.kind != gui::SizeRule::Fixed || width.value != 12.5f)
				fail("Width = 12.5 in a comma locale ends at kind " + std::to_string(width.kind) + ", " + std::to_string(width.value));
			w->setLayoutWidth(gui::SizeRule());
		}
	}
	warnings = log.warnings.size();
	run("local a = this:animate{ duration = 1 }\nassert(not a:isRunning())\n"
		"local b = this:animate(5)\nassert(not b:isRunning())\nb:cancel()", "a call with nothing to animate returns an Animation");
	if (log.warnings.size() != warnings + 1)
		fail("animate(5) does not warn once");

	// forever, in both directions, until stopped
	run("AnimG = this:animate{ Opacity = 1, duration = 0.1, repeats = 'forever', reverse = true }\n"
		"local forever = false\n"
		"for _, t in ipairs(gui:animationStats().list) do\n"
		"	if t.window == 'AnimProbe' and t.property == 'Opacity' then forever = t.forever end\n"
		"end\n"
		"assert(forever == true)", "a forever track is listed as one");
	animator.step(0.15f);
	const float there = w->getOpacity();
	animator.step(0.07f);
	if (!(there > 0.f && there < 1.f) || about(w->getOpacity(), there))
		fail("a forever track with reverse does not keep moving");
	run("this:stopAnimations()\nassert(not AnimG:isRunning())\n"
		"assert(gui:animationStats().tracks == " + std::to_string(tracksBefore) + ")", "stopAnimations cancels every track of the window");

	// the name reaches On_AnimationEnd once for a call
	w->addScriptEventHandler("On_AnimationEnd", "if eventArgs.animation == 'pop' and eventArgs.finished then PopEnded = (PopEnded or 0) + 1 end");
	run("PopEnded = 0\nthis:animate{ Scale = 1, Opacity = 1, duration = 0.1, name = 'pop' }", "a named call starts");
	animator.step(0.2f);
	run("assert(PopEnded == 1, 'On_AnimationEnd named pop ran ' .. tostring(PopEnded) .. ' times')", "On_AnimationEnd carries the name once");
	// the name comes when the last property of the call stops, even when
	// another call takes one of its properties over
	w->addScriptEventHandler("On_AnimationEnd", "if eventArgs.animation == 'slide' then SlideEvents = (SlideEvents or 0) + 1 SlideFinished = eventArgs.finished end");
	run("SlideEvents = 0 SlideFinished = nil\n"
		"this:animate{ Opacity = 0.3, Translate = Point(2, 0), duration = 1, name = 'slide' }\n"
		"this:animate{ Translate = Point(0, 0), duration = 0.1 }\n"
		"assert(SlideEvents == 0, 'the name came with the first track to stop')", "a named call loses one property");
	animator.step(2.f);
	run("assert(SlideEvents == 1 and SlideFinished == false, 'On_AnimationEnd named slide ran ' .. tostring(SlideEvents) .. ' times with '"
		" .. tostring(SlideFinished))", "On_AnimationEnd carries the name once, after the last track");

	// a hidden window's track waits unless told to run
	w->setVisible(false);
	run("this:animate{ Translate = Point(8, 0), duration = 0.1 }", "a track on a hidden window starts");
	animator.step(0.2f);
	if (!(w->getTranslate() == gui::point(0.f, 0.f)))
		fail("a hidden window's track ran");
	run("this:animate{ Translate = Point(8, 0), duration = 0.1, whenHidden = 'run' }", "whenHidden = 'run'");
	animator.step(0.2f);
	if (!(w->getTranslate() == gui::point(8.f, 0.f)))
		fail("whenHidden = 'run' does not run a hidden window's track");
	w->setVisible(true);

	// user states by name
	run("this:setState('User1', true)\nassert(this:hasState('user1'))\nassert(not this:hasState('User2'))", "setState sets a user state");
	if (!w->hasState(gui::State::User1) || w->hasState(gui::State::User2))
		fail("setState('User1', true) does not set the bit");
	run("this:setState('USER1', false)\nassert(not this:hasState('User1'))", "setState clears it");
	warnings = log.warnings.size();
	const unsigned short mask = w->getStateMask();
	run("this:setState('Hovered', true)\nassert(not this:hasState('Hovered'))", "setState refuses a state the library owns");
	if (log.warnings.size() != warnings + 1 || w->getStateMask() != mask)
		fail("setState('Hovered') must warn once and change nothing");
	warnings = log.warnings.size();
	run("this:setState('Nope', true)\nassert(this:hasState('Nope') == false)", "an unknown state name");
	if (log.warnings.size() != warnings + 2 || w->getStateMask() != mask)
		fail("an unknown state name must warn in setState and in hasState, and change nothing");

	// A handler may destroy the window while a call replaces one of its
	// tracks: the call ends without touching the window again, and no track
	// is left on it.
	{
		gui::WindowBase* doomed = system.createWindow(&system.getRootWindow(), "AnimDoomed", "Panel");
		const gui::PropId translate = doomed ? gui::PropertyTable::instance().find(*doomed, "Translate") : gui::InvalidProp;
		if (!doomed || translate == gui::InvalidProp)
			fail("no window to destroy");
		else
		{
			gui::AnimOptions options;
			options.onDone = [doomed](bool) {
				gui::window_ptr keep = doomed->ptr();
				doomed->getParentConst()->remove(keep);
			};
			animator.animateTo(*doomed, translate, gui::StyleValue::of(gui::point(9.f, 9.f)), 5.f, gui::Easing(), options);
			// Translate is replaced first, then Scale and Opacity start
			if (!scripts.ExecuteString("AnimDoom = this:animate{ Opacity = 0.2, Scale = 2, Translate = Point(4, 4), duration = 1 }",
					doomed, "animation_test"))
				fail(std::string("animate on a window its handler destroys: ") + scripts.GetLastError());
			if (system.find("AnimDoomed"))
				fail("the handler did not remove the window");
			if (animator.stats().tracks != tracksBefore)
				fail("tracks are left on a window destroyed during animate: " + std::to_string(animator.stats().tracks - tracksBefore));
			if (!scripts.ExecuteString("assert(not AnimDoom:isRunning())\nAnimDoom:cancel()", "animation_test"))
				fail(std::string("the Animation of a window destroyed during animate: ") + scripts.GetLastError());
			animator.step(0.1f);
		}
	}

	// an Animation outlives its window
	run("AnimLast = this:animate{ Opacity = 0.5, duration = 5 }", "a last track starts");
	{
		gui::window_ptr keep = w->ptr();
		w->getParentConst()->remove(keep);
	}
	if (!scripts.ExecuteString("assert(not AnimLast:isRunning())\nAnimLast:cancel() AnimLast:finish() AnimLast:restore()", "animation_test"))
		fail(std::string("an Animation of a destroyed window: ") + scripts.GetLastError());
	if (animator.stats().tracks != tracksBefore)
		fail("tracks are left over");
	return failures;
}

// Styles from Lua: classes, local styles, sheets, variables, explain and
// reset, each once, with its effect read from C++.
static int checkStyles(gui::System& system, CollectingLog& log)
{
	int failures = 0;
	auto fail = [&](const std::string& what) { printf("FAIL: styles: %s\n", what.c_str()); ++failures; };
	gui::ScriptSystem& scripts = system.getScriptSystem();
	gui::WindowBase* w = system.createWindow(&system.getRootWindow(), "StyleProbe", "Button");
	if (!w)
	{
		fail("no probe window");
		return failures;
	}
	auto run = [&](const std::string& chunk, const char* what) {
		if (!scripts.ExecuteString(chunk, w, "style_test"))
		{
			fail(std::string(what) + ": " + scripts.GetLastError());
			return false;
		}
		return true;
	};
	gui::PropertyTable& table = gui::PropertyTable::instance();
	auto shows = [&](const char* prop, const char* text) {
		const gui::PropId id = table.find(*w, prop);
		gui::StyleValue want, got;
		return id != gui::InvalidProp && table.parse(id, text, want) && table.get(table.bind(id, *w), got) && got == want;
	};

	run("this:addClass('scripted')\nassert(this:hasClass('scripted'))", "addClass");
	if (!w->hasClass("scripted"))
		fail("addClass does not reach the window");
	// loaded twice, as a script that runs again after System::reset does: one copy
	run("assert(gui:loadStyles('guitest/styles/script.styles') == true)\n"
		"assert(gui:loadStyles('guitest/styles/script.styles') == true)\n"
		"assert(gui:loadStyles('guitest/styles/missing.styles') == false)", "loadStyles");
	// the missing file's error is the one this check asked for
	const std::size_t missing = (std::size_t)std::count_if(log.errors.begin(), log.errors.end(),
		[](const std::string& e) { return e.find("missing.styles") != std::string::npos; });
	if (missing != 1)
		fail("gui:loadStyles of a missing file logs one error");
	log.errors.erase(std::remove_if(log.errors.begin(), log.errors.end(),
		[](const std::string& e) { return e.find("missing.styles") != std::string::npos; }), log.errors.end());
	run("gui:setVar('scriptColor', '0 0 1 1')", "setVar");
	system.updateStyles();
	if (!shows("Backcolor", "1 0 0 1") || !shows("Forecolor", "0 0 1 1"))
		fail("the sheet gui:loadStyles loaded and the variable gui:setVar set do not apply");

	run("this:setStyle{ Backcolor = Color(0, 1, 0, 1), TextGlowSize = '6', state = 'hovered pressed' }", "setStyle with a state");
	run("this:setStyle{ TextOutlineWidth = 2 }", "setStyle with none");
	system.updateStyles();
	if (!shows("TextOutlineWidth", "2") || shows("Backcolor", "0 1 0 1"))
		fail("setStyle: a stateless value applies, a stated one waits for its states");
	w->setStateBits(gui::State::Hovered | gui::State::Pressed, true);
	system.updateStyles();
	if (!shows("Backcolor", "0 1 0 1") || !shows("TextGlowSize", "6"))
		fail("setStyle: the stated values apply with both states");
	run("local e = gui:explainStyle(this, 'Backcolor')\n"
		"assert(e.origin == 'styled', 'origin ' .. tostring(e.origin))\n"
		"assert(#e.entries == 2, #e.entries .. ' entries')\n"
		"assert(e.entries[1].won == true and e.entries[1].source == 'local')\n"
		"assert(e.entries[2].selector == '.scripted' and e.entries[2].value == '1 0 0 1' and e.entries[2].won == false)\n"
		"assert(type(e.value) == 'string')", "explainStyle");

	run("this:animate{ Backcolor = Color(1, 1, 1, 1), duration = 5 }", "a track starts");
	system.animator().step(1.f);
	run("this:resetStyles()", "resetStyles");
	if (system.animator().find(*w, table.find(*w, "Backcolor")) || !shows("Backcolor", "0 1 0 1"))
		fail("wnd:resetStyles leaves a track or another value");
	run("this:animate{ Backcolor = Color(1, 1, 1, 1), duration = 5 }", "a second track starts");
	run("gui:resetStyles()", "gui:resetStyles");
	if (system.animator().find(*w, table.find(*w, "Backcolor")))
		fail("gui:resetStyles leaves a track");

	run("this:removeClass('scripted')\nassert(not this:hasClass('scripted'))", "removeClass");
	w->setStateBits(gui::State::Hovered | gui::State::Pressed, false);
	system.updateStyles();
	if (w->hasClass("scripted") || shows("Forecolor", "0 0 1 1"))
		fail("removeClass: the class and its rule are gone");
	{
		gui::window_ptr keep = w->ptr();
		w->getParentConst()->remove(keep);
	}
	return failures;
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		fprintf(stderr, "usage: %s <data directory>\n", argv[0]);
		return 2;
	}

	setvbuf(stdout, nullptr, _IONBF, 0);

	std::string root = argv[1];
	if (root.empty() || root[root.size() - 1] != '/')
		root += '/';

	CollectingLog log;
	NullDevice device;
	gui::filesystem_ptr fs = std::make_shared<DiskFilesystem>(root);
	gui::Renderer renderer(device, fs);

	int failures = 0;
	{
		gui::System system(renderer, "default", nullptr, log);

		if (!system.loadXml("guitest/test.xml"))
		{
			printf("FAIL: guitest/test.xml did not load\n");
			return 1;
		}

		gui::WindowBase* window = system.find("TestWindow");
		if (!window)
		{
			printf("FAIL: TestWindow is missing\n");
			return 1;
		}

		gui::ScriptSystem& scripts = system.getScriptSystem();
		if (!scripts.ExecuteString(s_checks, window, "script_test"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}

		// A broken script must be reported, not swallowed or fatal.
		if (scripts.ExecuteString("this is not a script", window, "syntax_error")
			|| scripts.GetLastError().empty())
		{
			printf("FAIL: a syntax error was not reported\n");
			++failures;
		}
		if (scripts.ExecuteString("error('raised on purpose')", window, "runtime_error")
			|| scripts.GetLastError().find("raised on purpose") == std::string::npos)
		{
			printf("FAIL: a runtime error was not reported\n");
			++failures;
		}

		// A handler's loaded function is kept from its second run on and run
		// again. It still counts as one text under each name it runs as, and
		// each run sees the globals the one before it left.
		for (int run = 0; run < 4; ++run)
		{
			if (!scripts.ExecuteString("RepeatCount = (RepeatCount or 0) + 1", window, "repeat_count"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
			}
		}
		if (!scripts.ExecuteString("assert(RepeatCount == 4, 'ran ' .. tostring(RepeatCount) .. ' times')", window, "repeat_check"))
		{
			printf("FAIL: %s\n", scripts.GetLastError().c_str());
			++failures;
		}
		for (int run = 0; run < 3; ++run)
		{
			static const char* const names[] = { "first_name", "second_name" };
			for (size_t n = 0; n < 2; ++n)
			{
				if (scripts.ExecuteString("error('same text')", window, names[n])
					|| scripts.GetLastError().find(std::string(names[n]) + ":1:") == std::string::npos)
				{
					printf("FAIL: an error under the name %s reads: %s\n", names[n], scripts.GetLastError().c_str());
					++failures;
				}
			}
		}

		// An event argument arrives as its real class, as luabind delivered
		// it: handlers read 'eventArgs.mbutton' without a cast.
		{
			gui::MouseEventArgs mouse;
			mouse.name = "On_MouseButton";
			mouse.mbutton = gui::EventArgs::Right;
			mouse.mstate = gui::EventArgs::Down;
			mouse.mouseX = 12;

			gui::EventArgs* base = &mouse;
			gui::setScriptGlobal(scripts.getLuaState(), base, "eventArgs");
			if (!scripts.ExecuteString(
					"assert(eventArgs.name == 'On_MouseButton')\n"
					"assert(eventArgs.mbutton == EventArgs.Right, 'mbutton is ' .. tostring(eventArgs.mbutton) .. ', Right is ' .. tostring(EventArgs.Right))\n"
					"assert(eventArgs.mstate == EventArgs.Down, 'mstate is ' .. tostring(eventArgs.mstate) .. ', Down is ' .. tostring(EventArgs.Down))\n"
					"assert(to_mouseargs(eventArgs).mouseX == 12)\n"
					"eventArgs.handled = true\n"
					"eventArgs.mouseX = 99\n",
					window, "event_args"))
			{
				printf("FAIL: %s\n", scripts.GetLastError().c_str());
				++failures;
			}
			else if (!mouse.handled || mouse.mouseX != 99)
			{
				printf("FAIL: a script's writes to eventArgs did not reach C++\n");
				++failures;
			}
			gui::setScriptGlobal(scripts.getLuaState(), 0, "eventArgs");
		}

		// Frames and input: every handler in the sample layout that the
		// pointer reaches runs here, with 'eventArgs' set by the library.
		for (int frame = 0; frame < 3; ++frame)
		{
			system.tick(0.016f);
			system.draw();
			system.render();
		}

		// before the pointer below clicks the window's Close button
		failures += checkLayoutsWindow(system);

		for (int y = 8; y < 768; y += 12)
		{
			for (int x = 8; x < 1024; x += 12)
			{
				system.handle_event(mouseMove(x, y));
				system.handle_event(mouseButton(true));
				system.handle_event(mouseButton(false));
			}
			system.tick(0.016f);
			system.draw();
			system.render();
		}

		failures += checkMemoryStats(system);
		failures += checkTextShaping(system);
		failures += checkEmojiShaping(root);
		failures += checkFieldSkin(system, device);
		failures += checkControls(system, device);
		failures += checkAnimation(system, log);
		failures += checkStyles(system, log);
		failures += checkSandbox(system);
		failures += checkEvaluate(system);
		failures += checkValueHandles(system);
		failures += checkManyBatches(system, renderer, device, window);
		failures += checkTiledClip(renderer, device);
		failures += checkEventSubscriptions();

		// A full reset closes the script state and opens a new one (the
		// sample does this to reload edited files); everything must bind again.
		system.reset();
		window = system.loadXml("guitest/test.xml") ? system.find("TestWindow") : nullptr;
		if (!window || !system.getScriptSystem().ExecuteString(s_checks, window, "script_test"))
		{
			printf("FAIL: after reset: %s\n", system.getScriptSystem().GetLastError().c_str());
			++failures;
		}
		system.tick(0.016f);
		system.draw();
		system.render();
	}

	failures += checkHostState(fs);
	failures += checkHostValueCleanup(fs);
	failures += checkEvaluateNoState(fs);

	int checksRan = 0;
	for (const std::string& m : log.messages)
		if (m == "script checks passed")
			++checksRan;

	if (checksRan != 2)
	{
		printf("FAIL: the script checks did not run to the end\n");
		++failures;
	}

	if (!log.errors.empty())
	{
		printf("FAIL: %d error(s) logged\n", (int)log.errors.size());
		++failures;
	}

	printf(failures ? "script_test FAILED\n" : "script_test passed\n");
	return failures ? 1 : 0;
}
