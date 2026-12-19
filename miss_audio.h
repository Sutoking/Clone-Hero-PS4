#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace miss {
enum Mode { Auto, Pick, GuitarOnly, Off, ModeCount };
constexpr int defaultVolume = 25;
constexpr int rate = 48000;

// Treat a wrong strum, its missed note and a series of misses as one
// audible event. Scoring still processes each error independently.
struct Gate {
    double previous = -10., lastCue = -10., releaseAt = -10.;
    bool armed = true, queued = false;

    void error(double now) {
        if ((armed || now - previous >= .65) && now - lastCue >= .32) {
            queued = true;
            lastCue = now;
            releaseAt = now + .15;
        }
        previous = now;
        armed = false;
    }
    void hit() { armed = true; releaseAt = -10.; }
    bool takeCue() {
        bool fire = queued;
        queued = false;
        return fire;
    }
};

struct Action { int pickPercent; bool dip; };

inline Action dispatch(Gate& gate, double now, int mode, int volume, bool separateGuitar) {
    const bool fire = gate.takeCue();
    const bool pick = mode == Pick || (mode == Auto && !separateGuitar);
    const bool fade = separateGuitar && (mode == GuitarOnly || mode == Auto);
    return {fire && pick ? std::clamp(volume, 0, 100) : 0, fade && now < gate.releaseAt};
}

// Track names can contain "guitar" anywhere. Only the dedicated stem
// basename, including a possible flat-library prefix, identifies the part.
inline bool isGuitar(const std::string& path, const std::string& prefix) {
    auto file = path.substr(path.find_last_of("/\\") + 1);
    auto dot = file.find_last_of('.');
    return dot != std::string::npos && file.substr(0, dot) == prefix + "guitar";
}

// One gain per stereo frame. The maximum dip is 6 dB and the envelope
// always returns to unity, including when the guitarist recovers early.
struct GuitarGain {
    static constexpr int full = 2304;
    int level = 0;
    int step(bool dip) {
        level = std::clamp(level + (dip ? 4 : -1), 0, full);
        return 2 * full - level;
    }
    static int sample(int value, int gain) {
        return (value * 3 * gain) / (8 * full);
    }
};

// A short, damped string and a soft brush of filtered pick noise.
// Synthesize once before playback. Even at 100%, leave room in the mix.
struct PickSound {
    static constexpr int frames = rate * 65 / 1000;
    short pcm[frames]{};
    int cursor = frames, percent = 0;

    void init() {
        uint32_t state = 613;
        float filter = 0, phase = 0;
        for (int i = 0; i < frames; ++i) {
            const float t = float(i) / rate;
            state = state * 1664525u + 1013904223u;
            float noise = float(state >> 16) / 32768.f - 1.f;
            filter += .18f * (noise - filter);
            phase += 6.2831853f * (166.f + 34.f * std::exp(-t * 95)) / rate;
            float string = std::sin(phase) + .38f * std::sin(phase * 2.01f);
            float attack = std::min(1.f, t * 500);
            float end = std::min(1.f, (frames - 1 - i) / 384.f);
            float s = string * std::exp(-t * 70) + filter * 1.4f * std::exp(-t * 140);
            pcm[i] = short(std::clamp(s * attack * end * 6600.f, -10000.f, 10000.f));
        }
    }
    void start(int volume) {
        if (cursor < frames) return;
        percent = std::clamp(volume, 0, 100);
        cursor = percent ? 0 : frames;
    }
    void stop() { cursor = frames; }
    bool active() const { return cursor < frames; }
    void mix(short* stereo, int count) {
        for (int f = 0; f < count && active(); ++f) {
            const int sample = pcm[cursor++] * percent / 100;
            for (int channel = 0; channel < 2; ++channel) {
                auto& dst = stereo[2*f + channel];
                // Use the same-sign headroom so a loud song cannot clip.
                int space = sample > 0 ? 32767 - dst : 32768 + dst;
                dst = short(dst + sample * std::min(space, 10000) / 10000);
            }
        }
    }
};
} // namespace miss
