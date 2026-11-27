# LG 360 VR (R100) on Linux

Arch Linux packages and tools to run the LG 360 VR (R100, USB `1004:6374`)
as an OpenXR headset with [Monado](https://monado.dev/), in direct mode
under GNOME/Wayland.

Related repositories:

- [OpenHMD-LGR100](https://github.com/Cerv4ntez/OpenHMD-LGR100): OpenHMD
  with the `lgr100` driver (IMU tracking, rotated-panel projection, LG's
  lens data).
- [monado-lgr100](https://github.com/Cerv4ntez/monado-lgr100) (branch
  `lgr100`, on top of v25.1.0): Cardboard lens model for the R100, recovery
  of a lost Wayland direct-mode display, cross-GPU swapchains.

## Hardware notes

- Video goes in over USB-C DisplayPort alt mode: Analogix ANX7737 ->
  Toshiba TC358870 (HDMI to MIPI, EDID name `Toshiba-UH2D`) -> two
  OTM1285A panels. The headset must be on a USB-C port with DP alt mode
  (a hub carries no video). It shows up as 1440x960, each eye gets a
  720x960 half rotated by 90 degrees.
- The panels stay dark until the host sends `VR App Start` over HID.
- The headset has one key. With monado-lgr100 it recenters the view: the
  direction you face becomes forward (heading only, the horizon stays level).
- The headset's controller resets its display path every so often while
  running, and gives up for good if no video arrives within ~2-4 s after
  that. Something must therefore always send video: `lgr100-keepalive`
  when Monado isn't running, and Monado re-leases the display after such a
  reset by itself.

## Contents

- `packaging/openhmd-lgr100`: OpenHMD from OpenHMD-LGR100 (hidraw).
- `packaging/monado-lgr100`: Monado v25.1.0 with the `lgr100` branch as
  patches (`git format-patch v25.1.0..lgr100`).
- `packaging/lgr100-nondesktop`: marks the headset non-desktop (EDID
  override, so GNOME offers it for leasing instead of extending the
  desktop onto it), `lgr100-keepalive` and the systemd/udev integration.
  See its `README`.
- `tools/`: development helpers.
  - `monado-direct.sh`, `monado-restart.sh`: run a Monado dev build in
    direct mode, hand the display over from the keepalive.
  - `safe-keepalive-upgrade.py`: upgrade the packages while a lease is
    held without crashing GNOME Shell (keeps a copy of the lease fd until
    the compositor has revoked the lease; run as root).
  - `hmdwatch.py`: passive logger for the headset's firmware debug
    messages.
  - `xr_array_test.c`: minimal OpenXR test drawing a grid per eye through
    one 2-layer swapchain (or two 1-layer ones with `single`).

## Install

    cd packaging/openhmd-lgr100 && makepkg -si
    cd ../monado-lgr100 && makepkg -si
    cd ../lgr100-nondesktop && makepkg -si
    systemctl --user daemon-reload
    systemctl --user enable --now lgr100-keepalive.service monado.socket

Then edit `/etc/lgr100/lgr100.conf` and `/etc/lgr100/monado.env` for your
machine (GPU PCI path and Vulkan device id, connector name). The shipped
values are for a system where the headset hangs off the iGPU (Radeon 610M)
and apps render on a discrete RX 9070.

## Multi-GPU

The GPU that owns the headset's connector must run Monado's compositor.
Apps can render on another GPU: Monado then allocates swapchain images
with linear tiling (single-layer images are imported directly; for array
images the app renders locally and Monado's client library copies each
layer across). Vulkan apps are covered; OpenGL apps with array swapchains
and depth swapchains are not yet.

## Known issues

- GNOME Shell (mutter 51) crashes if a lease is revoked after its fd was
  closed. Everything here releases leases in the safe order, but a process
  killed while holding one can still trigger it. `monado-service` doesn't
  handle SIGTERM, so `systemctl --user stop monado` kills it; use
  `tools/safe-keepalive-upgrade.py` around upgrades.
- After a full power loss of the USB-C port the display link may only come
  back after unplugging and replugging the headset (with the keepalive
  running).
