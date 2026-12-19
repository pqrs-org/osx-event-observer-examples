#import <CoreGraphics/CoreGraphics.h>

#import "IOKitHIDReportExample.h"
#include <iomanip>
#include <pqrs/osx/iokit_hid_device_events_monitor.hpp>
#include <pqrs/osx/iokit_hid_manager.hpp>
#include <pqrs/signal_slot/scoped_connection.hpp>

@interface IOKitHIDReportExample ()

@property(weak) IBOutlet NSTextField* text;
@property NSMutableArray<NSString*>* eventStrings;
@property NSUInteger counter;
@property std::shared_ptr<pqrs::osx::iokit_hid_manager> hidManager;
@property std::shared_ptr<std::unordered_map<pqrs::osx::iokit_registry_entry_id::value_t, std::shared_ptr<pqrs::osx::iokit_hid_device_events_monitor>>> monitors;
@property std::shared_ptr<std::unordered_map<pqrs::osx::iokit_registry_entry_id::value_t, pqrs::signal_slot::scoped_connection>> monitorSubscriptions;

@end

@implementation IOKitHIDReportExample

- (void)initializeIOKitHIDReportExample {
  self.eventStrings = [NSMutableArray new];
  self.monitors = std::make_shared<std::unordered_map<pqrs::osx::iokit_registry_entry_id::value_t, std::shared_ptr<pqrs::osx::iokit_hid_device_events_monitor>>>();
  self.monitorSubscriptions = std::make_shared<std::unordered_map<pqrs::osx::iokit_registry_entry_id::value_t, pqrs::signal_slot::scoped_connection>>();

  std::vector<pqrs::cf::cf_ptr<CFDictionaryRef>> matching_dictionaries{
      pqrs::osx::iokit_hid_manager::make_matching_dictionary(
          pqrs::hid::usage_page::generic_desktop,
          pqrs::hid::usage::generic_desktop::keyboard),

      pqrs::osx::iokit_hid_manager::make_matching_dictionary(
          pqrs::hid::usage_page::generic_desktop,
          pqrs::hid::usage::generic_desktop::mouse),

      pqrs::osx::iokit_hid_manager::make_matching_dictionary(
          pqrs::hid::usage_page::generic_desktop,
          pqrs::hid::usage::generic_desktop::pointer),

      pqrs::osx::iokit_hid_manager::make_matching_dictionary(
          pqrs::hid::usage_page::generic_desktop,
          pqrs::hid::usage::generic_desktop::joystick),

      pqrs::osx::iokit_hid_manager::make_matching_dictionary(
          pqrs::hid::usage_page::generic_desktop,
          pqrs::hid::usage::generic_desktop::game_pad),

      // Headset
      pqrs::osx::iokit_hid_manager::make_matching_dictionary(
          pqrs::hid::usage_page::consumer,
          pqrs::hid::usage::consumer::consumer_control),

      // Special devices
      pqrs::osx::iokit_hid_manager::make_matching_dictionary(
          pqrs::hid::usage_page::consumer,
          pqrs::hid::usage::consumer::programmable_buttons),
  };

  auto on_device_matched = [self](auto&& registry_entry_id, auto&& device_ptr) {
    if (device_ptr) {
      std::string device_name;

      {
        auto d = pqrs::osx::iokit_hid_device(*device_ptr);

        [self updateEventStrings:@"device matched"];
        if (auto manufacturer = d.find_string_property(CFSTR(kIOHIDManufacturerKey))) {
          device_name += *manufacturer + " ";
          [self updateEventStrings:[NSString stringWithFormat:@"    manufacturer:%s", manufacturer->c_str()]];
        }
        if (auto product = d.find_string_property(CFSTR(kIOHIDProductKey))) {
          device_name += *product;
          [self updateEventStrings:[NSString stringWithFormat:@"    product:%s", product->c_str()]];
        }
      }

      auto m = std::make_shared<pqrs::osx::iokit_hid_device_events_monitor>(
          pqrs::dispatcher::extra::get_shared_dispatcher(),
          *device_ptr,
          pqrs::osx::iokit_hid_device_events_monitor::parameters{
              .observe_input_values = false,
              .observe_input_reports = true,
          });
      (*self.monitors)[registry_entry_id] = m;

      auto subscription = m->connect({
          .started = [self, registry_entry_id, device_name](const auto& event) {
            [self updateEventStrings:[NSString stringWithFormat:@"started: %llu %s",
                                                                type_safe::get(registry_entry_id),
                                                                device_name.c_str()]];
          },

          .stopped = [self, registry_entry_id, device_name](const auto& event) {
            [self updateEventStrings:[NSString stringWithFormat:@"stopped: %llu %s",
                                                                type_safe::get(registry_entry_id),
                                                                device_name.c_str()]];
          },

          .input_report_arrived = [self, registry_entry_id](const auto& input) {
            std::stringstream hex;
            for (size_t i = 0; i < input.report->size(); ++i) {
              if (i > 0) {
                hex << ":";
              }
              hex << std::hex
                  << std::setfill('0')
                  << std::setw(2)
                  << static_cast<int>((*input.report)[i]);
            }

            [self updateEventStrings:[NSString stringWithFormat:@"eid:%lld t:%llu type:%d report_id:%d report.size():%lu buffer:%s",
                                                                type_safe::get(registry_entry_id),
                                                                type_safe::get(input.time_stamp),
                                                                kIOHIDReportTypeInput,
                                                                input.report_id,
                                                                static_cast<unsigned long>(input.report->size()),
                                                                hex.str().c_str()]];
          },

          .error_occurred = [self, device_name](const auto& error) {
            [self updateEventStrings:[NSString stringWithFormat:@"error_occurred: %s %s %s",
                                                                std::string(error.message()).c_str(),
                                                                error.code.to_string().c_str(),
                                                                device_name.c_str()]];
          },
      });
      self.monitorSubscriptions->insert_or_assign(registry_entry_id, std::move(subscription));

      if (m->async_start(kIOHIDOptionsTypeNone,
                         std::chrono::milliseconds(3000)) != pqrs::osx::iokit_hid_device_events_monitor::submission_status::accepted) {
        [self updateEventStrings:@"Failed to start HID input monitor"];
      }
    }
  };

  auto on_device_terminated = [self](auto&& registry_entry_id) {
    [self updateEventStrings:[NSString stringWithFormat:@"device terminated: %llu", type_safe::get(registry_entry_id)]];
    self.monitorSubscriptions->erase(registry_entry_id);
    self.monitors->erase(registry_entry_id);
  };

  auto on_error_occurred = [self](auto&& message, auto&& kern_return) {
    [self updateEventStrings:[NSString stringWithFormat:@"error_occurred: %s", message.c_str()]];
  };

  self.hidManager = std::shared_ptr<pqrs::osx::iokit_hid_manager>(
      pqrs::osx::iokit_hid_manager::make(pqrs::dispatcher::extra::get_shared_dispatcher(), matching_dictionaries, {
                                                                                                                      .device_matched = std::move(on_device_matched),
                                                                                                                      .device_terminated = std::move(on_device_terminated),
                                                                                                                      .error_occurred = std::move(on_error_occurred),
                                                                                                                  }));
  if (!self.hidManager || !self.hidManager->async_start()) {
    [self updateEventStrings:@"Failed to start HID manager"];
  }
}

- (void)terminateIOKitHIDReportExample {
  // Stop manager callbacks before releasing monitors and their subscriptions.
  self.hidManager = nullptr;
  self.monitorSubscriptions->clear();
  self.monitors->clear();
}

- (void)updateEventStrings:(NSString*)string {
  __weak IOKitHIDReportExample* weakSelf = self;
  dispatch_async(
      dispatch_get_main_queue(),
      ^{
        IOKitHIDReportExample* strongSelf = weakSelf;
        if (!strongSelf) {
          return;
        }

        strongSelf.counter += 1;

        [strongSelf.eventStrings addObject:[NSString stringWithFormat:@"%06ld    %@", strongSelf.counter, string]];

        while (strongSelf.eventStrings.count > 16) {
          [strongSelf.eventStrings removeObjectAtIndex:0];
        }

        strongSelf.text.stringValue = [strongSelf.eventStrings componentsJoinedByString:@"\n"];
      });
}

@end
