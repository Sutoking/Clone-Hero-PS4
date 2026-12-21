// SPDX-License-Identifier: GPL-3.0
// PS4 Riffmaster input normalization. No console calls here, also used by the host tests.
#pragma once
#include <algorithm>
#include <stdint.h>
#include <stddef.h>
#include <orbis/_types/pad.h>

namespace riff {
constexpr uint16_t vendor = 0x0e6f, product = 0x024a;
constexpr uint32_t frets[] = {
    ORBIS_PAD_BUTTON_CROSS, ORBIS_PAD_BUTTON_CIRCLE, ORBIS_PAD_BUTTON_TRIANGLE,
    ORBIS_PAD_BUTTON_SQUARE, ORBIS_PAD_BUTTON_L1
};
constexpr uint32_t power = ORBIS_PAD_BUTTON_R3 | ORBIS_PAD_BUTTON_TOUCH_PAD | ORBIS_PAD_BUTTON_R2;
constexpr uint32_t strum = ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN;
constexpr uint32_t intercepted = 0x80000000u;
enum TiltSource { NoTilt, PadTilt, UsbTilt, UniqueTilt, ExtensionTilt };
constexpr const char* tiltLabel[] = {"No axes", "Pad class", "USB HID", "Pad data", "Pad ext"};
inline int tiltRelease(int threshold) { return std::max(0, threshold - 20); }
// A deliberate lift must travel far enough for both the trigger and release.
inline int learnTilt(int rest, int high) {
    if (rest < 0 || high > 255 || high - rest < 30 || rest > 226) return 0;
    return std::min(250, rest + std::max(24, (high-rest)*3/5));
}
struct State {
    uint32_t buttons = 0;
    uint8_t whammy = 0, tilt = 0;
    uint8_t x = 128, y = 128;
    uint8_t normal = 0, solo = 0;
    TiltSource tiltSource = NoTilt;
    bool split = false;
};
inline uint32_t fretButtons(unsigned mask) {
    uint32_t b = 0;
    for (unsigned i = 0; i < 5; ++i) if (mask & (1u << i)) b |= frets[i];
    return b;
}
inline int lanes(uint32_t buttons, const uint32_t* map) {
    int mask = 0;
    for (int i = 0; i < 5; ++i) if (buttons & map[i]) mask |= 1 << i;
    return mask;
}
// L3 is a single modifier for all five aliases. Only assign *new* colours
// to the solo row. No such flag can identify two presses of the same colour.
struct RowHistory {
    uint8_t main=0, solo=0;
    void apply(State& s, bool modifier, bool separate) {
        int mask=lanes(s.buttons,frets);
        if(separate){
            main=s.normal;
            solo=s.solo;
            // Class fields can omit a face-button alias on some devices.
            int extra=mask & ~(main|solo);
            s.split=!extra;
        }else if(!modifier){
            main=mask;solo=0;
        }else{
            main &= mask;
            solo=mask & ~main;
        }
        s.normal=main;s.solo=solo;
    }
};

// Layout from PlasticBand's PS4 Rock Band guitar reports, including report ID.
// The two fret rows have independent bits. L3 alone is the headstock stick click.
inline bool decode(const uint8_t* p, size_t n, State& s, RowHistory* rows=nullptr) {
    s = {};
    if (!p || n != 64 || p[0] != 1 || (p[5] & 15) > 8 || (p[31] & 4)) return false;
    const uint32_t u = ORBIS_PAD_BUTTON_UP, d = ORBIS_PAD_BUTTON_DOWN;
    const uint32_t l = ORBIS_PAD_BUTTON_LEFT, r = ORBIS_PAD_BUTTON_RIGHT;
    const uint32_t hat[9] = {u,u|r,r,r|d,d,d|l,l,l|u,0};
    s.buttons = hat[p[5] & 15] | fretButtons(p[46] | p[47]);
    // Some revisions also expose the PlayStation button aliases alone.
    if (p[5] & 0x10) s.buttons |= ORBIS_PAD_BUTTON_SQUARE;
    if (p[5] & 0x20) s.buttons |= ORBIS_PAD_BUTTON_CROSS;
    if (p[5] & 0x40) s.buttons |= ORBIS_PAD_BUTTON_CIRCLE;
    if (p[5] & 0x80) s.buttons |= ORBIS_PAD_BUTTON_TRIANGLE;
    if (p[6] & 0x01) s.buttons |= ORBIS_PAD_BUTTON_L1;
    if (p[6] & 0x20) s.buttons |= ORBIS_PAD_BUTTON_OPTIONS;
    if (p[6] & 0x80) s.buttons |= ORBIS_PAD_BUTTON_R3;
    if (p[7] & 0x02) s.buttons |= ORBIS_PAD_BUTTON_TOUCH_PAD;
    s.normal = p[46] & 31;
    s.solo = p[47] & 31;
    RowHistory scratch;
    (rows?*rows:scratch).apply(s,p[6]&0x40,(s.normal|s.solo) || !lanes(s.buttons,frets));
    s.tiltSource = UsbTilt;
    s.whammy = p[44];
    s.tilt = p[45];
    s.x = p[1]; s.y = p[2];
    return true;
}
inline float whammyAmount(uint8_t bar, float stick, int deadzonePercent, int gainPercent) {
    const float input = std::max(bar / 255.f, std::clamp(stick, 0.f, 1.f));
    const float deadzone = std::clamp(deadzonePercent, 0, 50) / 100.f;
    const float gain = std::clamp(gainPercent, 50, 150) / 100.f;
    return std::clamp((input - deadzone) / (1.f - deadzone) * gain, 0.f, 1.f);
}
struct Edges {
    uint32_t last = 0;
    int held = 0;
    bool raised = false, armed = false;
    TiltSource source = NoTilt;
    int lastThreshold = 0;
    struct Event { uint32_t pressed; int held, newFrets; bool strummed, tilted; int normal, solo; };
    Event update(State s, const uint32_t* map, bool guitar, int tiltThreshold = 200) {
        const int threshold = tiltThreshold ? std::clamp(tiltThreshold, 20, 250) : 0;
        if (!guitar || source != s.tiltSource || lastThreshold != threshold) armed = raised = false;
        source = guitar ? s.tiltSource : NoTilt;
        lastThreshold = threshold;
        bool tilted = false;
        if (source != NoTilt && threshold) {
            if (s.tilt <= tiltRelease(threshold)) { armed = true; raised = false; }
            else if (armed && s.tilt >= threshold) { tilted = raised = true; armed = false; }
        }
        // Tilt is a gameplay gesture. Never turn it into a menu touchpad press.
        uint32_t pressed = s.buttons & ~last;
        int now = lanes(s.buttons, map);
        int solo = lanes(fretButtons(s.solo), map) & now;
        int normal = (now & ~solo) | (lanes(fretButtons(s.normal), map) & now);
        Event e{pressed, now, now & ~held, (pressed & strum) != 0, tilted, normal, solo};
        last = s.buttons; held = now;
        return e;
    }
};
} // namespace riff
