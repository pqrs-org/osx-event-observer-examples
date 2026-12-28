#pragma once

// (C) Copyright Takayama Fumihiko 2018.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include <pqrs/osx/iokit_hid_device_events_monitor/impl/delivery.hpp>
#include <pqrs/osx/iokit_hid_device_events_monitor/impl/run_loop_state.hpp>

namespace pqrs::osx {
inline void iokit_hid_device_events_monitor::initialize_shared_run_loop_thread(cf::run_loop_thread::failure_policy failure_policy) {
  detail::iokit_hid_device_events_monitor_shared_run_loop_thread::instance().initialize(failure_policy);
}

inline void iokit_hid_device_events_monitor::terminate_shared_run_loop_thread() {
  detail::iokit_hid_device_events_monitor_shared_run_loop_thread::instance().terminate();
}

inline std::expected<std::unique_ptr<iokit_hid_device_events_monitor>, iokit_hid_device_events_monitor::make_error> iokit_hid_device_events_monitor::make(make_parameters parameters) {
  if (!parameters.device) {
    return std::unexpected(make_error::invalid_device);
  }
  if (parameters.options.open_retry_interval < std::chrono::milliseconds::zero()) {
    return std::unexpected(make_error::invalid_retry_interval);
  }
  auto dispatcher = parameters.dispatcher.lock();
  if (!dispatcher) {
    return std::unexpected(make_error::dispatcher_unavailable);
  }
  auto lease = detail::iokit_hid_device_events_monitor_shared_run_loop_thread::instance().acquire();
  if (!lease) {
    return std::unexpected(make_error::shared_run_loop_unavailable);
  }
  auto delivery = std::make_unique<iokit_hid_device_events_monitor::delivery>(dispatcher);
  if (!delivery->attached()) {
    return std::unexpected(make_error::dispatcher_unavailable);
  }
  auto state = std::make_unique<run_loop_state>(std::move(lease), parameters.device, parameters.options, *delivery);
  delivery->set_initial_callbacks(parameters.handlers);
  auto monitor = std::unique_ptr<iokit_hid_device_events_monitor>(
      new iokit_hid_device_events_monitor(std::move(delivery), std::move(state)));
  monitor->run_loop_state_->register_device();
  return monitor;
}

inline iokit_hid_device_events_monitor::iokit_hid_device_events_monitor(std::unique_ptr<delivery> delivery,
                                                                        std::unique_ptr<run_loop_state> run_loop_state) noexcept
    : delivery_(std::move(delivery)),
      run_loop_state_(std::move(run_loop_state)) {
}

inline iokit_hid_device_events_monitor::~iokit_hid_device_events_monitor() {
  delivery_->abort_if_in_notification_callback();
  run_loop_state_->dispose();
  // Input acknowledgements and notification handlers can still borrow native
  // state and callback captures. Detach and destroy delivery before that state.
  delivery_.reset();
  run_loop_state_.reset();
}

inline signal_slot::scoped_connection iokit_hid_device_events_monitor::connect(const handlers& callbacks) {
  auto copy = callbacks;
  return delivery_->connect(copy);
}

inline signal_slot::scoped_connection iokit_hid_device_events_monitor::connect(handlers&& callbacks) {
  return delivery_->connect(callbacks);
}

inline bool iokit_hid_device_events_monitor::seized() const noexcept {
  return delivery_->seized;
}

inline bool iokit_hid_device_events_monitor::dispatcher_thread() const {
  return delivery_->dispatcher_thread();
}
} // namespace pqrs::osx
