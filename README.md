# Clone Hero PS4 • Riffmaster R1

This experimental build adds PlayStation PDP Riffmaster input to [rieuxmin's native PS4 homebrew](https://github.com/rieuxmin/Clone-Hero-PS4). It was cross-compiled and tested with simulated input. Physical PS4 testing is still pending.

## Try it on a PS4

1. Set the guitar's switch beside the charging port to **PS4**, insert its USB receiver and press the PS button. Check that the guitar controls the dashboard.
2. Install `CloneHero-Riffmaster-1.63-R1.pkg` through the homebrew Package Installer. Launch **Clone Hero PS4 - Riffmaster**. Its title ID is `RIFM01630`. If you see a prompt to replace your original game, cancel and check the filename.
3. Press **Options** on the title screen to enter **Input Test**. A DualShock 4 works for this too. Set the controller down after entering the test so its buttons don't confuse the readings.
4. Press each fret on both rows. The corresponding G, R, Y, B and O boxes should light. Hold green and orange together, then strum once down and once up. Both counters should increase by one. Release everything and check that no fret stays lit.
5. Press **Options** to leave the test. Select Quickplay with green, choose a song and verify the same notes in play. The default preset requires strumming. Red goes back in menus. Options pauses during a song.

The two app installs share songs and backgrounds, including `/data/GH/`. They can both change those shared files. R1 keeps its settings and play statistics in `/data/GH/riff_settings.ini` and `/data/GH/riff_stats.ini`. It does not import your old control map or calibration.

## If the guitar stays silent

In Input Test, press D-pad **Left** or **Right** to change the method. Allow a few seconds for each one. The selection lasts until you change it or restart the app. The DualShock remains available in every mode.

| Method | What it tries |
| --- | --- |
| AUTO | Standard and special PS4 ports for signed-in users. Tries the USB receiver if no guitar class is reported and no special-port activity is detected. |
| PAD | Native standard and special ports only. |
| PAD + ID | Opens the special port with the Riffmaster PS4 vendor and product IDs. |
| USB | Closes the special ports and requests direct input from the PS4 receiver. Standard controllers remain enabled. |

If one works, exit the test with Options and play using that method. If all fail, capture the panel in **AUTO**, **PAD + ID** and **USB** while holding a fret. Include your PS4 firmware and whether the DualShock worked. The codes show where detection stopped.

- The port rows show the open result, last read result, device class and raw button bits. Class 1 identifies a guitar. A positive handle alone does not prove a connected device. The guitar count overlaps the port counts.
- **STANDBY** is normal when the native path is working. **NO RECEIVER** means direct USB could not open that ID. A PS4 driver can own the device even when the dashboard works. **CLAIM FAILED** means that the device opened but the HID interface could not be claimed. The app leaves system drivers attached.
- A moving USB report count means the receiver is sending valid packets. If the port readout changes but the lights stay dark, verify the Riffmaster preset in Settings. Note whether only the alternate fret row, whammy or tilt failed.
- All inputs feed one player. The counters include a DualShock's D-pad. Input Test consumes menu commands until you leave it.

## Controls and implementation

| Guitar control | In-game function |
| --- | --- |
| Green, red, yellow, blue, orange | Cross, Circle, Triangle, Square, L1 |
| Strum bar | Up and Down |
| P1 with its default R3 binding, tilt, or DS4 R2 | Star power when charged |
| Whammy | Sustained star power notes when analog data is available |
| Options | Input Test on the main menu, pause in play |

The normal and solo rows feed the same five lanes. Class-specific data supplies extra fret bits, tilt and whammy when the system provides it. A native port with only standard button aliases may provide digital controls alone. The direct USB path reads report 1 on interface 3, endpoint `0x81` for `0e6f:024a` only. It does not reset devices or use headset interfaces. Xbox and PS5-mode receivers are outside this build's target.

The input worker polls independently of the 512-sample audio buffer. Separate USB transfers have bounded timeouts. The existing scoring engine receives the held chord at the strum edge. A lost device releases held buttons, and the port list refreshes every second.

## Build and verify

The upstream 1.63 tag points to a tree whose build version is 1.22. This branch imports the separate [1.63 release source archive](https://github.com/rieuxmin/Clone-Hero-PS4/releases/tag/1.63) before the Riffmaster changes.

- Source archive SHA-256 `dbe165cad12f55816b613c25e73bf42c0052a0b155248c7dcf876189e4840059`
- R1 test PKG SHA-256 `08146e1465581aec780cce688d41f20c8dec5a9add15dba9111966705a387beb` (7,733,248 bytes). Timestamps and fetched dependencies can change future hashes.

Use Linux with [OpenOrbis 0.5.4](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/tag/v0.5.4), Clang and LLD (tested with 19.1.7), a host C++17 compiler, Python 3, curl, tar, sed and Bash. The first build downloads upstream audio, video and TLS dependencies. The bundled PkgTool.Core used for R1 required libssl 1.1 in its local runtime search path.

```bash
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
./tests/run.sh
./build_pkg.sh
"$OO_PS4_TOOLCHAIN/bin/linux/PkgTool.Core" pkg_validate --verbose CloneHero-Riffmaster-1.63-R1.pkg
```

The host tests use real OpenOrbis types and simulated device calls. They exercise all 1,024 two-row fret combinations, invalid reports, both strum directions, tilt hysteresis, nine notes in the scoring engine, multiple users, reconnects, native and USB selection, timeout cleanup and a busy USB interface. The R1 package passed 29 package checks and its executable, modules and game assets were compared against the staging files after extraction. These checks cannot establish boot or hardware compatibility.

### Input references

- [PlasticBand PS4 guitar reports](https://github.com/TheNathannator/PlasticBand/blob/a7b5ca304969717a6486fa21f1a42fb044d1150f/Docs/Instruments/5-Fret%20Guitar/Rock%20Band/PS4.md) and [receiver descriptors](https://github.com/TheNathannator/PlasticBand/blob/a7b5ca304969717a6486fa21f1a42fb044d1150f/Docs/Descriptor%20Dumps/USB/PDP%20Riffmaster%20PS4%20USB%20Descriptors.txt)
- [OpenOrbis Pad interface](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/Pad.h) and [shadPS4 class data layout](https://github.com/shadps4-emu/shadPS4/blob/main/src/core/libraries/pad/pad.h)
- [PDP PlayStation guitar quick start](https://cdn.turtlebeach.com/device/qig/riffmaster/riffmaster_410-1674-v1.pdf)

The upstream game remains under GPLv3. See [LICENSE](LICENSE). This fork changes input, the title-screen panel, settings, packaging and tests. The following installation notes come from the upstream release.

## Installing Songs via FTP

Songs can also be transferred wirelessly over your local home network using the PS4's built-in GoldHEN FTP server:

### 1. Enable FTP on your PS4
1. Turn on your PS4 and ensure GoldHEN is loaded.
2. Go to **Settings > GoldHEN > Server Settings**.
3. Enable **FTP Server** (default port is `2121`).
4. Note your PS4's Local IP address by checking **Settings > Network > View Connection Status** (e.g. `192.168.1.145`).

### 2. Transfer the Songs
From your Linux or WSL2 terminal, run:
```bash
./upload_songs_to_ps4.sh 192.168.1.145 /path/to/my_songs
```
Or use FileZilla / WinSCP (`Host`: PS4 IP, `Port`: `2121`, `Anonymous` login) and drag song folders or `.sng` files into `/data/GH/`.

---

## Real 60 FPS Space & Galaxy Background MP4 Videos

Clone Hero PS4 v1.42 sources **20 real public-domain astronomical videos** from NASA Goddard Space Flight Center (`images-assets.nasa.gov`) and ESA/Hubble (`cdn.esahubble.org`) and encodes them at **1080p 60 FPS** (`fps=60`) so there is zero 30fps-vs-60fps frame judder against the 60 FPS highway.

### 1. Downloading the 20 Real 60 FPS NASA/ESA Space MP4s
Run the included downloader & 60 FPS encoder script:
```bash
chmod +x download_space_backgrounds.sh
./download_space_backgrounds.sh
```
This downloads all 20 real NASA/ESA space videos (`space_01_black_hole_accretion_1080p.mp4` through `space_20_ring_nebula_messier57_1080p.mp4`), encodes them at **1920x1080 @ 60 FPS**, and stages them for `/app0/assets/space_backgrounds/` and `/data/GH/space_backgrounds/`.

### 2. Converting Your Own User MP4 Videos at 60 FPS
Use `convert_video_backgrounds.sh` to encode your own custom videos at 1920x1080 @ 60 FPS:
```bash
./convert_video_backgrounds.sh /path/to/input_videos /path/to/output_videos
```
Upload your custom converted `.mp4` files via FTP to `/data/GH_backgrounds/` on your PS4 (managed directly via Settings -> Background MP4 Selector & Viewer).

---
