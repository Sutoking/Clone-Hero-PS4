// Verify settings on the actual mixer output, including a full 275 ms clip.
#include "../miss_audio.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace miss;

static int fixture(int, short* stereo, int frames) {
    for (int i = 0; i < frames; ++i) {
        stereo[2*i] = 3350;
        stereo[2*i+1] = -3350;
    }
    return frames;
}

static void variation(int pitch, int strength, bool preview) {
    static GuitarSound fx;
    assert(fx.init(2026, fixture));
    const int frames = rate * minCooldown / 1000;
    const int length = rate * 275 / 1000;
    const int level = preview ? 3350 : 1500;
    const int span = level * std::clamp(strength, 0, 10) / 100;
    const double speed = .01 * std::clamp(pitch, 0, 4);
    int shortest = frames, longest = 0, low = 32767, high = 0;
    std::vector<short> out(2 * frames);
    for (int i = 0; i < 64; ++i) {
        std::fill(out.begin(), out.end(), 0);
        fx.start(defaultVolume, preview, pitch, strength);
        fx.mix(out.data(), frames);
        assert(!fx.active() && out[0] == -out[1]);
        assert(out[0] >= level - span - 1 && out[0] <= level + span + 1);
        int count = frames;
        while (count && !out[2 * count - 2]) --count;
        // Allow for fractional resampling and accumulated float rounding.
        assert(count >= length / (1 + speed) - 4);
        assert(count <= length / (1 - speed) + 4);
        assert(count + 512 <= frames); // room for one block of jitter
        shortest = std::min(shortest, count);
        longest = std::max(longest, count);
        low = std::min(low, int(out[0]));
        high = std::max(high, int(out[0]));
    }
    if (speed == 0) assert(shortest == length && longest == length);
    else assert(shortest < length / (1 + .8 * speed) && longest > length / (1 - .8 * speed));
    if (!span) assert(low == high);
    else assert(low < level - .8 * span && high > level + .8 * span);
}

int main() {
    for (int percent = -1; percent <= 101; ++percent) {
        const int bounded = std::clamp(percent, 0, 100);
        assert(std::abs(cheerGain(percent) - .26f * bounded / 100.f) < 1e-6f);
        GuitarGain gain;
        int prev = 2 * GuitarGain::full;
        for (int f = 0; f < 576; ++f) {
            int next = gain.step(true, percent);
            assert(next >= 0 && next <= prev);
            prev = next;
        }
        assert(std::abs(GuitarGain::sample(24000, prev) - 180 * (100 - bounded)) <= 2);
        for (int f = 0; f < 2304; ++f) {
            int next = gain.step(false, percent);
            assert(next >= prev && next <= 2 * GuitarGain::full);
            prev = next;
        }
        assert(prev == 2 * GuitarGain::full);
    }
    for (bool preview : {false, true}) {
        variation(0, 0, preview);
        variation(2, 6, preview);
        variation(4, 0, preview);
        variation(0, 10, preview);
        variation(9, 15, preview);
        variation(-1, -1, preview);
    }
    puts("PASS   crowd volume, stem depth, independent pitch and strength ranges, preview and cooldown");
}
