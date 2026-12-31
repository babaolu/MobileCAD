#!/usr/bin/env bash
# Waits until nobody is using the phone. Only reads; presses nothing.
#   scripts/wait_rest.sh [minutes to wait at most, 10] [seconds without activity, 60]
# Prints "at rest" and ends with 0 when, for that long, the screen wasn't touched, the same app
# stayed in front and no call was on (phone calls and calls in apps). Otherwise ends with 1. A
# reading that fails counts as in use.
#   ANDROID_SERIAL     device to use when more than one is attached
set -uo pipefail
end=$((SECONDS + ${1:-10} * 60))
need="${2:-60}"
since=${SECONDS}
last=""
while :; do
    state="$(adb shell 'echo calls $(dumpsys telephony.registry | grep -c "mCallState=[12]") $(dumpsys audio | grep -cE "(Requested|Actual) mode = MODE_(IN_|RING|CALL)"); echo active $(dumpsys power | grep -oE "^ *lastUserActivityTime=[0-9]+"); dumpsys window | grep mCurrentFocus' </dev/null 2>/dev/null | tr -d '\r')"
    quiet=yes
    grep -q '^calls 0 0$' <<<"${state}" || quiet=no
    grep -q '^active lastUserActivityTime=' <<<"${state}" || quiet=no
    if [ "${state}" != "${last}" ] || [ "${quiet}" = no ]; then
        last="${state}"
        since=${SECONDS}
    fi
    if [ "${quiet}" = yes ] && [ $((SECONDS - since)) -ge "${need}" ]; then
        echo "at rest"
        exit 0
    fi
    [ "${SECONDS}" -ge "${end}" ] && break
    sleep 5
done
echo "in use"
exit 1
