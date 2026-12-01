#pragma once

// A cache of named, shared resources (textures, imagesets, fonts...).
//
// get() returns the live instance of a key, or makes one with the creator.
// The manager keeps only weak references to what it hands out, so a resource
// is released when its last user lets go. Released resources can be kept for
// reuse within a size budget (least recently released go first), pinned so
// they stay loaded with no users, or replaced by a default resource when the
// creator fails.
//
// Every member is thread-safe. The creator, the not-found handler and the
// destructors of resources always run without the manager's lock held, so any
// of them may call back into the same manager. Handed-out pointers stay valid
// after the manager is destroyed or cleared; they just stop being tracked.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gui
{
	// What to do when the creator returns nothing for a key.
	enum class NotFoundAction
	{
		ReturnNull,     // give the caller an empty pointer
		ReturnDefault,  // give the caller the default resource, if one is set
		Retry,          // call the creator again (up to Options::maxAttempts in all)
	};

	template<class T, class Key = std::string, class Hash = std::hash<Key>, class KeyEqual = std::equal_to<Key>>
	class ResourceManager
	{
	public:
		using Ptr = std::shared_ptr<T>;
		// Makes the resource for a key, or returns an empty pointer.
		using Creator = std::function<Ptr(const Key&)>;
		// Size of a resource for the budget, in any unit (bytes, say). Without
		// one every resource counts 1, and the budget is a number of resources.
		using Sizer = std::function<std::size_t(const T&)>;
		// Decides what happens when the creator fails; attempt counts from 1.
		using NotFoundHandler = std::function<NotFoundAction(const Key&, unsigned attempt)>;

		struct Options
		{
			// Total size of released resources kept for reuse; 0 frees them at once.
			std::size_t cacheBudget = 0;
			// Upper bound on creator calls for one request when the handler retries.
			unsigned maxAttempts = 3;
		};

		struct Stats
		{
			std::size_t live = 0;        // resources handed out and still in use
			std::size_t liveSize = 0;
			std::size_t cached = 0;      // released resources kept for reuse
			std::size_t cachedSize = 0;
			std::size_t pinned = 0;
		};

		explicit ResourceManager(Creator creator, Sizer sizer = {}, Options options = {})
			: m_state(std::make_shared<State>(std::move(creator), std::move(sizer), options))
		{
		}

		ResourceManager(const ResourceManager&) = delete;
		ResourceManager& operator=(const ResourceManager&) = delete;

		// The live or cached instance of key, or a new one from the creator.
		// When creation fails the not-found handler decides; with no handler the
		// default resource is returned if one is set, otherwise an empty pointer.
		Ptr get(const Key& key) { return acquire(key, true); }

		// The live or cached instance of key; never calls the creator.
		Ptr find(const Key& key) { return acquire(key, false); }

		// Gets key and keeps it loaded until unpin(), clear() or the manager goes.
		Ptr pin(const Key& key)
		{
			Ptr res = get(key);
			if (!res)
				return res;
			Ptr previous;
			std::lock_guard<std::mutex> lock(m_state->mutex);
			Ptr& slot = m_state->pinned[key];
			previous = std::move(slot); // released after the lock, see Releaser
			slot = res;
			return res;
		}

		void unpin(const Key& key)
		{
			Ptr released;
			std::lock_guard<std::mutex> lock(m_state->mutex);
			auto it = m_state->pinned.find(key);
			if (it == m_state->pinned.end())
				return;
			released = std::move(it->second);
			m_state->pinned.erase(it);
		}

		// The resource handed out when creation fails. It is created on first
		// use and then held for as long as it stays the default.
		void setDefault(const Key& key)
		{
			Ptr released;
			std::lock_guard<std::mutex> lock(m_state->mutex);
			m_state->defaultKey = key;
			released = std::move(m_state->defaultResource);
		}

		void setNotFoundHandler(NotFoundHandler handler)
		{
			std::lock_guard<std::mutex> lock(m_state->mutex);
			m_state->notFound = std::move(handler);
		}

		// Changes the budget for released resources, evicting what no longer fits.
		void setCacheBudget(std::size_t budget)
		{
			std::vector<Ptr> evicted;
			std::lock_guard<std::mutex> lock(m_state->mutex);
			m_state->options.cacheBudget = budget;
			m_state->evictLocked(evicted);
		}

		// Frees every released resource kept for reuse.
		void trimCache()
		{
			std::vector<Ptr> evicted;
			std::lock_guard<std::mutex> lock(m_state->mutex);
			m_state->dropCacheLocked(evicted);
		}

		// Forgets every resource: drops the cache, the pins and the default, and
		// stops tracking live ones (their holders keep them; the next get makes
		// a new instance). Use it when resources become invalid, e.g. on the
		// loss of a graphics context.
		void clear()
		{
			std::vector<Ptr> released;
			std::lock_guard<std::mutex> lock(m_state->mutex);
			State& s = *m_state;
			s.dropCacheLocked(released);
			for (auto& pinned : s.pinned)
				released.push_back(std::move(pinned.second));
			s.pinned.clear();
			released.push_back(std::move(s.defaultResource));
			s.live.clear();
			s.liveSize = 0;
		}

		// Calls f(key, resource) for every live resource.
		template<class F>
		void forEach(F&& f)
		{
			std::vector<std::pair<Key, Ptr>> snapshot;
			{
				std::lock_guard<std::mutex> lock(m_state->mutex);
				snapshot.reserve(m_state->live.size());
				for (auto& entry : m_state->live)
					if (Ptr res = entry.second.handle.lock())
						snapshot.emplace_back(entry.first, std::move(res));
			}
			for (auto& item : snapshot)
				f(static_cast<const Key&>(item.first), *item.second);
		}

		Stats stats() const
		{
			std::lock_guard<std::mutex> lock(m_state->mutex);
			const State& s = *m_state;
			Stats out;
			for (auto& entry : s.live)
				if (!entry.second.handle.expired())
					++out.live;
			out.liveSize = s.liveSize;
			out.cached = s.cache.size();
			out.cachedSize = s.cachedSize;
			out.pinned = s.pinned.size();
			return out;
		}

	private:
		struct Entry
		{
			std::weak_ptr<T> handle;
			std::size_t size = 0;
			std::uint64_t id = 0;
		};

		struct CacheItem
		{
			Key key;
			Ptr object;
			std::size_t size = 0;
		};

		using CacheList = std::list<CacheItem>;

		// Everything the manager tracks. Handed-out pointers reach it through a
		// weak reference, so they outlive the manager safely.
		struct State
		{
			State(Creator c, Sizer z, Options o)
				: creator(std::move(c)), sizer(std::move(z)), options(o)
			{
			}

			mutable std::mutex mutex;
			const Creator creator;
			const Sizer sizer;
			Options options;
			NotFoundHandler notFound;
			std::optional<Key> defaultKey;
			Ptr defaultResource;

			std::unordered_map<Key, Entry, Hash, KeyEqual> live;
			CacheList cache; // front is the most recently released
			std::unordered_map<Key, typename CacheList::iterator, Hash, KeyEqual> cacheIndex;
			std::unordered_map<Key, Ptr, Hash, KeyEqual> pinned;
			std::size_t liveSize = 0;
			std::size_t cachedSize = 0;
			std::atomic<std::uint64_t> nextId{1};

			// Called when the last user of a handed-out pointer lets go. Objects
			// that must be destroyed go to `garbage`, which the caller frees
			// after unlocking.
			void release(const Key& key, std::uint64_t id, Ptr object, std::vector<Ptr>& garbage)
			{
				std::lock_guard<std::mutex> lock(mutex);
				auto it = live.find(key);
				// A different id means the entry was cleared or replaced since:
				// this instance is no longer tracked, so it is simply freed.
				if (it == live.end() || it->second.id != id)
				{
					garbage.push_back(std::move(object));
					return;
				}
				const std::size_t size = it->second.size;
				liveSize -= size;
				live.erase(it);

				if (options.cacheBudget == 0 || size > options.cacheBudget)
				{
					garbage.push_back(std::move(object));
					return;
				}
				auto old = cacheIndex.find(key);
				if (old != cacheIndex.end())
					takeCachedLocked(old, garbage);
				cache.push_front(CacheItem{key, std::move(object), size});
				cacheIndex[key] = cache.begin();
				cachedSize += size;
				evictLocked(garbage);
			}

			void takeCachedLocked(typename std::unordered_map<Key, typename CacheList::iterator, Hash, KeyEqual>::iterator index,
				std::vector<Ptr>& out)
			{
				auto item = index->second;
				cachedSize -= item->size;
				out.push_back(std::move(item->object));
				cache.erase(item);
				cacheIndex.erase(index);
			}

			void evictLocked(std::vector<Ptr>& garbage)
			{
				while (cachedSize > options.cacheBudget && !cache.empty())
					takeCachedLocked(cacheIndex.find(cache.back().key), garbage);
			}

			void dropCacheLocked(std::vector<Ptr>& garbage)
			{
				for (auto& item : cache)
					garbage.push_back(std::move(item.object));
				cache.clear();
				cacheIndex.clear();
				cachedSize = 0;
			}
		};

		// Deleter of handed-out pointers: it owns the real object and hands it
		// back to the manager (or frees it) when the last user lets go.
		struct Releaser
		{
			std::weak_ptr<State> state;
			Key key;
			std::uint64_t id;
			Ptr object;

			void operator()(T*)
			{
				std::vector<Ptr> garbage; // freed after release() has unlocked
				Ptr obj = std::move(object);
				if (auto s = state.lock())
					s->release(key, id, std::move(obj), garbage);
			}
		};

		// The live instance of key, or an empty pointer.
		Ptr liveLocked(const Key& key) const
		{
			auto it = m_state->live.find(key);
			return it != m_state->live.end() ? it->second.handle.lock() : Ptr();
		}

		Ptr acquire(const Key& key, bool create)
		{
			State& s = *m_state;
			std::vector<Ptr> garbage; // declared before the lock: freed after unlocking
			std::unique_lock<std::mutex> lock(s.mutex);

			if (Ptr res = liveLocked(key))
				return res;

			Ptr object;
			std::size_t size = 0;
			auto cached = s.cacheIndex.find(key);
			if (cached != s.cacheIndex.end())
			{
				size = cached->second->size;
				std::vector<Ptr> taken;
				s.takeCachedLocked(cached, taken);
				object = std::move(taken.front());
				lock.unlock();
			}
			else
			{
				if (!create)
					return Ptr();
				NotFoundHandler notFound = s.notFound;
				const bool hasDefault = s.defaultKey.has_value() && !(KeyEqual()(*s.defaultKey, key));
				const unsigned maxAttempts = s.options.maxAttempts > 0 ? s.options.maxAttempts : 1;
				lock.unlock();

				// The creator runs unlocked: loading may be slow, and it may
				// get other resources from this manager.
				for (unsigned attempt = 1; !object; ++attempt)
				{
					object = s.creator(key);
					if (object)
						break;
					NotFoundAction action = notFound ? notFound(key, attempt)
						: (hasDefault ? NotFoundAction::ReturnDefault : NotFoundAction::ReturnNull);
					if (action == NotFoundAction::Retry && attempt < maxAttempts)
						continue;
					if (action == NotFoundAction::ReturnDefault && hasDefault)
						return defaultResource();
					return Ptr();
				}
				size = s.sizer ? s.sizer(*object) : 1;
			}

			// Wrap outside the lock too: if allocation throws, the deleter runs
			// and must be able to lock.
			const std::uint64_t id = s.nextId.fetch_add(1);
			Ptr handle(object.get(), Releaser{m_state, key, id, object});
			object.reset();

			lock.lock();
			if (Ptr winner = liveLocked(key))
			{
				// Another thread made the same key meanwhile: use theirs.
				garbage.push_back(std::move(handle));
				return winner;
			}
			Entry& entry = s.live[key];
			s.liveSize -= entry.size; // an expired entry whose release is pending
			entry = Entry{handle, size, id};
			s.liveSize += size;
			return handle;
		}

		Ptr defaultResource()
		{
			Key key;
			{
				std::lock_guard<std::mutex> lock(m_state->mutex);
				if (m_state->defaultResource || !m_state->defaultKey)
					return m_state->defaultResource;
				key = *m_state->defaultKey;
			}
			Ptr res = get(key);
			Ptr previous;
			std::lock_guard<std::mutex> lock(m_state->mutex);
			// keep it only if it is still the default
			if (m_state->defaultKey && KeyEqual()(*m_state->defaultKey, key))
			{
				previous = std::move(m_state->defaultResource);
				m_state->defaultResource = res;
			}
			return res;
		}

		std::shared_ptr<State> m_state;
	};
}
