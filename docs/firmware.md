# LG 360 VR (R100) firmware notes

Notes from reading the headset's firmware (November 2026), kept in case
we ever patch and flash it. Nothing here has been flashed; everything
below comes from static analysis plus a few harmless commands sent to a
running headset.

## The file

- `LGR100AT-00-V10d-310-XX-MAY-02-2016+0.dfu`, inside LG's "360 VR
  Manager" Android app (`com.lge.vrman` 5.0.29, Aug 2016), at
  `assets/` in the APK (an APK is a zip).
- md5 `7edca9d31a8227790169db4c4b653d6a` (matches NURDspace),
  sha256 `ffa4994fad7adb32fd0b4d85744d619fbf8d1b213929ad7e4a52382457cd43db`.
- LG's code, not redistributed here. Unpack it with
  `tools/dfu-extract.py FILE.dfu OUTDIR`.

**Versions.** V10a (Mar 11 2016) was the factory version, V10d (May 2 2016)
the last one LG released. No newer version is known. Our headset runs V10d
(`lgr100-cmd "Get Swversion"` answers
`LGR100AT-00-V10d-310-XX-MAY-02-2016+0`).

## Layout

ST DfuSe container for an STM32F4 (DFU id `0483:df11`), one target, three
elements. The CRC32 in the DFU suffix is the only integrity check: the
image is **neither encrypted nor signed**.

| Address | Size | Part |
|---|---|---|
| `0x08000000` | 3 KB | Bootloader: starts the main program; falls back to download mode if it is missing ("SYSTEM PARTITION IS EMPTY", "Forced Dload mode") |
| `0x08010000` | 21 KB | Download mode ("LGE DownLoad Firmware Update", a USB DFU device; erase/write/verify of flash) |
| `0x08020000` | 131 KB | Main program |

The flash sector layout fits the STM32F4 (four 16 KB sectors, one 64 KB at
`0x08010000`, 128 KB sectors from `0x08020000`).

Main program: built with IAR, SEGGER embOS (the `OS_ERR_*` strings).
Initialised RAM data (the command table, the TC358870 register tables) is
stored compressed (IAR's packed init), so those tables can't be read
straight from the image; decoding them needs an unpacker for that format.
Strings sit next to the code that uses them and are loaded with
PC-relative `adr`/`addw` (not literal pools), so search for those to find
code.

Threads: Power, Factory (host commands), Input (key, earphone jack),
Audio, SensorManager (head tracking), Display.

Chips it drives: BMI160 IMU with Bosch's BSX fusion library, an AKM
compass, PAS230 proximity sensor, MAX98091 audio codec (earphone jack),
NCP6924 PMIC, SM5306 backlight driver, ANX7401/ANX7737, Toshiba TC358870
(HDMI in, two MIPI DSI outputs, one per eye; I2C address `0x1e` in 8-bit
form), two OTM1285A panels.

## How the display is handled

**Watchdog** (Display task, `0x080372b0`). Every 500 ms it reads two
TC358870 registers over I2C (16-bit register addresses, one byte each):

- `0x8520`: HDMI input status. `0xBF` = fully locked.
- `0x0294`: status of **one** DSI output. `0x0F` = that output stopped.

It starts a recovery when the HDMI status drops from `0xBF`, or when
`0x0294` reads `0x0F` for 21 polls in a row (about 10 s). After a
recovery it waits 10 s before watching again.

**Recovery** = `Power_Shutdown(1)` (`0x08034f40`): panels off
(`OTM1285A_Off`), PMIC rails, TC358870 register setup again
(`BSP_TC358870XBG_Init_Reg`), then `BSP_TC358870XBG_Start_Video`
(`0x08035a42`), which polls `0x8520` every 3 ms up to 2001 times (about
6 s) for HDMI lock. Without video in that time it logs "failed ~!! stop to
wait HDMI signal" and the headset goes to sleep (this is why something must
always send video, see lgr100-keepalive).

**Why one eye can stay black.** The watchdog checks only one of the two
DSI outputs. If the other one fails to start after a link drop, nothing
notices: its backlight comes on (an evenly lit black eye) and no recovery
runs. Seen several times with the left eye; replugging is the only fix.
Which DSI output `0x0294` belongs to and the other output's status
register are not verified (the TC358870 register map is needed; the second
output's register is probably at the same offset in the other DSI block).

## Sleep

Power task (`0x0803505c`) waits for events: proximity (bits 0/1),
sleep timer (bit 2), shutdown (bit 3), bit 4 (other power handling).

- Proximity "far" → `Power_SleepMode` (`0x08034ee6`): backlight off and a
  2 s timer (sleep mode 1); when the timer runs out, deeper sleep (mode
  2). "Near" → `Power_ActiveMode` (`0x08034fba`) wakes it again.
- `disable_sleep_mode` blocks all of this. The `Sleep Disable` command
  always sets it (its handler passes a constant 1), and nothing clears it
  until the headset loses power. OpenHMD-LGR100 no longer sends it unless
  `LGR100_SLEEP_DISABLE=1`.

## Commands

Host → headset: output report 3, a length byte, then the ASCII name, on
the interrupt OUT endpoint (`tools/lgr100-cmd`). Answers come back as
report 3 (`03`, status, length, data); the firmware also logs to report
4 (debug text).

Names: `GoToDload`, `CheckSystemMode`, `Get Hwversion`, `Get Swversion`,
`Get SerialNumber`, `Get ModelName`, `Write SerialNumber`, `Get FID`,
`Write FID`, `getDebugInfo`, `getAATResult`, `Accel On/Off/Cal/Selftest/Get
XYZ`, `Gyro …` (same), `Compass On/Off/Get XYZ`, `Proximity
On/Off/Cal/Get Data/Get Crosstalk/Set Regi/Get Regi`, `isDisplayReady`,
`Reboot`, `Set Brightness`, `Set Mode` (display mode 0 Clear / 1 Natural /
2 Warm), `Set Backlight Control`, `Set LCD Pattern Test`, `R1 Shutdown`,
`VR App Start`, `Sleep Disable`, `Read MiniOS Result`, `Write {Motion,
Proximity, Key, Earphone, HDMI, LCD, Reset} Result`.

Tested:

- `Get Swversion`: answered at once, also while the IMU streams (sleep
  mode 1). The old note that the firmware stops reading commands once it
  runs isn't true at least while it sleeps; untested while worn and awake.
- `R1 Shutdown`: switches the headset **off** (USB and video drop, the
  key doesn't wake it; replug to turn it on). Not a recovery.

Not to be sent casually: `GoToDload` (download mode), `Write …`, the
calibration commands (write flash), `Reboot`.

## If we ever patch and flash it

**What a patch would do:** make the watchdog also read the second DSI
output's status and recover when either output stops. The watchdog loop
is small (`0x080372b0`–`0x080373dc`); there are already two I2C reads in
it, so a third read plus an OR of the conditions should fit, or a jump to
a small routine in free flash after the image.

**Prior work:** [LG360VR-macOS](https://github.com/ovi1337/LG360VR-macOS)
patched the HDMI wait in `FUN_08035a42` (= `BSP_TC358870XBG_Start_Video`
above) with 2-4 byte changes and recomputed the CRC; it never flashed them.

**Flashing:**

- Normal path: the `GoToDload` command (or LG's app) switches to download
  mode, a USB DFU device. dfu-util needs the image without the DfuSe
  container: see the [guide by strfry](https://gist.github.com/strfry/d4097ec4167054c86826828a90019dbe)
  (strip the 285-byte header, add a DFU suffix with `dfu-suffix`).
- Rescue path: the STM32's own ROM bootloader (`0483:df11`). NURDspace
  reached it by connecting the `B` and `+5V` test pads on the board (opens
  the headset) and used it to dump all 512 KB of flash and to flash V10d
  with `dfu-util -a 0 -D`. Since the ROM bootloader can't be overwritten,
  a bad flash should stay recoverable this way.

**Before any flash:**

1. Open the headset and confirm the ROM bootloader path works.
2. Dump the full 512 KB flash as a backup (it also holds the sensor
   calibration, which the update file doesn't).
3. Find the second DSI output's status register in the TC358870
   documentation and confirm which output is which eye.
4. Patch, recompute the CRC, check the patch in a disassembler, keep the
   unmodified V10d at hand.

## Sources

- [NURDspace: LG R100 info collection](https://nurdspace.nl/LG_R100_info_collection)
- [strfry: How to update LG 360 VR firmware](https://gist.github.com/strfry/d4097ec4167054c86826828a90019dbe)
- [LG360VR-macOS](https://github.com/ovi1337/LG360VR-macOS)
- [XDA: Update the LG VR360 goggles with any phone](https://xdaforums.com/t/update-the-lg-vr360-goggles-any-phone-googleplay-app.3777892/)
- [XDA: LG 360 VR, OpenHMD journey](https://xdaforums.com/t/lg-360-vr-openhmd-journey-linux-mac-windows-bsd-support-and-steamvr.3810873/)
