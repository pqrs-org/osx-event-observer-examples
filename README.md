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

- macOS 13.0 or later

---

## Building example apps

### Requirements

- CMake (`brew install cmake`)

### Steps

1.  Find your codesign identity if you have one.<br />
    (Skip this step if you don't have your codesign identity.)

    ```shell
    security find-identity -p codesigning -v | grep 'Developer ID Application'
    ```

    The result is as follows.

    ```text
    1) 8D660191481C98F5C56630847A6C39D95C166F22 "Developer ID Application: Fumihiko Takayama (G43BCU2T37)"
    ```

    Your codesign identity is `8D660191481C98F5C56630847A6C39D95C166F22` in the above case.

2.  Set environment variable to use your codesign identity.<br />
    (Skip this step if you don't have your codesign identity.)

    ```shell
    export PQRS_ORG_CODE_SIGN_IDENTITY=8D660191481C98F5C56630847A6C39D95C166F22
    ```

3.  Build `dist/osx-event-observer-examples.dmg` by the following command on terminal.

    ```shell
    make dist
    ```

### Refreshing vendored dependencies

The examples build using the files checked into `vendor/vendor/`.
To regenerate them, install Node.js 22.18 or newer and Git, then run these commands from the repository root.

```shell
git submodule update --init vendor/vendor-package-manager
make vendor
```

The submodule pins vendor-package-manager and its catalog.
The project selects packages in `vendor/pqrs-vendor-lock.json`.

To update vendor-package-manager to the latest commit on its upstream default branch and regenerate the vendored files, run:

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
