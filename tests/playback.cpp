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
    auto has=[&](int64_t index){
        pthread_mutex_lock(&p.displayLock);
        bool found=std::find(p.stamps,p.stamps+p.slots,index)!=p.stamps+p.slots;
        pthread_mutex_unlock(&p.displayLock);
        return found;
    };
    auto wait=[&](int64_t index) {
        for(int i=0;i<10000 && !has(index);++i) usleep(1000);
        if(!has(index)) fprintf(stderr,"Missing frame %lld\n",(long long)index);
        assert(has(index));
    };
    auto stamp=[&](){
        pthread_mutex_lock(&p.displayLock);
        int64_t val=p.pinned<0?-1:p.stamps[p.pinned];
        pthread_mutex_unlock(&p.displayLock);
        return val;
    };
    auto* pinned=p.stageFrame(0);
    uint64_t first=digest(pinned);
    wait(p.ahead);
    assert(stamp()==0 && digest(pinned)==first);
    // A stall of four video frames must not require another decode to resume.
    for(int i=0;i<=p.ahead;++i){
        assert(p.stageFrame((i+.1)/p.fps) && stamp()==i);
        assert(p.stageFrame((i+.9)/p.fps) && stamp()==i);
    }
    for(int want:{6,42,93,n/2,n/2+23,n/4,3,n-1,n,n+8,0}) {
        p.stageFrame(want/p.fps);
        wait(want);
        auto* current=p.stageFrame(want/p.fps);
        assert(current && stamp()==want);
        auto hash=digest(current);
        wait(want+p.ahead);
        assert(stamp()==want && digest(current)==hash);
        if(want==n || !want)assert(hash==first);
    }
    p.songSpecific=true;
    p.stageFrame(p.durationSec+1,p.durationSec+2);
    wait(n-1);
    assert(p.stageFrame(p.durationSec+1,p.durationSec+2) && stamp()==n-1);
    puts("PASS   four-frame prefetch, catch-up, section seeks, pinned frames, loop and song outro");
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
