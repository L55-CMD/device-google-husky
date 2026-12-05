#!/bin/sh
# Start husky GNSS stack: bridge + gpsd (dev/testing launcher)
set -e
pkill -f '/tmp/hgb' 2>/dev/null || true
pkill -f 'tmp/husky-gnss' 2>/dev/null || true
pkill -x gpsd 2>/dev/null || true
sleep 1
BIN="${1:-/tmp/hgb-v12}"
nohup "$BIN" > /tmp/bridge.log 2>&1 &
for i in $(seq 1 20); do
    [ -e /run/husky-gnss-pty ] && [ -e "$(readlink /run/husky-gnss-pty)" ] && break
    sleep 0.5
done
nohup gpsd -N -n /run/husky-gnss-pty > /tmp/gpsd.log 2>&1 &
sleep 1
pgrep -f "$BIN" >/dev/null && echo "bridge: running" || echo "bridge: FAILED"
pgrep -x gpsd >/dev/null && echo "gpsd: running" || echo "gpsd: FAILED"
