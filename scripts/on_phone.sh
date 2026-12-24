#!/usr/bin/env bash
# Run one batch of on-device test commands, then always hand the screen back to Termux.
#   scripts/on_phone.sh "<what is being tested>" <command> [args...]
# While it runs, a notification says so. When it ends (passed, failed, timed out or interrupted) the
# notification gives the result and, when running inside Termux, Termux comes back to the front.
#   ANDROID_SERIAL     device to use when more than one is attached
#   ON_PHONE_TIMEOUT   seconds before the batch is stopped [300]
set -uo pipefail

if [ $# -lt 2 ]; then
    sed -n '2,7p' "$0"
    exit 2
fi
label="$1"
shift

notify()
{
    # adb joins its arguments into one remote command line, so quote them for the remote shell
    local text
    text="$(printf '%s' "$1" | tr -d "'")"
    adb shell "cmd notification post -t 'MobileCAD test' mobilecad_test '${text}'" \
        </dev/null >/dev/null 2>&1 || true
}

finish()
{
    local code=$?
    trap - EXIT INT TERM HUP
    case "${code}" in
    0) notify "Finished: ${label}" ;;
    124 | 137) notify "Timed out: ${label}" ;;
    *) notify "Stopped with an error (${code}): ${label}" ;;
    esac
    if [ -n "${TERMUX_VERSION:-}" ]; then
        adb shell am start -n com.termux/.app.TermuxActivity </dev/null >/dev/null 2>&1 || true
        termux-wake-unlock 2>/dev/null || true
    fi
    echo "on_phone: '${label}' ended with code ${code}"
    exit "${code}"
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

[ -n "${TERMUX_VERSION:-}" ] && { termux-wake-lock 2>/dev/null || true; }
notify "Test running, hands off the phone: ${label}"
timeout -k 10 "${ON_PHONE_TIMEOUT:-300}" "$@"
