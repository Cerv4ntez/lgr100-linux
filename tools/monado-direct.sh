#!/bin/sh
# SPDX-License-Identifier: BSL-1.0
# Start Monado in direct mode on the LG R100 (DP-4 on the iGPU).
#
# The Vulkan device order changes between boots, and Monado can only pick
# GPUs by index. MESA_VK_DEVICE_SELECT puts the Radeon 610M iGPU
# (1002:164e, owns DP-4) first, so the order is always:
#   0 = iGPU (compositor, must drive DP-4)   1 = RX 9070 (apps render here)
# DESIRED_MODE=0 picks the headset's preferred 1440x960@57.43 mode.
# KEEP_RUNNING keeps sending (black) video while no app runs: the R100 resets
# its display path when it gets no video and needs video again within ~6 s.
#
# MONADO_BIN overrides the service binary (default: our dev build).
# Extra arguments are passed to monado-service.
export MESA_VK_DEVICE_SELECT=1002:164e
export XRT_COMPOSITOR_FORCE_GPU_INDEX=0
export XRT_COMPOSITOR_FORCE_CLIENT_GPU_INDEX=${XRT_COMPOSITOR_FORCE_CLIENT_GPU_INDEX:-1}
export XRT_COMPOSITOR_DESIRED_MODE=0
export XRT_COMPOSITOR_KEEP_RUNNING=1
# GNOME offers DP-4 through both GPUs lease devices, only the iGPU one works.
export XRT_COMPOSITOR_WAYLAND_DRM_DEVICE=/dev/dri/by-path/pci-0000:08:00.0-card
# Fail instead of silently falling back to a desktop window.
export XRT_COMPOSITOR_FORCE_WAYLAND_DIRECT=1
# Default: a Monado dev build in ../monado (next to this repo's tools/).
here=$(cd "$(dirname "$0")" && pwd)
MONADO_BIN=${MONADO_BIN:-$here/../monado/build/src/xrt/targets/service/monado-service}
exec "$MONADO_BIN" "$@"
