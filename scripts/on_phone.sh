#!/usr/bin/env bash
# Run one batch of on-device test commands, then always hand the screen back and buzz.
#   scripts/on_phone.sh "<what is being tested>" <command> [args...]
# When it ends (passed, failed, timed out or interrupted), Termux comes back to the front (or HOME
# is pressed when running outside Termux) and the phone buzzes: one long buzz for a pass, three
# short buzzes for a problem. If the command ends with code 75, the owner has taken the phone over
# (another app or a call came to the front): then the screen is left as it is and nothing buzzes.
# Before the batch, scripts/wait_rest.sh must say "at rest", and the phone must be unlocked. During
# the batch, a touch by hand, the pen or a side button stops it at once (code 75).
#   ANDROID_SERIAL     device to use when more than one is attached
#   ON_PHONE_TIMEOUT   seconds before the batch is stopped [300]
#   ON_PHONE_WAIT      minutes to wait for the phone to be at rest [10]
set -uo pipefail

if [ $# -lt 2 ]; then
    sed -n '2,13p' "$0"
    exit 2
fi
label="$1"
shift

vibrate()
{
    adb shell "cmd vibrator_manager synced -f $*" </dev/null >/dev/null 2>&1 || true
}

touched="$(mktemp)"
watchers=()
batch=""

finish()
{
    local code=$?
    trap - EXIT INT TERM HUP
    [ -n "${batch}" ] && kill "${batch}" 2>/dev/null
    [ ${#watchers[@]} -gt 0 ] && kill "${watchers[@]}" 2>/dev/null
    [ -s "${touched}" ] && code=75
    rm -f "${touched}"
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
# Real touches and buttons only: taps made with "adb shell input" don't pass through these devices
watch_hands()
{
    local limit="$1" device
    for device in $(adb shell getevent -lp </dev/null 2>/dev/null | tr -d '\r' |
        awk '/^add device/ { d = $4 } /name:/ { pad = /touchpad/ }
             /ABS_MT_TRACKING_ID|BTN_STYLUS|KEY_POWER|KEY_VOLUME/ && !pad { print d }' | sort -u); do
        (
            event="$(adb shell "timeout ${limit} getevent -c 1 ${device}" </dev/null 2>/dev/null)"
            if [ -n "${event}" ]; then
                echo "${device}" >>"${touched}"
                kill "${batch}" 2>/dev/null
            fi
        ) &
        watchers+=($!)
    done
}

# Nothing has touched the phone yet, so a refusal here leaves the screen alone
refuse()
{
    rm -f "${touched}"
    echo "on_phone: '${label}' not started: $1"
    exit 75
}
rest="$("$(dirname "$0")/wait_rest.sh" "${ON_PHONE_WAIT:-10}" 60)"
[ "${rest}" = "at rest" ] || refuse "the phone is in use"
adb shell dumpsys window </dev/null 2>/dev/null | grep -q 'isKeyguardShowing=false' ||
    refuse "the phone is locked"

trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

[ -n "${TERMUX_VERSION:-}" ] && { termux-wake-lock 2>/dev/null || true; }
timeout -k 10 "${ON_PHONE_TIMEOUT:-300}" "$@" &
batch=$!
watch_hands $((${ON_PHONE_TIMEOUT:-300} + 20))
wait "${batch}"
code=$?
batch=""
exit "${code}"
