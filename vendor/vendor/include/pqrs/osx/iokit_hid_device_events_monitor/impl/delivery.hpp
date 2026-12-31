#pragma once

// (C) Copyright Takayama Fumihiko 2018.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include <atomic>
#include <cstdlib>
#include <utility>

namespace pqrs::osx {
// The monitor owns this endpoint until native work and dispatcher delivery stop.
struct iokit_hid_device_events_monitor::delivery final : dispatcher::dispatcher_client {
  dispatcher::dispatcher_client_constructor_exception_guard guard_{*this};

  explicit delivery(std::weak_ptr<dispatcher::dispatcher> dispatcher, handlers callbacks)
      : dispatcher_client(std::move(dispatcher)),
        callbacks_(std::move(callbacks)) {
    guard_.initialize();
  }

  ~delivery() override {
    detach_from_dispatcher();
  }

  void abort_if_in_notification_callback() const noexcept {
    for (auto scope = notification_scope::current_; scope; scope = scope->previous_) {
      if (scope->owner_ == this) {
        std::abort();
      }
    }
  }

  [[nodiscard]] bool can_deliver() const {
    return active && attached();
  }

  template <typename Function>
  bool post(Function function) {
    return active &&
           enqueue_to_dispatcher([this, function = std::move(function)] {
             if (active) {
               function(*this);
             }
           });
  }

  template <auto Member, typename... Args>
  bool post_notification(Args... args) {
    return post([... args = std::move(args)](delivery& output) {
      output.deliver<Member>(args...);
    });
  }

  template <auto Member, typename... Args>
  void deliver(const Args&... args) {
    if (active) {
      notification_scope scope(*this);
      if (const auto& handler = callbacks_.*Member) { handler(args...); }
    }
  }

  std::atomic<bool> active{true};
  std::atomic<bool> seized{false};

private:
  struct notification_scope final {
    explicit notification_scope(delivery& owner) noexcept
        : owner_(&owner), previous_(std::exchange(current_, this)) {}

    ~notification_scope() {
      current_ = previous_;
    }

    delivery* owner_;
    notification_scope* previous_;
    inline static thread_local notification_scope* current_{nullptr};
  };

  const handlers callbacks_;
};
} // namespace pqrs::osx
