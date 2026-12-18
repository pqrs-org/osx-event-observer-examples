PROJECT = nsevent-example.xcodeproj
BUILD_DIR = ../build_xcode

all:
	xcodebuild -project $(PROJECT) -scheme nsevent-example -configuration Release -derivedDataPath "$(CURDIR)/$(BUILD_DIR)/DerivedData" CONFIGURATION_BUILD_DIR="$(CURDIR)/$(BUILD_DIR)/Release" CODE_SIGNING_ALLOWED=NO build

clean:
	rm -rf $(BUILD_DIR)/Release/nsevent-example.app

run: all
	bash ../scripts/codesign.sh $(BUILD_DIR)/Release/nsevent-example.app
	open $(BUILD_DIR)/Release/nsevent-example.app

.PHONY: all clean run
