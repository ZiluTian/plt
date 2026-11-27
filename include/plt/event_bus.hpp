#pragma once
#include <functional>
#include <map>
#include <memory>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>

namespace plt {

// A single-threaded, type-erased publish/subscribe bus.
//
// Design notes (see docs/book/03-events.md):
//  - Single-threaded => event order is total, execution is deterministic.
//    That determinism is what lets the same strategy code run unchanged in
//    a backtest (replayed ticks) and a paper session (fresh ticks).
//  - Handlers run synchronously inside publish(): a handler may publish more
//    events (e.g. a strategy reacting to a snapshot by sending orders).
//  - Subscription order is registration order; keep it stable.
//  - In production this becomes one SPSC ring buffer per event type
//    (docs/book/11-from-prototype-to-production.md).
class EventBus {
 public:
  template <typename EventT, typename Fn>
  void subscribe(Fn&& fn) {
    auto holder = std::make_shared<Fn>(std::forward<Fn>(fn));
    auto key = std::type_index(typeid(EventT));
    handlers_[key].emplace_back(
        [holder](const void* p) { (*holder)(*static_cast<const EventT*>(p)); });
  }

  template <typename EventT>
  void publish(const EventT& e) {
    auto it = handlers_.find(std::type_index(typeid(EventT)));
    if (it == handlers_.end()) return;
    for (auto& h : it->second) h(&e);
  }

  bool hasSubscribers(const std::type_info& ti) const {
    return handlers_.count(std::type_index(ti)) > 0;
  }

 private:
  std::map<std::type_index, std::vector<std::function<void(const void*)>>> handlers_;
};

}  // namespace plt
