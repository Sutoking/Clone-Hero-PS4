#pragma once
#include "game.h"
#include <cstring>

// Perspective comes from the lane width. Depth is linear in song time so
// equal subdivisions stay equally spaced all the way through the receptors.
namespace highway {
constexpr int hit = 935, farY = 252, top = 204, bottom = 840;
constexpr int fadeHeight = 100, maxFade = 150;
inline float gemScale(int percent) { return std::clamp(percent, 80, 120) / 100.f; }
inline int surfaceAlpha(int theme, int percent) {
    return theme == 5 ? 0 : (256 * std::clamp(percent, 0, 100) + 50) / 100;
}
constexpr double flameDuration = .21;
inline bool showFlame(bool enabled, double age) {
    return enabled && age >= 0 && age <= flameDuration;
}
constexpr float slope = float(bottom - top) / (hit - farY);

inline double travelTime(int difficulty, int speed) {
    constexpr double base[] = {1.50, 1.32, 1.16, 1.04};
    return base[std::clamp(difficulty, 0, 3)] * 125 / std::clamp(speed, 75, 150);
}

inline double project(double secondsAhead, double duration) {
    return 1. - std::clamp(secondsAhead / duration, -.35, 1.);
}

inline float width(double p) { return float(top + (bottom - top) * p); }
inline float y(double p) { return float(farY + (hit - farY) * p); }
inline float offset(int lane, double p) { return (lane - 2) * width(p) / 5.f; }

inline int alpha(int row, int length = fadeHeight) {
    if (row < farY) return 0;
    if (length <= 0) return 256;
    double t = std::min(1., double(row - farY) / std::min(length, maxFade));
    return int(256 * t * t * (3. - 2. * t) + .5);
}

// Keep the road cache in premultiplied ARGB. The deck can be transparent
// while the rail, divider and string layers retain their own coverage.
inline uint32_t mixLayer(uint32_t under, uint32_t over, int amount) {
    const unsigned a = std::clamp(amount, 0, 256);
    constexpr uint32_t mask = 0x00ff00ffu;
    auto pair = [a](uint32_t u, uint32_t v) {
        return (((u & mask)*(256-a) + (v & mask)*a + 0x00800080u) >> 8) & mask;
    };
    return pair(under, over) | (pair(under >> 8, over >> 8) << 8);
}

inline uint32_t composite(uint32_t layer, uint32_t bg) {
    unsigned a = layer >> 24;
    if (a == 255) return layer;
    if (a == 0) return bg;
    constexpr unsigned mask = 0x00ff00ffu;
    unsigned k = 255 - a;
    auto pair = [k](unsigned v) {
        unsigned t = (v & mask) * k + 0x00800080u;
        return ((t + ((t >> 8) & mask)) >> 8) & mask;
    };
    return 0xff000000u | (layer + pair(bg) + (pair((bg >> 8) & 255u) << 8));
}

// The same pass draws the static image or whichever video frame is ready.
// The default opaque deck and rails use a single copy below the fade.
inline void composeStage(uint32_t* dst, const uint32_t* layer, const uint32_t* bg,
                         int w, int h, bool opaqueDeck, int fadePixels) {
    std::memcpy(dst, bg, size_t(farY) * w * 4);
    for (int row = farY; row < h; ++row) {
        const double p = double(row - farY) / (hit - farY);
        const int span = top + int((bottom - top) * p);
        const int rail = std::max(10, int(9 + 22 * p));
        const int left = (w - span) / 2 - rail, right = left + span + 2 * rail;
        const int glow = std::max(4, int(5 + 8 * p));
        const int start = left - glow, end = right + glow;
        const size_t i = size_t(row) * w;
        std::memcpy(dst+i, bg+i, start*4);
        auto blend = [&](int x0, int x1) {
            for (int x = x0; x < x1; ++x) dst[i+x] = composite(layer[i+x], bg[i+x]);
        };
        if (opaqueDeck && row >= farY + fadePixels) {
            blend(start, left);
            std::memcpy(dst+i+left, layer+i+left, (right-left)*4);
            blend(right, end);
        } else {
            blend(start, end);
        }
        std::memcpy(dst+i+end, bg+i+end, (w-end)*4);
    }
}

// Keep half-beats at their absolute beat indices across tempo changes.
// A beat on a change belongs to the new segment only.
template<typename Draw>
void beats(const Chart& chart, double from, double until, Draw draw) {
    auto span = [&](const BeatSegment& seg, double start, double stop) {
        if (stop <= start || !(seg.bpm > 0 && seg.bpm <= 6000)) return;
        const double half = 30. / seg.bpm;
        int b = int(std::ceil(2 * seg.beat + (start - seg.time) / half - 1e-8));
        for (;; ++b) {
            double at = seg.time + (b - 2 * seg.beat) * half;
            if (at >= stop - 1e-8) break;
            draw(at, b);
        }
    };
    const auto& map = chart.tempos;
    if (map.empty()) {
        span({0, 0, chart.bpm > 0 ? chart.bpm : 120}, from, until);
        return;
    }
    auto next = std::upper_bound(map.begin(), map.end(), from,
        [](double time, const BeatSegment& s) { return time < s.time; });
    if (next != map.begin()) --next;
    while (next != map.end() && from < until) {
        auto current = next++;
        double end = next == map.end() ? until : std::min(until, next->time);
        span(*current, from, end);
        from = end;
    }
}
} // namespace highway
