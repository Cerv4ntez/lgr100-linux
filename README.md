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
- `packaging/lgr100-tools`: desktop tools from `tools/` and
  `gnome-extension/`: `lgr100-tune` and `lgr100-pattern` (alignment
  tuning), `lgr100-play` (3D video) and the GNOME Shell extension.
- `docs/firmware.md`: how the headset's firmware works (display
  watchdog, sleep, commands) and notes for patching it.
- `tools/`: development helpers.
  - `monado-direct.sh`, `monado-restart.sh`: run a Monado dev build in
    direct mode, hand the display over from the keepalive.
  - `safe-keepalive-upgrade.py`: upgrade the packages while a lease is
    held without crashing GNOME Shell (keeps a copy of the lease fd until
    the compositor has revoked the lease; run as root).
  - `lgr100-cmd`: send one firmware command (e.g. `"Get Swversion"`,
    `"R1 Shutdown"`) with Monado stopped, and show the firmware's log.
  - `dfu-extract.py`: unpack the headset's firmware file (see
    `docs/firmware.md`).
  - `hmdwatch.py`: passive logger for the headset's firmware debug
    messages.
  - `lgr100-tune`, `lgr100-pattern.c`: alignment tuning, see below.
  - `xr_array_test.c`, `xr_gl_test.c`: minimal OpenXR tests (Vulkan,
    OpenGL) drawing test patterns per eye through one 2-layer swapchain or
    two 1-layer ones; `xr-test-sequence.sh` runs them one after the other.

## Install

    cd packaging/openhmd-lgr100 && makepkg -si
    cd ../monado-lgr100 && makepkg -si
    cd ../lgr100-nondesktop && makepkg -si
    cd ../lgr100-tools && makepkg -si
    systemctl --user daemon-reload
    systemctl --user enable --now lgr100-keepalive.service monado.socket

Then edit `/etc/lgr100/lgr100.conf` and `/etc/lgr100/monado.env` for your
machine (GPU PCI path and Vulkan device id, connector name). The shipped
values are for a system where the headset hangs off the iGPU (Radeon 610M)
and apps render on a discrete RX 9070.

## Multi-GPU

The GPU that owns the headset's connector must run Monado's compositor.
Apps can render on another GPU: Monado then allocates swapchain images
with linear tiling, and an app on another GPU renders into local images
that Monado's client library copies across each frame (depth images stay
local). This covers Vulkan and OpenGL apps; the OpenGL path is less tested.

## Smooth frame rate

Monado's compositor must not wait behind other work on its GPU, or it
misses frames and the picture stutters. Two settings take care of this:

- **Realtime priority.** The monado-lgr100 package gives
  `/usr/bin/monado-service` the `CAP_SYS_NICE` capability on every install
  and upgrade. Monado then gets a realtime-priority GPU queue and realtime
  threads; its log says `QUEUE_GLOBAL_PRIORITY_REALTIME`.
- **Desktop on the other GPU.** If the headset's GPU also renders the
  desktop, have GNOME render on the discrete GPU (the one your monitors use)
  instead. This needs a udev rule with that GPU's PCI address (find it with
  `lspci | grep VGA`; here the RX 9070 is `0000:03:00.0`):

      echo 'SUBSYSTEM=="drm", KERNEL=="card[0-9]*", KERNELS=="0000:03:00.0", TAG+="mutter-device-preferred-primary"' | sudo tee /etc/udev/rules.d/61-mutter-primary-gpu.rules

  Then reboot, or log out and back in. `journalctl -b _COMM=gnome-shell`
  shows `selected primary given udev rule` when it took effect.

With both settings in place, `hello_xr` running on the RX 9070 missed no
frames in 30 s; without them it missed about 12%. The Radeon 610M stays at
its normal clock; it doesn't need to be forced to full speed.

## Alignment tuning

If the two eyes' pictures don't line up (things look doubled, or the eyes
strain), tune them with `lgr100-tune` ("LG 360 VR Alignment" in the app
list, from lgr100-tools) while wearing the headset.

The window (GTK 4 and libadwaita, `python-gobject`) sets each eye's
picture position and tilt, the eye distance, the lens distance and the lens
distortion. "Show in headset" (Space) runs `lgr100-pattern`, which shows
test pictures (alignment grid, depth posts, a ruler in degrees, lens grid,
fusion target) and the setting being changed. With keyboard focus on the
window: Up/Down pick a setting, Left/Right change it (Shift for bigger
steps), 1-5 pick the picture, R resets the setting, Ctrl+Z undoes.

Every change is saved at once to `~/.config/lgr100/tuning.conf` (or the
file named by `LGR100_TUNING_FILE`), one `key = value` per line. Monado
reads it at start and picks up changes within 0.2 s while running, so
apps see them live. Delete the file to go back to the defaults.

## Watching 3D video

[xr-video-player](https://codeberg.org/yoshino/xr-video-player) (AUR:
`xr-video-player-git`) plays side-by-side 3D video on a virtual screen:

    xr-video-player --flat --video movie.mkv

`lgr100-play [--swap] [file]` does the same and asks for the file if none
is given; it is also in the file manager's "Open With" list for videos as
"LG 360 VR Video".

With its window focused: arrow keys seek, Space pauses, W puts the screen
in front of you again, Q/E change its size. Add `--right-left` if the
halves are in the wrong eyes (depth looks inside out). It renders with
OpenGL on the discrete GPU, which works through the cross-GPU path above.

## GNOME Shell extension

lgr100-tools installs a top bar extension: a headset icon, dimmed while
the headset isn't connected (or has no video link) and highlighted while
Monado runs. Its menu shows the state and the running VR apps, and starts
"Play 3D video…" and "Alignment tuning". After installing, log out and
back in, then enable it:

    gnome-extensions enable lgr100@cerv4ntez.github.io

## Known issues

- GNOME Shell (mutter 51) crashes if a lease is revoked after its fd was
  closed. Everything here releases leases in the safe order, but a process
  killed while holding one can still trigger it. monado-lgr100 shuts down
  cleanly on SIGTERM, so `systemctl --user stop monado` is safe; use
  `tools/safe-keepalive-upgrade.py` around upgrades of lgr100-nondesktop.
- After a full power loss of the USB-C port the display link may only come
  back after unplugging and replugging the headset (with the keepalive
  running).
- Logging out stops the video to the headset, and it gives up on the
  display after a few seconds. After logging back in, replug the headset
  (lgr100-keepalive runs again by then).

## Licence

Boost Software License 1.0 (`BSL-1.0`), the same licence as Monado and
OpenHMD; see `LICENSE`. The Monado patches in `packaging/monado-lgr100` are
contributions to Monado under its licence. The wayland-scanner files that
`make` generates from `drm-lease-v1.xml` keep the MIT licence of that
protocol.
