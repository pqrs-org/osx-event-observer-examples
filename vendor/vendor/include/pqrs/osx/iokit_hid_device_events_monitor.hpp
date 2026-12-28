#pragma once

// pqrs::osx::iokit_hid_device_events_monitor v8.0.0

// (C) Copyright Takayama Fumihiko 2018.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hidsystem/IOHIDLib.h>
#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <pqrs/cf/run_loop_thread.hpp>
#include <pqrs/dispatcher.hpp>
#include <pqrs/gsl.hpp>
#include <pqrs/osx/chrono.hpp>
#include <pqrs/osx/iokit_return.hpp>
#include <pqrs/signal_slot/scoped_connection.hpp>
#include <span>
#include <string_view>
#include <vector>

namespace pqrs::osx {
class iokit_hid_device_events_monitor final {
public:
  struct connection final {
    // Native open options carried by lifecycle and input events.
    IOOptionBits open_options;

    [[nodiscard]] bool seized() const noexcept {
      return (open_options & kIOHIDOptionsTypeSeizeDevice) != 0;
    }
  };

  struct started_event final {
    connection opened;
  };

  enum class stop_reason {
    requested,
    device_removal,
    input_overrun,
  };

  struct stopped_event final {
    connection closed;
    stop_reason reason;
  };

  enum class error_source {
    open_retry_timer,
    dispatcher_watch_timer,
    report_size_limit,
    can_open,
    create_input_queue,
    open_device,
    input_report_filter_started,
    input_report_filter,
    close_device,
    input_overrun,
    input_report_callback,
  };

  struct error_event final {
    error_source source;
    iokit_return code;
    // Supplementary process-wide status, checked only after IOHIDQueueCreate
    // fails on macOS 10.15 or later. It does not establish the failure's cause
    // and never requests permission. Queue creation exposes no IOReturn:
    // code is synthesized as kIOReturnNotPermitted when access is denied,
    // or kIOReturnError otherwise.
    std::optional<IOHIDAccessType> input_monitoring_access{};

    [[nodiscard]] std::string_view message() const noexcept {
      switch (source) {
        case error_source::open_retry_timer:
          return "Create HID open retry timer";
        case error_source::dispatcher_watch_timer:
          return "Create HID dispatcher watch timer";
        case error_source::report_size_limit:
          return "HID maximum input report size exceeds the monitor limit";
        case error_source::can_open:
          return "can_open";
        case error_source::create_input_queue:
          if (input_monitoring_access) {
            switch (*input_monitoring_access) {
              case kIOHIDAccessTypeGranted:
                return "IOHIDQueueCreate (Input Monitoring access granted)";
              case kIOHIDAccessTypeDenied:
                return "IOHIDQueueCreate (Input Monitoring access denied)";
              case kIOHIDAccessTypeUnknown:
                return "IOHIDQueueCreate (Input Monitoring access not determined)";
            }
          }
          return "IOHIDQueueCreate";
        case error_source::open_device:
          return "IOHIDDeviceOpen";
        case error_source::input_report_filter_started:
          return "input_report_filter_started";
        case error_source::input_report_filter:
          return "input_report_filter";
        case error_source::close_device:
          return "IOHIDDeviceClose";
        case error_source::input_overrun:
          return "HID input delivery backlog exceeded";
        case error_source::input_report_callback:
          return "input report callback";
      }
      return "Unknown HID monitor error";
    }
  };

  struct input_values final {
    not_null_shared_ptr_t<const std::vector<cf::cf_ptr<IOHIDValueRef>>> values;
    connection source;
  };

  struct input_report final {
    uint32_t report_id;
    not_null_shared_ptr_t<const std::vector<uint8_t>> report;
    chrono::absolute_time_point time_stamp;
    connection source;
  };

  struct parameters final {
    IOOptionBits open_options{kIOHIDOptionsTypeNone};
    // Zero makes one attempt; a positive interval retries transient failures
    // and can_open deferrals. make() rejects a negative interval with
    // make_error::invalid_retry_interval.
    std::chrono::milliseconds open_retry_interval{1000};
    bool observe_input_values{true};
    // A device declaring a larger report than the monitor's input byte budget
    // fails to start with kIOReturnMessageTooLarge.
    bool observe_input_reports{false};

    // These callbacks run synchronously on the device run loop. They must
    // return without destroying a monitor, running a nested run loop, or
    // waiting for dispatcher work.
    std::function<bool(uint32_t, std::span<const uint8_t>)> input_report_filter;
    // Reset filter state after each native open. Throwing fails the start
    // before the connection is published.
    std::function<void()> input_report_filter_started;
    // Returning false defers opening until the next retry.
    std::function<bool(IOOptionBits)> can_open;
  };

private:
  struct delivery;
  class run_loop_state;

  std::unique_ptr<delivery> delivery_;
  std::unique_ptr<run_loop_state> run_loop_state_;

public:
  struct handlers final {
    std::function<void(const started_event&)> started{};
    std::function<void(const stopped_event&)> stopped{};
    // Emitted once on removal, including when idle.
    std::function<void()> device_removed{};
    // Input delivery is bounded. On overrun the run loop attempts to close.
    std::function<void(const input_values&)> input_values_arrived{};
    std::function<void(const input_report&)> input_report_arrived{};
    std::function<void(const error_event&)> error_occurred{};
  };

  enum class make_error {
    invalid_device,
    invalid_retry_interval,
    dispatcher_unavailable,
    shared_run_loop_unavailable,
  };

  [[nodiscard]] static std::string_view make_error_message(make_error error) noexcept {
    switch (error) {
      case make_error::invalid_device:
        return "HID device is null";
      case make_error::invalid_retry_interval:
        return "Invalid HID open retry interval";
      case make_error::dispatcher_unavailable:
        return "Dispatcher is unavailable";
      case make_error::shared_run_loop_unavailable:
        return "Shared HID device run loop is unavailable";
    }
    return "Unknown IOKit factory error";
  }

  struct make_parameters final {
    std::weak_ptr<pqrs::dispatcher::dispatcher> dispatcher;
    // Borrowed by make; a successful monitor retains the device.
    IOHIDDeviceRef _Nullable device{nullptr};
    parameters options{};
    iokit_hid_device_events_monitor::handlers handlers{};
  };

  // The dispatcher invokes handlers. Omitted handlers are ignored.
  // Reset or destroy the returned connection outside its callbacks.
  // If a handler throws, delivery continues and the first exception is rethrown.
  [[nodiscard]] signal_slot::scoped_connection connect(const handlers& callbacks);
  [[nodiscard]] signal_slot::scoped_connection connect(handlers&& callbacks);

  iokit_hid_device_events_monitor(const iokit_hid_device_events_monitor&) = delete;
  iokit_hid_device_events_monitor& operator=(const iokit_hid_device_events_monitor&) = delete;

  // Initialize before creating monitors and terminate after destroying them.
  // Keep the dispatcher alive until all monitors have been destroyed.
  // The shared run loop stays alive across monitor recreation. Duplicate
  // initialization/termination or termination with live monitors aborts.
  static void initialize_shared_run_loop_thread(cf::run_loop_thread::failure_policy failure_policy);
  static void terminate_shared_run_loop_thread();

  // Observation starts automatically after installing handlers. They may run
  // before make returns; create and assign on the dispatcher when a handler
  // needs to reference the owning variable. Open options stay fixed for this
  // instance; destroy it before opening the same device with a new monitor.
  // Returns an unexpected make_error for a null device, a negative retry
  // interval, or an unavailable dispatcher/shared run loop. Native setup errors
  // are reported through handlers. C++ allocation and callback-copy failures
  // can still throw.
  [[nodiscard]] static std::expected<std::unique_ptr<iokit_hid_device_events_monitor>, make_error> make(make_parameters parameters);

  // Cancels queued notifications and waits for native cleanup (best-effort
  // IOHIDDeviceClose, queue release, and callback unregistration) to finish.
  // Input release/handoff belongs to the owner; destruction does not wait for
  // queued dispatcher notifications. An already running handler finishes
  // before destruction returns. Handler and native callback captures are
  // released before returning. Destruction on the HID run loop or from one
  // of this monitor's notification handlers aborts. A handler can enqueue
  // destruction on the dispatcher to run after it returns. Native callbacks
  // must not wait for the destroying thread.
  ~iokit_hid_device_events_monitor();

  // A snapshot of the current mode. Use the connection carried by an event
  // to interpret input. If its dispatcher stops, the monitor attempts to release
  // a seized device. Automatic close attempts stop after three failures.
  [[nodiscard]] bool seized() const noexcept;

  [[nodiscard]] bool dispatcher_thread() const;

private:
  iokit_hid_device_events_monitor(std::unique_ptr<delivery> delivery,
                                  std::unique_ptr<run_loop_state> run_loop_state) noexcept;
};
} // namespace pqrs::osx

#include <pqrs/osx/iokit_hid_device_events_monitor/impl/iokit_hid_device_events_monitor.hpp>
