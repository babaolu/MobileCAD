#!/usr/bin/env bash
# Run one batch of on-device test commands, then always hand the screen back and buzz.
#   scripts/on_phone.sh "<what is being tested>" <command> [args...]
# When it ends (passed, failed, timed out or interrupted), Termux comes back to the front (or HOME
# is pressed when running outside Termux) and the phone buzzes: one long buzz for a pass, three
# short buzzes for a problem. If the command ends with code 75, the owner has taken the phone over
# (another app or a call came to the front): then the screen is left as it is and nothing buzzes.
#   ANDROID_SERIAL     device to use when more than one is attached
#   ON_PHONE_TIMEOUT   seconds before the batch is stopped [300]
set -uo pipefail

if [ $# -lt 2 ]; then
    sed -n '2,10p' "$0"
    exit 2
fi
label="$1"
shift

vibrate()
{
    adb shell "cmd vibrator_manager synced -f $*" </dev/null >/dev/null 2>&1 || true
}

finish()
{
    local code=$?
    trap - EXIT INT TERM HUP
    if [ "${code}" -eq 75 ]; then
        [ -n "${TERMUX_VERSION:-}" ] && { termux-wake-unlock 2>/dev/null || true; }
        echo "on_phone: '${label}' stopped: the phone is in use"
        exit "${code}"
    fi
    if [ -n "${TERMUX_VERSION:-}" ]; then
        adb shell am start -n com.termux/.app.TermuxActivity </dev/null >/dev/null 2>&1 || true
        termux-wake-unlock 2>/dev/null || true
    else
        adb shell input keyevent 3 </dev/null >/dev/null 2>&1 || true
    fi
    if [ "${code}" -eq 0 ]; then
        vibrate oneshot 600
    else
        vibrate waveform 0 150 150 150 150 150
    fi
    echo "on_phone: '${label}' ended with code ${code}"
    exit "${code}"
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

[ -n "${TERMUX_VERSION:-}" ] && { termux-wake-lock 2>/dev/null || true; }
timeout -k 10 "${ON_PHONE_TIMEOUT:-300}" "$@"
