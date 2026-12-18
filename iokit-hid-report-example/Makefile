PROJECT = iokit-hid-report-example.xcodeproj
BUILD_DIR = ../build_xcode

all:
	xcodebuild -project $(PROJECT) -scheme iokit-hid-report-example -configuration Release -derivedDataPath "$(CURDIR)/$(BUILD_DIR)/DerivedData" CONFIGURATION_BUILD_DIR="$(CURDIR)/$(BUILD_DIR)/Release" CODE_SIGNING_ALLOWED=NO build

clean:
	rm -rf $(BUILD_DIR)/Release/iokit-hid-report-example.app

run: all
	bash ../scripts/codesign.sh $(BUILD_DIR)/Release/iokit-hid-report-example.app
	open $(BUILD_DIR)/Release/iokit-hid-report-example.app

.PHONY: all clean run
