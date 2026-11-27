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
  // Register a handler for events of type EventT.
  //
  // Fn&& is a *forwarding reference*, not an rvalue reference: Fn is
  // deduced from the argument, so the parameter binds to lvalues AND
  // rvalues, and reference collapsing decides what it is:
  //   named lambda (lvalue) -> Fn deduced as T& -> parameter is T&  -> copied
  //   temporary  (rvalue)   -> Fn deduced as T   -> parameter is T&& -> moved
  // (There is no "reference to a reference": & and && collapse, and an
  // lvalue-reference component anywhere in the chain wins.)
  // std::forward<Fn> propagates that value category, so make_shared moves
  // the handler when it may and copies it when it must.
  //
  // The handler is heap-allocated once (shared_ptr) and stored as a
  // type-erased std::function<void(const void*)> under
  // type_index(typeid(EventT)) — the runtime identity of the event TYPE,
  // so one map serves every event type. The wrapper's static_cast is
  // unchecked by design: the key IS the invariant — this handler only
  // ever receives pointers from publish<EventT> for this same EventT.
  // Costs: one allocation per subscription (wiring time, never the hot
  // path); per event, a map lookup plus two indirections, no inlining
  // across the handler boundary. Full reasoning + interview framing:
  // docs/book/03-events.md (knowledge box) and 14-interview-readiness.md.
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
