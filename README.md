English | [简体中文](README_CN.md)

# AIR X Controller / Xbox 360 / DualShock 4 Compatibility Fix

AirXPadFix is a standalone root daemon for the MANGMI AIR X running Android 14. It fixes the
controller-order problem caused by the firmware's persistent, non-input-producing `Xbox Wireless
Controller`. It can present the awake physical controls as:

- a **virtual DualShock 4** (`ds4` mode) — recognized by the official Sony PS Remote Play app;
- a standard **Xbox 360 controller** (`xbox` mode) — works with Chiaki, PSPlay, and most games;
- the original hardware identity with corrected player order (`classic` mode).

This fork adds the `ds4` mode. It bridges the built-in controls to a real HID-level DualShock 4 using
the kernel UHID interface, so the official PS Remote Play app accepts them without a Bluetooth
pairing step or a modified app. See [Detailed Chinese guide](root-package/README.md) for the full
background, key mapping, and troubleshooting notes.

It is not an Android application or Magisk module. It does not modify the system partition. The
persistent package, configuration, logs, and recovery data live in `Download/AirXPadFix`; only a
temporary executable copy is placed under `/dev` while the daemon is running.

The implementation and identities documented below were verified on an AIR X:

- physical controls: `AIR X Controller`, USB ID `4001:0428`;
- firmware virtual controller: `Xbox Wireless Controller`, USB ID `2020:0112`;
- generated Xbox proxy: `Xbox Wireless Controller`, USB ID `045e:028e` (same display name as the firmware virtual pad; the daemon identifies the firmware node by VID/PID `2020:0112`);
- generated DS4 bridge: `Wireless Controller`, USB ID `054c:09cc` (plus Touchpad and Motion Sensors
  evdev nodes, as a real DS4 would expose);
- the generated controller receives Android `ControllerNumber: 1`, which is the first gamepad/player
  position.

## Operating modes

The mode is selected in `/sdcard/Download/AirXPadFix/AirXPadFix/config.conf` with the `mode` key
(case-insensitive). Three values are supported.

### DualShock 4 bridge mode (`mode=ds4`, default in this fork)

```ini
mode=ds4
```

When the hardware controls are awake, the daemon:

1. opens and exclusively grabs the physical AIR X event stream;
2. saves recovery metadata and removes the original AIR X and firmware virtual nodes from Android;
3. creates a UHID device with the DualShock 4 USB identity `054c:09cc`; the kernel's `hid-sony`
   driver binds to it and produces genuine `evdev` + `hidraw` nodes named `Wireless Controller`;
4. translates the face buttons, shoulders, analog triggers, D-pad, sticks, Start/Select, and the Mode
   key (mapped to PS) into DS4 USB input reports (report id `0x01`) and submits them via `UHID_INPUT2`;
5. creates a small non-gamepad device named `AIR X Extra Keys` to preserve the AIR X Back key.

Because this is a real HID device at the kernel level rather than a synthetic evdev node, the
official Sony PS Remote Play app (verified on v9.5.0) recognizes it as a supported controller with no
Bluetooth pairing and no app modification.

Key mapping notes:

| AIR X hardware | DS4 result | Notes |
| --- | --- | --- |
| A / B (BTN_SOUTH / BTN_EAST) | Cross / Circle | unchanged |
| Top button (BTN_WEST) | Triangle | swapped for this unit's Xbox-style keycaps; see Chinese guide |
| Left button (BTN_NORTH) | Square | swapped for the same reason |
| L1 / R1 | L1 / R1 | shoulders |
| ABS_BRAKE / ABS_GAS | L2 / R2 | normalized to 0–255 |
| SELECT / START | Share / Options | |
| MODE | PS | |
| Left/right sticks, D-pad | unchanged | |

`ds4` mode requires a kernel built with `CONFIG_UHID=y`, `CONFIG_HID_SONY=y`, and access to
`/dev/uhid`. If UHID device creation fails, the daemon restores the stock input nodes and enters
`stopped` instead of leaving the controller unusable.

### Xbox 360 proxy mode (`mode=xbox`)

```ini
mode=xbox
```

The daemon creates a `uinput` controller named `Xbox Wireless Controller` with
USB ID `045e:028e` and forwards inputs using the Linux Xbox 360 axis layout:

| AIR X hardware | Xbox proxy | Android result |
| --- | --- | --- |
| `ABS_X`, `ABS_Y` | `ABS_X`, `ABS_Y` | Left stick X/Y |
| `ABS_Z`, `ABS_RZ` | `ABS_RX`, `ABS_RY` | Right stick X/Y |
| `ABS_BRAKE` | `ABS_Z` | Left trigger |
| `ABS_GAS` | `ABS_RZ` | Right trigger |
| `ABS_HAT0X`, `ABS_HAT0Y` | unchanged | D-pad |

The official PS Remote Play app does **not** accept this identity; use `ds4` for that app.

### Controller-priority mode (`mode=classic`)

```ini
mode=classic
```

This retains the original fix without changing the hardware identity. While the controls are awake,
the daemon hides the firmware virtual controller and cycles the unmodified `AIR X Controller` node so
Android assigns it the first gamepad position. When the controls sleep, it restores the firmware
virtual controller.

When the physical controls sleep, all three modes destroy their generated devices and restore the
firmware `Xbox Wireless Controller` as the first gamepad. When the controls wake again, the active
mode is recreated.

## Configuration

Edit this file using an Android text editor or by copying it over ADB:

```text
/sdcard/Download/AirXPadFix/AirXPadFix/config.conf
```

The packaged configuration is:

```ini
# Case-insensitive substrings used to find the two firmware devices.
real_name=AIR X Controller
virtual_name=Xbox Wireless Controller
virtual_vendor=2020
virtual_product=0112

# Bridge mode (case-insensitive): xbox | ds4 | classic
#   xbox    - Xbox 360 uinput proxy; works with Chiaki / PSPlay and most games.
#   ds4     - Virtual DualShock 4 via UHID; recognized by official PS Remote Play.
#   classic - Original node cycling only, no synthetic controller.
mode=ds4

# Legacy switch, used only when "mode" is absent. Keep true for backward compatibility.
xbox_proxy=true
proxy_name=Xbox Wireless Controller
preserve_back_key=true

# Used in classic mode and during node hide/restore.
cycle_real=true

settle_ms=250
poll_ms=500

# Runtime hotkey switching; hold threshold in milliseconds (500-5000, 500 = lowest
# usable value). classic has no hotkey.
hotkey_enabled=true
hotkey_hold_ms=500

# Show a persistent shade notification + a genuine on-screen toast (~3.5 s) on
# each hotkey switch. false disables both.
notify_on_switch=true

# Ignore physical-input loss for this long right after a bridge is created;
# hides and hid-sony binding cause a transient POLLHUP. 0 disables the grace.
bridge_grace_ms=1500

state_dir=state
```

If the `mode` key is absent, the daemon falls back to the legacy behavior: `xbox_proxy=true` selects
`xbox`, otherwise `classic`. An unrecognized `mode` value logs a warning and falls back to `xbox`.

### Runtime hotkey switching

Hold **SELECT (Share) + a key for 0.5 s** (the packaged `hotkey_hold_ms=500`, the lowest usable
value; range 500–5000) to swap without a restart: `SELECT+A → xbox`, `SELECT+B → ds4`. These are the
only two hotkeys; `classic` still requires a config change and restart. Detection reads the physical
event stream already held by the daemon, so it works even while the original nodes are grabbed and
hidden. The daemon releases chord keys, destroys the old virtual device, restores the stock nodes,
creates the new device, and persists `mode=` back to `config.conf`. `status.sh` reports
`selected mode:`. Set `hotkey_enabled=false` to disable or `hotkey_hold_ms` to tune the hold time.

Each switch posts **two** notices when `notify_on_switch=true` (the default): a persistent status-bar
notification via `cmd notification post` (fixed tag, so entries replace rather than stack), and a
genuine on-screen toast for about 3.5 s. The toast runs a small dex (`ToastShow`, shipped as
`bin/toast.dex` and staged to `/data/local/tmp/toast.dex` by `start.sh`) under `app_process` as the
shell uid — `cmd notification post ... toast` is only a normal notification on stock Android 14,
not a floating toast. If a bridge cannot be activated, the daemon falls back to the *other* bridged
mode (ds4 ↔ xbox), never to classic, so the hotkey always stays available to recover. Set
`notify_on_switch=false` to disable both notices.

After changing any setting manually, run the top-level `AirXPadFix-restart.sh` through the AIR X
root-script facility. Running `AirXPadFix-start.sh` is not enough when the daemon is already active
because start is intentionally idempotent and will leave the existing process running.

Do not change `state_dir` while the daemon is active. Stop it first so pending recovery metadata stays
at the known location.

## Build

Windows:

- Install Android SDK Platform Tools (for `adb`) and a side-by-side Android NDK from Android Studio's
  SDK Manager.
- The PowerShell build script selects the newest installed NDK and invokes its ARM64 Clang compiler
  directly. Gradle, an Android SDK platform, CMake, and Ninja are not required.

```powershell
.\build-root-package.ps1
```

macOS / Linux:

- Install Android SDK Platform Tools and an Android NDK, then set `ANDROID_NDK_HOME` or pass the NDK
  path as the first argument.

```sh
./build-root-package-mac.sh [NDK_ROOT]
```

Both produce:

```text
build/AirXPadFix-root-arm64-v8a.zip
```

## Install in Downloads

Extract the ZIP directly into the device's standard Download folder. The final layout is:

```text
/sdcard/Download/AirXPadFix/              <- outer: entry scripts + README
  start.sh / stop.sh / restart.sh         # canonical names the launcher executes
  status.sh / uninstall.sh
  AirXPadFix-start.sh / -stop.sh / -restart.sh   # human-facing aliases
  AirXPadFix-status.sh / -uninstall.sh
  README.md
  AirXPadFix/                             <- inner: the real content
    config.conf                           # configuration (edit mode here)
    bin/airxpadfixd                       # daemon binary
    bin/toast.dex                         # on-screen toast helper (staged to /data/local/tmp)
    start.sh / stop.sh / status.sh        # internal scripts (English names)
    recover.sh / install.sh / uninstall.sh / probe.sh
    state/                                # runtime: pid, mode, node snapshots, log
```

The AIR X root-script launcher copies the **single selected script file** to the root of
`/data/cache/` and runs it there (e.g. selecting `AirXPadFix-start.sh` runs
`sh /data/cache/AirXPadFix-start.sh`). The file is detached from the directory tree, so `dirname "$0"`
becomes `/data/cache` and a purely relative path cannot find the inner folder. Every outer entry
script therefore resolves its own directory first and, if the inner folder is not next to it, falls
back to the real install path `/sdcard/Download/AirXPadFix/AirXPadFix/<script>.sh`. Two equivalent
entry sets are provided — canonical names (`start.sh`/`stop.sh`/`status.sh`/`restart.sh`/
`uninstall.sh`) and `AirXPadFix-`-prefixed aliases — both forwarding to the inner scripts. The inner
scripts themselves stay fully relative (`INSTALL_DIR=$(dirname "$0")`), so config/state/bin are all
resolved relative to the tree and it can be moved freely; the absolute path appears only in the
entry scripts' last-resort fallback for the launcher scenario. Shared storage is mounted `noexec`, so
scripts must be run through the root-script facility or passed explicitly to `sh`.

Run `start.sh` (or the `AirXPadFix-start.sh` alias) using the AIR X root-script facility. Internally, it:

- restores any node left hidden by an earlier crash;
- copies `airxpadfixd` to the executable temporary directory `/dev/airxpadfix`;
- stages `bin/toast.dex` to the world-readable `/data/local/tmp/toast.dex` (needed for the toast);
- starts the copied daemon as root;
- records its PID, appends output to the persistent log, then prints the full log to the screen.

If using an already-rooted interactive shell instead of the AIR X picker, the equivalent command is:

```sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/start.sh
```

The included `install.sh` (inside the inner folder) validates the package and creates the `state/`
directory. All scripts locate themselves relative to their own path, so the tree can be moved freely.

## Start automatically after reboot

The runtime copy under `/dev` is removed by a reboot, so the daemon must be started again after every
boot. Configure the AIR X root-script/startup facility to run the top-level `AirXPadFix-start.sh` at
boot. It is safe to invoke more than once: if the daemon is already active, it reports the existing PID
and does not start a second process.

## Upgrade or apply configuration changes

Replace the files in Downloads with the new package, then run `AirXPadFix-restart.sh` as root. Restart
performs a graceful stop, restores the stock nodes, copies the new binary into `/dev`, and starts it
with the current `config.conf`.

If replacing the entire `AirXPadFix` directory, preserve a customized `config.conf` or reapply its
settings before restarting.

## Check status and logs

Run `AirXPadFix-status.sh` through the root-script facility. It reports the PID, current mode, hidden
nodes, and recent log entries. The persistent files are:

```text
/sdcard/Download/AirXPadFix/AirXPadFix/state/airxpadfix.pid
/sdcard/Download/AirXPadFix/AirXPadFix/state/mode
/sdcard/Download/AirXPadFix/AirXPadFix/state/airxpadfix.log
```

Expected modes are:

- `ds4`: the awake controls are bridged to the virtual DualShock 4;
- `proxy`: the awake controls are being forwarded through the Xbox 360 proxy;
- `real`: controller-priority mode has activated the physical AIR X controller;
- `virtual`: the physical controls are asleep and the firmware virtual controller is active;
- `stopped`: the daemon restored stock behavior and exited.

In `proxy` and `ds4` modes, `real-node.state` and `virtual-node.state` are expected. They contain the
metadata needed to recreate the hidden firmware nodes; their presence is not an error.

## Stop and restore stock behavior

Run `AirXPadFix-stop.sh` through the root-script facility, or from a root shell:

```sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/stop.sh
```

The daemon destroys its generated devices, releases the physical controller, and restores the stock
nodes before exiting. If graceful shutdown exceeds ten seconds, the script force-stops the daemon and
runs `recover.sh` using the metadata written before each node removal.

Stopping is also the immediate rollback if a game behaves badly with any operating mode.

## Clean uninstall

First disable the automatic `AirXPadFix-start.sh` entry in the AIR X startup facility. Then run
`AirXPadFix-uninstall.sh` as root.

The uninstaller:

1. stops the daemon;
2. refuses to continue if the original controller nodes cannot be safely restored;
3. removes `/dev/airxpadfix`;
4. removes the whole `/sdcard/Download/AirXPadFix` tree (entry scripts, README and inner content).

After a successful uninstall, controller handling is back to the stock firmware behavior.

## Probe and troubleshooting

The packaged names are already verified for the tested AIR X firmware. If another firmware revision
uses different names, run `probe.sh` once while the controls are awake and once while they are asleep,
then adjust `real_name` and `virtual_name` to unique, case-insensitive substrings.

From ADB, the read-only probe can normally be captured with:

```sh
adb shell sh /sdcard/Download/AirXPadFix/AirXPadFix/probe.sh > probe-awake.txt
```

Repeat it after the controls sleep and save the output as `probe-asleep.txt`. The AIR X root-script
facility can also run the probe when additional permissions are required; this firmware does not
provide a conventional `su` command to the ADB shell.

Useful checks by mode:

```sh
adb shell getevent -lp
adb shell dumpsys input
```

- In `xbox` mode, the awake state should list `Xbox Wireless Controller` with vendor `045e`, product
  `028e`, the stock `Vendor_045e_Product_028e.kl`, and Android controller number 1.
- In `ds4` mode, it should list `Wireless Controller` with vendor `054c`, product `09cc`, plus the
  Touchpad and Motion Sensors nodes. `getevent -il` should show the hidraw-backed device.
- In both modes, the original `AIR X Controller` and firmware `Xbox Wireless Controller` should not
  be exposed under `/dev/input` at the same time.

If the official PS Remote Play app does not see the controller in `ds4` mode, first confirm the
`Wireless Controller` node exists (`dumpsys input | grep 054c`). If it does, the bridge is working and
the issue is app-side; this was verified on Remote Play v9.5.0.

## Safety and limitations

- All device-node removals are limited to validated `/dev/input/eventN` paths with Linux input major
  number 13.
- Recovery metadata is written before every removal and can be consumed independently by
  `recover.sh` after a crash.
- Closing the daemon automatically destroys its generated `uinput` / UHID devices; stop/recovery then
  restores the original firmware nodes with their device numbers, permissions, ownership, and SELinux
  labels.
- The bridges change software-visible identity and input mapping only. They do not add capabilities
  the hardware path does not provide. In `ds4` mode, game rumble is relayed to the AIR X body
  vibrator (`pwm-vibrator`) via the kernel FF API, bypassing Android's VibratorManager so the DS4
  amplitude levels survive; the device has a single linear motor, so DualSense-style stereo haptics
  are not reproducible. See [rumble analysis and FF-direct design](震动问题根因研判与FF直驱方案.md).
  In `xbox` mode the streaming client drives the Android system vibrator directly, without passing
  through this daemon; that behavior is unchanged.
- Touchpad and motion sensors are not emulated: the AIR X has no such hardware. Basic Remote Play
  operation does not depend on them.
- Games that permanently cache a disconnected controller may need to be restarted after the physical
  controls sleep or wake.
- The solution depends on root access to the physical event node, `/dev/uinput`, and (for `ds4`)
  `/dev/uhid` with a kernel that has `CONFIG_UHID` and `CONFIG_HID_SONY` enabled. Firmware or SELinux
  policy changes may require another probe and adjustment.
