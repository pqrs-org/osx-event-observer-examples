[![License](https://img.shields.io/badge/license-Public%20Domain-blue.svg)](https://github.com/pqrs-org/osx-event-observer-examples/blob/main/LICENSE.md)

# osx-event-observer-examples

- cgeventtap-example
  - `CGEventTapCreate`
  - ![cgeventtap-example](docs/images/cgeventtap-example.png)
- iokit-hid-report-example
  - `IOHIDDeviceRegisterInputReportCallback`
  - ![iokit-hid-report-example](docs/images/iokit-hid-report-example.png)
- iokit-hid-value-example
  - `IOHIDQueueRegisterValueAvailableCallback`
  - ![iokit-hid-value-example](docs/images/iokit-hid-value-example.png)
- nsapplication-example
  - `[NSApplication sendEvent]`
  - ![cgeventtap-example](docs/images/nsapplication-example.png)
- nsevent-example
  - `[NSEvent addGlobalMonitorForEvents]`
  - (Equivalent to `CGEventTapCreate` but cannot modify received events)
  - ![nsevent-example](docs/images/nsevent-example.png)
- nsview-example
  - `[NSView keyDown]`
  - ![nsview-example](docs/images/nsview-example.png)

---

## Related documentation

[All about macOS event observation](https://docs.google.com/presentation/d/1nEaiPUduh1vjks0rDVRTcJaEULbSWWh1tVdG2HF_XSU/edit#slide=id.p)

---

## System requirements

### Running the apps

- macOS 13.0 or later

### Building the apps

- macOS 26.6 or later
- Xcode 27.3 or later

---

## Building example apps

Open the `.xcodeproj` in the example directory you want to build or run.

To build all six apps from Terminal without signing them:

```shell
make
```

To build and run one app, for example:

```shell
make -C cgeventtap-example run
```

To package the apps in `dist/osx-event-observer-examples.dmg`:

```shell
make dist
```

To sign the apps and notarize the DMG, set a valid Developer ID Application identity and run:

```shell
export PQRS_ORG_CODE_SIGN_IDENTITY=<identity-hash>
make notarized-dmg
```

### Refreshing vendored dependencies

The examples build using the files checked into `vendor/vendor/`.
Run the following command from the repository root.

```shell
make -C vendor update
```

---

## Note

User approval of Accessibility is required to use cgeventtap-example and nsevent-example.
(User approval of Input Monitoring is also required since macOS 10.15)

![processes](docs/images/accessibility.png)

User approval of Accessibility and Input Monitoring is required
to use `iokit-hid-value-example` since macOS 10.15.

![processes](docs/images/input-monitoring.png)
