# Clone Hero PS4 • Riffmaster R5

R5 supports six recorded stereo guitar sounds for misses and overstrums. It keeps the shuffle, cooldown, adaptive volume, timing and highway motion from [R4](https://github.com/Sutoking/Clone-Hero-PS4/tree/4a95114e1eef20c77fac5f13acee56b730f15d7f). This fork of [rieuxmin's PS4 homebrew](https://github.com/rieuxmin/Clone-Hero-PS4) supports the PlayStation PDP Riffmaster. R5 was cross-compiled and tested on a development host. Console audio levels, frame pacing and latency still need a hardware playthrough.

## Try it on a PS4

1. Set the guitar's switch beside the charging port to **PS4**, insert its USB receiver and press the PS button. Check that the guitar controls the dashboard.
2. Install `CloneHero-Riffmaster-1.63-R5.pkg` through the homebrew Package Installer. Launch **Clone Hero PS4 - Riffmaster R5**. Its title ID is `RIFM01634`. If you see a prompt to replace your original game, cancel and check the filename.
3. Press **Options** on the title screen to enter **Input Test**. A DualShock 4 works for this too. Set the controller down after entering the test so its buttons don't confuse the readings.
4. Press each fret on both rows. The corresponding G, R, Y, B and O boxes should light. Hold green and orange together, then strum once down and once up. Both counters should increase by one. Release everything and check that no fret stays lit.
5. Press **Options** to leave the test. Select Quickplay with green, choose a song and verify the same notes in play. The default preset requires strumming. Red goes back in menus. Options pauses during a song.

R5 installs alongside R4 (`RIFM01633`), R3 (`RIFM01632`), R2 (`RIFM01631`) and R1 (`RIFM01630`). They share songs and backgrounds. R5 writes its own settings to `/data/GH/riff5_settings.ini` and scores to `/data/GH/riff5_stats.ini`. On first launch it looks for settings from R4, then R3, R2 and R1. It preserves calibration, control bindings, highway speed, feedback mode, volume and cooldown. R3's 25% pick level becomes 65% for the new guitar. Other R3 volume values carry over, including zero.

## Miss feedback in R5

Try **Settings → Audio / Timing**. Start with **Auto**, **65%** and **500 ms**. If a long run of misses gets distracting, increase the cooldown to 750 ms. If a single miss gets buried, raise the volume.

- **Miss Guitar Volume** shows **(WAV)** for recordings or **(Synth)** for the built-in sounds. It changes in 5% steps. Press **Cross** to preview one sound at the current volume. This works in any mode.
- **Miss Sound Cooldown** ranges from 300 to 1,000 ms in 50 ms steps. Press **Cross** to reset it to 500 ms. A miss or overstrum during the cooldown still counts for scoring. It neither resets the timer nor queues a sound. Once the timer expires, the next error can play a sound even during a long run of misses.
- **Miss Feedback** controls which parts of the mix change. Use left and right to select a mode.

| Mode | Separate guitar and backing tracks | Single mix or no separate guitar |
| --- | --- | --- |
| Auto (default) | Guitar sound and brief guitar fade | Guitar sound |
| Guitar FX Only | Guitar sound | Guitar sound |
| Stem Fade Only | Brief guitar fade | No audio change |
| Off | No audio change | No audio change |

The game loads the six sounds once at startup and plays each once per shuffle. It avoids an immediate repeat when it reshuffles. Each play varies pitch and strength slightly. The mixer uses the recent music level to set the volume at the start of each sound. Both channels share the same tuning, playback position and volume so the recording keeps its stereo image.

On songs with a dedicated guitar track, Auto and Stem Fade Only lower just that track by up to 6 dB. It starts recovering after 150 ms or when you land the next hit, whichever comes first.

## Highway and timing

**Highway motion.** R2's projection accelerated the notes as they approached the strike line. R3 keeps the depth fade and lane perspective but moves the centres, beat lines, sustain ends and gem radii linearly with song time. At Expert 100%, a gem travels 683 vertical pixels in 1.30 seconds. That works out to 8.76 pixels per frame at a steady 60 Hz. On a slow highway a missed note stays visible as it travels beyond the targets. Section jumps now skip notes whose hit windows have already closed.

**Strum timing.** The results screen shows the median offset and counts successful required strums as early, within 15 ms or late. The time comes from the strum itself, even for a chord completed during fret grace. HOPOs, taps, All-Taps and bot hits are excluded. This is a summary of the hits you landed. It cannot isolate TV latency from your playing or the chart offset. Compare several familiar charts before changing calibration.

## Tuning R5

Start with a familiar Expert track at 100% speed, Standard timing and **All-Taps off**. Leave calibration where it was for the first comparison. Change one setting at a time.

- **Settings → Highways → Highway Note Speed / Hyperspeed** changes the read time from 75% to 150% speed in 5% steps. Left and right adjust it. Cross resets to 100%. Expert shows 1.30 seconds of travel at 100%, including the fade.
- **Settings → Audio / Timing → Hit Timing** changes the early and late windows. Tight uses R1's window sizes with the new mechanics. Standard is the default. These are tuning choices for this fork. Exact parity with any other game's timing engine hasn't been measured.
- **Audio Latency Calibration Offset** moves the whole window. Adjust it if hits consistently land early or late. Speed only changes the view.

| Timing | Easy | Medium | Hard | Expert | Fret grace after strum |
| --- | --- | --- | --- | --- | --- |
| Tight | ±85 ms | ±78 ms | ±74 ms | ±70 ms | 20 ms |
| Standard | ±95 ms | ±88 ms | ±84 ms | ±80 ms | 32 ms |
| Relaxed | ±105 ms | ±98 ms | ±94 ms | ±90 ms | 40 ms |

A strum must land in the window. If the frets arrive slightly later, grace applies only to the same note. A second strum remains a separate input. Single notes allow lower frets to stay anchored. Chords require the exact shape. Open bars use no frets.

| Gem | How to play |
| --- | --- |
| Small centre dot | Strum. |
| Large white cap | Hammer on or pull off during a streak, or strum. Strum to restart a broken chain. |
| White ring | Tap even without a streak, or strum. |
| Cyan points | Star Power phrase or active Star Power. Read the centre as usual. |

Fret presses and releases are timestamped alongside strums. A strum immediately following a hammer-on or tap can complete that gesture once. A valid next note takes priority. Notes, sustain ribbons and beat lines share a projection. They fade in at the top, and beat lines follow tempo changes. The software renderer evaluates each moving gem at its current depth.

The readers preserve authored lower difficulties. The five-fret path reads natural HOPOs, forced notes, taps, open sustains and authored Star Power spans. Both `hopo_frequency` and `eighthnote_hopo` are supported. The upstream fallbacks for missing difficulties, missing Star Power and missing chart data still apply. See the [chart and MIDI format references](https://github.com/TheNathannator/GuitarGame_ChartFormats/tree/3d3640574821e1f7f0ec4be70627893aa88fdff6/docs/Chart-File-Formats).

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

## Building with recorded misses

This repository includes the loader. Supply a local folder of six recordings named `1.wav` through `6.wav`. Each file must be stereo 16-bit PCM, 48 kHz, 100–275 ms long. Trim leading silence and apply quick fades before building. A 2–3 ms fade-in and an 18–35 ms fade-out work well for short guitar attacks. Keep the WAVs outside the source tree.

After setting up the toolchain below, run the build with the folder's absolute path.

```bash
MISS_SAMPLES_DIR=/absolute/path/to/misses ./build_pkg.sh
```

The builder checks the WAVs and copies them into the package. No separate audio installation is needed on the PS4. Leaving `MISS_SAMPLES_DIR` unset builds with the six R4 synth sounds. If any recording fails to load on the console, the whole set falls back to those sounds. Check the volume row in Audio / Timing to confirm which set loaded.

## Build and verify

The upstream 1.63 tag points to a tree whose build version is 1.22. This branch imports the separate [1.63 release source archive](https://github.com/rieuxmin/Clone-Hero-PS4/releases/tag/1.63) before the Riffmaster changes.

- Source archive SHA-256 `dbe165cad12f55816b613c25e73bf42c0052a0b155248c7dcf876189e4840059`
- R5 test PKG with local WAVs, SHA-256 `586f830920afb955a36de6f71624f8e01848535c178feec48e09620c17554b14` (8,585,216 bytes). Different recordings change this hash.
- R4 test PKG SHA-256 `079622a0d078b50a9b0f1a279b0f7d035d8bbb311121f9c14867da60a8e4d9b5` (7,929,856 bytes).
- R3 test PKG SHA-256 `51bc87d287aca1de5af66859c3d4a14bf2c8aaf0935057df2911fb3ad7555e80` (7,798,784 bytes).
- R2 test PKG SHA-256 `3e995767c17817eb5f97e9c57001bdf8efd718cdf7f43a5b50f5dd91c20f7c1c` (7,798,784 bytes).
- R1 test PKG SHA-256 `08146e1465581aec780cce688d41f20c8dec5a9add15dba9111966705a387beb` (7,733,248 bytes). Timestamps and fetched dependencies can change future hashes.

Use Linux with [OpenOrbis 0.5.4](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/tag/v0.5.4), Clang and LLD (tested with 19.1.7), a host C++17 compiler, Python 3, curl, tar, sed and Bash. The first build downloads upstream audio, video and TLS dependencies. The bundled PkgTool.Core used for R1 required libssl 1.1 in its local runtime search path.

```bash
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
./build_pkg.sh
./tests/run.sh
"$OO_PS4_TOOLCHAIN/bin/linux/PkgTool.Core" pkg_validate --verbose CloneHero-Riffmaster-1.63-R5.pkg
```

The host tests use real OpenOrbis types and simulated device calls. They exercise all 1,024 two-row fret combinations, invalid reports, both strum directions, tilt hysteresis, nine notes in the scoring engine, multiple users, reconnects, native and USB selection, timeout cleanup and a busy USB interface. R2 adds tests for timing boundaries, strum grace, HOPO chains, taps, real file parsing, tempo changes and the highway projection at every speed setting. R3 adds velocity checks for all five lanes and 64 difficulty/speed combinations, section jumps and manual timing statistics. R4 tests cover all 15 cooldown settings, mixed and separate tracks, all six guitar sounds, shuffling, pitch and level variation, gain, headroom and stopping playback. R5 adds tests for stereo channel isolation, clip length limits, incompatible WAVs, playback at minimum cooldown and whole-set fallback. Run them after building so the downloaded `dr_wav.h` is present. The R5 test package passed 29 package checks. All 31 non-metadata files, including the six recordings, matched the staging files after extraction. These checks cannot establish boot or hardware compatibility.

### Input references

- [PlasticBand PS4 guitar reports](https://github.com/TheNathannator/PlasticBand/blob/a7b5ca304969717a6486fa21f1a42fb044d1150f/Docs/Instruments/5-Fret%20Guitar/Rock%20Band/PS4.md) and [receiver descriptors](https://github.com/TheNathannator/PlasticBand/blob/a7b5ca304969717a6486fa21f1a42fb044d1150f/Docs/Descriptor%20Dumps/USB/PDP%20Riffmaster%20PS4%20USB%20Descriptors.txt)
- [OpenOrbis Pad interface](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/Pad.h) and [shadPS4 class data layout](https://github.com/shadps4-emu/shadPS4/blob/main/src/core/libraries/pad/pad.h)
- [PDP PlayStation guitar quick start](https://cdn.turtlebeach.com/device/qig/riffmaster/riffmaster_410-1674-v1.pdf)

The upstream game remains under GPLv3. See [LICENSE](LICENSE). This fork changes input, the title-screen panel, chart loading, scoring, rendering, audio feedback, settings, packaging and tests. The following installation notes come from the upstream release.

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
