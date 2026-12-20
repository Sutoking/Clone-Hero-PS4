// Host exercise for the same renderer and image/video compositor used by gameplay.
#include "../highway.h"
#include <cassert>
#include <cstdio>

static constexpr int W = 1920, H = 1080;
static uint32_t C(int r, int g, int b) { return 0xff000000u | (r<<16) | (g<<8) | b; }
static uint32_t lerpCol(uint32_t a, uint32_t b, int t) { return highway::mixLayer(a,b,t); }
static void blendPx(uint32_t* fb, int x, int y, uint32_t color, int a) {
    assert(x >= 0 && x < W && y >= 0 && y < H);
    fb[y*W+x] = lerpCol(fb[y*W+x], color, a);
}
#include "../road_gems.h"

int main() {
    using namespace highway;
    assert(gemScale(10) == .8f && gemScale(100) == 1 && gemScale(200) == 1.2f);
    assert(!showFlame(false,.10) && !showFlame(true,-.01));
    assert(showFlame(true,0) && showFlame(true,.21) && !showFlame(true,.211));
    assert(alpha(farY-1,0) == 0 && alpha(farY,0) == 256);
    assert(alpha(farY+75,150) == 128 && alpha(farY+150,180) == 256);
    std::vector<uint32_t> dst(W*H), layer(W*H), bg(W*H);
    for (bool star : {false,true}) {
        int prior = 0;
        for (int size : {80,100,120}) {
            std::fill(dst.begin(),dst.end(),0);
            drawRoadGem(dst.data(),2,1,C(220,90,0),false,false,star,false,size);
            int pixels = std::count_if(dst.begin(),dst.end(),[](uint32_t c) { return c != 0; });
            assert(dst[hit*W+W/2] && pixels > prior);
            prior = pixels;
        }
    }
    HighwayFade fade;
    const int topPixel = farY*W+W/2;
    const uint32_t white = C(255,255,255), black = C(0,0,0);
    for (int f : {0,25,100,150,500}) {
        std::fill(dst.begin(),dst.end(),black);
        fade.begin(dst.data(),f);
        for (int i=-1; i<=maxFade; ++i) dst[topPixel+i*W] = white;
        fade.finish(dst.data());
        for (int i=-1; i<=maxFade; ++i)
            assert(dst[topPixel+i*W] == lerpCol(black,white,alpha(farY+i,f)));
    }
    assert(surfaceAlpha(5,100) == 0 && surfaceAlpha(0,-5) == 0);
    assert(surfaceAlpha(20,110) == 256 && surfaceAlpha(2,50) == 128);
    const int center = hit*W+W/2, rail = center-bottom/2-1;
    for (uint32_t backdrop : {C(0,0,255),C(0,255,0)}) {
        std::fill(bg.begin(),bg.end(),backdrop);
        for (int skin : {0,5,20}) for (int pct : {0,50,100}) {
            const int a = surfaceAlpha(skin,pct);
            layer[rail] = white;
            layer[center] = mixLayer(0,C(255,0,0),a);
            layer[center+1] = mixLayer(layer[center],white,256);
            composeStage(dst.data(),layer.data(),bg.data(),W,H,a == 256,100);
            assert(dst[rail] == white && dst[center+1] == white);
            assert(dst[center-900] == backdrop && dst[topPixel] == backdrop);
            uint32_t expected = a == 0 ? backdrop : a == 256 ? C(255,0,0) :
                backdrop == C(0,0,255) ? C(128,0,127) : C(128,127,0);
            assert(dst[center] == expected);
        }
    }
    puts("PASS   gem size, 0–150 px fade, hit flames, transparent skin and deck over changing backdrops");
}
