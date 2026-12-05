#pragma once

#include <cstddef>
#include <functional>
#include <list>
#include <map>

namespace gui
{
	namespace events
	{
		namespace details
		{
			class base_sender;
			class base_listener;
			class base_events_manager;

			class base_events_manager
			{
			protected:
				base_events_manager();
				virtual ~base_events_manager();

			public:
				virtual void unsubscribe(base_listener*) = 0;
				virtual void unsubscribe(base_listener*, void*) = 0;
			};
		}

		template <typename Event>
		class manager: public details::base_events_manager
		{
			struct subscription {
				details::base_listener *m_listener; 
				void *sender;
				std::function<void(Event)>  handler;

				bool operator==(const subscription &s) {
					return m_listener == s.m_listener;
				}
			};

			typedef std::list<subscription> subscriptions_list;
			typedef std::map<void*, subscriptions_list> subscriptions_map;

		public:
			static manager& get() {
				static manager instance;
				return instance;
			}

			// Subscribe listener to receive events in functor func from sender (0 means from all senders)
			void subscribe(details::base_listener *listener, std::function<void(Event)> func, void *sender) {
				subscription s = { listener, sender, func};
				
				// check for duplicates
				subscriptions_list &subs = m_subscriptions[sender];
				typename subscriptions_list::iterator i = subs.begin();
				for (; i != subs.end(); ++i) {
					if (i->m_listener == listener) {
						return;
					}
				}

				subs.push_back(s);
			}

			void unsubscribe(details::base_listener *listener) override {
				typename subscriptions_map::iterator mi = m_subscriptions.begin();
				while (mi != m_subscriptions.end()) {
					subscriptions_list &subs = mi->second;
					for (typename subscriptions_list::iterator i = subs.begin(); i != subs.end(); ++i) {
						if (i->m_listener == listener) {
							subs.erase(i);
							break;
						}
					}
					if (subs.empty())
						mi = m_subscriptions.erase(mi);
					else
						++mi;
				}
			}

			void unsubscribe(details::base_listener *listener, void *sender) override
			{
				typename subscriptions_map::iterator mi = m_subscriptions.find(sender);
				if (mi == m_subscriptions.end()) return;
				subscriptions_list& concrete_subs = mi->second;
				for (typename subscriptions_list::iterator i = concrete_subs.begin(); i != concrete_subs.end(); ++i) {
					if (i->m_listener == listener) {
						concrete_subs.erase(i);
						break;
					}
				}
				if (concrete_subs.empty())
					m_subscriptions.erase(mi);
			}

			// how many senders have a subscription list (tests)
			size_t senderCount() const { return m_subscriptions.size(); }

			void send(const Event& event, void *sender)
			{
				deliver(event, nullptr);
				deliver(event, sender);
			}

		private:
			bool subscribed(details::base_listener *listener, void *sender) const
			{
				typename subscriptions_map::const_iterator mi = m_subscriptions.find(sender);
				if (mi == m_subscriptions.end()) return false;
				for (const subscription& s : mi->second)
					if (s.m_listener == listener) return true;
				return false;
			}

			// find(), not operator[]: a sender nobody listens to must not leave
			// an empty list behind for unsubscribe() to walk forever after.
			// The handlers run from a copy: one may unsubscribe or destroy a
			// listener (its own as well), which erases from the list or the map,
			// and a listener no longer subscribed by its turn is skipped.
			void deliver(const Event& event, void *sender)
			{
				typename subscriptions_map::iterator mi = m_subscriptions.find(sender);
				if (mi == m_subscriptions.end()) return;
				const subscriptions_list subs = mi->second;
				for (const subscription& s : subs)
					if (subscribed(s.m_listener, sender))
						s.handler(event);
			}

			manager () {}
			~manager() {}

			manager(const manager&);
			manager& operator= (const manager&);

			subscriptions_map m_subscriptions;
		};

		namespace details
		{
			class base_listener
			{
			protected:
				base_listener();
				virtual ~base_listener();

				template <typename Event>
				void subscribe( std::function<void(Event)> f, void *sender = nullptr) {
					m_subscribed = true;
					manager<Event>::get().subscribe(this,f,sender);
				}

				template <typename Event>
				void unsubscribe(void *sender) {
					manager<Event>::get().unsubscribe(this, sender);
				}

				template <typename Event>
				void unsubscribe() {
					manager<Event>::get().unsubscribe(this);
				}

			private:
				base_listener(const base_listener&);
				base_listener& operator= (const base_listener&);

				// set once it subscribes: destroying a listener that never did
				// (most windows) walks no subscription lists
				bool m_subscribed = false;
			};


			class base_sender
			{
			protected:
				base_sender();
				virtual ~base_sender();

				template<typename Event>
				void send(const Event& event) {
					manager<Event>::get().send(event, this);
				}

			private:
				base_sender(const base_sender&);
				base_sender& operator= (const base_sender&);
			};
		}

		struct listener	: private details::base_listener
		{
			template <typename Event>
			void subscribe( std::function<void(Event)> func, details::base_sender *sender=nullptr ) {
				details::base_listener::subscribe<Event>(func,sender);
			}

			template<typename Event, typename Class, typename EventArg>
			// The sender is typed, not void*: events are keyed by the sender's
			// base_sender address, which is not the address of the whole object.
			void subscribe (void (Class::*ptr)(EventArg), details::base_sender *sender=nullptr) {
				Class* self = static_cast<Class*>(this);
				// The handler may take the event by non-const reference, so it gets a local copy.
				details::base_listener::subscribe<Event>(
					std::function<void(Event)>([self, ptr](Event e) { (self->*ptr)(e); }), sender );
			}

			template <typename Event>
			void unsubscribe(details::base_sender* sender) {
				details::base_listener::unsubscribe<Event>(sender);
			}

			template <typename Event>
			void unsubscribe() {
				details::base_listener::unsubscribe<Event>();
			}
		};

		struct sender: public listener, public details::base_sender
		{
		};
	}
}//gui