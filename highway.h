#pragma once
#include "game.h"

// One camera for every moving element, with a compressed depth range so
// players can still read consecutive notes at the far end of the highway.
namespace highway {
constexpr int hit = 935, farY = 252, top = 204, bottom = 840;
constexpr int fadeHeight = 102;
constexpr float slope = float(bottom - top) / (hit - farY);

inline double travelTime(int difficulty, int speed) {
    constexpr double base[] = {1.50, 1.32, 1.16, 1.04};
    return base[std::clamp(difficulty, 0, 3)] * 125 / std::clamp(speed, 75, 150);
}

inline double project(double secondsAhead, double duration) {
    double u = std::clamp(secondsAhead / duration, -.35, 1.);
    return (1. - u) / (1. + .15 * u);
}

inline float width(double p) { return float(top + (bottom - top) * p); }
inline float y(double p) { return float(farY + (hit - farY) * p); }
inline float offset(int lane, double p) { return (lane - 2) * width(p) / 5.f; }

inline int alpha(int row, int length = fadeHeight) {
    double t = std::clamp(double(row - farY) / length, 0., 1.);
    return int(256 * t * t * (3. - 2. * t) + .5);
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
