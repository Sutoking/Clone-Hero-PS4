// SPDX-License-Identifier: GPL-3.0
// Bridge the portable settings menu and the game's live state.
#pragma once
#include "../menu_options.h"

namespace binding {
using namespace menu;

inline int read(Item k) {
    if (spec[k].ini) return g_extra.get(k);
    switch (k) {
        case Timing: return g_timingProfile;
        case AllTaps: return g_tapMode.load();
        case Bot: return g_botAutoplay.load();
        case Speed: return g_scrollPercent;
        case Skin: return fretboardTheme;
        case Shuffle: return g_randomHighwayEachSong;
        case Offset: return g_calibMs.load();
        case Feedback: return g_missMode;
        case Volume: return g_missVolume;
        case Cooldown: return g_missCooldown;
        case Preset: return controllerPreset;
        case Green: case Red: case Yellow: case Blue: case Orange:
            return g_laneMasks[k - Green].load();
        case Power: {
            int mask = g_laneMasks[5].load();
            return mask == ORBIS_PAD_BUTTON_R2 ? 1 : mask == ORBIS_PAD_BUTTON_L2 ? 2 : 0;
        }
        case Theme: return g_themePresetIdx;
        case Color: return g_activeColorSlot;
        case Hue: return g_themeSlotH[g_activeColorSlot];
        case Saturation: return g_themeSlotS[g_activeColorSlot];
        case Brightness: return g_themeSlotV[g_activeColorSlot];
        case Backdrop: return g_menuBgVideoEnabled;
        case Pool: return g_bgPoolMode;
        case Video: return g_selectedBgDropdownIdx;
        case Priority: return g_songSpecificMp4Priority;
        case Layout: return g_songBrowserStyle;
        case Sort: return g_songSortMode;
        default: return 0;
    }
}

inline void resetColour() {
    // applyThemePreset loads all eight colours. Keep the seven untouched slots.
    int h[NUM_COLOR_SLOTS], s[NUM_COLOR_SLOTS], v[NUM_COLOR_SLOTS];
    for (int i = 0; i < NUM_COLOR_SLOTS; ++i) {
        h[i] = g_themeSlotH[i];
        s[i] = g_themeSlotS[i];
        v[i] = g_themeSlotV[i];
    }
    applyThemePreset(g_themePresetIdx);
    for (int i = 0; i < NUM_COLOR_SLOTS; ++i) {
        if (i == g_activeColorSlot) continue;
        g_themeSlotH[i] = h[i];
        g_themeSlotS[i] = s[i];
        g_themeSlotV[i] = v[i];
    }
}

inline void change(Item k, int dir, bool reset = false) {
    int n = reset ? spec[k].initial : step(k, read(k), dir);
    if (spec[k].ini) {
        g_extra.values[k] = n;
        applyOptions();
    } else switch (k) {
        case Timing:
            g_timingProfile = n;
            for (Item item : {Window, FretGrace, FollowGrace})
                g_extra.values[item] = spec[item].initial;
            applyOptions();
            break;
        case AllTaps: g_tapMode.store(n); break;
        case Bot: g_botAutoplay.store(n); break;
        case Speed: g_scrollPercent = n; break;
        case Skin: fretboardTheme = n; break;
        case Shuffle: g_randomHighwayEachSong = n; break;
        case Offset: g_calibMs.store(n); break;
        case Feedback: g_missMode = n; break;
        case Volume: g_missVolume = n; break;
        case Cooldown: g_missCooldown = n; break;
        case Preset:
            // A custom map is a status, not a fifth factory preset.
            if (controllerPreset == 4 && !reset) n = dir < 0 ? spec[Preset].high : 0;
            applyControllerPreset(n);
            break;
        case Power:
            g_laneMasks[5].store(n == 1 ? ORBIS_PAD_BUTTON_R2 :
                                 n == 2 ? ORBIS_PAD_BUTTON_L2 : int(riff::power));
            controllerPreset = 4;
            break;
        case Theme: applyThemePreset(n); break;
        case Color: g_activeColorSlot = n; break;
        case Hue: g_themeSlotH[g_activeColorSlot] = n; break;
        case Saturation: g_themeSlotS[g_activeColorSlot] = n; break;
        case Brightness: g_themeSlotV[g_activeColorSlot] = n; break;
        case ResetColor: resetColour(); break;
        case Backdrop:
            g_menuBgVideoEnabled = n;
            ensureMenuBackdropVideoOpen(true);
            break;
        case Pool:
            g_bgPoolMode = n;
            g_selectedBgDropdownIdx = 0;
            g_selectedBgUserPath.clear();
            ensureMenuBackdropVideoOpen(true);
            break;
        case Priority: g_songSpecificMp4Priority = n; break;
        case Layout: g_songBrowserStyle = n; break;
        case Sort: g_songSortMode = n; break;
        default: break;
    }
    bool colour = k == Hue || k == Saturation || k == Brightness || k == ResetColor;
    if (colour) recomputeThemeColorsFromHsv();
    if ((colour || k == Theme || k == Skin || k == Fade || k == Opacity) &&
        g_appState.load() != STATE_PAUSED)
        buildStageCaches(nullptr, fretboardTheme);
    saveUserSettings();
}

inline stage::Display display(int group) {
    stage::Display d{};
    auto& v = d.value;
    auto& r = d.raw;
    for (int i = 0; i < ItemCount; ++i) {
        r[i] = read(Item(i));
        if (spec[i].low == 0 && spec[i].high == 1)
            v[i] = adjustable(Item(i)) ? (r[i] ? "On" : "Off") : "Open";
    }
    const char* timing[] = {"Tight", "Standard", "Relaxed"};
    const char* feedback[] = {"Auto", "Sound only", "Guitar dip only", "Off"};
    const char* presets[] = {"DualShock", "Bumpers + triggers", "Alternate", "Riffmaster", "Custom"};
    const char* pools[] = {"Space", "Installed", "Space + installed"};
    const char* effects[] = {"Off", "Low", "Full"};
    v[Effects] = effects[r[Effects]];
    v[Difficulty] = stage::difficulty[r[Difficulty]];
    v[Timing] = timing[r[Timing]];
    Game preview;
    applyTiming(preview, g_extra.get(Difficulty));
    auto ms = [](int n) { return std::to_string(n) + " ms"; };
    auto duration = [&](Item item, double seconds) {
        int effective = int(std::round(1000 * seconds));
        if (r[item] == spec[item].initial) v[item] = "Auto " + ms(effective);
        else v[item] = effective ? ms(effective) : "Off";
    };
    duration(Window, preview.hitWindow);
    duration(FretGrace, preview.fretGrace);
    duration(FollowGrace, preview.followGrace);
    r[Window] = int(std::round(1000 * preview.hitWindow));
    for (Item k : {Speed, Size, Opacity, Volume, Stem, Crowd, Deadzone, Gain, Saturation, Brightness})
        v[k] = std::to_string(r[k]) + "%";
    for (Item k : {Pitch, Variation})
        v[k] = r[k] ? "+/-" + std::to_string(r[k]) + "%" : "Off";
    v[Fade] = std::to_string(r[Fade]) + " px";
    v[Skin] = g_highwaySkins[r[Skin]].name;
    v[Calibrate] = "Start";
    for(Item k : {Offset, Advance}) v[k] = (r[k] > 0 ? "+" : "") + ms(r[k]);
    v[SoloGrace] = r[SoloGrace] ? "+" + ms(r[SoloGrace]) : "Off";
    v[PowerVolume] = std::to_string(r[PowerVolume]) + "%";
    v[Feedback] = feedback[r[Feedback]];
    v[Cooldown] = ms(r[Cooldown]);
    v[Input] = riff::modeLabel[r[Input]];
    v[Tilt] = r[Tilt] ? std::to_string(r[Tilt]) + " / 255" : "Off";
    v[Preset] = presets[r[Preset]];
    for (int lane = Green; lane <= Orange; ++lane)
        v[lane] = getShortButtonMaskName(r[lane]);
    int power = g_laneMasks[5].load();
    v[Power] = power == int(riff::power) ? (r[Tilt] ? "P1 / Tilt / R2" : "P1 / R2")
                                         : std::string(getShortButtonMaskName(power)) + (r[Tilt] ? " / Tilt" : "");
    v[Theme] = g_themePresetNames[r[Theme]];
    v[Color] = g_themeSlotNames[r[Color]];
    v[Hue] = std::to_string(r[Hue]) + " deg";
    v[ResetColor] = "Restore";
    v[Backdrop] = r[Backdrop] ? "Video" : "Poster";
    v[Pool] = pools[r[Pool]];
    v[Video] = g_selectedBgUserPath.empty() ? "Random" :
        g_selectedBgUserPath.substr(g_selectedBgUserPath.find_last_of("/\\") + 1);
    v[RefreshVideos] = v[Rescan] = "Rescan";
    v[Layout] = r[Layout] ? "Album grid" : "Setlist";
    v[Sort] = stage::sorting[r[Sort]];
    d.deck = g_stageCacheFb[0];
    d.wav = g_recordedMiss;
    d.held = g_held.load();
    if (group == Controller) {
        const auto state = g_input.snapshot().merged;
        d.bar = state.whammy;
        d.tilt = state.tilt;
    }
    for (int i = 0; i < NUM_COLOR_SLOTS; ++i)
        d.palette[i] = hsvToRgbCol(g_themeSlotH[i], g_themeSlotS[i], g_themeSlotV[i]);
    return d;
}
} // namespace binding
