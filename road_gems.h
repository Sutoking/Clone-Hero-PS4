#pragma once
#include "highway.h"

// Project two symmetric pairs of points and side spurs. Subpixel span
// coverage keeps the star outline sharp even at the strike line.
static void drawStarPowerWingsAA(uint32_t* fb, float cx, float cy, float rx, float ry,
                                 uint32_t body, uint32_t outline) {
    auto shape = [&](float a, float b, uint32_t color) {
        for (int y = std::max(0, int(cy - 1.45f*b)); y < std::min(H, int(cy + 1.45f*b + 1)); ++y) {
            float z = std::abs(y + .5f - cy) / b;
            if (z > 1.45f) continue;
            float edge = z < .63f ? 1.36f - .86f*z : .82f - .19f*(z-.63f);
            float hole = std::max(0.f, (z - .82f) * 1.05f);
            for (int side : {-1, 1}) {
                float l = cx + (side < 0 ? -edge : hole) * a;
                float r = cx + (side < 0 ? -hole : edge) * a;
                for (int x = int(l); x < r; ++x)
                    blendPx(fb, x, y, color, int(256 * (std::min(x+1.f, r) - std::max(float(x), l))));
            }
        }
    };
    shape(rx, ry, outline);
    shape(rx * .87f, ry * .87f, body);
}

// Evaluate the projected cross section of each level of the gem directly at
// pixel centres. Width and lateral displacement vary with depth even within
// one gem. Separating height from depth keeps the top of the cylinder level.
static void drawRoadGem(uint32_t* fb, int lane, double p, uint32_t laneColor,
                        bool hopo, bool tap, bool star, bool missed, int sizePercent = 100) {
    using namespace highway;
    const float cx = W * .5f + offset(lane, p), cy = y(p);
    const float size = gemScale(sizePercent);
    const float scale = width(p) / bottom * size;
    // Grow both radii linearly, retaining R2's far and near silhouettes.
    const float rx = 64.f * scale;
    constexpr float farScale = float(top) / bottom;
    constexpr float farRadius = 64.f * farScale * (.245f + .175f * farScale);
    const float ry = (farRadius + float(p) * (64.f * .42f - farRadius)) * size;
    const float lean = (lane - 2) * slope / 5.f;
    const uint32_t ink = C(8, 11, 20), white = C(250, 254, 255);
    const uint32_t body = missed ? C(76, 80, 92) : laneColor;
    const uint32_t light = missed ? C(124, 128, 138) : lerpCol(body, white, 156);
    const uint32_t rim = missed ? C(91, 96, 106) : star ? C(141, 238, 255) : C(191, 205, 220);
    const uint32_t cap = missed ? C(90, 94, 102) : white;
    if (star && !missed)
        drawStarPowerWingsAA(fb, cx, cy, rx, ry, body, C(160, 243, 255));

    // Each layer has a rear highlight and a darker front bevel. Filter the
    // perimeter along both axes so subpixel motion never snaps to a sprite.
    auto layer = [&](float radius, float elevation, uint32_t rear, uint32_t front) {
        const float center = cy - elevation * scale;
        const float a = rx * radius, b = ry * radius;
        const int first = std::max(0, int(std::floor(center - b - .5f)));
        const int last = std::min(H - 1, int(std::ceil(center + b + .5f)));
        for (int row = first; row <= last; ++row) {
            float z = row + .5f - center;
            float v = z / b;
            float axial = std::clamp(b + .5f - std::abs(z), 0.f, 1.f);
            if (axial <= 0) continue;
            float local = a + slope * z * radius * (64.f / bottom) * size;
            float edge = std::max(0.f, std::abs(z) - .5f * (1.f - axial)) / b;
            float extent = local * std::sqrt(std::max(0.f, 1.f - edge * edge));
            float x = cx + z * lean;
            float left = x - extent, right = x + extent;
            uint32_t color = lerpCol(rear, front, int(128 * (1 + v)));
            int lo = std::max(0, int(std::floor(left))), hi = std::min(W, int(std::ceil(right)));
            auto* dst = fb + size_t(row) * W;
            if (lo >= hi) continue;
            if (hi == lo + 1) {
                dst[lo] = lerpCol(dst[lo], color, int(256 * (right-left) * axial));
                continue;
            }
            dst[lo] = lerpCol(dst[lo], color, int(256 * (lo + 1 - left) * axial));
            dst[hi-1] = lerpCol(dst[hi-1], color, int(256 * (right - hi + 1) * axial));
            if (axial >= 1) std::fill(dst + lo + 1, dst + hi - 1, color);
            else for (int i = lo + 1; i < hi - 1; ++i)
                dst[i] = lerpCol(dst[i], color, int(axial * 256));
        }
    };
    layer(1.03f, -9, ink, ink);
    layer(1.00f, -6, rim, lerpCol(ink, rim, 125));
    layer(.995f, -3, ink, ink);
    layer(.965f, 0, body, lerpCol(ink, body, 116));
    layer(.94f, 5, light, body);
    layer(.865f, 6, lerpCol(body, light, 85), body);
    layer(.61f, 7, ink, lerpCol(ink, body, 75));
    if (tap) {
        layer(.55f, 8, cap, rim);
        layer(.335f, 8, ink, body);
    } else if (hopo) {
        layer(.54f, 9, cap, missed ? rim : C(211, 233, 255));
    } else {
        layer(.48f, 8, lerpCol(body, ink, 58), body);
        layer(.235f, 9, cap, rim);
    }
}

// Composite all moving layers against the unmodified stage at the far end.
// Capturing a narrow strip also works for a different background every frame.
struct HighwayFade {
    static constexpr int x0 = W / 2 - 200, w = 400, y0 = highway::farY - 20;
    uint32_t saved[highway::maxFade + 20][w];
    int length = highway::fadeHeight;
    void begin(const uint32_t* fb, int pixels = highway::fadeHeight) {
        length = std::clamp(pixels, 0, highway::maxFade);
        for (int i = 0; i < length + 20; ++i)
            memcpy(saved[i], fb + (y0 + i) * W + x0, sizeof(saved[i]));
    }
    void finish(uint32_t* fb) {
        for (int i = 0; i < length + 20; ++i) {
            int a = highway::alpha(y0 + i, length);
            uint32_t* dst = fb + (y0 + i) * W + x0;
            for (int x = 0; x < w; ++x) dst[x] = lerpCol(saved[i][x], dst[x], a);
        }
    }
};
