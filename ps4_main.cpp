// ============================================================================
// PS4 (OpenOrbis) Guitar Hero: Overdrive - 1920x1080P 60FPS Clone Hero Edition
// Modeled after Clone Hero 1080p60 UI & Gameplay (rWa7DXocU7E):
//   - Locked 60 FPS Software Rasterizer: CPU-Cached RAM Backbuffer + Pre-Baked
//     1080p Stage Templates + 1D Scanline-Span AA Ellipses + Pre-Baked Star LUTs
//     (Eliminates all uncached video-memory reads & per-pixel trig/polygon loops)
//   - 3D Elliptical Fret Receptors with Dark Center Pistons & Hit Flame Plumes
//   - 3D Beveled Strum Gems (Black Collar + White Cap), HOPO White Domes,
//     & Cyan-Outlined Star Power Star Gems
//   - Iconic Clone Hero Gunmetal Score Box (Comma-Formatted Score, Top Indigo
//     Song Progress Bar, Bottom Star Power Bar, Overlapping 5-Pointed Gold
//     Star Rating Emblem, & Attached 4-Digit Amber Combo Odometer)
//   - Interactive Tracklist, Difficulty Selector (Easy/Medium/Hard/Expert),
//     & OPTIONS Pause Menu with Section/Chapter Jump
// ============================================================================
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include <time.h>
extern "C" int nanosleep(const struct timespec*, struct timespec*);
#include <pthread.h>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>
#include <set>
#include <algorithm>
#include <dirent.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#include <orbis/UserService.h>
#include <orbis/Pad.h>
#include "riff_input.h"
#include <orbis/AudioOut.h>
extern "C" int sceSystemServiceHideSplashScreen(void);
extern "C" int sceSystemServiceLoadExec(const char* path, char* const argv[]);
#include "game.h"
#include "midi.h"
#include "font8x16.h"
#include "font_hd.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "mp4_player.h"
#include "ps4_audio_decoder.h"
#include "miss_wav.h"
#include "bridge_store.h"
#include "rhythmverse_store.h"
#include "mylivewallpapers_store.h"

// CRITICAL FOR 1080P MP4 & MULTI-STEM OPUS DECODING ON PS4 ORBIS OS:
// Unlock unlimited dynamic libc.prx heap growth (default PS4 libc heap is capped at 64MB!)
extern "C" {
    unsigned int sceLibcHeapExtendedAlloc = 1;
    size_t sceLibcHeapSize = (size_t)-1;
}

static const int W = 1920, H = 1080, RATE = 48000, GRAIN = 512;
// Start the first decoded sample on a whole audio block, like calibration.
// Rounding 2s down to the next mixer boundary previously added 256 samples.
static constexpr int64_t leadFrames=((2*RATE+GRAIN-1)/GRAIN)*GRAIN;

#ifndef ORBIS_PAD_BUTTON_OPTIONS
#define ORBIS_PAD_BUTTON_OPTIONS 0x00000008
#endif
#ifndef ORBIS_PAD_BUTTON_R2
#define ORBIS_PAD_BUTTON_R2 0x00000200
#endif

// ---------------------------------------------------------------- Video & 1080p60 Fast Cached Rasterizer
static int g_video;
static OrbisKernelEqueue g_flipQ;
static uint32_t* g_fb[2] = {nullptr, nullptr};
// Fast CPU L1/L2-cached backbuffer & pre-baked 1080p stage templates (0=Normal, 1=StarPower, 2=Overstrum)
// Drawing into CPU-cached RAM avoids expensive uncached GPU memory reads during alpha blending!
static uint32_t* g_workFb = nullptr;
static uint32_t* g_stageCacheFb[3] = {nullptr, nullptr, nullptr};
static int g_cur = 0, g_frameId = 1;

static bool videoInit() {
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (g_video < 0) return false;
    if (sceKernelCreateEqueue(&g_flipQ, "hero flip queue") < 0) return false;
    sceVideoOutAddFlipEvent(g_flipQ, g_video, 0);
    size_t fbBytes = (size_t)W * H * 4;
    size_t total = ((2 * fbBytes + 0x1FFFFF) / 0x200000) * 0x200000;
    off_t off = 0; void* mem = nullptr;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), total, 0x200000, 3, &off) < 0) return false;
    if (sceKernelMapDirectMemory(&mem, total, 0x33, 0, off, 0x200000) < 0) return false;
    g_fb[0] = (uint32_t*)mem;
    g_fb[1] = (uint32_t*)((char*)mem + fbBytes);

    // Allocate CPU-cached working backbuffer & 3 static stage caches via DirectMemory/mmap (saves 33.2MB of libc heap!)
    g_workFb = Mp4VideoPlayer::allocFrame1080p();
    for (int i = 0; i < 3; i++) {
        g_stageCacheFb[i] = Mp4VideoPlayer::allocFrame1080p();
    }
    if (!g_workFb || !g_stageCacheFb[0] || !g_stageCacheFb[1] || !g_stageCacheFb[2]) return false;

    OrbisVideoOutBufferAttribute attr;
    // CRITICAL: tilingMode must be 1 (TILED) as required by PS4 Orbis OS Display Compositor!
    // (tilingMode 0 causes a scrambled 'graphics mess' artifact on scanout)
    // 0x80000000 = ORBIS_VIDEO_OUT_PIXEL_FORMAT_A8R8G8B8_SRGB, 1 = TILED, 0 = 16:9
    sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, W, H, W);
    if (sceVideoOutRegisterBuffers(g_video, 0, (void**)g_fb, 2, &attr) != 0) return false;
    sceVideoOutSetFlipRate(g_video, 0); // 0 = Full 60 Hz VSync

    // Clear framebuffers to solid black
    memset(g_fb[0], 0, fbBytes);
    memset(g_fb[1], 0, fbBytes);
    memset(g_workFb, 0, fbBytes);
    return true;
}

static void flip() {
    // Single burst write from CPU-cached RAM to Write-Combined GPU memory
    memcpy(g_fb[g_cur], g_workFb, (size_t)W * H * 4);
    asm volatile("sfence" ::: "memory"); // Flush CPU Write-Combining write buffers to GDDR5
    sceVideoOutSubmitFlip(g_video, g_cur, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_frameId);
    for (;;) {
        OrbisVideoOutFlipStatus st;
        sceVideoOutGetFlipStatus(g_video, &st);
        if (st.flipArg == g_frameId) break;
        OrbisKernelEvent evt; int cnt = 0;
        unsigned int timeoutUs = 25000; // 25ms timeout pointer
        if (sceKernelWaitEqueue(g_flipQ, &evt, 1, &cnt, &timeoutUs) != 0) {
            if (sceVideoOutGetFlipStatus(g_video, &st) == 0 && st.flipArg >= g_frameId) break;
            break; // Safe timeout fallback if hardware drops event
        }
    }
    g_frameId++; g_cur ^= 1;

    // CRITICAL: Dismiss PS4 OS startup loading / blue splash screen so rendered frame is displayed!
    static bool s_splashHidden = false;
    if (!s_splashHidden) {
        sceSystemServiceHideSplashScreen();
        s_splashHidden = true;
    }
}

static inline uint32_t C(int r, int g, int b) {
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline uint32_t lerpCol(uint32_t c0, uint32_t c1, int t256) {
    if (t256 <= 0) return c0;
    if (t256 >= 256) return c1;
    uint32_t rb0 = c0 & 0x00FF00FFu;
    uint32_t g0  = c0 & 0x0000FF00u;
    uint32_t rb1 = c1 & 0x00FF00FFu;
    uint32_t g1  = c1 & 0x0000FF00u;
    uint32_t rb = rb0 + (((rb1 - rb0) * (uint32_t)t256) >> 8);
    uint32_t g  = g0  + (((g1  - g0)  * (uint32_t)t256) >> 8);
    return 0xFF000000u | (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
}

static inline void blendPx(uint32_t* fb, int x, int y, uint32_t col, int alpha256) {
    if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H || alpha256 <= 0) return;
    uint32_t& dst = fb[(size_t)y * W + x];
    if (alpha256 >= 255) { dst = col; return; }
    dst = lerpCol(dst, col, alpha256);
}

static void rect(uint32_t* fb, int x, int y, int w, int h, uint32_t c) {
    int x0 = std::max(0, x), y0 = std::max(0, y);
    int x1 = std::min(W, x + w), y1 = std::min(H, y + h);
    if (x0 >= x1 || y0 >= y1) return;
    for (int py = y0; py < y1; py++) {
        uint32_t* row = fb + (size_t)py * W;
        for (int px = x0; px < x1; px++) row[px] = c;
    }
}

static void rectAlpha(uint32_t* fb, int x, int y, int w, int h, uint32_t c, int alpha256) {
    if (alpha256 <= 0) return;
    if (alpha256 >= 255) { rect(fb, x, y, w, h, c); return; }
    int x0 = std::max(0, x), y0 = std::max(0, y);
    int x1 = std::min(W, x + w), y1 = std::min(H, y + h);
    if (x0 >= x1 || y0 >= y1) return;
    for (int py = y0; py < y1; py++) {
        uint32_t* row = fb + (size_t)py * W;
        for (int px = x0; px < x1; px++) {
            row[px] = lerpCol(row[px], c, alpha256);
        }
    }
}

static void gradRectV(uint32_t* fb, int x, int y, int w, int h, uint32_t topCol, uint32_t botCol) {
    if (h <= 0 || w <= 0) return;
    int x0 = std::max(0, x), x1 = std::min(W, x + w);
    int y0 = std::max(0, y), y1 = std::min(H, y + h);
    for (int py = y0; py < y1; py++) {
        int t = ((py - y) * 256) / std::max(1, h - 1);
        uint32_t c = lerpCol(topCol, botCol, t);
        uint32_t* row = fb + (size_t)py * W;
        for (int px = x0; px < x1; px++) row[px] = c;
    }
}

// ============================================================================
// MACOS 26 / 27 "LIQUID GLASS" SPATIAL UI RASTERIZER PRIMITIVES (1080P60)
// ============================================================================
// Renders true see-through rounded glass cards, capsules, specular top sheens,
// and colorful iridescent borders over the live 1080p60 background video.
static void drawLiquidGlassBox(uint32_t* fb, int x, int y, int w, int h, int rad, uint32_t arg7,
                               uint32_t arg8, uint32_t arg9, int arg10) {
    if (h <= 0 || w <= 0) return;
    int thick = (arg7 <= 32u) ? (int)arg7 : arg10;
    uint32_t fillCol = (arg7 <= 32u) ? arg8 : arg7;
    uint32_t borderCol = (arg7 <= 32u) ? arg9 : arg8;
    int glassAlpha256 = (arg7 <= 32u) ? arg10 : (int)arg9;
    rad = std::clamp(rad, 0, std::min(w / 2, h / 2));
    int y0 = std::max(0, y), y1 = std::min(H, y + h);
    int x0 = std::max(0, x), x1 = std::min(W, x + w);
    if (x0 >= x1 || y0 >= y1) return;

    bool isBrightSel = (((fillCol >> 16) & 0xFF) > 195 && ((fillCol >> 8) & 0xFF) > 195 && (fillCol & 0xFF) > 195);
    uint32_t topTint = isBrightSel
        ? C(255, 255, 255)
        : lerpCol(fillCol, borderCol, 36);
    uint32_t botTint = isBrightSel
        ? lerpCol(C(236, 244, 255), borderCol, 48)
        : lerpCol(fillCol, C(4, 8, 18), 72);

    float rF = (float)std::max(1, rad);
    float bThick = (float)std::max(1, thick);

    for (int py = y0; py < y1; py++) {
        int ly = py - y;
        int v256 = (ly * 256) / std::max(1, h - 1);
        uint32_t rowGlassCol = lerpCol(topTint, botTint, v256);

        // macOS 26/27 top glass specular sheen (top 36% of surface)
        int sheen256 = (!isBrightSel && ly < (h * 36) / 100)
            ? ((100 - (ly * 100) / std::max(1, (h * 36) / 100)) * 42) / 100
            : 0;
        if (sheen256 > 0) {
            rowGlassCol = lerpCol(rowGlassCol, C(255, 255, 255), sheen256);
        }

        // Specular rim catchlight (brighter white-infused top rim, saturated colorful bottom rim)
        uint32_t rowBorderCol = lerpCol(lerpCol(borderCol, C(255, 255, 255), 115), borderCol, v256);

        float dy = 0.0f;
        if (ly < rad) dy = (float)(rad - 1 - ly);
        else if (ly >= h - rad) dy = (float)(ly - (h - rad));

        uint32_t* row = fb + (size_t)py * W;

        if (dy == 0.0f) {
            if (ly < thick || ly >= h - thick) {
                for (int px = x0; px < x1; px++) {
                    row[px] = lerpCol(row[px], rowBorderCol, 238);
                }
            } else {
                int leftBrdEnd = std::min(x1, x + thick);
                int rightBrdStart = std::max(x0, x + w - thick);
                for (int px = x0; px < leftBrdEnd; px++) {
                    row[px] = lerpCol(row[px], rowBorderCol, 238);
                }
                int midStart = std::max(x0, leftBrdEnd);
                int midEnd   = std::min(x1, rightBrdStart);
                if (glassAlpha256 >= 254) {
                    for (int px = midStart; px < midEnd; px++) {
                        row[px] = rowGlassCol;
                    }
                } else {
                    for (int px = midStart; px < midEnd; px++) {
                        row[px] = lerpCol(row[px], rowGlassCol, glassAlpha256);
                    }
                }
                for (int px = std::max(midEnd, rightBrdStart); px < x1; px++) {
                    row[px] = lerpCol(row[px], rowBorderCol, 238);
                }
            }
        } else {
            float dy2 = dy * dy;
            int leftCornerEnd = std::min(x1, x + rad);
            int rightCornerStart = std::max(x0, x + w - rad);

            // Left rounded corner
            for (int px = x0; px < leftCornerEnd; px++) {
                float dx = (float)(rad - 1 - (px - x));
                float dist = std::sqrt(dx * dx + dy2);
                if (dist > rF + 0.6f) continue;
                float edgeAA = std::clamp(rF + 0.6f - dist, 0.0f, 1.0f);
                if (dist >= rF - bThick) {
                    row[px] = lerpCol(row[px], rowBorderCol, (int)(edgeAA * 242.0f));
                } else {
                    row[px] = lerpCol(row[px], rowGlassCol, (int)(edgeAA * (float)glassAlpha256));
                }
            }

            // Fast branchless middle span between left and right corners
            int midStart = std::max(x0, leftCornerEnd);
            int midEnd   = std::min(x1, rightCornerStart);
            if (ly < thick || ly >= h - thick) {
                for (int px = midStart; px < midEnd; px++) {
                    row[px] = lerpCol(row[px], rowBorderCol, 238);
                }
            } else if (glassAlpha256 >= 254) {
                for (int px = midStart; px < midEnd; px++) {
                    row[px] = rowGlassCol;
                }
            } else {
                for (int px = midStart; px < midEnd; px++) {
                    row[px] = lerpCol(row[px], rowGlassCol, glassAlpha256);
                }
            }

            // Right rounded corner
            for (int px = std::max(midEnd, rightCornerStart); px < x1; px++) {
                float dx = (float)((px - x) - (w - rad));
                float dist = std::sqrt(dx * dx + dy2);
                if (dist > rF + 0.6f) continue;
                float edgeAA = std::clamp(rF + 0.6f - dist, 0.0f, 1.0f);
                if (dist >= rF - bThick) {
                    row[px] = lerpCol(row[px], rowBorderCol, (int)(edgeAA * 242.0f));
                } else {
                    row[px] = lerpCol(row[px], rowGlassCol, (int)(edgeAA * (float)glassAlpha256));
                }
            }
        }
    }
}

static void borderRect(uint32_t* fb, int x, int y, int w, int h, int thick, uint32_t fillCol, uint32_t borderCol) {
    if (w <= 22 || h <= 18) {
        rect(fb, x, y, w, h, borderCol);
        rect(fb, x + thick, y + thick, w - 2 * thick, h - 2 * thick, fillCol);
        return;
    }
    int rad = std::min({14, w / 4, h / 3});
    bool isBrightSel = (((fillCol >> 16) & 0xFF) > 195 && ((fillCol >> 8) & 0xFF) > 195 && (fillCol & 0xFF) > 195);
    int glassAlpha = isBrightSel ? 236 : 148; // 148/256 (~58%) lets live 1080p video shine through!
    drawLiquidGlassBox(fb, x, y, w, h, rad, thick, fillCol, borderCol, glassAlpha);
}

static void drawSlantedButton(uint32_t* fb, int x0, int y0, int w, int h, float slantSlope, uint32_t bgCol, uint32_t borderCol, int borderThick) {
    (void)slantSlope; // Upgraded from 2010 slanted parallelogram to macOS 26/27 Rounded Liquid Glass Capsule
    if (h <= 0 || w <= 0) return;
    if (w <= 20) {
        int rad = std::min(w / 2, h / 2);
        drawLiquidGlassBox(fb, x0, y0, w, h, rad, 1, bgCol, borderCol, 245);
        return;
    }
    int rad = std::min(14, h / 2);
    bool isBrightSel = (((bgCol >> 16) & 0xFF) > 195 && ((bgCol >> 8) & 0xFF) > 195 && (bgCol & 0xFF) > 195);
    if (isBrightSel) {
        // Outer luminous neon aura behind selected capsule
        rectAlpha(fb, x0 - 3, y0 - 2, w + 6, h + 4, borderCol, 54);
    }
    int glassAlpha = isBrightSel ? 238 : 142;
    drawLiquidGlassBox(fb, x0, y0, w, h, rad, borderThick, bgCol, borderCol, glassAlpha);
}

static void drawSlantedBox(uint32_t* fb, int x0, int y0, int w, int h, float slantSlope, uint32_t bgCol, uint32_t borderCol, int alpha = 200, int borderThick = 2) {
    (void)slantSlope;
    if (h <= 0 || w <= 0) return;
    int rad = std::min(16, h / 2);
    drawLiquidGlassBox(fb, x0, y0, w, h, rad, bgCol, borderCol, (uint32_t)alpha, borderThick);
}

static void hline(uint32_t* fb, int x0, int x1, int y, int thick, uint32_t c) {
    rect(fb, x0, y - thick / 2, x1 - x0, thick, c);
}

static void vline(uint32_t* fb, int x, int y0, int y1, int thick, uint32_t c) {
    rect(fb, x - thick / 2, y0, thick, y1 - y0, c);
}

static void hlineAlpha(uint32_t* fb, int x0, int x1, int y, int thick, uint32_t c, int alpha256) {
    rectAlpha(fb, x0, y - thick / 2, x1 - x0, thick, c, alpha256);
}

static void vlineAlpha(uint32_t* fb, int x, int y0, int y1, int thick, uint32_t c, int alpha256) {
    rectAlpha(fb, x - thick / 2, y0, thick, y1 - y0, c, alpha256);
}

static void drawLiquidGlassModal(uint32_t* fb, int x, int y, int w, int h, uint32_t accentPrimary, uint32_t accentSecondary, uint32_t glassTint = C(10, 18, 34)) {
    // Soft ambient outer bloom & spatial depth shadow
    rectAlpha(fb, x - 10, y - 8, w + 20, h + 20, C(2, 5, 14), 125);
    rectAlpha(fb, x - 4, y - 4, w + 8, h + 8, accentPrimary, 52);
    uint32_t bodyCol = lerpCol(glassTint, C(10, 18, 36), 115);
    drawLiquidGlassBox(fb, x, y, w, h, 22, 2, bodyCol, accentPrimary, 178);
    // Inner frost rim + iridescent top & bottom specular catchlight bars (macOS 26/27 Liquid Glass)
    hlineAlpha(fb, x + 18, x + w - 18, y + 5, 1, lerpCol(accentPrimary, C(255, 255, 255), 140), 95);
    rectAlpha(fb, x + 24, y + 2, w - 48, 2, C(255, 255, 255), 205);
    rectAlpha(fb, x + 48, y + h - 3, w - 96, 2, accentSecondary, 165);
}

// ---------------------------------------------------------------- 1D Scanline-Span Anti-Aliased Ellipse (25x Faster)
// Computes horizontal span once per scanline row instead of per-pixel 2D sqrt!
static void fillEllipseAA(uint32_t* fb, float cx, float cy, float rx, float ry, uint32_t col, int maxAlpha = 256) {
    if (rx <= 0.5f || ry <= 0.5f || maxAlpha <= 0) return;
    int y0 = std::max(0, (int)std::floor(cy - ry));
    int y1 = std::min(H - 1, (int)std::ceil(cy + ry));
    float invRy = 1.0f / ry;

    for (int py = y0; py <= y1; py++) {
        float dy = (py + 0.5f - cy) * invRy;
        float dy2 = dy * dy;
        if (dy2 >= 1.0f) continue;

        float halfSpan = rx * std::sqrt(1.0f - dy2);
        float xf0 = cx - halfSpan;
        float xf1 = cx + halfSpan;

        int xL = (int)std::floor(xf0);
        int xR = (int)std::floor(xf1);
        uint32_t* row = fb + (size_t)py * W;

        if (xL == xR) {
            if ((unsigned)xL < (unsigned)W) {
                int a = (int)((xf1 - xf0) * maxAlpha);
                row[xL] = lerpCol(row[xL], col, a);
            }
            continue;
        }

        // Anti-aliased left endpoint
        if ((unsigned)xL < (unsigned)W) {
            float covL = 1.0f - (xf0 - (float)xL);
            int aL = (int)(std::clamp(covL, 0.0f, 1.0f) * maxAlpha);
            row[xL] = lerpCol(row[xL], col, aL);
        }
        // Anti-aliased right endpoint
        if ((unsigned)xR < (unsigned)W) {
            float covR = xf1 - (float)xR;
            int aR = (int)(std::clamp(covR, 0.0f, 1.0f) * maxAlpha);
            row[xR] = lerpCol(row[xR], col, aR);
        }

        // Contiguous SIMD-friendly solid interior span
        int span0 = std::max(0, xL + 1);
        int span1 = std::min(W - 1, xR - 1);
        if (maxAlpha >= 255) {
            for (int px = span0; px <= span1; px++) {
                row[px] = col;
            }
        } else {
            for (int px = span0; px <= span1; px++) {
                row[px] = lerpCol(row[px], col, maxAlpha);
            }
        }
    }
}

// ---------------------------------------------------------------- Pre-Baked Star & Trig LUTs (Zero Per-Pixel Trig at Runtime)
// 0. 256-entry fast Sine / Cosine LUT for 60fps wave, flame, and plasma animations
static float g_fastSinLut[256];
static inline float fastSin(float rad) {
    int idx = ((int)(rad * 40.7436654f)) & 255;
    return g_fastSinLut[idx];
}
static inline float fastCos(float rad) {
    int idx = (((int)(rad * 40.7436654f)) + 64) & 255;
    return g_fastSinLut[idx];
}

// 2. 128x128 LUT for 3D 10-Facet 5-Pointed Gold Star Emblem (radius=55, center=64,64)
//    0=outside, 1=outerAura, 2=darkOuterContour, 3=beveledGoldRim, 4=facetedStarBody, 5=innerMedallionRing
static uint8_t g_goldStarLut[128][128];
static uint8_t g_goldStarShadeLut[128][128];
static bool    g_starLutsInitialized = false;

static void initStarLookups() {
    if (g_starLutsInitialized) return;
    g_starLutsInitialized = true;
    for (int i = 0; i < 256; i++) {
        g_fastSinLut[i] = std::sin((float)i * (6.283185307f / 256.0f));
    }

    // Precompute 128x128 3D 10-Facet 5-Pointed Gold Star Emblem LUT
    const float outerR = 55.0f;
    const float innerR = outerR * 0.40f; // Crisp, sharp 5-pointed star proportions
    float vx[10], vy[10];
    for (int i = 0; i < 10; i++) {
        float a = -1.5707963f + i * 0.6283185f;
        float rad = (i & 1) ? innerR : outerR;
        vx[i] = std::cos(a) * rad;
        vy[i] = std::sin(a) * rad;
    }

    auto insideStar = [&](float px, float py, float scale) -> bool {
        float sx = px / scale, sy = py / scale;
        bool c = false;
        for (int i = 0, j = 9; i < 10; j = i++) {
            if (((vy[i] > sy) != (vy[j] > sy)) &&
                (sx < (vx[j] - vx[i]) * (sy - vy[i]) / (vy[j] - vy[i] + 1e-6f) + vx[i])) {
                c = !c;
            }
        }
        return c;
    };

    // 10 distinct 3D facet lighting levels (alternating sunlit vs shaded half-arms around the 5 points)
    const int facetBaseShade[10] = {
        235, 92,   // Point 1 (Top): right-half sunlit, left-inner shaded
        248, 108,  // Point 2 (Upper-Right): upper-half blazing, lower-half deep gold
        122, 198,  // Point 3 (Lower-Right)
        88,  218,  // Point 4 (Lower-Left)
        135, 252   // Point 5 (Upper-Left): upper-half gleaming white-gold
    };

    for (int iy = 0; iy < 128; iy++) {
        float dy = (float)iy - 64.0f;
        for (int ix = 0; ix < 128; ix++) {
            float dx = (float)ix - 64.0f;
            float dist = std::sqrt(dx * dx + dy * dy);
            g_goldStarShadeLut[iy][ix] = 128;
            if (dist > outerR + 8.0f) {
                g_goldStarLut[iy][ix] = 0;
                continue;
            }

            // Compute polar sector (0..9) for 3D split-facet pentagram shading
            float ang = std::atan2(dy, dx);
            float relAng = std::fmod(ang + 1.5707963f + 6.2831853f, 6.2831853f);
            float sectorF = relAng / 0.6283185f; // 0.0 .. 10.0
            int facetIdx = ((int)std::floor(sectorF)) % 10;
            float fracInFacet = sectorF - std::floor(sectorF); // 0..1 within this 36-deg half-arm
            float distToRidge = (facetIdx & 1) ? (1.0f - fracInFacet) : fracInFacet;
            float distToValley = (facetIdx & 1) ? fracInFacet : (1.0f - fracInFacet);

            int shade = facetBaseShade[facetIdx];
            // Center apex highlight + sharp specular ridge along each of the 5 star points
            float apexBoost = std::max(0.0f, 1.0f - dist / (outerR * 0.65f)) * 42.0f;
            float ridgeSpec = (distToRidge < 0.09f && dist > 4.0f) ? ((1.0f - distToRidge / 0.09f) * 85.0f) : 0.0f;
            float valleyCrease = (distToValley < 0.07f && dist > 6.0f) ? ((1.0f - distToValley / 0.07f) * 55.0f) : 0.0f;
            int finalShade = std::clamp((int)(shade + apexBoost + ridgeSpec - valleyCrease), 28, 255);
            g_goldStarShadeLut[iy][ix] = (uint8_t)finalShade;

            if (insideStar(dx, dy, 1.0f)) {
                if (!insideStar(dx, dy, 0.87f)) {
                    g_goldStarLut[iy][ix] = 3; // Outer 3D beveled gold rim
                } else if (dist >= 16.5f && dist <= 19.0f) {
                    g_goldStarLut[iy][ix] = 5; // Crisp inner medallion ring around the star digit
                } else {
                    g_goldStarLut[iy][ix] = 4; // 3D 10-facet star body & center
                }
            } else if (insideStar(dx, dy, 1.08f)) {
                g_goldStarLut[iy][ix] = 2; // Crisp dark obsidian outer contour bevel
            } else if (insideStar(dx, dy, 1.20f)) {
                g_goldStarLut[iy][ix] = 1; // Outer golden glow aura
            } else {
                g_goldStarLut[iy][ix] = 0;
            }
        }
    }
}

// Fast LUT-driven 3D 10-Facet 5-Pointed Gold Star Badge (Precomputes 32-shade palette per call for O(1) pixel writes)
static void drawGoldStarEmblem(uint32_t* fb, int cx, int cy, double fillPct, uint32_t goldCol, uint32_t brightGold, uint32_t innerDark) {
    if (!g_starLutsInitialized) initStarLookups();
    uint32_t deepBronze = lerpCol(C(28, 16, 4), goldCol, 125);
    uint32_t specularWhiteGold = lerpCol(brightGold, C(255, 255, 255), 185);
    uint32_t contourDark = C(10, 12, 18);
    int fillThresholdY = 64 + 42 - (int)(std::clamp(fillPct, 0.0, 1.0) * 84.0);

    // Precompute 32-entry lit & unlit facet color tables once per call (eliminates per-pixel divisions!)
    uint32_t litPal[32], unlitPal[32], rimTopPal[32], rimBotPal[32];
    for (int s = 0; s < 32; s++) {
        int sh = s * 8 + 4;
        uint32_t fg;
        if (sh >= 210) fg = lerpCol(brightGold, specularWhiteGold, std::min(256, (sh - 210) * 5));
        else if (sh >= 120) fg = lerpCol(goldCol, brightGold, ((sh - 120) * 255) / 90);
        else fg = lerpCol(deepBronze, goldCol, (sh * 255) / 120);
        litPal[s]    = fg;
        unlitPal[s]  = lerpCol(innerDark, fg, 72);
        rimTopPal[s] = lerpCol(fg, specularWhiteGold, 115);
        rimBotPal[s] = lerpCol(fg, specularWhiteGold, 35);
    }
    uint32_t medLitCol   = lerpCol(contourDark, brightGold, 165);
    uint32_t medUnlitCol = lerpCol(contourDark, brightGold, 70);

    for (int iy = 0; iy < 128; iy++) {
        int py = cy + iy - 64;
        if ((unsigned)py >= (unsigned)H) continue;
        const uint8_t* lutRow = g_goldStarLut[iy];
        const uint8_t* shadeRow = g_goldStarShadeLut[iy];
        uint32_t* row = fb + (size_t)py * W;
        bool isFilledScan = (iy >= fillThresholdY);
        bool isMeniscus = (std::abs(iy - fillThresholdY) <= 1 && fillPct > 0.04 && fillPct < 0.98);
        const uint32_t* rimPal = (iy < 64) ? rimTopPal : rimBotPal;

        for (int ix = 0; ix < 128; ix++) {
            uint8_t code = lutRow[ix];
            if (!code) continue;
            int px = cx + ix - 64;
            if ((unsigned)px >= (unsigned)W) continue;
            uint8_t sIdx = shadeRow[ix] >> 3;

            switch (code) {
                case 1:
                    row[px] = lerpCol(row[px], brightGold, 95);
                    break;
                case 2:
                    row[px] = contourDark;
                    break;
                case 3:
                    row[px] = rimPal[sIdx];
                    break;
                case 4:
                    row[px] = isMeniscus ? C(255, 255, 255) : (isFilledScan ? litPal[sIdx] : unlitPal[sIdx]);
                    break;
                case 5:
                    row[px] = isFilledScan ? medLitCol : medUnlitCol;
                    break;
            }
        }
    }
}

// Scaled 3D 10-Facet 5-Pointed Gold Star Badge (Supports any scale factor without overlapping adjacent UI!)
static void drawGoldStarEmblemScaled(uint32_t* fb, int cx, int cy, float scale, double fillPct, uint32_t goldCol, uint32_t brightGold, uint32_t innerDark) {
    if (!g_starLutsInitialized) initStarLookups();
    if (scale <= 0.05f) return;
    uint32_t deepBronze = lerpCol(C(28, 16, 4), goldCol, 125);
    uint32_t specularWhiteGold = lerpCol(brightGold, C(255, 255, 255), 185);
    uint32_t contourDark = C(10, 12, 18);
    int fillThresholdY = 64 + 42 - (int)(std::clamp(fillPct, 0.0, 1.0) * 84.0);

    uint32_t litPal[32], unlitPal[32], rimTopPal[32], rimBotPal[32];
    for (int s = 0; s < 32; s++) {
        int sh = s * 8 + 4;
        uint32_t fg;
        if (sh >= 210) fg = lerpCol(brightGold, specularWhiteGold, std::min(256, (sh - 210) * 5));
        else if (sh >= 120) fg = lerpCol(goldCol, brightGold, ((sh - 120) * 255) / 90);
        else fg = lerpCol(deepBronze, goldCol, (sh * 255) / 120);
        litPal[s]    = fg;
        unlitPal[s]  = lerpCol(innerDark, fg, 72);
        rimTopPal[s] = lerpCol(fg, specularWhiteGold, 115);
        rimBotPal[s] = lerpCol(fg, specularWhiteGold, 35);
    }
    uint32_t medLitCol   = lerpCol(contourDark, brightGold, 165);
    uint32_t medUnlitCol = lerpCol(contourDark, brightGold, 70);

    int radPx = std::max(4, (int)std::ceil(64.0f * scale));
    float invScale = 1.0f / scale;
    for (int dy = -radPx; dy <= radPx; dy++) {
        int py = cy + dy;
        if ((unsigned)py >= (unsigned)H) continue;
        int iy = (int)(64.0f + (float)dy * invScale);
        if ((unsigned)iy >= 128u) continue;
        const uint8_t* lutRow = g_goldStarLut[iy];
        const uint8_t* shadeRow = g_goldStarShadeLut[iy];
        uint32_t* row = fb + (size_t)py * W;
        bool isFilledScan = (iy >= fillThresholdY);
        bool isMeniscus = (std::abs(iy - fillThresholdY) <= 1 && fillPct > 0.04 && fillPct < 0.98);
        const uint32_t* rimPal = (iy < 64) ? rimTopPal : rimBotPal;

        for (int dx = -radPx; dx <= radPx; dx++) {
            int px = cx + dx;
            if ((unsigned)px >= (unsigned)W) continue;
            int ix = (int)(64.0f + (float)dx * invScale);
            if ((unsigned)ix >= 128u) continue;
            uint8_t code = lutRow[ix];
            if (!code) continue;
            uint8_t sIdx = shadeRow[ix] >> 3;
            switch (code) {
                case 1:
                    row[px] = lerpCol(row[px], brightGold, 95);
                    break;
                case 2:
                    row[px] = contourDark;
                    break;
                case 3:
                    row[px] = rimPal[sIdx];
                    break;
                case 4:
                    row[px] = isMeniscus ? C(255, 255, 255) : (isFilledScan ? litPal[sIdx] : unlitPal[sIdx]);
                    break;
                case 5:
                    row[px] = isFilledScan ? medLitCol : medUnlitCol;
                    break;
            }
        }
    }
}

// ---------------------------------------------------------------- High-Resolution 8x16 Proportional Anti-Aliased Font Engine
static inline int getGlyphAdvance(char ch) {
    uint8_t idx = (uint8_t)ch;
    return (int)g_font8x16_adv[idx];
}

static inline int getTextWidth(const char* str, int scale = 1, int maxChars = 999) {
    if (!str) return 0;
    if (scale < 1) scale = 1;
    int w = 0;
    int count = 0;
    for (const char* p = str; *p && count < maxChars; p++, count++) {
        uint8_t idx = (uint8_t)*p;
        w += (int)g_font8x16_adv[idx] * scale;
    }
    return w;
}

// Draw string with optional pixel width limit (auto-truncates with "..." if text exceeds maxPxWidth)
static void drawTextRaw(uint32_t* fb, int x, int y, int scale, const char* str, uint32_t col, int maxPxWidth = 99999) {
    if (!str) return;
    if (scale < 1) scale = 1;

    // Check if string exceeds maxPxWidth; if so, find cutoff for "..."
    int totalW = getTextWidth(str, scale);
    char buf[256];
    const char* renderStr = str;
    if (totalW > maxPxWidth && maxPxWidth > 28) {
        int dotW = getTextWidth("...", scale);
        int curW = 0;
        int i = 0;
        for (; str[i] && i < 250; i++) {
            int cw = (int)g_font8x16_adv[(uint8_t)str[i]] * scale;
            if (curW + cw + dotW > maxPxWidth) break;
            buf[i] = str[i];
            curW += cw;
        }
        buf[i++] = '.'; buf[i++] = '.'; buf[i++] = '.'; buf[i] = '\0';
        renderStr = buf;
    }

    int curX = x;
    for (const char* p = renderStr; *p; p++) {
        uint8_t idx = (uint8_t)*p;
        const uint8_t* glyph = g_font8x16[idx];
        int adv = (int)g_font8x16_adv[idx];

        if (scale == 1) {
            // Native 1:1 pixel rendering: razor sharp, zero pixelation!
            for (int r = 0; r < 16; r++) {
                int py = y + r;
                if ((unsigned)py >= (unsigned)H) continue;
                uint8_t bits = glyph[r];
                if (!bits) continue;
                uint32_t* row = fb + (size_t)py * W;
                for (int c = 0; c < 8; c++) {
                    if (bits & (128 >> c)) {
                        int px = curX + c;
                        if ((unsigned)px < (unsigned)W) row[px] = col;
                    }
                }
            }
        } else {
            // Crisp integer-scaled pixel rendering (zero blurry edge smearing!)
            for (int r = 0; r < 16; r++) {
                uint8_t bits = glyph[r];
                if (!bits) continue;
                for (int c = 0; c < 8; c++) {
                    if (bits & (128 >> c)) {
                        int px0 = curX + c * scale;
                        int py0 = y + r * scale;
                        rect(fb, px0, py0, scale, scale, col);
                    }
                }
            }
        }
        curX += adv * scale;
        if (curX >= W) break;
    }
}

static void drawText(uint32_t* fb, int x, int y, int scale, const char* str, uint32_t col, int maxPxWidth = 99999) {
    if (!str) return;
    if (scale >= 2) {
        int sh = scale / 2;
        drawTextRaw(fb, x + sh, y + sh, scale, str, C(4, 8, 16), maxPxWidth);
    }
    drawTextRaw(fb, x, y, scale, str, col, maxPxWidth);
}

static void drawTextCentered(uint32_t* fb, int cx, int y, int scale, const char* str, uint32_t col, int maxPxWidth = 99999) {
    if (!str) return;
    int totalW = getTextWidth(str, scale);
    if (totalW > maxPxWidth) totalW = maxPxWidth;
    drawText(fb, cx - totalW / 2, y, scale, str, col, maxPxWidth);
}

static void drawTextRight(uint32_t* fb, int rightX, int y, int scale, const char* str, uint32_t col, int maxPxWidth = 99999) {
    if (!str) return;
    int totalW = getTextWidth(str, scale);
    if (totalW > maxPxWidth) totalW = maxPxWidth;
    drawText(fb, rightX - totalW, y, scale, str, col, maxPxWidth);
}

static std::string formatTimeMMSS(double sec) {
    if (sec < 0) sec = 0;
    int total = (int)sec;
    char buf[32];
    snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    return std::string(buf);
}

static void formatCommaScoreBuf(int val, char* outBuf, size_t outSize) {
    char raw[32];
    int len = snprintf(raw, sizeof(raw), "%d", std::max(0, val));
    size_t pos = 0;
    for (int i = 0; i < len && pos + 2 < outSize; i++) {
        if (i > 0 && (len - i) % 3 == 0) outBuf[pos++] = ',';
        outBuf[pos++] = raw[i];
    }
    outBuf[pos] = '\0';
}

// ---------------------------------------------------------------- Build Version & 21 Custom Clone Hero Highway Skins
#ifndef BUILD_VERSION_STR
#define BUILD_VERSION_STR "v1.63"
#endif
#ifndef BUILD_FULL_STR
#define BUILD_FULL_STR    "BUILD v1.63"
#endif

// ============================================================================
// High-Resolution Pre-Baked Official-Style "CLONE HERO" 3D Metallic Emblem
// ============================================================================
// Inspired by the official Clone Hero logo:
//   - Scaled 520x200 1080p emblem positioned above QUICKPLAY on the left
//   - Bilinear SDF contour upsampling from TrueType glyphs (~88px & ~96px tall)
//   - 8-layer 3D block extrusion in deep navy/electric cyan
//   - Crisp dark obsidian outer bevel stroke + top chrome specular lip
//   - Vertical icy-white to sky-blue horizon metallic reflection on letter faces
//   - Flanking 3-bar slanted speed wings beside "HERO"
static const int CH_LOGO_W = 520;
static const int CH_LOGO_H = 200;
static uint32_t* g_chLogoPixels = nullptr;
static uint8_t*  g_chLogoAlpha  = nullptr;

static float sampleGlyphBilinear(const GlyphHD& g, float gx, float gy) {
    if (!g.data || gx < -0.5f || gy < -0.5f || gx >= (float)g.w - 0.5f || gy >= (float)g.h - 0.5f) return 0.0f;
    float x = std::clamp(gx, 0.0f, (float)(g.w - 1));
    float y = std::clamp(gy, 0.0f, (float)(g.h - 1));
    int x0 = (int)std::floor(x);
    int y0 = (int)std::floor(y);
    int x1 = std::min(x0 + 1, (int)g.w - 1);
    int y1 = std::min(y0 + 1, (int)g.h - 1);
    float fx = x - (float)x0;
    float fy = y - (float)y0;
    float v00 = (float)g.data[y0 * g.w + x0] * (1.0f / 255.0f);
    float v10 = (float)g.data[y0 * g.w + x1] * (1.0f / 255.0f);
    float v01 = (float)g.data[y1 * g.w + x0] * (1.0f / 255.0f);
    float v11 = (float)g.data[y1 * g.w + x1] * (1.0f / 255.0f);
    float top = v00 + (v10 - v00) * fx;
    float bot = v01 + (v11 - v01) * fx;
    return top + (bot - top) * fy;
}

static void stampScaledItalicWordMask(float* mask, float* normYBuf, int bufW, int bufH,
                                      const char* word, int centerX, int topY, float scale, float italicShear, int letterSpacingPx) {
    int totalOrigW = 0;
    int len = (int)strlen(word);
    for (int i = 0; i < len; i++) {
        uint8_t c = (uint8_t)word[i];
        totalOrigW += (c < 128 && g_fontHD_Large[c].data) ? g_fontHD_Large[c].w : 20;
    }
    int scaledTotalW = (int)((float)totalOrigW * scale) + std::max(0, len - 1) * letterSpacingPx;
    int startX = centerX - scaledTotalW / 2;
    int scaledH = (int)(39.0f * scale);

    int curX = startX;
    for (int i = 0; i < len; i++) {
        uint8_t c = (uint8_t)word[i];
        if (c >= 128 || !g_fontHD_Large[c].data) continue;
        const GlyphHD& g = g_fontHD_Large[c];
        int gwScaled = (int)((float)g.w * scale);

        for (int dy = 0; dy < scaledH; dy++) {
            int py = topY + dy;
            if (py < 0 || py >= bufH) continue;
            float gy = ((float)dy + 0.5f) / scale - 0.5f;
            // Only active glyph rows (gy in 5..34 of 39) map to 0..1 vertical gradient
            float vNorm = std::clamp((gy - 5.0f) / 27.0f, 0.0f, 1.0f);
            float shearShift = ((float)(scaledH / 2 - dy)) * italicShear;

            for (int dx = -24; dx < gwScaled + 24; dx++) {
                int px = curX + dx;
                if (px < 0 || px >= bufW) continue;
                float gx = ((float)dx - shearShift + 0.5f) / scale - 0.5f;
                float rawA = sampleGlyphBilinear(g, gx, gy);
                if (rawA > 0.05f) {
                    // SDF contour sharpening for razor-crisp 1080p vector edges at 3.6x magnification
                    float sdf = std::clamp((rawA - 0.36f) / 0.22f, 0.0f, 1.0f);
                    sdf = sdf * sdf * (3.0f - 2.0f * sdf);
                    size_t idx = (size_t)py * bufW + px;
                    if (sdf > mask[idx]) {
                        mask[idx] = sdf;
                        normYBuf[idx] = vNorm;
                    }
                }
            }
        }
        curX += gwScaled + letterSpacingPx;
    }
}

static void stampWingBarMask(float* mask, float* normYBuf, int bufW, int bufH,
                             int x0, int x1, int y0, int barH, float italicShear) {
    for (int dy = 0; dy < barH; dy++) {
        int py = y0 + dy;
        if (py < 0 || py >= bufH) continue;
        float vNorm = (float)dy / (float)std::max(1, barH - 1);
        float shift = ((float)(barH / 2 - dy)) * italicShear;
        float leftEdge  = (float)x0 + shift;
        float rightEdge = (float)x1 + shift;
        int minX = std::max(0, (int)std::floor(leftEdge - 2.0f));
        int maxX = std::min(bufW - 1, (int)std::ceil(rightEdge + 2.0f));
        for (int px = minX; px <= maxX; px++) {
            float covL = std::clamp((float)px - leftEdge + 1.0f, 0.0f, 1.0f);
            float covR = std::clamp(rightEdge - (float)px + 1.0f, 0.0f, 1.0f);
            float cov = std::min(covL, covR);
            if (cov > 0.01f) {
                size_t idx = (size_t)py * bufW + px;
                if (cov > mask[idx]) {
                    mask[idx] = cov;
                    normYBuf[idx] = vNorm;
                }
            }
        }
    }
}

static void initOfficialCloneHeroLogo() {
    if (g_chLogoPixels) return;
    size_t count = (size_t)CH_LOGO_W * CH_LOGO_H;
    g_chLogoPixels = (uint32_t*)calloc(count, sizeof(uint32_t));
    g_chLogoAlpha  = (uint8_t*)calloc(count, sizeof(uint8_t));
    float* faceMask = (float*)calloc(count, sizeof(float));
    float* normYBuf = (float*)calloc(count, sizeof(float));
    if (!g_chLogoPixels || !g_chLogoAlpha || !faceMask || !normYBuf) {
        if (faceMask) free(faceMask);
        if (normYBuf) free(normYBuf);
        return;
    }

    const int cx = CH_LOGO_W / 2;
    // Stamp "CLONE" (top row, scaled 2.22x ~86px tall, bold forward slant)
    stampScaledItalicWordMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, "CLONE", cx + 4, 6, 2.22f, 0.22f, 3);
    // Stamp "HERO" (bottom row, heroic 2.38x ~93px tall, bold forward slant)
    stampScaledItalicWordMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, "HERO",  cx + 2, 86, 2.38f, 0.22f, 4);

    // Stamp Iconic Flanking Speed-Wing Bars on Left & Right of "HERO"
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 32,  118, 108, 9, 0.22f);
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 46,  115, 124, 8, 0.22f);
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 62,  112, 138, 7, 0.22f);

    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 404, 490, 108, 9, 0.22f);
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 407, 476, 124, 8, 0.22f);
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 410, 460, 138, 7, 0.22f);

    // Pass 1: Soft outer drop shadow + 8-layer 3D metallic block extrusion + dark bevel outline
    for (int y = 0; y < CH_LOGO_H; y++) {
        for (int x = 0; x < CH_LOGO_W; x++) {
            size_t idx = (size_t)y * CH_LOGO_W + x;
            float fCov = faceMask[idx];

            // Check 3px dark obsidian outer stroke around the front face
            float strokeMax = 0.0f;
            for (int sy = -3; sy <= 3; sy++) {
                int ny = y + sy;
                if (ny < 0 || ny >= CH_LOGO_H) continue;
                for (int sx = -3; sx <= 3; sx++) {
                    if (sx * sx + sy * sy > 11) continue;
                    int nx = x + sx;
                    if (nx < 0 || nx >= CH_LOGO_W) continue;
                    float m = faceMask[(size_t)ny * CH_LOGO_W + nx];
                    if (m > strokeMax) strokeMax = m;
                }
            }

            // Check 10-layer 3D extrusion along (-dx, -dy) -> projects down-right (+dx, +dy)
            int hitDepth = 0;
            for (int d = 1; d <= 10; d++) {
                int ex = x - d;
                int ey = y - d - (d / 2);
                if (ex >= 0 && ey >= 0 && faceMask[(size_t)ey * CH_LOGO_W + ex] > 0.35f) {
                    hitDepth = d;
                    break;
                }
            }

            // Check ambient drop shadow at (-12, -18)
            float dropShadow = 0.0f;
            if (x >= 12 && y >= 18) {
                dropShadow = faceMask[(size_t)(y - 18) * CH_LOGO_W + (x - 12)];
            }

            uint32_t outCol = C(0, 0, 0);
            int outAlpha = 0;

            if (dropShadow > 0.05f) {
                outCol = C(2, 6, 14);
                outAlpha = (int)(dropShadow * 155.0f);
            }

            if (hitDepth > 0) {
                int shadeT = ((10 - hitDepth) * 255) / 10;
                uint32_t extCol = lerpCol(C(10, 32, 64), C(38, 128, 198), shadeT);
                outCol = extCol;
                outAlpha = 250;
            }

            if (strokeMax > 0.15f) {
                uint32_t stkCol = C(8, 18, 36);
                int stkA = (int)(std::clamp(strokeMax * 1.3f, 0.0f, 1.0f) * 255.0f);
                outCol = (outAlpha > 0) ? lerpCol(outCol, stkCol, stkA) : stkCol;
                outAlpha = std::max(outAlpha, stkA);
            }

            if (fCov > 0.02f) {
                float vn = normYBuf[idx];
                uint32_t faceCol;
                // Authentic Clone Hero metallic chrome horizon gradient
                if (vn < 0.48f) {
                    int t = (int)((vn / 0.48f) * 255.0f);
                    faceCol = lerpCol(C(255, 255, 255), C(186, 230, 253), t);
                } else if (vn < 0.55f) {
                    int t = (int)(((vn - 0.48f) / 0.07f) * 255.0f);
                    faceCol = lerpCol(C(186, 230, 253), C(42, 158, 232), t);
                } else {
                    int t = (int)(((vn - 0.55f) / 0.45f) * 255.0f);
                    faceCol = lerpCol(C(56, 189, 248), C(238, 250, 255), t);
                }

                // Bright top-left inner bevel highlight
                bool isTopBevel = (y >= 2 && faceMask[(size_t)(y - 2) * CH_LOGO_W + x] < 0.35f) ||
                                  (x >= 2 && faceMask[(size_t)y * CH_LOGO_W + (x - 2)] < 0.35f);
                if (isTopBevel) {
                    faceCol = lerpCol(faceCol, C(255, 255, 255), 210);
                }

                int fAlpha = (int)(fCov * 255.0f);
                outCol = (outAlpha > 0) ? lerpCol(outCol, faceCol, fAlpha) : faceCol;
                outAlpha = std::max(outAlpha, fAlpha);
            }

            g_chLogoPixels[idx] = outCol;
            g_chLogoAlpha[idx]  = (uint8_t)std::clamp(outAlpha, 0, 255);
        }
    }

    free(faceMask);
    free(normYBuf);
}

static void drawOfficialCloneHeroLogo(uint32_t* fb, int centerX, int topY) {
    if (!g_chLogoPixels) initOfficialCloneHeroLogo();
    if (!g_chLogoPixels || !g_chLogoAlpha) return;

    int startX = centerX - CH_LOGO_W / 2;
    for (int dy = 0; dy < CH_LOGO_H; dy++) {
        int py = topY + dy;
        if ((unsigned)py >= (unsigned)H) continue;
        uint32_t* dstRow = fb + (size_t)py * W;
        const uint32_t* srcCol = g_chLogoPixels + (size_t)dy * CH_LOGO_W;
        const uint8_t*  srcAlp = g_chLogoAlpha  + (size_t)dy * CH_LOGO_W;

        for (int dx = 0; dx < CH_LOGO_W; dx++) {
            uint8_t a = srcAlp[dx];
            if (a == 0) continue;
            int px = startX + dx;
            if ((unsigned)px >= (unsigned)W) continue;
            dstRow[px] = (a >= 250) ? srcCol[dx] : lerpCol(dstRow[px], srcCol[dx], a);
        }
    }
}

#include "highway.h"
#include "ui/screens.h"
#include "ui/lyrics.h"
#include "frame_times.h"
static int g_gemSize=100, g_fadePixels=100, g_surfaceOpacity=100, g_hitFlames=1;
static std::atomic<int> g_cheerVolume{100}, g_missPitch{2}, g_missVariation{6}, g_stemReduction{50};
static std::atomic<int> g_tiltThreshold{200}, g_whammyDeadzone{0}, g_whammyGain{100};
static menu::Options g_extra;
static constexpr int HIT_Y = highway::hit, HORIZON_Y = highway::farY;
static constexpr int TOP_W = highway::top, BOT_W = highway::bottom;
static const int HUD_X = 1180, HUD_Y = 392, HUD_W = 308, HUD_H = 86;
static const int ODO_W = 282, ODO_H = 48, ODO_X = HUD_X + 18, ODO_Y = HUD_Y + HUD_H - 2;

// ============================================================================
// ============================================================================
// ALL-IN-ONE CUSTOM UI & STAGE COLOR THEME STUDIO (8 Slots + 2D HSV Spectrum)
// ============================================================================
// Slots:
//   0: Background Deep     (Top & deep background gradient)
//   1: Panel / Glass BG    (Card, modal, and HUD glass fill)
//   2: Primary Neon Trim   (Active borders, neon buttons, primary accents)
//   3: Secondary Trim      (Badges, timeline conduits, secondary highlights)
//   4: Primary Font        (Main headers, song titles, card titles)
//   5: Subtitle Font       (Secondary labels, specs, unselected text)
//   6: Highway Fret Tint   (Asphalt and 3D highway surface tint)
//   7: Note Glow / Stars   (Receptor glow, star power aura, combo rings)
static const int NUM_COLOR_SLOTS = 8;
static const char* g_themeSlotNames[NUM_COLOR_SLOTS] = {
    "Background Deep",
    "Panel / Glass BG",
    "Primary Neon Trim",
    "Secondary Trim",
    "Primary Font",
    "Subtitle Font",
    "Highway Fret Tint",
    "Note Glow / Stars"
};

static int g_activeColorSlot = 0;
static int g_themePresetIdx  = 0;
static const int NUM_THEME_PRESETS = 8;
static const char* g_themePresetNames[NUM_THEME_PRESETS] = {
    "Clone Hero Cyber Slate",
    "Guitar Hero III Inferno",
    "Rock Band Electric Neon",
    "YARG Cyber Violet",
    "Midnight Emerald & Mint",
    "Sunset Gold & Crimson",
    "Tokyo Cyberpunk 2077",
    "Arctic Frost & Deep Ice"
};

// Per-slot HSV values: Hue (0..359), Saturation (0..100), Value/Brightness (0..100)
static int g_themeSlotH[NUM_COLOR_SLOTS] = { 212, 216, 199, 45,  0, 214, 215, 199 };
static int g_themeSlotS[NUM_COLOR_SLOTS] = { 84,  88,  78,  92,  0,  18,  45,  85  };
static int g_themeSlotV[NUM_COLOR_SLOTS] = { 22,  11,  97,  96, 100, 80,  20,  98  };

static uint32_t g_themeBgPrimary     = 0xFF081C34u;
static uint32_t g_themeBgSecondary   = 0xFF030C18u;
static uint32_t g_themeTrimPrimary   = 0xFF38BDF8u;
static uint32_t g_themeTrimSecondary = 0xFFFACC15u;
static uint32_t g_themeFontPrimary   = 0xFFFFFFFFu;
static uint32_t g_themeFontSecondary = 0xFFCBD5E1u;
static uint32_t g_themeHighwayTint   = 0xFF1E293Bu;
static uint32_t g_themeReceptorGlow  = 0xFF38BDF8u;

static int g_missMode = miss::Auto;
static int g_missVolume = miss::defaultVolume;
static int g_missCooldown = miss::defaultCooldown;
static int  g_songBrowserStyle   = 1; // 1 = Netflix/Stremio App-Tile Grid, 0 = Original Classic Wheel List

static uint32_t hsvToRgbCol(int hDeg, int sPct, int vPct) {
    float h = (float)(((hDeg % 360) + 360) % 360);
    float s = std::clamp((float)sPct / 100.0f, 0.0f, 1.0f);
    float v = std::clamp((float)vPct / 100.0f, 0.0f, 1.0f);
    float c = v * s;
    float x = c * (1.0f - (float)std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;
    if (h < 60.0f)       { r1 = c; g1 = x; b1 = 0; }
    else if (h < 120.0f) { r1 = x; g1 = c; b1 = 0; }
    else if (h < 180.0f) { r1 = 0; g1 = c; b1 = x; }
    else if (h < 240.0f) { r1 = 0; g1 = x; b1 = c; }
    else if (h < 300.0f) { r1 = x; g1 = 0; b1 = c; }
    else                 { r1 = c; g1 = 0; b1 = x; }
    return C((int)((r1 + m) * 255.0f), (int)((g1 + m) * 255.0f), (int)((b1 + m) * 255.0f));
}

static void recomputeThemeColorsFromHsv() {
    g_themeBgPrimary     = hsvToRgbCol(g_themeSlotH[0], g_themeSlotS[0], g_themeSlotV[0]);
    g_themeBgSecondary   = hsvToRgbCol(g_themeSlotH[1], g_themeSlotS[1], g_themeSlotV[1]);
    g_themeTrimPrimary   = hsvToRgbCol(g_themeSlotH[2], g_themeSlotS[2], g_themeSlotV[2]);
    g_themeTrimSecondary = hsvToRgbCol(g_themeSlotH[3], g_themeSlotS[3], g_themeSlotV[3]);
    g_themeFontPrimary   = hsvToRgbCol(g_themeSlotH[4], g_themeSlotS[4], g_themeSlotV[4]);
    g_themeFontSecondary = hsvToRgbCol(g_themeSlotH[5], g_themeSlotS[5], g_themeSlotV[5]);
    g_themeHighwayTint   = hsvToRgbCol(g_themeSlotH[6], g_themeSlotS[6], g_themeSlotV[6]);
    g_themeReceptorGlow  = hsvToRgbCol(g_themeSlotH[7], g_themeSlotS[7], g_themeSlotV[7]);
}

static void applyThemePreset(int presetIdx) {
    g_themePresetIdx = ((presetIdx % NUM_THEME_PRESETS) + NUM_THEME_PRESETS) % NUM_THEME_PRESETS;
    // Format: H[8], S[8], V[8]
    if (g_themePresetIdx == 0) { // Clone Hero Cyber Slate
        int h[8] = {212, 216, 199, 45,   0, 214, 215, 199};
        int s[8] = {84,  88,  78,  92,   0,  18,  45,  85};
        int v[8] = {22,  11,  97,  96, 100,  80,  20,  98};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 1) { // Guitar Hero III Inferno Fire
        int h[8] = {10,   6,  28,  46,   0,  25,  15,  38};
        int s[8] = {86,  92,  95,  96,   0,  20,  70,  96};
        int v[8] = {24,  11,  96,  98, 100,  82,  18, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 2) { // Rock Band Electric Neon
        int h[8] = {248, 255, 322, 190,   0, 270, 260, 318};
        int s[8] = {78,  86,  86,  92,   0,  16,  60,  92};
        int v[8] = {24,  12,  96,  96, 100,  80,  18, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 3) { // YARG Cyber Violet
        int h[8] = {276, 282, 292, 174,   0, 280, 280, 174};
        int s[8] = {80,  88,  82,  88,   0,  18,  55,  92};
        int v[8] = {23,  10,  96,  94, 100,  82,  18, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 4) { // Midnight Emerald & Mint
        int h[8] = {162, 168, 152,  44,   0, 160, 165, 152};
        int s[8] = {84,  90,  80,  92,   0,  18,  60,  90};
        int v[8] = {20,  10,  92,  96, 100,  82,  16, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 5) { // Sunset Gold & Crimson
        int h[8] = { 22,  12,  42, 348,   0,  30,  20,  45};
        int s[8] = { 88,  92,  94,  92,   0,  20,  65,  95};
        int v[8] = { 24,  12,  98,  96, 100,  82,  18, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 6) { // Tokyo Cyberpunk 2077
        int h[8] = {185, 230, 328, 185,   0, 195, 220, 330};
        int s[8] = { 92,  94,  95,  92,   0,  18,  65,  96};
        int v[8] = { 20,  10,  98,  98, 100,  84,  16, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 7) { // Arctic Frost & Deep Ice
        int h[8] = {205, 215, 190, 175,   0, 205, 210, 188};
        int s[8] = { 76,  84,  70,  85,   0,  15,  50,  90};
        int v[8] = { 26,  12,  98,  96, 100,  86,  20, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    }
    recomputeThemeColorsFromHsv();
}

// Interactive 2D HSV Color Square (Saturation X vs Value/Brightness Y) + Rainbow Sliders Card
static void drawHsvColorSquareCard(uint32_t* fb, int cardX, int cardY, int cardW, int cardH) {
    borderRect(fb, cardX, cardY, cardW, cardH, 2, lerpCol(g_themeBgSecondary, C(10, 16, 28), 128), g_themeTrimPrimary);
    drawTextHDCentered(fb, cardX + cardW / 2, cardY + 8, "ALL-IN-ONE THEME & COLOR STUDIO", g_themeTrimPrimary, false, cardW - 24);

    // 8 Color Swatch Pills across top of card (2 rows of 4)
    const char* shortSlotLabels[NUM_COLOR_SLOTS] = {
        "BG DEEP", "GLASS", "TRIM 1", "TRIM 2",
        "FONT 1",  "FONT 2", "HIGHWAY", "GLOW"
    };
    uint32_t slotCols[NUM_COLOR_SLOTS] = {
        g_themeBgPrimary, g_themeBgSecondary, g_themeTrimPrimary, g_themeTrimSecondary,
        g_themeFontPrimary, g_themeFontSecondary, g_themeHighwayTint, g_themeReceptorGlow
    };

    int colW = (cardW - 32 - 18) / 4;
    for (int s = 0; s < NUM_COLOR_SLOTS; s++) {
        int r = s / 4;
        int c = s % 4;
        int sx = cardX + 16 + c * (colW + 6);
        int sy = cardY + 34 + r * 30;
        bool isAct = (s == g_activeColorSlot);
        borderRect(fb, sx, sy, colW, 25, isAct ? 3 : 1, slotCols[s], isAct ? C(255, 255, 255) : C(75, 85, 99));
        uint32_t txtC = (((slotCols[s] >> 16) & 0xFF) > 160 && ((slotCols[s] >> 8) & 0xFF) > 160) ? C(12, 16, 24) : C(255, 255, 255);
        drawTextCentered(fb, sx + colW / 2, sy + 5, 1, shortSlotLabels[s], txtC);
    }

    int curH = g_themeSlotH[g_activeColorSlot];
    int curS = g_themeSlotS[g_activeColorSlot];
    int curV = g_themeSlotV[g_activeColorSlot];

    // 2D Color Square (cardX + 16, cardY + 102, width 144, height 144)
    // Cached in static RAM so hsvToRgbCol only runs when curH changes (locked 60 FPS!)
    const int sqX = cardX + 16;
    const int sqY = cardY + 102;
    const int sqW = 144;
    const int sqH = 144;

    static uint32_t s_cachedHsvSquare[sqW * sqH];
    static int s_cachedHsvHue = -1;
    if (s_cachedHsvHue != curH) {
        s_cachedHsvHue = curH;
        for (int py = 0; py < sqH; py++) {
            int vVal = 100 - (py * 100) / (sqH - 1);
            uint32_t* sqRow = s_cachedHsvSquare + py * sqW;
            for (int px = 0; px < sqW; px++) {
                int sVal = (px * 100) / (sqW - 1);
                sqRow[px] = hsvToRgbCol(curH, sVal, vVal);
            }
        }
    }

    borderRect(fb, sqX - 2, sqY - 2, sqW + 4, sqH + 4, 2, C(6, 8, 14), C(148, 163, 184));
    for (int py = 0; py < sqH; py++) {
        int yPos = sqY + py;
        if ((unsigned)yPos >= (unsigned)H) continue;
        memcpy(fb + (size_t)yPos * W + sqX, s_cachedHsvSquare + py * sqW, sqW * sizeof(uint32_t));
    }

    // Crosshair reticle at active (curS, curV) inside 2D Color Square
    int retX = sqX + (curS * (sqW - 1)) / 100;
    int retY = sqY + ((100 - curV) * (sqH - 1)) / 100;
    fillEllipseAA(fb, (float)retX, (float)retY, 7.5f, 7.5f, C(0, 0, 0));
    fillEllipseAA(fb, (float)retX, (float)retY, 5.5f, 5.5f, C(255, 255, 255));
    fillEllipseAA(fb, (float)retX, (float)retY, 3.0f, 3.0f, slotCols[g_activeColorSlot]);

    // Rainbow Hue Slider & Precision Saturation/Brightness Sliders
    int barX = cardX + 178;
    int barW = cardW - 194;
    const char* barTitles[3] = { "HUE (COLOR)", "SATURATION", "BRIGHTNESS" };
    int barVals[3] = { curH, curS, curV };
    int barMax[3]  = { 359, 100, 100 };

    for (int b = 0; b < 3; b++) {
        int by = cardY + 100 + b * 50;
        char lbl[48];
        snprintf(lbl, sizeof(lbl), "%s: %d%s", barTitles[b], barVals[b], (b == 0) ? " deg" : "%");
        drawText(fb, barX, by, 1, lbl, C(226, 232, 240));

        int trackY = by + 18;
        borderRect(fb, barX - 2, trackY - 2, barW + 4, 16, 1, C(10, 14, 22), C(100, 116, 139));
        for (int dx = 0; dx < barW; dx++) {
            int pct = (dx * barMax[b]) / std::max(1, barW - 1);
            uint32_t c = (b == 0) ? hsvToRgbCol(pct, 95, 95)
                       : (b == 1) ? hsvToRgbCol(curH, pct, std::max(30, curV))
                                  : hsvToRgbCol(curH, curS, pct);
            vline(fb, barX + dx, trackY, trackY + 12, 1, c);
        }
        int thumbX = barX + (barVals[b] * (barW - 1)) / std::max(1, barMax[b]);
        borderRect(fb, thumbX - 4, trackY - 3, 8, 18, 2, slotCols[g_activeColorSlot], C(255, 255, 255));
    }

    // Active Slot Name & Concise Hex + HSV Readout at bottom of card (Zero truncation!)
    uint32_t actCol = slotCols[g_activeColorSlot];
    char hexBuf[96];
    snprintf(hexBuf, sizeof(hexBuf), "%s: #%02X%02X%02X (H:%d S:%d%% V:%d%%)",
             g_themeSlotNames[g_activeColorSlot],
             (actCol >> 16) & 0xFF, (actCol >> 8) & 0xFF, actCol & 0xFF,
             curH, curS, curV);
    drawTextHDCentered(fb, cardX + cardW / 2, cardY + cardH - 32, hexBuf, g_themeTrimSecondary, false, cardW - 20);
}

// ============================================================================
// REDESIGNED CLONE HERO SCORE, STAR POWER & COMBO ODOMETER BOX HUD
// ============================================================================
// Matches Clone Hero's signature right-side HUD:
//   - Brushed gunmetal score chassis with top song progress bar & bottom SP bar
//   - Overlapping 5-pointed Gold Star rating badge with smooth vertical fill
//   - Attached lower compartment with Multiplier (1x..8x), 10-note streak progress
//     arc/dots, Full Combo (FC) gold crown ring, and 4-cell digital combo odometer
static void drawCloneHeroScoreBoxHUD(uint32_t* fb, const Game& g, const Chart& chart, double now) {
    (void)chart;
    // High-framerate kinetic animation state for odometer roll, combo hit-pulse, and smooth rail gauges
    static int   s_lastCombo   = 0;
    static float s_comboPulse  = 0.0f;
    static float s_smoothCombo = 0.0f;
    static float s_smoothRock  = 70.0f;

    if (g.combo != s_lastCombo) {
        if (g.combo > s_lastCombo) s_comboPulse = 1.0f;
        s_lastCombo = g.combo;
    }
    s_comboPulse *= 0.86f;
    if (s_comboPulse < 0.01f) s_comboPulse = 0.0f;

    if (g.combo == 0) {
        s_smoothCombo = 0.0f;
    } else {
        s_smoothCombo += ((float)g.combo - s_smoothCombo) * 0.38f;
        if (std::fabs((float)g.combo - s_smoothCombo) < 0.05f) s_smoothCombo = (float)g.combo;
    }
    s_smoothRock += ((float)g.rockMeter - s_smoothRock) * 0.18f;

    int baseMult = g.baseMultiplier();
    int mult = g.activeMultiplier();
    float beatPulse = 0.5f + 0.5f * fastSin((float)(now * 10.0));

    // Helper: compute exact left & right outer edge of the perspective highway at scanline Y
    auto getHighwayEdgesAtY = [&](int y, int& outLeftRailX, int& outRightRailX, int& outRailW) {
        double p = (double)(y - HORIZON_Y) / (double)(HIT_Y - HORIZON_Y);
        int curW = TOP_W + (int)((BOT_W - TOP_W) * p);
        int curX0 = (W - curW) / 2;
        outRailW = std::max(8, (int)(7 + 18 * p));
        outLeftRailX  = curX0 - outRailW;
        outRightRailX = curX0 + curW;
    };

    // =========================================================================
    // 1. LEFT HIGHWAY RAIL: ULTRA-MODERN 3D EMERALD PLASMA ROCK METER TUBE
    //    Runs along the lower-left highway rail (y = 592 .. 884) with diamond-cut
    //    titanium end-caps, 12 illuminated chambers, laser scale ticks & dual-core plasma!
    // =========================================================================
    const int railTopY = 592;
    const int railBotY = 884;
    const int railSpan = railBotY - railTopY;
    double rockNorm = std::clamp((double)s_smoothRock / 100.0, 0.0, 1.0);
    int rockFillTopY = railBotY - (int)(railSpan * rockNorm);

    uint32_t rockBaseCol = (s_smoothRock < 30.0f) ? C(239, 68, 68)
                         : (s_smoothRock < 55.0f) ? C(250, 204, 21)
                                                  : C(16, 185, 129);
    uint32_t rockBrightCol = (s_smoothRock < 30.0f) ? C(254, 202, 202)
                           : (s_smoothRock < 55.0f) ? C(254, 249, 195)
                                                    : C(167, 243, 208);
    uint32_t rockDeepCol = (s_smoothRock < 30.0f) ? C(88, 12, 16)
                         : (s_smoothRock < 55.0f) ? C(92, 58, 6)
                                                  : C(6, 48, 32);

    for (int y = railTopY - 9; y <= railBotY + 9; y++) {
        int lx = 0, rx = 0, rw = 12;
        getHighwayEdgesAtY(y, lx, rx, rw);
        int tubeW = std::max(20, rw + 14);
        int x0 = lx - 13;

        uint32_t* row = fb + (size_t)y * W;

        // Top & Bottom Diamond-Cut Titanium End-Cap Housings with Neon Collar Ring
        if (y < railTopY || y > railBotY) {
            bool isCapRim = (y == railTopY - 9 || y == railTopY - 1 || y == railBotY + 1 || y == railBotY + 9);
            bool isNeonCollar = (y == railTopY - 4 || y == railBotY + 4);
            float invCapW = 1.0f / (float)std::max(1, tubeW + 5);
            for (int dx = -3; dx < tubeW + 3; dx++) {
                int px = x0 + dx;
                if ((unsigned)px >= (unsigned)W) continue;
                float u = (float)(dx + 3) * invCapW;
                float cyl = 4.0f * u * (1.0f - u);
                uint32_t capCol = isNeonCollar
                    ? lerpCol(rockDeepCol, rockBrightCol, (int)(cyl * 255.0f))
                    : (isCapRim
                        ? lerpCol(C(30, 38, 52), C(248, 250, 255), (int)(cyl * 255.0f))
                        : lerpCol(C(14, 18, 28), C(182, 196, 218), (int)(cyl * cyl * 255.0f)));
                row[px] = capCol;
            }
            continue;
        }

        int relY = railBotY - y;
        bool isLit = (y >= rockFillTopY);
        int chamberMod = relY % 24;
        bool isChamberRing = (chamberMod == 0 || chamberMod == 1);
        bool isSubRib      = ((relY % 6) == 0);
        bool isZone30Clasp = std::abs(relY - (railSpan * 30) / 100) <= 2;
        bool isZone55Clasp = std::abs(relY - (railSpan * 55) / 100) <= 2;

        // Outer left laser-etched telemetry scale tick marks & metallic housing shadow
        if (x0 - 7 >= 0) {
            blendPx(fb, x0 - 1, y, C(4, 8, 16), 225);
            if (isChamberRing || isZone30Clasp || isZone55Clasp) {
                uint32_t tickCol = isZone30Clasp ? C(248, 113, 113)
                                 : isZone55Clasp ? C(250, 204, 21)
                                 : (isLit ? rockBrightCol : C(148, 163, 184));
                int tickLen = (isZone30Clasp || isZone55Clasp) ? 7 : 5;
                for (int tx = x0 - tickLen; tx < x0 - 1; tx++) {
                    if ((unsigned)tx < (unsigned)W) row[tx] = tickCol;
                }
            }
        }

        // Multi-pixel outer emerald bioluminescent aura when lit
        if (isLit) {
            blendPx(fb, x0 - 2, y, rockBaseCol, (int)(120.0f + 65.0f * beatPulse));
            blendPx(fb, x0 - 3, y, rockBaseCol, 65);
            blendPx(fb, x0 - 4, y, rockBaseCol, 28);
        }

        float plasmaWave = 0.5f + 0.5f * fastSin((float)y * 0.11f - (float)now * 18.0f);
        uint32_t corePulse = lerpCol(rockBaseCol, rockBrightCol, (int)(plasmaWave * 195.0f));
        float invTubeW = 1.0f / (float)std::max(1, tubeW - 1);

        for (int dx = 0; dx < tubeW; dx++) {
            int px = x0 + dx;
            if ((unsigned)px >= (unsigned)W) continue;
            float u = (float)dx * invTubeW;
            float cyl = 4.0f * u * (1.0f - u);

            // Outer 2px armored titanium-chrome bezel walls on left & right of tube
            if (dx == 0 || dx == tubeW - 1) {
                row[px] = C(14, 20, 32);
            } else if (dx == 1 || dx == tubeW - 2) {
                row[px] = isLit ? lerpCol(C(176, 192, 214), rockBrightCol, 145) : C(148, 163, 184);
            } else if (dx == 2 || dx == tubeW - 3) {
                row[px] = C(10, 14, 22);
            } else if (isZone30Clasp) {
                row[px] = lerpCol(C(120, 24, 28), C(254, 202, 202), (int)(cyl * 245.0f));
            } else if (isZone55Clasp) {
                row[px] = lerpCol(C(120, 82, 12), C(254, 240, 138), (int)(cyl * 245.0f));
            } else if (isChamberRing) {
                row[px] = lerpCol(C(12, 16, 24), C(148, 163, 184), (int)(cyl * 230.0f));
            } else if (isLit) {
                uint32_t c = lerpCol(rockDeepCol, corePulse, (int)(cyl * 255.0f));
                float centerDist = std::fabs(u - 0.50f);
                if (centerDist < 0.25f) {
                    float coreT = 1.0f - centerDist * 4.0f;
                    c = lerpCol(c, rockBrightCol, (int)(coreT * 230.0f));
                    if (centerDist < 0.11f) {
                        c = lerpCol(c, C(255, 255, 255), (int)((1.0f - centerDist * 9.09f) * 235.0f));
                    }
                }
                if (u >= 0.18f && u <= 0.34f) {
                    float specT = 1.0f - std::fabs(u - 0.26f) * 12.5f;
                    c = lerpCol(c, C(255, 255, 255), (int)(specT * 205.0f));
                }
                if (isSubRib) {
                    c = lerpCol(c, rockDeepCol, 48);
                }
                row[px] = c;
            } else {
                uint32_t darkTube = lerpCol(C(6, 10, 16), isSubRib ? C(16, 22, 32) : C(30, 42, 58), (int)(cyl * 225.0f));
                if (u >= 0.20f && u <= 0.32f) {
                    darkTube = lerpCol(darkTube, C(125, 145, 172), 110);
                }
                row[px] = lerpCol(row[px], darkTube, 240);
            }
        }
    }
    // Bright glowing 3D beacon meniscus lens at the top of the Left-Rail Rock Meter
    {
        int lx = 0, rx = 0, rw = 12;
        getHighwayEdgesAtY(rockFillTopY, lx, rx, rw);
        int tubeW = std::max(20, rw + 14);
        float tipCx = (float)(lx - 13) + tubeW * 0.5f;
        float tipCy = (float)rockFillTopY;
        fillEllipseAA(fb, tipCx, tipCy, 22.0f, 14.0f, rockBaseCol, 165);
        fillEllipseAA(fb, tipCx, tipCy, 13.0f, 8.0f, rockBrightCol, 245);
        fillEllipseAA(fb, tipCx, tipCy, 6.5f,  4.2f, C(255, 255, 255), 255);
    }

    // =========================================================================
    // 2. RIGHT HIGHWAY RAIL: ULTRA-MODERN 3D SAPPHIRE STAR POWER CAPACITOR TUBE
    //    Sculpted 6-bulb sapphire/cyan crystal tube with diamond-cut end-caps,
    //    golden 50% Overdrive clasp, electric plasma waves & outer aura!
    // =========================================================================
    const double spPct = std::clamp(g.starPower / 100.0, 0.0, 1.0);
    int spFillTopY = railBotY - (int)(railSpan * spPct);
    bool spReadyOrActive = (g.spActive || g.starPower >= 50.0);

    for (int y = railTopY - 9; y <= railBotY + 9; y++) {
        int lx = 0, rx = 0, rw = 12;
        getHighwayEdgesAtY(y, lx, rx, rw);
        int tubeW = std::max(20, rw + 14);
        int x0 = rx - 1;

        uint32_t* row = fb + (size_t)y * W;

        // Top & Bottom Diamond-Cut Titanium End-Cap Housings
        if (y < railTopY || y > railBotY) {
            bool isCapRim = (y == railTopY - 9 || y == railTopY - 1 || y == railBotY + 1 || y == railBotY + 9);
            bool isNeonCollar = (y == railTopY - 4 || y == railBotY + 4);
            float invCapW = 1.0f / (float)std::max(1, tubeW + 5);
            uint32_t rimTint = spReadyOrActive ? C(186, 238, 255) : C(238, 244, 252);
            for (int dx = -3; dx < tubeW + 3; dx++) {
                int px = x0 + dx;
                if ((unsigned)px >= (unsigned)W) continue;
                float u = (float)(dx + 3) * invCapW;
                float cyl = 4.0f * u * (1.0f - u);
                uint32_t capCol = isNeonCollar
                    ? lerpCol(C(6, 48, 92), C(125, 211, 252), (int)(cyl * 255.0f))
                    : (isCapRim
                        ? lerpCol(C(24, 34, 52), rimTint, (int)(cyl * 255.0f))
                        : lerpCol(C(14, 22, 36), C(172, 192, 218), (int)(cyl * cyl * 255.0f)));
                row[px] = capCol;
            }
            continue;
        }

        bool isLit = (y >= spFillTopY);
        int relY = railBotY - y;
        bool isHalfMarker = std::abs(relY - railSpan / 2) <= 2;
        int bulbMod = relY % 48;
        bool isBulbRing = (bulbMod < 3);
        bool isCoilLine = ((relY % 8) == 0);

        // Outer right graduated scale ticks & golden 50% threshold clasp
        if (x0 + tubeW + 7 < W) {
            if (isHalfMarker || isBulbRing) {
                uint32_t tickCol = isHalfMarker ? C(253, 224, 71)
                                 : (isLit ? C(125, 211, 252) : C(148, 163, 184));
                int tickLen = isHalfMarker ? 8 : 5;
                for (int tx = x0 + tubeW + 1; tx < x0 + tubeW + 1 + tickLen; tx++) {
                    if ((unsigned)tx < (unsigned)W) row[tx] = tickCol;
                }
            }
        }

        float energyWave = 0.5f + 0.5f * fastSin((float)y * 0.11f - (float)now * 26.0f);
        float bulbCurve  = fastSin(((float)bulbMod * 0.0208333f) * 3.14159265f);
        uint32_t midCyan = spReadyOrActive
            ? lerpCol(C(14, 165, 233), C(165, 243, 252), (int)(energyWave * 255.0f))
            : C(14, 165, 233);
        float invTubeW = 1.0f / (float)std::max(1, tubeW - 1);

        for (int dx = 0; dx < tubeW; dx++) {
            int px = x0 + dx;
            if ((unsigned)px >= (unsigned)W) continue;
            float u = (float)dx * invTubeW;
            float cyl = 4.0f * u * (1.0f - u);

            if (dx == 0 || dx == tubeW - 1) {
                row[px] = C(14, 22, 36);
            } else if (dx == 1 || dx == tubeW - 2) {
                row[px] = spReadyOrActive ? C(186, 230, 253) : C(148, 163, 184);
            } else if (dx == 2 || dx == tubeW - 3) {
                row[px] = C(8, 14, 24);
            } else if (isHalfMarker) {
                row[px] = lerpCol(C(146, 64, 14), C(254, 240, 138), (int)(cyl * 255.0f));
            } else if (isBulbRing) {
                row[px] = lerpCol(C(12, 20, 34), C(162, 182, 210), (int)(cyl * 240.0f));
            } else if (isLit) {
                uint32_t deepBlue = C(6, 42, 84);
                uint32_t c = lerpCol(deepBlue, midCyan, (int)(cyl * (0.75f + 0.25f * bulbCurve) * 255.0f));
                float centerDist = std::fabs(u - 0.50f);
                if (centerDist < 0.26f) {
                    float coreT = (1.0f - centerDist * 3.846f) * (0.65f + 0.35f * bulbCurve);
                    c = lerpCol(c, C(224, 248, 255), (int)(coreT * (spReadyOrActive ? 250.0f : 210.0f)));
                    if (centerDist < 0.11f) {
                        c = lerpCol(c, C(255, 255, 255), (int)((1.0f - centerDist * 9.09f) * 245.0f));
                    }
                }
                if (u >= 0.64f && u <= 0.78f) {
                    float specT = 1.0f - std::fabs(u - 0.71f) * 14.2857f;
                    c = lerpCol(c, C(255, 255, 255), (int)(specT * 205.0f));
                }
                if (isCoilLine) {
                    c = lerpCol(c, C(2, 64, 118), 45);
                }
                row[px] = c;
            } else {
                uint32_t darkChamber = lerpCol(C(5, 10, 20), isCoilLine ? C(14, 24, 42) : C(28, 48, 74), (int)(cyl * 225.0f));
                if (u >= 0.64f && u <= 0.76f) {
                    darkChamber = lerpCol(darkChamber, C(110, 140, 178), 110);
                }
                row[px] = lerpCol(row[px], darkChamber, 240);
            }
        }
        // Multi-pixel outer cyan plasma aura when Star Power is charged (>= 50%) or active
        if (isLit && spReadyOrActive) {
            blendPx(fb, x0 + tubeW + 1, y, C(56, 189, 248), (int)(160.0f + 75.0f * beatPulse));
            blendPx(fb, x0 + tubeW + 2, y, C(56, 189, 248), (int)(95.0f + 55.0f * beatPulse));
            blendPx(fb, x0 + tubeW + 3, y, C(14, 165, 233), 55);
        }
    }
    if (spPct > 0.02) {
        int lx = 0, rx = 0, rw = 12;
        getHighwayEdgesAtY(spFillTopY, lx, rx, rw);
        int tubeW = std::max(20, rw + 14);
        float tipCx = (float)(rx - 1) + tubeW * 0.5f;
        float tipCy = (float)spFillTopY;
        fillEllipseAA(fb, tipCx, tipCy, 22.0f, 13.5f, C(56, 189, 248), 185);
        fillEllipseAA(fb, tipCx, tipCy, 12.0f, 7.5f,  C(224, 248, 255), 250);
        fillEllipseAA(fb, tipCx, tipCy, 6.0f,  4.0f,  C(255, 255, 255), 255);
    }

    // =========================================================================
    // 3. RIGHT HIGHWAY RAIL: 10-PIP 3D JEWEL STREAK STRIP & MULTIPLIER ORB ("x4")
    //    Positioned with clean breathing room away from the right highway rail!
    // =========================================================================
    uint32_t multOrbCol = g.spActive ? C(56, 189, 248) :
                          (baseMult >= 4) ? C(168, 85, 247) :
                          (baseMult == 3) ? C(59, 130, 246) :
                          (baseMult == 2) ? C(234, 179, 8)  : C(148, 163, 184);
    uint32_t multGlowCol = g.spActive ? C(224, 248, 255) :
                           (baseMult >= 4) ? C(233, 213, 255) :
                           (baseMult == 3) ? C(191, 219, 254) :
                           (baseMult == 2) ? C(254, 240, 138) : C(241, 245, 249);

    // 10-Pip 3D Beveled Jewel Streak Strip climbing along the right highway rail (y = 468 .. 576)
    int streakPips = g.multiplierPips();
    for (int p = 0; p < 10; p++) {
        int pipTopY = 568 - p * 10;
        int pipBotY = pipTopY + 7;
        bool isLit = (p < streakPips);
        for (int py = pipTopY; py <= pipBotY; py++) {
            int lx = 0, rx = 0, rw = 10;
            getHighwayEdgesAtY(py, lx, rx, rw);
            int px0 = rx + rw + 6;
            int pw = 14;
            for (int dx = 0; dx < pw; dx++) {
                int px = px0 + dx;
                if ((unsigned)px >= (unsigned)W) continue;
                if (dx == 0 || dx == pw - 1 || py == pipTopY || py == pipBotY) {
                    fb[(size_t)py * W + px] = isLit ? C(245, 235, 255) : C(82, 98, 120);
                } else if (isLit) {
                    uint32_t pipBase = g.spActive ? C(14, 165, 233) : multOrbCol;
                    uint32_t pipHi   = g.spActive ? C(224, 248, 255) : multGlowCol;
                    fb[(size_t)py * W + px] = (py == pipTopY + 1 || dx == 2) ? pipHi : pipBase;
                } else {
                    fb[(size_t)py * W + px] = C(14, 20, 32);
                }
            }
        }
    }

    // Circular 3D Multiplier Orb positioned with generous clearance from the highway & streak pips
    int orbAnchorL = 0, orbAnchorR = 0, orbAnchorW = 12;
    getHighwayEdgesAtY(548, orbAnchorL, orbAnchorR, orbAnchorW);
    float orbCx = (float)(orbAnchorR + orbAnchorW + 76);
    float orbCy = 548.0f;
    float orbR  = 38.0f + s_comboPulse * 3.2f;

    // Sleek horizontal titanium mounting strut connecting streak ladder to Multiplier Orb
    hline(fb, orbAnchorR + orbAnchorW + 20, (int)(orbCx - orbR), (int)orbCy - 2, 4, C(24, 32, 48));
    hline(fb, orbAnchorR + orbAnchorW + 20, (int)(orbCx - orbR), (int)orbCy - 1, 2, multOrbCol);

    // Outer ambient glow + diamond-cut titanium ring + glossy obsidian sphere interior
    fillEllipseAA(fb, orbCx, orbCy, orbR + 11.0f, orbR + 11.0f, multOrbCol, (int)(105.0f + s_comboPulse * 95.0f));
    fillEllipseAA(fb, orbCx, orbCy + 3.0f, orbR + 3.5f, orbR + 3.5f, C(4, 6, 12), 235);
    fillEllipseAA(fb, orbCx, orbCy, orbR, orbR, C(242, 248, 255), 255);
    fillEllipseAA(fb, orbCx, orbCy, orbR - 2.4f, orbR - 2.4f, C(46, 56, 74), 255);
    fillEllipseAA(fb, orbCx, orbCy, orbR - 4.5f, orbR - 4.5f, multOrbCol, 255);
    fillEllipseAA(fb, orbCx, orbCy, orbR - 8.2f, orbR - 8.2f, C(6, 10, 22), 255);
    // Inner colored lower crescent reflection + top glass specular highlight
    fillEllipseAA(fb, orbCx, orbCy + 9.0f, orbR - 10.5f, (orbR - 10.5f) * 0.65f, multOrbCol, 175);
    fillEllipseAA(fb, orbCx - 7.5f, orbCy - 13.0f, 15.0f, 8.0f, C(255, 255, 255), 155);

    char multNumStr[8];
    snprintf(multNumStr, sizeof(multNumStr), "%d", mult);
    drawTextHD(fb, (int)orbCx - 22, (int)orbCy - 10, "x", multGlowCol, false);
    drawTextHD(fb, (int)orbCx - 3,  (int)orbCy - 19, multNumStr, C(0, 0, 0), true);
    drawTextHD(fb, (int)orbCx - 5,  (int)orbCy - 21, multNumStr, C(255, 255, 255), true);

    // =========================================================================
    // 4. BOTTOM-RIGHT GH5 / MACOS LIQUID GLASS SCORE CAPSULE, STAR & ODOMETER
    // =========================================================================
    const int sbX = 1396;
    const int sbY = 796;
    const int sbW = 324;
    const int sbH = 50;

    // 4A. Attached Lower 4-Cell Precision Rolling-Drum Odometer Box (x = 1468, y = 844, w = 192, h = 44)
    const int odoX = sbX + 72;
    const int odoY = sbY + sbH - 2;
    const int odoW = 192;
    const int odoH = 44;

    // Outer diamond-cut titanium & neon trim frame for lower odometer
    uint32_t odoAccent = g.spActive ? C(56, 189, 248) : C(245, 158, 11);
    drawLiquidGlassBox(fb, odoX - 4, odoY, odoW + 8, odoH + 4, 9, 2, C(6, 10, 18), C(182, 196, 218), 250);
    gradRectV(fb, odoX, odoY + 2, odoW, odoH - 2, C(8, 12, 20), C(24, 30, 42));
    hline(fb, odoX + 3, odoX + odoW - 3, odoY + odoH, 2, odoAccent);

    int clampedCombo = std::min(9999, g.combo);
    char comboDigits[8];
    snprintf(comboDigits, sizeof(comboDigits), "%4d", clampedCombo);
    float rollFrac = std::clamp((float)g.combo - s_smoothCombo, -1.0f, 1.0f);
    int cellW = odoW / 4;

    for (int d = 0; d < 4; d++) {
        int cx = odoX + d * cellW;
        // 3D Cylindrical vertical drum shading inside each digit tumbler wheel
        for (int py = 3; py < odoH - 3; py++) {
            float ny = (float)(py - 3) / (float)std::max(1, odoH - 7);
            float cyl = 4.0f * ny * (1.0f - ny);
            uint32_t drumCol = lerpCol(C(4, 6, 12), C(40, 48, 66), (int)(cyl * 255.0f));
            hline(fb, cx + 2, cx + cellW - 2, odoY + py, 1, drumCol);
        }
        // Top & bottom curved crystal reflection bands on each tumbler wheel
        hlineAlpha(fb, cx + 3, cx + cellW - 3, odoY + 6, 2, C(255, 255, 255), 52);
        hlineAlpha(fb, cx + 3, cx + cellW - 3, odoY + odoH - 6, 1, odoAccent, 68);
        if (d > 0) {
            vline(fb, cx, odoY + 2, odoY + odoH - 2, 2, C(4, 6, 10));
            vline(fb, cx + 1, odoY + 4, odoY + odoH - 4, 1, C(118, 134, 158));
        }
        char chDig = comboDigits[d];
        if (chDig != ' ') {
            bool rolling = (d == 3) || (d == 2 && (g.combo % 10 == 0) && g.combo > 0);
            int yRoll = rolling ? (int)(rollFrac * 8.0f) : 0;
            char digStr[2] = { chDig, '\0' };
            uint32_t amberCol = g.spActive
                ? C(165, 243, 252)
                : lerpCol(C(251, 191, 36), C(255, 251, 235), (int)(s_comboPulse * 215.0f));
            int dy = std::clamp(odoY + 9 + yRoll, odoY + 2, odoY + odoH - 26);
            drawTextHDCentered(fb, cx + cellW / 2 + 1, dy + 1, digStr, C(0, 0, 0), false);
            drawTextHDCentered(fb, cx + cellW / 2,     dy,     digStr, amberCol, false);
        } else {
            // Subtle dim '0' ghost wheel on leading unused digits for authentic mechanical odometer look
            drawTextHDCentered(fb, cx + cellW / 2, odoY + 9, "0", C(36, 44, 60), false);
        }
    }

    // 4B. Top Horizontal Brushed-Titanium & Liquid Glass Score Capsule ("79,434")
    uint32_t sbTrim = g.spActive ? C(56, 189, 248) : C(212, 222, 238);
    drawLiquidGlassBox(fb, sbX - 4, sbY - 4, sbW + 8, sbH + 8, 12, 2, C(12, 16, 26), sbTrim, 250);
    gradRectV(fb, sbX, sbY, sbW, sbH / 2, C(68, 78, 96), C(16, 20, 30));
    gradRectV(fb, sbX, sbY + sbH / 2, sbW, sbH - sbH / 2, C(8, 12, 20), C(38, 46, 62));
    hlineAlpha(fb, sbX + 6, sbX + sbW - 6, sbY + 2, 2, C(255, 255, 255), 180);
    hlineAlpha(fb, sbX + 6, sbX + sbW - 6, sbY + sbH - 2, 2, g.spActive ? C(56, 189, 248) : C(148, 163, 184), 175);

    char scoreStr[32];
    formatCommaScoreBuf(g.score, scoreStr, sizeof(scoreStr));
    drawTextHDRight(fb, sbX + sbW - 56, sbY + 8, scoreStr, C(0, 0, 0), true, sbW - 68);
    drawTextHDRight(fb, sbX + sbW - 58, sbY + 6, scoreStr, C(255, 255, 255), true, sbW - 68);

    // 4C. Overlapping 5-Pointed 3D 10-Facet Gold Star on the Right End of the Score Box
    double starProgress = 0.0;
    int curStars = g.getStarRating(&starProgress);
    int starCx = sbX + sbW - 6;
    int starCy = sbY + sbH / 2 + 2;
    fillEllipseAA(fb, (float)starCx, (float)starCy, 54.0f, 54.0f, g.spActive ? C(56, 189, 248) : C(250, 204, 21), 95);
    fillEllipseAA(fb, (float)starCx, (float)starCy, 39.0f, 39.0f, C(254, 240, 138), 115);
    drawGoldStarEmblem(fb, starCx, starCy, starProgress,
                       C(217, 119, 6), C(254, 240, 138), C(28, 22, 12));
    if (curStars > 0) {
        fillEllipseAA(fb, (float)starCx, (float)starCy, 16.5f, 16.5f, C(12, 16, 24), 235);
        fillEllipseAA(fb, (float)starCx, (float)starCy, 14.0f, 14.0f, C(28, 20, 8), 245);
        char starNumBuf[8];
        snprintf(starNumBuf, sizeof(starNumBuf), "%d", curStars);
        drawTextHDCentered(fb, starCx + 1, starCy - 13, starNumBuf, C(0, 0, 0), false);
        drawTextHDCentered(fb, starCx,     starCy - 14, starNumBuf, C(255, 255, 255), false);
    }
}

static stage::Lyrics g_lyrics;
static FrameTimes g_frameTimes;

static const int NUM_HIGHWAYS = 21;
struct HighwaySkinDef {
    const char* name;
    const char* fileMain;
    const char* fileAlt;
    const char* fileOrig;
};

static const HighwaySkinDef g_highwaySkins[NUM_HIGHWAYS] = {
    { "VelocityColor",     "VelocityColor.jpg",     "velocitycolor.jpg",     "VelocityColor_7d0fef2b.jpg" },
    { "mA.I.nia",          "mA.I.nia.jpg",          "mA.I.nia.png",          "mA.I.nia_77db3120.png" },
    { "Electric",          "Electric.jpg",          "electric.jpg",          "electric_b7cf0828.jpg" },
    { "Floral-2",          "Floral-2.jpg",          "floral-2.jpg",          "Floral-2_4306e828.jpg" },
    { "Floral-1",          "Floral-1.jpg",          "floral-1.jpg",          "Floral-1_62771e7f.jpg" },
    { "Transparent",       "Transparent.png",       "transparent.png",       "Transparent_f5997ba3.png" },
    { "Rainbow_Border",    "Rainbow_Border.jpg",    "Rainbow_Border.png",    "Rainbow_Border_ae17cfd5.png" },
    { "Pink_Border",       "Pink_Border.jpg",       "pink_border.jpg",       "Pink_Border_2de4a07a.jpg" },
    { "Cracked",           "Cracked.jpg",           "cracked.jpg",           "Cracked_0cdc06dc.jpg" },
    { "Velocity",          "Velocity.jpg",          "velocity.jpg",          "Velocity_e80521f2.jpg" },
    { "SmokeHero",         "SmokeHero.jpg",         "smokehero.jpg",         "smokehero_a3e0c47d.jpg" },
    { "PinkLaser",         "PinkLaser.jpg",         "pnklzr.jpg",            "pnklzr_125d0d2b.jpg" },
    { "Christmas06",       "Christmas06.jpg",       "christmas06.jpg",       "Christmas06_1ef548bb.jpg" },
    { "RoyalCarpet",       "RoyalCarpet.jpg",       "royalcarpet.jpg",       "RoyalCarpet_3d8a3075.jpg" },
    { "Overdose",          "Overdose.jpg",          "overdose.jpg",          "Overdose_4659dbc7.jpg" },
    { "Cosmic-3",          "Cosmic-3.jpg",          "cosmic-3.jpg",          "Cosmic-3_dcd4c585.jpg" },
    { "Cosmic-1",          "Cosmic-1.jpg",          "cosmic-1.jpg",          "Cosmic-1_2f1c635f.jpg" },
    { "Cosmic-2",          "Cosmic-2.jpg",          "cosmic-2.jpg",          "Cosmic-2_db57466a.jpg" },
    { "Metallic",          "Metallic.jpg",          "metallic.jpg",          "Metallic_02eeec5b.jpg" },
    { "FlowerPower",       "FlowerPower.jpg",       "flowerpower.jpg",       "FlowerPower_81645027.jpg" },
    { "FatTony-Fretboard", "FatTony.jpg",           "FatTony-Fretboard.jpg", "FatTony-Fretboard_6586f517.jpg" }
};

static bool loadHighwayTextureFile(int skinIdx, unsigned char** outRgba, int* outW, int* outH) {
    *outRgba = nullptr; *outW = 0; *outH = 0;
    if (skinIdx < 0 || skinIdx >= NUM_HIGHWAYS || skinIdx == 5) return false; // 5 = Transparent

    const char* dirs[] = {
        "/app0/assets/highways/",
        "/data/GH/highways/",
        "/data/GH_highways/",
        "/mnt/usb0/GH/highways/",
        "/mnt/usb0/GH_highways/"
    };
    const HighwaySkinDef& def = g_highwaySkins[skinIdx];
    const char* names[3] = { def.fileMain, def.fileAlt, def.fileOrig };

    for (const char* d : dirs) {
        for (int n = 0; n < 3; n++) {
            std::string full = std::string(d) + names[n];
            int w = 0, h = 0, ch = 0;
            unsigned char* data = stbi_load(full.c_str(), &w, &h, &ch, 4);
            if (data && w > 0 && h > 0) {
                *outRgba = data; *outW = w; *outH = h;
                return true;
            }
            if (data) stbi_image_free(data);
        }
    }
    return false;
}

// High-Precision Procedural Shader for all 21 Custom Highways (also used for instant preview & fallback)
static uint32_t sampleProceduralHighwaySkin(int skinIdx, float u, float v) {
    skinIdx = ((skinIdx % NUM_HIGHWAYS) + NUM_HIGHWAYS) % NUM_HIGHWAYS;
    switch (skinIdx) {
        case 0: // VelocityColor: Dark geometric constellation mesh with colored fret nodes
        case 9: { // Velocity: Monochrome dark geometric wireframe constellation mesh
            uint32_t bg = C(14, 15, 18);
            float gx = u * 4.0f, gy = v * 7.0f;
            float fx = gx - (float)std::floor(gx), fy = gy - (float)std::floor(gy);
            float d1 = (float)std::fabs(fx - fy);
            float d2 = (float)std::fabs(fx + fy - 1.0f);
            float d3 = (fx < 1.0f - fx) ? fx : (1.0f - fx);
            float d4 = (fy < 1.0f - fy) ? fy : (1.0f - fy);
            float m12 = (d1 < d2) ? d1 : d2;
            float m34 = (d3 < d4) ? d3 : d4;
            float minLine = (m12 < m34) ? m12 : m34;
            if (minLine < 0.032f) {
                int alpha = (int)((1.0f - minLine / 0.032f) * 78.0f);
                bg = lerpCol(bg, C(110, 118, 130), alpha);
            }
            float vxDist = (float)std::sqrt((fx - 0.5f) * (fx - 0.5f) + (fy - 0.5f) * (fy - 0.5f));
            if (vxDist < 0.085f) {
                int cellId = ((int)std::floor(gx) * 7 + (int)std::floor(gy) * 13) % 5;
                uint32_t nodeCols[5] = { C(34, 197, 94), C(239, 68, 68), C(250, 204, 21), C(59, 130, 246), C(249, 115, 22) };
                uint32_t nCol = (skinIdx == 0) ? nodeCols[cellId] : C(185, 195, 210);
                int a = (int)((1.0f - vxDist / 0.085f) * 235.0f);
                bg = lerpCol(bg, nCol, a);
            }
            return bg;
        }
        case 1: { // mA.I.nia: Neon rainbow digital rain matrix droplets on black
            float cols = 16.0f, rows = 28.0f;
            float cx = u * cols, cy = v * rows;
            int colIdx = (int)std::floor(cx);
            float fx = (cx - (float)std::floor(cx)) - 0.5f;
            float phase = (float)std::fmod(cy + (colIdx * 3.7f), 2.0f);
            float fy = (phase - 0.8f);
            float dist = (float)std::sqrt(fx * fx * 3.2f + fy * fy * 1.4f);
            if (dist < 0.48f) {
                uint32_t rainCol;
                if (v < 0.30f) rainCol = lerpCol(C(14, 165, 233), C(52, 211, 153), (int)(v / 0.30f * 255.0f));
                else if (v < 0.60f) rainCol = lerpCol(C(52, 211, 153), C(250, 204, 21), (int)((v - 0.30f) / 0.30f * 255.0f));
                else rainCol = lerpCol(C(244, 63, 94), C(217, 70, 239), (int)((v - 0.60f) / 0.40f * 255.0f));
                int a = (int)((1.0f - dist / 0.48f) * 245.0f);
                return lerpCol(C(4, 6, 16), rainCol, a);
            }
            return C(4, 6, 16);
        }
        case 2: { // Electric: Glowing electric blue lightning bolt on midnight black
            float boltCenter = (v < 0.48f) ? (0.85f - v * 1.15f) : (0.15f + (1.0f - v) * 1.15f);
            float dist = (float)std::fabs(u - boltCenter);
            if (dist < 0.14f) {
                float glow = 1.0f - dist / 0.14f;
                uint32_t c = lerpCol(C(3, 12, 42), C(37, 99, 235), (int)(glow * 255.0f));
                if (dist < 0.025f) c = lerpCol(c, C(147, 197, 253), (int)((1.0f - dist / 0.025f) * 240.0f));
                return c;
            }
            return C(2, 4, 14);
        }
        case 3: // Floral-2: Dark vintage botanical floral vines II
        case 4: { // Floral-1: Rich crimson/amber botanical floral tapestry I
            float p1 = (float)(std::sin(u * 14.0f + std::cos(v * 18.0f) * 2.0f) * std::cos(v * 16.0f - u * 9.0f));
            uint32_t darkBg = (skinIdx == 3) ? C(18, 16, 22) : C(14, 12, 18);
            if (p1 > 0.35f) {
                float t = (p1 - 0.35f) / 0.65f;
                uint32_t petal = (skinIdx == 3)
                    ? lerpCol(C(110, 58, 78), C(215, 125, 110), (int)(t * 255.0f))
                    : lerpCol(C(145, 38, 65), C(235, 95, 82), (int)(t * 255.0f));
                return lerpCol(darkBg, petal, (int)(t * 210.0f));
            }
            return darkBg;
        }
        case 5: // Transparent
            return C(6, 10, 18);
        case 6: // Rainbow_Border: Pitch black highway deck (rainbow is on side borders)
            return C(4, 4, 6);
        case 7: // Pink_Border: Pitch black highway deck (hot pink is on side borders)
            return C(4, 4, 6);
        case 8: { // Cracked: Dark shattered obsidian with gold kintsugi cracks
            float crackPath = 0.5f + 0.18f * (float)std::sin(v * 11.0f) + 0.08f * (float)std::cos(v * 27.0f);
            float branch = 0.5f - (v - 0.35f) * 1.4f + 0.05f * (float)std::sin(u * 19.0f);
            float d = std::min((float)std::fabs(u - crackPath), (v > 0.25f && v < 0.55f) ? (float)std::fabs(u - branch) : 1.0f);
            if (d < 0.018f) return C(4, 4, 4);
            if (d < 0.032f) return C(145, 110, 32);
            return C(16, 16, 18);
        }
        case 10: { // SmokeHero: Deep electric-blue swirling smoke wisps on black
            float swirl = (float)(std::sin(u * 6.5f + v * 9.0f + std::sin(v * 5.0f) * 2.2f) *
                          std::cos(u * 4.5f - v * 7.5f));
            if (swirl > 0.0f) {
                int a = (int)(swirl * swirl * 210.0f);
                return lerpCol(C(2, 3, 10), C(24, 58, 225), a);
            }
            return C(2, 3, 10);
        }
        case 11: { // PinkLaser: Hot pink zigzag laser beams with magenta nebula smoke
            float nebRaw = (float)(std::sin(u * 7.0f + v * 8.0f) * std::cos(u * 5.0f - v * 6.0f));
            float neb = (nebRaw > 0.0f) ? nebRaw : 0.0f;
            uint32_t c = lerpCol(C(5, 2, 8), C(120, 18, 85), (int)(neb * 145.0f));
            float z1 = (float)std::fabs(u - (0.15f + 0.70f * (float)std::fabs(std::fmod(v * 3.5f, 2.0f) - 1.0f)));
            if (z1 < 0.022f) {
                c = lerpCol(c, C(255, 65, 195), (int)((1.0f - z1 / 0.022f) * 255.0f));
            }
            return c;
        }
        case 12: { // Christmas06: Deep crimson velvet with white snowflakes
            int shade = 42 + (int)(16.0f * (float)std::sin(u * 25.0f) * (float)std::cos(v * 35.0f));
            uint32_t c = C(shade, 4, 8);
            float sx = u * 5.0f - (float)std::floor(u * 5.0f) - 0.5f;
            float sy = v * 9.0f - (float)std::floor(v * 9.0f) - 0.5f;
            float r = (float)std::sqrt(sx * sx + sy * sy);
            float ang = (float)std::atan2(sy, sx);
            float spoke = (float)std::fabs(std::sin(ang * 3.0f));
            if (r < 0.22f && spoke > 0.82f) {
                c = lerpCol(c, C(215, 225, 235), 185);
            }
            return c;
        }
        case 13: { // RoyalCarpet: Deep maroon/burgundy crushed royal velvet texture
            float crush = (float)(std::sin(u * 38.0f + std::cos(v * 42.0f)) * std::cos(v * 48.0f - u * 29.0f));
            int r = 36 + (int)(crush * 22.0f);
            return C(std::clamp(r, 12, 68), 3, 6);
        }
        case 14: { // Overdose: Neon pink overlapping expressive pattern on pitch black
            float cx = u * 3.0f - (float)std::floor(u * 3.0f) - 0.5f;
            float cy = v * 5.0f - (float)std::floor(v * 5.0f) - 0.5f;
            float ring = (float)std::fabs(std::sqrt(cx * cx + cy * cy) - 0.34f);
            float eye = (float)std::fabs(std::sqrt((std::fabs(cx) - 0.12f) * (std::fabs(cx) - 0.12f) + (cy + 0.05f) * (cy + 0.05f)) - 0.07f);
            float d = (ring < eye) ? ring : eye;
            if (d < 0.038f) {
                return lerpCol(C(10, 4, 12), C(255, 85, 165), (int)((1.0f - d / 0.038f) * 245.0f));
            }
            return C(8, 3, 10);
        }
        case 15: // Cosmic-3: Deep space cyan/magenta/gold orbital arcs
        case 16: // Cosmic-1: Deep space gold/pink/teal orbital arcs
        case 17: { // Cosmic-2: Deep space turquoise/violet orbital arcs
            uint32_t bg = C(4, 6, 12);
            float arc1 = (float)std::fabs(std::sin(u * 5.5f + v * 7.2f) - 0.65f);
            float arc2 = (float)std::fabs(std::cos(u * 4.2f - v * 8.5f) - 0.72f);
            uint32_t c1 = (skinIdx == 15) ? C(56, 189, 248) : (skinIdx == 16) ? C(250, 204, 21) : C(45, 212, 191);
            uint32_t c2 = (skinIdx == 15) ? C(217, 70, 239) : (skinIdx == 16) ? C(244, 114, 182): C(168, 85, 247);
            if (arc1 < 0.045f) bg = lerpCol(bg, c1, (int)((1.0f - arc1 / 0.045f) * 225.0f));
            if (arc2 < 0.045f) bg = lerpCol(bg, c2, (int)((1.0f - arc2 / 0.045f) * 210.0f));
            return bg;
        }
        case 18: { // Metallic: Dark scratched gunmetal steel with copper lower corner
            int scratch = (int)(12.0f * (float)std::sin(u * 22.0f + v * 18.0f));
            uint32_t base = C(std::clamp(14 + scratch, 6, 36), std::clamp(18 + scratch, 8, 42), std::clamp(22 + scratch, 10, 48));
            if (u + v > 1.32f) {
                float cop = std::clamp((u + v - 1.32f) / 0.55f, 0.0f, 1.0f);
                base = lerpCol(base, C(135, 62, 28), (int)(cop * 190.0f));
            }
            return base;
        }
        case 19: { // FlowerPower: Deep purple velvet with embossed retro daisy flowers
            uint32_t bg = C(20, 6, 26);
            float fx = u * 2.2f - (float)std::floor(u * 2.2f) - 0.5f;
            float fy = v * 3.8f - (float)std::floor(v * 3.8f) - 0.5f;
            float r = (float)std::sqrt(fx * fx + fy * fy);
            float ang = (float)std::atan2(fy, fx);
            float petalR = 0.22f + 0.16f * (float)std::cos(ang * 10.0f);
            if (r < 0.10f) return C(68, 22, 78);
            if ((float)std::fabs(r - petalR) < 0.035f) return C(82, 28, 92);
            return bg;
        }
        case 20: // FatTony-Fretboard: Crimson stippled portrait contour on pitch black
        default: {
            float dx = (u - 0.5f) * 2.0f;
            float dy = (v - 0.48f) * 2.0f;
            float sil = (float)std::fabs(std::sqrt(dx * dx * 1.4f + dy * dy * 0.9f) - 0.62f);
            float lapel = (float)std::fabs(std::fabs(dx) - (0.18f + std::fabs(dy) * 0.25f));
            float d = (sil < lapel) ? sil : lapel;
            if (d < 0.045f) {
                return lerpCol(C(4, 2, 2), C(195, 18, 24), (int)((1.0f - d / 0.045f) * 235.0f));
            }
            return C(3, 2, 2);
        }
    }
}

static bool loadBackgroundToFb(uint32_t* fb, const std::string& path) {
    if (path.empty()) return false;
    if (path.size() >= 4 && path.substr(path.size() - 4) == ".raw") {
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return false;
        size_t readBytes = fread(fb, 1, (size_t)W * H * 4, f);
        fclose(f);
        return (readBytes == (size_t)W * H * 4);
    }
    int imgW = 0, imgH = 0, imgCh = 0;
    unsigned char* data = stbi_load(path.c_str(), &imgW, &imgH, &imgCh, 4);
    if (!data || imgW <= 0 || imgH <= 0) return false;
    for (int y = 0; y < H; y++) {
        int srcY = (int)(((int64_t)y * imgH) / H);
        if (srcY >= imgH) srcY = imgH - 1;
        const uint8_t* srcRow = data + (size_t)srcY * imgW * 4;
        uint32_t* dstRow = fb + (size_t)y * W;
        for (int x = 0; x < W; x++) {
            int srcX = (int)(((int64_t)x * imgW) / W);
            if (srcX >= imgW) srcX = imgW - 1;
            const uint8_t* p = srcRow + srcX * 4;
            dstRow[x] = C(p[0], p[1], p[2]);
        }
    }
    stbi_image_free(data);
    return true;
}

static uint32_t g_stageBackdrop[W * H];
static bool g_opaqueDeck = true;
static int g_cachedFade = highway::fadeHeight;

static void buildStageCaches(const char* songBgPath = nullptr, int theme = 0) {
    theme = ((theme % NUM_HIGHWAYS) + NUM_HIGHWAYS) % NUM_HIGHWAYS;
    bool loadedCustomBg = false;
    std::vector<std::string> bgCandidates;
    if (songBgPath && strlen(songBgPath) > 0) bgCandidates.push_back(songBgPath);
    bgCandidates.push_back("/data/GH/background.png");
    bgCandidates.push_back("/data/GH/background.jpg");
    bgCandidates.push_back("/data/GH/background.jpeg");
    bgCandidates.push_back("/mnt/usb0/GH/background.png");
    bgCandidates.push_back("/mnt/usb0/GH/background.jpg");

    for (const auto& cand : bgCandidates) {
        if (loadBackgroundToFb(g_stageBackdrop, cand)) {
            loadedCustomBg = true;
            break;
        }
    }

    if (loadedCustomBg) {
        for (int y = 0; y < H; y++) {
            uint32_t* row = g_stageBackdrop + (size_t)y * W;
            for (int x = 0; x < W; x++) {
                row[x] = lerpCol(row[x], g_themeBgSecondary, 95);
            }
        }
    } else {
        gradRectV(g_stageBackdrop, 0, 0, W, HORIZON_Y, g_themeBgPrimary, g_themeBgSecondary);
        gradRectV(g_stageBackdrop, 0, HORIZON_Y, W, H - HORIZON_Y, g_themeBgSecondary, C(2, 4, 10));
    }

    const int deckAlpha = highway::surfaceAlpha(theme, g_surfaceOpacity);
    g_opaqueDeck = deckAlpha == 256;
    g_cachedFade = std::clamp(g_fadePixels, 0, highway::maxFade);

    // Attempt to load the active custom highway texture image file (if installed in /app0/assets/highways or /data/GH/highways)
    unsigned char* hwyTex = nullptr;
    int hwyW = 0, hwyH = 0;
    bool hasHwyTex = loadHighwayTextureFile(theme, &hwyTex, &hwyW, &hwyH);

    for (int variant = 0; variant < 3; variant++) {
        uint32_t* fb = g_stageCacheFb[variant];
        bool spActive = (variant == 1);
        bool overstrumFlash = (variant == 2);

        memset(fb, 0, (size_t)W * H * 4);
        for (int y = HORIZON_Y; y < H; y++) {
            int opacity = highway::alpha(y, g_cachedFade);
            double p = (double)(y - HORIZON_Y) / (double)(HIT_Y - HORIZON_Y);
            double pClamped = std::clamp(p, 0.0, 1.35);
            float vTex = std::clamp((float)(y - HORIZON_Y) / (float)(H - 1 - HORIZON_Y), 0.0f, 1.0f);
            int curW = TOP_W + (int)((BOT_W - TOP_W) * p);
            int curX0 = (W - curW) / 2;
            int railW = std::max(10, (int)(9 + 22 * p));

            uint32_t railOuter, railBright, railMid, railInner, railGlow, railNeonCore;
            if (spActive) {
                railOuter    = C(8, 72, 108);
                railMid      = C(14, 165, 233);
                railBright   = C(224, 248, 255);
                railInner    = C(6, 95, 138);
                railGlow     = C(56, 189, 248);
                railNeonCore = C(186, 248, 255);
            } else if (theme == 6) { // Rainbow_Border: Full RGB spectrum along highway height!
                float hue = std::fmod(vTex * 6.0f, 6.0f);
                int hi = (int)std::floor(hue);
                float hf = hue - hi;
                int q = (int)((1.0f - hf) * 255.0f), t = (int)(hf * 255.0f);
                uint32_t rCol = (hi == 0) ? C(255, t, 0) : (hi == 1) ? C(q, 255, 0) :
                                (hi == 2) ? C(0, 255, t) : (hi == 3) ? C(0, q, 255) :
                                (hi == 4) ? C(t, 0, 255) : C(255, 0, q);
                railOuter    = lerpCol(C(10, 12, 18), rCol, 140);
                railMid      = rCol;
                railBright   = lerpCol(rCol, C(255, 255, 255), 165);
                railInner    = lerpCol(C(10, 12, 18), rCol, 195);
                railGlow     = rCol;
                railNeonCore = lerpCol(rCol, C(255, 255, 255), 185);
            } else if (theme == 7 || theme == 11 || theme == 14) { // Pink_Border / PinkLaser / Overdose
                railOuter    = C(88, 12, 62);
                railMid      = C(236, 35, 155);
                railBright   = C(255, 210, 242);
                railInner    = C(155, 18, 104);
                railGlow     = C(244, 63, 165);
                railNeonCore = C(255, 182, 232);
            } else if (theme == 2 || theme == 10) { // Electric / SmokeHero
                railOuter    = C(12, 32, 95);
                railMid      = C(37, 99, 235);
                railBright   = C(219, 234, 254);
                railInner    = C(29, 78, 216);
                railGlow     = C(59, 130, 246);
                railNeonCore = C(147, 197, 253);
            } else if (theme == 12 || theme == 13 || theme == 20) { // Christmas06 / RoyalCarpet / FatTony
                railOuter    = C(65, 14, 18);
                railMid      = C(155, 165, 180);
                railBright   = C(248, 250, 252);
                railInner    = C(95, 24, 30);
                railGlow     = C(239, 68, 68);
                railNeonCore = C(254, 202, 202);
            } else { // Modern Anodized Titanium Chrome + Theme Trim Light-Pipe
                railOuter    = C(18, 24, 36);
                railMid      = C(126, 138, 158);
                railBright   = C(242, 247, 255);
                railInner    = C(44, 54, 72);
                railGlow     = g_themeTrimPrimary;
                railNeonCore = lerpCol(g_themeTrimPrimary, C(255, 255, 255), 155);
            }

            // Sculpted 3D Multi-Channel Anodized Titanium & Neon Light-Pipe Side Rails with Fret Clasps
            bool isRailClasp = (((y - HORIZON_Y) % 64) < 5);
            uint32_t* row = fb + (size_t)y * W;

            // Soft outer neon atmospheric glow outside the physical highway rails
            int glowOutW = std::max(4, (int)(5 + 8 * pClamped));
            for (int gx = 1; gx <= glowOutW; gx++) {
                int ga = (int)(((glowOutW + 1 - gx) * (spActive ? 68 : 34) * pClamped) / std::max(1, glowOutW));
                int lxOut = curX0 - railW - gx;
                int rxOut = curX0 + curW + railW - 1 + gx;
                if ((unsigned)lxOut < (unsigned)W) row[lxOut] = highway::mixLayer(0, railGlow, ga);
                if ((unsigned)rxOut < (unsigned)W) row[rxOut] = highway::mixLayer(0, railGlow, ga);
            }

            for (int rx = 0; rx < railW; rx++) {
                float rf = (float)rx / (float)std::max(1, railW - 1); // 0 = outer edge, 1 = inner highway seam
                uint32_t cRail;
                if (rf < 0.14f) {
                    // Outer dark titanium armor chamfer
                    cRail = lerpCol(C(6, 8, 14), railOuter, (int)(rf / 0.14f * 255.0f));
                } else if (rf < 0.42f) {
                    // Primary convex brushed titanium cylinder crown
                    float arch = std::sin(((rf - 0.14f) / 0.28f) * 3.14159265f);
                    cRail = lerpCol(railMid, railBright, (int)(arch * 255.0f));
                    if (isRailClasp) cRail = lerpCol(cRail, C(255, 255, 255), 120);
                } else if (rf < 0.52f) {
                    // Precision dark machined channel groove
                    cRail = C(10, 14, 24);
                } else if (rf < 0.78f) {
                    // Embedded Neon Fiber-Optic Light-Pipe Strip along the highway rail!
                    float pipeArch = std::sin(((rf - 0.52f) / 0.26f) * 3.14159265f);
                    cRail = lerpCol(railGlow, railNeonCore, (int)(pipeArch * 255.0f));
                } else {
                    // Inner polished stainless lip locking the fretboard deck
                    cRail = lerpCol(railBright, railInner, (int)((rf - 0.78f) / 0.22f * 255.0f));
                }
                int lx = curX0 - railW + rx;
                int rrx = curX0 + curW + (railW - 1 - rx);
                if ((unsigned)lx < (unsigned)W) row[lx] = cRail;
                if ((unsigned)rrx < (unsigned)W) row[rrx] = cRail;
            }

            // Render Fretboard Deck (unless theme == 5 "Transparent", which keeps background/video visible!)
            float invCurW = 1.0f / (float)std::max(1, curW);

            if (deckAlpha > 0) {
                int srcY = hasHwyTex ? std::clamp((int)(vTex * (hwyH - 1)), 0, hwyH - 1) : 0;
                const unsigned char* texRow = hasHwyTex ? (hwyTex + (size_t)srcY * hwyW * 4) : nullptr;

                for (int dx = 0; dx < curW; dx++) {
                    int px = curX0 + dx;
                    if ((unsigned)px >= (unsigned)W) continue;
                    float uTex = (float)dx * invCurW;

                    uint32_t c;
                    if (hasHwyTex) {
                        int srcX = std::clamp((int)(uTex * (hwyW - 1)), 0, hwyW - 1);
                        const unsigned char* tp = texRow + srcX * 4;
                        c = C(tp[0], tp[1], tp[2]);
                    } else {
                        c = sampleProceduralHighwaySkin(theme, uTex, vTex);
                    }

                    if (overstrumFlash) {
                        c = lerpCol(c, C(160, 24, 24), 95);
                    } else if (spActive) {
                        float centerGlow = 1.0f - std::fabs(uTex - 0.5f) * 1.6f;
                        int spWash = 54 + (int)(std::max(0.0f, centerGlow) * 52.0f);
                        c = lerpCol(c, C(14, 165, 233), spWash);
                        if (((y - HORIZON_Y) % 36) < 2) {
                            c = lerpCol(c, C(125, 211, 252), 75);
                        }
                    }

                    // Rich 18px inner neon rail light spill onto the outer edges of the fretboard deck
                    if (dx < 18) {
                        c = lerpCol(railGlow, c, (dx * 256) / 18);
                    } else if (curW - 1 - dx < 18) {
                        c = lerpCol(railGlow, c, ((curW - 1 - dx) * 256) / 18);
                    }

                    row[px] = highway::mixLayer(0, c, deckAlpha);
                }
            }

            auto overlay = [&](int x, uint32_t color, int a) {
                row[x] = highway::mixLayer(row[x], color, a);
            };
            // Anti-Aliased 3D Lane Divider Grooves with Subtle Specular Ridge (4 dividers between the 5 lanes)
            for (int div = 1; div < 5; div++) {
                float fx = W * .5f + (div - 2.5f) * highway::width(p) / 5;
                int ix = (int)fx;
                uint32_t divHi = spActive ? C(125, 211, 252) : C(148, 163, 184);
                overlay(ix - 1, C(4, 6, 12), (int)(115 * pClamped));
                overlay(ix, divHi,       (int)((spActive ? 135 : 92) * pClamped));
                overlay(ix + 1, C(4, 6, 12), (int)(115 * pClamped));
            }

            // High-Resolution Sub-Pixel Anti-Aliased 3D Wound-Steel Guitar Strings
            float strHalfW = 0.90f + 1.45f * (float)pClamped;
            for (int l = 0; l < 5; l++) {
                float sxCenter = W * .5f + highway::offset(l, p);
                int sx0 = (int)std::floor(sxCenter - strHalfW - 2.0f);
                int sx1 = (int)std::ceil(sxCenter + strHalfW + 2.0f);
                for (int px = sx0; px <= sx1; px++) {
                    if ((unsigned)px >= (unsigned)W) continue;
                    float dist = (float)px - sxCenter;
                    float absD = std::fabs(dist);
                    if (absD <= strHalfW) {
                        float norm = dist / strHalfW;
                        float spec = std::max(0.0f, 1.0f - (norm + 0.2f) * (norm + 0.2f) * 1.35f);
                        uint32_t strBase = spActive ? C(56, 189, 248) : C(118, 130, 150);
                        uint32_t strCol  = lerpCol(strBase, C(248, 250, 255), (int)(spec * 255.0f));
                        float edgeAA = std::clamp((strHalfW - absD) * 1.85f, 0.0f, 1.0f);
                        overlay(px, strCol, (int)(edgeAA * 215.0f * (0.38f + 0.62f * pClamped)));
                    } else if (absD <= strHalfW + 1.8f) {
                        float sh = 1.0f - (absD - strHalfW) / 1.8f;
                        overlay(px, C(4, 6, 10), (int)(sh * 110.0f * pClamped));
                    }
                }
            }
            if (opacity < 256)
                for (int x = 0; x < W; ++x) row[x] = highway::mixLayer(0, row[x], opacity);
        }

        // 3. Modern 3D Beveled Titanium & Neon Strikeline Nut Bar at HIT_Y
        int nutX0 = (W - BOT_W) / 2;
        gradRectV(fb, nutX0, HIT_Y - 8, BOT_W, 8, C(28, 36, 52), C(226, 232, 240));
        gradRectV(fb, nutX0, HIT_Y,     BOT_W, 8, C(226, 232, 240), C(18, 24, 36));
        hlineAlpha(fb, nutX0, nutX0 + BOT_W, HIT_Y - 1, 2, C(255, 255, 255), 185);
        hlineAlpha(fb, nutX0, nutX0 + BOT_W, HIT_Y - 9, 2, spActive ? C(56, 189, 248) : g_themeTrimPrimary, 140);
    }

    if (hwyTex) stbi_image_free(hwyTex);
}

// Live Highway Preview Renderer for Settings Screen (Cached in RAM for locked 60 FPS!)
static void drawHighwayPreviewCard(uint32_t* fb, int bx, int by, int bw, int bh, int skinIdx) {
    borderRect(fb, bx - 3, by - 3, bw + 6, bh + 6, 2, C(12, 20, 34), C(56, 189, 248));
    if (bw <= 0 || bh <= 0 || bw > 256 || bh > 280) return;

    static uint32_t s_cachedHwyPreview[256 * 280];
    static int s_cachedSkin = -1;
    static int s_cachedW = 0, s_cachedH = 0;

    if (s_cachedSkin != skinIdx || s_cachedW != bw || s_cachedH != bh) {
        s_cachedSkin = skinIdx;
        s_cachedW = bw;
        s_cachedH = bh;
        for (int dy = 0; dy < bh; dy++) {
            float v = (float)dy / (float)std::max(1, bh - 1);
            uint32_t* row = s_cachedHwyPreview + dy * bw;
            for (int dx = 0; dx < bw; dx++) {
                float u = (float)dx / (float)std::max(1, bw - 1);
                if (dx < 5 || dx >= bw - 5) {
                    if (skinIdx == 6) {
                        int q = (int)((1.0f - v) * 255.0f), t = (int)(v * 255.0f);
                        row[dx] = C(t, q, 220);
                    } else if (skinIdx == 7 || skinIdx == 11) {
                        row[dx] = C(244, 63, 165);
                    } else {
                        row[dx] = C(165, 178, 198);
                    }
                } else if (skinIdx == 5) {
                    bool chk = (((dx / 12) + (dy / 12)) & 1) != 0;
                    row[dx] = chk ? C(16, 28, 46) : C(10, 18, 32);
                } else {
                    row[dx] = sampleProceduralHighwaySkin(skinIdx, u, v);
                }
            }
            for (int s = 0; s < 5; s++) {
                int sx = (int)((s + 0.5f) * (bw / 5.0f));
                if (sx >= 5 && sx < bw - 5) row[sx] = lerpCol(row[sx], C(210, 220, 235), 110);
            }
        }
    }

    for (int dy = 0; dy < bh; dy++) {
        int py = by + dy;
        if ((unsigned)py >= (unsigned)H) continue;
        memcpy(fb + (size_t)py * W + bx, s_cachedHwyPreview + dy * bw, bw * sizeof(uint32_t));
    }
}

// ---------------------------------------------------------------- Authentic GH5 (gems_2c24bf1c.jpg & -QUwaFCzcCA) 3D Fret Receptor, Hit Flame & 3D Gem Renderers
static void drawCloneHeroReceptorProcedural(uint32_t* fb, float cx, float cy, float rx, float ry, uint32_t laneCol, uint32_t laneBright, bool isHeld, bool laneEnabled, bool isSustainedOrHit = false) {
    // 1. Pointed 3D Machined Metallic String-Entry Bracket at the Back of the Receptor Ring (matches gems_2c24bf1c.jpg)
    int brkTopY = std::max(0, (int)std::floor(cy - ry * 1.34f));
    int brkBotY = std::min(H - 1, (int)std::ceil(cy - ry * 0.66f));
    for (int py = brkTopY; py <= brkBotY; py++) {
        float t = (float)(py - brkTopY) / (float)std::max(1, brkBotY - brkTopY); // 0 at tip -> 1 at ring join
        float halfW = 3.8f + t * (rx * 0.38f);
        int xL = std::max(0, (int)std::floor(cx - halfW));
        int xR = std::min(W - 1, (int)std::ceil(cx + halfW));
        uint32_t* row = fb + (size_t)py * W;
        for (int px = xL; px <= xR; px++) {
            float dx = std::fabs((float)px - cx) / std::max(1.0f, halfW);
            uint32_t bCol;
            if (dx > 0.82f) {
                bCol = C(18, 22, 32);
            } else if (dx > 0.62f) {
                bCol = C(226, 234, 246); // Polished chrome bevel edge
            } else if (dx < 0.16f) {
                bCol = isHeld ? laneBright : C(148, 163, 184); // Center string channel
            } else {
                bCol = lerpCol(C(14, 18, 26), C(72, 84, 102), (int)((1.0f - dx) * 235.0f));
            }
            row[px] = bCol;
        }
    }

    // 2. High-Detail 3D Base Receptor Ring & Interior Bowl / Unpressed Machined Dome (matches gems_2c24bf1c.jpg)
    float maxRx = rx * 1.08f;
    float maxRy = ry * 1.15f;
    int x0 = std::max(0, (int)std::floor(cx - maxRx - 1.0f));
    int x1 = std::min(W - 1, (int)std::ceil(cx + maxRx + 1.0f));
    int y0 = std::max(0, (int)std::floor(cy - maxRy - 1.0f));
    int y1 = std::min(H - 1, (int)std::ceil(cy + maxRy + 3.0f));

    float invRx = 1.0f / std::max(1.0f, rx);
    float invRy = 1.0f / std::max(1.0f, ry);

    for (int py = y0; py <= y1; py++) {
        uint32_t* row = fb + (size_t)py * W;
        float ny = ((float)py + 0.5f - cy) * invRy;
        for (int px = x0; px <= x1; px++) {
            float nx = ((float)px + 0.5f - cx) * invRx;
            float r = (float)std::sqrt(nx * nx + ny * ny);
            if (r > 1.08f) continue;

            if (!laneEnabled) {
                if (r <= 1.0f) {
                    float aa = std::clamp((1.0f - r) * rx * 0.8f, 0.0f, 1.0f);
                    uint32_t c = (r > 0.72f) ? C(36, 40, 48) : C(16, 18, 24);
                    row[px] = lerpCol(row[px], c, (int)(aa * 255.0f));
                }
                continue;
            }

            float light = std::clamp((-nx * 0.38f - ny * 0.75f) + 0.36f, -0.85f, 1.0f);
            uint32_t outCol;
            int alpha = 255;

            if (r <= 0.54f) {
                float normCap = r / 0.54f;
                float domeZ = (float)std::sqrt(std::max(0.0f, 1.0f - normCap * normCap));
                if (isSustainedOrHit && !isHeld) {
                    // Active Glowing Plasma Bowl (like Yellow in gems_2c24bf1c.jpg)
                    float concentric = 0.5f + 0.5f * std::cos(normCap * 9.42477f);
                    uint32_t bowlCol = lerpCol(laneCol, laneBright, (int)(domeZ * 250.0f));
                    outCol = lerpCol(bowlCol, C(255, 255, 255), (int)((domeZ * domeZ * 0.78f + concentric * 0.22f) * 230.0f));
                } else {
                    // Unpressed Dark Convex Obsidian/Titanium Dome Cap with Neon Accent Ring & Specular Lobe
                    float ang = std::atan2(ny, nx);
                    float radialFlutes = 0.5f + 0.5f * std::cos(ang * 12.0f);
                    uint32_t darkCap = lerpCol(C(6, 9, 16), C(68, 82, 104), (int)(domeZ * 245.0f));
                    darkCap = lerpCol(darkCap, laneCol, (int)((1.0f - domeZ) * 65.0f));
                    darkCap = lerpCol(darkCap, C(110, 126, 148), (int)(radialFlutes * normCap * 54.0f));
                    float topSpec = std::max(0.0f, 1.0f - ((nx + 0.16f) * (nx + 0.16f) + (ny + 0.26f) * (ny + 0.26f)) * 3.8f);
                    float horizSheen = std::max(0.0f, 1.0f - std::fabs(ny + 0.06f) / 0.16f) * (1.0f - normCap * 0.42f);
                    outCol = lerpCol(darkCap, C(245, 248, 255), (int)(std::max(topSpec * 225.0f, horizSheen * 180.0f)));
                    if (normCap > 0.78f) {
                        float ledRing = (normCap - 0.78f) / 0.22f;
                        outCol = lerpCol(outCol, laneBright, (int)(ledRing * 155.0f));
                    }
                }
            } else if (r <= 0.58f) {
                // Crisp machined metallic chamfer rim around the inner dome
                outCol = isHeld ? laneBright : lerpCol(C(165, 180, 202), laneBright, 85);
            } else if (r <= 0.63f) {
                // Deep dark mechanical recess moat separating inner dome from white collar ring
                outCol = isSustainedOrHit ? lerpCol(C(18, 22, 30), laneCol, 165) : C(6, 8, 14);
            } else if (r <= 0.76f) {
                // Gleaming 3D Convex Bright White / Silver Inner Collar Ring (Green, Blue, Orange in gems_2c24bf1c.jpg)
                float wPos = (r - 0.63f) / 0.13f;
                float wArch = (float)std::sin(wPos * 3.14159265f);
                uint32_t ringBase = (isSustainedOrHit || isHeld)
                    ? lerpCol(C(215, 228, 245), laneBright, 135)
                    : C(204, 216, 234);
                outCol = lerpCol(ringBase, C(255, 255, 255), (int)(wArch * 252.0f));
                if (wPos < 0.15f || wPos > 0.85f) {
                    outCol = lerpCol(outCol, C(71, 85, 105), 110);
                }
            } else if (r <= 0.79f) {
                // Precision dark separation groove between white ring and colored outer bezel
                outCol = C(10, 14, 22);
            } else if (r <= 0.98f) {
                // Vivid Fret-Colored 3D Anodized Metallic Outer Bezel Ring (Green, Red, Yellow, Blue, Orange)
                float cPos = (r - 0.79f) / 0.19f;
                float cArch = (float)std::sin(cPos * 3.14159265f);
                uint32_t deepCol = lerpCol(C(8, 10, 16), laneCol, 155);
                outCol = lerpCol(deepCol, (isHeld || isSustainedOrHit) ? laneBright : laneCol, (int)((0.35f + 0.65f * cArch) * 255.0f));
                // Dual flank specular highlights + front crescent reflection
                float flankSpec = std::exp(-((std::fabs(nx) - 0.55f) * (std::fabs(nx) - 0.55f)) * 8.5f);
                outCol = lerpCol(outCol, laneBright, (int)(cArch * ( std::max(0.0f, light) * 0.62f + flankSpec * 0.45f ) * 215.0f));
                if (ny > 0.18f) {
                    outCol = lerpCol(outCol, C(255, 255, 255), (int)((ny - 0.18f) * cArch * 195.0f));
                }
            } else if (r <= 1.02f) {
                // Outer titanium chrome lip with anti-aliased edge
                outCol = lerpCol(C(30, 38, 52), laneBright, isHeld ? 160 : 55);
                float aa = std::clamp((1.02f - r) / 0.04f, 0.0f, 1.0f);
                alpha = (int)(aa * 255.0f);
            } else {
                float sh = std::clamp((1.08f - r) / 0.06f, 0.0f, 1.0f);
                outCol = isHeld ? laneCol : C(4, 6, 10);
                alpha = (int)(sh * (isHeld ? 135.0f : 185.0f));
            }

            if (alpha >= 254) row[px] = outCol;
            else if (alpha > 0) row[px] = lerpCol(row[px], outCol, alpha);
        }
    }

    // 3. PRESSED / HELD STATE: High-Detail 3D Popped-Up Turret Plunger (Matches pressed Red receptor in gems_2c24bf1c.jpg!)
    if (laneEnabled && isHeld) {
        float popLift = ry * 0.76f;       // Tall, unmistakable 3D pop-up lift
        float baseCy  = cy + ry * 0.06f;  // Turret base center inside receptor socket
        float topCy   = cy - popLift;     // Turret upper crown center
        float baseRx  = rx * 0.86f;
        float baseRy  = ry * 0.78f;
        float topRx   = rx * 0.54f;
        float topRy   = ry * 0.46f;

        // 3A. Dark ambient-occlusion socket moat inside the base receptor ring around the rising turret
        fillEllipseAA(fb, cx, baseCy + 2.0f, baseRx * 1.04f, baseRy * 1.02f, C(4, 6, 10), 210);

        int py0 = std::max(0, (int)std::floor(topCy - topRy - 14.0f));
        int py1 = std::min(H - 1, (int)std::ceil(baseCy + baseRy + 3.0f));
        int px0 = std::max(0, (int)std::floor(cx - baseRx - 2.0f));
        int px1 = std::min(W - 1, (int)std::ceil(cx + baseRx + 2.0f));

        uint32_t deepLaneCol   = lerpCol(C(10, 12, 18), laneCol, 120);
        uint32_t midLaneCol    = laneCol;
        uint32_t brightLaneCol = lerpCol(laneBright, C(255, 255, 255), 95);

        // 3B. Render 3D Popped-Up Turret Frustum with True Elliptical Perspective Bands & Machined Fluting
        for (int py = py0; py <= py1; py++) {
            uint32_t* row = fb + (size_t)py * W;
            for (int px = px0; px <= px1; px++) {
                float dx = (float)px + 0.5f - cx;
                if (std::fabs(dx) > baseRx) continue;

                float approxNx = std::clamp(dx / (baseRx * 0.74f), -1.0f, 1.0f);
                float frontArch = (float)std::sqrt(std::max(0.0f, 1.0f - approxNx * approxNx));

                float yBotCurve = baseCy + baseRy * (float)std::sqrt(std::max(0.0f, 1.0f - (dx / baseRx) * (dx / baseRx)));
                float clampedTopDx = std::clamp(dx / topRx, -1.0f, 1.0f);
                float yTopBack  = topCy - topRy * 0.72f * (float)std::sqrt(std::max(0.0f, 1.0f - clampedTopDx * clampedTopDx));

                if ((float)py > yBotCurve || (float)py < yTopBack) continue;

                float yTopFront = topCy + topRy * 0.85f * frontArch;
                float hFrac = (yBotCurve - (float)py) / std::max(1.0f, yBotCurve - yTopFront);

                float taperT = (hFrac <= 0.44f)
                    ? (hFrac * 0.18f)
                    : (0.079f + (std::clamp(hFrac, 0.44f, 1.15f) - 0.44f) * 1.30f);
                taperT = std::clamp(taperT, 0.0f, 1.0f);
                float curHalfW = baseRx + (topRx - baseRx) * taperT;
                float absDx = std::fabs(dx);
                if (absDx > curHalfW) continue;

                float nx = dx / std::max(1.0f, curHalfW);
                float cylZ = (float)std::sqrt(std::max(0.0f, 1.0f - nx * nx));
                float edgeAA = std::clamp((curHalfW - absDx) * 1.25f, 0.0f, 1.0f);

                float lobeL = std::exp(-((nx + 0.42f) * (nx + 0.42f)) * 12.5f);
                float lobeR = std::exp(-((nx - 0.44f) * (nx - 0.44f)) * 14.0f);
                float specLobe = std::max(lobeL, lobeR * 0.88f);
                float centerDark = std::exp(-(nx * nx) * 15.0f);
                float machRib = 0.5f + 0.5f * std::cos(nx * 22.0f);

                uint32_t surfCol;
                if (hFrac < 0.05f) {
                    surfCol = lerpCol(C(10, 12, 18), laneBright, (int)(cylZ * 140.0f));
                } else if (hFrac < 0.21f) {
                    float bandPos = (hFrac - 0.05f) / 0.16f;
                    float vArch = std::sin(bandPos * 3.14159265f);
                    surfCol = lerpCol(deepLaneCol, midLaneCol, (int)(cylZ * 255.0f));
                    surfCol = lerpCol(surfCol, brightLaneCol, (int)(specLobe * vArch * 225.0f));
                    surfCol = lerpCol(surfCol, C(14, 16, 22), (int)(centerDark * 95.0f));
                } else if (hFrac < 0.25f) {
                    surfCol = lerpCol(C(8, 10, 16), C(48, 56, 70), (int)(cylZ * 180.0f));
                } else if (hFrac <= 0.47f) {
                    float wBandPos = (hFrac - 0.25f) / 0.22f;
                    float wVertArch = std::sin(wBandPos * 3.14159265f);
                    uint32_t wEdge = C(148, 162, 182);
                    uint32_t wCore = C(242, 247, 255);
                    surfCol = lerpCol(wEdge, wCore, (int)(cylZ * 255.0f));
                    surfCol = lerpCol(surfCol, C(200, 212, 228), (int)((1.0f - machRib) * 42.0f));
                    surfCol = lerpCol(surfCol, C(255, 255, 255), (int)((specLobe * 0.7f + wVertArch * 0.3f) * 235.0f));
                } else if (hFrac < 0.51f) {
                    surfCol = lerpCol(C(8, 10, 16), deepLaneCol, (int)(cylZ * 175.0f));
                } else {
                    float conePos = std::clamp((hFrac - 0.51f) / 0.49f, 0.0f, 1.0f);
                    surfCol = lerpCol(deepLaneCol, midLaneCol, (int)((0.28f + 0.72f * cylZ) * 255.0f));
                    surfCol = lerpCol(surfCol, C(12, 14, 22), (int)(centerDark * 135.0f));
                    surfCol = lerpCol(surfCol, laneBright, (int)(specLobe * 245.0f));
                    surfCol = lerpCol(surfCol, C(255, 255, 255), (int)(specLobe * specLobe * 175.0f));
                    surfCol = lerpCol(surfCol, laneBright, (int)(machRib * cylZ * 28.0f));
                    if (conePos < 0.14f) {
                        float lipT = (1.0f - conePos / 0.14f) * cylZ;
                        surfCol = lerpCol(surfCol, C(255, 255, 255), (int)(lipT * 145.0f));
                    }
                    if (absDx > curHalfW - 2.2f) {
                        surfCol = lerpCol(surfCol, C(8, 10, 16), 175);
                    }
                }

                int alpha = (int)(edgeAA * 255.0f);
                row[px] = (alpha >= 252) ? surfCol : lerpCol(row[px], surfCol, alpha);
            }
        }

        // 3C. Sculpted Black Anodized Upper Collar Ring & Metallic Inner Bevel on Top of the Colored Cone
        fillEllipseAA(fb, cx, topCy,        topRx * 0.84f, topRy * 0.80f, C(6, 8, 14), 255);
        fillEllipseAA(fb, cx, topCy - 0.8f, topRx * 0.76f, topRy * 0.72f, C(52, 60, 74), 255);
        fillEllipseAA(fb, cx, topCy - 1.2f, topRx * 0.68f, topRy * 0.64f, C(10, 12, 18), 255);

        // 3D. Raised 3D White Cylindrical Plunger Button Cap on the Very Top (matches Red in gems_2c24bf1c.jpg)
        float capRx    = topRx * 0.58f;
        float capRy    = topRy * 0.52f;
        float capBaseY = topCy - 1.8f;
        float capTopY  = topCy - ry * 0.30f;

        int cPy0 = std::max(0, (int)std::floor(capTopY));
        int cPy1 = std::min(H - 1, (int)std::ceil(capBaseY + capRy + 1.0f));
        int cPx0 = std::max(0, (int)std::floor(cx - capRx - 2.0f));
        int cPx1 = std::min(W - 1, (int)std::ceil(cx + capRx + 2.0f));
        for (int py = cPy0; py <= cPy1; py++) {
            uint32_t* row = fb + (size_t)py * W;
            for (int px = cPx0; px <= cPx1; px++) {
                float dx = ((float)px + 0.5f - cx) / std::max(1.0f, capRx);
                float absDx = std::fabs(dx);
                if (absDx > 1.04f) continue;
                float cylArch = (float)std::sqrt(std::max(0.0f, 1.0f - std::min(1.0f, dx * dx)));
                float lowBound = capBaseY + capRy * cylArch;
                if ((float)py <= lowBound && (float)py >= capTopY) {
                    if (absDx > 0.94f || (float)py > lowBound - 1.4f) {
                        row[px] = C(24, 30, 42);
                    } else {
                        float spec = std::exp(-((dx + 0.28f) * (dx + 0.28f)) * 6.0f);
                        uint32_t wWall = lerpCol(C(162, 174, 192), C(242, 247, 255), (int)(cylArch * 255.0f));
                        row[px] = lerpCol(wWall, C(255, 255, 255), (int)(spec * 210.0f));
                    }
                }
            }
        }
        fillEllipseAA(fb, cx, capTopY,        capRx,         capRy,         C(148, 163, 184), 255);
        fillEllipseAA(fb, cx, capTopY - 0.5f, capRx * 0.92f, capRy * 0.90f, C(255, 255, 255), 255);
        fillEllipseAA(fb, cx, capTopY - 0.8f, capRx * 0.68f, capRy * 0.64f, C(226, 234, 246), 255);
        fillEllipseAA(fb, cx - capRx * 0.16f, capTopY - 1.4f, capRx * 0.44f, capRy * 0.36f, C(255, 255, 255), 255);
    }
}

// Pre-Baked Premultiplied 3D Fret Receptor Sprite Cache (5 Lanes x 4 States, 192x112 each)
// Captures 100% of the procedural 3D detail once on first use and blits in <0.04ms per frame!
static constexpr int RECEPTOR_SPR_W = 192;
static constexpr int RECEPTOR_SPR_H = 112;
static uint32_t g_receptorScratch[W * RECEPTOR_SPR_H];
static constexpr int RECEPTOR_ANCHOR_X = 96;
static constexpr int RECEPTOR_ANCHOR_Y = 60;
static uint32_t g_receptorSpriteCache[5][4][RECEPTOR_SPR_W * RECEPTOR_SPR_H];
static bool     g_receptorSpriteBaked[5][4] = {};

static int getLaneIndexFromColor(uint32_t c) {
    int r = (int)((c >> 16) & 0xFF);
    int g = (int)((c >> 8) & 0xFF);
    int b = (int)(c & 0xFF);
    if (g > 170 && r < 100 && b < 150) return 0; // Green
    if (r > 200 && g < 95)             return 1; // Red
    if (r > 210 && g > 170)            return 2; // Yellow
    if (b > 200 && r < 100)            return 3; // Blue
    if (r > 200 && g >= 95 && g <= 170) return 4; // Orange
    return -1;
}

static void drawCloneHeroReceptor(uint32_t* fb, float cx, float cy, float rx, float ry, uint32_t laneCol, uint32_t laneBright, bool isHeld, bool laneEnabled, bool isSustainedOrHit = false) {
    int laneIdx = getLaneIndexFromColor(laneCol);
    if (laneIdx >= 0 && std::fabs(rx - 78.12f) < 4.0f) {
        int stateIdx = !laneEnabled ? 3 : (isHeld ? 1 : (isSustainedOrHit ? 2 : 0));
        if (!g_receptorSpriteBaked[laneIdx][stateIdx]) {
            // Dual-background (black & white) exact premultiplied alpha capture using g_receptorScratch row stride W
            for (int sy = 0; sy < RECEPTOR_SPR_H; sy++) {
                uint32_t* row = g_receptorScratch + (size_t)sy * W;
                for (int sx = 0; sx < RECEPTOR_SPR_W; sx++) {
                    row[sx]       = C(0, 0, 0);
                    row[256 + sx] = C(255, 255, 255);
                }
            }
            drawCloneHeroReceptorProcedural(g_receptorScratch, (float)RECEPTOR_ANCHOR_X, (float)RECEPTOR_ANCHOR_Y,
                                            rx, ry, laneCol, laneBright, isHeld, laneEnabled, isSustainedOrHit);
            drawCloneHeroReceptorProcedural(g_receptorScratch, (float)(256 + RECEPTOR_ANCHOR_X), (float)RECEPTOR_ANCHOR_Y,
                                            rx, ry, laneCol, laneBright, isHeld, laneEnabled, isSustainedOrHit);

            uint32_t* dstSpr = g_receptorSpriteCache[laneIdx][stateIdx];
            for (int sy = 0; sy < RECEPTOR_SPR_H; sy++) {
                const uint32_t* row = g_receptorScratch + (size_t)sy * W;
                for (int sx = 0; sx < RECEPTOR_SPR_W; sx++) {
                    uint32_t pB = row[sx];
                    uint32_t pW = row[256 + sx];
                    int invA = ((int)((pW >> 16) & 0xFF) - (int)((pB >> 16) & 0xFF) +
                                (int)((pW >> 8)  & 0xFF) - (int)((pB >> 8)  & 0xFF) +
                                (int)(pW & 0xFF)         - (int)(pB & 0xFF)) / 3;
                    invA = std::clamp(invA, 0, 255);
                    dstSpr[sy * RECEPTOR_SPR_W + sx] = ((uint32_t)invA << 24) | (pB & 0x00FFFFFFu);
                }
            }
            g_receptorSpriteBaked[laneIdx][stateIdx] = true;
        }

        const uint32_t* spr = g_receptorSpriteCache[laneIdx][stateIdx];
        int dstX0 = (int)std::round(cx) - RECEPTOR_ANCHOR_X;
        int dstY0 = (int)std::round(cy) - RECEPTOR_ANCHOR_Y;
        int sx0 = std::max(0, -dstX0);
        int sx1 = std::min(RECEPTOR_SPR_W, W - dstX0);
        if (sx0 >= sx1) return;

        for (int sy = 0; sy < RECEPTOR_SPR_H; sy++) {
            int py = dstY0 + sy;
            if ((unsigned)py >= (unsigned)H) continue;
            uint32_t* dstRow = fb + (size_t)py * W;
            const uint32_t* srcRow = spr + (size_t)sy * RECEPTOR_SPR_W;
            for (int sx = sx0; sx < sx1; sx++) {
                uint32_t sp = srcRow[sx];
                uint32_t invA = sp >> 24;
                if (invA == 255) continue;
                int px = dstX0 + sx;
                if (invA == 0) {
                    dstRow[px] = 0xFF000000u | sp;
                } else {
                    uint32_t d = dstRow[px];
                    uint32_t rb = (((d & 0x00FF00FFu) * invA) >> 8) & 0x00FF00FFu;
                    uint32_t g  = (((d & 0x0000FF00u) * invA) >> 8) & 0x0000FF00u;
                    dstRow[px] = (0xFF000000u | sp) + (rb | g);
                }
            }
        }
        return;
    }

    drawCloneHeroReceptorProcedural(fb, cx, cy, rx, ry, laneCol, laneBright, isHeld, laneEnabled, isSustainedOrHit);
}

// Crisp 3D 10-Facet Anti-Aliased 5-Pointed Star Renderer using Pre-Baked 128x128 LUTs (Zero Per-Pixel Trig/Raycast!)
static void drawSmallStarAA(uint32_t* fb, float cx, float cy, float outerR, uint32_t fillCol, uint32_t brightCol, bool isEarned = true) {
    if (outerR <= 1.2f) return;
    if (!g_starLutsInitialized) initStarLookups();

    uint32_t specWhite = lerpCol(brightCol, C(255, 255, 255), 215);
    uint32_t deepFacet = lerpCol(C(24, 16, 6), fillCol, 135);
    uint32_t shadePal[32];
    for (int s = 0; s < 32; s++) {
        int shadeVal = s * 8 + 4;
        if (!isEarned) {
            shadePal[s] = (shadeVal >= 210) ? C(82, 104, 138) : C(14, 20, 34);
        } else if (shadeVal >= 248) {
            shadePal[s] = specWhite;
        } else if (shadeVal >= 200) {
            shadePal[s] = lerpCol(brightCol, specWhite, ((shadeVal - 200) * 255) / 55);
        } else if (shadeVal >= 130) {
            shadePal[s] = lerpCol(fillCol, brightCol, ((shadeVal - 130) * 255) / 70);
        } else {
            shadePal[s] = lerpCol(deepFacet, fillCol, (shadeVal * 255) / 130);
        }
    }
    uint32_t rimEdgeCol = isEarned ? lerpCol(brightCol, C(255, 255, 255), 165) : C(72, 92, 124);
    uint32_t darkOutlineCol = isEarned ? C(8, 10, 16) : C(10, 14, 24);

    // g_goldStarLut has reference outerR = 55.0f centered at (64, 64) with codes:
    //   0 = outside, 1 = outer glow aura, 2 = dark obsidian contour, 3 = 3D beveled rim, 4/5 = 10-facet star body
    float scaleToLut = 55.0f / outerR;
    int stepFixed = (int)(scaleToLut * 65536.0f);
    int rInt = (int)std::ceil(outerR * 1.22f);
    int icx = (int)std::round(cx);
    int icy = (int)std::round(cy);

    int x0 = std::max(0, icx - rInt);
    int x1 = std::min(W - 1, icx + rInt);
    int y0 = std::max(0, icy - rInt);
    int y1 = std::min(H - 1, icy + rInt);

    int uStartFixed = (64 << 16) + (x0 - icx) * stepFixed;

    for (int py = y0; py <= y1; py++) {
        int lutY = (64 + (((py - icy) * stepFixed) >> 16));
        if ((unsigned)lutY >= 128u) continue;
        const uint8_t* covRow = g_goldStarLut[lutY];
        const uint8_t* shRow  = g_goldStarShadeLut[lutY];
        uint32_t* dstRow = fb + (size_t)py * W;

        int uFixed = uStartFixed;
        for (int px = x0; px <= x1; px++, uFixed += stepFixed) {
            int lutX = uFixed >> 16;
            if ((unsigned)lutX >= 128u) continue;
            uint8_t code = covRow[lutX];
            if (!code) continue;

            if (code >= 4) {
                dstRow[px] = shadePal[shRow[lutX] >> 3];
            } else if (code == 3) {
                dstRow[px] = rimEdgeCol;
            } else if (code == 2) {
                dstRow[px] = lerpCol(dstRow[px], darkOutlineCol, 185);
            } else if (code == 1 && isEarned) {
                dstRow[px] = lerpCol(dstRow[px], brightCol, 65);
            }
        }
    }
}

// Electric Cyan Star Sparks & Upward Lightning Arc at the Receptor Base (Matches Yellow & Red in gems_2c24bf1c.jpg)
static void drawSustainActiveFlare(uint32_t* fb, float cx, float cy, double now, bool spActive, uint32_t laneCol, uint32_t laneBright, float whammyAmt = 0.0f) {
    float pulse = 0.90f + 0.10f * fastSin((float)(now * 48.0)) + whammyAmt * 0.18f;
    uint32_t glowCol  = spActive ? C(56, 189, 248) : laneBright;
    uint32_t outerCol = spActive ? C(2, 132, 199)  : laneCol;

    // 1. Glowing Contact Bowl Plasma right inside the receptor
    fillEllipseAA(fb, cx, cy - 2.0f, 38.0f * pulse, 15.0f * pulse, outerCol, 155);
    fillEllipseAA(fb, cx, cy - 4.0f, 25.0f * pulse, 10.5f * pulse, glowCol,  225);
    fillEllipseAA(fb, cx, cy - 5.0f, 14.0f * pulse, 6.0f * pulse,  C(255, 255, 255), 255);

    // 2. Electric Cyan-White Upward Lightning Arc along the Guitar String (matches Red & Yellow in gems_2c24bf1c.jpg)
    int arcH = 74;
    for (int dy = 0; dy < arcH; dy++) {
        int py = (int)cy - 6 - dy;
        if ((unsigned)py >= (unsigned)H) continue;
        float frac = (float)dy * (1.0f / 74.0f);
        float wave = fastSin((float)now * 62.0f - frac * 11.0f) * (3.5f * (1.0f - frac * 0.5f));
        float ax = cx + wave;
        float halfW = (1.0f - frac * 0.75f) * 4.2f;
        int xL = std::max(0, (int)std::floor(ax - halfW));
        int xR = std::min(W - 1, (int)std::ceil(ax + halfW));
        uint32_t* row = fb + (size_t)py * W;
        float invHalfW = 1.0f / std::max(0.5f, halfW);
        for (int px = xL; px <= xR; px++) {
            float d = std::fabs((float)px - ax) * invHalfW;
            uint32_t c = (d < 0.42f) ? C(255, 255, 255) : C(56, 189, 248);
            int a = (int)((1.0f - d) * (1.0f - frac * 0.65f) * 235.0f);
            row[px] = lerpCol(row[px], c, a);
        }
    }

    // 3. Crisp 5-Pointed Electric Cyan Star Sparks around the Receptor Rim (matches the blue star sparks in gems_2c24bf1c.jpg)
    float t = (float)now * 16.0f;
    for (int s = 0; s < 3; s++) {
        float phase = (float)std::fmod(now * (3.2 + s * 0.55) + s * 0.33, 1.0);
        float side = (s == 0) ? -1.0f : (s == 1) ? 0.15f : 0.85f;
        float sx = cx + side * (22.0f + phase * 18.0f) + fastSin(t + s * 2.1f) * 3.0f;
        float sy = cy - 12.0f - phase * 22.0f;
        float starR = (1.0f - phase * 0.45f) * 9.5f;
        drawSmallStarAA(fb, sx, sy, starR, C(224, 242, 254), C(14, 165, 233));
    }
}

// A short burst leaves the next gem visible on rapid repeated notes.
static constexpr double flameDuration = highway::flameDuration;
static void drawReceptorHitFlame(uint32_t* fb, float cx, float cy, double ageSec, bool spActive,
                                 uint32_t laneCol = C(245, 158, 11), uint32_t laneBright = C(254, 240, 138),
                                 double now = 0.0, int laneIdx = 0) {
    const double maxDur = flameDuration;
    if (ageSec < 0.0 || ageSec > maxDur) return;
    float progress = (float)(ageSec / maxDur); // 0.0 -> 1.0
    float life = 1.0f - progress;

    // Continuous turbulence phase so rapid note streams never look static
    float contT = (float)((now > 0.0 ? now : ageSec) * 40.0 + laneIdx * 2.37);

    float shootLift = progress * progress * 48.0f;
    float plumeSpan = (112.0f * (0.45f + 0.55f * fastSin(progress * 2.25f))) * (0.68f + 0.32f * life);

    // 1. Initial Hit Flash & Electric Cyan Star Sparks right inside the receptor (first 0.16s)
    if (ageSec < 0.16) {
        float flashLife = 1.0f - (float)(ageSec / 0.16);
        fillEllipseAA(fb, cx, cy - 2.0f, 52.0f * flashLife + 14.0f, 21.0f * flashLife + 7.0f,
                      spActive ? C(56, 189, 248) : laneBright, (int)(flashLife * 225.0f));
        fillEllipseAA(fb, cx, cy - 4.0f, 32.0f * flashLife + 9.0f,  13.0f * flashLife + 4.5f,
                      C(255, 255, 255), (int)(flashLife * 255.0f));
        drawSmallStarAA(fb, cx - 28.0f * (1.1f - flashLife * 0.3f), cy - 14.0f - (1.0f - flashLife) * 16.0f,
                        9.5f * flashLife + 2.0f, C(224, 242, 254), C(14, 165, 233));
        drawSmallStarAA(fb, cx + 26.0f * (1.1f - flashLife * 0.3f), cy - 16.0f - (1.0f - flashLife) * 18.0f,
                        8.5f * flashLife + 2.0f, C(224, 242, 254), C(14, 165, 233));
    }

    // Bottom of the flame detaches from the receptor and shoots upward as it dissipates
    int yBottom = (int)(cy + 3.0f - shootLift);
    int yTop = std::max(0, (int)(yBottom - plumeSpan));
    if (yBottom <= yTop) return;

    uint32_t coreCol  = C(255, 255, 255);
    uint32_t innerCol = spActive ? C(186, 230, 253) : C(254, 240, 138);
    uint32_t midCol   = spActive ? C(56, 189, 248)  : lerpCol(C(250, 204, 21), laneBright, 115);
    uint32_t edgeCol  = spActive ? C(2, 132, 199)   : lerpCol(C(234, 88, 12), laneCol, 125);

    float invPlumeSpan = 1.0f / std::max(1.0f, plumeSpan);

    // 2. Upward-Shooting 3-Tongue Flame Plume (Wider & Taller)
    for (int y = yBottom; y >= yTop; y--) {
        if ((unsigned)y >= (unsigned)H) continue;
        float frac = (float)(yBottom - y) * invPlumeSpan; // 0 at rising base -> 1 at tip
        if (frac < 0.0f || frac > 1.0f) continue;

        float bottomPinch = (progress > 0.28f && frac < 0.24f)
            ? std::clamp(frac * 4.16667f + (1.0f - progress), 0.18f, 1.0f)
            : 1.0f;

        float scroll1 = frac * 10.5f - contT * 1.55f;
        float scroll2 = frac * 16.0f - contT * 2.20f;

        float tongueCx[3] = {
            cx - (12.0f + 16.0f * frac) + fastSin(scroll1 + 0.8f) * (12.0f * frac),
            cx + fastCos(scroll2) * (9.5f * frac),
            cx + (12.0f + 16.0f * frac) + fastCos(scroll1 + 2.1f) * (12.0f * frac)
        };
        float mainTaper = (1.0f - frac * 0.82f) * life * bottomPinch;
        float sideLife  = std::max(0.0f, 1.0f - frac * 1.12f) * life * bottomPinch;
        float tongueW[3] = {
            27.0f * sideLife,
            43.0f * mainTaper,
            27.0f * sideLife
        };

        int minPx = std::max(0, (int)(cx - 88.0f));
        int maxPx = std::min(W - 1, (int)(cx + 88.0f));
        uint32_t* row = fb + (size_t)y * W;

        for (int tIdx = 0; tIdx < 3; tIdx++) {
            float tw = tongueW[tIdx];
            if (tw <= 1.0f) continue;
            float tcx = tongueCx[tIdx];
            int sL = std::max(minPx, (int)(tcx - tw));
            int sR = std::min(maxPx, (int)(tcx + tw));
            float invTw = 1.0f / tw;

            for (int px = sL; px <= sR; px++) {
                float dx = std::fabs((float)px - tcx) * invTw;
                if (dx >= 1.0f) continue;
                float heat = (1.0f - dx * dx) * (1.0f - frac * 0.58f);
                uint32_t c;
                int alpha;
                if (heat > 0.64f) {
                    c = coreCol;
                    alpha = (int)(life * 255.0f);
                } else if (heat > 0.42f) {
                    c = innerCol;
                    alpha = (int)(life * 245.0f);
                } else if (heat > 0.20f) {
                    c = midCol;
                    alpha = (int)(heat * 3.2f * life * 235.0f);
                } else {
                    c = edgeCol;
                    alpha = (int)((1.0f - dx) * life * 195.0f);
                }
                alpha = std::clamp(alpha, 0, 255);
                row[px] = (alpha >= 250) ? c : lerpCol(row[px], c, alpha);
            }
        }
    }

    // 3. 12 Upward-Shooting Embers that Rise with the Burst and Vanish
    for (int s = 0; s < 12; s++) {
        float spkFrac = std::clamp(progress * (1.04f + (s % 4) * 0.16f), 0.0f, 1.0f);
        float spreadDir = ((s & 1) ? 1.0f : -1.0f) * (6.0f + (s % 5) * 4.8f);
        float sx = cx + spreadDir * spkFrac + fastSin(contT * 0.6f + s * 1.4f) * 6.0f * spkFrac;
        float sy = cy - shootLift - spkFrac * (plumeSpan + 34.0f);
        float sRad = (1.0f - spkFrac) * 3.8f * life + 0.8f;
        int sAlpha = (int)((1.0f - spkFrac) * life * 245.0f);
        if (sAlpha > 8) {
            uint32_t spkCol = (s % 3 == 0) ? C(255, 255, 255) : (spActive ? C(125, 211, 252) : C(253, 224, 71));
            fillEllipseAA(fb, sx, sy, sRad, sRad, spkCol, sAlpha);
        }
    }
}

#include "road_gems.h"

static void drawOpenNoteBar3D(uint32_t* fb, int curX0, int curW, int curY, double np, bool isStarPower, bool isMissed, bool hopo, bool tap) {
    const float size = highway::gemScale(g_gemSize);
    int bh = int(std::max(10, (int)(22.0 * np)) * size + .5f);
    int halfH = bh / 2;
    int x0 = std::max(0, curX0 + 4);
    int x1 = std::min(W - 1, curX0 + curW - 4);
    int capW = int(std::max(8, (int)(18.0 * np)) * size + .5f);

    uint32_t baseCol   = isMissed ? C(68, 72, 82) : (isStarPower ? C(14, 165, 233) : C(168, 85, 247));
    uint32_t brightCol = isMissed ? C(110, 116, 128) : (isStarPower ? C(125, 211, 252) : C(233, 213, 255));

    // Fretboard floor glow under the open bar
    if (!isMissed) {
        for (int gy = std::max(0, curY - halfH - 6); gy <= std::min(H - 1, curY + halfH + 8); gy++) {
            int distY = std::abs(gy - curY);
            if (distY > halfH) {
                int a = ((halfH + 8 - distY) * 85) / 8;
                hlineAlpha(fb, x0, x1, gy, 1, baseCol, std::clamp(a, 0, 255));
            }
        }
    }

    for (int py = std::max(0, curY - halfH); py <= std::min(H - 1, curY + halfH); py++) {
        float ny = (float)(py - curY) / (float)std::max(1, halfH); // -1..+1
        float cyl = (float)std::sqrt(std::max(0.0f, 1.0f - ny * ny));
        uint32_t tubeCol = lerpCol(C(18, 12, 34), baseCol, (int)(cyl * 255.0f));
        if (!isMissed) {
            tubeCol = lerpCol(tubeCol, brightCol, (int)(cyl * cyl * 215.0f));
            if (std::fabs(ny + 0.18f) < 0.28f) {
                float coreT = 1.0f - (float)std::fabs(ny + 0.18f) / 0.28f;
                tubeCol = lerpCol(tubeCol, C(255, 255, 255), (int)(coreT * 245.0f));
            }
        }
        uint32_t chromeCol = lerpCol(C(32, 38, 52), C(240, 246, 255), (int)(cyl * 255.0f));
        uint32_t* row = fb + (size_t)py * W;
        for (int px = x0; px <= x1; px++) {
            bool isEndCap = (px - x0 < capW) || (x1 - px < capW);
            bool marker = (hopo || tap) && std::abs(px - W / 2) < capW * 2;
            if (marker && tap && std::abs(px - W / 2) < capW) marker = false;
            row[px] = isEndCap ? chromeCol : marker && !isMissed ? C(255,255,255) : tubeCol;
        }
    }
}

// ---------------------------------------------------------------- Song Catalog, .OPUS/.OGG/.WAV Audio & Album Art Loader
struct SongEntry {
    std::string dir;
    std::string prefix;
    std::string title;
    std::string artist;
    std::string album;
    std::string genre;
    std::string year;
    std::string charter;
    std::string lengthStr;
    std::string albumArtPath;
    std::string audioFormatLabel = "OGG";
    std::vector<std::string> audioStemPaths;
    int diffNoteCounts[4] = {0, 0, 0, 0};
    bool hasOwnVideo = false;
    double delaySec = 0.0;
    double startOffsetSec = 0.0;
    bool isChapterEntry = false;
    std::vector<Section> chapters;
    int playCount = 0;
    int64_t lastPlayedSeq = 0;
    int64_t downloadedAt = 0;
    int bestScore = 0;
    int bestStars = 0;     // Starts at 0 until the player finishes the song!
    int bestStreak = 0;    // Highest note streak earned on this song
    int bestAccuracy = 0;  // Best note accuracy percentage (0..100)
    bool isFullCombo = false;

    std::string statKey() const { return dir + prefix + title; }
    std::string iniPath() const { return dir + prefix + "song.ini"; }
    std::string midPath() const { return dir + prefix + "notes.mid"; }
    std::string chartPath() const { return dir + prefix + "notes.chart"; }
    std::string oggPath() const {
        if (!audioStemPaths.empty()) return audioStemPaths[0];
        return dir + prefix + "song.ogg";
    }
    std::string folder() const { return dir; }
};

enum SongSortMode {
    SORT_AZ                  = 0,
    SORT_RECENTLY_DOWNLOADED = 1,
    SORT_LAST_PLAYED         = 2,
    SORT_MOST_PLAYED         = 3
};

static int g_songSortMode = SORT_AZ;
static const char* g_songSortNames[4] = {
    "A-Z ALPHABETICAL",
    "RECENTLY DOWNLOADED",
    "LAST PLAYED",
    "MOST PLAYED"
};

struct SongPlayStat {
    int playCount = 0;
    int64_t lastPlayedSeq = 0;
    int64_t downloadedAt = 0;
    int bestScore = 0;
    int bestStars = 0;
    int bestStreak = 0;
    int bestAccuracy = 0;
    bool isFullCombo = false;
};
static std::map<std::string, SongPlayStat> g_songStatsMap;
static int64_t g_playSeqCounter = 1;

static void loadSongPlayStats() {
    g_songStatsMap.clear();
    FILE* f = fopen("/data/GH/riff8_stats.ini", "rb");
    if (!f) f = fopen("/data/GH/riff7_stats.ini", "rb");
    if (!f) f = fopen("/data/GH/riff6_stats.ini", "rb");
    if (!f) f = fopen("/data/GH/riff5_stats.ini", "rb");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        std::vector<std::string> parts;
        char* cur = line;
        while (cur) {
            char* bar = strchr(cur, '|');
            if (bar) {
                *bar = '\0';
                parts.push_back(trimStr(cur));
                cur = bar + 1;
            } else {
                parts.push_back(trimStr(cur));
                break;
            }
        }
        if (parts.size() >= 3 && !parts[0].empty()) {
            SongPlayStat st;
            st.playCount     = std::max(0, atoi(parts[1].c_str()));
            st.lastPlayedSeq = std::max<int64_t>(0, atoll(parts[2].c_str()));
            if (parts.size() >= 4) st.bestScore    = std::max(0, atoi(parts[3].c_str()));
            if (parts.size() >= 5) st.bestStars    = std::clamp(atoi(parts[4].c_str()), 0, 7);
            if (parts.size() >= 6) st.bestStreak   = std::max(0, atoi(parts[5].c_str()));
            if (parts.size() >= 7) st.bestAccuracy = std::clamp(atoi(parts[6].c_str()), 0, 100);
            if (parts.size() >= 8) st.isFullCombo  = (atoi(parts[7].c_str()) != 0);
            g_songStatsMap[parts[0]] = st;
            if (st.lastPlayedSeq >= g_playSeqCounter) g_playSeqCounter = st.lastPlayedSeq + 1;
        }
    }
    fclose(f);
}

static void saveSongPlayStats() {
    mkdir("/data/GH", 0777);
    FILE* f = fopen("/data/GH/riff8_stats.ini", "wb");
    if (!f) return;
    for (const auto& kv : g_songStatsMap) {
        if (kv.second.playCount > 0 || kv.second.lastPlayedSeq > 0 || kv.second.bestScore > 0) {
            fprintf(f, "%s|%d|%lld|%d|%d|%d|%d|%d\n",
                    kv.first.c_str(),
                    kv.second.playCount,
                    (long long)kv.second.lastPlayedSeq,
                    kv.second.bestScore,
                    kv.second.bestStars,
                    kv.second.bestStreak,
                    kv.second.bestAccuracy,
                    kv.second.isFullCombo ? 1 : 0);
        }
    }
    fclose(f);
}

// ============================================================================
// 28-BUCKET ALPHABETICAL INDEXING ('#' NUMBERS AT TOP, THEN A..Z, THEN '?' UNKNOWN AT BOTTOM)
// ============================================================================
static const int NUM_ALPHA_BUCKETS = 28;
static const char* g_alphaBucketShortLabels[NUM_ALPHA_BUCKETS] = {
    "#",
    "A","B","C","D","E","F","G","H","I","J","K","L","M",
    "N","O","P","Q","R","S","T","U","V","W","X","Y","Z",
    "?"
};
static const char* g_alphaBucketFullNames[NUM_ALPHA_BUCKETS] = {
    "0-9 (NUMERICAL)",
    "LETTER A","LETTER B","LETTER C","LETTER D","LETTER E","LETTER F","LETTER G",
    "LETTER H","LETTER I","LETTER J","LETTER K","LETTER L","LETTER M","LETTER N",
    "LETTER O","LETTER P","LETTER Q","LETTER R","LETTER S","LETTER T","LETTER U",
    "LETTER V","LETTER W","LETTER X","LETTER Y","LETTER Z",
    "SPECIAL CHARACTERS / OTHER"
};

static int getStringAlphaBucket(const std::string& str) {
    for (size_t i = 0; i < str.size(); i++) {
        unsigned char uc = (unsigned char)str[i];
        if (uc <= ' ') continue;
        if (uc >= '0' && uc <= '9') {
            return 0; // '#' Numbers (0-9) at top!
        }
        if ((uc >= 'A' && uc <= 'Z') || (uc >= 'a' && uc <= 'z')) {
            return 1 + (std::toupper(uc) - 'A'); // 1..26 (A..Z)
        }
        return 27; // '?' Special / Unknown at bottom
    }
    return 27; // '?' Unknown / Empty
}

static int getSongAlphaBucket(const SongEntry& se) {
    if (!se.artist.empty() && se.artist != "Custom Artist" && se.artist != "Unknown Artist") {
        return getStringAlphaBucket(se.artist);
    }
    if (!se.artist.empty()) {
        return getStringAlphaBucket(se.artist);
    }
    return getStringAlphaBucket(se.title);
}

static void sortSongCatalog(std::vector<SongEntry>& catalog, int sortMode) {
    for (auto& se : catalog) {
        auto it = g_songStatsMap.find(se.statKey());
        if (it != g_songStatsMap.end()) {
            se.playCount     = it->second.playCount;
            se.lastPlayedSeq = it->second.lastPlayedSeq;
            se.bestScore     = it->second.bestScore;
            se.bestStars     = it->second.bestStars;
            se.bestStreak    = it->second.bestStreak;
            se.bestAccuracy  = it->second.bestAccuracy;
            se.isFullCombo   = it->second.isFullCombo;
        } else {
            se.bestScore    = 0;
            se.bestStars    = 0;
            se.bestStreak   = 0;
            se.bestAccuracy = 0;
            se.isFullCombo  = false;
        }
    }
    auto toLowerKey = [](const std::string& s) {
        std::string out = s;
        for (char& c : out) c = (char)std::tolower((unsigned char)c);
        return out;
    };
    std::stable_sort(catalog.begin(), catalog.end(), [&](const SongEntry& a, const SongEntry& b) {
        if (sortMode == SORT_RECENTLY_DOWNLOADED) {
            if (a.downloadedAt != b.downloadedAt) return a.downloadedAt > b.downloadedAt;
        } else if (sortMode == SORT_LAST_PLAYED) {
            if (a.lastPlayedSeq != b.lastPlayedSeq) return a.lastPlayedSeq > b.lastPlayedSeq;
            if (a.playCount != b.playCount) return a.playCount > b.playCount;
        } else if (sortMode == SORT_MOST_PLAYED) {
            if (a.playCount != b.playCount) return a.playCount > b.playCount;
            if (a.lastPlayedSeq != b.lastPlayedSeq) return a.lastPlayedSeq > b.lastPlayedSeq;
        }
        // Sort A..Z first (buckets 0..25), then Numbers (26), Special Chars (27), Unknowns (28) at the bottom!
        int bucketA = getSongAlphaBucket(a);
        int bucketB = getSongAlphaBucket(b);
        if (bucketA != bucketB) return bucketA < bucketB;

        std::string aa = toLowerKey(a.artist);
        std::string ba = toLowerKey(b.artist);
        if (aa != ba) return aa < ba;
        return toLowerKey(a.title) < toLowerKey(b.title);
    });
}

static void recordSongPlayed(SongEntry& se) {
    SongPlayStat& st = g_songStatsMap[se.statKey()];
    st.playCount++;
    st.lastPlayedSeq = ++g_playSeqCounter;
    se.playCount = st.playCount;
    se.lastPlayedSeq = st.lastPlayedSeq;
    saveSongPlayStats();
}

static void recordSongCompletionStats(SongEntry& se, int score, int stars, int maxStreak, int accuracyPct, bool fullCombo) {
    SongPlayStat& st = g_songStatsMap[se.statKey()];
    if (score > st.bestScore) st.bestScore = score;
    if (stars > st.bestStars) st.bestStars = std::clamp(stars, 0, 7);
    if (maxStreak > st.bestStreak) st.bestStreak = maxStreak;
    if (accuracyPct > st.bestAccuracy) st.bestAccuracy = std::clamp(accuracyPct, 0, 100);
    if (fullCombo) st.isFullCombo = true;

    se.bestScore    = st.bestScore;
    se.bestStars    = st.bestStars;
    se.bestStreak   = st.bestStreak;
    se.bestAccuracy = st.bestAccuracy;
    se.isFullCombo  = st.isFullCombo;
    saveSongPlayStats();
}

#ifndef FILE_EXISTS_DEFINED
#define FILE_EXISTS_DEFINED
static inline bool fileExists(const std::string& p) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}
#endif

// Discover all playable audio files (.opus, .ogg, .mp3, .flac, .wav) inside a song directory
static bool collectSongAudioStems(const std::string& songDir, const std::string& prefix, std::vector<std::string>& outStems, std::string& outFormatLabel) {
    outStems.clear();
    outFormatLabel = "OGG";
    std::string base = songDir;
    if (!base.empty() && base.back() != '/') base += "/";

    const char* stemNames[] = {
        "song", "guitar", "rhythm", "bass", "vocals", "keys",
        "drums", "drums_1", "drums_2", "drums_3", "drums_4", "crowd", "audio"
    };
    struct ExtInfo { const char* ext; const char* singleLabel; const char* multiLabel; };
    const ExtInfo exts[] = {
        { ".opus", "OPUS", "MULTI-OPUS" },
        { ".ogg",  "OGG",  "MULTI-OGG"  },
        { ".mp3",  "MP3",  "MULTI-MP3"  },
        { ".flac", "FLAC", "MULTI-FLAC" },
        { ".wav",  "WAV",  "MULTI-WAV"  }
    };

    // 1. Check standard Clone Hero single or multi-stem names for each format
    for (const auto& fmt : exts) {
        for (const char* s : stemNames) {
            std::string p = base + prefix + s + fmt.ext;
            if (fileExists(p)) {
                outStems.push_back(p);
                if (outStems.size() >= 8) break;
            }
        }
        if (!outStems.empty()) {
            outFormatLabel = (outStems.size() > 1) ? fmt.multiLabel : fmt.singleLabel;
            return true;
        }
    }

    // 2. Scan directory for any *.opus, *.ogg, *.mp3, *.flac, or *.wav file with custom naming
    if (prefix.empty()) {
        DIR* d = opendir(base.c_str());
        if (d) {
            std::string primaryExt;
            struct dirent* ent;
            while ((ent = readdir(d)) != nullptr) {
                if (ent->d_name[0] == '.') continue;
                std::string fn = ent->d_name;
                std::string ext = Ps4AudioStream::getLowerExt(fn);
                if (ext == ".opus" || ext == ".ogg" || ext == ".mp3" || ext == ".flac" || ext == ".wav") {
                    outStems.push_back(base + fn);
                    if (primaryExt.empty()) primaryExt = ext;
                    if (outStems.size() >= 8) break;
                }
            }
            closedir(d);
            if (!outStems.empty()) {
                bool isMulti = (outStems.size() > 1);
                if (primaryExt == ".opus") outFormatLabel = isMulti ? "MULTI-OPUS" : "OPUS";
                else if (primaryExt == ".ogg") outFormatLabel = isMulti ? "MULTI-OGG" : "OGG";
                else if (primaryExt == ".mp3") outFormatLabel = isMulti ? "MULTI-MP3" : "MP3";
                else if (primaryExt == ".flac") outFormatLabel = isMulti ? "MULTI-FLAC" : "FLAC";
                else if (primaryExt == ".wav") outFormatLabel = isMulti ? "MULTI-WAV" : "WAV";
            }
        }
    }
    return !outStems.empty();
}

// Recursively delete all files and subdirectories inside a song directory on PS4 storage (/data/GH/...)
static int removeDirectoryRecursive(const std::string& dirPath) {
    struct stat self;
    if (lstat(dirPath.c_str(), &self) != 0 || !S_ISDIR(self.st_mode)) return 0;
    if (dirPath.empty() || dirPath == "/" || dirPath == "/data" || dirPath == "/data/GH" ||
        dirPath == "/data/songs" || dirPath == "/mnt" || dirPath == "/mnt/usb0" ||
        dirPath == "/mnt/usb0/GH" || dirPath.rfind("/app0", 0) == 0) {
        return 0;
    }
    DIR* d = opendir(dirPath.c_str());
    if (!d) return 0;
    int removedFiles = 0;
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        std::string full = dirPath + "/" + ent->d_name;
        struct stat st;
        if (lstat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            removedFiles += removeDirectoryRecursive(full);
            rmdir(full.c_str());
        } else {
            if (unlink(full.c_str()) == 0) removedFiles++;
        }
    }
    closedir(d);
    rmdir(dirPath.c_str());
    return removedFiles;
}

static bool deleteSongFolderFromDisk(const SongEntry& se, std::string& outStatusMsg) {
    std::string cleanDir = se.dir;
    while (!cleanDir.empty() && cleanDir.back() == '/') cleanDir.pop_back();
    // Refuse to follow directory links into unrelated folders.
    for (size_t end=1; end<=cleanDir.size(); ++end) {
        if (end<cleanDir.size() && cleanDir[end]!='/') continue;
        struct stat st;
        if (lstat(cleanDir.substr(0,end).c_str(),&st)!=0 || !S_ISDIR(st.st_mode)) return false;
    }

    if (cleanDir.rfind("/app0", 0) == 0) {
        outStatusMsg = "CANNOT DELETE BUILT-IN /app0 PACKAGE TRACK!";
        return false;
    }

    // If song uses a shared directory with a prefix, delete all files matching that prefix
    if (!se.prefix.empty()) {
        DIR* d = opendir(cleanDir.c_str());
        if (!d) {
            outStatusMsg = "ERR: Could not access " + cleanDir;
            return false;
        }
        int delCount = 0;
        struct dirent* ent;
        while ((ent = readdir(d)) != nullptr) {
            std::string fn = ent->d_name;
            if (fn.rfind(se.prefix, 0) == 0) {
                std::string full = cleanDir + "/" + fn;
                if (unlink(full.c_str()) == 0) delCount++;
            }
        }
        closedir(d);
        g_songStatsMap.erase(se.statKey());
        saveSongPlayStats();
        outStatusMsg = "DELETED " + std::to_string(delCount) + " FILES FOR: " + se.title;
        return (delCount > 0);
    }

    // Standard dedicated song folder inside /data/GH/<folder> or /mnt/usb0/GH/<folder>
    int removedCount = removeDirectoryRecursive(cleanDir);
    if (removedCount > 0) {
        g_songStatsMap.erase(se.statKey());
        saveSongPlayStats();
        outStatusMsg = "DELETED FROM DISK: " + se.artist + " - " + se.title;
        return true;
    }
    outStatusMsg = "ERR: Could not delete folder " + cleanDir;
    return false;
}

static inline bool deleteSongFolderFromDisk(const SongEntry& se) {
    std::string dummy;
    return deleteSongFolderFromDisk(se, dummy);
}

// Find any photo/image file packaged with the song folder (album.png/jpg, cover.png/jpg, or any *.png/*.jpg/*.jpeg/*.bmp)
static std::string findSongPhotoFile(const std::string& songDir) {
    const char* preferred[] = {
        "album.png", "album.jpg", "album.jpeg",
        "cover.png", "cover.jpg", "cover.jpeg",
        "jacket.png", "jacket.jpg",
        "background.png", "background.jpg", "background.jpeg",
        "bg.png", "bg.jpg"
    };
    for (const char* name : preferred) {
        std::string cand = songDir + name;
        if (fileExists(cand)) return cand;
    }
    DIR* d = opendir(songDir.c_str());
    if (!d) return "";
    std::string fallbackImg;
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        std::string fn = ent->d_name;
        std::string lower = fn;
        for (char& c : lower) c = (char)tolower((unsigned char)c);
        if ((lower.size() >= 4 && (lower.substr(lower.size() - 4) == ".png" ||
                                   lower.substr(lower.size() - 4) == ".jpg" ||
                                   lower.substr(lower.size() - 4) == ".bmp")) ||
            (lower.size() >= 5 && lower.substr(lower.size() - 5) == ".jpeg")) {
            fallbackImg = songDir + fn;
            break;
        }
    }
    closedir(d);
    return fallbackImg;
}

static bool songFolderHasOwnMp4(const std::string& songDir) {
    std::vector<std::string> mp4s;
    collectMp4FilesInDir(songDir, mp4s);
    return !mp4s.empty();
}

// Bilinear-filtered Album Art Cache matching exact 360x360 showcase box resolution
static const int ALBUM_BOX_W = 360;
static const int ALBUM_BOX_H = 360;
static std::string g_cachedAlbumArtPath = "__none__";
static bool g_cachedAlbumArtValid = false;
static uint32_t g_cachedAlbumArtPixels[ALBUM_BOX_W * ALBUM_BOX_H];

static bool getCachedAlbumArt(const std::string& path) {
    if (path == g_cachedAlbumArtPath) return g_cachedAlbumArtValid;
    g_cachedAlbumArtPath = path;
    g_cachedAlbumArtValid = false;
    if (path.empty()) return false;

    int imgW = 0, imgH = 0, imgCh = 0;
    unsigned char* data = stbi_load(path.c_str(), &imgW, &imgH, &imgCh, 4);
    if (!data || imgW <= 0 || imgH <= 0) {
        if (data) stbi_image_free(data);
        return false;
    }

    int cropSize = std::min(imgW, imgH);
    int cropX0 = (imgW - cropSize) / 2;
    int cropY0 = (imgH - cropSize) / 2;

    for (int y = 0; y < ALBUM_BOX_H; y++) {
        float fy = cropY0 + ((y + 0.5f) * (float)cropSize) / (float)ALBUM_BOX_H - 0.5f;
        int y0 = std::clamp((int)std::floor(fy), 0, imgH - 1);
        int y1 = std::clamp(y0 + 1, 0, imgH - 1);
        int wy = (int)((fy - (float)std::floor(fy)) * 256.0f);

        for (int x = 0; x < ALBUM_BOX_W; x++) {
            float fx = cropX0 + ((x + 0.5f) * (float)cropSize) / (float)ALBUM_BOX_W - 0.5f;
            int x0 = std::clamp((int)std::floor(fx), 0, imgW - 1);
            int x1 = std::clamp(x0 + 1, 0, imgW - 1);
            int wx = (int)((fx - (float)std::floor(fx)) * 256.0f);

            const uint8_t* p00 = data + ((size_t)y0 * imgW + x0) * 4;
            const uint8_t* p10 = data + ((size_t)y0 * imgW + x1) * 4;
            const uint8_t* p01 = data + ((size_t)y1 * imgW + x0) * 4;
            const uint8_t* p11 = data + ((size_t)y1 * imgW + x1) * 4;

            uint32_t topCol = lerpCol(C(p00[0], p00[1], p00[2]), C(p10[0], p10[1], p10[2]), wx);
            uint32_t botCol = lerpCol(C(p01[0], p01[1], p01[2]), C(p11[0], p11[1], p11[2]), wx);
            g_cachedAlbumArtPixels[y * ALBUM_BOX_W + x] = lerpCol(topCol, botCol, wy);
        }
    }

    stbi_image_free(data);
    g_cachedAlbumArtValid = true;
    return true;
}

// ============================================================================
// MULTI-SLOT 136x136 ALBUM COVER THUMBNAIL LRU CACHE FOR NETFLIX/STREMIO TILES
// Caches up to 24 decoded album covers in RAM for instant 60fps 4x3 tile grid
// scrolling, plus a vibrant color-keyed procedural cover fallback!
// ============================================================================
static const int TILE_ART_SZ = 136;
static const int TILE_CACHE_SLOTS = 36;

struct TileArtCacheSlot {
    std::string path;
    bool valid = false;
    uint64_t lastUsedTick = 0;
    uint32_t pixels[TILE_ART_SZ * TILE_ART_SZ];
};

static TileArtCacheSlot g_tileArtCache[TILE_CACHE_SLOTS];
static uint64_t g_tileArtUseCounter = 1;
static uint64_t g_lastTileArtDecodeFrame = UINT64_MAX;

static const TileArtCacheSlot* getOrLoadTileAlbumArt(const std::string& path) {
    if (path.empty()) return nullptr;
    g_tileArtUseCounter++;

    // 1. Check existing cache slots
    for (int i = 0; i < TILE_CACHE_SLOTS; i++) {
        if (g_tileArtCache[i].path == path) {
            g_tileArtCache[i].lastUsedTick = g_tileArtUseCounter;
            return g_tileArtCache[i].valid ? &g_tileArtCache[i] : nullptr;
        }
    }

    // Throttle synchronous disk image decoding to at most 1 cover per frame so menu scrolling stays locked at 60fps!
    if (g_lastTileArtDecodeFrame == g_frameId) {
        return nullptr;
    }
    g_lastTileArtDecodeFrame = g_frameId;

    // 2. Pick empty or LRU slot
    int victim = 0;
    uint64_t oldest = UINT64_MAX;
    for (int i = 0; i < TILE_CACHE_SLOTS; i++) {
        if (g_tileArtCache[i].path.empty()) {
            victim = i;
            break;
        }
        if (g_tileArtCache[i].lastUsedTick < oldest) {
            oldest = g_tileArtCache[i].lastUsedTick;
            victim = i;
        }
    }

    TileArtCacheSlot& slot = g_tileArtCache[victim];
    slot.path = path;
    slot.valid = false;
    slot.lastUsedTick = g_tileArtUseCounter;

    int imgW = 0, imgH = 0, imgCh = 0;
    unsigned char* data = stbi_load(path.c_str(), &imgW, &imgH, &imgCh, 4);
    if (!data || imgW <= 0 || imgH <= 0) {
        if (data) stbi_image_free(data);
        return nullptr;
    }

    int cropSize = std::min(imgW, imgH);
    int cropX0 = (imgW - cropSize) / 2;
    int cropY0 = (imgH - cropSize) / 2;

    for (int y = 0; y < TILE_ART_SZ; y++) {
        float fy = cropY0 + ((y + 0.5f) * (float)cropSize) / (float)TILE_ART_SZ - 0.5f;
        int y0 = std::clamp((int)std::floor(fy), 0, imgH - 1);
        int y1 = std::clamp(y0 + 1, 0, imgH - 1);
        int wy = (int)((fy - (float)std::floor(fy)) * 256.0f);

        for (int x = 0; x < TILE_ART_SZ; x++) {
            float fx = cropX0 + ((x + 0.5f) * (float)cropSize) / (float)TILE_ART_SZ - 0.5f;
            int x0 = std::clamp((int)std::floor(fx), 0, imgW - 1);
            int x1 = std::clamp(x0 + 1, 0, imgW - 1);
            int wx = (int)((fx - (float)std::floor(fx)) * 256.0f);

            const uint8_t* p00 = data + ((size_t)y0 * imgW + x0) * 4;
            const uint8_t* p10 = data + ((size_t)y0 * imgW + x1) * 4;
            const uint8_t* p01 = data + ((size_t)y1 * imgW + x0) * 4;
            const uint8_t* p11 = data + ((size_t)y1 * imgW + x1) * 4;

            uint32_t topCol = lerpCol(C(p00[0], p00[1], p00[2]), C(p10[0], p10[1], p10[2]), wx);
            uint32_t botCol = lerpCol(C(p01[0], p01[1], p01[2]), C(p11[0], p11[1], p11[2]), wx);
            slot.pixels[y * TILE_ART_SZ + x] = lerpCol(topCol, botCol, wy);
        }
    }

    stbi_image_free(data);
    slot.valid = true;
    return &slot;
}

static void drawSongTileAlbumCover(uint32_t* fb, int dstX, int dstY, const SongEntry& se, bool isFocused) {
    const TileArtCacheSlot* art = getOrLoadTileAlbumArt(se.albumArtPath);
    if (art && art->valid) {
        for (int row = 0; row < TILE_ART_SZ; row++) {
            int py = dstY + row;
            if ((unsigned)py >= (unsigned)H) continue;
            memcpy(fb + (size_t)py * W + dstX,
                   art->pixels + (size_t)row * TILE_ART_SZ,
                   (size_t)TILE_ART_SZ * 4);
        }
    } else {
        // Vibrant deterministic procedural album cover art when song has no album.jpg/png
        uint32_t hash = 2166136261u;
        for (char c : se.artist) hash = (hash ^ (uint8_t)c) * 16777619u;
        for (char c : se.title)  hash = (hash ^ (uint8_t)c) * 16777619u;
        int hue1 = (int)(hash % 360u);
        int hue2 = (hue1 + 48) % 360;
        uint32_t topC = hsvToRgbCol(hue1, 78, 44);
        uint32_t botC = hsvToRgbCol(hue2, 88, 18);
        uint32_t accC = hsvToRgbCol((hue1 + 25) % 360, 92, 96);

        gradRectV(fb, dstX, dstY, TILE_ART_SZ, TILE_ART_SZ, topC, botC);

        float vcx = (float)(dstX + TILE_ART_SZ / 2);
        float vcy = (float)(dstY + TILE_ART_SZ / 2);
        fillEllipseAA(fb, vcx, vcy, 50.0f, 50.0f, C(10, 14, 22));
        fillEllipseAA(fb, vcx, vcy, 46.0f, 46.0f, C(26, 34, 50));
        fillEllipseAA(fb, vcx, vcy, 34.0f, 34.0f, C(14, 20, 32));
        fillEllipseAA(fb, vcx, vcy, 17.5f, 17.5f, accC);
        fillEllipseAA(fb, vcx, vcy, 14.0f, 14.0f, C(15, 23, 42));
        fillEllipseAA(fb, vcx, vcy, 4.5f, 4.5f, C(241, 245, 249));

        // Initials or micro-header on procedural cover
        char initBuf[4] = { 'G', 'H', '\0', '\0' };
        if (!se.artist.empty()) initBuf[0] = (char)std::toupper((unsigned char)se.artist[0]);
        if (!se.title.empty())  initBuf[1] = (char)std::toupper((unsigned char)se.title[0]);
        drawTextCentered(fb, dstX + TILE_ART_SZ / 2, dstY + 8, 1, initBuf, C(255, 255, 255));
    }

    // Crisp 3D inner gloss rim around the 136x136 album art square
    uint32_t rimCol = isFocused ? C(255, 255, 255) : g_themeTrimPrimary;
    hline(fb, dstX, dstX + TILE_ART_SZ - 1, dstY, 1, rimCol);
    hline(fb, dstX, dstX + TILE_ART_SZ - 1, dstY + TILE_ART_SZ - 1, 1, C(8, 12, 22));
    vline(fb, dstX, dstY, dstY + TILE_ART_SZ - 1, 1, rimCol);
    vline(fb, dstX + TILE_ART_SZ - 1, dstY, dstY + TILE_ART_SZ - 1, 1, C(8, 12, 22));
}

static bool loadAnySongChartInDir(const SongEntry& se, int diffIdx, Chart& out, std::string* usedTrack = nullptr) {
    const std::string ini = se.iniPath();
    bool ok = false;
    if (loadChart(se.chartPath(), diffIdx, out, ini) && !out.notes.empty()) ok = true;
    else if (loadMidi(se.midPath(), diffIdx, out, usedTrack, ini) && !out.notes.empty()) ok = true;
    else {
        std::string base = se.dir;
        if (!base.empty() && base.back() != '/') base += "/";
        DIR* d = opendir(base.c_str());
        if (d) {
            struct dirent* ent;
            while ((ent = readdir(d)) != nullptr) {
                if (ent->d_name[0] == '.') continue;
                std::string fn = ent->d_name;
                std::string low = fn;
                for (char& c : low) c = (char)std::tolower((unsigned char)c);
                if (low.size() >= 6 && low.substr(low.size() - 6) == ".chart") {
                    if (loadChart(base + fn, diffIdx, out, ini) && !out.notes.empty()) {
                        ok = true;
                        break;
                    }
                } else if (low.size() >= 4 && low.substr(low.size() - 4) == ".mid") {
                    if (loadMidi(base + fn, diffIdx, out, usedTrack, ini) && !out.notes.empty()) {
                        ok = true;
                        break;
                    }
                }
            }
            closedir(d);
        }
    }
    if (ok && out.lyrics.empty()) {
        loadSongLyricsFile(se.dir, out.lyrics);
    }
    return ok;
}

static void populateSongChapters(SongEntry& se, const std::map<std::string, std::string>& ini) {
    se.album   = ini.count("album")   ? ini.at("album")   : "Single / Custom Track";
    se.genre   = ini.count("genre")   ? ini.at("genre")   : "Rock";
    se.year    = ini.count("year")    ? ini.at("year")    : "2024";
    se.charter = ini.count("charter") ? ini.at("charter") : (ini.count("frets") ? ini.at("frets") : "Community");
    if (se.charter.empty()) se.charter = "Community";
    if (ini.count("downloaded_at")) {
        se.downloadedAt = atoll(ini.at("downloaded_at").c_str());
    }

    se.albumArtPath = findSongPhotoFile(se.dir);
    se.hasOwnVideo  = songFolderHasOwnMp4(se.dir);

    Chart tmp;
    bool loadedOk = loadAnySongChartInDir(se, 3, tmp, nullptr);
    double iniDurSec = (ini.count("song_length") && atof(ini.at("song_length").c_str()) > 1000.0)
        ? (atof(ini.at("song_length").c_str()) / 1000.0)
        : 210.0;
    if (!loadedOk || tmp.notes.empty()) {
        generateProceduralFallbackChart(iniDurSec, 3, se.title + se.artist, tmp);
    }

    if (se.delaySec != 0.0) {
        for (auto& n : tmp.notes) n.time += se.delaySec;
        for (auto& t : tmp.tempos) t.time += se.delaySec;
        for (auto& s : tmp.sections) s.time += se.delaySec;
    }

    int expertCount = std::max(1, (int)tmp.notes.size());
    se.diffNoteCounts[3] = expertCount;
    se.diffNoteCounts[2] = std::max(1, (expertCount * 78) / 100);
    se.diffNoteCounts[1] = std::max(1, (expertCount * 56) / 100);
    se.diffNoteCounts[0] = std::max(1, (expertCount * 38) / 100);

    double lastNoteTime = tmp.notes.empty() ? 0.0 : (tmp.notes.back().time + tmp.notes.back().sustain);
    if (ini.count("song_length") && atof(ini.at("song_length").c_str()) > 1000.0) {
        se.lengthStr = formatTimeMMSS(atof(ini.at("song_length").c_str()) / 1000.0);
    } else if (lastNoteTime > 1.0) {
        se.lengthStr = formatTimeMMSS(lastNoteTime);
    } else {
        se.lengthStr = "03:30";
    }

    bool isEndless = (se.title.find("Endless") != std::string::npos ||
                      se.title.find("ENDLESS") != std::string::npos ||
                      se.title.find("Setlist") != std::string::npos ||
                      lastNoteTime > 480.0);

    if (isEndless && tmp.notes.size() > 50) {
        int songNum = 1;
        double firstTime = std::max(0.0, tmp.notes.front().time - 2.0);
        std::string firstLabel = "SONG 1";
        for (auto& s : tmp.sections) {
            if (std::fabs(s.time - tmp.notes.front().time) < 8.0) { firstLabel = s.name; break; }
        }
        se.chapters.push_back({firstTime, firstLabel});

        for (size_t i = 1; i < tmp.notes.size(); i++) {
            double gap = tmp.notes[i].time - (tmp.notes[i - 1].time + tmp.notes[i - 1].sustain);
            if (gap >= 4.2 && (tmp.notes[i].time - se.chapters.back().time) >= 45.0) {
                songNum++;
                double startT = std::max(0.0, tmp.notes[i].time - 2.0);
                char fallback[64];
                snprintf(fallback, sizeof(fallback), "SETLIST TRACK %d", songNum);
                std::string label = fallback;
                for (auto& s : tmp.sections) {
                    if (s.time >= tmp.notes[i - 1].time && s.time <= tmp.notes[i].time + 5.0) {
                        label = s.name;
                        break;
                    }
                }
                se.chapters.push_back({startT, label});
            }
        }
    }

    if (se.chapters.size() <= 1 && !tmp.sections.empty()) {
        se.chapters = tmp.sections;
    }
}

static void scanFolderForSongs(const std::string& baseDir, std::vector<SongEntry>& list) {
    DIR* dir = opendir(baseDir.c_str());
    if (!dir) return;

    struct dirent* ent;
    while ((ent = readdir(dir)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        std::string sub = baseDir;
        if (sub.back() != '/') sub += "/";
        sub += ent->d_name;

        std::vector<std::string> stems;
        std::string fmtLabel;
        bool hasMetaOrChart = fileExists(sub + "/notes.mid") || fileExists(sub + "/notes.chart") ||
                              fileExists(sub + "/Notes.mid") || fileExists(sub + "/Notes.chart") ||
                              fileExists(sub + "/song.ini");

        if (hasMetaOrChart && collectSongAudioStems(sub, "", stems, fmtLabel)) {
            SongEntry se;
            se.dir = sub + "/";
            se.prefix = "";
            se.audioStemPaths = stems;
            se.audioFormatLabel = fmtLabel;
            auto ini = loadSongIni(sub + "/song.ini");
            se.title = ini.count("name") ? ini["name"] : ent->d_name;
            se.artist = ini.count("artist") ? ini["artist"] : "Custom Artist";
            if (ini.count("delay")) se.delaySec = atof(ini["delay"].c_str()) / 1000.0;
            else if (ini.count("offset")) se.delaySec = atof(ini["offset"].c_str()) / 1000.0;
            populateSongChapters(se, ini);
            list.push_back(se);
        } else {
            DIR* subDir = opendir(sub.c_str());
            if (subDir) {
                struct dirent* subEnt;
                while ((subEnt = readdir(subDir)) != nullptr) {
                    if (subEnt->d_name[0] == '.') continue;
                    std::string nested = sub + "/" + subEnt->d_name;
                    std::vector<std::string> nStems;
                    std::string nFmt;
                    bool nHasMeta = fileExists(nested + "/notes.mid") || fileExists(nested + "/notes.chart") ||
                                    fileExists(nested + "/Notes.mid") || fileExists(nested + "/Notes.chart") ||
                                    fileExists(nested + "/song.ini");
                    if (nHasMeta && collectSongAudioStems(nested, "", nStems, nFmt)) {
                        SongEntry se;
                        se.dir = nested + "/";
                        se.prefix = "";
                        se.audioStemPaths = nStems;
                        se.audioFormatLabel = nFmt;
                        auto ini = loadSongIni(nested + "/song.ini");
                        se.title = ini.count("name") ? ini["name"] : subEnt->d_name;
                        se.artist = ini.count("artist") ? ini["artist"] : "Custom Artist";
                        if (ini.count("delay")) se.delaySec = atof(ini["delay"].c_str()) / 1000.0;
                        else if (ini.count("offset")) se.delaySec = atof(ini["offset"].c_str()) / 1000.0;
                        populateSongChapters(se, ini);
                        list.push_back(se);
                    }
                }
                closedir(subDir);
            }
        }
    }
    closedir(dir);
}

static std::vector<SongEntry> discoverSongs() {
    std::vector<SongEntry> list;

    // Automatically unpack any Chorus Encore / Geomitron Bridge .sng packages placed in /data/GH or USB
    scanAndUnpackStandaloneSngFiles("/data/GH");
    scanAndUnpackStandaloneSngFiles("/mnt/usb0/GH");

    scanFolderForSongs("/data/GH", list);
    scanFolderForSongs("/data/songs", list);
    scanFolderForSongs("/data/hero/song", list);

    scanFolderForSongs("/mnt/usb0/GH", list);
    scanFolderForSongs("/mnt/usb0/songs", list);
    scanFolderForSongs("/mnt/usb0/hero/song", list);
    scanFolderForSongs("/mnt/usb1/GH", list);
    scanFolderForSongs("/mnt/usb1/songs", list);

    const char* baseDirs[] = {"/mnt/usb0/hero/song/", "/data/hero/song/", "/app0/assets/song/", "/app0/songs/"};
    for (const char* bd : baseDirs) {
        std::string dir(bd);
        std::string manifestPath = dir + "manifest.txt";
        FILE* mf = fopen(manifestPath.c_str(), "rb");
        if (mf) {
            char line[256];
            while (fgets(line, sizeof(line), mf)) {
                std::string pfx = trimStr(line);
                if (pfx.empty() || pfx[0] == '#') continue;
                if (pfx.back() != '_') pfx += "_";
                SongEntry se;
                se.dir = dir;
                se.prefix = pfx;
                if (!collectSongAudioStems(dir, pfx, se.audioStemPaths, se.audioFormatLabel)) continue;
                auto ini = loadSongIni(se.iniPath());
                se.title = ini.count("name") ? ini["name"] : pfx;
                se.artist = ini.count("artist") ? ini["artist"] : "Unknown Artist";
                if (ini.count("delay")) se.delaySec = atof(ini["delay"].c_str()) / 1000.0;
                else if (ini.count("offset")) se.delaySec = atof(ini["offset"].c_str()) / 1000.0;
                populateSongChapters(se, ini);
                list.push_back(se);
            }
            fclose(mf);
        }

        std::vector<std::string> rootStems;
        std::string rootFmt;
        if (collectSongAudioStems(dir, "", rootStems, rootFmt) &&
            (fileExists(dir + "notes.chart") || fileExists(dir + "notes.mid"))) {
            SongEntry se;
            se.dir = dir;
            se.prefix = "";
            se.audioStemPaths = rootStems;
            se.audioFormatLabel = rootFmt;
            auto ini = loadSongIni(se.iniPath());
            se.title = ini.count("name") ? ini["name"] : "Queens of the Stone Age - Mexicola";
            se.artist = ini.count("artist") ? ini["artist"] : "Queens of the Stone Age";
            if (ini.count("delay")) se.delaySec = atof(ini["delay"].c_str()) / 1000.0;
            else if (ini.count("offset")) se.delaySec = atof(ini["offset"].c_str()) / 1000.0;
            populateSongChapters(se, ini);
            list.push_back(se);
        }
    }

    int64_t scanIdx = 0;
    for (auto& se : list) {
        scanIdx++;
        if (se.downloadedAt > 0) continue; // Already populated from song.ini downloaded_at

        // Probe regular files inside the song folder (avoiding trailing '/' on directories in Orbis OS stat())
        std::string cleanDir = se.folder();
        while (cleanDir.size() > 1 && cleanDir.back() == '/') cleanDir.pop_back();
        const std::string candidates[5] = {
            se.iniPath(),
            se.chartPath(),
            se.midPath(),
            se.oggPath(),
            cleanDir
        };
        int64_t bestMtime = 0;
        for (const auto& p : candidates) {
            if (p.empty()) continue;
            struct stat st;
            if (stat(p.c_str(), &st) == 0 && (int64_t)st.st_mtime > bestMtime) {
                bestMtime = (int64_t)st.st_mtime;
            }
        }
        bool isUserStorage = (se.dir.rfind("/data/", 0) == 0 || se.dir.rfind("/mnt/", 0) == 0);
        if (bestMtime > 0) {
            se.downloadedAt = bestMtime * 1000LL + (isUserStorage ? 500LL : 0LL) + (scanIdx % 500LL);
        } else {
            // Fallback when filesystem doesn't report st_mtime: user-downloaded songs in /data/GH sort newest-first above built-in /app0 songs
            se.downloadedAt = (isUserStorage ? 1000000LL : 1000LL) + scanIdx;
        }
    }

    std::vector<SongEntry> expanded;
    for (const auto& se : list) {
        expanded.push_back(se);
        bool isEndless = (se.title.find("Endless") != std::string::npos ||
                          se.title.find("ENDLESS") != std::string::npos ||
                          se.title.find("Setlist") != std::string::npos);
        if (isEndless && se.chapters.size() > 1) {
            for (size_t c = 0; c < se.chapters.size(); c++) {
                SongEntry chEntry = se;
                chEntry.isChapterEntry = true;
                chEntry.startOffsetSec = se.chapters[c].time;
                chEntry.title = "  [" + formatTimeMMSS(se.chapters[c].time) + "] " + se.chapters[c].name;
                expanded.push_back(chEntry);
            }
        }
    }
    sortSongCatalog(expanded, g_songSortMode);
    return expanded;
}

// ---------------------------------------------------------------- Custom Button Remapper, Presets & Audio/Input Thread
enum AppState {
    STATE_MAIN_MENU              = 0,
    STATE_TRACKLIST              = 1,
    STATE_PLAYING                = 2,
    STATE_PAUSED                 = 3,
    STATE_RESULTS                = 4,
    STATE_SETTINGS               = 5,
    STATE_BRIDGE_STORE           = 6,
    STATE_RHYTHMVERSE_STORE      = 7,
    STATE_MYLIVEWALLPAPERS_STORE = 8,
    STATE_SYNC                   = 9,
    STATE_PEXELS_STORE           = 8
};

static int fretboardTheme = 0; // Index 0..20 into g_highwaySkins[21]
static bool g_randomHighwayEachSong = false;
static int g_remapListeningLane = -1; // -1 = not listening, 0..4 = Green..Orange fret capture

static int pickRandomHighwayIndex(int currentIdx) {
    static bool seeded = false;
    if (!seeded) {
        srand((unsigned int)(time(nullptr) ^ clock() ^ 0xA5A5u));
        seeded = true;
    }
    if (NUM_HIGHWAYS <= 1) return 0;
    int next = rand() % NUM_HIGHWAYS;
    if (next == currentIdx) next = (next + 1 + (rand() % (NUM_HIGHWAYS - 1))) % NUM_HIGHWAYS;
    return next;
}

// 0: Standard DS4, 1: Bumpers + Triggers, 2: Alt Classic, 3: USB Guitar, 4: Custom Remap
static int controllerPreset = 3;
static const int NUM_CTRL_PRESETS = 5;
static const char* controllerPresetNames[5] = {
    "Standard DualShock (Cross/Circle/Tri/Sq/R1)",
    "Bumpers + Triggers (L2/L1/R1/R2/Cross)",
    "Alt Classic (Cross/Circle/Tri/Sq/L1)",
    "Riffmaster PS4 (G / R / Y / B / O)",
    "Custom User Mapping"
};

#ifndef ORBIS_PAD_BUTTON_TOUCH_PAD
#define ORBIS_PAD_BUTTON_TOUCH_PAD 0x00100000
#endif

// Atomic per-lane button masks (0=Green, 1=Red, 2=Yellow, 3=Blue, 4=Orange, 5=StarPower)
static std::atomic<int> g_laneMasks[6] = {
    {ORBIS_PAD_BUTTON_CROSS},
    {ORBIS_PAD_BUTTON_CIRCLE},
    {ORBIS_PAD_BUTTON_TRIANGLE},
    {ORBIS_PAD_BUTTON_SQUARE},
    {ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_L1},
    {ORBIS_PAD_BUTTON_R2}
};

static void applyControllerPreset(int preset) {
    controllerPreset = ((preset % NUM_CTRL_PRESETS) + NUM_CTRL_PRESETS) % NUM_CTRL_PRESETS;
    if (controllerPreset == 0) {
        g_laneMasks[0].store(ORBIS_PAD_BUTTON_CROSS);
        g_laneMasks[1].store(ORBIS_PAD_BUTTON_CIRCLE);
        g_laneMasks[2].store(ORBIS_PAD_BUTTON_TRIANGLE);
        g_laneMasks[3].store(ORBIS_PAD_BUTTON_SQUARE);
        g_laneMasks[4].store(ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_L1);
        g_laneMasks[5].store(ORBIS_PAD_BUTTON_R2);
    } else if (controllerPreset == 1) {
        g_laneMasks[0].store(ORBIS_PAD_BUTTON_L2);
        g_laneMasks[1].store(ORBIS_PAD_BUTTON_L1);
        g_laneMasks[2].store(ORBIS_PAD_BUTTON_R1);
        g_laneMasks[3].store(ORBIS_PAD_BUTTON_R2);
        g_laneMasks[4].store(ORBIS_PAD_BUTTON_CROSS);
        g_laneMasks[5].store(ORBIS_PAD_BUTTON_SQUARE);
    } else if (controllerPreset == 2) {
        g_laneMasks[0].store(ORBIS_PAD_BUTTON_CROSS);
        g_laneMasks[1].store(ORBIS_PAD_BUTTON_CIRCLE);
        g_laneMasks[2].store(ORBIS_PAD_BUTTON_TRIANGLE);
        g_laneMasks[3].store(ORBIS_PAD_BUTTON_SQUARE);
        g_laneMasks[4].store(ORBIS_PAD_BUTTON_L1);
        g_laneMasks[5].store(ORBIS_PAD_BUTTON_R2);
    } else if (controllerPreset == 3) {
        for (int i = 0; i < 5; ++i) g_laneMasks[i].store(riff::frets[i]);
        g_laneMasks[5].store(riff::power);
    }
}

static const char* getButtonMaskName(int mask) {
    if (mask == int(riff::power)) return "P1 / TILT / R2";
    if (mask == (ORBIS_PAD_BUTTON_R2 | ORBIS_PAD_BUTTON_L2)) return "GUITAR GREEN (R2/L2)";
    if (mask == (ORBIS_PAD_BUTTON_SQUARE | ORBIS_PAD_BUTTON_R1)) return "GUITAR ORANGE (SQ/R1)";
    if (mask == (ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_L1)) return "R1 / L1 BUMPERS";
    if (mask & ORBIS_PAD_BUTTON_CROSS)    return "CROSS / GREEN";
    if (mask & ORBIS_PAD_BUTTON_CIRCLE)   return "CIRCLE (O) / RED";
    if (mask & ORBIS_PAD_BUTTON_TRIANGLE) return "TRIANGLE / YELLOW";
    if (mask & ORBIS_PAD_BUTTON_SQUARE)   return "SQUARE / BLUE";
    if (mask & ORBIS_PAD_BUTTON_L1)       return "L1 / ORANGE";
    if (mask & ORBIS_PAD_BUTTON_R1)       return "R1 BUMPER";
    if (mask & ORBIS_PAD_BUTTON_L2)       return "L2 TRIGGER";
    if (mask & ORBIS_PAD_BUTTON_R2)       return "R2 TRIGGER";
    if (mask & ORBIS_PAD_BUTTON_TOUCH_PAD)return "TOUCHPAD / TILT";
    if (mask & ORBIS_PAD_BUTTON_LEFT)     return "D-PAD LEFT";
    if (mask & ORBIS_PAD_BUTTON_RIGHT)    return "D-PAD RIGHT";
    if (mask & ORBIS_PAD_BUTTON_UP)       return "STRUM UP / D-PAD UP";
    if (mask & ORBIS_PAD_BUTTON_DOWN)     return "STRUM DOWN / D-PAD DOWN";
    if (mask & ORBIS_PAD_BUTTON_L3)       return "L3 STICK";
    if (mask & ORBIS_PAD_BUTTON_R3)       return "R3 STICK";
    return "CUSTOM BTN";
}

static const char* getShortButtonMaskName(int mask) {
    if (mask == (ORBIS_PAD_BUTTON_R2 | ORBIS_PAD_BUTTON_L2)) return "R2/L2";
    if (mask == (ORBIS_PAD_BUTTON_SQUARE | ORBIS_PAD_BUTTON_R1)) return "SQ/R1";
    if (mask == (ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_L1)) return "R1/L1";
    if (mask & ORBIS_PAD_BUTTON_CROSS)    return "X";
    if (mask & ORBIS_PAD_BUTTON_CIRCLE)   return "O";
    if (mask & ORBIS_PAD_BUTTON_TRIANGLE) return "TRI";
    if (mask & ORBIS_PAD_BUTTON_SQUARE)   return "SQ";
    if (mask & ORBIS_PAD_BUTTON_L1)       return "L1";
    if (mask & ORBIS_PAD_BUTTON_R1)       return "R1";
    if (mask & ORBIS_PAD_BUTTON_L2)       return "L2";
    if (mask & ORBIS_PAD_BUTTON_R2)       return "R2";
    if (mask & ORBIS_PAD_BUTTON_TOUCH_PAD)return "TOUCH";
    if (mask & ORBIS_PAD_BUTTON_LEFT)     return "LEFT";
    if (mask & ORBIS_PAD_BUTTON_RIGHT)    return "RIGHT";
    if (mask & ORBIS_PAD_BUTTON_UP)       return "UP";
    if (mask & ORBIS_PAD_BUTTON_DOWN)     return "DOWN";
    return "?";
}

static int extractSingleRemapButton(int pressedMask) {
    const int candidates[] = {
        ORBIS_PAD_BUTTON_CROSS,
        ORBIS_PAD_BUTTON_CIRCLE,
        ORBIS_PAD_BUTTON_TRIANGLE,
        ORBIS_PAD_BUTTON_SQUARE,
        ORBIS_PAD_BUTTON_L1,
        ORBIS_PAD_BUTTON_R1,
        ORBIS_PAD_BUTTON_L2,
        ORBIS_PAD_BUTTON_R2,
        ORBIS_PAD_BUTTON_TOUCH_PAD,
        ORBIS_PAD_BUTTON_LEFT,
        ORBIS_PAD_BUTTON_RIGHT,
        ORBIS_PAD_BUTTON_L3,
        ORBIS_PAD_BUTTON_R3
    };
    for (int c : candidates) {
        if (pressedMask & c) return c;
    }
    return 0;
}

static Mp4VideoPlayer g_mp4Player;

// Graphical PlayStation Button Icon Renderer (Cross, Circle, Triangle, Square)
static void drawPSButtonIcon(uint32_t* fb, float cx, float cy, float r, char type) {
    fillEllipseAA(fb, cx, cy + 1.5f, r + 1.5f, r + 1.5f, C(8, 12, 20), 200);
    fillEllipseAA(fb, cx, cy, r, r, C(24, 32, 48));
    if (type == 'X') {
        fillEllipseAA(fb, cx, cy, r * 0.86f, r * 0.86f, C(37, 99, 235));
        fillEllipseAA(fb, cx, cy, r * 0.70f, r * 0.70f, C(15, 23, 42));
        int ir = (int)(r * 0.42f);
        for (int d = -ir; d <= ir; d++) {
            rect(fb, (int)cx + d - 1, (int)cy + d - 1, 3, 3, C(147, 197, 253));
            rect(fb, (int)cx + d - 1, (int)cy - d - 1, 3, 3, C(147, 197, 253));
        }
    } else if (type == 'O') {
        fillEllipseAA(fb, cx, cy, r * 0.86f, r * 0.86f, C(220, 38, 38));
        fillEllipseAA(fb, cx, cy, r * 0.70f, r * 0.70f, C(15, 23, 42));
        fillEllipseAA(fb, cx, cy, r * 0.48f, r * 0.48f, C(252, 165, 165));
        fillEllipseAA(fb, cx, cy, r * 0.28f, r * 0.28f, C(15, 23, 42));
    } else if (type == 'T') {
        fillEllipseAA(fb, cx, cy, r * 0.86f, r * 0.86f, C(22, 163, 74));
        fillEllipseAA(fb, cx, cy, r * 0.70f, r * 0.70f, C(15, 23, 42));
        int h = (int)(r * 0.45f);
        for (int dy = -h; dy <= h; dy++) {
            int span = ((dy + h) * h) / std::max(1, 2 * h);
            int y = (int)cy + dy;
            if (dy == h || dy == h - 1) {
                rect(fb, (int)cx - span, y, 2 * span + 1, 2, C(134, 239, 172));
            } else {
                rect(fb, (int)cx - span, y, 2, 2, C(134, 239, 172));
                rect(fb, (int)cx + span - 1, y, 2, 2, C(134, 239, 172));
            }
        }
    } else if (type == 'S') {
        fillEllipseAA(fb, cx, cy, r * 0.86f, r * 0.86f, C(219, 39, 119));
        fillEllipseAA(fb, cx, cy, r * 0.70f, r * 0.70f, C(15, 23, 42));
        int sq = (int)(r * 0.42f);
        borderRect(fb, (int)cx - sq, (int)cy - sq, sq * 2, sq * 2, 2, C(15, 23, 42), C(249, 168, 212));
    }
}

struct Ev { double t; int held; bool stroke; int normal, solo; };
static syncgame::Click g_click;
static_assert(syncgame::rate == RATE);
static std::atomic<int> g_syncSeq{0}, g_syncActive{0};
static std::atomic<bool> g_tiltPulse{false};
static charge::Indicator g_lamp;
static charge::Chimes g_chimes;
static std::atomic<int> g_powerCue{0}, g_powerVolume{55};
static double g_powerUntil=-10;

static const int MAX_AUDIO_STEMS = 8;
static pthread_mutex_t g_vorbisMutex = PTHREAD_MUTEX_INITIALIZER;
static Ps4AudioStream g_audioStems[MAX_AUDIO_STEMS];
static int g_guitarIndex = -1;
static int g_numAudioStems = 0;
static std::atomic<int64_t> g_totalFrames{0};
static bool g_silentClockFallback = false;

// ============================================================================
// The game thread owns the settings and passes only the requested action
// to the mixer. Settings previews leave the saved playback mode alone.
static_assert(RATE == miss::rate, "miss sample rate must match the mixer");
static miss::GuitarSound g_missSound;
static bool g_recordedMiss = false;
static std::atomic<int> g_missRequest{0}, g_previewRequest{0};
static std::atomic<bool> g_guitarDip{false};

// ============================================================================
// STADIUM CROWD CHEERING & APPLAUSE SYNTHESIZER (POST-SONG FINALE)
// ============================================================================
// 4.44-second authentic stereo stadium roar, rhythmic clapping, and cheers!
static const int CHEER_FRAMES = 213120; // 4.44 seconds @ 48000 Hz
static short g_crowdCheerBank[CHEER_FRAMES * 2]; // Interleaved Stereo (L, R)
static std::atomic<int> g_cheerTriggerSeq{0};

static void initCrowdCheerSound() {
    // 1. First priority: load authentic MP3-converted PCM crowd audio from package or disk
    const char* pcmPaths[] = {
        "/app0/assets/audio/cheer.pcm",
        "/app0/cheer.pcm",
        "/data/GH/cheer.pcm",
        "/mnt/usb0/GH/cheer.pcm",
        "cheer.pcm"
    };
    for (const char* path : pcmPaths) {
        FILE* fp = fopen(path, "rb");
        if (fp) {
            size_t bytesRead = fread(g_crowdCheerBank, 1, sizeof(g_crowdCheerBank), fp);
            fclose(fp);
            if (bytesRead >= 20000) {
                return; // Custom crowd cheering loaded successfully!
            }
        }
    }

    // 2. Fallback procedural synthesis if custom PCM not present on filesystem
    uint32_t rngL = 0x13579BDFu;
    uint32_t rngR = 0x2468ACE0u;
    auto nextNoise = [](uint32_t& st) -> float {
        st ^= st << 13;
        st ^= st >> 17;
        st ^= st << 5;
        return ((float)(st & 0xFFFFu) / 32768.0f) - 1.0f;
    };

    float lpL1 = 0.0f, lpL2 = 0.0f, bpL = 0.0f;
    float lpR1 = 0.0f, lpR2 = 0.0f, bpR = 0.0f;
    float wPhase1 = 0.0f, wPhase2 = 0.0f, wPhase3 = 0.0f;

    for (int i = 0; i < CHEER_FRAMES; i++) {
        float t = (float)i / (float)RATE;

        // Swelling stadium envelope: fast 0.25s swell, sustained roar, smooth fade out
        float swell = std::clamp(t / 0.25f, 0.0f, 1.0f);
        float decay = (t > 2.0f) ? std::exp(-(t - 2.0f) * 1.65f) : 1.0f;
        float waveMod = 0.88f + 0.12f * std::sin(t * 7.5f) * std::cos(t * 4.3f);
        float masterEnv = swell * decay * waveMod;

        float nL = nextNoise(rngL);
        float nR = nextNoise(rngR);

        // Multi-band crowd roar (warm low-mid stadium hall resonance + vocal formant band)
        lpL1 += (nL - lpL1) * 0.045f;
        lpL2 += (nL - lpL2) * 0.18f;
        bpL  += ((lpL2 - lpL1) - bpL) * 0.12f;

        lpR1 += (nR - lpR1) * 0.045f;
        lpR2 += (nR - lpR2) * 0.18f;
        bpR  += ((lpR2 - lpR1) - bpR) * 0.12f;

        // Dense individual hand-clap impulses scattered across the stereo field
        float clapEnvL = 0.0f, clapEnvR = 0.0f;
        int clapTickL = (i + 137) % 680;
        int clapTickR = (i + 419) % 730;
        if (clapTickL < 95) clapEnvL = std::exp(-(float)clapTickL * 0.045f) * 0.55f;
        if (clapTickR < 95) clapEnvR = std::exp(-(float)clapTickR * 0.045f) * 0.55f;
        float clapL = (nL - lpL2) * clapEnvL;
        float clapR = (nR - lpR2) * clapEnvR;

        // Stadium crowd whistles (3 distinct celebratory pitch arcs)
        float whistleL = 0.0f, whistleR = 0.0f;
        if (t > 0.18f && t < 1.15f) {
            float wt = t - 0.18f;
            float wf = 2150.0f + 380.0f * std::sin(wt * 4.2f);
            wPhase1 += (2.0f * 3.14159265f * wf) / (float)RATE;
            float wEnv = std::sin(std::clamp(wt / 0.97f, 0.0f, 1.0f) * 3.14159265f) * 0.16f;
            whistleL += std::sin(wPhase1) * wEnv;
            whistleR += std::sin(wPhase1) * wEnv * 0.65f;
        }
        if (t > 0.55f && t < 1.75f) {
            float wt = t - 0.55f;
            float wf = 2480.0f + 290.0f * std::sin(wt * 3.6f);
            wPhase2 += (2.0f * 3.14159265f * wf) / (float)RATE;
            float wEnv = std::sin(std::clamp(wt / 1.20f, 0.0f, 1.0f) * 3.14159265f) * 0.14f;
            whistleL += std::sin(wPhase2) * wEnv * 0.60f;
            whistleR += std::sin(wPhase2) * wEnv;
        }
        if (t > 1.25f && t < 2.45f) {
            float wt = t - 1.25f;
            float wf = 1980.0f + 420.0f * std::sin(wt * 3.1f);
            wPhase3 += (2.0f * 3.14159265f * wf) / (float)RATE;
            float wEnv = std::sin(std::clamp(wt / 1.20f, 0.0f, 1.0f) * 3.14159265f) * 0.13f;
            whistleL += std::sin(wPhase3) * wEnv * 0.85f;
            whistleR += std::sin(wPhase3) * wEnv * 0.85f;
        }

        float mixL = (lpL1 * 0.70f + bpL * 1.45f + clapL + whistleL) * masterEnv;
        float mixR = (lpR1 * 0.70f + bpR * 1.45f + clapR + whistleR) * masterEnv;

        g_crowdCheerBank[i * 2]     = (short)std::clamp((int)(mixL * 23000.0f), -32000, 32000);
        g_crowdCheerBank[i * 2 + 1] = (short)std::clamp((int)(mixR * 23000.0f), -32000, 32000);
    }
}

static std::atomic<float> g_whammyAmount{0.0f}; // 0.0f .. 1.0f live whammy bar / stick deflection

// Safely extract analog stick / whammy bar deflection (0.0f .. 1.0f) from OrbisPadData
static float extractWhammyFromPad(const OrbisPadData& pd, int buttons) {
    float maxDeflect = 0.0f;
    // In Sony ScePadData / OpenOrbis OrbisPadData, the 4 analog stick axes (lx, ly, rx, ry)
    // immediately follow uint32_t buttons at byte offsets 4..7 (centered at 128).
    // Use Right Stick (offsets 6..7) and Left Stick X (offset 4) with a clean deadzone so fret buttons never false-trigger whammy!
    if (sizeof(OrbisPadData) >= 8) {
        const uint8_t* raw = reinterpret_cast<const uint8_t*>(&pd);
        for (int a = 4; a < 8; a++) {
            float d = std::fabs((float)raw[a] - 128.0f) / 127.0f;
            if (d > 0.28f && d <= 1.0f) {
                float norm = (d - 0.28f) / 0.72f;
                if (norm > maxDeflect) maxDeflect = norm;
            }
        }
    }
    // Allow L3 (0x0002) or R3 (0x0004) click to trigger whammy modulation (NEVER Square/R1/Cross which are Blue/Orange fret buttons!)
    int activeFretMasks = 0;
    for (int l = 0; l < 6; l++) activeFretMasks |= g_laneMasks[l].load();
    int whammyClickMask = (0x00000002 | 0x00000004) & ~activeFretMasks;
    if (buttons & whammyClickMask) {
        maxDeflect = 1.0f;
    }
    return std::clamp(maxDeflect, 0.0f, 1.0f);
}

static std::atomic<int> g_appState{STATE_MAIN_MENU};
static std::atomic<int64_t> g_submitted{0};
static std::atomic<uint64_t> g_audioTicks{0};
static std::atomic<int64_t> g_seekRequestFrame{-999999999LL};
static std::atomic<int> g_held{0}, g_calibMs{0};
static std::atomic<int> g_uiPressed{0};
static std::atomic<int> g_stickYDelta{0};
static std::atomic<int> g_stickXDelta{0};
static int g_timingProfile = 1, g_scrollPercent = 100;
static std::atomic<bool> g_tapMode{false};
static std::atomic<bool> g_botAutoplay{false};
static std::atomic<bool> g_appQuitRequested{false};

static Ev g_ring[256];
static std::atomic<uint32_t> g_head{0}, g_tail{0};
static int g_audio = -1;
static riff::Input g_input;

// Publish changes for the input and audio workers from the menu thread.
static void applyOptions() {
    using namespace menu;
    g_gemSize = g_extra.get(Size);
    g_fadePixels = g_extra.get(Fade);
    g_surfaceOpacity = g_extra.get(Opacity);
    g_hitFlames = g_extra.get(Flames);
    g_cheerVolume.store(g_extra.get(Crowd));
    g_powerVolume.store(g_extra.get(PowerVolume));
    g_missPitch.store(g_extra.get(Pitch));
    g_missVariation.store(g_extra.get(Variation));
    g_stemReduction.store(g_extra.get(Stem));
    g_input.mode.store(g_extra.get(Input));
    g_tiltThreshold.store(g_extra.get(Tilt));
    g_whammyDeadzone.store(g_extra.get(Deadzone));
    g_whammyGain.store(g_extra.get(Gain));
}
static void applyTiming(Game& game, int diff) {
    game.setTiming(diff, g_timingProfile, g_extra.get(menu::Window),
                   g_extra.get(menu::FretGrace), g_extra.get(menu::FollowGrace));
    game.feedback.cooldownMs = g_missCooldown;
    game.soloGrace = g_extra.get(menu::SoloGrace)*.001;
}
static void saveUserSettings() {
    mkdir("/data/GH", 0777);
    FILE* f = fopen("/data/GH/riff8_settings.ini", "wb");
    if (!f) return;
    fprintf(f, "highway_theme=%d\n", fretboardTheme);
    fprintf(f, "random_highway=%d\n", g_randomHighwayEachSong ? 1 : 0);
    fprintf(f, "timing_profile=%d\nscroll_percent=%d\n", g_timingProfile, g_scrollPercent);
    fprintf(f, "tap_mode=%d\n", g_tapMode.load() ? 1 : 0);
    fprintf(f, "calib_ms=%d\n", g_calibMs.load());
    fprintf(f, "ctrl_preset=%d\n", controllerPreset);
    fprintf(f, "song_sort_mode=%d\n", g_songSortMode);
    fprintf(f, "theme_preset=%d\n", g_themePresetIdx);
    fprintf(f, "menu_bg_video=%d\n", g_menuBgVideoEnabled ? 1 : 0);
    fprintf(f, "bg_pool_mode=%d\n", g_bgPoolMode);
    fprintf(f, "song_mp4_priority=%d\n", g_songSpecificMp4Priority ? 1 : 0);
    fprintf(f, "selected_bg_idx=%d\n", g_selectedBgDropdownIdx);
    fprintf(f, "selected_bg_path=%s\n", g_selectedBgUserPath.c_str());
    fprintf(f, "miss_mode=%d\nmiss_volume=%d\nmiss_cooldown_ms=%d\n",
            g_missMode, g_missVolume, g_missCooldown);
    fprintf(f, "bot_autoplay=%d\n", g_botAutoplay.load() ? 1 : 0);
    fprintf(f, "song_browser_style=%d\n", g_songBrowserStyle);
    for (int s = 0; s < NUM_COLOR_SLOTS; s++) {
        fprintf(f, "slot_h_%d=%d\n", s, g_themeSlotH[s]);
        fprintf(f, "slot_s_%d=%d\n", s, g_themeSlotS[s]);
        fprintf(f, "slot_v_%d=%d\n", s, g_themeSlotV[s]);
    }
    for (int i = 0; i < 6; i++) {
        fprintf(f, "lane_mask_%d=%d\n", i, g_laneMasks[i].load());
    }
    g_extra.write(f);
    fclose(f);
}

static void loadUserSettings() {
    FILE* f = fopen("/data/GH/riff8_settings.ini", "rb");
    if (!f) f = fopen("/data/GH/riff7_settings.ini", "rb");
    if (!f) f = fopen("/data/GH/riff6_settings.ini", "rb");
    if (!f) f = fopen("/data/GH/riff5_settings.ini", "rb");
    if (!f) f = fopen("/data/GH/riff4_settings.ini", "rb");
    if (!f) f = fopen("/data/GH/riff3_settings.ini", "rb");
    if (!f) f = fopen("/data/GH/riff2_settings.ini", "rb");
    if (!f) f = fopen("/data/GH/riff_settings.ini", "rb"); // import R1, never write to it
    if (!f) {
        recomputeThemeColorsFromHsv();
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        std::string k = trimStr(line);
        std::string vStr = trimStr(eq + 1);
        int val = atoi(vStr.c_str());
        if (g_extra.read(k, val)) continue;
        if (k == "highway_theme") fretboardTheme = std::clamp(val, 0, NUM_HIGHWAYS - 1);
        else if (k == "random_highway") g_randomHighwayEachSong = (val != 0);
        else if (k == "timing_profile") g_timingProfile = std::clamp(val, 0, 2);
        else if (k == "scroll_percent") g_scrollPercent = std::clamp(val, 75, 150);
        else if (k == "tap_mode") g_tapMode.store(val != 0);
        else if (k == "calib_ms") g_calibMs.store(std::clamp(val, -250, 250));
        else if (k == "ctrl_preset") controllerPreset = std::clamp(val, 0, NUM_CTRL_PRESETS - 1);
        else if (k == "song_sort_mode") g_songSortMode = std::clamp(val, 0, 3);
        else if (k == "theme_preset") g_themePresetIdx = std::clamp(val, 0, NUM_THEME_PRESETS - 1);
        else if (k == "menu_bg_video") g_menuBgVideoEnabled = (val != 0);
        else if (k == "bg_pool_mode") g_bgPoolMode = std::clamp(val, 0, 2);
        else if (k == "song_mp4_priority") g_songSpecificMp4Priority = (val != 0);
        else if (k == "selected_bg_idx") g_selectedBgDropdownIdx = std::max(0, val);
        else if (k == "selected_bg_path") g_selectedBgUserPath = vStr;
        else if (k == "miss_mode") g_missMode = std::clamp(val, 0, miss::ModeCount - 1);
        else if (k == "miss_volume") g_missVolume = std::clamp(val, 0, 100);
        else if (k == "miss_cooldown_ms") g_missCooldown = std::clamp(val, miss::minCooldown, miss::maxCooldown);
        // Keep R3 mute and custom choices. Its 25% factory level was for the old pick.
        else if (k == "pick_volume" && val != 25) g_missVolume = std::clamp(val, 0, 100);
        else if (k == "flub_sound") g_missMode = val ? miss::Auto : miss::Off;
        else if (k == "bot_autoplay") g_botAutoplay.store(val != 0);
        else if (k == "song_browser_style") g_songBrowserStyle = std::clamp(val, 0, 1);
        else if (k.rfind("slot_h_", 0) == 0) {
            int idx = atoi(k.c_str() + 7);
            if (idx >= 0 && idx < NUM_COLOR_SLOTS) g_themeSlotH[idx] = std::clamp(val, 0, 359);
        } else if (k.rfind("slot_s_", 0) == 0) {
            int idx = atoi(k.c_str() + 7);
            if (idx >= 0 && idx < NUM_COLOR_SLOTS) g_themeSlotS[idx] = std::clamp(val, 0, 100);
        } else if (k.rfind("slot_v_", 0) == 0) {
            int idx = atoi(k.c_str() + 7);
            if (idx >= 0 && idx < NUM_COLOR_SLOTS) g_themeSlotV[idx] = std::clamp(val, 0, 100);
        } else if (k.rfind("lane_mask_", 0) == 0) {
            int idx = atoi(k.c_str() + 10);
            if (idx >= 0 && idx < 6 && val > 0) g_laneMasks[idx].store(val);
        }
    }
    fclose(f);
    recomputeThemeColorsFromHsv();
}

static std::atomic<bool> g_catalogDirty{false};

// 55ms baseline HDMI & AudioOut DMA hardware latency compensation for TV display sync
static const double HW_AUDIO_LATENCY_SEC = 0.055;

// The audio thread advances in 512-frame blocks. Interpolate within the
// current block for both input and video, centred on the old calibration.
// Clamping bounds drift during stalls and across pause or seek transitions.
static std::atomic<int64_t> g_clockOffsetUs{0};
static double songTime() {
    double frame = double(g_submitted.load());
    const int state = g_appState.load();
    if (state == STATE_PLAYING || state == STATE_SYNC) {
        const int64_t us = (int64_t)sceKernelGetProcessTime() + g_clockOffsetUs.load();
        frame = std::clamp(us * (RATE / 1e6), frame - GRAIN * .5, frame + GRAIN * .5);
    }
    return (frame - 2 * GRAIN) / RATE - HW_AUDIO_LATENCY_SEC - (state==STATE_SYNC ? 0 : g_calibMs.load()) / 1000.0;
}

static void requestSeekSec(double targetSec) {
    int64_t frame = int64_t(std::llround(targetSec * RATE));
    g_guitarDip.store(false);
    g_missRequest.store(0);
    g_powerUntil=-10;
    g_powerCue.store(0);
    g_tiltPulse.store(false);
    g_seekRequestFrame.store(frame);
}

static void* audioThread(void*) {
    // Elevate audio output thread priority to avoid any thread starvation/jitter
    struct sched_param param;
    param.sched_priority = 90;
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);

    static short silence[GRAIN * 2];
    static short pcmBuf[GRAIN * 2];
    static short stemBuf[GRAIN * 2];
    miss::GuitarGain guitarGain;
    int lastState = -1, syncSeq = 0;
    int lastHandledCheerSeq = 0;
    int activeCheerPos = CHEER_FRAMES;

    while (!g_appQuitRequested.load()) {
        int state = g_appState.load();
        int64_t seekTarget = g_seekRequestFrame.exchange(-999999999LL);

        if (seekTarget != -999999999LL) {
            pthread_mutex_lock(&g_vorbisMutex);
            uint64_t sampleTarget = (seekTarget > 0) ? (uint64_t)seekTarget : 0ULL;
            for (int s = 0; s < g_numAudioStems; s++) {
                if (sampleTarget == 0ULL) {
                    g_audioStems[s].seekStart();
                } else {
                    g_audioStems[s].seekSample48k(sampleTarget);
                }
            }
            g_submitted.store(seekTarget);
            pthread_mutex_unlock(&g_vorbisMutex);
        }

        if (state != lastState || seekTarget != -999999999LL) {
            if (lastState == STATE_SETTINGS && state != STATE_SETTINGS) activeCheerPos = CHEER_FRAMES;
            lastState = state;
            guitarGain = {};
            g_missSound.stop();
            g_chimes.start(0,0);
        }
        const int cue = g_missRequest.exchange(0);
        const int preview = g_previewRequest.exchange(0);

        // Song completion and settings previews share the same crowd mix.
        int curCheerSeq = g_cheerTriggerSeq.load();
        if (curCheerSeq != lastHandledCheerSeq) {
            lastHandledCheerSeq = curCheerSeq;
            activeCheerPos = 0;
        }

        short* outPtr = silence;
        if (state == STATE_SYNC) {
            if (syncSeq != g_syncSeq.load()) {
                syncSeq = g_syncSeq.load();
                g_submitted.store(0);
            }
            activeCheerPos = CHEER_FRAMES;
            const int64_t pos=g_submitted.load();
            g_click.fill(pcmBuf,GRAIN,pos);
            outPtr=pcmBuf;
            g_submitted.store(pos+GRAIN);
        } else if (state == STATE_PLAYING) {
            int64_t pos = g_submitted.load();
            const bool dip = g_guitarDip.load();
            if (pos >= 0 && pos < g_totalFrames.load()) {
                pthread_mutex_lock(&g_vorbisMutex);
                if (g_numAudioStems == 1) {
                    int got = g_audioStems[0].read48kStereoFrames(pcmBuf, GRAIN);
                    if (got < GRAIN) {
                        memset(pcmBuf + got * 2, 0, (size_t)(GRAIN - got) * 2 * sizeof(short));
                    }
                    // A full song mix never gets filtered or attenuated.
                    outPtr = pcmBuf;
                } else if (g_numAudioStems > 1) {
                    const int reduction = g_stemReduction.load();
                    memset(pcmBuf, 0, sizeof(pcmBuf));
                    for (int s = 0; s < g_numAudioStems; ++s) {
                        int got = g_audioStems[s].read48kStereoFrames(stemBuf, GRAIN);
                        for (int f = 0; f < got; ++f) {
                            int gain = s == g_guitarIndex ? guitarGain.step(dip, reduction) : 2 * miss::GuitarGain::full;
                            for (int channel = 0; channel < 2; ++channel) {
                                int i = 2 * f + channel;
                                int sum = pcmBuf[i] + miss::GuitarGain::sample(stemBuf[i], gain);
                                pcmBuf[i] = short(std::clamp(sum, -32768, 32767));
                            }
                        }
                    }
                    outPtr = pcmBuf;
                }
                pthread_mutex_unlock(&g_vorbisMutex);
            }
            g_submitted.store(pos + GRAIN);
        }

        if (state == STATE_PLAYING) {
            g_missSound.observe(outPtr, GRAIN);
            if (cue) g_missSound.start(cue, false, g_missPitch.load(), g_missVariation.load());
        } else if (state == STATE_SETTINGS && preview) {
            g_missSound.start(preview, true, g_missPitch.load(), g_missVariation.load());
        }
        if (g_missSound.active()) {
            if (outPtr == silence) {
                memset(pcmBuf, 0, sizeof(pcmBuf));
                outPtr = pcmBuf;
            }
            g_missSound.mix(outPtr, GRAIN);
        }

        const int chime=g_powerCue.exchange(0);
        if (chime && (state==STATE_PLAYING || state==STATE_SETTINGS))
            g_chimes.start(chime,g_powerVolume.load());
        if (g_chimes.active()) {
            if (outPtr==silence) {
                memset(pcmBuf,0,sizeof(pcmBuf));
                outPtr=pcmBuf;
            }
            g_chimes.mix(outPtr,GRAIN);
        }
        // Mix active Stadium Crowd Cheering & Applause (plays during song finish & into Results screen)
        if (activeCheerPos < CHEER_FRAMES) {
            if (outPtr == silence) {
                memset(pcmBuf, 0, sizeof(pcmBuf));
                outPtr = pcmBuf;
            }
            // Smooth natural volume mixing: comfortable ~26% max volume (sitting warmly behind song finish),
            // with 1.2s cosine swell-in and 2.2s smooth quadratic fade-out tail
            const float maxCheerVol = miss::cheerGain(g_cheerVolume.load());
            const int fadeInFrames = 48000 * 120 / 100; // ~1.20s smooth swell
            const int fadeOutFrames = 48000 * 22 / 10;  // ~2.20s natural fade tail
            const int fadeOutStart = CHEER_FRAMES - fadeOutFrames;

            for (int f = 0; f < GRAIN && activeCheerPos < CHEER_FRAMES; f++, activeCheerPos++) {
                float env = 1.0f;
                if (activeCheerPos < fadeInFrames) {
                    float s = (float)activeCheerPos / (float)fadeInFrames;
                    env = 0.5f * (1.0f - cosf(s * 3.14159265f)); // Smooth cosine swell
                } else if (activeCheerPos > fadeOutStart) {
                    float tail = (float)(CHEER_FRAMES - activeCheerPos) / (float)fadeOutFrames;
                    env = tail * tail; // Quadratic fade-out
                }
                float gain = maxCheerVol * env;

                int cL = (int)((float)g_crowdCheerBank[activeCheerPos * 2] * gain);
                int cR = (int)((float)g_crowdCheerBank[activeCheerPos * 2 + 1] * gain);
                int L = (int)outPtr[f * 2]     + cL;
                int R = (int)outPtr[f * 2 + 1] + cR;
                outPtr[f * 2]     = (short)std::clamp(L, -32768, 32767);
                outPtr[f * 2 + 1] = (short)std::clamp(R, -32768, 32767);
            }
        }

        const int audioResult=sceAudioOutOutput(g_audio, outPtr);
        if (state == STATE_PLAYING || state == STATE_SYNC) {
            g_clockOffsetUs.store((g_submitted.load() + GRAIN / 2) * 1000000LL / RATE -
                                  (int64_t)sceKernelGetProcessTime());
        }
        if (state==STATE_SYNC) g_syncActive.store(audioResult<0 ? -syncSeq : syncSeq);
        g_audioTicks.fetch_add(GRAIN);

    }
    return nullptr;
}

static void* instrumentThread(void*) {
    riff::Edges edges;
    int normal=0,solo=0;
    uint64_t repeatX = 0, repeatY = 0, lastAnalog = 0;
    while (!g_input.stop.load()) {
        OrbisPadData sticks{};
        bool guitar = false;
        riff::State s = g_input.poll(sticks, guitar);
        uint32_t map[5];
        for (int i = 0; i < 5; ++i) map[i] = g_laneMasks[i].load();
        const auto e = edges.update(s, map, guitar, g_tiltThreshold.load());
        const int previous = g_held.exchange(e.held);
        if (e.pressed) g_uiPressed.fetch_or(int(e.pressed));
        const uint64_t clock = sceKernelGetProcessTime();
        const int state = g_appState.load();
        const bool playing = state == STATE_PLAYING;
        const bool syncing = state == STATE_SYNC && g_syncActive.load()==g_syncSeq.load();
        if (playing && e.tilted) g_tiltPulse.store(true);
        const bool rowChange = normal!=e.normal || solo!=e.solo;
        normal=e.normal; solo=e.solo;
        // The event queue has one producer. Never overwrite an unread strum.
        if ((playing && (e.strummed || previous != e.held || rowChange)) || (syncing && e.strummed)) {
            const uint32_t h = g_head.load();
            if (h - g_tail.load() < 256) {
                g_ring[h % 256] = {songTime(), e.held, e.strummed, normal, solo};
                g_head.store(h + 1);
            }
        }
        // Preserve the mixer's original analog response time at a faster input rate.
        if (clock - lastAnalog >= 10000) {
            lastAnalog = clock;
            float w = playing ? riff::whammyAmount(s.whammy,
                extractWhammyFromPad(sticks, sticks.buttons),
                g_whammyDeadzone.load(), g_whammyGain.load()) : 0.f;
            float old = g_whammyAmount.load();
            g_whammyAmount.store(std::clamp(w, old - 0.035f, old + 0.08f));
        }
        if (!playing) {
            auto move = [clock](int a, int b, int c, uint64_t& repeat, std::atomic<int>& delta) {
                int d = (a < 50 || b < 50 || c < 50) ? -1 :
                        (a > 205 || b > 205 || c > 205) ? 1 : 0;
                if (!d) repeat = 0;
                else if (clock >= repeat) { delta.store(d); repeat = clock + 400000; }
            };
            move(sticks.leftStick.x, sticks.rightStick.x, s.x, repeatX, g_stickXDelta);
            move(sticks.leftStick.y, sticks.rightStick.y, s.y, repeatY, g_stickYDelta);
        }
        g_input.show(e,edges.armed);
        sceKernelUsleep(2000);
    }
    return nullptr;
}

static bool g_menuVideoModeActive = false;

static void ensureMenuBackdropVideoOpen(bool forceNextRandom = false) {
    static bool unavailable=false;
    if (!g_menuBgVideoEnabled) {
        if (g_menuVideoModeActive || g_mp4Player.isDecodable) {
            g_mp4Player.close();
            g_menuVideoModeActive = false;
        }
        return;
    }
    if (!forceNextRandom && unavailable) return;
    if (forceNextRandom || !g_menuVideoModeActive || !g_mp4Player.isDecodable) {
        g_mp4Player.close();
        openSongOrDefaultVideo(g_mp4Player, "");
        g_menuVideoModeActive = g_mp4Player.isDecodable;
        unavailable=!g_menuVideoModeActive;
    }
}

static void renderMenuBackdrop(uint32_t* fb, int darkenAlpha = 22) {
    double menuTimeSec = (double)g_audioTicks.load() / (double)RATE;
    if (g_menuBgVideoEnabled && g_menuVideoModeActive && g_mp4Player.isDecodable) {
        if (g_mp4Player.updateAndBlitMenuBackdrop(menuTimeSec, fb, g_themeBgPrimary, g_themeBgSecondary, darkenAlpha)) {
            return;
        }
    }
    gradRectV(fb, 0, 0, W, H, g_themeBgPrimary, g_themeBgSecondary);
}

// ---------------------------------------------------------------- Load Song & Difficulty
static bool startSongSession(const SongEntry& se, int diffIdx, double customStartSec, Chart& chart, Game& game) {
    g_appState.store(STATE_TRACKLIST);

    pthread_mutex_lock(&g_vorbisMutex);
    for (int s = 0; s < MAX_AUDIO_STEMS; s++) {
        g_audioStems[s].close();
    }
    g_guitarIndex = -1;
    g_numAudioStems = 0;
    g_silentClockFallback = false;
    g_guitarDip.store(false);

    uint64_t maxSamples = 0;
    std::vector<std::string> stems = se.audioStemPaths;
    std::string dummyFmt;
    if (stems.empty()) {
        collectSongAudioStems(se.dir, se.prefix, stems, dummyFmt);
    }

    // Open all discovered stems natively (.opus, .ogg, .mp3, .flac, .wav)
    for (size_t i = 0; i < stems.size() && g_numAudioStems < MAX_AUDIO_STEMS; i++) {
        if (g_audioStems[g_numAudioStems].open(stems[i])) {
            uint64_t len = g_audioStems[g_numAudioStems].totalSamples48k;
            if (len > maxSamples) maxSamples = len;
            if (miss::isGuitar(stems[i], se.prefix)) g_guitarIndex = g_numAudioStems;
            g_numAudioStems++;
        }
    }

    // Fallback check for sibling song.opus / song.ogg / song.mp3 / song.flac / song.wav
    if (g_numAudioStems == 0) {
        const char* fallbacks[] = {"song.opus", "song.ogg", "song.mp3", "song.flac", "song.wav", "guitar.opus", "guitar.ogg", "audio.opus", "audio.ogg"};
        for (const char* fbName : fallbacks) {
            std::string cand = se.dir + se.prefix + fbName;
            if (fileExists(cand) && g_audioStems[0].open(cand)) {
                maxSamples = g_audioStems[0].totalSamples48k;
                g_numAudioStems = 1;
                break;
            }
        }
    }

    if (g_numAudioStems < 2) g_guitarIndex = -1;
    Chart loaded;
    std::string used;
    if (!loadAnySongChartInDir(se, diffIdx, loaded, &used) || loaded.notes.empty()) {
        double audioDurSec = (maxSamples > 0) ? ((double)maxSamples / (double)RATE) : 210.0;
        generateProceduralFallbackChart(audioDurSec, diffIdx, se.title + se.artist, loaded);
    }

    loaded.title = se.title;
    loaded.artist = se.artist;
    loaded.charter = se.charter;

    if (se.delaySec != 0.0) {
        for (auto& n : loaded.notes) n.time += se.delaySec;
        for (auto& t : loaded.tempos) t.time += se.delaySec;
        for (auto& s : loaded.sections) s.time += se.delaySec;
        for (auto& l : loaded.lyrics) {
            l.time += se.delaySec;
            l.endTime += se.delaySec;
            for (auto& w : l.words) w.time += se.delaySec;
        }
    }
    if (loaded.lyrics.empty()) {
        loadSongLyricsFile(se.dir, loaded.lyrics);
    }
    if (!se.chapters.empty() && loaded.sections.size() < se.chapters.size()) {
        loaded.sections = se.chapters;
    }

    double chartDur = loaded.notes.empty() ? 210.0 : (loaded.notes.back().time + loaded.notes.back().sustain + 6.0);
    uint64_t chartSamples = (uint64_t)(chartDur * RATE);
    if (g_numAudioStems == 0) {
        g_silentClockFallback = true;
        maxSamples = chartSamples;
    } else if (maxSamples < chartSamples) {
        // Ensure audio playback window never cuts off before the last note ends
        maxSamples = chartSamples;
    }

    if (maxSamples == 0) maxSamples = (uint64_t)(RATE * 600);
    g_totalFrames = (int64_t)maxSamples;
    pthread_mutex_unlock(&g_vorbisMutex);

    chart = loaded;
    game.reset(&chart, diffIdx, g_timingProfile);
    applyTiming(game, diffIdx);

    // Stage background image fallback: ONLY use dedicated widescreen stage backgrounds,
    // NEVER stretch square album.png/album.jpg/cover.png/cover.jpg as the stage background!
    std::string songBg;
    const char* extList[] = {
        "background.png", "background.jpg", "background.jpeg",
        "bg.png", "bg.jpg", "bg.jpeg",
        "video.png", "video.jpg"
    };
    for (const char* ext : extList) {
        std::string cand = se.dir + ext;
        if (FILE* f = fopen(cand.c_str(), "rb")) {
            fclose(f);
            songBg = cand;
            break;
        }
    }

    // Open song's own .mp4 if present & prioritized; otherwise open selected/random background MP4!
    g_menuVideoModeActive = false;
    g_mp4Player.close();
    if(g_extra.get(menu::StageVideo)) openSongOrDefaultVideo(g_mp4Player, se.dir);
    g_lamp={};
    g_lyrics.prepare(chart);
    g_frameTimes={};

    if (g_randomHighwayEachSong) {
        fretboardTheme = pickRandomHighwayIndex(fretboardTheme);
    }

    buildStageCaches(songBg.empty() ? nullptr : songBg.c_str(), fretboardTheme);
    if(!g_extra.get(menu::StageVideo)){
        // Precompose all three variants against the still backdrop. A frame
        // is now a single copy even with the translucent highway enabled.
        for(auto* layer:g_stageCacheFb){
            highway::composeStage(g_workFb,layer,g_stageBackdrop,W,H,g_opaqueDeck,g_cachedFade);
            memcpy(layer,g_workFb,W*H*sizeof(uint32_t));
        }
    }

    double startSec = (customStartSec > 0.0) ? customStartSec : se.startOffsetSec;
    int64_t initialFrame = (startSec > 0.0) ? (int64_t)(startSec * RATE) : -leadFrames;
    g_submitted.store(initialFrame);
    if (startSec > 0.0) {
        game.seekTo(startSec);
        requestSeekSec(startSec);
    } else {
        requestSeekSec(-double(leadFrames)/RATE);
    }

    g_tail.store(g_head.load());
    g_appState.store(STATE_PLAYING);
    return true;
}

// ============================================================================
// MYLIVEWALLPAPERS REAL WALLPAPER FRAME PREVIEW & THUMBNAIL RENDERERS (v1.56)
// Displays the actual decoded H.264 IDR keyframe / thumbnail fetched directly
// from https://mylivewallpapers.com/wp-content/uploads/... (zero fake art!)
// ============================================================================
static void drawWallpaperPhotoThumbnail(uint32_t* fb, int tx, int ty, int tw, int th, const MlwWallpaperItem& item) {
    if (tw <= 0 || th <= 0) return;
    ensureMlwPreviewWorkerRunning();

    if (!blitMlwRealPreviewRect(fb, W, H, tx, ty, tw, th, item.id)) {
        rect(fb, tx, ty, tw, th, C(10, 16, 30));
        drawTextCentered(fb, tx + tw / 2, ty + th / 2 - 6, 1, "LOAD", C(148, 163, 184));
    }
    // Crisp 1px outline without darkening the decoded video frame!
    hline(fb, tx, tx + tw, ty, 1, C(56, 189, 248));
    hline(fb, tx, tx + tw, ty + th - 1, 1, C(56, 189, 248));
    vline(fb, tx, ty, ty + th, 1, C(56, 189, 248));
    vline(fb, tx + tw - 1, ty, ty + th, 1, C(56, 189, 248));
}

static void drawWallpaperPhotoPreview(uint32_t* fb, int px, int py, int pw, int ph, const MlwWallpaperItem& item, double animTime) {
    (void)animTime;
    if (pw <= 0 || ph <= 0) return;
    ensureMlwPreviewWorkerRunning();

    bool hasRealPreview = blitMlwRealPreviewRect(fb, W, H, px, py, pw, ph, item.id);
    if (!hasRealPreview) {
        rect(fb, px, py, pw, ph, C(8, 14, 26));
        drawTextHDCentered(fb, px + pw / 2, py + ph / 2 - 12,
                           "FETCHING PREVIEW...", C(250, 204, 21), false, pw - 16);
        drawTextHDCentered(fb, px + pw / 2, py + ph / 2 + 12,
                           item.resolution.c_str(), C(148, 163, 184), false, pw - 16);
    }

    // Viewfinder Corner Brackets strictly inside bounds
    const int bLen = 14, bThick = 2;
    uint32_t hudCol = C(56, 189, 248);
    rect(fb, px + 4, py + 4, bLen, bThick, hudCol);
    rect(fb, px + 4, py + 4, bThick, bLen, hudCol);
    rect(fb, px + pw - 4 - bLen, py + 4, bLen, bThick, hudCol);
    rect(fb, px + pw - 4 - bThick, py + 4, bThick, bLen, hudCol);
    rect(fb, px + 4, py + ph - 4 - bThick, bLen, bThick, hudCol);
    rect(fb, px + 4, py + ph - 4 - bLen, bThick, bLen, hudCol);
    rect(fb, px + pw - 4 - bLen, py + ph - 4 - bThick, bLen, bThick, hudCol);
    rect(fb, px + pw - 4 - bThick, py + ph - 4 - bLen, bThick, bLen, hudCol);

    // Bounded bottom status pill inside the frame
    rectAlpha(fb, px + 8, py + ph - 26, pw - 16, 20, C(4, 8, 18), 195);
    drawTextHDCentered(fb, px + pw / 2, py + ph - 24,
                       hasRealPreview ? "LIVE VIDEO PREVIEW" : "CONNECTING...",
                       hasRealPreview ? C(52, 211, 153) : C(250, 204, 21), false, pw - 20);

    // Crisp 2px neon outline without darkening the decoded video preview!
    hline(fb, px, px + pw, py, 2, C(168, 85, 247));
    hline(fb, px, px + pw, py + ph - 2, 2, C(168, 85, 247));
    vline(fb, px, py, py + ph, 2, C(168, 85, 247));
    vline(fb, px + pw - 2, py, py + ph, 2, C(168, 85, 247));
}


#include "riff_panel.h"
#include "ui/bindings.h"

// ---------------------------------------------------------------- Main Application Loop
int main() {
    OrbisUserServiceInitializeParams up; up.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&up);
    OrbisUserServiceUserId uid = 0; sceUserServiceGetInitialUser(&uid);

    if (!videoInit()) { for (;;) sceKernelUsleep(1000000); }
    sceSystemServiceHideSplashScreen();

    g_recordedMiss = g_missSound.init(uint32_t(sceKernelGetProcessTime()),
        [](int index, short* stereo, int capacity) {
            return miss::readWav("/app0/assets/audio/misses", index, stereo, capacity);
        });
    initCrowdCheerSound();
    g_chimes.bake();
    applyControllerPreset(3);
    loadUserSettings();
    applyOptions();
    stage::art.load("/app0/assets/ui");
    loadSongPlayStats();
    initStarLookups();
    initBridgeDefaultCatalog();
    buildStageCaches(nullptr, fretboardTheme);
    ensureMenuBackdropVideoOpen(true);

    std::vector<SongEntry> catalog = discoverSongs();

    g_input.start(uid, instrumentThread);
    sceAudioOutInit();
    g_audio = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, GRAIN, RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    g_submitted.store(-leadFrames);
    pthread_t th; pthread_create(&th, NULL, audioThread, NULL);

    Chart chart;
    Game g;

    int selectedSong = 0;
    int selectedDiff = g_extra.get(menu::Difficulty);
    bool showDiffModal = false;
    int selectedChapterIdx = 0;
    int pauseCursor = 0;
    int pauseSectionCursor = 0;
    size_t cachedSectionIdx = 0;
    int resultsCursor = 0;
    int songOutroFrames = 0;


    const uint32_t col[6]    = {C(22, 196, 46), C(228, 30, 42), C(245, 208, 12), C(30, 118, 242), C(238, 116, 14), C(179, 0, 255)};
    const uint32_t bright[6] = {C(74, 245, 96), C(255, 82, 92), C(255, 242, 75), C(96, 175, 255), C(255, 168, 56), C(216, 115, 255)};

    // Build all receptor states once before the first chart. The two-pass
    // sprite capture must never run on a player's first chord or release.
    for(int lane=0;lane<5;++lane) for(int mode=0;mode<3;++mode){
        constexpr float rx=BOT_W*.465f/5;
        drawCloneHeroReceptor(g_workFb,W/2,HIT_Y,rx,rx*.425f,col[lane],bright[lane],
                              mode==1,true,mode==2);
    }

    int mainMenuCursor=0, downloadCursor=0, quickCursor=0;
    bool downloads=false, testMode=false, guide=false, quick=false;
    menu::Cursor prefs;
    std::set<std::string> markedSongs;
    char scanBannerText[128] = "";
    int scanBannerTimer = 0;
    stage::Canvas palette{g_workFb};
    uint32_t lastTheme[4]{};
    int syncStep=0, tiltRest=-1, previewPower=charge::Ready;
    uint64_t syncBegan=0;
    syncgame::Trial trial;
    riff::TiltSource tiltFrom=riff::NoTilt;

    for (;;) {
        // All rendering targets CPU-cached g_workFb for zero uncached video-memory reads!
        uint32_t* fb = g_workFb;
        int pressed = g_uiPressed.exchange(0);
        int state = g_appState.load();
        stage::Screen ui(fb);
        ui.frame=g_extra.get(menu::Motion)?int((g_audioTicks.load()%(RATE*60))*60/RATE):0;
        const uint32_t theme[]={g_themeTrimSecondary,g_themeBgSecondary,g_themeFontPrimary,g_themeFontSecondary};
        if(memcmp(theme,lastTheme,sizeof theme)!=0){
            palette.setPalette(theme[0],theme[1],theme[2],theme[3]);
            memcpy(lastTheme,theme,sizeof theme);
        }
        ui.accent=palette.accent;
        ui.ink=palette.ink;
        ui.secondary=palette.secondary;
        ui.panel=palette.panel;
        auto backdrop=[&](bool home=false){
            bool video=g_menuBgVideoEnabled && g_menuVideoModeActive && g_mp4Player.isDecodable
                       && !(home && g_extra.get(menu::Poster));
            if(video)renderMenuBackdrop(fb);
            if(!home)ui.paper(video);
            return video;
        };
        auto banner=[&](const std::string& s){
            snprintf(scanBannerText,sizeof(scanBannerText),"%s",s.c_str());
            scanBannerTimer=120;
        };
        auto sortSongs=[&](){
            if(catalog.empty())return;
            auto key=catalog[selectedSong].statKey();
            sortSongCatalog(catalog,g_songSortMode);
            for(int i=0;i<int(catalog.size());++i)if(catalog[i].statKey()==key){
                selectedSong=i;
                break;
            }
        };
        auto refreshSongs=[&](){
            markedSongs.clear();
            selectedSong=selectedChapterIdx=0;
            g_catalogDirty.store(false);
            catalog=discoverSongs();
        };
        if(state==STATE_MAIN_MENU || state==STATE_SETTINGS){
            bool bridge=g_bridgeNeedsCatalogRefresh.exchange(false);
            bool rv=g_rvNeedsCatalogRefresh.exchange(false);
            if(bridge||rv){
                refreshBridgeInstalledFlags();
                refreshRhythmverseInstalledFlags();
                refreshSongs();
            }
            if(state==STATE_MAIN_MENU && g_mlwNeedsBgRefresh.exchange(false))ensureMenuBackdropVideoOpen(true);
        }
        selectedSong=std::clamp(selectedSong,0,std::max(0,int(catalog.size())-1));
        auto vertical=[&](int y){
            return ((pressed&ORBIS_PAD_BUTTON_UP)||y<0)?-1:((pressed&ORBIS_PAD_BUTTON_DOWN)||y>0)?1:0;
        };
        if(syncStep){
            g_stickXDelta.store(0);
            g_stickYDelta.store(0);
            const bool green=pressed & ORBIS_PAD_BUTTON_CROSS;
            const bool cancel=pressed & (ORBIS_PAD_BUTTON_CIRCLE|ORBIS_PAD_BUTTON_OPTIONS);
            auto endTest=[&](){
                syncStep=0;
                g_appState.store(STATE_SETTINGS);
                g_tail.store(g_head.load());
            };
            if(cancel){endTest();continue;}
            if((syncStep==1 && green) || (syncStep==3 && (pressed&ORBIS_PAD_BUTTON_SQUARE))){
                trial={};
                syncStep=2;
                syncBegan=sceKernelGetProcessTime();
                g_tail.store(g_head.load());
                ++g_syncSeq;
                g_appState.store(STATE_SYNC);
            }else if(syncStep==3 && green && trial.valid()){
                g_calibMs.store(trial.rounds[0].estimate().ms);
                g_extra.values[menu::Advance]=trial.rounds[1].estimate().ms;
                saveUserSettings();
                endTest();
                banner("Calibration applied");
                continue;
            }
            int clock=syncStep==1?-1:syncStep==3?syncgame::finish:0;
            if(syncStep==2){
                int active=g_syncActive.load();
                if((active<0 && active==-g_syncSeq.load()) ||
                   sceKernelGetProcessTime()-syncBegan>35000000){
                    endTest();banner("Audio clock unavailable. Settings unchanged.");continue;
                }
                if(active==g_syncSeq.load()){
                    clock=std::max(0,int(std::lround(songTime()*1000)));
                    auto tail=g_tail.load();
                    const auto end=g_head.load();
                    while(tail!=end){
                        const auto& e=g_ring[tail++%256];
                        if(e.stroke)trial.strum(int(std::lround(e.t*1000)));
                    }
                    g_tail.store(tail);
                    if(clock>=syncgame::finish){
                        syncStep=3;
                        g_appState.store(STATE_SETTINGS);
                    }
                }
            }
            ui.sync(trial,clock,g_calibMs.load(),g_extra.get(menu::Advance));
            flip();
            continue;
        }
        if(testMode){
            g_stickXDelta.store(0);
            g_stickYDelta.store(0);
            const auto d=g_input.snapshot();
            const auto& pad=d.merged;
            if(tiltFrom!=pad.tiltSource)tiltRest=-1;
            tiltFrom=pad.tiltSource;
            if(pressed & ORBIS_PAD_BUTTON_OPTIONS){testMode=false;tiltRest=-1;scanBannerTimer=0;}
            else if(pressed & (ORBIS_PAD_BUTTON_RIGHT|ORBIS_PAD_BUTTON_LEFT)){
                binding::change(menu::Input,(pressed & ORBIS_PAD_BUTTON_LEFT)?-1:1);
                tiltRest=-1;
            }else if((pressed & ORBIS_PAD_BUTTON_R3) && tiltFrom!=riff::NoTilt){
                if(tiltRest<0)tiltRest=pad.tilt;
                else {
                    int threshold=riff::learnTilt(tiltRest,pad.tilt);
                    if(threshold){
                        g_extra.values[menu::Tilt]=threshold;
                        applyOptions();
                        saveUserSettings();
                        banner("Tilt saved. Lower the neck to arm.");
                    }else banner("Too little travel. Try again from rest.");
                    tiltRest=-1;
                }
            }
            ui.paper();
            ui.head("INPUT TEST",riff::modeLabel[g_input.mode.load()]);
            ui.label(98,249,"FRET ROWS",stage::Label,ui.ink,420);
            ui.right(974,249,pad.split?"ROW DATA":riff::lanes(pad.buttons,riff::frets)?
                     "BUTTONS ONLY":"TRY TWO COLORS",stage::Small,pad.split?stage::green:ui.accent,500);
            for(int row=0;row<2;++row){
                const int y=339+row*77;
                ui.label(100,y,row?"Solo":"Main",stage::Body,ui.secondary,240);
                int bits=row?pad.solo:(pad.normal|(riff::lanes(pad.buttons,riff::frets)&~pad.solo));
                for(int lane=0;lane<5;++lane){
                    int x=379+lane*115;
                    ui.disc(x,y,27,27,stage::buttons[lane]);
                    if(!(bits&(1<<lane)))ui.disc(x,y,21,21,stage::night);
                }
            }
            ui.label(100,481,"Whammy",stage::Body,ui.secondary,240);
            ui.meter(352,475,514,pad.whammy,255,stage::green);
            ui.right(974,481,std::to_string(pad.whammy),stage::Body,stage::text,102);
            int threshold=g_tiltThreshold.load();
            const bool available=tiltFrom!=riff::NoTilt;
            const char* status=!available?"NO SIGNAL":!threshold?"OFF":d.tiltArmed?"ARMED":"LOWER NECK";
            ui.label(98,537,"TILT",stage::Label,ui.ink,250);
            ui.right(974,537,std::string(riff::tiltLabel[tiltFrom])+"    /    "+status,stage::Body,
                     d.tiltArmed?stage::green:ui.accent,670);
            ui.meter(100,591,872,pad.tilt,255,stage::blue);
            if(threshold)ui.box(100+threshold*872/255,577,4,38,stage::text);
            ui.label(100,661,"Raw   "+std::to_string(pad.tilt)+"       Trigger   "+std::to_string(threshold)+
                     "       Lifts   "+std::to_string(d.tiltFires),stage::Body,stage::text,911);
            ui.paragraph(100,747,904,!available?
                "Hold main green and add solo red. Move the bar and lift the neck. If both stay flat, try USB with left / right.":
                tiltRest<0?"Hold the guitar normally and press P1 (R3) to set rest. Raise the neck and press it again to save.":
                "Rest set at "+std::to_string(tiltRest)+". Hold the neck up and press P1 (R3) to save.",ui.secondary,stage::Body,43);
            ui.foot({{8,"Input source"},{5,"Return"}},"P1 / R3    Teach tilt");
            if(scanBannerTimer>0){ui.toast(scanBannerText);--scanBannerTimer;}
            drawRiffPanel(fb,true);
            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 0: CLONE HERO MAIN MENU TITLE SCREEN (WITH 1080P60 VIDEO BACKDROP)
        // ====================================================================
        if (state == STATE_MAIN_MENU) {
            if(!g_extra.get(menu::Poster))ensureMenuBackdropVideoOpen(false);
            int& cursor=downloads?downloadCursor:mainMenuCursor;
            cursor=menu::wrap(cursor+vertical(g_stickYDelta.exchange(0)),4);
            g_stickXDelta.store(0);
            if(pressed & ORBIS_PAD_BUTTON_OPTIONS)testMode=true;
            else if((pressed & ORBIS_PAD_BUTTON_CIRCLE) && downloads) downloads=false;
            else if((pressed & ORBIS_PAD_BUTTON_SQUARE) && !g_extra.get(menu::Poster)){
                g_selectedBgDropdownIdx=0;
                g_selectedBgUserPath.clear();
                ensureMenuBackdropVideoOpen(true);
            }else if(pressed & ORBIS_PAD_BUTTON_CROSS){
                constexpr int homeAction[]={0,4,-1,5},downloadAction[]={1,2,3,-1};
                int action=downloads?downloadAction[downloadCursor]:homeAction[mainMenuCursor];
                if(action<0)downloads=!downloads;
                if (action == 0) {
                    if (catalog.empty() || g_catalogDirty.load()) refreshSongs();
                    showDiffModal = false;
                    g_appState.store(STATE_TRACKLIST);
                    flip();
                    continue;
                } else if (action == 1) {
                    initBridgeDefaultCatalog();
                    refreshBridgeInstalledFlags();
                    g_appState.store(STATE_BRIDGE_STORE);
                    flip();
                    continue;
                } else if (action == 2) {
                    initRhythmverseDefaultCatalog();
                    refreshRhythmverseInstalledFlags();
                    g_appState.store(STATE_RHYTHMVERSE_STORE);
                    flip();
                    continue;
                } else if (action == 3) {
                    initMlwCuratedCatalog();
                    refreshMlwInstalledFlags();
                    ensureMlwPreviewWorkerRunning();
                    startMlwLiveCatalogFetch();
                    g_appState.store(STATE_MYLIVEWALLPAPERS_STORE);
                    flip();
                    continue;
                } else if (action == 4) {
                    g_remapListeningLane = -1;
                    g_appState.store(STATE_SETTINGS);
                    flip();
                    continue;
                } else if (action == 5) {
                    // Clean Orbis OS shutdown: stop audio & decode threads, close handles, and return to PS4 dashboard without crashing
                    saveUserSettings();
                    saveSongPlayStats();
                    g_appQuitRequested.store(true);
                    pthread_join(th, nullptr);
                    g_mp4Player.close();
                    if (g_audio >= 0) {
                        sceAudioOutClose(g_audio);
                        g_audio = -1;
                    }
                    g_input.finish();
                    sceSystemServiceLoadExec("exit", nullptr);
                    return 0;
                }
            }
            auto status=g_input.snapshot();
            const char* source=status.usingUsb?"Riffmaster   /   USB":status.guitars?"Guitar   /   PS4":
                status.special?"Special controller":status.standard?"Controller   /   PS4":"Connect a controller";
            ui.home(downloads?downloadCursor:mainMenuCursor,downloads,source,int(catalog.size()),backdrop(true));
            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 5: REORGANIZED SUB-MENU SETTINGS & BACKGROUND MP4 DROPDOWN
        // ====================================================================
        if (state == STATE_SETTINGS) {
            static bool g_videoViewerOpen = false, g_bgDropdownOpen = false;
            static int g_videoViewerIdx = 0, g_bgDropdownCursor = 0;
            static int videoDeleteCursor = -1; // Closed, Cancel, Delete.
            static std::vector<std::string> videoPaths, videoChoices;
            static int spaceVideoCount = 0;
            static int64_t previewStart = 0;
            int stickX = g_stickXDelta.exchange(0);
            int stickY = g_stickYDelta.exchange(0);

            auto videoName = [](const std::string& path) {
                return path.substr(path.find_last_of("/\\") + 1);
            };
            auto cacheVideos = [&](bool all) {
                videoPaths.clear();
                if (all || g_bgPoolMode != BG_POOL_USER_INSTALLED)
                    collectBuiltInSpaceMp4Files(videoPaths);
                spaceVideoCount = (int)videoPaths.size();
                if (all || g_bgPoolMode != BG_POOL_BUILTIN_SPACE) {
                    // Each collector filters its own list by basename.
                    std::vector<std::string> user;
                    collectUserInstalledMp4Files(user);
                    videoPaths.insert(videoPaths.end(), user.begin(), user.end());
                }
                auto found = std::find(videoPaths.begin(), videoPaths.end(), g_selectedBgUserPath);
                return found == videoPaths.end() ? -1 : (int)(found - videoPaths.begin());
            };
            auto previewVideo = [&]() {
                g_menuVideoModeActive = g_mp4Player.open(videoPaths[g_videoViewerIdx]);
                previewStart = g_audioTicks.load();
            };
            auto openViewer = [&]() {
                int currentVideo = cacheVideos(true);
                if (videoPaths.empty()) {
                    banner("No MP4 videos found");
                    return;
                }
                g_videoViewerIdx = std::max(0, currentVideo);
                videoDeleteCursor = -1;
                g_videoViewerOpen = true;
                previewVideo();
            };
            auto openVideoPicker = [&]() {
                g_bgDropdownCursor = cacheVideos(false) + 1;
                videoChoices.clear();
                videoChoices.push_back("Random");
                for (int i = 0; i < (int)videoPaths.size(); ++i)
                    videoChoices.push_back((i < spaceVideoCount ? "Space   " : "User   ") + videoName(videoPaths[i]));
                g_bgDropdownOpen = true;
            };
            auto selectVideo = [&](int idx) {
                if (idx >= 0) {
                    const std::string& path = videoPaths[idx];
                    if ((!g_mp4Player.isDecodable || g_mp4Player.filePath != path) && !g_mp4Player.open(path)) {
                        ensureMenuBackdropVideoOpen(true);
                        banner("Could not play this video");
                        return;
                    }
                    g_menuVideoModeActive = true;
                    g_selectedBgUserPath = path;
                    g_selectedBgDropdownIdx = idx + 1;
                } else {
                    g_selectedBgUserPath.clear();
                    g_selectedBgDropdownIdx = 0;
                }
                g_menuBgVideoEnabled = true;
                if (idx < 0) ensureMenuBackdropVideoOpen(true);
                saveUserSettings();
                g_videoViewerOpen = g_bgDropdownOpen = false;
                banner(idx < 0 ? "Random background enabled" : "Background set");
            };

            const bool videoBack = pressed & (ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_OPTIONS);
            const bool videoUp = (pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0;
            const bool videoDown = (pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0;
            if (g_videoViewerOpen) {
                const int count = (int)videoPaths.size();
                const bool prev = videoUp || (pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_L1)) || stickX < 0;
                const bool next = videoDown || (pressed & (ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_R1)) || stickX > 0;
                if (videoDeleteCursor >= 0) {
                    if (videoBack) {
                        videoDeleteCursor = -1;
                    } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        if (videoDeleteCursor == 1) {
                            const std::string path = videoPaths[g_videoViewerIdx];
                            g_mp4Player.close();
                            g_menuVideoModeActive = false;
                            if (unlink(path.c_str()) == 0) {
                                if (g_selectedBgUserPath == path) {
                                    g_selectedBgUserPath.clear();
                                    g_selectedBgDropdownIdx = 0;
                                    saveUserSettings();
                                }
                                videoPaths.erase(videoPaths.begin() + g_videoViewerIdx);
                                banner("Video deleted");
                            } else {
                                banner("Could not delete this file");
                            }
                            if (videoPaths.empty()) {
                                g_videoViewerOpen = false;
                                ensureMenuBackdropVideoOpen(true);
                            } else {
                                g_videoViewerIdx = std::min(g_videoViewerIdx, (int)videoPaths.size() - 1);
                                previewVideo();
                            }
                        }
                        videoDeleteCursor = -1;
                    } else if (prev || next) {
                        videoDeleteCursor = 1 - videoDeleteCursor;
                    }
                } else if (videoBack) {
                    g_videoViewerOpen = false;
                    ensureMenuBackdropVideoOpen(true);
                } else if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    if (videoPaths[g_videoViewerIdx].rfind("/app0/", 0) == 0)
                        banner("Built-in videos are read-only");
                    else
                        videoDeleteCursor = 0;
                } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (g_mp4Player.isDecodable) selectVideo(g_videoViewerIdx);
                    else banner("Could not play this video");
                } else if (count > 1 && (prev || next)) {
                    g_videoViewerIdx = (g_videoViewerIdx + count + (prev ? -1 : 1)) % count;
                    previewVideo();
                }
            } else if (g_bgDropdownOpen) {
                const int count = (int)videoChoices.size();
                if (videoBack) {
                    g_bgDropdownOpen = false;
                } else if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    selectVideo(-1);
                } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    selectVideo(g_bgDropdownCursor - 1);
                } else {
                    const int step = (pressed & ORBIS_PAD_BUTTON_L1) ? -6 :
                                     (pressed & ORBIS_PAD_BUTTON_R1) ? 6 :
                                     videoUp ? -1 : videoDown ? 1 : 0;
                    g_bgDropdownCursor = (g_bgDropdownCursor + count + step % count) % count;
                }
            }
            else if (g_remapListeningLane >= 0 && g_remapListeningLane < 5) {
                if (pressed & ORBIS_PAD_BUTTON_OPTIONS) {
                    g_remapListeningLane = -1;
                } else {
                    int candidateMask = extractSingleRemapButton(pressed);
                    if (candidateMask != 0) {
                        int oldMask = g_laneMasks[g_remapListeningLane].load();
                        for (int other = 0; other < 5; other++) {
                            if (other != g_remapListeningLane && g_laneMasks[other].load() == candidateMask) {
                                g_laneMasks[other].store(oldMask);
                            }
                        }
                        g_laneMasks[g_remapListeningLane].store(candidateMask);
                        controllerPreset = 4;
                        saveUserSettings();
                        snprintf(scanBannerText, sizeof(scanBannerText), "MAPPED FRET %d TO [%s]!",
                                 g_remapListeningLane + 1, getButtonMaskName(candidateMask));
                        scanBannerTimer = 150;
                        g_remapListeningLane = -1;
                    }
                }
            } else {
                using namespace menu;
                const int dy=vertical(stickY);
                const int dx=((pressed&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_TRIANGLE))||stickX<0)?-1:
                             ((pressed&(ORBIS_PAD_BUTTON_RIGHT|ORBIS_PAD_BUTTON_SQUARE))||stickX>0)?1:0;
                const bool accept=pressed & ORBIS_PAD_BUTTON_CROSS;
                if(guide){
                    if(pressed & (ORBIS_PAD_BUTTON_CIRCLE|ORBIS_PAD_BUTTON_OPTIONS))guide=false;
                }else if(pressed & ORBIS_PAD_BUTTON_OPTIONS)testMode=true;
                else if(pressed & ORBIS_PAD_BUTTON_CIRCLE){
                    scanBannerTimer=0;
                    if(!prefs.back()){
                        g_appState.store(STATE_MAIN_MENU);
                        flip();
                        continue;
                    }
                }else if(dy){
                    prefs.move(dy);
                    scanBannerTimer=0;
                }else if(!prefs.inside){
                    if(accept || (pressed & ORBIS_PAD_BUTTON_RIGHT))prefs.enter();
                }else{
                    Item k=prefs.key();
                    bool reset=pressed & ORBIS_PAD_BUTTON_L1;
                    if(accept && k==Test)testMode=true;
                    else if(accept && k==Calibrate){syncStep=1;scanBannerTimer=0;}
                    else if(accept && k==PowerVolume){
                        g_powerCue.store(previewPower);
                        previewPower=previewPower==charge::Ready?charge::Full:charge::Ready;
                    }
                    else if(accept && k==Guide)guide=true;
                    else if(accept && k==Volume)g_previewRequest.store(g_missVolume);
                    else if(accept && k==Crowd)g_cheerTriggerSeq.fetch_add(1);
                    else if(accept && k>=Green && k<=Orange)g_remapListeningLane=k-Green;
                    else if(accept && k==Video)openVideoPicker();
                    else if(accept && k==Viewer)openViewer();
                    else if(accept && k==RefreshVideos){
                        discoverUserBgMp4s();
                        ensureMenuBackdropVideoOpen(true);
                        banner(std::to_string(g_userBgMp4Paths.size())+" installed videos found");
                    }else if(accept && k==Rescan){
                        refreshSongs();
                        banner(std::to_string(catalog.size())+" songs found");
                    }else if(accept && k==ResetColor)binding::change(k,1);
                    else if(adjustable(k) && (accept || dx || reset)){
                        binding::change(k,dx?dx:1,reset);
                        if(k==Difficulty)selectedDiff=g_extra.get(Difficulty);
                        if(k==Sort)sortSongs();
                    }
                }
            }
            if(!g_videoViewerOpen){
                ensureMenuBackdropVideoOpen(false);
                backdrop();
                if(guide)ui.guide();
                else ui.settings(prefs,binding::display(prefs.group),g_remapListeningLane>=0);
            }
            if (g_videoViewerOpen) {
                const std::string& path = videoPaths[g_videoViewerIdx];
                double seconds = (double)(g_audioTicks.load() - previewStart) / RATE;
                const bool playingVideo = g_mp4Player.filePath == path &&
                    g_mp4Player.updateAndBlitMenuBackdrop(seconds, fb, g_themeBgPrimary, g_themeBgSecondary, 0);
                if (!playingVideo) ui.paper();
                ui.head(videoName(path), "Video " + std::to_string(g_videoViewerIdx + 1) +
                    " / " + std::to_string(videoPaths.size()) + (playingVideo ? "" : "    Preview unavailable"));
                if (videoDeleteCursor >= 0) {
                    ui.dialog("Delete video?", path, {"Cancel", "Delete permanently"}, videoDeleteCursor,
                              true, "Deletes this file from storage. This cannot be undone.");
                } else {
                    ui.foot({{6,"Move"},{0,"Select"},{1,"Back"},{3,"Delete"}}, path);
                }
            } else if (g_bgDropdownOpen) {
                const std::string detail = g_bgDropdownCursor > 0 ? videoPaths[g_bgDropdownCursor - 1] :
                    videoPaths.empty() ? "No MP4 files in this pool" : "Choose a random video from this pool";
                ui.dialog("Background video", g_bgPoolModeNames[g_bgPoolMode], videoChoices,
                          g_bgDropdownCursor, false, detail);
                ui.foot({{6,"Move"},{0,"Select"},{1,"Back"},{3,"Random"}}, "");
            }
            if (scanBannerTimer > 0) {
                --scanBannerTimer;
                if (videoDeleteCursor < 0) ui.toast(scanBannerText);
            }

            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 6: ENCHOR.US / BRIDGE SONG STORE (v1.38 SIMPLIFIED 3-TAB WEBSTORE)
        // ====================================================================
        if (state == STATE_BRIDGE_STORE) {
            ensureMenuBackdropVideoOpen(false);
            initBridgeDefaultCatalog();

            // Refresh song catalog automatically if a background download finished
            if (g_bridgeNeedsCatalogRefresh.exchange(false)) {
                refreshBridgeInstalledFlags();
                refreshSongs();
            }

            // Take a thread-safe snapshot of g_bridgeSongs and g_bridgeStatusBanner
            std::vector<BridgeSongItem> storeSongsSnap;
            char statusBannerSnap[256];
            pthread_mutex_lock(&g_bridgeMutex);
            storeSongsSnap = g_bridgeSongs;
            snprintf(statusBannerSnap, sizeof(statusBannerSnap), "%s", g_bridgeStatusBanner);
            pthread_mutex_unlock(&g_bridgeMutex);

            int numStoreSongs = (int)storeSongsSnap.size();
            if (g_bridgeCursor >= numStoreSongs) g_bridgeCursor = std::max(0, numStoreSongs - 1);

            int stickY = g_stickYDelta.exchange(0);
            int stickX = g_stickXDelta.exchange(0);

            // --------------------------------------------------------
            // INPUT HANDLING: ON-SCREEN SEARCH KEYBOARD VS STORE BROWSING
            // --------------------------------------------------------
            if (g_bridgeKeyboardOpen) {
                // Navigate 4x10 Key Grid (Rows 0..3: 10 keys, Row 4: 4 action buttons)
                if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                    int prevRow = g_vkRow;
                    g_vkRow = (g_vkRow - 1 + 5) % 5;
                    if (prevRow == 4 && g_vkRow < 4) {
                        g_vkCol = std::clamp(g_vkCol * 3 + 1, 0, 9);
                    } else if (prevRow < 4 && g_vkRow == 4) {
                        g_vkCol = std::clamp(g_vkCol / 3, 0, 3);
                    }
                }
                if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                    int prevRow = g_vkRow;
                    g_vkRow = (g_vkRow + 1) % 5;
                    if (prevRow < 4 && g_vkRow == 4) {
                        g_vkCol = std::clamp(g_vkCol / 3, 0, 3);
                    } else if (prevRow == 4 && g_vkRow < 4) {
                        g_vkCol = std::clamp(g_vkCol * 3 + 1, 0, 9);
                    }
                }
                if ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) {
                    if (g_vkRow < 4) {
                        g_vkCol = (g_vkCol - 1 + 10) % 10;
                    } else {
                        g_vkCol = (g_vkCol - 1 + 4) % 4;
                    }
                }
                if ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) {
                    if (g_vkRow < 4) {
                        g_vkCol = (g_vkCol + 1) % 10;
                    } else {
                        g_vkCol = (g_vkCol + 1) % 4;
                    }
                }

                // CROSS (X) = ENTER: Type highlighted key or activate bottom action button
                if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (g_vkRow < 4) {
                        if (g_bridgeSearchInput.size() < 42) {
                            g_bridgeSearchInput += g_vkKeyGrid[g_vkRow][g_vkCol];
                        }
                    } else {
                        // Row 4: [0]=SPACE, [1]=BACKSPACE, [2]=CLEAR & HOME, [3]=SEARCH ENCHOR.US
                        if (g_vkCol == 0) {
                            if (g_bridgeSearchInput.size() < 42) {
                                g_bridgeSearchInput += ' ';
                            }
                        } else if (g_vkCol == 1) {
                            if (!g_bridgeSearchInput.empty()) {
                                g_bridgeSearchInput.pop_back();
                            }
                        } else if (g_vkCol == 2) {
                            // Clear search and return immediately to Featured Store Home!
                            g_bridgeKeyboardOpen = false;
                            resetBridgeStoreToFeaturedHome();
                        } else if (g_vkCol == 3) {
                            g_bridgeKeyboardOpen = false;
                            startBridgeAsyncSearch(g_bridgeSearchInput, 1);
                        }
                    }
                }

                // SQUARE = BACKSPACE shortcut
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    if (!g_bridgeSearchInput.empty()) {
                        g_bridgeSearchInput.pop_back();
                    }
                }

                // TRIANGLE = SPACE shortcut
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    if (g_bridgeSearchInput.size() < 42) {
                        g_bridgeSearchInput += ' ';
                    }
                }

                // CIRCLE = CLEAR search text; if already empty, close keyboard & return to Featured Store Home
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    if (!g_bridgeSearchInput.empty()) {
                        g_bridgeSearchInput.clear();
                    } else {
                        g_bridgeKeyboardOpen = false;
                        resetBridgeStoreToFeaturedHome();
                    }
                }

                // OPTIONS / R2 = Submit Live Enchor.us Search & Close Keyboard
                if ((pressed & ORBIS_PAD_BUTTON_OPTIONS) || (pressed & ORBIS_PAD_BUTTON_R2)) {
                    g_bridgeKeyboardOpen = false;
                    startBridgeAsyncSearch(g_bridgeSearchInput, 1);
                }
            } else {
                // Normal Song Store Browsing Controls
                // CIRCLE: If in Search Results or Installed tab, return to Store Home & auto-clear search!
                // If already on Featured Store Home, exit to Main Menu.
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    if (g_bridgeActiveTab != BRIDGE_CAT_FEATURED || !g_bridgeSearchInput.empty() || !g_bridgeLiveSearchResults.empty()) {
                        resetBridgeStoreToFeaturedHome();
                    } else {
                        if (g_catalogDirty.load()) refreshSongs();
                        g_appState.store(STATE_MAIN_MENU);
                        flip();
                        continue;
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_TOUCH_PAD) {
                    if (catalog.empty() || g_catalogDirty.load()) refreshSongs();
                    downloads=false;
                    mainMenuCursor=0;
                    g_appState.store(STATE_TRACKLIST);
                    flip();
                    continue;
                }

                // Up / Down (D-Pad or Thumbstick Y): Single-page continuous scroll down to end of results
                if (((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) && numStoreSongs > 0) {
                    g_bridgeCursor = std::max(0, g_bridgeCursor - 1);
                }
                if (((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) && numStoreSongs > 0) {
                    g_bridgeCursor = std::min(numStoreSongs - 1, g_bridgeCursor + 1);
                }
                if (((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) && numStoreSongs > 0) {
                    g_bridgeCursor = std::max(0, g_bridgeCursor - 8);
                }
                if (((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) && numStoreSongs > 0) {
                    g_bridgeCursor = std::min(numStoreSongs - 1, g_bridgeCursor + 8);
                }

                // Switch between the 3 Store Tabs using L1 / R1 or Thumbstick Left / Right
                auto switchToStoreTab = [&](int newTab) {
                    g_bridgeActiveTab = ((newTab % NUM_BRIDGE_CATEGORIES) + NUM_BRIDGE_CATEGORIES) % NUM_BRIDGE_CATEGORIES;
                    if (g_bridgeActiveTab == BRIDGE_CAT_FEATURED) {
                        // Returning to Featured Home auto-clears previous search/results!
                        resetBridgeStoreToFeaturedHome();
                    } else if (g_bridgeActiveTab == BRIDGE_CAT_LIVE) {
                        if (g_bridgeLiveSearchResults.empty()) {
                            startBridgeAsyncSearch(g_bridgeSearchInput, 1);
                        } else {
                            filterBridgeLocalCatalog(g_bridgeSearchInput);
                        }
                    } else if (g_bridgeActiveTab == BRIDGE_CAT_INSTALLED) {
                        filterBridgeLocalCatalog("");
                    }
                };

                if ((pressed & ORBIS_PAD_BUTTON_L1) || stickX < 0) {
                    switchToStoreTab(g_bridgeActiveTab - 1);
                }
                if ((pressed & ORBIS_PAD_BUTTON_R1) || stickX > 0) {
                    switchToStoreTab(g_bridgeActiveTab + 1);
                }

                // L2 / R2: Fast Page-Up / Page-Down Scroll (14 rows) along the single continuous results page
                if ((pressed & ORBIS_PAD_BUTTON_L2) && numStoreSongs > 0) {
                    g_bridgeCursor = std::max(0, g_bridgeCursor - 14);
                }
                if ((pressed & ORBIS_PAD_BUTTON_R2) && numStoreSongs > 0) {
                    g_bridgeCursor = std::min(numStoreSongs - 1, g_bridgeCursor + 14);
                }

                // SQUARE: Open Search Keyboard
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    g_vkRow = 1;
                    g_vkCol = 0;
                    g_bridgeKeyboardOpen = true;
                }

                // TRIANGLE: Clear Search & Return to Store Home (if searching), or open Search Keyboard
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    if (g_bridgeActiveTab != BRIDGE_CAT_FEATURED || !g_bridgeSearchInput.empty() || !g_bridgeLiveSearchResults.empty()) {
                        resetBridgeStoreToFeaturedHome();
                    } else {
                        g_vkRow = 1;
                        g_vkCol = 0;
                        g_bridgeKeyboardOpen = true;
                    }
                }

                // OPTIONS: Unpack any standalone .sng files in /data/GH or /mnt/usb0/GH
                if (pressed & ORBIS_PAD_BUTTON_OPTIONS) {
                    int unpacked = scanAndUnpackStandaloneSngFiles("/data/GH") +
                                   scanAndUnpackStandaloneSngFiles("/mnt/usb0/GH");
                    refreshBridgeInstalledFlags();
                    refreshSongs();
                    pthread_mutex_lock(&g_bridgeMutex);
                    snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                             "UNPACKED %d .SNG ARCHIVES -> /DATA/GH (%d TOTAL SONGS IN LIBRARY)!",
                             unpacked, (int)catalog.size());
                    pthread_mutex_unlock(&g_bridgeMutex);
                }

                // CROSS (X): Download & Unpack selected song (blocks duplicate download if already installed!)
                if ((pressed & ORBIS_PAD_BUTTON_CROSS) && numStoreSongs > 0 && !g_bridgeIsDownloading.load()) {
                    refreshBridgeInstalledFlags();
                    BridgeSongItem chosen = storeSongsSnap[g_bridgeCursor];
                    if (isBridgeSongInstalledOnDisk(chosen.artist, chosen.name)) {
                        pthread_mutex_lock(&g_bridgeMutex);
                        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                                 "ALREADY INSTALLED! Delete in Tracklist [OPTIONS] first if you want to reinstall.");
                        pthread_mutex_unlock(&g_bridgeMutex);
                    } else {
                        startBridgeAsyncDownload(chosen);
                    }
                }
            }

            // Re-snapshot after input handling so UI reflects immediate changes
            pthread_mutex_lock(&g_bridgeMutex);
            storeSongsSnap = g_bridgeSongs;
            snprintf(statusBannerSnap, sizeof(statusBannerSnap), "%s", g_bridgeStatusBanner);
            pthread_mutex_unlock(&g_bridgeMutex);
            numStoreSongs = (int)storeSongsSnap.size();
            if (g_bridgeCursor >= numStoreSongs) g_bridgeCursor = std::max(0, numStoreSongs - 1);

            // Live 1080p MP4 Background Video or Custom Theme Gradient Backdrop
            renderMenuBackdrop(fb);

            // ================================================================
            // LEFT COLUMN: CLEAN HEADERLESS SONG LIST (x = 45..1195, y = 26..906)
            // ================================================================
            const int wheelX = 45;
            const int wheelW = 1150;

            if (numStoreSongs <= 0) {
                drawLiquidGlassModal(fb, wheelX + 20, 360, wheelW - 40, 190, g_themeTrimPrimary, g_themeTrimSecondary);
                drawTextHDCentered(fb, wheelX + wheelW / 2, 405,
                                   g_bridgeIsSearching.load() ? "SEARCHING ENCHOR.US DATABASE..." : "NO CHARTS IN THIS VIEW",
                                   g_bridgeIsSearching.load() ? C(253, 224, 71) : C(248, 113, 113), true, wheelW - 100);
                drawTextHDCentered(fb, wheelX + wheelW / 2, 472,
                                   "Press [SQUARE] to search Enchor.us or [O] to return to Featured Home",
                                   C(226, 232, 240), false, wheelW - 100);
            } else {
                const int visibleRows = 16;
                int startIdx = g_bridgeCursor - 7;
                if (startIdx + visibleRows > numStoreSongs) startIdx = numStoreSongs - visibleRows;
                if (startIdx < 0) startIdx = 0;

                int wheelY = 26;

                for (int r = 0; r < visibleRows && (startIdx + r) < numStoreSongs; r++) {
                    int idx = startIdx + r;
                    const BridgeSongItem& item = storeSongsSnap[idx];
                    bool isSel = (idx == g_bridgeCursor);
                    int rowH = 51;
                    bool isInstalled = item.installed;

                    const char* statusTag = isInstalled ? "INSTALLED" : "[X] GET";
                    std::string lenStr = formatBridgeLengthMMSS(item.songLengthMs);

                    if (isSel) {
                        drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.12f,
                                          C(250, 250, 252), g_themeTrimPrimary, 3);
                        drawLiquidGlassBox(fb, wheelX + 8, wheelY + 8, 10, rowH - 16, 5,
                                           isInstalled ? C(16, 185, 129) : g_themeTrimPrimary,
                                           C(255, 255, 255), 235, 1);
                        vlineAlpha(fb, wheelX + 390, wheelY + 10, wheelY + rowH - 10, 2, C(148, 163, 184), 160);
                        vlineAlpha(fb, wheelX + wheelW - 225, wheelY + 10, wheelY + rowH - 10, 1, C(148, 163, 184), 160);

                        drawTextHD(fb, wheelX + 28, wheelY + 12, item.artist.c_str(), C(12, 18, 28), false, 350);
                        drawTextHD(fb, wheelX + 404, wheelY + 12, item.name.c_str(), C(12, 18, 28), false, 505);

                        drawTextHDRight(fb, wheelX + wheelW - 100, wheelY + 12, statusTag,
                                        isInstalled ? C(5, 150, 105) : C(180, 83, 9), false, 118);
                        drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 12, lenStr.c_str(), C(30, 41, 59), false, 74);
                    } else {
                        drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.12f,
                                          lerpCol(g_themeBgSecondary, C(12, 24, 42), 130),
                                          isInstalled ? C(52, 211, 153) : g_themeTrimSecondary, 2);
                        vlineAlpha(fb, wheelX + 390, wheelY + 12, wheelY + rowH - 12, 1, C(148, 163, 184), 70);
                        vlineAlpha(fb, wheelX + wheelW - 225, wheelY + 12, wheelY + rowH - 12, 1, C(148, 163, 184), 70);

                        drawTextHD(fb, wheelX + 26, wheelY + 12, item.artist.c_str(),
                                   isInstalled ? C(167, 243, 208) : C(241, 245, 249), false, 350);
                        drawTextHD(fb, wheelX + 404, wheelY + 12, item.name.c_str(),
                                   C(203, 213, 225), false, 505);

                        drawTextHDRight(fb, wheelX + wheelW - 100, wheelY + 12, statusTag,
                                        isInstalled ? C(52, 211, 153) : g_themeTrimPrimary, false, 118);
                        drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 12, lenStr.c_str(), C(186, 200, 218), false, 74);
                    }
                    wheelY += rowH + 4;
                }
            }

            // ================================================================
            // RIGHT COLUMN: SELECTED SONG SHOWCASE & DOWNLOAD STATUS (x = 1225..1875, y = 26..906)
            // (No blank/placeholder album art in store — album art is viewed in Song Browser after download!)
            // ================================================================
            if (numStoreSongs > 0) {
                const BridgeSongItem& sel = storeSongsSnap[g_bridgeCursor];
                std::string safeFolder = sanitizeBridgeFolderName(sel.artist + " - " + sel.name);
                std::string targetFolder = "/data/GH/" + safeFolder;
                bool isInstalled = sel.installed;

                // 1. Expanded Liquid Glass Song Title & Artist Hero Card (x = 1225..1875, y = 26..176)
                drawLiquidGlassBox(fb, 1225, 26, 650, 150, 18,
                                   lerpCol(g_themeBgSecondary, C(12, 20, 36), 130), g_themeTrimPrimary, 170, 2);
                drawTextHDCentered(fb, 1550, 44, "SELECTED TRACK DETAILS", C(148, 163, 184), false, 610);
                drawTextHDCentered(fb, 1550, 82, sel.name.c_str(), C(255, 255, 255), true, 610);
                drawTextHDCentered(fb, 1550, 130, sel.artist.c_str(), g_themeTrimPrimary, false, 610);

                // 2. Expanded Two-Column Liquid Glass Metadata Bento Card (x = 1225..1875, y = 192..472)
                drawLiquidGlassBox(fb, 1225, 192, 650, 280, 18,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary, 160, 2);
                vlineAlpha(fb, 1550, 214, 450, 1, C(148, 163, 184), 95);

                drawTextHD(fb, 1246, 222, "Album:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 222, sel.album.c_str(), C(255, 255, 255), false, 196);

                drawTextHD(fb, 1246, 298, "Genre:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 298, sel.genre.c_str(), C(226, 232, 240), false, 196);

                drawTextHD(fb, 1246, 374, "Year:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 374, sel.year.c_str(), C(226, 232, 240), false, 196);

                drawTextHD(fb, 1568, 222, "Charter:", C(148, 163, 184), false);
                drawTextHD(fb, 1682, 222, sel.charter.c_str(), C(255, 255, 255), false, 178);

                drawTextHD(fb, 1568, 298, "Length:", C(148, 163, 184), false);
                std::string selLenStr = formatBridgeLengthMMSS(sel.songLengthMs);
                drawTextHD(fb, 1682, 298, selLenStr.c_str(), C(226, 232, 240), false, 178);

                drawTextHD(fb, 1568, 374, "Guitar:", C(148, 163, 184), false);
                char tierStr[48];
                snprintf(tierStr, sizeof(tierStr), "Tier %d / 6", std::clamp(sel.diffGuitar, 1, 6));
                drawTextHD(fb, 1682, 374, tierStr, g_themeTrimSecondary, false, 178);

                // 3. Expanded Full-Width Liquid Glass Download Progress & Status Card (x = 1225..1875, y = 488..792)
                drawLiquidGlassBox(fb, 1225, 488, 650, 304, 18,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130),
                                   isInstalled ? C(52, 211, 153) : g_themeTrimPrimary, 165, 2);

                if (g_bridgeIsDownloading.load()) {
                    int pct = g_bridgeDownloadProgress.load();
                    char dlHead[128];
                    snprintf(dlHead, sizeof(dlHead), "DOWNLOADING & UNPACKING SNG: %d%%", pct);
                    drawTextHD(fb, 1248, 520, dlHead, C(253, 224, 71), false, 604);

                    drawLiquidGlassBox(fb, 1248, 578, 604, 34, 14, C(6, 12, 22), g_themeTrimPrimary, 200, 1);
                    int fillW = (pct * 596) / 100;
                    if (fillW > 0) {
                        drawLiquidGlassBox(fb, 1252, 582, std::max(12, fillW), 26, 10, C(16, 185, 129), C(167, 243, 208), 240, 1);
                    }

                    drawTextHD(fb, 1248, 642, statusBannerSnap, C(226, 232, 240), false, 604);
                    drawTextHD(fb, 1248, 704, "Album artwork & chart assets unpack to Song Browser.", C(148, 163, 184), false, 604);
                } else {
                    const char* topStateTxt = isInstalled
                        ? "STATUS: INSTALLED IN /DATA/GH (READY TO PLAY)"
                        : "STATUS: READY TO DOWNLOAD ([X] INSTALL TO /DATA/GH)";
                    drawTextHD(fb, 1248, 520, topStateTxt,
                               isInstalled ? C(52, 211, 153) : C(253, 224, 71), false, 604);
                    drawTextHD(fb, 1248, 584, targetFolder.c_str(), C(186, 200, 218), false, 604);
                    drawTextHD(fb, 1248, 648, statusBannerSnap, C(226, 232, 240), false, 604);
                    drawTextHD(fb, 1248, 712,
                               isInstalled
                                   ? "View full album artwork in the Song Browser."
                                   : "Download song to view album artwork in Song Browser.",
                               C(148, 163, 184), false, 604);
                }

                // 5. 4 Liquid Glass Store Action Capsules (x = 1225..1875, y = 808..906)
                drawLiquidGlassBox(fb, 1225, 808, 650, 98, 16,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary, 155, 2);
                const char* actTitles[4] = {
                    isInstalled ? "INSTALLED" : "[X] DOWNLOAD",
                    "[SQUARE]",
                    "[L2 / R2]",
                    "[O] / [TRI]"
                };
                const char* actSubs[4] = {
                    isInstalled ? "IN LIBRARY" : "GET CHART",
                    "SEARCH BAR",
                    "FAST SCROLL",
                    "HOME / CLEAR"
                };
                const uint32_t actCols[4] = {
                    isInstalled ? C(52, 211, 153) : C(253, 224, 71),
                    g_themeTrimPrimary,
                    C(52, 211, 153),
                    C(248, 113, 113)
                };
                for (int c = 0; c < 4; c++) {
                    int cellX = 1239 + c * 156;
                    bool isPrimary = (c == 0 && !isInstalled);
                    drawSlantedButton(fb, cellX, 821, 144, 72, 0.12f,
                                      isPrimary ? C(250, 250, 252) : lerpCol(g_themeBgSecondary, C(12, 24, 42), 135),
                                      actCols[c], isPrimary ? 3 : 2);
                    drawTextHDCentered(fb, cellX + 72, 828, actTitles[c],
                                       isPrimary ? C(14, 18, 28) : actCols[c], false, 130);
                    drawTextHDCentered(fb, cellX + 72, 858, actSubs[c],
                                       isPrimary ? C(30, 41, 59) : C(226, 232, 240), false, 130);
                }
            }

            // Bottom Floating Translucent Liquid Glass Navigation Dock
            drawLiquidGlassBox(fb, 24, H - 62, W - 48, 52, 16,
                               lerpCol(g_themeBgSecondary, C(8, 16, 28), 125), g_themeTrimPrimary, 155, 2);

            int footY = H - 36;
            // Action 1: Cross -> Download
            drawPSButtonIcon(fb, 45.0f, (float)footY, 13.0f, 'X');
            drawTextHD(fb, 68, footY - 12, "DOWNLOAD", C(255, 255, 255), false);

            // Action 2: Square -> Search Keyboard
            drawPSButtonIcon(fb, 240.0f, (float)footY, 13.0f, 'S');
            drawTextHD(fb, 262, footY - 12, "SEARCH KEYBOARD", g_themeTrimPrimary, false);

            // Action 3: L1/R1 -> Switch Tab
            drawTextHD(fb, 520, footY - 12, "[L1 / R1] SWITCH TAB", C(226, 232, 240), false);

            // Action 4: L2/R2 -> Fast Scroll
            drawTextHD(fb, 840, footY - 12, "[L2 / R2] FAST SCROLL", C(167, 243, 208), false);

            // Action 5: Touchpad -> Song List
            drawTextHD(fb, 1220, footY - 12, "[TOUCHPAD] TRACKLIST", C(203, 213, 225), false);

            // Action 6: Circle -> Clear Search or Main Menu
            drawPSButtonIcon(fb, 1560.0f, (float)footY, 13.0f, 'O');
            bool isSearchingOrTab = (g_bridgeActiveTab != BRIDGE_CAT_FEATURED || !g_bridgeSearchInput.empty() || !g_bridgeLiveSearchResults.empty());
            drawTextHD(fb, 1582, footY - 12, isSearchingOrTab ? "CLEAR & STORE HOME" : "MAIN MENU", C(248, 113, 113), false);

            // --------------------------------------------------------
            // SLEEK DARK-GLASS ON-SCREEN SEARCH KEYBOARD (NO "PLAYSTATION KEYBOARD" HEADER)
            // --------------------------------------------------------
            if (g_bridgeKeyboardOpen) {
                rectAlpha(fb, 0, 0, W, H, C(4, 9, 20), 210);

                const int kbModalX = 210;
                const int kbModalY = 360;
                const int kbModalW = 1500;
                const int kbModalH = 590;

                // Outer PS4 dark-glass frame matching app theme
                borderRect(fb, kbModalX, kbModalY, kbModalW, kbModalH, 3,
                           lerpCol(g_themeBgSecondary, C(10, 18, 34), 120), g_themeTrimPrimary);
                hline(fb, kbModalX + 4, kbModalX + kbModalW - 4, kbModalY + 4, 2, g_themeTrimSecondary);

                // Search Input Field Box at top of keyboard modal (no redundant header label)
                borderRect(fb, kbModalX + 36, kbModalY + 26, kbModalW - 72, 68, 2,
                           C(6, 12, 24), g_themeTrimPrimary);
                static int s_kbBlink = 0;
                s_kbBlink++;
                std::string dispInput = g_bridgeSearchInput.empty()
                    ? std::string("Type song, artist, or charter to search Enchor.us...")
                    : (g_bridgeSearchInput + ((s_kbBlink % 40 < 20) ? "|" : ""));
                uint32_t inputTxtCol = g_bridgeSearchInput.empty() ? C(100, 116, 139) : C(255, 255, 255);
                drawTextHD(fb, kbModalX + 58, kbModalY + 44, dispInput.c_str(), inputTxtCol, true, kbModalW - 340);

                char matchBadge[64];
                snprintf(matchBadge, sizeof(matchBadge), "[R2] SEARCH");
                drawTextHDRight(fb, kbModalX + kbModalW - 56, kbModalY + 46, matchBadge, C(52, 211, 153), false);

                // 4x10 Key Grid (10 keys per row)
                const int kbStartX = kbModalX + 36;
                const int kbStartY = kbModalY + 114;
                const int keyW = 132;
                const int keyH = 72;
                const int gapX = 12;
                const int gapY = 12;

                for (int r = 0; r < 4; r++) {
                    for (int c = 0; c < 10; c++) {
                        int kx = kbStartX + c * (keyW + gapX);
                        int ky = kbStartY + r * (keyH + gapY);
                        bool isSel = (g_vkRow == r && g_vkCol == c);

                        if (isSel) {
                            borderRect(fb, kx, ky, keyW, keyH, 3, C(250, 250, 252), g_themeTrimPrimary);
                            rect(fb, kx + 4, ky + keyH - 8, keyW - 8, 4, g_themeTrimPrimary);
                        } else {
                            borderRect(fb, kx, ky, keyW, keyH, 2, C(15, 25, 44), C(45, 68, 102));
                        }

                        uint32_t txtCol = isSel ? C(14, 18, 28) : C(236, 242, 250);
                        drawTextHDCentered(fb, kx + keyW / 2, ky + 21, g_vkKeyGrid[r][c], txtCol, isSel);
                    }
                }

                // Bottom Action Row (4 buttons: SPACE, BACKSPACE, CLEAR & HOME, SEARCH ENCHOR.US)
                int actY = kbStartY + 4 * (keyH + gapY) + 4;
                int actWidths[4] = { 330, 330, 280, 452 };
                int curX = kbStartX;
                for (int i = 0; i < 4; i++) {
                    int bw = actWidths[i];
                    bool isSel = (g_vkRow == 4 && g_vkCol == i);
                    uint32_t fillCol = isSel ? C(250, 250, 252)
                                             : (i == 3 ? C(10, 52, 36) : C(15, 25, 44));
                    uint32_t brdCol  = isSel ? g_themeTrimPrimary
                                             : (i == 3 ? C(52, 211, 153) : C(56, 82, 122));
                    borderRect(fb, curX, actY, bw, keyH, isSel ? 3 : 2, fillCol, brdCol);

                    uint32_t txtCol = isSel ? C(14, 18, 28)
                                            : (i == 3 ? C(110, 231, 183) : C(226, 232, 240));
                    drawTextHDCentered(fb, curX + bw / 2, actY + 21, g_vkBottomLabels[i], txtCol, false, bw - 20);
                    curX += bw + gapX;
                }

                // Bottom Shortcut Legend Strip inside Keyboard Modal (non-overlapping layout)
                int legY = kbModalY + kbModalH - 42;
                drawPSButtonIcon(fb, (float)(kbModalX + 48), (float)(legY + 13), 12.0f, 'X');
                drawTextHD(fb, kbModalX + 68, legY, "SELECT", C(255, 255, 255), false);

                drawPSButtonIcon(fb, (float)(kbModalX + 240), (float)(legY + 13), 12.0f, 'S');
                drawTextHD(fb, kbModalX + 260, legY, "DELETE", g_themeTrimPrimary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 440), (float)(legY + 13), 12.0f, 'T');
                drawTextHD(fb, kbModalX + 460, legY, "SPACE", g_themeTrimSecondary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 630), (float)(legY + 13), 12.0f, 'O');
                drawTextHD(fb, kbModalX + 650, legY, "CLEAR / CLOSE", C(248, 113, 113), false);

                drawTextHDRight(fb, kbModalX + kbModalW - 44, legY, "[R2 / OPTIONS] SEARCH", C(52, 211, 153), false);
            }

            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 7: RHYTHMVERSE SONG STORE (https://rhythmverse.co/)
        // ====================================================================
        if (state == STATE_RHYTHMVERSE_STORE) {
            ensureMenuBackdropVideoOpen(false);
            initRhythmverseDefaultCatalog();

            if (g_rvNeedsCatalogRefresh.exchange(false)) {
                refreshRhythmverseInstalledFlags();
                refreshSongs();
            }

            std::vector<RhythmverseSongItem> rvSongsSnap;
            char rvStatusBannerSnap[256];
            pthread_mutex_lock(&g_rvMutex);
            rvSongsSnap = g_rvSongs;
            snprintf(rvStatusBannerSnap, sizeof(rvStatusBannerSnap), "%s", g_rvStatusBanner);
            pthread_mutex_unlock(&g_rvMutex);

            int numRvSongs = (int)rvSongsSnap.size();
            if (g_rvCursor >= numRvSongs) g_rvCursor = std::max(0, numRvSongs - 1);

            int stickY = g_stickYDelta.exchange(0);
            int stickX = g_stickXDelta.exchange(0);

            if (g_rvKeyboardOpen) {
                if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                    int prevRow = g_rvVkRow;
                    g_rvVkRow = (g_rvVkRow - 1 + 5) % 5;
                    if (prevRow == 4 && g_rvVkRow < 4) g_rvVkCol = std::clamp(g_rvVkCol * 3 + 1, 0, 9);
                    else if (prevRow < 4 && g_rvVkRow == 4) g_rvVkCol = std::clamp(g_rvVkCol / 3, 0, 3);
                }
                if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                    int prevRow = g_rvVkRow;
                    g_rvVkRow = (g_rvVkRow + 1) % 5;
                    if (prevRow < 4 && g_rvVkRow == 4) g_rvVkCol = std::clamp(g_rvVkCol / 3, 0, 3);
                    else if (prevRow == 4 && g_rvVkRow == 4) g_rvVkCol = std::clamp(g_rvVkCol * 3 + 1, 0, 9);
                }
                if ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) {
                    if (g_rvVkRow < 4) g_rvVkCol = (g_rvVkCol - 1 + 10) % 10;
                    else g_rvVkCol = (g_rvVkCol - 1 + 4) % 4;
                }
                if ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) {
                    if (g_rvVkRow < 4) g_rvVkCol = (g_rvVkCol + 1) % 10;
                    else g_rvVkCol = (g_rvVkCol + 1) % 4;
                }

                if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (g_rvVkRow < 4) {
                        if (g_rvSearchInput.size() < 42) g_rvSearchInput += g_vkKeyGrid[g_rvVkRow][g_rvVkCol];
                    } else {
                        if (g_rvVkCol == 0) { if (g_rvSearchInput.size() < 42) g_rvSearchInput += ' '; }
                        else if (g_rvVkCol == 1) { if (!g_rvSearchInput.empty()) g_rvSearchInput.pop_back(); }
                        else if (g_rvVkCol == 2) { g_rvKeyboardOpen = false; resetRhythmverseStoreToFeaturedHome(); }
                        else if (g_rvVkCol == 3) { g_rvKeyboardOpen = false; startRhythmverseAsyncSearch(g_rvSearchInput, 1); }
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) { if (!g_rvSearchInput.empty()) g_rvSearchInput.pop_back(); }
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) { if (g_rvSearchInput.size() < 42) g_rvSearchInput += ' '; }
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    if (!g_rvSearchInput.empty()) g_rvSearchInput.clear();
                    else { g_rvKeyboardOpen = false; resetRhythmverseStoreToFeaturedHome(); }
                }
                if ((pressed & ORBIS_PAD_BUTTON_OPTIONS) || (pressed & ORBIS_PAD_BUTTON_R2)) {
                    g_rvKeyboardOpen = false;
                    startRhythmverseAsyncSearch(g_rvSearchInput, 1);
                }
            } else {
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    if (g_rvActiveTab != RV_CAT_FEATURED || !g_rvSearchInput.empty() || !g_rvLiveSearchResults.empty()) {
                        resetRhythmverseStoreToFeaturedHome();
                    } else {
                        if (g_catalogDirty.load()) refreshSongs();
                        g_appState.store(STATE_MAIN_MENU);
                        flip();
                        continue;
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_TOUCH_PAD) {
                    if (catalog.empty() || g_catalogDirty.load()) refreshSongs();
                    downloads=false;
                    mainMenuCursor=0;
                    g_appState.store(STATE_TRACKLIST);
                    flip();
                    continue;
                }

                // Single-page continuous scroll down to the end of results
                if (((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) && numRvSongs > 0) {
                    g_rvCursor = std::max(0, g_rvCursor - 1);
                }
                if (((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) && numRvSongs > 0) {
                    g_rvCursor = std::min(numRvSongs - 1, g_rvCursor + 1);
                }
                if (((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) && numRvSongs > 0) {
                    g_rvCursor = std::max(0, g_rvCursor - 8);
                }
                if (((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) && numRvSongs > 0) {
                    g_rvCursor = std::min(numRvSongs - 1, g_rvCursor + 8);
                }

                auto switchToRvTab = [&](int newTab) {
                    g_rvActiveTab = ((newTab % NUM_RV_CATEGORIES) + NUM_RV_CATEGORIES) % NUM_RV_CATEGORIES;
                    if (g_rvActiveTab == RV_CAT_FEATURED) {
                        resetRhythmverseStoreToFeaturedHome();
                    } else if (g_rvActiveTab == RV_CAT_LIVE) {
                        if (g_rvLiveSearchResults.empty()) {
                            startRhythmverseAsyncSearch(g_rvSearchInput, 1);
                        } else {
                            filterRhythmverseLocalCatalog(g_rvSearchInput);
                        }
                    } else if (g_rvActiveTab == RV_CAT_INSTALLED) {
                        filterRhythmverseLocalCatalog("");
                    }
                };

                if ((pressed & ORBIS_PAD_BUTTON_L1) || stickX < 0) switchToRvTab(g_rvActiveTab - 1);
                if ((pressed & ORBIS_PAD_BUTTON_R1) || stickX > 0) switchToRvTab(g_rvActiveTab + 1);

                // [L2 / R2]: Fast Page-Up / Page-Down Scroll (14 rows) along the single continuous results page
                if ((pressed & ORBIS_PAD_BUTTON_L2) && numRvSongs > 0) {
                    g_rvCursor = std::max(0, g_rvCursor - 14);
                }
                if ((pressed & ORBIS_PAD_BUTTON_R2) && numRvSongs > 0) {
                    g_rvCursor = std::min(numRvSongs - 1, g_rvCursor + 14);
                }

                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    g_rvVkRow = 1; g_rvVkCol = 0; g_rvKeyboardOpen = true;
                }
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    if (g_rvActiveTab != RV_CAT_FEATURED || !g_rvSearchInput.empty() || !g_rvLiveSearchResults.empty()) {
                        resetRhythmverseStoreToFeaturedHome();
                    } else {
                        g_rvVkRow = 1; g_rvVkCol = 0; g_rvKeyboardOpen = true;
                    }
                }

                if ((pressed & ORBIS_PAD_BUTTON_CROSS) && numRvSongs > 0 && !g_rvIsDownloading.load()) {
                    refreshRhythmverseInstalledFlags();
                    RhythmverseSongItem chosen = rvSongsSnap[g_rvCursor];
                    if (isRhythmverseSongInstalledOnDisk(chosen.artist, chosen.name)) {
                        pthread_mutex_lock(&g_rvMutex);
                        snprintf(g_rvStatusBanner, sizeof(g_rvStatusBanner),
                                 "ALREADY INSTALLED! Delete in Tracklist [OPTIONS] first if you want to reinstall.");
                        pthread_mutex_unlock(&g_rvMutex);
                    } else {
                        startRhythmverseAsyncDownload(chosen);
                    }
                }
            }

            pthread_mutex_lock(&g_rvMutex);
            rvSongsSnap = g_rvSongs;
            snprintf(rvStatusBannerSnap, sizeof(rvStatusBannerSnap), "%s", g_rvStatusBanner);
            pthread_mutex_unlock(&g_rvMutex);
            numRvSongs = (int)rvSongsSnap.size();
            if (g_rvCursor >= numRvSongs) g_rvCursor = std::max(0, numRvSongs - 1);

            renderMenuBackdrop(fb);

            // ================================================================
            // LEFT COLUMN: CLEAN HEADERLESS RHYTHMVERSE SONG LIST (x = 45..1195, y = 26..906)
            // ================================================================
            const int wheelX = 45;
            const int wheelW = 1150;

            if (numRvSongs <= 0) {
                drawLiquidGlassModal(fb, wheelX + 20, 360, wheelW - 40, 190, g_themeTrimPrimary, g_themeTrimSecondary);
                drawTextHDCentered(fb, wheelX + wheelW / 2, 405,
                                   g_rvIsSearching.load() ? "SEARCHING RHYTHMVERSE DATABASE..." : "NO CHARTS IN THIS VIEW",
                                   g_rvIsSearching.load() ? C(253, 224, 71) : C(248, 113, 113), true, wheelW - 100);
                drawTextHDCentered(fb, wheelX + wheelW / 2, 472,
                                   "Press [SQUARE] to search Rhythmverse or [O] to return to Featured Home",
                                   C(226, 232, 240), false, wheelW - 100);
            } else {
                const int visibleRows = 16;
                int startIdx = g_rvCursor - 7;
                if (startIdx + visibleRows > numRvSongs) startIdx = numRvSongs - visibleRows;
                if (startIdx < 0) startIdx = 0;

                int wheelY = 26;
                for (int r = 0; r < visibleRows && (startIdx + r) < numRvSongs; r++) {
                    int idx = startIdx + r;
                    const RhythmverseSongItem& item = rvSongsSnap[idx];
                    bool isSel = (idx == g_rvCursor);
                    int rowH = 51;
                    bool isInstalled = item.installed;

                    const char* statusTag = isInstalled ? "INSTALLED" : "[X] GET";
                    std::string lenStr = formatBridgeLengthMMSS(item.songLengthMs);

                    if (isSel) {
                        drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.12f,
                                          C(250, 250, 252), g_themeTrimPrimary, 3);
                        drawLiquidGlassBox(fb, wheelX + 8, wheelY + 8, 10, rowH - 16, 5,
                                           isInstalled ? C(16, 185, 129) : g_themeTrimPrimary,
                                           C(255, 255, 255), 235, 1);
                        vlineAlpha(fb, wheelX + 390, wheelY + 10, wheelY + rowH - 10, 2, C(148, 163, 184), 160);
                        vlineAlpha(fb, wheelX + wheelW - 225, wheelY + 10, wheelY + rowH - 10, 1, C(148, 163, 184), 160);

                        drawTextHD(fb, wheelX + 28, wheelY + 12, item.artist.c_str(), C(12, 18, 28), false, 350);
                        drawTextHD(fb, wheelX + 404, wheelY + 12, item.name.c_str(), C(12, 18, 28), false, 505);

                        drawTextHDRight(fb, wheelX + wheelW - 100, wheelY + 12, statusTag,
                                        isInstalled ? C(5, 150, 105) : C(180, 83, 9), false, 118);
                        drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 12, lenStr.c_str(), C(30, 41, 59), false, 74);
                    } else {
                        drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.12f,
                                          lerpCol(g_themeBgSecondary, C(12, 24, 42), 130),
                                          isInstalled ? C(52, 211, 153) : g_themeTrimSecondary, 2);
                        vlineAlpha(fb, wheelX + 390, wheelY + 12, wheelY + rowH - 12, 1, C(148, 163, 184), 70);
                        vlineAlpha(fb, wheelX + wheelW - 225, wheelY + 12, wheelY + rowH - 12, 1, C(148, 163, 184), 70);

                        drawTextHD(fb, wheelX + 26, wheelY + 12, item.artist.c_str(),
                                   isInstalled ? C(167, 243, 208) : C(241, 245, 249), false, 350);
                        drawTextHD(fb, wheelX + 404, wheelY + 12, item.name.c_str(),
                                   C(203, 213, 225), false, 505);

                        drawTextHDRight(fb, wheelX + wheelW - 100, wheelY + 12, statusTag,
                                        isInstalled ? C(52, 211, 153) : g_themeTrimPrimary, false, 118);
                        drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 12, lenStr.c_str(), C(186, 200, 218), false, 74);
                    }
                    wheelY += rowH + 4;
                }
            }

            // ================================================================
            // RIGHT COLUMN: SELECTED SONG SHOWCASE & DOWNLOAD STATUS (x = 1225..1875, y = 26..906)
            // (No blank/placeholder album art in store — album art is viewed in Song Browser after download!)
            // ================================================================
            if (numRvSongs > 0) {
                const RhythmverseSongItem& sel = rvSongsSnap[g_rvCursor];
                std::string safeFolder = sanitizeFolderChars(sel.artist + " - " + sel.name);
                std::string targetFolder = "/data/GH/" + safeFolder;
                bool isInstalled = sel.installed;

                // 1. Expanded Liquid Glass Song Title & Artist Hero Card (x = 1225..1875, y = 26..176)
                drawLiquidGlassBox(fb, 1225, 26, 650, 150, 18,
                                   lerpCol(g_themeBgSecondary, C(12, 20, 36), 130), g_themeTrimPrimary, 170, 2);
                drawTextHDCentered(fb, 1550, 44, "SELECTED TRACK DETAILS", C(148, 163, 184), false, 610);
                drawTextHDCentered(fb, 1550, 82, sel.name.c_str(), C(255, 255, 255), true, 610);
                drawTextHDCentered(fb, 1550, 130, sel.artist.c_str(), g_themeTrimPrimary, false, 610);

                // 2. Expanded Two-Column Liquid Glass Metadata Bento Card (x = 1225..1875, y = 192..472)
                drawLiquidGlassBox(fb, 1225, 192, 650, 280, 18,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary, 160, 2);
                vlineAlpha(fb, 1550, 214, 450, 1, C(148, 163, 184), 95);

                drawTextHD(fb, 1246, 222, "Album:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 222, sel.album.c_str(), C(255, 255, 255), false, 196);

                drawTextHD(fb, 1246, 298, "Genre:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 298, sel.genre.c_str(), C(226, 232, 240), false, 196);

                drawTextHD(fb, 1246, 374, "Year:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 374, sel.year.c_str(), C(226, 232, 240), false, 196);

                drawTextHD(fb, 1568, 222, "Charter:", C(148, 163, 184), false);
                drawTextHD(fb, 1682, 222, sel.charter.c_str(), C(255, 255, 255), false, 178);

                drawTextHD(fb, 1568, 298, "Length:", C(148, 163, 184), false);
                std::string selLenStr = formatBridgeLengthMMSS(sel.songLengthMs);
                drawTextHD(fb, 1682, 298, selLenStr.c_str(), C(226, 232, 240), false, 178);

                drawTextHD(fb, 1568, 374, "Guitar:", C(148, 163, 184), false);
                char tierStr[48];
                snprintf(tierStr, sizeof(tierStr), "Tier %d / 6", std::clamp(sel.diffGuitar, 1, 6));
                drawTextHD(fb, 1682, 374, tierStr, g_themeTrimSecondary, false, 178);

                // 3. Expanded Full-Width Liquid Glass Download Progress & Status Card (x = 1225..1875, y = 488..792)
                drawLiquidGlassBox(fb, 1225, 488, 650, 304, 18,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130),
                                   isInstalled ? C(52, 211, 153) : g_themeTrimPrimary, 165, 2);

                if (g_rvIsDownloading.load()) {
                    int pct = g_rvDownloadProgress.load();
                    char dlHead[128];
                    snprintf(dlHead, sizeof(dlHead), "DOWNLOADING RHYTHMVERSE CHART: %d%%", pct);
                    drawTextHD(fb, 1248, 520, dlHead, C(253, 224, 71), false, 604);

                    drawLiquidGlassBox(fb, 1248, 578, 604, 34, 14, C(6, 12, 22), g_themeTrimPrimary, 200, 1);
                    int fillW = (pct * 596) / 100;
                    if (fillW > 0) {
                        drawLiquidGlassBox(fb, 1252, 582, std::max(12, fillW), 26, 10, C(16, 185, 129), C(167, 243, 208), 240, 1);
                    }

                    drawTextHD(fb, 1248, 642, rvStatusBannerSnap, C(226, 232, 240), false, 604);
                    drawTextHD(fb, 1248, 704, "Album artwork & chart assets unpack to Song Browser.", C(148, 163, 184), false, 604);
                } else {
                    const char* topStateTxt = isInstalled
                        ? "STATUS: INSTALLED IN /DATA/GH (READY TO PLAY)"
                        : "STATUS: READY TO DOWNLOAD ([X] INSTALL TO /DATA/GH)";
                    drawTextHD(fb, 1248, 520, topStateTxt,
                               isInstalled ? C(52, 211, 153) : C(253, 224, 71), false, 604);
                    drawTextHD(fb, 1248, 584, targetFolder.c_str(), C(186, 200, 218), false, 604);
                    drawTextHD(fb, 1248, 648, rvStatusBannerSnap, C(226, 232, 240), false, 604);
                    drawTextHD(fb, 1248, 712,
                               isInstalled
                                   ? "View full album artwork in the Song Browser."
                                   : "Download song to view album artwork in Song Browser.",
                               C(148, 163, 184), false, 604);
                }

                drawLiquidGlassBox(fb, 1225, 808, 650, 98, 16,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary, 155, 2);
                const char* actTitles[4] = {
                    isInstalled ? "INSTALLED" : "[X] DOWNLOAD",
                    "[SQUARE]",
                    "[L2 / R2]",
                    "[O] / [TRI]"
                };
                const char* actSubs[4] = {
                    isInstalled ? "IN LIBRARY" : "GET CHART",
                    "SEARCH BAR",
                    "FAST SCROLL",
                    "HOME / CLEAR"
                };
                const uint32_t actCols[4] = {
                    isInstalled ? C(52, 211, 153) : C(253, 224, 71),
                    g_themeTrimPrimary,
                    C(52, 211, 153),
                    C(248, 113, 113)
                };
                for (int c = 0; c < 4; c++) {
                    int cellX = 1239 + c * 156;
                    bool isPrimary = (c == 0 && !isInstalled);
                    drawSlantedButton(fb, cellX, 821, 144, 72, 0.12f,
                                      isPrimary ? C(250, 250, 252) : lerpCol(g_themeBgSecondary, C(12, 24, 42), 135),
                                      actCols[c], isPrimary ? 3 : 2);
                    drawTextHDCentered(fb, cellX + 72, 828, actTitles[c],
                                       isPrimary ? C(14, 18, 28) : actCols[c], false, 130);
                    drawTextHDCentered(fb, cellX + 72, 858, actSubs[c],
                                       isPrimary ? C(30, 41, 59) : C(226, 232, 240), false, 130);
                }
            }

            // Bottom Floating Translucent Liquid Glass Navigation Dock
            drawLiquidGlassBox(fb, 24, H - 62, W - 48, 52, 16,
                               lerpCol(g_themeBgSecondary, C(8, 16, 28), 125), g_themeTrimPrimary, 155, 2);

            int footY = H - 36;
            drawPSButtonIcon(fb, 45.0f, (float)footY, 13.0f, 'X');
            drawTextHD(fb, 68, footY - 12, "DOWNLOAD", C(255, 255, 255), false);

            drawPSButtonIcon(fb, 240.0f, (float)footY, 13.0f, 'S');
            drawTextHD(fb, 262, footY - 12, "SEARCH KEYBOARD", g_themeTrimPrimary, false);

            drawTextHD(fb, 520, footY - 12, "[L1 / R1] SWITCH TAB", C(226, 232, 240), false);
            drawTextHD(fb, 840, footY - 12, "[L2 / R2] FAST SCROLL", C(167, 243, 208), false);
            drawTextHD(fb, 1220, footY - 12, "[TOUCHPAD] TRACKLIST", C(203, 213, 225), false);

            drawPSButtonIcon(fb, 1560.0f, (float)footY, 13.0f, 'O');
            bool isSearchingOrTab = (g_rvActiveTab != RV_CAT_FEATURED || !g_rvSearchInput.empty() || !g_rvLiveSearchResults.empty());
            drawTextHD(fb, 1582, footY - 12, isSearchingOrTab ? "CLEAR & STORE HOME" : "MAIN MENU", C(248, 113, 113), false);

            if (g_rvKeyboardOpen) {
                rectAlpha(fb, 0, 0, W, H, C(4, 9, 20), 210);

                const int kbModalX = 210, kbModalY = 360, kbModalW = 1500, kbModalH = 590;

                borderRect(fb, kbModalX, kbModalY, kbModalW, kbModalH, 3,
                           lerpCol(g_themeBgSecondary, C(10, 18, 34), 120), g_themeTrimPrimary);
                hline(fb, kbModalX + 4, kbModalX + kbModalW - 4, kbModalY + 4, 2, g_themeTrimSecondary);

                borderRect(fb, kbModalX + 36, kbModalY + 26, kbModalW - 72, 68, 2,
                           C(6, 12, 24), g_themeTrimPrimary);
                static int s_rvKbBlink = 0; s_rvKbBlink++;
                std::string dispInput = g_rvSearchInput.empty()
                    ? std::string("Type song, artist, or charter to search rhythmverse.co...")
                    : (g_rvSearchInput + ((s_rvKbBlink % 40 < 20) ? "|" : ""));
                uint32_t inputTxtCol = g_rvSearchInput.empty() ? C(100, 116, 139) : C(255, 255, 255);
                drawTextHD(fb, kbModalX + 58, kbModalY + 44, dispInput.c_str(), inputTxtCol, true, kbModalW - 340);

                drawTextHDRight(fb, kbModalX + kbModalW - 56, kbModalY + 46, "[R2] SEARCH", C(52, 211, 153), false);

                const int kbStartX = kbModalX + 36, kbStartY = kbModalY + 114;
                const int keyW = 132, keyH = 72, gapX = 12, gapY = 12;

                for (int r = 0; r < 4; r++) {
                    for (int c = 0; c < 10; c++) {
                        int kx = kbStartX + c * (keyW + gapX);
                        int ky = kbStartY + r * (keyH + gapY);
                        bool isSel = (g_rvVkRow == r && g_rvVkCol == c);

                        if (isSel) {
                            borderRect(fb, kx, ky, keyW, keyH, 3, C(250, 250, 252), g_themeTrimPrimary);
                            rect(fb, kx + 4, ky + keyH - 8, keyW - 8, 4, g_themeTrimPrimary);
                        } else {
                            borderRect(fb, kx, ky, keyW, keyH, 2, C(15, 25, 44), C(45, 68, 102));
                        }

                        uint32_t txtCol = isSel ? C(14, 18, 28) : C(236, 242, 250);
                        drawTextHDCentered(fb, kx + keyW / 2, ky + 21, g_vkKeyGrid[r][c], txtCol, isSel);
                    }
                }

                int actY = kbStartY + 4 * (keyH + gapY) + 4;
                int actWidths[4] = { 330, 330, 280, 452 };
                int curX = kbStartX;
                for (int i = 0; i < 4; i++) {
                    int bw = actWidths[i];
                    bool isSel = (g_rvVkRow == 4 && g_rvVkCol == i);
                    uint32_t fillCol = isSel ? C(250, 250, 252)
                                             : (i == 3 ? C(10, 52, 36) : C(15, 25, 44));
                    uint32_t brdCol  = isSel ? g_themeTrimPrimary
                                             : (i == 3 ? C(52, 211, 153) : C(56, 82, 122));
                    borderRect(fb, curX, actY, bw, keyH, isSel ? 3 : 2, fillCol, brdCol);

                    uint32_t txtCol = isSel ? C(14, 18, 28)
                                            : (i == 3 ? C(110, 231, 183) : C(226, 232, 240));
                    drawTextHDCentered(fb, curX + bw / 2, actY + 21, g_rvVkBottomLabels[i], txtCol, false, bw - 20);
                    curX += bw + gapX;
                }

                // Bottom Shortcut Legend Strip inside Keyboard Modal (non-overlapping layout)
                int legY = kbModalY + kbModalH - 42;
                drawPSButtonIcon(fb, (float)(kbModalX + 48), (float)(legY + 13), 12.0f, 'X');
                drawTextHD(fb, kbModalX + 68, legY, "SELECT", C(255, 255, 255), false);

                drawPSButtonIcon(fb, (float)(kbModalX + 240), (float)(legY + 13), 12.0f, 'S');
                drawTextHD(fb, kbModalX + 260, legY, "DELETE", g_themeTrimPrimary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 440), (float)(legY + 13), 12.0f, 'T');
                drawTextHD(fb, kbModalX + 460, legY, "SPACE", g_themeTrimSecondary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 630), (float)(legY + 13), 12.0f, 'O');
                drawTextHD(fb, kbModalX + 650, legY, "CLEAR / CLOSE", C(248, 113, 113), false);

                drawTextHDRight(fb, kbModalX + kbModalW - 44, legY, "[R2 / OPTIONS] SEARCH", C(52, 211, 153), false);
            }

            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 8: MYLIVEWALLPAPERS.COM LIVE BACKGROUND STORE (Build v1.56)
        // Live 12,135+ Wallpaper Search, Real Frame Previews & 1080p60 MP4 Downloader
        // ====================================================================
        if (state == STATE_MYLIVEWALLPAPERS_STORE) {
            ensureMenuBackdropVideoOpen(false);
            ensureMlwPreviewWorkerRunning();

            static bool g_mlwSidebarFocused = false;
            static int  g_mlwSidebarCursor  = 0;
            const int totalSidebarItems = 1 + NUM_MLW_RESOLUTIONS + NUM_MLW_CATEGORIES; // 22 items

            int stickY = g_stickYDelta.exchange(0);
            int stickX = g_stickXDelta.exchange(0);

            pthread_mutex_lock(&g_mlwMutex);
            std::vector<MlwWallpaperItem> mlwSnapshot = g_mlwItems;
            int curPage = g_mlwSearchPage;
            int totPages = std::max(1, g_mlwTotalPages);
            pthread_mutex_unlock(&g_mlwMutex);
            int totalItems = (int)mlwSnapshot.size();

            // Handle On-Screen Search Virtual Keyboard
            if (g_mlwVkOpen) {
                if (pressed & ORBIS_PAD_BUTTON_UP)    g_mlwVkRow = (g_mlwVkRow + 4) % 5;
                if (pressed & ORBIS_PAD_BUTTON_DOWN)  g_mlwVkRow = (g_mlwVkRow + 1) % 5;
                if (pressed & ORBIS_PAD_BUTTON_LEFT) {
                    int maxCols = (g_mlwVkRow == 4) ? 4 : 10;
                    g_mlwVkCol = (g_mlwVkCol + maxCols - 1) % maxCols;
                }
                if (pressed & ORBIS_PAD_BUTTON_RIGHT) {
                    int maxCols = (g_mlwVkRow == 4) ? 4 : 10;
                    g_mlwVkCol = (g_mlwVkCol + 1) % maxCols;
                }
                if (stickY < 0) g_mlwVkRow = (g_mlwVkRow + 4) % 5;
                if (stickY > 0) g_mlwVkRow = (g_mlwVkRow + 1) % 5;
                if (stickX < 0) {
                    int maxCols = (g_mlwVkRow == 4) ? 4 : 10;
                    g_mlwVkCol = (g_mlwVkCol + maxCols - 1) % maxCols;
                }
                if (stickX > 0) {
                    int maxCols = (g_mlwVkRow == 4) ? 4 : 10;
                    g_mlwVkCol = (g_mlwVkCol + 1) % maxCols;
                }

                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    size_t len = strlen(g_mlwVkBuffer);
                    if (len < sizeof(g_mlwVkBuffer) - 2) {
                        g_mlwVkBuffer[len] = ' ';
                        g_mlwVkBuffer[len + 1] = '\0';
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    size_t len = strlen(g_mlwVkBuffer);
                    if (len > 0) g_mlwVkBuffer[len - 1] = '\0';
                }
                if ((pressed & ORBIS_PAD_BUTTON_R2) || (pressed & ORBIS_PAD_BUTTON_OPTIONS)) {
                    g_mlwSearchQuery = g_mlwVkBuffer;
                    g_mlwVkOpen = false;
                    applyMlwFilters();
                }
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    g_mlwVkOpen = false;
                }
                if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (g_mlwVkRow < 4) {
                        char c = g_vkKeyGrid[g_mlwVkRow][g_mlwVkCol][0];
                        size_t len = strlen(g_mlwVkBuffer);
                        if (len < sizeof(g_mlwVkBuffer) - 2) {
                            g_mlwVkBuffer[len] = c;
                            g_mlwVkBuffer[len + 1] = '\0';
                        }
                    } else {
                        // Bottom row: [0]=SPACE, [1]=BACKSPACE, [2]=CLEAR, [3]=SEARCH
                        if (g_mlwVkCol == 0) {
                            size_t len = strlen(g_mlwVkBuffer);
                            if (len < sizeof(g_mlwVkBuffer) - 2) {
                                g_mlwVkBuffer[len] = ' ';
                                g_mlwVkBuffer[len + 1] = '\0';
                            }
                        } else if (g_mlwVkCol == 1) {
                            size_t len = strlen(g_mlwVkBuffer);
                            if (len > 0) g_mlwVkBuffer[len - 1] = '\0';
                        } else if (g_mlwVkCol == 2) {
                            g_mlwVkBuffer[0] = '\0';
                            g_mlwSearchQuery.clear();
                            applyMlwFilters();
                        } else if (g_mlwVkCol == 3) {
                            g_mlwSearchQuery = g_mlwVkBuffer;
                            g_mlwVkOpen = false;
                            applyMlwFilters();
                        }
                    }
                }
            } else {
                // Interactive Left Sidebar + 3x3 Grid Navigation via Thumbstick / D-Pad (X to Confirm)
                // Sidebar items: [0] = Search Bar, [1..5] = Resolutions (0..4), [6..21] = Categories (0..15)
                if (totalItems == 0) {
                    g_mlwSidebarFocused = true;
                }

                // [L1] / [R1]: Navigate Live Website Pages (1 .. 434+)
                if (pressed & ORBIS_PAD_BUTTON_L1) {
                    if (g_mlwSearchPage > 1) {
                        g_mlwSearchPage--;
                        g_mlwCursor = 0;
                        startMlwLiveCatalogFetch();
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_R1) {
                    if (g_mlwSearchPage < totPages) {
                        g_mlwSearchPage++;
                        g_mlwCursor = 0;
                        startMlwLiveCatalogFetch();
                    }
                }

                // Open Virtual Keyboard Search anytime with Square
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    g_mlwVkOpen = true;
                    g_mlwVkRow = 0;
                    g_mlwVkCol = 0;
                    strncpy(g_mlwVkBuffer, g_mlwSearchQuery.c_str(), sizeof(g_mlwVkBuffer) - 1);
                }

                // Random Wallpaper Selection
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    if (totalItems > 0) {
                        g_mlwSidebarFocused = false;
                        g_mlwCursor = rand() % totalItems;
                    }
                }

                if (g_mlwSidebarFocused) {
                    if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                        g_mlwSidebarCursor = (g_mlwSidebarCursor - 1 + totalSidebarItems) % totalSidebarItems;
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                        g_mlwSidebarCursor = (g_mlwSidebarCursor + 1) % totalSidebarItems;
                    }
                    if (((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) && totalItems > 0) {
                        g_mlwSidebarFocused = false;
                    }
                    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                        if (totalItems > 0) {
                            g_mlwSidebarFocused = false;
                        } else if (!g_mlwSearchQuery.empty()) {
                            g_mlwSearchQuery.clear();
                            g_mlwVkBuffer[0] = '\0';
                            applyMlwFilters();
                        } else {
                            g_appState.store(STATE_MAIN_MENU);
                            flip();
                            continue;
                        }
                    }
                    if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        if (g_mlwSidebarCursor == 0) {
                            g_mlwVkOpen = true;
                            g_mlwVkRow = 0;
                            g_mlwVkCol = 0;
                            strncpy(g_mlwVkBuffer, g_mlwSearchQuery.c_str(), sizeof(g_mlwVkBuffer) - 1);
                        } else if (g_mlwSidebarCursor >= 1 && g_mlwSidebarCursor < 1 + NUM_MLW_RESOLUTIONS) {
                            g_mlwSelectedResIdx = g_mlwSidebarCursor - 1;
                            applyMlwFilters();
                        } else {
                            int catIdx = g_mlwSidebarCursor - (1 + NUM_MLW_RESOLUTIONS);
                            if (catIdx >= 0 && catIdx < NUM_MLW_CATEGORIES) {
                                g_mlwSelectedCatIdx = catIdx;
                                applyMlwFilters();
                            }
                        }
                    }
                } else {
                    // Navigation inside MyLiveWallpapers 3x3 macOS App Store Grid
                    if ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) {
                        if (totalItems == 0 || (g_mlwCursor % 3) == 0) {
                            g_mlwSidebarFocused = true;
                        } else {
                            g_mlwCursor--;
                        }
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) {
                        if (totalItems > 0) g_mlwCursor = (g_mlwCursor + 1) % totalItems;
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                        if (totalItems > 0) {
                            g_mlwCursor = (g_mlwCursor >= 3) ? (g_mlwCursor - 3) : std::max(0, totalItems - 1);
                        }
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                        if (totalItems > 0) {
                            g_mlwCursor = (g_mlwCursor + 3 < totalItems) ? (g_mlwCursor + 3) : 0;
                        }
                    }

                    // Return or Clear Search
                    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                        if (!g_mlwSearchQuery.empty()) {
                            g_mlwSearchQuery.clear();
                            g_mlwVkBuffer[0] = '\0';
                            applyMlwFilters();
                        } else {
                            g_appState.store(STATE_MAIN_MENU);
                            flip();
                            continue;
                        }
                    }

                    // Download / Activate Background
                    if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        if (totalItems > 0 && g_mlwCursor >= 0 && g_mlwCursor < totalItems) {
                            const auto& item = mlwSnapshot[g_mlwCursor];
                            if (item.downloaded && !item.localFilePath.empty()) {
                                g_selectedBgUserPath = item.localFilePath;
                                g_menuBgVideoEnabled = true;
                                ensureMenuBackdropVideoOpen(true);
                                snprintf(g_mlwStatusBanner, sizeof(g_mlwStatusBanner),
                                         "ACTIVE BACKGROUND: %s (READY IN ALL MENUS & HIGHWAY!)", item.title.c_str());
                            } else {
                                if (!g_mlwDownloading.load()) {
                                    startMlwAsyncDownload(item);
                                }
                            }
                        }
                    }
                }
            }

            // Live 1080p60 Video Backdrop (Crisp full-HD visibility behind macOS 26/27 Liquid Glass)
            renderMenuBackdrop(fb, 76);

                // =========================================================================
                // TOP HEADER: SONG BROWSER SLANTED CAPSULES (Exact Match to Quickplay UI)
                // =========================================================================
                // 1. Left Slanted Capsule: Store Title & Total Live Wallpapers
                drawSlantedBox(fb, 18, 10, 620, 54, -14,
                               lerpCol(g_themeBgSecondary, C(16, 22, 44), 125),
                               C(168, 85, 247), 225, 2);
                drawTextHD(fb, 36, 14, "MYLIVEWALLPAPERS STORE", C(255, 255, 255), false, 580);
                char topSub[128];
                snprintf(topSub, sizeof(topSub), "LIVE CATALOG: %d WALLPAPERS  •  PAGE %d OF %d",
                         g_mlwTotalResults, curPage, totPages);
                drawTextHD(fb, 36, 37, topSub, C(196, 181, 253), false, 580);

                // 2. Center Slanted Capsule: Active Search Query / Live Status
                drawSlantedBox(fb, 654, 10, 610, 54, -14,
                               lerpCol(g_themeBgSecondary, C(10, 20, 38), 130),
                               g_themeTrimPrimary, 225, 2);
                if (!g_mlwSearchQuery.empty()) {
                    char qBadge[128];
                    snprintf(qBadge, sizeof(qBadge), "SEARCH FILTER: \"%s\" ([O] CLEAR)", g_mlwSearchQuery.c_str());
                    drawTextHDCentered(fb, 959, 24, qBadge, C(250, 204, 21), false, 570);
                } else {
                    drawTextHDCentered(fb, 959, 24, g_mlwStatusBanner, C(224, 242, 254), false, 570);
                }

                // 3. Right Slanted Capsule: Active Resolution & Category Indicators
                drawSlantedBox(fb, 1280, 10, 622, 54, -14,
                               lerpCol(g_themeBgSecondary, C(16, 22, 44), 125),
                               C(56, 189, 248), 225, 2);
                char fltBadge[128];
                snprintf(fltBadge, sizeof(fltBadge), "RES: %s   •   CAT: %s   •   %s",
                         g_mlwResolutions[g_mlwSelectedResIdx].code,
                         g_mlwCategories[g_mlwSelectedCatIdx].name,
                         g_mlwSidebarFocused ? "SIDEBAR ACTIVE" : "GRID ACTIVE");
                drawTextHDCentered(fb, 1591, 24, fltBadge, C(240, 249, 255), false, 590);

                // =========================================================================
                // LEFT SIDEBAR: INTERACTIVE macOS 26/27 LIQUID GLASS NAVIGATION (x=18..278)
                // =========================================================================
                const int sideX = 18, sideY = 72, sideW = 260, sideH = 936;
                drawLiquidGlassBox(fb, sideX, sideY, sideW, sideH, 18,
                                   lerpCol(g_themeBgSecondary, C(8, 14, 28), 145),
                                   g_mlwSidebarFocused ? g_themeTrimPrimary : C(139, 92, 246),
                                   205, g_mlwSidebarFocused ? 3 : 2);

                // Search Bar Pill inside macOS Sidebar (Sidebar Cursor == 0)
                bool isSearchFocused = (g_mlwSidebarFocused && g_mlwSidebarCursor == 0);
                drawLiquidGlassBox(fb, sideX + 12, sideY + 14, sideW - 24, 40, 10,
                                   isSearchFocused ? C(250, 250, 252) : C(14, 22, 42),
                                   isSearchFocused ? g_themeTrimPrimary : C(56, 189, 248),
                                   230, isSearchFocused ? 2 : 1);
                drawTextHD(fb, sideX + 20, sideY + 21,
                           g_mlwSearchQuery.empty() ? (isSearchFocused ? "[X] Open Search..." : "Search Store...") : g_mlwSearchQuery.c_str(),
                           isSearchFocused ? C(12, 18, 30) : (g_mlwSearchQuery.empty() ? C(148, 163, 184) : C(250, 204, 21)),
                           false, sideW - 36);

                // Resolution Section Header (Sidebar Cursor 1 .. 5)
                drawTextHD(fb, sideX + 16, sideY + 66, "RESOLUTION", C(168, 85, 247), false, sideW - 32);
                for (int r = 0; r < NUM_MLW_RESOLUTIONS; r++) {
                    bool isResSel = (r == g_mlwSelectedResIdx);
                    bool isResFoc = (g_mlwSidebarFocused && g_mlwSidebarCursor == (1 + r));
                    int ry = sideY + 94 + r * 34;
                    if (isResFoc) {
                        drawLiquidGlassBox(fb, sideX + 10, ry, sideW - 20, 30, 8,
                                           C(250, 250, 252), g_themeTrimPrimary, 245, 2);
                    } else if (isResSel) {
                        drawLiquidGlassBox(fb, sideX + 10, ry, sideW - 20, 30, 8,
                                           C(88, 28, 135), C(216, 180, 254), 225, 1);
                    }
                    uint32_t resTxtCol = isResFoc ? C(12, 18, 30) : (isResSel ? C(255, 255, 255) : C(186, 200, 218));
                    drawTextHD(fb, sideX + 20, ry + 3, g_mlwResolutions[r].label, resTxtCol, false, sideW - 36);
                }

                // Categories Section Header (Sidebar Cursor 6 .. 21)
                drawTextHD(fb, sideX + 16, sideY + 276, "CATEGORIES", C(56, 189, 248), false, sideW - 32);
                for (int c = 0; c < NUM_MLW_CATEGORIES; c++) {
                    bool isCatSel = (c == g_mlwSelectedCatIdx);
                    bool isCatFoc = (g_mlwSidebarFocused && g_mlwSidebarCursor == (1 + NUM_MLW_RESOLUTIONS + c));
                    int cy = sideY + 304 + c * 32;
                    if (cy + 28 > sideY + sideH - 12) break;
                    if (isCatFoc) {
                        drawLiquidGlassBox(fb, sideX + 10, cy, sideW - 20, 28, 8,
                                           C(250, 250, 252), g_themeTrimPrimary, 245, 2);
                    } else if (isCatSel) {
                        drawLiquidGlassBox(fb, sideX + 10, cy, sideW - 20, 28, 8,
                                           C(14, 116, 144), C(103, 232, 249), 225, 1);
                    }
                    uint32_t catTxtCol = isCatFoc ? C(12, 18, 30) : (isCatSel ? C(255, 255, 255) : C(186, 200, 218));
                    drawTextHD(fb, sideX + 20, cy + 2, g_mlwCategories[c].name, catTxtCol, false, sideW - 36);
                }

            // =========================================================================
            // CENTER + RIGHT: macOS APP STORE FEATURED BANNER & 3x3 SEPARATED CARDS GRID
            // =========================================================================
            const int mainX = 294, mainY = 72, mainW = 1608, heroH = 176;
            double animTime = (double)g_frameId / 60.0;

            // 1. Top Featured Spotlight Hero Card (Shows Selected Wallpaper + Live Size & Specs)
            drawLiquidGlassBox(fb, mainX, mainY, mainW, heroH, 18,
                               lerpCol(g_themeBgSecondary, C(12, 18, 38), 140),
                               C(168, 85, 247), 210, 2);

            if (totalItems > 0 && g_mlwCursor >= 0 && g_mlwCursor < totalItems) {
                const auto& curItem = mlwSnapshot[g_mlwCursor];
                bool isThisDownloading = (g_mlwDownloading.load() && g_mlwDownloadingTitle == curItem.title);

                // Large 16:9 Real Decoded Preview inside Hero Card (Left: 276x152)
                drawWallpaperPhotoPreview(fb, mainX + 14, mainY + 12, 276, 152, curItem, animTime);

                // macOS App Store Eyebrow Tag + Title + Metadata
                drawTextHD(fb, mainX + 306, mainY + 14, "SPOTLIGHT LIVE WALLPAPER  •  1080P DIRECT STREAM",
                           C(56, 189, 248), false, 840);
                drawTextHD(fb, mainX + 306, mainY + 38, curItem.title.c_str(),
                           C(255, 255, 255), true, 840);

                // Separated Spec Badges (Category • Resolution • File Size • Output)
                char specLine[256];
                const char* sizeStr = curItem.sizeLabel.empty() ? "1080p MP4" : curItem.sizeLabel.c_str();
                snprintf(specLine, sizeof(specLine),
                         "Category: %s   •   Source: %s   •   File Size: %s   •   Output: 1080p60 H.264",
                         curItem.category.c_str(), curItem.resolution.c_str(), sizeStr);
                drawTextHD(fb, mainX + 306, mainY + 80, specLine, C(196, 181, 253), false, 840);

                // Widened File Size & Resolution Pill Badges inside Hero Banner (Zero truncation!)
                drawLiquidGlassBox(fb, mainX + 306, mainY + 116, 196, 36, 8,
                                   C(18, 28, 52), C(56, 189, 248), 220, 1);
                char szBadge[64];
                snprintf(szBadge, sizeof(szBadge), "SIZE: %s", sizeStr);
                drawTextHDCentered(fb, mainX + 306 + 98, mainY + 121, szBadge, C(224, 242, 254), false, 184);

                drawLiquidGlassBox(fb, mainX + 512, mainY + 116, 206, 36, 8,
                                   C(28, 20, 56), C(168, 85, 247), 220, 1);
                drawTextHDCentered(fb, mainX + 512 + 103, mainY + 121,
                                   "1080P60 DIRECT", C(233, 213, 255), false, 194);

                drawLiquidGlassBox(fb, mainX + 728, mainY + 116, 210, 36, 8,
                                   C(14, 24, 42), C(52, 211, 153), 220, 1);
                drawTextHDCentered(fb, mainX + 728 + 105, mainY + 121,
                                   "LOCKED 60 FPS", C(167, 243, 208), false, 198);

                // Right Side of Hero Banner: Widened Primary Action Pill (actW = 420)
                const int actW = 420, actH = 132;
                const int actX = mainX + mainW - actW - 16, actY = mainY + 22;
                drawLiquidGlassBox(fb, actX, actY, actW, actH, 16,
                                   C(10, 16, 32), C(56, 189, 248), 205, 2);

                if (isThisDownloading) {
                    int progPct = g_mlwDownloadProgressPct.load();
                    char dlTitle[64];
                    snprintf(dlTitle, sizeof(dlTitle), "DOWNLOADING %d%%", progPct);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 16, dlTitle, C(250, 204, 21), false, actW - 32);

                    const int pbX = actX + 24, pbY = actY + 50, pbW = actW - 48, pbH = 26;
                    drawLiquidGlassBox(fb, pbX, pbY, pbW, pbH, 8, C(6, 12, 24), C(56, 189, 248), 220, 1);
                    int fillW = (pbW - 6) * progPct / 100;
                    if (fillW > 0) {
                        drawLiquidGlassBox(fb, pbX + 3, pbY + 3, fillW, pbH - 6, 6,
                                           C(168, 85, 247), C(233, 213, 255), 240, 1);
                    }
                    drawTextHDCentered(fb, actX + actW / 2, actY + 86,
                                       "Saving to /data/GH_backgrounds/",
                                       C(148, 163, 184), false, actW - 24);
                } else if (curItem.downloaded) {
                    bool isActiveBg = (g_selectedBgUserPath == curItem.localFilePath);
                    drawLiquidGlassBox(fb, actX + 20, actY + 16, actW - 40, 56, 14,
                                       isActiveBg ? C(6, 95, 70) : C(14, 116, 144),
                                       isActiveBg ? C(52, 211, 153) : C(103, 232, 249), 235, 2);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 31,
                                       isActiveBg ? "ACTIVE BACKGROUND" : "[X] APPLY BACKGROUND",
                                       C(255, 255, 255), false, actW - 52);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 86,
                                       "Saved in /data/GH_backgrounds/",
                                       C(167, 243, 208), false, actW - 24);
                } else {
                    drawLiquidGlassBox(fb, actX + 20, actY + 16, actW - 40, 56, 14,
                                       C(76, 29, 149), C(192, 132, 252), 235, 2);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 31,
                                       "[X] GET 1080P MP4",
                                       C(255, 255, 255), false, actW - 52);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 86,
                                       "Direct 1080p60 H.264 Stream",
                                       C(216, 180, 254), false, actW - 24);
                }
            }

            // 2. 3x3 Separated macOS App Store Cards Grid (9 Cards per Page View)
            const int gridY = 260;
            const int cols = 3, rows = 3;
            const int cardsPerView = cols * rows; // 9 cards visible at once
            const int gapX = 16, gapY = 18;
            const int cardW = (mainW - (cols - 1) * gapX) / cols; // 525 px
            const int cardH = 236;

            int gridPageStart = (g_mlwCursor / cardsPerView) * cardsPerView;

            if (totalItems == 0) {
                drawLiquidGlassBox(fb, mainX, gridY, mainW, 744, 18,
                                   lerpCol(g_themeBgSecondary, C(8, 14, 26), 140),
                                   C(139, 92, 246), 180, 2);
                drawTextHDCentered(fb, mainX + mainW / 2, gridY + 340,
                                   g_mlwSearching.load()
                                       ? "Searching mylivewallpapers.com live catalog..."
                                       : "No wallpapers match active filters. Press [CIRCLE] to clear search.",
                                   C(196, 181, 253), false, mainW - 80);
            } else {
                for (int slot = 0; slot < cardsPerView; slot++) {
                    int itemIdx = gridPageStart + slot;
                    if (itemIdx >= totalItems) break;

                    int r = slot / cols;
                    int c = slot % cols;
                    int cx = mainX + c * (cardW + gapX);
                    int cy = gridY + r * (cardH + gapY);

                    const auto& it = mlwSnapshot[itemIdx];
                    bool isSel = (itemIdx == g_mlwCursor);
                    bool isThisDownloading = (g_mlwDownloading.load() && g_mlwDownloadingTitle == it.title);

                    // Separated macOS App Store Card Container with Clean Glass Border
                    uint32_t cardBg = isSel ? lerpCol(C(32, 20, 62), C(58, 28, 110), 165)
                                            : lerpCol(g_themeBgSecondary, C(10, 16, 32), 145);
                    uint32_t cardBdr = isSel ? C(56, 189, 248) : C(68, 52, 118);
                    drawLiquidGlassBox(fb, cx, cy, cardW, cardH, 16,
                                       cardBg, cardBdr, isSel ? 235 : 190, isSel ? 3 : 1);

                    // Top Accent Highlight Line on Selected Card
                    if (isSel) {
                        hline(fb, cx + 14, cx + cardW - 14, cy + 3, 2, C(167, 243, 208));
                    }

                    // Left Side of Card: Real Decoded 16:9 Wallpaper Video Frame (200x128)
                    drawWallpaperPhotoThumbnail(fb, cx + 12, cy + 12, 200, 128, it);

                    // Right Side of Card: Wallpaper Title, Category, Resolution & File Size Badges (289px wide)
                    int infoX = cx + 224;
                    int infoW = cardW - 236;

                    char rankBuf[48];
                    snprintf(rankBuf, sizeof(rankBuf), "#%d  •  %s",
                             (curPage - 1) * 28 + itemIdx + 1, it.category.c_str());
                    drawTextHD(fb, infoX, cy + 12, rankBuf,
                               isSel ? C(56, 189, 248) : C(148, 163, 184), false, infoW);

                    // Title uses standard font height with 289px room
                    drawTextHD(fb, infoX, cy + 38, it.title.c_str(),
                               C(255, 255, 255), false, infoW);

                    // Resolution Pill Badge (128px wide)
                    drawLiquidGlassBox(fb, infoX, cy + 70, 128, 28, 6,
                                       C(20, 28, 54), C(168, 85, 247), 210, 1);
                    drawTextHDCentered(fb, infoX + 64, cy + 72,
                                       "1080P60", C(233, 213, 255), false, 118);

                    // Real File Size Pill Badge (148px wide)
                    const char* cardSize = it.sizeLabel.empty() ? "1080p MP4" : it.sizeLabel.c_str();
                    drawLiquidGlassBox(fb, infoX + 136, cy + 70, 148, 28, 6,
                                       C(14, 28, 48), C(56, 189, 248), 210, 1);
                    drawTextHDCentered(fb, infoX + 136 + 74, cy + 72, cardSize,
                                       C(224, 242, 254), false, 138);

                    // Stream Quality Subtitle
                    drawTextHD(fb, infoX, cy + 106,
                               it.downloaded ? "Installed • Ready" : "Direct H.264 MP4",
                               it.downloaded ? C(52, 211, 153) : C(148, 163, 184), false, infoW);

                    // Bottom Separator Divider
                    hline(fb, cx + 12, cx + cardW - 12, cy + 154, 1,
                          isSel ? C(88, 110, 165) : C(36, 46, 72));

                    // Card Footer: Concise Status Text on Left (Zero truncation!)
                    drawTextHD(fb, cx + 16, cy + 176,
                               it.downloaded ? "INSTALLED IN BG" : "READY TO GET",
                               it.downloaded ? C(52, 211, 153) : C(148, 163, 184), false, 320);

                    // Card Footer: Button on Right (148px wide, regular HD font so label fits cleanly!)
                    int btnW = 148, btnH = 42;
                    int btnX = cx + cardW - btnW - 14, btnY = cy + 166;
                    if (isThisDownloading) {
                        char dlPct[32];
                        snprintf(dlPct, sizeof(dlPct), "DL %d%%", g_mlwDownloadProgressPct.load());
                        drawLiquidGlassBox(fb, btnX, btnY, btnW, btnH, 10,
                                           C(120, 53, 15), C(251, 191, 36), 230, 2);
                        drawTextHDCentered(fb, btnX + btnW / 2, btnY + 9, dlPct, C(254, 240, 138), false, btnW - 14);
                    } else if (it.downloaded) {
                        bool isActiveBg = (g_selectedBgUserPath == it.localFilePath);
                        drawLiquidGlassBox(fb, btnX, btnY, btnW, btnH, 10,
                                           isActiveBg ? C(6, 95, 70) : C(14, 68, 92),
                                           isActiveBg ? C(52, 211, 153) : C(56, 189, 248), 230, 2);
                        drawTextHDCentered(fb, btnX + btnW / 2, btnY + 9,
                                           isActiveBg ? "ACTIVE" : "[X] APPLY",
                                           C(255, 255, 255), false, btnW - 14);
                    } else {
                        drawLiquidGlassBox(fb, btnX, btnY, btnW, btnH, 10,
                                           isSel ? C(76, 29, 149) : C(22, 30, 58),
                                           isSel ? C(192, 132, 252) : C(96, 165, 250), 225, isSel ? 2 : 1);
                        drawTextHDCentered(fb, btnX + btnW / 2, btnY + 9,
                                           isSel ? "[X] GET" : "GET",
                                           C(255, 255, 255), false, btnW - 14);
                    }
                }
            }

            // =========================================================================
            // BOTTOM NAVIGATION DOCK (Clean Song Browser Pill Footer - Avoids GoldHEN FPS)
            // =========================================================================
            drawLiquidGlassBox(fb, 18, H - 56, W - 36, 46, 14,
                               lerpCol(g_themeBgSecondary, C(8, 16, 28), 130), C(168, 85, 247), 185, 2);

            int footY = H - 33;
            // Shifted start to x=160 to prevent any collision with GoldHEN FPS display (x=20..140)
            drawPSButtonIcon(fb, 160.0f, (float)footY, 13.0f, 'X');
            drawTextHD(fb, 182, footY - 12, "CONFIRM / GET BG", C(255, 255, 255), false);

            drawPSButtonIcon(fb, 435.0f, (float)footY, 13.0f, 'S');
            drawTextHD(fb, 457, footY - 12, "SEARCH STORE", g_themeTrimPrimary, false);

            drawTextHD(fb, 695, footY - 12, "[STICK/DPAD] SIDEBAR & GRID", C(167, 243, 208), false);
            drawTextHD(fb, 1085, footY - 12, "[L1/R1] PAGE", C(250, 204, 21), false);

            drawPSButtonIcon(fb, 1330.0f, (float)footY, 13.0f, 'T');
            drawTextHD(fb, 1352, footY - 12, "SURPRISE ME", C(233, 213, 255), false);

            drawPSButtonIcon(fb, 1620.0f, (float)footY, 13.0f, 'O');
            bool isSearching = !g_mlwSearchQuery.empty();
            drawTextHD(fb, 1642, footY - 12, isSearching ? "CLEAR SEARCH" : "MAIN MENU", C(248, 113, 113), false);

            // Sleek macOS 26/27 Liquid Glass On-Screen Virtual Keyboard Modal
            if (g_mlwVkOpen) {
                rectAlpha(fb, 0, 0, W, H, C(4, 9, 20), 215);

                const int kbModalX = 210, kbModalY = 360, kbModalW = 1500, kbModalH = 590;
                drawLiquidGlassModal(fb, kbModalX, kbModalY, kbModalW, kbModalH, C(168, 85, 247), g_themeTrimPrimary, g_themeBgSecondary);

                drawLiquidGlassBox(fb, kbModalX + 36, kbModalY + 26, kbModalW - 72, 68, 14,
                                   C(6, 12, 24), C(168, 85, 247), 225, 2);
                static int s_mlwBlink = 0;
                s_mlwBlink++;
                std::string dispInput = (strlen(g_mlwVkBuffer) == 0)
                    ? std::string("Search wallpapers (Anime, Nature, Cyberpunk, 1080p, etc.)...")
                    : (std::string(g_mlwVkBuffer) + ((s_mlwBlink % 40 < 20) ? "|" : ""));
                uint32_t inputTxtCol = (strlen(g_mlwVkBuffer) == 0) ? C(100, 116, 139) : C(255, 255, 255);
                drawTextHD(fb, kbModalX + 58, kbModalY + 44, dispInput.c_str(), inputTxtCol, false, kbModalW - 340);

                drawTextHDRight(fb, kbModalX + kbModalW - 56, kbModalY + 46, "[R2] SEARCH", C(52, 211, 153), false);

                const int kbStartX = kbModalX + 36, kbStartY = kbModalY + 114;
                const int keyW = 132, keyH = 72, gapX = 12, gapY = 12;

                for (int r = 0; r < 4; r++) {
                    for (int c = 0; c < 10; c++) {
                        int kx = kbStartX + c * (keyW + gapX);
                        int ky = kbStartY + r * (keyH + gapY);
                        bool isSel = (g_mlwVkRow == r && g_mlwVkCol == c);

                        if (isSel) {
                            borderRect(fb, kx, ky, keyW, keyH, 3, C(250, 250, 252), C(168, 85, 247));
                            rect(fb, kx + 4, ky + keyH - 8, keyW - 8, 4, C(168, 85, 247));
                        } else {
                            borderRect(fb, kx, ky, keyW, keyH, 2, C(15, 25, 44), C(45, 68, 102));
                        }

                        uint32_t txtCol = isSel ? C(14, 18, 28) : C(236, 242, 250);
                        drawTextHDCentered(fb, kx + keyW / 2, ky + 21, g_vkKeyGrid[r][c], txtCol, isSel);
                    }
                }

                int actY = kbStartY + 4 * (keyH + gapY) + 4;
                int actWidths[4] = { 330, 330, 280, 452 };
                int curX = kbStartX;
                for (int i = 0; i < 4; i++) {
                    int bw = actWidths[i];
                    bool isSel = (g_mlwVkRow == 4 && g_mlwVkCol == i);
                    uint32_t fillCol = isSel ? C(250, 250, 252)
                                             : (i == 3 ? C(48, 16, 78) : C(15, 25, 44));
                    uint32_t brdCol  = isSel ? C(168, 85, 247)
                                             : (i == 3 ? C(192, 132, 252) : C(56, 82, 122));
                    borderRect(fb, curX, actY, bw, keyH, isSel ? 3 : 2, fillCol, brdCol);

                    uint32_t txtCol = isSel ? C(14, 18, 28)
                                            : (i == 3 ? C(233, 213, 255) : C(226, 232, 240));
                    drawTextHDCentered(fb, curX + bw / 2, actY + 21, g_mlwVkBottomLabels[i], txtCol, false, bw - 20);
                    curX += bw + gapX;
                }

                int legY = kbModalY + kbModalH - 42;
                drawPSButtonIcon(fb, (float)(kbModalX + 48), (float)(legY + 13), 12.0f, 'X');
                drawTextHD(fb, kbModalX + 68, legY, "SELECT", C(255, 255, 255), false);

                drawPSButtonIcon(fb, (float)(kbModalX + 240), (float)(legY + 13), 12.0f, 'S');
                drawTextHD(fb, kbModalX + 260, legY, "DELETE", g_themeTrimPrimary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 440), (float)(legY + 13), 12.0f, 'T');
                drawTextHD(fb, kbModalX + 460, legY, "SPACE", C(168, 85, 247), false);

                drawPSButtonIcon(fb, (float)(kbModalX + 630), (float)(legY + 13), 12.0f, 'O');
                drawTextHD(fb, kbModalX + 650, legY, "CLEAR / CLOSE", C(248, 113, 113), false);

                drawTextHDRight(fb, kbModalX + kbModalW - 44, legY, "[R2 / OPTIONS] SEARCH", C(52, 211, 153), false);
            }


            flip();
            continue;
        }

        if (state == STATE_TRACKLIST) {
            ensureMenuBackdropVideoOpen(false);
            static bool jump = false, options = false;
            static int choice = 0, confirm = 0;
            static std::string deleteKey;
            int total = (int)catalog.size();
            selectedSong = std::clamp(selectedSong, 0, std::max(0, total - 1));
            if (!total) jump = options = showDiffModal = false;
            if (!options || (choice == 6 && markedSongs.empty()) ||
                (!deleteKey.empty() && deleteKey != catalog[selectedSong].statKey())) {
                deleteKey.clear();
                confirm = 0;
            }
            const bool ok = pressed & ORBIS_PAD_BUTTON_CROSS;
            const bool back = pressed & ORBIS_PAD_BUTTON_CIRCLE;
            const bool more = pressed & ORBIS_PAD_BUTTON_OPTIONS;
            int dy = g_stickYDelta.exchange(0), dx = g_stickXDelta.exchange(0);
            if (pressed & ORBIS_PAD_BUTTON_UP) dy = -1;
            if (pressed & ORBIS_PAD_BUTTON_DOWN) dy = 1;
            if (pressed & ORBIS_PAD_BUTTON_LEFT) dx = -1;
            if (pressed & ORBIS_PAD_BUTTON_RIGHT) dx = 1;
            auto removable = [](const SongEntry& se) {
                if (se.isChapterEntry || !se.prefix.empty()) return false;
                // Only dedicated subdirectories discovered by scanFolderForSongs.
                for (const char* root : {"/data/GH/", "/data/songs/", "/data/hero/song/",
                        "/mnt/usb0/GH/", "/mnt/usb0/songs/", "/mnt/usb0/hero/song/",
                        "/mnt/usb1/GH/", "/mnt/usb1/songs/"}) {
                    if (se.dir.rfind(root, 0) == 0 && se.dir.size() > strlen(root) + 1 &&
                        se.dir.find("/.") == std::string::npos && se.dir.find("//") == std::string::npos)
                        return true;
                }
                return false;
            };
            auto changeSort = [&](int dir) {
                g_songSortMode = menu::wrap(g_songSortMode + dir, 4);
                if (!catalog.empty()) sortSongs();
                saveUserSettings();
            };
            if (!options && (pressed & ORBIS_PAD_BUTTON_L2)) {
                g_tapMode.store(!g_tapMode.load());
                saveUserSettings();
                if (!showDiffModal) banner(g_tapMode.load() ? "All Taps on" : "All Taps off");
            }
            if (options && !deleteKey.empty()) {
                if (back || more || (ok && !confirm)) {
                    deleteKey.clear();
                    confirm = 0;
                } else if (ok) {
                    const int wanted = choice == 6 ? (int)markedSongs.size() : 1;
                    int removed = 0;
                    for (const auto& se : catalog) {
                        if (!removable(se)) continue;
                        if (choice == 6 ? !markedSongs.count(se.iniPath()) : se.statKey() != deleteKey) continue;
                        if (deleteSongFolderFromDisk(se)) ++removed;
                    }
                    deleteKey.clear();
                    options = false;
                    refreshSongs();
                    banner("Deleted " + std::to_string(removed) + " of " + std::to_string(wanted) + " song folders");
                } else if (dy || dx) confirm = 1 - confirm;
            } else if (options) {
                choice = menu::wrap(choice + dy, markedSongs.empty() ? 5 : 7);
                if (back || more) options = false;
                else if (choice == 1 && (ok || dx)) {
                    g_songBrowserStyle = !g_songBrowserStyle;
                    saveUserSettings();
                } else if (choice == 2 && (ok || dx)) changeSort(dx ? dx : 1);
                else if (ok) {
                    options = false;
                    if (choice == 0) showDiffModal = true;
                    else if (choice == 3) {
                        fretboardTheme = pickRandomHighwayIndex(fretboardTheme);
                        saveUserSettings();
                        banner(std::string("Highway  ") + g_highwaySkins[fretboardTheme].name);
                    } else if (choice == 5) markedSongs.clear();
                    else if (choice == 6 || removable(catalog[selectedSong])) {
                        options = true;
                        deleteKey = catalog[selectedSong].statKey();
                        confirm = 0;
                    } else banner("Built-in songs, shared folders and chapters are protected");
                }
            } else if (showDiffModal) {
                auto& se = catalog[selectedSong];
                selectedDiff = menu::wrap(selectedDiff + dy, 4);
                int step = (pressed & ORBIS_PAD_BUTTON_TRIANGLE) ? -1 :
                           (pressed & ORBIS_PAD_BUTTON_SQUARE) ? 1 : dx;
                selectedChapterIdx = se.isChapterEntry ? 0 :
                    menu::wrap(selectedChapterIdx + step, 1 + (int)se.chapters.size());
                if (back) showDiffModal = false;
                else if (ok) {
                    const double start = selectedChapterIdx ? se.chapters[selectedChapterIdx - 1].time : 0.0;
                    recordSongPlayed(se);
                    if (g_songSortMode != SORT_AZ) sortSongs();
                    showDiffModal = false;
                    selectedChapterIdx = pauseSectionCursor = cachedSectionIdx = 0;
                    startSongSession(catalog[selectedSong], selectedDiff, start, chart, g);
                    flip();
                    continue;
                }
            } else if (back) {
                if (jump) jump = false;
                else {
                    g_appState.store(STATE_MAIN_MENU);
                    flip();
                    continue;
                }
            } else if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                jump = false;
                refreshSongs();
                banner("Rescanned library  /  " + std::to_string(catalog.size()) + " tracks");
            } else if (pressed & (ORBIS_PAD_BUTTON_R2 | ORBIS_PAD_BUTTON_TOUCH_PAD)) {
                changeSort(1);
            } else if (total) {
                const auto& se = catalog[selectedSong];
                const int prev = selectedSong;
                const int letter = (pressed & ORBIS_PAD_BUTTON_L1) ? -1 :
                                   (pressed & ORBIS_PAD_BUTTON_R1) ? 1 : jump ? dy : 0;
                if (letter) {
                    int first[NUM_ALPHA_BUCKETS] = {};
                    for (int i = total - 1; i >= 0; --i) first[getSongAlphaBucket(catalog[i])] = i + 1;
                    int group = getSongAlphaBucket(se);
                    do group = menu::wrap(group + letter, NUM_ALPHA_BUCKETS); while (!first[group]);
                    selectedSong = first[group] - 1;
                } else if (jump) {
                    if (ok || dx > 0) jump = false;
                } else if (more) {
                    choice = 0;
                    options = true;
                } else if (ok) showDiffModal = true;
                else if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    if (!removable(se)) banner("Built-in songs, shared folders and chapters are protected");
                    else if (!markedSongs.erase(se.iniPath())) markedSongs.insert(se.iniPath());
                } else if (dy) {
                    const auto input = g_input.snapshot();
                    const bool strum = input.guitars || input.special || input.usingUsb;
                    selectedSong = g_songBrowserStyle && !strum ? menu::gridStep(selectedSong, dy, total)
                                                               : menu::wrap(selectedSong + dy, total);
                } else if (dx < 0 && (!g_songBrowserStyle || selectedSong % 4 == 0)) jump = true;
                else if (dx) selectedSong = std::min(total - 1, selectedSong + dx * (g_songBrowserStyle ? 1 : 8));
                if (prev != selectedSong) selectedChapterIdx = 0;
            }

            stage::Library b{};
            b.total = (int)catalog.size();
            b.index = selectedSong;
            b.grid = g_songBrowserStyle;
            b.jump = jump;
            b.marked = (int)markedSongs.size();
            b.sort = g_songSortMode;
            const int page = b.grid ? 12 : 8;
            b.first = selectedSong / page * page;
            auto fill = [&](stage::Song& song, const SongEntry& se) {
                song.name = se.title;
                song.artist = se.artist;
                song.length = se.lengthStr;
                song.score = se.bestScore;
                song.fc = se.isFullCombo;
                song.marked = !se.isChapterEntry && markedSongs.count(se.iniPath());
                if (const auto* art = getOrLoadTileAlbumArt(se.albumArtPath)) {
                    song.cover = art->pixels;
                    song.size = TILE_ART_SZ;
                }
            };
            if (b.total) {
                b.group = getSongAlphaBucket(catalog[selectedSong]);
                for (const auto& se : catalog) ++b.buckets[getSongAlphaBucket(se)];
                fill(b.pick, catalog[selectedSong]);
                for (int i = 0; i < page && b.first + i < b.total; ++i) fill(b.list[i], catalog[b.first + i]);
            }
            backdrop();
            ui.library(b);
            if (!deleteKey.empty()) {
                std::string target = choice == 6 ? std::to_string(b.marked) + " marked songs" : b.pick.name;
                ui.dialog("Delete from storage?", target, {"Cancel", "Delete permanently"}, confirm, true,
                          "Entire song folders will be removed. This cannot be undone.");
            } else if (options) {
                std::vector<std::string> items = {"Play", b.grid ? "Layout  /  Grid" : "Layout  /  List",
                    std::string("Sort  /  ") + stage::sorting[b.sort], "Random highway", "Delete song"};
                if (b.marked) {
                    items.push_back("Clear marks");
                    items.push_back("Delete marked  /  " + std::to_string(b.marked));
                }
                ui.dialog("Song options", b.pick.name, items, choice);
            } else if (showDiffModal) {
                const auto& se = catalog[selectedSong];
                std::string note = g_tapMode.load() ? "L2  All Taps on" : "L2  All Taps off";
                if (!se.isChapterEntry && !se.chapters.empty()) {
                    note += "    Yellow / Blue   ";
                    note += selectedChapterIdx ? se.chapters[selectedChapterIdx - 1].name : "From start";
                }
                ui.dialog("Difficulty", b.pick.name, std::vector<std::string>(stage::difficulty,
                          stage::difficulty + 4), selectedDiff, false, note);
            } else if (scanBannerTimer > 0) {
                --scanBannerTimer;
                ui.toast(scanBannerText);
            }
            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 4: AUTHENTIC GUITAR HERO "GIG SUMMARY / SHOW RESULTS" SCREEN
        // ====================================================================
        if (state == STATE_RESULTS) {
            const int stickX = g_stickXDelta.exchange(0);
            const int stickY = g_stickYDelta.exchange(0);
            const bool prev = (pressed & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_LEFT)) || stickY < 0 || stickX < 0;
            const bool next = (pressed & (ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_RIGHT)) || stickY > 0 || stickX > 0;
            resultsCursor = menu::wrap(resultsCursor + int(next) - int(prev), 3);
            const bool accept = pressed & ORBIS_PAD_BUTTON_CROSS;
            if ((pressed & ORBIS_PAD_BUTTON_CIRCLE) || (accept && resultsCursor == 0)) {
                songOutroFrames = 0;
                ensureMenuBackdropVideoOpen(true);
                g_appState.store(STATE_TRACKLIST);
                flip();
                continue;
            }
            if ((pressed & ORBIS_PAD_BUTTON_SQUARE) || (accept && resultsCursor == 1)) {
                if (selectedSong >= 0 && selectedSong < int(catalog.size())) {
                    songOutroFrames = 0;
                    pauseSectionCursor = 0;
                    cachedSectionIdx = 0;
                    startSongSession(catalog[selectedSong], selectedDiff, 0.0, chart, g);
                    flip();
                    continue;
                }
            } else if (accept && resultsCursor == 2) {
                // Keep the completed run's difficulty separate from the next attempt.
                selectedDiff = menu::wrap(selectedDiff + 1, 4);
            }
            backdrop();
            ui.results(chart.title, chart.artist, g.difficulty, selectedDiff, resultsCursor,
                       {g.score, g.notesHit, g.misses, g.overstrums, g.maxCombo, g.getStarRating(),
                        g.timing.early, g.timing.late, g.timing.count, g.timing.median()});
            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 2 & 3: IN-GAME 1080P60 CLONE HERO STAGE & PAUSE MENU
        // ====================================================================
        if(state==STATE_PLAYING && g_extra.get(menu::FrameMeter))
            g_frameTimes.sample(sceKernelGetProcessTime());
        else g_frameTimes.previous=0;
        double now = songTime();
        double highwayDur = highway::travelTime(selectedDiff, g_scrollPercent);
        int held = g_held.load();
        float whammyAmt = g_whammyAmount.load();

        if (state == STATE_PLAYING) {
            if (pressed & ORBIS_PAD_BUTTON_OPTIONS) {
                quick=false;
                pauseSectionCursor=int(cachedSectionIdx);
                g_stickYDelta.store(0);
                g_stickXDelta.store(0);
                pauseCursor = 0;
                g.clearInput();
                g.feedback.clear();
                g_guitarDip.store(false);
                g_missRequest.store(0);
                g_powerUntil=-10;
                g_appState.store(STATE_PAUSED);
                state = STATE_PAUSED;
            } else {
                // R1 Skip Intro / Long Wait (> 2.5s to next note)
                if (pressed & ORBIS_PAD_BUTTON_R1) {
                    for (size_t i = g.first; i < chart.notes.size(); i++) {
                        if (!chart.notes[i].hit && !chart.notes[i].missed && chart.notes[i].time > now) {
                            if (chart.notes[i].time - now > 2.5) {
                                double targetSec = std::max(0.0, chart.notes[i].time - 1.8);
                                g_tail.store(g_head.load());
                                g.seekTo(targetSec);
                                requestSeekSec(targetSec);
                                cachedSectionIdx = 0;
                            }
                            break;
                        }
                    }
                }
                // Tilt works even with a remapped activation button. Buffer a
                // near-simultaneous lift and phrase completion for 180 ms.
                const bool lift=g_tiltPulse.exchange(false);
                if (!g.spActive && (lift || (pressed & g_laneMasks[5].load())))
                    g_powerUntil=now+.180;

                // Bot Autoplay: If enabled, automatically strum/tap notes when they cross the hit line!
                if (g_botAutoplay.load()) {
                    for (size_t ni = g.first; ni < chart.notes.size(); ni++) {
                        Note& n = chart.notes[ni];
                        if (n.hit || n.missed) continue;
                        double diff = n.time - now;
                        if (diff > 0) break;
                        g.registerHit(n, ni, now);
                    }
                    if (g.starPower >= 50.0f) {
                        g.activateStarPower(now);
                    }
                }
                // Note: Mid-gameplay Tap/Strum swap and Audio Sync latency adjustments
                // are now exclusively managed in the Pause Menu and Settings screen per user specifications.

                uint32_t t = g_tail.load();
                const uint32_t end = g_head.load();
                while (t != end) {
                    const Ev e = g_ring[t % 256];
                    if (e.t > now) { held = g.previousHeld; break; }
                    held = e.held;
                    if (!g_botAutoplay.load()) g.judge(e.t, held, e.stroke, g_tapMode.load(),e.normal,e.solo);
                    t++;
                }
                g_tail.store(t);
                g.update(now, held, g_tapMode.load(), whammyAmt);
                if (now<=g_powerUntil && g.starPower>=50) {
                    g.activateStarPower(now);
                    g_powerUntil=-10;
                }
                int cue=g_lamp.update(g.starPower,g.spActive,now);
                if (cue) g_powerCue.store(cue);

                auto action = miss::dispatch(g.feedback, now, g_missMode, g_missVolume, g_guitarIndex >= 0);
                if (action.volume) g_missRequest.store(action.volume);
                g_guitarDip.store(action.dip);

                double lastNoteEnd = chart.notes.empty() ? 180.0 : (chart.notes.back().time + chart.notes.back().sustain + 1.8);
                double streamEnd = (double)g_totalFrames.load() / RATE + 0.5;
                if (now > std::min(lastNoteEnd, streamEnd)) {
                    g_guitarDip.store(false);
                    if (songOutroFrames == 0) {
                        // Trigger stadium crowd cheer & applause on song completion!
                        g_cheerTriggerSeq.fetch_add(1);
                        resultsCursor = 0;
                        // Measure and record highest score, Gold Stars (1..7), highest note streak, and accuracy!
                        if (!catalog.empty() && selectedSong >= 0 && selectedSong < (int)catalog.size()) {
                            int totalJudged = g.notesHit + g.misses;
                            int pct = (totalJudged > 0) ? (g.notesHit * 100) / totalJudged : 100;
                            bool isFC = (totalJudged > 0 && g.misses == 0 && g.overstrums == 0);
                            int earnedStars = g.getStarRating();
                            recordSongCompletionStats(catalog[selectedSong], g.score, earnedStars, g.maxCombo, pct, isFC);
                        }
                    }
                    songOutroFrames++;
                    // Celebrate on stage with crowd cheering for ~2.6 seconds (156 frames) or skip with X
                    if (songOutroFrames >= 156 || (pressed & ORBIS_PAD_BUTTON_CROSS)) {
                        songOutroFrames = 0;
                        ensureMenuBackdropVideoOpen(true);
                        g_appState.store(STATE_RESULTS);
                        flip();
                        continue;
                    }
                } else {
                    songOutroFrames = 0;
                }
            }
        } else if (state == STATE_PAUSED) {
            const int stickY = g_stickYDelta.exchange(0);
            const int stickX = g_stickXDelta.exchange(0);
            const bool up = (pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0;
            const bool down = (pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0;
            const bool left = (pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_TRIANGLE)) || stickX < 0;
            const bool right = (pressed & (ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_SQUARE)) || stickX > 0;
            const int dx = int(right) - int(left);
            const int dy = int(down) - int(up);
            const bool accept = pressed & ORBIS_PAD_BUTTON_CROSS;
            const bool back = pressed & ORBIS_PAD_BUTTON_CIRCLE;
            auto resume = [&]() {
                quick = false;
                g_tail.store(g_head.load());
                g_tiltPulse.store(false);
                g_appState.store(STATE_PLAYING);
                state = STATE_PLAYING;
            };
            if ((pressed & ORBIS_PAD_BUTTON_OPTIONS) || (back && !quick)) {
                resume();
            } else if (back) {
                quick = false;
            } else if (quick) {
                quickCursor = menu::wrap(quickCursor + dy, 9);
                if (dx || accept) {
                    binding::change(stage::Screen::quick[quickCursor], dx ? dx : 1);
                    applyTiming(g, selectedDiff);
                }
            } else {
                pauseCursor = menu::wrap(pauseCursor + dy, 9);
                const bool adjustable = pauseCursor >= 2 && pauseCursor <= 6 &&
                                        (pauseCursor != 5 || !chart.sections.empty());
                if (!adjustable && (pressed & ORBIS_PAD_BUTTON_SQUARE) && g_extra.get(menu::StageVideo)) {
                    g_mp4Player.switchRandomBackdropFromPool();
                } else if (accept && pauseCursor == 0) {
                    resume();
                } else if ((accept && pauseCursor == 1) || ((dx || accept) && pauseCursor == 2)) {
                    if (selectedSong >= 0 && selectedSong < int(catalog.size())) {
                        const bool changeDiff = pauseCursor == 2;
                        if (changeDiff) selectedDiff = menu::wrap(selectedDiff + (dx ? dx : 1), 4);
                        const double start = changeDiff ? std::max(0.0, now - 1.5) : 0.0;
                        songOutroFrames = 0;
                        pauseSectionCursor = 0;
                        cachedSectionIdx = 0;
                        startSongSession(catalog[selectedSong], selectedDiff, start, chart, g);
                        flip();
                        continue;
                    }
                } else if ((dx || accept) && pauseCursor == 3) {
                    binding::change(menu::AllTaps, 1);
                } else if ((dx || accept) && pauseCursor == 4) {
                    binding::change(menu::Offset, dx, accept);
                } else if (pauseCursor == 5 && !chart.sections.empty()) {
                    pauseSectionCursor = menu::wrap(pauseSectionCursor + dx, int(chart.sections.size()));
                    if (accept) {
                        const double target = std::max(0.0, chart.sections[pauseSectionCursor].time - 1.5);
                        g.seekTo(target);
                        requestSeekSec(target);
                        cachedSectionIdx = 0;
                        songOutroFrames = 0;
                        resume();
                        flip();
                        continue;
                    }
                } else if ((dx || accept) && pauseCursor == 6) {
                    binding::change(menu::Bot, 1);
                } else if (accept && pauseCursor == 7) {
                    quick = true;
                    quickCursor = 0;
                } else if (accept && pauseCursor == 8) {
                    songOutroFrames = 0;
                    g_guitarDip.store(false);
                    ensureMenuBackdropVideoOpen(true);
                    g_appState.store(STATE_TRACKLIST);
                    flip();
                    continue;
                }
            }
        }

        // ====================================================================
        // 1. DIRECT MP4 VIDEO STREAM OR PRE-BAKED 1080P CONCERT STAGE RESTORE
        // ====================================================================
        const double visual=syncgame::visualTime(now,g_extra.get(menu::Advance));
        bool overstrumFlash = (now - g.lastOverstrumTime) >= 0.0 && (now - g.lastOverstrumTime) < 0.12;
        int stageVariant = overstrumFlash ? 2 : (g.spActive ? 1 : 0);

        if(g_extra.get(menu::StageVideo)){
            const uint32_t* video = g_mp4Player.stageFrame(visual);
            highway::composeStage(fb, g_stageCacheFb[stageVariant], video ? video : g_stageBackdrop,
                                  W, H, g_opaqueDeck, g_cachedFade);
        }else memcpy(fb,g_stageCacheFb[stageVariant],W*H*sizeof(uint32_t));

        // O(1) Cached Current Song Section Header in Bottom-Right Corner (x = 1468, y = 1012, w = 424, h = 48)
        // Leaves the entire 1920px top of the screen 100% open for centered high-definition synced lyrics!
        const char* secLabel = chart.title.c_str();
        if (!chart.sections.empty()) {
            if (cachedSectionIdx >= chart.sections.size()) cachedSectionIdx = 0;
            while (cachedSectionIdx > 0 && chart.sections[cachedSectionIdx].time > now + 0.5) {
                cachedSectionIdx--;
            }
            while (cachedSectionIdx + 1 < chart.sections.size() && chart.sections[cachedSectionIdx + 1].time <= now + 0.5) {
                cachedSectionIdx++;
            }
            if (chart.sections[cachedSectionIdx].time <= now + 0.5) {
                secLabel = chart.sections[cachedSectionIdx].name.c_str();
            }
        }
        if (state != STATE_PAUSED) {
            drawLiquidGlassBox(fb, 1468, 1012, 424, 48, 12, C(8, 14, 26), g_themeTrimPrimary, 210, 2);
            fillEllipseAA(fb, 1490.0f, 1036.0f, 6.0f, 6.0f, C(56, 189, 248), 255);
            drawTextHD(fb, 1508, 1022, secLabel, C(253, 224, 71), false, 370);

        }

        // ====================================================================
        // 2. SYNCHRONIZED MEASURE LINES & HELD GUITAR STRING GLOW
        // ====================================================================
        static HighwayFade fade;
        fade.begin(fb, g_cachedFade);
        highway::beats(chart, visual - .35 * highwayDur, visual + highwayDur, [&](double bt, int bIdx) {
            double fp = highway::project(bt - visual, highwayDur);
            int curW = int(highway::width(fp));
            int curX0 = (W - curW) / 2;
            int curY = int(highway::y(fp) + .5f);
            if (curY >= H) return;
            if (bIdx % 8 == 0) {
                hlineAlpha(fb, curX0, curX0 + curW, curY, 3, C(210, 218, 230), 140);
            } else if (bIdx % 2 == 0) {
                hlineAlpha(fb, curX0, curX0 + curW, curY, 2, C(148, 163, 184), 85);
            } else {
                hlineAlpha(fb, curX0, curX0 + curW, curY, 1, C(100, 116, 139), 45);
            }
        });

        // Highlight only held guitar strings (unpressed strings are already in g_stageCacheFb)
        if (held != 0) {
            for (int y = HORIZON_Y; y < H; y++) {
                double p = (double)(y - HORIZON_Y) / (double)(HIT_Y - HORIZON_Y);
                uint32_t* row = fb + (size_t)y * W;
                for (int l = 0; l < 5; l++) {
                    if ((held >> l) & 1) {
                        int sx = int(W * .5f + highway::offset(l, p) + .5f);
                        row[sx] = bright[l];
                        if (p > 0.45 && sx + 1 < W) row[sx + 1] = bright[l];
                    }
                }
            }
        }

        // ====================================================================
        // 3. PERSPECTIVE SUSTAIN TAILS, 3D FRET RECEPTORS, 3D NOTE GEMS & FLAMES
        // ====================================================================
        int hitX0 = (W - BOT_W) / 2;
        float hitLaneW = (float)BOT_W / 5.0f;

        // Horizontal Brushed-Chrome Strikeline Crossbar connecting all 5 receptors at the back (matches gems_2c24bf1c.jpg)
        int barY = HIT_Y - 14;
        hline(fb, hitX0 + 8, hitX0 + BOT_W - 8, barY - 3, 2, C(24, 30, 42));
        hline(fb, hitX0 + 8, hitX0 + BOT_W - 8, barY - 1, 2, C(226, 232, 240));
        hline(fb, hitX0 + 8, hitX0 + BOT_W - 8, barY + 1, 2, C(120, 132, 148));
        hline(fb, hitX0 + 8, hitX0 + BOT_W - 8, barY + 3, 2, C(16, 20, 28));

        // Pass A: Sustain Ribbons (with Whammy Sinusoidal Wiggle, Wide Fretboard Illumination & Plasma Core)
        bool activeSustainLane[5] = {false, false, false, false, false};
        for (size_t i = g.first; i < chart.notes.size(); i++) {
            const Note& n = chart.notes[i];
            double dt = n.time - visual;
            if (dt > highwayDur + 0.05) break;
            if (n.sustain <= 0.0) continue;
            if (visual > n.time + n.sustain + .35 * highwayDur) continue;

            double startP = n.hit ? 1.0 : highway::project(dt, highwayDur);
            double endP = highway::project(dt + n.sustain, highwayDur);
            if (startP <= endP) continue;

            int y1 = std::min(H, int(highway::y(startP) + .5f));
            int y2 = std::max(HORIZON_Y, int(highway::y(endP) + .5f));
            if (n.mask & 32) {
                bool dead = n.missed || (n.hit && !n.sustainActive);
                uint32_t color = dead ? C(70, 72, 90) : g.spActive ? C(55, 190, 244) : C(179, 98, 245);
                for (int y = y2; y < y1; ++y) {
                    int radius = int(.43f * (TOP_W + (y - HORIZON_Y) * highway::slope));
                    hlineAlpha(fb, W/2 - radius, W/2 + radius, y, 1, color, dead ? 50 : 105);
                    for (int side : {-1, 1}) {
                        int x = W/2 + side * radius;
                        hline(fb, x - 2, x + 2, y, 1, color);
                    }
                }
                continue;
            }

            for (int l = 0; l < 5; l++) {
                if (!(n.mask & (1 << l))) continue;
                bool deadTail = n.missed || (n.hit && !n.sustainActive);
                bool activelyHeldTail = n.hit && n.sustainActive && !n.missed && (now >= n.time) && (now <= n.time + n.sustain + 0.05);
                if (activelyHeldTail) activeSustainLane[l] = true;

                uint32_t tailOuter  = deadTail ? C(62, 66, 76) : ((g.spActive || n.isStarPower) ? C(14, 165, 233) : col[l]);
                uint32_t tailBright = (g.spActive || n.isStarPower) ? C(186, 248, 255) : bright[l];

                for (int sy = y2; sy < y1; sy++) {
                    double sp = (double)(sy - HORIZON_Y) / (double)(HIT_Y - HORIZON_Y);
                    float slw = highway::width(sp) / 5.0f;
                    int cx = int(W * .5f + highway::offset(l, sp) + .5f);

                    // Clone Hero / Guitar Hero Whammy Bar Sinusoidal Wiggle on Held Extended Notes (ONLY when whammy is deflected!)
                    if (activelyHeldTail && whammyAmt > 0.02f) {
                        float distFromReceptor = std::clamp(1.0f - (float)sp, 0.0f, 1.0f);
                        float pinEnv = fastSin(distFromReceptor * 3.14159265f * 0.85f);
                        float vibRate = 34.0f + whammyAmt * 24.0f;
                        float wiggleWave = fastSin((float)sy * 0.072f - (float)now * vibRate);
                        float whammyAmpPx = (whammyAmt * 0.30f) * slw * pinEnv;
                        cx += (int)(wiggleWave * whammyAmpPx);
                    }

                    float widthScale = activelyHeldTail ? (0.225f + whammyAmt * 0.065f) : 0.145f;
                    int halfW = std::max(4, (int)(slw * widthScale));
                    int coreW = std::max(2, activelyHeldTail ? (int)(halfW * 0.62f) : (int)(halfW * 0.38f));

                    // Rounded tip tapering at the top end of the sustain tail (y2..y2+10)
                    if (sy - y2 < 10) {
                        float tipScale = (float)std::sqrt((float)(sy - y2 + 1) / 10.0f);
                        halfW = std::max(2, (int)(halfW * tipScale));
                        coreW = std::max(1, (int)(coreW * tipScale));
                    }

                    uint32_t* row = fb + (size_t)sy * W;
                    if (deadTail) {
                        for (int px = std::max(0, cx - halfW); px < std::min(W, cx + halfW); px++) {
                            row[px] = lerpCol(row[px], tailOuter, 120);
                        }
                    } else if (activelyHeldTail) {
                        // Layer 1: Wide Real-Time Fretboard Illumination Pool around Held Extended Note
                        int glowW = std::max(halfW + 12, (int)(halfW * (3.1f + whammyAmt * 0.8f)));
                        float invGlowSpan = 1.0f / (float)std::max(1, glowW - halfW);
                        for (int px = std::max(0, cx - glowW); px < std::min(W, cx + glowW); px++) {
                            int dist = std::abs(px - cx);
                            if (dist >= halfW) {
                                float normG = (float)(glowW - dist) * invGlowSpan;
                                int a = (int)(normG * normG * 195.0f);
                                row[px] = lerpCol(row[px], tailBright, a);
                            }
                        }
                        // Layer 2: Dual-Harmonic Traveling Energy Wave along the Sustain Ribbon
                        float wave1 = fastSin((float)sy * 0.085f - (float)now * 44.0f);
                        float wave2 = fastCos((float)sy * 0.140f - (float)now * 68.0f);
                        float energy = 0.5f + 0.35f * wave1 + 0.15f * wave2;
                        uint32_t sheathCol = lerpCol(tailOuter, tailBright, 175 + (int)(energy * 80.0f));
                        float invHalfW = 1.0f / (float)std::max(1, halfW);
                        for (int px = std::max(0, cx - halfW); px < std::min(W, cx + halfW); px++) {
                            float edgeDist = (float)std::abs(px - cx) * invHalfW;
                            row[px] = lerpCol(sheathCol, C(255, 255, 255), (int)((1.0f - edgeDist) * 205.0f));
                        }
                        // Layer 3: Overdriven White-Hot Plasma Core Filament
                        for (int px = std::max(0, cx - coreW); px < std::min(W, cx + coreW); px++) {
                            row[px] = C(255, 255, 255);
                        }
                    } else {
                        // Approaching Sustain Note: Soft Fretboard Glow + Beveled Neon Ribbon + Bright White Filament
                        int glowW = std::max(halfW + 6, (int)(halfW * 1.85f));
                        for (int px = std::max(0, cx - glowW); px < std::min(W, cx + glowW); px++) {
                            int dist = std::abs(px - cx);
                            if (dist >= halfW) {
                                int a = ((glowW - dist) * 95) / std::max(1, glowW - halfW);
                                row[px] = lerpCol(row[px], tailOuter, a);
                            }
                        }
                        float invHalfW = 1.0f / (float)std::max(1, halfW);
                        for (int px = std::max(0, cx - halfW); px < std::min(W, cx + halfW); px++) {
                            float edgeDist = (float)std::abs(px - cx) * invHalfW;
                            row[px] = lerpCol(tailOuter, tailBright, (int)((1.0f - edgeDist) * 140.0f));
                        }
                        for (int px = std::max(0, cx - coreW); px < std::min(W, cx + coreW); px++) {
                            row[px] = C(255, 255, 255);
                        }
                    }
                }
            }
        }

        // Render the 5 3D Fret Receptors at HIT_Y (matches gems_2c24bf1c.jpg: unpressed dome, pressed 3D turret, or glowing sustain bowl)
        for (int l = 0; l < 5; l++) {
            float rxCenter = hitX0 + (l + 0.5f) * hitLaneW;
            bool isHeld = ((held >> l) & 1) != 0;
            bool laneEnabled = true; // authored lower difficulties can use all five lanes
            double flameAge = now - g.laneFlameTime[l];
            bool isSustainedOrHit = activeSustainLane[l] || (flameAge >= 0.0 && flameAge <= 0.18);
            float radX = hitLaneW * 0.465f;
            float radY = radX * 0.425f;
            drawCloneHeroReceptor(fb, rxCenter, (float)HIT_Y, radX, radY, col[l], bright[l], isHeld, laneEnabled, isSustainedOrHit);
        }

        // Draw far to near. Never enlarge a low-resolution sprite at the line.
        size_t stop = g.first;
        while (stop < chart.notes.size() && chart.notes[stop].time <= visual + highwayDur) ++stop;
        while (stop > g.first) {
            const Note& n = chart.notes[--stop];
            double p = highway::project(n.time - visual, highwayDur);
            if (highway::y(p) > H + 80) break;
            if (n.hit) continue;
            if (n.mask & 32) {
                int w = int(highway::width(p) + .5f);
                drawOpenNoteBar3D(fb, (W - w)/2, w, int(highway::y(p) + .5f),
                    double(w) / BOT_W, n.isStarPower || g.spActive, n.missed, n.isHopo, n.isTap);
            } else {
                for (int l = 0; l < 5; ++l) if (n.mask & (1 << l))
                    drawRoadGem(fb, l, p, col[l], n.isHopo, n.isTap, n.isStarPower || g.spActive, n.missed, g_gemSize);
            }
        }
        fade.finish(fb);

        // Hit feedback
        for (int l = 0; l < 5; l++) {
            float rxCenter = hitX0 + (l + 0.5f) * hitLaneW;
            if (activeSustainLane[l]) {
                drawSustainActiveFlare(fb, rxCenter, (float)HIT_Y, now, g.spActive, col[l], bright[l], whammyAmt);
            }
            double flameAge = now - g.laneFlameTime[l];
            if (highway::showFlame(g_hitFlames, flameAge)) {
                drawReceptorHitFlame(fb, rxCenter, (float)HIT_Y, flameAge, g.spActive, col[l], bright[l], now, l);
            }
        }

        // ====================================================================
        // Gameplay overlays and pause menu
        if (state != STATE_PAUSED) {
            if (g_extra.get(menu::Hud)) drawCloneHeroScoreBoxHUD(fb, g, chart, now);
            if (g_extra.get(menu::Hud) || g_lamp.state!=charge::Charging)
                ui.power(g.starPower,g_lamp,now,g_extra.get(menu::Motion));
            if (g_extra.get(menu::Lyrics)) g_lyrics.draw(fb, chart, visual);
            if (g_extra.get(menu::FrameMeter)){
                char times[100];
                const auto& m=g_frameTimes;
                snprintf(times,sizeof times,"AVG %.1f    MAX %.1f ms    >22 ms   %u",
                         m.lastAverage*.001,m.lastPeak*.001,m.longFrames);
                ui.box(64,168,508,58,stage::night);
                ui.label(83,197,times,stage::Small,stage::text,470);
            }

            if (songOutroFrames > 0) {
                const int bannerW = 720, bannerH = 144;
                const int bx = (W - bannerW) / 2, by = 316;
                drawLiquidGlassModal(fb, bx, by, bannerW, bannerH, C(253, 224, 71), g_themeTrimPrimary);
                const bool fc = g.notesHit > 0 && g.isFullCombo();
                drawTextHDCentered(fb, W / 2, by + 22, fc ? "FULL COMBO!" : "SONG COMPLETE",
                                   C(253, 224, 71), true, bannerW - 48);
                drawTextHDCentered(fb, W / 2, by + 90, "GREEN / X   RESULTS",
                                   g_themeTrimPrimary, false, bannerW - 48);
            } else {
                for (size_t i = g.first; i < chart.notes.size(); ++i) {
                    const auto& note = chart.notes[i];
                    if (note.hit || note.missed || note.time <= now) continue;
                    if (note.time - now > 3.0) {
                        drawLiquidGlassBox(fb, W / 2 - 245, 216, 490, 48, 16, C(12, 20, 38), g_themeTrimPrimary, 165, 2);
                        drawTextHDCentered(fb, W / 2, 226, "R1   SKIP TO NOTES", g_themeTrimPrimary, false, 450);
                    }
                    break;
                }
            }
        } else {
            std::string section = "No sections";
            if (!chart.sections.empty()) {
                pauseSectionCursor = menu::wrap(pauseSectionCursor, int(chart.sections.size()));
                const auto& s = chart.sections[pauseSectionCursor];
                section = formatTimeMMSS(s.time) + "  " + s.name;
            }
            stage::Display tune;
            if (quick) tune = binding::display(-1);
            ui.pause(chart.title, chart.artist, g.score, quick ? quickCursor : pauseCursor,
                     selectedDiff, g_tapMode.load(), g_botAutoplay.load(), section,
                     std::to_string(g_calibMs.load()) + " ms", quick ? &tune : nullptr, g_extra.get(menu::StageVideo));
        }

        flip();
    }
}
