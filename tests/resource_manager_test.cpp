// Unit tests for gui::ResourceManager (src/guilib/src/resourcemanager.h).
// Plain executable: prints each failed check and exits 1 if any failed.

#include "src/resourcemanager.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace
{
	int g_failures = 0;

#define CHECK(cond) \
	do { if (!(cond)) { ++g_failures; std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

	// A resource that counts how many instances exist and were made.
	struct Res
	{
		static std::atomic<int> alive;
		std::string name;
		std::size_t bytes;
		std::function<void()> onDestroy;

		Res(std::string n, std::size_t b) : name(std::move(n)), bytes(b) { ++alive; }
		~Res() { --alive; if (onDestroy) onDestroy(); }
	};
	std::atomic<int> Res::alive{0};

	using Manager = gui::ResourceManager<Res>;
	using Ptr = Manager::Ptr;

	// Creator that makes "<name>" with a size of 10 bytes, fails for names
	// starting with "missing", and counts its calls per key.
	struct Factory
	{
		std::map<std::string, int> calls;
		std::mutex mutex;

		Manager::Creator creator()
		{
			return [this](const std::string& key) -> Ptr {
				{
					std::lock_guard<std::mutex> lock(mutex);
					++calls[key];
				}
				if (key.rfind("missing", 0) == 0)
					return nullptr;
				return std::make_shared<Res>(key, 10);
			};
		}

		int callsFor(const std::string& key)
		{
			std::lock_guard<std::mutex> lock(mutex);
			return calls[key];
		}
	};

	std::size_t bytesOf(const Res& r) { return r.bytes; }

	Manager::Options budget(std::size_t bytes)
	{
		Manager::Options o;
		o.cacheBudget = bytes;
		return o;
	}

	void reuses_live_resource()
	{
		Factory f;
		Manager m(f.creator());
		Ptr a = m.get("a");
		Ptr b = m.get("a");
		CHECK(a && a == b);
		CHECK(a->name == "a");
		CHECK(f.callsFor("a") == 1);
		CHECK(m.stats().live == 1);
	}

	// The bug the old TextureCache had: after a release, the new instance was
	// never stored, so every later request loaded the resource again.
	void remembers_resource_made_after_release()
	{
		Factory f;
		Manager m(f.creator());
		m.get("a").reset();
		CHECK(Res::alive == 0);
		Ptr first = m.get("a");
		Ptr second = m.get("a");
		CHECK(first == second);
		CHECK(f.callsFor("a") == 2);
	}

	void frees_released_resource_without_budget()
	{
		Factory f;
		Manager m(f.creator());
		Ptr a = m.get("a");
		CHECK(Res::alive == 1);
		a.reset();
		CHECK(Res::alive == 0);
		CHECK(m.stats().live == 0);
		CHECK(m.stats().cached == 0);
	}

	void find_never_creates()
	{
		Factory f;
		Manager m(f.creator(), {}, budget(5));
		CHECK(!m.find("a"));
		CHECK(f.callsFor("a") == 0);
		Ptr a = m.get("a");
		CHECK(m.find("a") == a);
		a.reset();
		// cached resources count as found
		CHECK(m.find("a") != nullptr);
		CHECK(f.callsFor("a") == 1);
	}

	void keeps_released_resources_within_budget()
	{
		Factory f;
		Manager m(f.creator(), bytesOf, budget(25));
		Res* raw = m.get("a").get();
		CHECK(Res::alive == 1);
		auto s = m.stats();
		CHECK(s.live == 0 && s.cached == 1 && s.cachedSize == 10);

		Ptr again = m.get("a");
		CHECK(again.get() == raw);           // the same object came back
		CHECK(f.callsFor("a") == 1);
		s = m.stats();
		CHECK(s.live == 1 && s.liveSize == 10 && s.cached == 0 && s.cachedSize == 0);
	}

	void evicts_least_recently_released()
	{
		Factory f;
		Manager m(f.creator(), bytesOf, budget(25));
		Ptr a = m.get("a"), b = m.get("b"), c = m.get("c");
		a.reset();
		b.reset();
		CHECK(Res::alive == 3);
		c.reset(); // 30 bytes released: a goes
		CHECK(Res::alive == 2);
		CHECK(m.stats().cachedSize == 20);
		CHECK(!m.find("a"));
		CHECK(m.find("b") && m.find("c"));
		CHECK(f.callsFor("b") == 1 && f.callsFor("c") == 1);
	}

	void does_not_cache_resource_larger_than_budget()
	{
		Manager m([](const std::string& k) { return std::make_shared<Res>(k, 100); }, bytesOf, budget(50));
		m.get("big").reset();
		CHECK(Res::alive == 0);
		CHECK(m.stats().cached == 0);
	}

	void shrinking_budget_evicts()
	{
		Factory f;
		Manager m(f.creator(), bytesOf, budget(100));
		m.get("a").reset();
		m.get("b").reset();
		CHECK(Res::alive == 2);
		m.setCacheBudget(10);
		CHECK(Res::alive == 1);
		CHECK(m.find("b")); // most recently released survives
		m.trimCache();
		CHECK(Res::alive == 0);
	}

	void pin_keeps_resource_loaded()
	{
		Factory f;
		Manager m(f.creator());
		Res* raw = m.pin("a").get();
		CHECK(Res::alive == 1);
		CHECK(m.stats().pinned == 1);
		CHECK(m.get("a").get() == raw);
		CHECK(f.callsFor("a") == 1);
		m.unpin("a");
		CHECK(Res::alive == 0);
		m.unpin("a"); // harmless
		CHECK(!m.pin("missing"));
		CHECK(m.stats().pinned == 0);
	}

	void returns_default_when_creation_fails()
	{
		Factory f;
		Manager m(f.creator());
		CHECK(!m.get("missing"));
		m.setDefault("fallback");
		Ptr a = m.get("missing");
		Ptr b = m.get("missing.png");
		CHECK(a && a->name == "fallback");
		CHECK(a == b);
		CHECK(f.callsFor("fallback") == 1); // the default is held, not remade
		a.reset();
		b.reset();
		CHECK(Res::alive == 1);
		// a missing default gives nothing rather than looping
		m.setDefault("missing-default");
		CHECK(Res::alive == 0);
		CHECK(!m.get("missing"));
	}

	void handler_decides_on_failure()
	{
		Factory f;
		Manager m(f.creator());
		m.setDefault("fallback");
		m.setNotFoundHandler([](const std::string&, unsigned) { return gui::NotFoundAction::ReturnNull; });
		CHECK(!m.get("missing"));

		// retries are capped by maxAttempts
		std::vector<unsigned> attempts;
		m.setNotFoundHandler([&](const std::string&, unsigned n) {
			attempts.push_back(n);
			return gui::NotFoundAction::Retry;
		});
		CHECK(!m.get("missing-x"));
		CHECK(f.callsFor("missing-x") == 3);
		CHECK((attempts == std::vector<unsigned>{1, 2, 3}));

		m.setNotFoundHandler([](const std::string&, unsigned) { return gui::NotFoundAction::ReturnDefault; });
		Ptr d = m.get("missing-y");
		CHECK(d && d->name == "fallback");
	}

	void retry_can_succeed()
	{
		int calls = 0;
		Manager m([&](const std::string& k) { return ++calls < 2 ? nullptr : std::make_shared<Res>(k, 1); });
		m.setNotFoundHandler([](const std::string&, unsigned) { return gui::NotFoundAction::Retry; });
		Ptr a = m.get("flaky");
		CHECK(a && calls == 2);
		CHECK(m.get("flaky") == a);
	}

	void handles_outlive_manager()
	{
		Factory f;
		Ptr a, pinned;
		{
			Manager m(f.creator(), bytesOf, budget(100));
			a = m.get("a");
			pinned = m.pin("p");
			m.get("cached").reset();
			CHECK(Res::alive == 3);
		}
		CHECK(Res::alive == 2); // the cache went with the manager
		CHECK(a->name == "a");
		a.reset();
		pinned.reset();
		CHECK(Res::alive == 0);
	}

	void clear_forgets_everything()
	{
		Factory f;
		Manager m(f.creator(), bytesOf, budget(100));
		Ptr old = m.get("a");
		m.pin("p");
		m.setDefault("fallback");
		m.get("missing");
		m.get("c").reset();
		CHECK(Res::alive == 4);

		m.clear();
		CHECK(Res::alive == 1); // only the one still held
		auto s = m.stats();
		CHECK(s.live == 0 && s.cached == 0 && s.pinned == 0 && s.liveSize == 0);

		Ptr fresh = m.get("a");
		CHECK(fresh != old);
		CHECK(f.callsFor("a") == 2);
		old.reset(); // must not untrack the new instance
		CHECK(m.get("a") == fresh);
		CHECK(m.stats().live == 1);
	}

	void creator_may_use_manager()
	{
		Manager* self = nullptr;
		Manager m([&](const std::string& k) -> Ptr {
			auto r = std::make_shared<Res>(k, 1);
			if (k == "parent")
			{
				Ptr child = self->get("child");
				r->onDestroy = [child] {};
			}
			return r;
		});
		self = &m;
		Ptr parent = m.get("parent");
		CHECK(parent && m.find("child"));
		CHECK(m.stats().live == 2);
		parent.reset();
		CHECK(Res::alive == 0);
	}

	void destructor_may_use_manager()
	{
		Factory f;
		Manager m(f.creator(), bytesOf, budget(15));
		bool fetched = false;
		{
			Ptr a = m.get("a");
			a->onDestroy = [&] { fetched = m.get("b") != nullptr; };
		}
		// budget 15: a is cached; releasing b pushes a out, and a's destructor
		// asks the manager for b while the eviction is under way
		m.get("b").reset();
		CHECK(fetched);
		CHECK(Res::alive == 1);
	}

	void for_each_visits_live_resources()
	{
		Factory f;
		Manager m(f.creator(), bytesOf, budget(100));
		Ptr a = m.get("a"), b = m.get("b");
		m.get("c").reset();
		std::vector<std::string> seen;
		m.forEach([&](const std::string& key, Res& r) {
			CHECK(key == r.name);
			seen.push_back(key);
			m.get("from-callback"); // may use the manager
		});
		std::sort(seen.begin(), seen.end());
		CHECK((seen == std::vector<std::string>{"a", "b"}));
	}

	void survives_concurrent_use()
	{
		Factory f;
		Manager m(f.creator(), bytesOf, budget(60));
		std::atomic<int> mismatches{0};
		std::vector<std::thread> threads;
		for (int t = 0; t < 8; ++t)
		{
			threads.emplace_back([&, t] {
				std::mt19937 rng(t);
				std::vector<Ptr> held;
				for (int i = 0; i < 3000; ++i)
				{
					std::string key = "k" + std::to_string(rng() % 16);
					switch (rng() % 6)
					{
					case 0: if (Ptr p = m.find(key)) if (p->name != key) ++mismatches; break;
					case 1: if (!held.empty()) held.erase(held.begin() + rng() % held.size()); break;
					case 2: if (rng() % 50 == 0) m.clear(); break;
					case 3: if (rng() % 20 == 0) m.pin(key); else m.unpin(key); break;
					default:
					{
						Ptr p = m.get(key);
						if (!p || p->name != key) ++mismatches;
						if (held.size() < 6) held.push_back(std::move(p));
					}
					}
				}
			});
		}
		for (auto& th : threads)
			th.join();
		CHECK(mismatches == 0);
		m.clear();
		CHECK(Res::alive == 0);
		auto s = m.stats();
		CHECK(s.live == 0 && s.liveSize == 0 && s.cachedSize == 0);
	}

	struct Test
	{
		const char* name;
		void (*run)();
	};
}

int main()
{
	const Test tests[] = {
		{"reuses_live_resource", reuses_live_resource},
		{"remembers_resource_made_after_release", remembers_resource_made_after_release},
		{"frees_released_resource_without_budget", frees_released_resource_without_budget},
		{"find_never_creates", find_never_creates},
		{"keeps_released_resources_within_budget", keeps_released_resources_within_budget},
		{"evicts_least_recently_released", evicts_least_recently_released},
		{"does_not_cache_resource_larger_than_budget", does_not_cache_resource_larger_than_budget},
		{"shrinking_budget_evicts", shrinking_budget_evicts},
		{"pin_keeps_resource_loaded", pin_keeps_resource_loaded},
		{"returns_default_when_creation_fails", returns_default_when_creation_fails},
		{"handler_decides_on_failure", handler_decides_on_failure},
		{"retry_can_succeed", retry_can_succeed},
		{"handles_outlive_manager", handles_outlive_manager},
		{"clear_forgets_everything", clear_forgets_everything},
		{"creator_may_use_manager", creator_may_use_manager},
		{"destructor_may_use_manager", destructor_may_use_manager},
		{"for_each_visits_live_resources", for_each_visits_live_resources},
		{"survives_concurrent_use", survives_concurrent_use},
	};

	for (const Test& test : tests)
	{
		const int before = g_failures;
		test.run();
		if (Res::alive != 0)
		{
			++g_failures;
			std::printf("  FAILED: %d resource(s) leaked\n", (int)Res::alive);
			Res::alive = 0;
		}
		std::printf("%s %s\n", g_failures == before ? "ok  " : "FAIL", test.name);
	}
	std::printf("%d failure(s)\n", g_failures);
	return g_failures == 0 ? 0 : 1;
}
