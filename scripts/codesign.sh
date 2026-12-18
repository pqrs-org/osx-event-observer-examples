#!/bin/bash

set -u # forbid undefined variables
set -e # forbid command failure

readonly PATH=/bin:/sbin:/usr/bin:/usr/sbin
export PATH

trap "printf '\033[0m'" EXIT

set_normal_color() {
    printf '\033[32;49m'
}

set_error_color() {
    printf '\033[31;49m'
}

run_with_result_color() {
    local output
    local status

    if output=$("$@" 2>&1); then
        set_normal_color
        if [[ -n $output ]]; then
            printf '%s\n' "$output"
        fi
    else
        status=$?
        set_error_color
        if [[ -n $output ]]; then
            printf '%s\n' "$output" >&2
        fi
        return "$status"
    fi
}

set_normal_color

readonly CODE_SIGN_IDENTITY=$(bash $(dirname $0)/get-codesign-identity.sh)

if [[ -z $CODE_SIGN_IDENTITY ]]; then
    echo "Skip codesign"
    exit 0
fi

#
# Define err()
#

err() {
    set_error_color
    echo "[$(date +'%Y-%m-%dT%H:%M:%S%z')]: $@" >&2
}

#
# Define main()
#

main() {
    if [[ ! -e "$1" ]]; then
        err "Invalid argument: '$1'"
        exit 1
    fi

    #
    # Sign with codesign
    #

    cd "$(dirname "$1")"
    local target="$(basename "$1")"
    find "$target" -name '*.app' -or -path '*/bin/*' | sort -r | while read f; do
        #
        # output message
        #

        echo "code sign $f"

        #
        # codesign
        #

        run_with_result_color codesign \
            --force \
            --deep \
            --options runtime \
            --timestamp \
            --sign "$CODE_SIGN_IDENTITY" \
            "$f"
    done

    #
    # Verify codesign
    #

    find "$target" -name '*.app' -or -path '*/bin/*' | sort -r | while read f; do
        run_with_result_color codesign --verify --deep "$f"
    done
}

#
# Run
#

main "$1"
