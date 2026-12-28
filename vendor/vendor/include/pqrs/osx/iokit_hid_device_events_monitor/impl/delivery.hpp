#pragma once

// (C) Copyright Takayama Fumihiko 2018.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include <atomic>
#include <cstdlib>
#include <exception>
#include <functional>
#include <pqrs/signal_slot/signal.hpp>
#include <utility>

namespace pqrs::osx {
// The monitor owns this endpoint until native work and dispatcher delivery stop.
struct iokit_hid_device_events_monitor::delivery final : dispatcher::dispatcher_client {
  dispatcher::dispatcher_client_constructor_exception_guard guard_{*this};

  explicit delivery(std::weak_ptr<dispatcher::dispatcher> dispatcher)
      : dispatcher_client(std::move(dispatcher)) {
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

  void set_initial_callbacks(handlers& callbacks) {
    initial_subscription_ = connect(callbacks);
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

  [[nodiscard]] signal_slot::scoped_connection connect(handlers& callbacks) {
    if (!callbacks.started && !callbacks.stopped && !callbacks.device_removed &&
        !callbacks.input_values_arrived && !callbacks.input_report_arrived && !callbacks.error_occurred) {
      return {};
    }

    auto stored = std::make_shared<handlers>(std::move(callbacks));

    if (!active) {
      return {};
    }

    return notifications_.connect([this, stored = std::move(stored)](const notification& event, std::exception_ptr& first_error) {
      if (active) {
        try {
          event(*stored);
        } catch (...) {
          if (!first_error) {
            first_error = std::current_exception();
          }
        }
      }
    });
  }

  void started(const started_event& event) {
    deliver<&handlers::started>(event);
  }

  void stopped(const stopped_event& event) {
    deliver<&handlers::stopped>(event);
  }

  void device_removed() {
    deliver<&handlers::device_removed>();
  }

  void input_values_arrived(const input_values& event) {
    deliver<&handlers::input_values_arrived>(event);
  }

  void input_report_arrived(const input_report& event) {
    deliver<&handlers::input_report_arrived>(event);
  }

  void error_occurred(const error_event& event) {
    deliver<&handlers::error_occurred>(event);
  }

  std::atomic<bool> active{true};
  std::atomic<bool> seized{false};

private:
  // Subscribers share one signal; its function borrows arguments only during
  // synchronous emission. The handler member is selected at compile time.
  using notification = std::function<void(const handlers&)>;

  template <auto Member, typename... Args>
  void deliver(const Args&... args) {
    notification_scope scope(*this);

    std::exception_ptr first_error;
    notifications_([&](const handlers& callbacks) {
      if (const auto& handler = callbacks.*Member) {
        handler(args...);
      }
    },
                   first_error);
    if (first_error) {
      std::rethrow_exception(first_error);
    }
  }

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

  signal_slot::signal<void(const notification&, std::exception_ptr&)> notifications_;
  signal_slot::scoped_connection initial_subscription_;
};
} // namespace pqrs::osx
