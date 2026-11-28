#!/bin/sh
# SPDX-License-Identifier: BSL-1.0
# Run the OpenXR test apps one after the other, each for a few seconds, with
# a label and a pause before each so the runs can be told apart in the
# headset. Ends with hello_xr (world-locked cubes, depth swapchains).
#
# usage: xr-test-sequence.sh [seconds per run, default 15]
here=$(cd "$(dirname "$0")" && pwd)
t=${1:-15}

run() {
	echo
	echo ">>> $1 (starts in 5 s, runs ${t} s)"
	sleep 5
	shift
	"$@" 2>&1 | grep -E "rendering on|swapchain|frames in|failed|incomplete"
}

run "1/5 Vulkan, one swapchain per eye" "$here/xr_array_test" "$t" single
run "2/5 Vulkan, one 2-layer swapchain" "$here/xr_array_test" "$t" array
run "3/5 OpenGL, one swapchain per eye (+ depth)" "$here/xr_gl_test" "$t" single
run "4/5 OpenGL, one 2-layer swapchain (+ depth)" "$here/xr_gl_test" "$t" array

echo
echo ">>> 5/5 hello_xr, Vulkan (cubes, depth) (starts in 5 s, runs ${t} s)"
sleep 5
# hello_xr quits on a key press on stdin.
(sleep "$t"; echo) | XR_RUNTIME_JSON=${XR_RUNTIME_JSON:-/usr/share/openxr/1/openxr_monado.json} \
	hello_xr -g Vulkan2 2>&1 | grep -iE "error|fail" | head -5
echo
echo "done"
