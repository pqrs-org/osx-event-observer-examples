#pragma once

// (C) Copyright Takayama Fumihiko 2018.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include <IOKit/hid/IOHIDQueue.h>
#include <atomic>
#include <mutex>
#include <pqrs/osx/iokit_hid_device.hpp>
#include <pqrs/osx/iokit_hid_device_events_monitor/impl/delivery.hpp>
#include <pqrs/osx/iokit_hid_device_events_monitor/impl/shared_run_loop_thread.hpp>
#include <pqrs/thread_wait.hpp>
#include <utility>

namespace pqrs::osx {
// All IOKit resources and transitions belong to the device run loop. The
// other threads only submit commands, deliver notifications, and acknowledge
// the input delivered by the dispatcher.
class iokit_hid_device_events_monitor::run_loop_state final {
  enum class availability {
    available,
    removed,
  };

public:
  run_loop_state(detail::iokit_hid_device_events_monitor_shared_run_loop_thread::lease run_loop_lease,
                 IOHIDDeviceRef device,
                 const parameters& options,
                 delivery& notifications)
      : run_loop_lease_(std::move(run_loop_lease)),
        device_(device),
        parameters_(options),
        notifications_(notifications) {
    if (!run_loop_lease_) {
      std::abort();
    }
    if (parameters_.observe_input_reports) {
      constexpr size_t minimum_buffer_size = 1024;
      auto size = device_.find_max_input_report_size();
      if (size && *size > static_cast<int64_t>(maximum_pending_input_bytes_)) {
        report_buffer_size_exceeded_ = true;
      } else {
        report_buffer_.resize(size && *size > static_cast<int64_t>(minimum_buffer_size)
                                  ? static_cast<size_t>(*size)
                                  : minimum_buffer_size);
      }
    }
  }

  void register_device() {
    post_native([](run_loop_state& self) {
      if (self.notifications_.active) {
        self.schedule_device();
        self.try_start();
      }
    });
  }

  void dispose() {
    auto thread = run_loop_lease_.thread();
    if (CFRunLoopGetCurrent() == thread->get_run_loop()) {
      std::abort();
    }
    notifications_.active = false;
    auto done = make_thread_wait();
    auto self = this;
    {
      // Every accepted native continuation precedes cleanup. A running callback
      // cannot append more work behind cleanup after this gate has closed.
      std::lock_guard lock(submission_mutex_);
      accepting_work_ = false;
      thread->enqueue(^{
        self->finish_start();
        self->discard_connection(true);
        self->unschedule_device();
        // No access to self after notifying: destruction may finish immediately.
        done->notify();
      });
    }
    done->wait_notice();
  }

private:
  template <typename Function>
  void post_native(Function function) {
    std::lock_guard lock(submission_mutex_);
    if (!accepting_work_) {
      return;
    }
    auto self = this;
    run_loop_lease_.thread()->enqueue(^{ function(*self); });
  }

  void schedule_device();
  void unschedule_device();

  [[nodiscard]] bool can_start() const {
    return notifications_.active && starting_ && availability_ == availability::available;
  }

  void finish_start() {
    cancel_retry();
    starting_ = false;
  }

  void cancel_retry() {
    if (retry_timer_) {
      CFRunLoopTimerInvalidate(*retry_timer_);
      retry_timer_ = nullptr;
    }
  }

  void schedule_retry(std::chrono::milliseconds interval) {
    auto self = this;
    auto fire_at = CFAbsoluteTimeGetCurrent() + std::chrono::duration<double>(interval).count();
    retry_timer_ = cf::adopt_cf_ptr(CFRunLoopTimerCreateWithHandler(
        kCFAllocatorDefault, fire_at, 0, 0, 0, ^(CFRunLoopTimerRef timer) {
          if (self->retry_timer_ && *self->retry_timer_ == timer &&
              self->can_start()) {
            self->cancel_retry();
            self->try_start();
          }
        }));
    if (!retry_timer_) {
      report_failure({error_source::open_retry_timer, kIOReturnNoResources});
      return;
    }
    CFRunLoopAddTimer(run_loop_lease_.thread()->get_run_loop(), *retry_timer_, kCFRunLoopCommonModes);
  }

  [[nodiscard]] bool watch_dispatcher() {
    // Poll while the native device is seized, even before publication.
    // Reuse the timer for bounded close retries after an input overrun.
    auto self = this;
    dispatcher_watch_timer_ = cf::adopt_cf_ptr(CFRunLoopTimerCreateWithHandler(
        kCFAllocatorDefault, CFAbsoluteTimeGetCurrent() + dispatcher_watch_interval_, dispatcher_watch_interval_, 0, 0,
        ^(CFRunLoopTimerRef) {
          if (self->notifications_.active && self->native_open_options()) {
            if (self->automatic_release_) {
              // A release with zero attempts is already queued by the input path.
              if (self->automatic_release_->attempts > 0) {
                self->try_automatic_release();
              }
            } else if (!self->notifications_.can_deliver()) {
              self->automatic_release_ = {stop_reason::requested, 0};
              self->try_automatic_release();
            }
          }
        }));
    if (!dispatcher_watch_timer_) {
      return false;
    }
    CFRunLoopAddTimer(run_loop_lease_.thread()->get_run_loop(), *dispatcher_watch_timer_, kCFRunLoopCommonModes);
    return true;
  }

  void stop_watching_dispatcher() {
    if (dispatcher_watch_timer_) {
      CFRunLoopTimerInvalidate(*dispatcher_watch_timer_);
      dispatcher_watch_timer_ = nullptr;
    }
  }

  void try_start() {
    if (!can_start()) {
      return;
    }

    if (!notifications_.can_deliver()) {
      schedule_release_after_delivery_failure();
      finish_start();
      return;
    }

    const auto& start = parameters_;
    auto device = device_.get_device();
    if (!device) {
      handle_removal(false);
      return;
    }

    if (report_buffer_size_exceeded_) {
      report_failure({error_source::report_size_limit, kIOReturnMessageTooLarge});
      return;
    }

    if (parameters_.can_open) {
      bool allowed;
      try {
        allowed = parameters_.can_open(start.open_options);
      } catch (...) {
        if (can_start()) {
          report_failure({error_source::can_open, kIOReturnError});
        }
        return;
      }
      if (!can_start()) {
        return;
      }
      if (!allowed) {
        if (start.open_retry_interval == std::chrono::milliseconds::zero()) {
          finish_start();
        } else {
          schedule_retry(start.open_retry_interval);
        }
        return;
      }
    }

    if (!can_start()) {
      return;
    }

    // Prepare the queue before opening so it is ready for the first values.
    if (parameters_.observe_input_values && !make_values_queue()) {
      report_failure(make_input_queue_error());
      return;
    }

    if (!notifications_.can_deliver()) {
      pause_values_queue();
      release_values_queue();
      finish_start();
      return;
    }
    if ((start.open_options & kIOHIDOptionsTypeSeizeDevice) && !watch_dispatcher()) {
      pause_values_queue();
      release_values_queue();
      report_failure({error_source::dispatcher_watch_timer, kIOReturnNoResources});
      return;
    }
    if (!can_start()) {
      stop_watching_dispatcher();
      pause_values_queue();
      release_values_queue();
      return;
    }
    iokit_return result = IOHIDDeviceOpen(*device, start.open_options);
    if (!result) {
      pause_values_queue();
      release_values_queue();
      // IOKit can leave its user client open on kIOReturnExclusiveAccess.
      // Keep watching the dispatcher if rollback cannot close it.
      if (result.exclusive_access()) {
        unannounced_open_options_ = start.open_options;
        if (!close_connection(stop_reason::requested)) {
          return;
        }
      } else {
        stop_watching_dispatcher();
      }
      if (is_device_gone(result)) {
        handle_removal(false);
      } else if (start.open_retry_interval == std::chrono::milliseconds::zero() ||
                 is_permanent_open_error(result)) {
        report_failure({error_source::open_device, result});
      } else if (can_start()) {
        if (last_open_error_ != result) {
          last_open_error_ = result;
          publish_error({error_source::open_device, result});
        }
        schedule_retry(start.open_retry_interval);
      }
      return;
    }

    if (!report_buffer_.empty() && parameters_.input_report_filter_started) {
      try {
        parameters_.input_report_filter_started();
      } catch (...) {
        const error_event error{error_source::input_report_filter_started, kIOReturnError};
        publish_error(error);

        // Keep watching the dispatcher until the unpublished native open
        // is closed. It must not deliver input even if rollback fails.
        unannounced_open_options_ = start.open_options;
        pause_values_queue();
        release_values_queue();
        if (close_connection(stop_reason::requested)) {
          finish_start();
        }
        return;
      }
    }
    connection_ = connection{start.open_options};
    notifications_.seized = connection_->seized();
    if (!notifications_.post([event = started_event{*connection_}](delivery& output) {
          output.started(event);
        })) {
      // The dispatcher may have stopped while IOKit was opening the device.
      if (close_connection(stop_reason::requested)) {
        finish_start();
      }
      return;
    }
    finish_start();
  }

  void schedule_release_after_delivery_failure() {
    if (connection_ && connection_->seized()) {
      schedule_automatic_release(stop_reason::requested);
    }
  }

  void schedule_automatic_release(stop_reason reason) {
    if (!connection_ || !notifications_.active || automatic_release_) {
      return;
    }

    automatic_release_ = {reason, 0};
    // Close outside the IOKit input callback. Subsequent attempts use the
    // dispatcher watch timer instead of retrying on every rejected input.
    post_native([](run_loop_state& self) {
      if (self.notifications_.active && self.connection_) {
        self.try_automatic_release();
      }
    });
  }

  void try_automatic_release() {
    const auto reason = automatic_release_->reason;
    ++automatic_release_->attempts;
    if (close_connection(reason)) {
      finish_start();
    } else if (automatic_release_ && automatic_release_->attempts == maximum_automatic_release_attempts_) {
      stop_watching_dispatcher();
    } else if (automatic_release_ && (dispatcher_watch_timer_ || watch_dispatcher())) {
      CFRunLoopTimerSetNextFireDate(*dispatcher_watch_timer_, CFAbsoluteTimeGetCurrent() + dispatcher_watch_interval_);
    }
  }

  [[nodiscard]] std::optional<IOOptionBits> native_open_options() const {
    return connection_ ? std::optional{connection_->open_options} : unannounced_open_options_;
  }

  [[nodiscard]] bool close_connection(stop_reason reason) {
    pause_values_queue();
    iokit_return result = IOHIDDeviceClose(*device_.get_device(), *native_open_options());
    if (is_device_gone(result)) {
      handle_removal(false);
      return false;
    }
    if (!result && result.get() != kIOReturnNotOpen) {
      // The previous connection remains in effect. Resume the same queue
      // so a failed close does not silently disable value observation.
      if (values_queue_) {
        IOHIDQueueStart(*values_queue_);
        drain_values();
      }
      report_failure({error_source::close_device, result});
      return false;
    }

    clear_connection(reason);
    return true;
  }

  void clear_connection(stop_reason reason) {
    stop_watching_dispatcher();
    release_values_queue();
    unannounced_open_options_.reset();
    automatic_release_.reset();
    if (auto closed = std::exchange(connection_, std::nullopt)) {
      notifications_.seized = false;
      notifications_.post([event = stopped_event{*closed, reason}](delivery& output) {
        output.stopped(event);
      });
    }
  }

  void discard_connection(bool attempt_close) {
    if (auto options = native_open_options(); attempt_close && options) {
      pause_values_queue();
      // A destructor cannot report an IOKit close failure. Preserve best-effort
      // close semantics, but always finish unregistering callbacks and queues.
      IOHIDDeviceClose(*device_.get_device(), *options);
    }
    clear_connection(availability_ == availability::removed ? stop_reason::device_removal : stop_reason::requested);
  }

  void handle_removal(bool attempt_close) {
    if (availability_ != availability::available) {
      return;
    }
    availability_ = availability::removed;
    discard_connection(attempt_close);
    unschedule_device();
    notifications_.post([](delivery& output) {
      output.device_removed();
    });
    finish_start();
  }

  static void static_removal_callback(void* context, IOReturn result, void*) {
    if (result == kIOReturnSuccess) {
      static_cast<run_loop_state*>(context)->handle_removal(true);
    }
  }

  static bool is_device_gone(iokit_return result) {
    return result.get() == kIOReturnNoDevice || result.get() == kIOReturnNotAttached;
  }

  static bool is_permanent_open_error(iokit_return result) {
    switch (result.get()) {
      case kIOReturnBadArgument:
      case kIOReturnNotPermitted:
      case kIOReturnNotPrivileged:
      case kIOReturnUnsupported:
      case kIOReturnUnsupportedMode:
        return true;
      default:
        return false;
    }
  }

  [[nodiscard]] static error_event make_input_queue_error() noexcept {
    error_event error{error_source::create_input_queue, kIOReturnError};
    if (__builtin_available(macOS 10.15, *)) {
      // IOHIDQueueCreate can return nullptr for access denial without exposing
      // an IOReturn. Mapping every nullptr to kIOReturnNoResources would make
      // permission failures look like resource exhaustion.
      // Check process-wide access only after failure: some devices work without
      // Input Monitoring access. This query does not request permission or prove
      // the failure's cause; a denied status selects our synthesized
      // kIOReturnNotPermitted code.
      error.input_monitoring_access = IOHIDCheckAccess(kIOHIDRequestTypeListenEvent);
      if (error.input_monitoring_access == kIOHIDAccessTypeDenied) {
        error.code = kIOReturnNotPermitted;
      }
    }
    return error;
  }

  void report_failure(error_event error) {
    publish_error(error);
    finish_start();
  }

  bool publish_error(error_event error) {
    return notifications_.post([error](delivery& output) {
      output.error_occurred(error);
    });
  }

  bool make_values_queue();
  void pause_values_queue();
  void release_values_queue();
  void drain_values();
  template <typename Function>
  void post_input(Function function, size_t input_bytes = 0);
  void note_input_overrun();
  [[nodiscard]] bool can_queue_input(size_t input_bytes = 0);
  void release_pending_input(size_t input_bytes);
  static void static_values_callback(void* context, IOReturn result, void*);
  static void ignore_input_report(void*, IOReturn, void*, IOHIDReportType, uint32_t, uint8_t*, CFIndex);
  static void static_input_report_callback(void* context,
                                           IOReturn result,
                                           void*,
                                           IOHIDReportType type,
                                           uint32_t report_id,
                                           uint8_t* report,
                                           CFIndex length);
  void handle_report(uint32_t id, std::span<const uint8_t> report);
  void post_report_error(error_event error);

  detail::iokit_hid_device_events_monitor_shared_run_loop_thread::lease run_loop_lease_;
  std::mutex submission_mutex_;
  bool accepting_work_{true};
  iokit_hid_device device_;
  parameters parameters_;
  delivery& notifications_;
  std::vector<uint8_t> report_buffer_;
  bool report_buffer_size_exceeded_{false};

  std::atomic<size_t> pending_input_batches_{0};
  std::atomic<size_t> pending_input_bytes_{0};
  bool starting_{true};
  iokit_return last_open_error_{kIOReturnSuccess};

  bool scheduled_{false};
  availability availability_{availability::available};
  cf::cf_ptr<CFRunLoopTimerRef> retry_timer_;
  static constexpr CFTimeInterval dispatcher_watch_interval_ = 0.25;
  static constexpr unsigned int maximum_automatic_release_attempts_ = 3;
  cf::cf_ptr<CFRunLoopTimerRef> dispatcher_watch_timer_;
  struct automatic_release final {
    stop_reason reason;
    unsigned int attempts;
  };
  std::optional<automatic_release> automatic_release_;
  std::optional<connection> connection_;
  // Native open options retained while rolling back an unpublished connection.
  std::optional<IOOptionBits> unannounced_open_options_;
  static constexpr size_t values_queue_capacity_ = 1024;
  static constexpr size_t maximum_pending_input_batches_ = 64;
  static constexpr size_t maximum_pending_input_bytes_ = 8 * 1024 * 1024;
  cf::cf_ptr<IOHIDQueueRef> values_queue_;
  bool drain_scheduled_{false};
};
} // namespace pqrs::osx

#include <pqrs/osx/iokit_hid_device_events_monitor/impl/input.hpp>
