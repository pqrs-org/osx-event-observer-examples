CLANG_FORMAT_FILES = \
        '*.h' \
        '*.hpp' \
        '*.mm' \
        '*.cpp' \
        ':(exclude)vendor/**'

EXAMPLES = \
        cgeventtap-example \
        iokit-hid-report-example \
        iokit-hid-value-example \
        nsapplication-example \
        nsevent-example \
        nsview-example
BUILD_DIR = $(CURDIR)/build_xcode

all:
	@for example in $(EXAMPLES); do \
		$(MAKE) -C "$$example" all || exit $$?; \
	done

clean:
	rm -rf "$(BUILD_DIR)"

dist: all
	rm -rf osx-event-observer-examples
	mkdir -p osx-event-observer-examples
	@for example in $(EXAMPLES); do \
		rsync -aH "$(BUILD_DIR)/Release/$$example.app" osx-event-observer-examples/ || exit $$?; \
	done
	bash ./scripts/codesign.sh osx-event-observer-examples
	hdiutil create -nospotlight osx-event-observer-examples.dmg -srcfolder osx-event-observer-examples -fs 'Journaled HFS+'
	rm -rf osx-event-observer-examples
	mkdir -p dist
	mv osx-event-observer-examples.dmg dist

notarize:
	@result=$$(mktemp); trap 'rm -f "$$result"' EXIT; \
		xcrun notarytool \
			submit dist/osx-event-observer-examples.dmg \
			--keychain-profile "pqrs.org notarization" \
			--wait --output-format json > "$$result" && \
		jq -er 'if .status == "Accepted" then "Notarization \(.id): \(.status)" else error("Notarization \(.id): \(.status)") end' "$$result"
	$(MAKE) staple
	say "notarization completed"

staple:
	xcrun stapler staple dist/osx-event-observer-examples.dmg

check-staple:
	xcrun stapler validate dist/osx-event-observer-examples.dmg

notarized-dmg:
	@test -n "$$(bash ./scripts/get-codesign-identity.sh)" || { echo "Set PQRS_ORG_CODE_SIGN_IDENTITY to a valid Developer ID Application identity." >&2; exit 1; }
	$(MAKE) dist
	$(MAKE) notarize

.PHONY: format
format: clang-format swift-format swiftlint xcode-project-format markdown-format
	clang-format -i -- vendor/pqrs-vendor-lock.json

.PHONY: xcode-project-format
xcode-project-format:
	@for example in $(EXAMPLES); do \
		xcrun xcprojformatter --update "$$example/$$example.xcodeproj" || exit $$?; \
	done

.PHONY: markdown-format
markdown-format:
	git ls-files -z -- '*.md' | xargs -0 prettier --write

clang-format:
	git ls-files -z -- $(CLANG_FORMAT_FILES) | xargs -0 clang-format -i

swift-format:
	git ls-files -z -- '*.swift' | xargs -0 swift-format -i

swiftlint:
	swiftlint
