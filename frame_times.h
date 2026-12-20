// SPDX-License-Identifier: GPL-3.0
#pragma once
#include <stdint.h>
struct FrameTimes {
    uint64_t previous=0;
    unsigned frames=0, sum=0, high=0, lastAverage=0, lastPeak=0, longFrames=0;
    void sample(uint64_t now){
        if(previous && now>previous){
            unsigned dt=unsigned(now-previous);
            if(dt>22000)++longFrames;
            if(dt>high)high=dt;
            sum+=dt;
            ++frames;
            if(sum>=1000000){
                lastAverage=sum/frames;
                lastPeak=high;
                sum=high=frames=0;
            }
        }
        previous=now;
    }
};
