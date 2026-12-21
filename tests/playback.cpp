// SPDX-License-Identifier: GPL-3.0
// Host replay with the same OpenH264 sources as the package. Replace only
// PS4 memory allocation and sleep. Run on a constant-rate song video.
#include <cassert>
#include <cctype>
#include <chrono>
#include <ctime>
#include <unistd.h>
extern "C" int sceKernelUsleep(unsigned int t){return usleep(t);}
int sceKernelAllocateDirectMemory(...){return -1;}
int sceKernelGetDirectMemorySize(){return 0;}
int sceKernelMapDirectMemory(...){return -1;}
#define STB_IMAGE_IMPLEMENTATION
#include "../stb_image.h"
#define HAVE_OPENH264
#include "../mp4_player.h"

static uint64_t digest(const uint32_t* p) {
    uint64_t hash=0;
    for(int i=0;i<1920*1080;i+=53) hash=hash*65599+p[i];
    return hash;
}
static Mp4VideoPlayer player;
int main(int argc,char** argv) {
    assert(argc==2);
    auto& p=player;
    assert(p.open(argv[1]) && p.isH264Stream && p.threadRunning);
    int n=p.frameOffsets.size();
    assert(n>100 && p.outputIdx==0);
    auto wait=[&](int want) {
        for(int i=0;i<10000 && p.decodedFrameIdx!=want;++i) usleep(1000);
        if(p.decodedFrameIdx!=want) fprintf(stderr,"Wanted %d, got %d\n",want,p.decodedFrameIdx.load());
        assert(p.decodedFrameIdx==want);
    };
    auto* pinned=p.stageFrame(0);
    uint64_t first=digest(pinned);
    for(int want:{1,6,42,93,n/2,n/2+23,n/4,3,n-1,0}) {
        p.targetFrameIdx=want;
        wait(want);
        assert(digest(pinned)==first);
    }
    assert(digest(p.stageFrame(0))==first);
    puts("PASS   worker catch-up, section seeks, loop and pinned frame");
    p.close();
    assert(p.open(argv[1]));
    // Hold the worker at zero while driving the decoder directly.
    auto start=std::chrono::steady_clock::now();
    for(int i=1;i<n+8;++i) {
        bool ok=p.decodeNextH264DisplayFrameToBuffer(p.frameBuf[1]);
        if(!ok || p.outputIdx!=i%n)
            fprintf(stderr,"Frame %d failed, got %d at packet %d\n",i,p.outputIdx,p.h264NextPacketIdx);
        assert(ok && p.outputIdx==i%n);
        if(i==n) assert(digest(p.frameBuf[1])==first);
    }
    printf("PASS   %d x %d, %d frames in order plus 8 after loop (%.2fs host time)\n",
           p.width,p.height,n,std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count());
    p.close();
}
