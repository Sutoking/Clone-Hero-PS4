// SPDX-License-Identifier: GPL-3.0
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <pthread.h>
#include <string>
#include "stb_image.h"

namespace covers {
constexpr int detail=352, tile=126;

// Integrate the source over each destination pixel, centred on a square crop.
// When enlarging use a one-pixel footprint for bilinear interpolation.
inline void resize(const uint8_t* rgb,int w,int h,uint32_t* dst,int n) {
    const int side=std::min(w,h), unit=2*n, radius=std::max(n,side);
    rgb+=3*((h-side)/2*w+(w-side)/2);
    for(int j=0;j<n;++j) {
        int cy=(2*j+1)*side;
        int top=std::max(0,cy-radius), bottom=std::min(side*unit,cy+radius);
        for(int i=0;i<n;++i) {
            int cx=(2*i+1)*side;
            int left=std::max(0,cx-radius), right=std::min(side*unit,cx+radius);
            uint64_t r=0,g=0,b=0;
            for(int y=top/unit;y*unit<bottom;++y) {
                int dy=std::min((y+1)*unit,bottom)-std::max(y*unit,top);
                for(int x=left/unit;x*unit<right;++x) {
                    int dx=std::min((x+1)*unit,right)-std::max(x*unit,left);
                    auto* p=rgb+3*(y*w+x);
                    unsigned weight=dx*dy;
                    r+=p[0]*weight; g+=p[1]*weight; b+=p[2]*weight;
                }
            }
            unsigned area=(right-left)*(bottom-top);
            auto mean=[area](uint64_t c){return uint32_t((c+area/2)/area);};
            *dst++=0xff000000u | (mean(r)<<16) | (mean(g)<<8) | mean(b);
        }
    }
}

// One decode produces both display sizes. Keep a complete 12-song page plus
// four recent selections. Only the render thread touches published entries.
struct Cache {
    struct Entry {
        std::string path;
        uint64_t used=0;
        bool valid=false;
        uint32_t large[detail*detail], small[tile*tile];
    };
    Entry slots[16]{}, next{};
    uint64_t tick=0;
    pthread_t worker{};
    pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t wake=PTHREAD_COND_INITIALIZER;
    bool running=false, pending=false, discard=false;
    enum State { Idle, Load, Done, Stop };
    std::atomic<State> state{Idle};

    void decode() {
        next.valid=false;
        int w,h,c;
        if(!stbi_info(next.path.c_str(),&w,&h,&c) || w<=0 || h<=0 ||
           int64_t(w)*h>16*1024*1024) return;
        auto* rgb=stbi_load(next.path.c_str(),&w,&h,&c,3);
        if(!rgb) return;
        if(w>0 && h>0 && int64_t(w)*h<=16*1024*1024) {
            resize(rgb,w,h,next.large,detail);
            resize(rgb,w,h,next.small,tile);
            next.valid=true;
        }
        stbi_image_free(rgb);
    }
    static void* run(void* arg) {
        auto& c=*static_cast<Cache*>(arg);
        pthread_mutex_lock(&c.mutex);
        for(;;) {
            while(c.state!=Load && c.state!=Stop) pthread_cond_wait(&c.wake,&c.mutex);
            if(c.state==Stop) break;
            pthread_mutex_unlock(&c.mutex);
            c.decode();
            pthread_mutex_lock(&c.mutex);
            if(c.state!=Stop) c.state=Done;
        }
        pthread_mutex_unlock(&c.mutex);
        return nullptr;
    }
    void signal(State value) {
        pthread_mutex_lock(&mutex);
        state=value;
        pthread_cond_signal(&wake);
        pthread_mutex_unlock(&mutex);
    }
    void finish() {
        if(running) {signal(Stop);pthread_join(worker,nullptr);}
        running=pending=false;
        state=Idle;
    }
    void clear() {
        for(auto& e:slots){e.path.clear();e.used=0;}
        discard=pending;
    }
    void beginFrame() {
        if(state!=Done) return;
        if(!discard) {
            Entry* victim=&slots[0];
            for(auto& e:slots) if(e.used<victim->used) victim=&e;
            *victim=next;
            victim->used=++tick;
        }
        discard=pending=false;
        state=Idle;
    }
    const uint32_t* get(const std::string& path,bool large) {
        if(path.empty()) return nullptr;
        for(auto& e:slots) if(e.path==path) {
            e.used=++tick;
            return e.valid?(large?e.large:e.small):nullptr;
        }
        if(!pending) {
            pending=true;
            next.path=path;
            if(!running) running=pthread_create(&worker,nullptr,run,this)==0;
            if(running) signal(Load);
            else {decode();state=Done;}
        }
        return nullptr;
    }
};
} // namespace covers
