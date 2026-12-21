// SPDX-License-Identifier: GPL-3.0
#include <cassert>
#include <cstdio>
#include <unistd.h>
#define STB_IMAGE_IMPLEMENTATION
#include "../cover_cache.h"
#include "../stream_video.h"

static covers::Cache cache;
static stream_video::Converter converter;

static void packets() {
    std::vector<uint8_t> tmp;
    const uint8_t* out;
    int bytes;
    for(unsigned length : {1u,2u,3u,4u}) for(unsigned n : {1u,255u,256u,279u,511u,512u,900u}) {
        if(n>255 && length==1) continue;
        std::vector<uint8_t> packet(n+2*length+32,0);
        for(unsigned i=0;i<length;i++) packet[i]=uint8_t(n>>(8*(length-1-i)));
        packet[length]=0x65;
        packet[n+2*length-1]=1;
        packet[n+2*length]=0x41;
        assert(stream_video::prepare(packet.data(),n+2*length+1,length,tmp,out,bytes));
        assert(bytes==int(n+15) && out[3]==1 && out[4]==0x65 && out[n+7]==1 && out[n+8]==0x41);
    }
    uint8_t broken[32]={0,0,1,23,0x65};
    assert(!stream_video::prepare(broken,5,4,tmp,out,bytes));
    assert(!out && !bytes);
    assert(stream_video::prepare(broken,5,0,tmp,out,bytes));
    uint8_t zero[32]{};
    assert(!stream_video::prepare(zero,4,4,tmp,out,bytes));
    puts("PASS   MP4 length prefixes including 279, multiple NALs, malformed and Annex B packets");
}

static void frames() {
    std::vector<uint32_t> dst(1920*1080);
    for(auto size : {std::pair<int,int>{1920,1080},{1280,720},{640,480},{3840,2160}}) {
        int w=size.first,h=size.second;
        std::vector<uint8_t> y(w*h,235),uv(w*h/4,128);
        std::fill_n(y.data(),w*h/2,16);
        assert(converter.convert(y.data(),uv.data(),uv.data(),w,h,w,w/2,dst.data(),true,false));
        assert(dst[960]==0xff000000 && dst[1079*1920+960]==0xffffffff);
        if(w==640) assert(dst.back()==0xff000000);
        else assert(dst.back()==0xffffffff);
        assert(!converter.convert(y.data(),uv.data(),uv.data(),w,h,w-1,w/2,dst.data(),true,false));
    }
    uint8_t y[8]={63,63,63,63,63,63,63,63}, u[4]={102,102,102,102}, v[4]={240,240,240,240};
    stream_video::Converter::rgb(y,u,v,dst.data(),8,true,false);
    // Q6 rounding can differ from the BT.709 reference by one code value.
    for(int i=0;i<8;++i) {
        assert((dst[i]>>16)>=0xfffe && ((dst[i]>>8)&255)<=1 && (dst[i]&255)<=1);
    }
    puts("PASS   limited-range HD conversion, native and scaled 1080p, aspect ratio and bounds");
}

static void coversTest() {
    char path[]="/tmp/quickplay-XXXXXX";
    int fd=mkstemp(path);
    FILE* f=fdopen(fd,"wb");
    assert(f);
    // Center crop removes a border on both sides. One-pixel stripes should
    // survive at display size and average toward gray for the small tile.
    fprintf(f,"P6\n356 352\n255\n");
    for(int j=0;j<352;j++) for(int i=-2;i<354;i++) {
        int c=i>=0 && i<352 && (i&1)?255:0;
        for(int k=0;k<3;++k) fputc(c,f);
    }
    fclose(f);
    auto load=[&](){
        for(int i=0;i<3000 && !cache.get(path,true);i++){
            usleep(1000);
            cache.beginFrame();
        }
        auto* big=cache.get(path,true);
        auto* tile=cache.get(path,false);
        assert(big && tile && big!=tile);
        for(int j=0;j<352*352;j++) assert(big[j]==((j&1)?0xffffffff:0xff000000));
        for(int j=0;j<126*126;j++) assert((tile[j]&255)>64 && (tile[j]&255)<192);
    };
    load();
    cache.clear();
    load();
    cache.clear();
    cache.get(path,false);
    cache.clear();
    load();
    cache.finish();
    unlink(path);
    puts("PASS   Quickplay original artwork, 352px detail, 126px filtered tiles and live rescan");
}
int main() {packets();frames();coversTest();}
