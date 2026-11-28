#!/usr/bin/env python3
# SPDX-License-Identifier: BSL-1.0
# Passive LG R100 logger: prints the headset's non-sensor HID reports (firmware
# debug text, proximity, buttons) and DP-4 connector status changes with
# wall-clock timestamps. Read-only: never writes to the headset.
# usage: hmdwatch.py [/dev/hidrawN]   (default: auto-detect 1004:6374)
import os, sys, time, select, glob

def ts():
    return time.strftime('%H:%M:%S') + ('%.3f' % (time.time() % 1))[1:]

def find_hidraw():
    for h in sorted(glob.glob('/sys/class/hidraw/hidraw*')):
        if '00001004:00006374' in open(h + '/device/uevent').read():
            return '/dev/' + os.path.basename(h)
    sys.exit('headset hidraw not found')

dev = sys.argv[1] if len(sys.argv) > 1 else find_hidraw()
status = glob.glob('/sys/class/drm/card*-DP-4/status')[0]
fd = os.open(dev, os.O_RDONLY | os.O_NONBLOCK)
print(ts(), 'watching', dev, status, flush=True)
prev = None
nsens = 0
last_sens = time.time()
while True:
    s = open(status).read().strip()
    if s != prev:
        print(ts(), 'DP-4', s, flush=True)
        prev = s
    r, _, _ = select.select([fd], [], [], 0.05)
    if r:
        try:
            d = os.read(fd, 64)
        except OSError as e:
            print(ts(), 'hid error', e, flush=True)
            break
        if d[0] == 5:
            if nsens == 0:
                print(ts(), 'IMU streaming', flush=True)
            nsens += 1
            last_sens = time.time()
            continue
        # debug text starts right after the report id, NUL-terminated
        txt = d[1:].split(b'\x00')[0].decode('latin1', 'replace').rstrip('\n') if d[0] == 4 else d[:24].hex()
        print(ts(), 'report', d[0], txt, flush=True)
    if nsens and time.time() - last_sens > 1:
        print(ts(), f'IMU stopped after {nsens} samples', flush=True)
        nsens = 0
