# Clone Hero PS4 • Riffmaster R11

R11 shows your multiplier, clean runs and big scoring bursts on the highway, even with the score hidden. This fork builds on [rieuxmin's PS4 homebrew](https://github.com/rieuxmin/Clone-Hero-PS4).

## Install alongside R10

1. Set the guitar's switch beside the charging port to **PS4**, insert its USB receiver and press the PS button. Check that the guitar controls the dashboard.
2. Install `CloneHero-Riffmaster-1.63-R11.pkg` through the homebrew Package Installer. Launch **Clone Hero PS4 - Riffmaster R11**. Its title ID is `RIFM01640`. If prompted to replace an older release, cancel and check the filename.
3. On **Home**, press **Options** to open **Input Test**. A DualShock 4 works too. Set the controller down so its buttons don't affect the readings.
4. Press each fret on both rows. Check that G, R, Y, B and O light up. Hold green and orange together, then strum once down and once up. Both counters should increase by one. Release everything and check that no fret stays lit.
5. Press **Options** again. Open **Quickplay** with green, choose a song and difficulty, then press green to start.

R10 (`RIFM01639`) can stay installed. R11 looks for its own settings and statistics first, then imports R10 or an older save if needed. Changes go to `/data/GH/riff11_settings.ini` and `/data/GH/riff11_stats.ini`. Song and background folders remain shared. Deleting a song affects both versions.

## Reading the highway

Turn off **Settings → Appearance → Score display** to hide the counter. Three independent options in **Settings → Highway** stay enabled by default.

- **Highway effects** starts on **Full**. At 10, 20 and 30 consecutive hits, rail lights show 2×, 3× and 4×. A pulse races toward the horizon each time your multiplier increases. Flames grow with the active multiplier up to 8×. Fast passages add sparks and longer streaks behind incoming gems. **Low** keeps the lights and caps flame growth. **Off** restores fixed-size flames. Turn **Hit flames** off to remove flames and embers completely.
- **Milestones** shows gold full-combo badges at 33%, 66% and 95% of the chart's notes. Each chord counts once. A miss or overstrum ends the clean run. A section jump or autoplay rules out an FC for that attempt. Skipping an empty rest with R1 is fine. Finish clean to earn the FC on Results.
- **Star Power gems** turns playable notes and sustains electric blue during activation. The five targets keep their colours. Switch this off to keep lane colours throughout the song.

Once you reach a 30-note streak, the game checks the last two seconds of hits. **Shredding** takes 14 hits or 8 hits worth at least 4,200 points. **Face Melter** takes 22 hits or 10 hits worth at least 7,800 points. These totals include chords and Star Power. Sustains contribute to your score separately. Run announcements have a nine-second cooldown, with an exception for an immediate upgrade to Face Melter.

Score badges start at 100K, then 250K, 500K, 750K, 1M and every 500K after that. If you reach one during an FC badge, the score badge waits. All badges sit to the right of the lane above the Star Power meter.

## Song videos and album covers

1. Place `video_1080p.mp4` or `video.mp4` beside the song's `song.ini`. The game tries `video_1080p.mp4` first. Leave the chart and audio files alone.
2. Enable **Stage video** and **Prefer song video** in **Settings → Videos**. Restart the song. The chart audio drives playback. The MP4 audio track is ignored.
3. Use `album.png` or `album.jpg` for the cover. Prefer a square image at least 352 pixels across. Press yellow in Quickplay to reload replaced artwork. Both layouts use a 352 × 352 detail image. Grid tiles use a separately filtered 126 × 126 image.

A music video needs the same lead-in as the chart audio. If the music starts later in the chart, delay the picture by that amount when preparing the MP4. Keep global calibration for display and audio latency. The converter below only changes the video format.

The decoder buffers four upcoming frames (about 133 ms at 30 fps). The renderer uses the most recent frame due at the song position and skips outdated frames after a stall. Short ambient clips repeat. A song video ending within six seconds of the song's end or later holds its final frame through the outro.

For an MP4 containing VP9, AV1 or HEVC, convert from the original source first. On Linux or WSL with FFmpeg and libx264 installed, run the following command from the repository root.

```bash
bash prepare_song_video.sh "/path/to/source.mp4" "/path/to/song/video_1080p.mp4"
```

The helper produces a silent H.264 MP4 at up to 1920 × 1080, 30 fps. It keeps the original and refuses to overwrite an existing output. Choose an 8-bit 4:2:0 constant-rate file with a standard MP4 sample table. The software decoder can take higher frame rates, but throughput on PS4 depends on the clip. A 720p source cannot supply native 1080p detail.

## First run

### Calibrate the setup

Open **Settings → Audio → Calibration**. Use the same controller, speakers, display and TV mode you plan to play with. Press green to start. Strum along to 16 clicks. Then strum when the two moving markers meet in the silent round. The first four beats in each round are practice. The whole test takes about 27 seconds.

Green applies both results, blue retries and red discards them. The test uses the song mixer clock and timestamps inputs on the polling thread. It measures effective playing offsets, including how you anticipate a beat. It cannot isolate the physical latency of an individual device. A new run measures from the unadjusted clock, so repeating the test does not add offsets together.

- **Audio offset** shifts the judgement clock and highway together. A positive value moves them later.
- **Video lead** advances the highway picture independently. Leave the audio offset alone when adjusting just the picture.
- The review shows median offsets and typical spread (median absolute deviation). Each round needs at least eight consistent strums, including three in each half. The game rejects excessive variation, drift or offsets outside ±250 ms. Your old settings remain in place until you accept both.

### Teach tilt and check the two rows

On Home, press **Options** and select **AUTO**. Hold main green, then add solo red. Green should stay on the main row. Move the whammy bar and lift the neck separately. Watch the two meters and the numbers next to **Whammy / Tilt**.

- **ROW DATA** means the game received fret masks. Hold all five colors on each row at once to check for ten lights.
- **BUTTONS ONLY** means the game has to infer which row you pressed. It keeps held main colors in place as solo colors are added. The shared buttons cannot reveal both presses of the same color or reliably identify new main presses while the solo flag is held.
- **Pad class**, **Pad data**, **Pad ext** and **USB HID** identify the source of the analog values. **NO SIGNAL** means there's no confirmed source yet. Try two different fret combinations so the game can check the extra PS4 data against the buttons.

Check that the raw tilt number changes as you lift the neck. Press **P1** (default R3) in your usual playing position, then press it again with the neck raised. Lower it until the display says **ARMED**. Each lift should increment **Lifts** just once. If the reading stays flat, switch input sources with left or right and check **USB**. Keep a DualShock available in case the receiver cannot be claimed. If no source supplies tilt, use the assigned Star Power button.

Hold green on the main row. Press and release solo green twice. On paths that report both rows you should see the solo indicator blink twice while the main one stays lit. **Settings → Gameplay → Solo assist** defaults to 35 ms of extra grace. A fresh solo press can play a matching gem without a strum. Repeated presses can count even when the other row is held. Holding one button by itself cannot collect repeated gems. Choose Off for regular chart rules. A device sending just one combined button mask cannot convey simultaneous presses on both rows.

### Read Star Power and check frame times

Ready appears at 50% with two rising tones. Full appears at 100% in gold with three tones. The message under the receptors stays visible until the state changes. Active uses blue during drain. **Settings → Audio → Star Power volume** adjusts these cues independently. Press green to alternate previews.

**Settings → Appearance → Frame timing** displays the previous second's average and longest frame interval, plus a running count of intervals over 22 ms. Pauses are excluded. **Settings → Videos → Stage video → Off** skips video decoding and combines the highway and background once at song load. The setting takes effect on the next song or restart. Compare the same section with video on and off.

## Get around with the guitar

| Riffmaster | DualShock 4 | Action |
| --- | --- | --- |
| Strum up or down | D-pad up or down | Move through a list |
| Green | Cross | Open, select or confirm |
| Red | Circle | Go back or cancel |
| Yellow / blue | Triangle / Square | Decrease / increase a setting |
| Orange | L1 | Restore the selected setting's default where available |
| Options | Options | Open Input Test from Home or Settings, open song actions in Quickplay, or pause during play |

**Quickplay.** Choose a track with green. Strum to choose difficulty and use yellow or blue to choose a chapter where available. In the song list, Options opens the browser, sort and song actions. Yellow rescans the library. Blue marks or unmarks a song.

**Deleting songs.** Marks follow each song's path as you sort. Rescanning clears all marks. Options lets you delete one folder or the marked folders. The confirmation starts on **Cancel**. Only move to delete if you want to remove the files from storage. Built-in songs, chapter entries and songs that share files are protected.

**Downloads.** Find charts in Enchor.us and Rhythmverse, or open MyLiveWallpapers for video backgrounds. The three stores share one entry on Home.

**Pause → Quick Settings.** Adjust note speed, gem size, hit flames, timing, calibration offset, miss FX volume, cooldown or crowd volume. Resume to try the changes without restarting the song. After the song, check **Results** for strum timing.

## Settings

| Group | What you can change |
| --- | --- |
| Gameplay | Default difficulty, timing preset, hit window (±40 to ±150 ms), fret and HOPO grace (0–100 ms each), Solo assist, All-Taps and Autoplay (bot play). Choosing a timing preset resets all three timing overrides. |
| Highway | Note speed (75–150%), gem size (80–120%), fade-in distance (0–150 px), surface opacity, hit flames, highway effects, milestones, Star Power gems, skins and shuffle. |
| Audio | Calibration, audio offset, video lead, miss feedback, miss FX, Star Power and crowd volumes, cooldown, pitch variation, level variation and guitar dip. Press green on a volume row to preview it. |
| Controller | Input Test, saved input source, tilt threshold (Off or 20–250), whammy gain (50–150%), whammy dead zone (0–50%) and button remapping. |
| Appearance | Theme colours, HUD, lyrics, menu motion and frame timing. |
| Videos | Stage video, menu backdrop, video pool, selection, playback priority, viewer, rescan and Home poster. |
| Library | Setlist or four-column album grid, sort order, song rescan and player guide. |

## Miss feedback and crowd audio

Start in **Settings → Audio** with **Auto**, **65%** miss volume and a **500 ms** cooldown. If a run of misses gets distracting, try 750 ms. If a single miss gets buried, raise the miss volume.

| Setting | Range | Default | Effect |
| --- | --- | --- | --- |
| Miss volume | 0–100% | 65% | Sets the guitar cue level. Green previews a cue in any feedback mode. |
| Miss cooldown | 300–1,000 ms | 500 ms | Sets the minimum gap between cues. Errors during the gap count for scoring without extending the timer or queuing a sound. |
| Pitch variation | ±0–4% | ±2% | Randomly changes tuning and clip duration on each cue. |
| Level variation | ±0–10% | ±6% | Varies the picking level on each cue. Set both variations to zero for repeatable playback of each clip. |
| Guitar dip | 0–100% | 50% | Controls the brief dip on a separate guitar track. At 0% the guitar stays at its usual level. At 100% it fades to silence. |
| Crowd volume | 0–100% | 100% | Controls the end-of-song cheer independently. Green previews it. 100% matches R5's mix. |

| Mode | Separate guitar and backing tracks | Single mix or no separate guitar |
| --- | --- | --- |
| Auto (default) | Guitar sound and brief guitar fade | Guitar sound |
| Guitar FX Only | Guitar sound | Guitar sound |
| Stem Fade Only | Brief guitar fade | No audio change |
| Off | No audio change | No audio change |

The game loads the six sounds once at startup and plays each once per shuffle. It avoids an immediate repeat when it reshuffles. The mixer uses the recent music level to set the volume at the start of each sound. Both channels share the same tuning, playback position and volume so the recording keeps its stereo image.

In Auto and Stem Fade Only, the guitar starts recovering after 150 ms or when you land the next hit, whichever comes first. The backing tracks stay at their usual level.

## Highway and timing

**Highway motion.** At Expert 100%, a gem travels 683 vertical pixels in 1.30 seconds. That works out to 8.76 pixels per frame at a steady 60 Hz. Notes, beat lines and sustain ends move at constant speed. Missed notes travel past the targets. Section jumps skip notes whose hit windows have already closed.

**Strum timing.** The results screen shows the median offset and counts successful required strums as early, within 15 ms or late. The time comes from the strum itself, even for a chord completed during fret grace. HOPOs, taps, All-Taps and bot hits are excluded. This is a summary of the hits you landed. It cannot isolate TV latency from your playing or the chart offset. Compare several familiar charts before changing calibration.

### Tune one thing at a time

Start with a familiar Expert track at 100% speed, Standard timing and **All-Taps off**. Leave calibration where it was for the first comparison.

- **Highway → Note speed** changes how long you see a note before it reaches the targets. The song tempo and hit window stay the same.
- **Audio → Calibration** moves the whole window by up to 250 ms in either direction. Positive values move the target later. Adjust it if hits consistently land early or late.
- **Gameplay → Timing preset** restores the hit window and both grace periods together. Standard is the default. To fine-tune one value, select a preset first, then change that value.

| Preset | Easy | Medium | Hard | Expert | Fret grace | HOPO grace |
| --- | --- | --- | --- | --- | --- | --- |
| Tight | ±85 ms | ±78 ms | ±74 ms | ±70 ms | 20 ms | 30 ms |
| Standard | ±95 ms | ±88 ms | ±84 ms | ±80 ms | 32 ms | 45 ms |
| Relaxed | ±105 ms | ±98 ms | ±94 ms | ±90 ms | 40 ms | 55 ms |

A strum must land in the window. If the frets arrive slightly later, grace applies only to the same note. A second strum remains a separate input. Single notes allow lower frets to stay anchored. Chords require the exact shape. Open bars use no frets.

| Gem | How to play |
| --- | --- |
| Small centre dot | Strum. |
| Large white cap | Hammer on or pull off during a streak, or strum. Strum to restart a broken chain. |
| White ring | Tap even without a streak, or strum. |
| Cyan points | Star Power phrase or active Star Power. Read the centre as usual. |

Fret presses and releases are timestamped alongside strums. HOPO grace lets a strum immediately following a hammer-on or tap complete that gesture once. A valid next note takes priority. Notes, sustain ribbons and beat lines share a projection. They fade in at the top, and beat lines follow tempo changes. The software renderer evaluates each moving gem at its current depth.

The readers preserve authored lower difficulties. The five-fret path reads natural HOPOs, forced notes, taps, open sustains and authored Star Power spans. Both `hopo_frequency` and `eighthnote_hopo` are supported. The upstream fallbacks for missing difficulties, missing Star Power and missing chart data still apply. See the [chart and MIDI format references](https://github.com/TheNathannator/GuitarGame_ChartFormats/tree/3d3640574821e1f7f0ec4be70627893aa88fdff6/docs/Chart-File-Formats).

## If the guitar stays silent

In Input Test, press D-pad **Left** or **Right** to change the method. Allow a few seconds for each one. R11 saves your input source for the next launch. The DualShock remains available in every mode.

| Method | What it tries |
| --- | --- |
| AUTO | Standard and special PS4 ports for signed-in users. Tries USB if the native link has yet to supply both fret and analog data. Digital Pad buttons continue working during the probe. |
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
| Options | Input Test on Home or Settings, pause in play |

Under **Settings → Controller**, press green on a fret binding, then press the desired button. Assigning a button already used by another fret swaps the two bindings. Options cancels. Tilt works independently of your button shortcut. Lower the neck after changing its threshold. If the whammy bar registers at rest, raise its dead zone before adjusting gain. Input Test shows the raw signal.

The normal and solo rows have independent press edges on supported reports and share five chart lanes. Class-specific data supplies extra fret bits, tilt and whammy when the system provides it. A native port with only standard button aliases may provide digital controls alone. The direct USB path reads report 1 on interface 3, endpoint `0x81` for `0e6f:024a` only. It does not reset devices or use headset interfaces. Xbox and PS5-mode receivers are outside this build's target.

The input worker polls independently of the 512-sample audio buffer. Separate USB transfers have bounded timeouts. The existing scoring engine receives the held chord at the strum edge. A lost device releases held buttons, and the port list refreshes every second.

## Building with recorded misses

The R5 recordings work unchanged in R11. Supply a local folder of six recordings named `1.wav` through `6.wav`. Each file must be stereo 16-bit PCM, 48 kHz, 100–275 ms long. Trim leading silence and apply quick fades before building. A 2–3 ms fade-in and an 18–35 ms fade-out work well for short guitar attacks. Keep the WAVs outside the source tree.

After setting up the toolchain below, run the build with the folder's absolute path.

```bash
MISS_SAMPLES_DIR=/absolute/path/to/misses ./build_pkg.sh
```

The builder checks the WAVs and copies them into the package. No separate audio installation is needed on the PS4. Leaving `MISS_SAMPLES_DIR` unset builds with the six R4 synth sounds. If any recording fails to load on the console, the whole set falls back to those sounds. Check the miss volume row in Settings → Audio to confirm which set loaded.

## Menu fonts

The package includes glyph masks for **Barlow Condensed Bold Italic** headings and **DM Sans Bold** text in `ui/letters.dat`. Both fonts use the SIL Open Font License. See [Barlow OFL](ui/Barlow-OFL.txt) and [DM Sans OFL](ui/DM-Sans-OFL.txt).

The checked-in masks are ready to build. To regenerate them with Python 3 and Pillow, put `barlow-condensed/BarlowCondensed_700Bold_Italic.ttf` and `dm-sans/DMSans_700Bold.ttf` under a common font directory and run `python3 ui/bake_fonts.py /path/to/font-directory`.

## Build and verify

The upstream 1.63 tag points to a tree whose build version is 1.22. This branch imports the separate [1.63 release source archive](https://github.com/rieuxmin/Clone-Hero-PS4/releases/tag/1.63) before the Riffmaster changes.

- Source archive SHA-256 `dbe165cad12f55816b613c25e73bf42c0052a0b155248c7dcf876189e4840059`
- R11 test PKG with local WAVs, SHA-256 `7d95db078a7045e9ec312882f82d8259a1d025114d1e258d2bb84b0ab37f45e8` (10,027,008 bytes).
- R10 test PKG with local WAVs, SHA-256 `c77095dc87f942447420e1ee88518a35b4d25ff5acbf27f4d295da711a8a8036` (9,961,472 bytes).
- R9 test PKG with local WAVs, SHA-256 `6053d8fda1bb55468baf4ea62c065f8f9680ac879df759c194913ac5ea3ae58d` (9,961,472 bytes).
- R8 test PKG with local WAVs, SHA-256 `304975dcfc1c755a3ca56e0e992fa3efd9d14d6c97061ce34e3ee726e64b2f7e` (9,961,472 bytes).
- R7 test PKG with local WAVs, SHA-256 `38a00205c8819a7c43a347b2754fe85d134fa4e4509c886c1267b80e7b214d49` (9,961,472 bytes).
- R6 test PKG with local WAVs, SHA-256 `c1b2f9588a19638861a0672499c589f8b77bd25fe0451339a97c7dcb2cbcfa14` (9,830,400 bytes).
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
"$OO_PS4_TOOLCHAIN/bin/linux/PkgTool.Core" pkg_validate --verbose CloneHero-Riffmaster-1.63-R11.pkg
```

Run the host tests after building so the downloaded `dr_wav.h` is present. They use OpenOrbis types and simulated device calls.

- **Calibration and feedback** cover signed offsets, duplicate and missed beats, drift, playback alignment, mute, ready and full transitions, and independent solo edges.
- **Input** covers all 1,024 two-row fret combinations, strum directions, tilt, invalid reports, multiple users, reconnects, native and USB input, timeouts and a busy USB interface.
- **Highway feedback** covers FC eligibility, competing badges, dense runs, flame limits, score thresholds and rendering the busiest effects with the HUD hidden.
- **Gameplay and display** cover timing boundaries, chords, HOPOs, taps, chart and MIDI parsing, section jumps, timing statistics, highway motion at all 64 difficulty/speed combinations, menu options and screen rendering.
- **Audio** covers all 15 cooldowns, mixed and separate tracks, gain and headroom, stereo channels, clip lengths, incompatible WAVs, whole-bank fallback, pitch and level ranges, crowd volume and guitar dip.

The R11 test package passed 29 package checks. All 35 non-metadata files, including the six recordings, matched the staging files after extraction. Package checks cannot establish boot or hardware compatibility.

### Input references

- [PlasticBand PS4 guitar reports](https://github.com/TheNathannator/PlasticBand/blob/a7b5ca304969717a6486fa21f1a42fb044d1150f/Docs/Instruments/5-Fret%20Guitar/Rock%20Band/PS4.md) and [receiver descriptors](https://github.com/TheNathannator/PlasticBand/blob/a7b5ca304969717a6486fa21f1a42fb044d1150f/Docs/Descriptor%20Dumps/USB/PDP%20Riffmaster%20PS4%20USB%20Descriptors.txt)
- [OpenOrbis Pad interface](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/Pad.h) and [shadPS4 class data layout](https://github.com/shadps4-emu/shadPS4/blob/main/src/core/libraries/pad/pad.h)
- [PDP PlayStation guitar quick start](https://cdn.turtlebeach.com/device/qig/riffmaster/riffmaster_410-1674-v1.pdf)

The upstream game remains under GPLv3. See [LICENSE](LICENSE). This fork changes input, the title-screen panel, chart loading, scoring, rendering, audio feedback, settings, packaging and tests. The upload and video tools come from the upstream release.

## Add songs over FTP

1. On your home network, open **Settings → GoldHEN → Server Settings** and enable **FTP Server**. The default port is `2121`.
2. Find the PS4's IP address in **Settings → Network → View Connection Status**.
3. Connect with FileZilla or WinSCP and copy song folders or `.sng` files into `/data/GH/`. On Linux or WSL2 you can also run the command below with your PS4's address and your own songs directory.
4. Open **Quickplay** and press yellow to rescan.

```bash
./upload_songs_to_ps4.sh 192.168.1.145 /path/to/my_songs
```

## Testing playback

After the package build, use the same decoder sources to replay a local constant-rate H.264 song video longer than 100 frames on a Linux x86-64 host.

```bash
bash tests/playback.sh "/path/to/song/video_1080p.mp4"
```

The replay checks video timing during jumps, the lifetime of a frame held by the renderer, frame order and looping. On a console, check a practice jump and compare the frame-time display with stage video on and off. Host timing cannot predict console frame rates.

## Video backgrounds

To fetch and encode the upstream set of NASA and ESA/Hubble videos at 1920×1080 and 60 fps, run the included downloader.

```bash
bash download_space_backgrounds.sh
```

To convert your own videos, run the converter and upload the resulting MP4 files to `/data/GH_backgrounds/` over FTP. Open **Settings → Videos** to rescan, preview and select them.

```bash
./convert_video_backgrounds.sh /path/to/input_videos
```
