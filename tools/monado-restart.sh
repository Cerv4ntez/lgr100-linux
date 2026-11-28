#!/bin/sh
# SPDX-License-Identifier: BSL-1.0
# (Re)start Monado on the LG R100 without leaving the headset without video:
# the R100 resets its display when video stops and gives up if none arrives
# within ~2 s of it coming back. lgr100-keepalive holds DP-4 with a black
# picture until the new monado-service is ready to take it over.
#
# usage: monado-restart.sh [monado log file]   (env is passed to monado-direct.sh)
here=$(cd "$(dirname "$0")" && pwd)
MLOG=${1:-$(mktemp -t monado.XXXXXX)}
KLOG=$(mktemp -t lgr100-keepalive.XXXXXX)
say() { echo "monado-restart: $*" >&2; }

ka=$(pgrep -x lgr100-keepaliv | head -n1)
if [ -n "$ka" ]; then
    say "using running lgr100-keepalive (pid $ka)"
    echo "sending black video (already running)" > "$KLOG"
else
    "$here/lgr100-keepalive" DP-4 > "$KLOG" 2>&1 &
    ka=$!
fi

# monado-service ignores SIGTERM; SIGINT is its Ctrl+C path.
if pgrep -x monado-service > /dev/null; then
    say "stopping running monado-service"
    pkill -INT -x monado-service
    i=0; while pgrep -x monado-service > /dev/null && [ $i -lt 30 ]; do sleep 0.1; i=$((i+1)); done
    pkill -KILL -x monado-service 2> /dev/null
    i=0; while pgrep -x monado-service > /dev/null && [ $i -lt 20 ]; do sleep 0.1; i=$((i+1)); done
fi

# The keepalive must be sending video before we go on (max 5 s).
i=0; while ! grep -q 'sending black video' "$KLOG" && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
grep -q 'sending black video' "$KLOG" || say "keepalive did not get DP-4, display probably lost (replug the headset)"

# Start Monado while the keepalive still holds DP-4; its direct mode target
# waits for the connector. Hand over once it has reached that point.
: > "$MLOG"
# monado-service needs a stdin it can poll (a background job gets /dev/null).
sleep infinity | XRT_COMPOSITOR_WAYLAND_CONNECTOR=DP-4 "$here/monado-direct.sh" >> "$MLOG" 2>&1 &
mpid=$!
i=0; while ! grep -q 'Requesting connector' "$MLOG" && kill -0 $mpid 2> /dev/null && [ $i -lt 200 ]; do sleep 0.05; i=$((i+1)); done
if ! kill -0 $mpid 2> /dev/null || ! grep -q 'Requesting connector' "$MLOG"; then
    say "monado-service did not start (see $MLOG), keeping lgr100-keepalive (pid $ka) running"
    exit 1
fi
say "handing DP-4 over to monado-service (pid $mpid)"
kill $ka; while kill -0 $ka 2> /dev/null; do sleep 0.02; done
cat "$KLOG" >&2; rm -f "$KLOG"

# If Monado doesn't get the lease (or dies) the headset needs video again fast.
i=0; while ! grep -q 'Lease granted' "$MLOG" && kill -0 $mpid 2> /dev/null && [ $i -lt 60 ]; do sleep 0.05; i=$((i+1)); done
if ! grep -q 'Lease granted' "$MLOG"; then
    say "monado-service did not get DP-4 (see $MLOG), restarting lgr100-keepalive"
    pkill -KILL -x monado-service 2> /dev/null
    nohup "$here/lgr100-keepalive" DP-4 < /dev/null > /dev/null 2>&1 &
    exit 1
fi
say "monado-service has DP-4"

wait $mpid
