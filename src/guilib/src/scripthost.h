#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct lua_State;

namespace gui
{
	struct  ScriptObjectBase;
	class WindowBase;
	struct filesystem;
	typedef std::shared_ptr<filesystem> filesystem_ptr;

	class ScriptStack
	{
	public:
		ScriptStack();
		void clear();
		void push(ScriptObjectBase* obj);
		void pop(lua_State* state);
	private:
		std::vector<ScriptObjectBase*> m_stack;
	};

	/// What ScriptSystem::Evaluate made of a piece of Luau. ok: it ran, and
	/// type and text describe the first value it gave (nil for none). Not
	/// ok: it did not compile or failed as it ran, and error says why.
	struct EvalResult
	{
		bool ok = false;
		/// Luau's name for the value's type: nil, boolean, number, string,
		/// table, function, userdata, and so on
		std::string type;
		/// tostring of the value, but a capped entry count for a table and
		/// "<Type> <path>" for a window (the path as System::find takes it)
		std::string text;
		std::string error;
		/// A reference to the value, kept until ScriptSystem::releaseValue,
		/// when the run asked to keep it and it is a table or userdata;
		/// else 0.
		int ref = 0;
		/// The window's path, as System::find takes it, when the value is a
		/// window; else empty. For display: siblings may share a path.
		std::string windowPath;
		/// The window itself, when the value is one.
		std::weak_ptr<WindowBase> window;
	};

	/// One field of a kept table (ScriptSystem::fields): its key as text,
	/// and its value as Evaluate describes one.
	struct ValueField
	{
		std::string name;
		EvalResult value;
	};

	class  ScriptSystem
	{
	public:
		/// @brief - ctor
		/// @param externalState - to provide external luaState, 0 - to use own one.
		/// A state handed in stays the host's. The host may close it before this
		/// object is destroyed or reset, but must not use the object in between.
		ScriptSystem(filesystem_ptr fs, lua_State* externalState = nullptr);
		~ScriptSystem();

		void reset(lua_State* externalState = nullptr);

		lua_State* getLuaState();

		/// Locks the standard libraries and every global defined so far (the
		/// bindings) and gives scripts a shared environment of their own: they
		/// can add globals, but not replace or change a built-in one. Called by
		/// System once its bindings are registered, and only for a state the
		/// script system created itself; a host that passes its own lua_State
		/// keeps it as it is, or calls this after its own setup.
		void sandbox();
		bool isSandboxed() const { return m_sandboxed; }
		/// Lets scripts define a global called name although a built-in has
		/// it, "Tooltip" say: they then see their own, and the library goes on
		/// using the built-in. Takes effect at once and holds across reset().
		/// A state that is not sandboxed lets scripts replace every name.
		void allowReplacing(const std::string& name);
		bool ownsState() const { return !m_ext; }
		/// The host's state while the host keeps it open; nullptr once it is
		/// closed, and for a state the script system created itself.
		lua_State* hostState() const { return m_ext && hostStateOpen() ? m_state : nullptr; }

		/// Makes obj the script global `this` until popThis, as a handler's
		/// text has it: for a call into a script function kept from earlier,
		/// whose `this` would otherwise be the 0 a finished handler leaves.
		void pushThis(ScriptObjectBase* obj) { m_thisStack.push(obj); }
		void popThis() { m_thisStack.pop(m_state); }

		bool ExecuteString(const std::string& script, ScriptObjectBase* obj, const std::string& filename = "unknown event");
		bool ExecuteString(const std::string& script, const std::string& filename = "mem buffer");
		bool ExecuteFile(const std::string& filename);
		bool ExecuteFile(const std::string& filename, ScriptObjectBase* obj);

		const std::string& GetLastError() { return m_error; }

		/// Runs source as a console runs what is typed into it: as an
		/// expression ("return <source>") when it compiles as one, else as
		/// a chunk, in the environment ExecuteString runs scripts in, with
		/// the rights a layout's script has. chunkName names it in errors.
		/// The run may take timeoutSeconds: past that it is stopped with
		/// the error "evaluation took longer than <timeoutSeconds> s". The
		/// stop comes where Luau checks in (loops, calls and returns): a
		/// single long call into C, such as string.rep, is not cut short.
		/// A run started inside another (by a print handler, say) stops
		/// at the outer run's deadline when that comes first, with the
		/// outer run's error. Not ok, with the reason, when there is no
		/// Lua state, or the host's has been closed.
		/// With keep, a table or userdata result is kept: EvalResult::ref
		/// names it until releaseValue.
		EvalResult Evaluate(const std::string& source, const std::string& chunkName, double timeoutSeconds = 5.0, bool keep = false);

		/// The most fields fields() lists.
		static constexpr size_t kMaxProperties = 500;
		/// The fields of the table ref names: number keys first, from the
		/// lowest, then string keys sorted, then the others by their text.
		/// Read raw: no __index or __pairs runs. A deadline and a limit on
		/// key visits bound the scan and the value descriptions. Lists at
		/// most limit fields and sets overflow if any fields were omitted.
		/// With keep, each table or userdata gets a reference. Returns false
		/// for a ref that is not kept.
		bool fields(int ref, std::vector<ValueField>& out, bool keep, size_t limit = kMaxProperties, bool* overflow = nullptr);
		/// Lets the value go. A ref not kept, and 0, change nothing.
		void releaseValue(int ref);
		/// How many values are kept.
		size_t keptValues() const { return m_kept.size(); }

		/// Counts the resets: a kept value's ref means another value, or
		/// none, after one.
		unsigned generation() const { return m_generation; }

		/// The fields() calls in a request share the deadline and the
		/// number of key visits allowed for collecting and describing values.
		class FieldBudget
		{
		public:
			FieldBudget(ScriptSystem& scripts, double seconds);
			~FieldBudget();
			FieldBudget(const FieldBudget&) = delete;
			FieldBudget& operator=(const FieldBudget&) = delete;

		private:
			ScriptSystem& m_scripts;
			const bool m_outer;
		};

		/// Where the global print sends its line, the arguments as tostring
		/// makes them, joined by tabs; it writes the line to stdout too, as
		/// Luau's own print does (see setPrintEcho). Null for stdout alone,
		/// the default. The print that does this replaces Luau's in a state
		/// the script system makes itself, before sandbox() locks it; a
		/// host's own state keeps its print.
		void setPrintHandler(std::function<void(const std::string&)> handler);
		/// Whether that print writes its line to stdout: on by default. Off,
		/// the line goes to the print handler alone (a test that prints
		/// keeps its output clean).
		void setPrintEcho(bool echo) { m_printEcho = echo; }

		filesystem_ptr filesystem() { return m_filesystem; }

	protected:
		const std::string& LoadFile(const std::string& filename);
		std::string GetLuaError();
		bool Load(const std::string& script, const std::string& filename);
		bool Execute(const std::string& script, const std::string& filename);

	private:
		lua_State* m_state;
		std::string m_error;

		std::function<void(const std::string&)> m_print;
		bool m_printEcho = true;
		// the refs Evaluate and fields kept, not released yet
		std::set<int> m_kept;
		unsigned m_generation = 0;
		void forgetKeptValues();
		bool m_budgeted = false;
		std::chrono::steady_clock::time_point m_budgetEnd;
		size_t m_tableEntriesLeft = 0;
		// the global print, in a state of our own: what calls m_print
		static int print(lua_State* L);
		void installPrint();

		ScriptStack m_thisStack;
		bool m_ext;
		bool m_sandboxed = false;
		std::set<std::string> m_replaceable; // see allowReplacing

		filesystem_ptr m_filesystem;

		typedef std::map<std::string, std::string> script_cache_t;
		script_cache_t m_cache;

		// What has been made of a source text: its Luau bytecode, and the
		// function loaded from that under each chunk name the text has run
		// as. The name is part of the function (an error message cites it),
		// and there are few per text: a handler runs under its event's name.
		struct Compiled
		{
			std::string bytecode;
			std::vector<std::pair<std::string, int> > functions; // chunk name, registry reference (LUA_NOREF until it is kept)
		};
		typedef std::unordered_map<std::string, Compiled> bytecode_cache_t;
		bytecode_cache_t m_bytecode;
		void forgetCompiled();

		// A host may close its state while this object still has it. A
		// userdata kept in that state's registry is destroyed with the state
		// and sets the flag; nothing is given back to a state that is gone.
		std::shared_ptr<bool> m_hostStateClosed;
		int m_hostStateWatch = 0;
		bool hostStateOpen() const { return !m_hostStateClosed || !*m_hostStateClosed; }
		void watchHostState();
		void unwatchHostState();
	};
}
