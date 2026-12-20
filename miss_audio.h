#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace miss {
enum Mode { Auto, EffectOnly, GuitarOnly, Off, ModeCount };
constexpr int defaultVolume = 65, rate = 48000;
constexpr int minCooldown = 300, defaultCooldown = 500, maxCooldown = 1000;

// Only a cue that actually fires moves the deadline. Errors in the gap
// neither extend it nor queue a delayed sound. The score counts every error.
struct Gate {
    int cooldownMs = defaultCooldown;
    double nextCue = -10., releaseAt = -10.;
    bool queued = false;

    void clear() {
        nextCue = releaseAt = -10.;
        queued = false;
    }
    void error(double now) {
        if (now + 1e-8 < nextCue) return;
        nextCue = now + .001 * std::clamp(cooldownMs, minCooldown, maxCooldown);
        queued = true;
        releaseAt = now + .15;
    }
    void hit() { releaseAt = -10.; }
    bool takeCue() {
        bool fire = queued;
        queued = false;
        return fire;
    }
};

struct Action { int volume; bool dip; };

inline Action dispatch(Gate& gate, double now, int mode, int volume, bool separateGuitar) {
    const bool fire = gate.takeCue();
    const bool sound = mode == EffectOnly || mode == Auto;
    const bool fade = separateGuitar && (mode == GuitarOnly || mode == Auto);
    return {fire && sound ? std::clamp(volume, 0, 100) : 0, fade && now < gate.releaseAt};
}

// Track names can contain "guitar" anywhere. Only the dedicated stem
// basename, including a possible flat-library prefix, identifies the part.
inline bool isGuitar(const std::string& path, const std::string& prefix) {
    auto file = path.substr(path.find_last_of("/\\") + 1);
    auto dot = file.find_last_of('.');
    return dot != std::string::npos && file.substr(0, dot) == prefix + "guitar";
}

// The R5 crowd mix at 100%. Affects both previews and song endings.
inline float cheerGain(int volume) {
    return .26f * (std::clamp(volume, 0, 100) / 100.f);
}

// One gain per stereo frame. Keep the 12 ms attack and 48 ms recovery
// independent of depth. The default 50% dip matches R5 sample for sample.
struct GuitarGain {
    static constexpr int full = 2304;
    int level = 0;
    int step(bool dip, int reduction = 50) {
        level = std::clamp(level + (dip ? 4 : -1), 0, full);
        return 2 * full - (level * std::clamp(reduction, 0, 100) + 25) / 50;
    }
    static int sample(int value, int gain) {
        return (value * 3 * gain) / (8 * full);
    }
};

// Six original electric guitar articulations. The second string starts a
// few ms behind the first, as a pick would cross the pair. Pitch motion is
// specified in cents. It settles between frets or slips away from a fifth.
struct Articulation {
    int lengthMs;
    float hz, bendCents, slideStart, slideEnd;
    float secondHz, secondBend, secondLevel, delay;
    float pluck, pickup, drive;
};

constexpr Articulation voices[] = {
    // ms     Hz   bend   slide range       second string           pickup and amp
    { 216, 110.00f, -144, .013f,.150f, 164.81f, -42,.42f,.012f, .18f,.23f,2.4f }, // sagging fifth
    { 194, 196.00f,   72, .008f,.102f, 146.83f,   0,.32f,.009f, .12f,.18f,1.9f }, // bent fourth
    { 232, 146.83f, -238, .023f,.139f,   0,       0,  0,   0,    .14f,.16f,2.9f }, // fret slip
    { 207, 123.47f,  -48, .018f,.100f, 185.00f,-122,.55f,.017f, .20f,.15f,2.2f }, // low rake
    { 225, 164.81f,  116, .010f,.140f, 246.94f,  47,.29f,.007f, .09f,.22f,2.1f }, // sharp bend
    { 190,  98.00f,  -84, .012f,.086f, 196.00f, -37,.46f,.014f, .13f,.12f,2.7f }  // loose octave
};
constexpr int voiceCount = int(sizeof(voices) / sizeof(voices[0]));

class GuitarSound {
    // At the slowest playback rate, a 275 ms clip ends before the
    // 300 ms minimum cooldown, even with one audio block of jitter.
    static constexpr int capacity = rate * 275 / 1000;
    static constexpr float pi = 3.14159265f;
    struct Clip {
        short pcm[2 * (capacity + 1)]{}; // interleaved stereo plus a silent frame
        int size = 0;
        float rms = 1, peak = 0;
    };
    Clip clips[voiceCount];
    int order[voiceCount]{}, remaining = 0, current = -1;
    uint32_t rng = 1;
    float cursor = 0, step = 1, gain = 0;
    float musicPower = 0;

    uint32_t random() {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    }
    float variation() { return float(random() & 65535u) / 32767.5f - 1.f; }
    int choose() {
        if (remaining == 0) {
            for (int i = 0; i < voiceCount; ++i) order[i] = i;
            for (int i = voiceCount - 1; i > 0; --i)
                std::swap(order[i], order[random() % (i + 1)]);
            if (order[voiceCount - 1] == current)
                std::swap(order[voiceCount - 1], order[0]);
            remaining = voiceCount;
        }
        return order[--remaining];
    }

    // Render the vibrating string as damped partials. The pluck and magnetic
    // pickup positions suppress different harmonics. The upper partials
    // decay faster and are slightly stretched by string stiffness.
    static void string(float* wave, int count, const Articulation& a, bool second) {
        const float hz = second ? a.secondHz : a.hz;
        if (hz <= 0) return;
        const int delay = second ? int(a.delay * rate) : 0;
        const float cents = second ? a.secondBend : a.bendCents;
        const float velocity = second ? a.secondLevel : 1.f;
        const float pluck = a.pluck + (second ? .037f : 0);
        constexpr int harmonics = 20;
        float amplitude[harmonics], decay[harmonics], stretch[harmonics];
        for (int h = 0; h < harmonics; ++h) {
            const float k = h + 1.f;
            amplitude[h] = velocity * std::sin(pi * k * pluck) *
                           std::sin(pi * k * a.pickup) / std::pow(k, .96f);
            stretch[h] = k * std::sqrt(1 + .000075f * k*k);
            decay[h] = std::exp(-(7.f + .038f*k*k) / rate);
        }
        float phase = 0;
        for (int i = delay; i < count; ++i) {
            const float t = float(i - delay) / rate;
            const float u = std::clamp((t - a.slideStart) / (a.slideEnd - a.slideStart), 0.f, 1.f);
            const float offset = cents * u*u*(3 - 2*u) + 25 * std::exp(-t * 75)
                               + 7 * std::sin(2*pi*5.7f*t);
            phase += (2*pi*hz / rate) * std::exp2(offset / 1200);
            float v = 0;
            for (int h = 0; h < harmonics; ++h) {
                v += amplitude[h] * std::cos(phase * stretch[h]);
                amplitude[h] *= decay[h];
            }
            wave[i] += v * std::min(1.f, t * 360);
        }
    }
    static void render(Clip& out, const Articulation& a, float* wave) {
        out.size = std::min(capacity, rate * a.lengthMs / 1000);
        std::fill(wave, wave + out.size, 0.f);
        string(wave, out.size, a, false);
        string(wave, out.size, a, true);
        // Roll off low rumble before overdrive, then shape the amp output
        // with a midrange lift and two speaker low-pass stages.
        float low = 0, mid = 0, high = 0, cab = 0, cab2 = 0, peak = 1e-6f;
        for (int i = 0; i < out.size; ++i) {
            low += .016f * (wave[i] - low);
            const float driven = std::tanh((wave[i] - low) * a.drive * 1.85f);
            mid += .115f * (driven - mid);
            high += .32f * (driven - high);
            cab += .46f * (driven + 1.25f * (high - mid) - cab);
            cab2 += .46f * (cab - cab2);
            const float release = std::min(1.f, float(out.size - 1 - i) / (rate * .095f));
            wave[i] = cab2 * release * release * (3 - 2 * release);
            peak = std::max(peak, std::abs(wave[i]));
        }
        for (int i = 0; i < out.size; ++i)
            out.pcm[2*i] = out.pcm[2*i+1] = short(wave[i] * (28000.f / peak));
    }

    static bool measure(Clip& clip) {
        constexpr int reference = rate / 10;
        if (clip.size < reference || clip.size > capacity) return false;
        double sum = 0;
        int peak = 0;
        for (int i = 0; i < 2 * clip.size; ++i) {
            int sample = clip.pcm[i];
            peak = std::max(peak, std::abs(sample));
            if (i < 2 * reference) sum += double(sample) * sample;
        }
        clip.pcm[2*clip.size] = clip.pcm[2*clip.size+1] = 0;
        clip.rms = float(std::sqrt(sum / (2 * reference)));
        clip.peak = float(peak);
        return clip.rms >= 1.f;
    }

public:
    // Load a complete set before starting the audio thread. A partial
    // bank must never mix recorded hits with synthesized ones.
    using Loader = int (*)(int index, short* stereo, int maxFrames);
    bool init(uint32_t seed, Loader load = nullptr) {
        rng = seed ? seed : 1;
        remaining = 0;
        current = -1;
        stop();
        if (load) {
            int v = 0;
            for (; v < voiceCount; ++v) {
                clips[v].size = load(v, clips[v].pcm, capacity);
                if (!measure(clips[v])) break;
            }
            if (v == voiceCount) return true;
        }
        float wave[capacity];
        for (int v = 0; v < voiceCount; ++v) {
            render(clips[v], voices[v], wave);
            measure(clips[v]);
        }
        return false;
    }
    void stop() { cursor = capacity; musicPower = 0; }
    bool active() const { return current >= 0 && cursor < clips[current].size; }
    int voice() const { return current; }

    // Meter the unmodified stereo mix, excluding our cue. Freeze gain at the
    // onset to keep the bend natural when a drum hits during playback.
    void observe(const short* stereo, int frames) {
        if (frames <= 0) return;
        int64_t sum = 0;
        for (int i = 0; i < frames * 2; ++i) sum += int(stereo[i]) * int(stereo[i]);
        const float power = float(sum) / (2 * frames);
        const float tau = power > musicPower ? .060f : .30f;
        musicPower += (power - musicPower) * (frames / (rate * tau + frames));
    }
    void start(int volume, bool preview = false, int pitch = 2, int strength = 6) {
        if (volume <= 0 || active()) return;
        current = choose();
        cursor = 0;
        // Small variations in tuning, duration and picking strength.
        step = 1 + .01f * std::clamp(pitch, 0, 4) * variation();
        const float level = preview ? 3350.f :
            std::clamp(1150.f + .53f * std::sqrt(musicPower), 1500.f, 5750.f);
        const float target = level * (std::min(volume, 100) / float(defaultVolume))
                             * (1 + .01f * std::clamp(strength, 0, 10) * variation());
        gain = std::min(target / clips[current].rms, 19500.f / clips[current].peak);
    }
    void mix(short* stereo, int frames) {
        if (!active()) return;
        const auto& src = clips[current];
        const float peak = src.peak * gain;
        for (int f = 0; f < frames && cursor < src.size; ++f, cursor += step) {
            const int i = int(cursor);
            // Reduce only the cue where it would exhaust available headroom.
            for (int side = 0; side < 2; ++side) {
                const int j = 2*i + side;
                const float sample = gain * (src.pcm[j] + (cursor-i) * (src.pcm[j+2] - src.pcm[j]));
                auto& dst = stereo[2*f + side];
                const int room = sample > 0 ? 32767 - dst : 32768 + dst;
                const float add = sample * std::min(1.f, room / peak);
                dst = short(std::clamp(int(dst) + int(add), -32768, 32767));
            }
        }
    }
};
} // namespace miss
