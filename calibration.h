// SPDX-License-Identifier: GPL-3.0
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// All times are milliseconds on the game's unadjusted playback clock. No
// display timestamps or settings saved by a previous run enter the estimate.
namespace syncgame {
constexpr int beat=700, warmup=4, count=12, total=warmup+count;
constexpr int start[]={1200,1200+total*beat+3000};
constexpr int change=start[0]+total*beat;
constexpr int finish=start[1]+total*beat;
constexpr int radius=300, missing=10000;
struct Estimate {
    int ms=0, spread=0, kept=0;
    bool reliable=false;
};
inline int median(int* v,int n) {
    for(int i=1;i<n;i++)for(int j=i;j>0 && v[j]<v[j-1];--j)std::swap(v[j],v[j-1]);
    return (v[(n-1)/2]+v[n/2])/2;
}
struct Round {
    int delta[count]{};
    int hits=0;
    Round(){std::fill(delta,delta+count,missing);}
    void tap(int t) {
        if(t < -radius)return;
        int k=(t+beat/2)/beat-warmup;
        if(k<0||k>=count||delta[k]!=missing)return;
        int d=t-(k+warmup)*beat;
        if(std::abs(d)<=radius){delta[k]=d;++hits;}
    }
    Estimate estimate()const{
        Estimate e;
        if(!hits)return e;
        int v[count], n=0;
        for(int d:delta)if(d!=missing)v[n++]=d;
        int m=median(v,n);
        for(int i=0;i<n;i++)v[i]=std::abs(v[i]-m);
        e.spread=median(v,n);
        int limit=std::max(24,3*e.spread);
        int first[count],last[count],a=0,b=0;
        for(int i=0;i<count;i++){
            int d=delta[i];
            if(d==missing||std::abs(d-m)>limit)continue;
            v[e.kept++]=d;
            if(i<count/2)first[a++]=d;else last[b++]=d;
        }
        e.ms=median(v,e.kept);
        e.reliable=e.kept>=8 && a>=3 && b>=3 && std::abs(e.ms)<=250 &&
            e.spread<=35 && std::abs(median(first,a)-median(last,b))<=55;
        return e;
    }
};
struct Trial {
    Round rounds[2];
    int last=-1000;
    void strum(int clock){
        if(clock-last<95)return;
        last=clock;
        int r=clock>=change;
        rounds[r].tap(clock-start[r]);
    }
    bool valid()const{return rounds[0].estimate().reliable&&rounds[1].estimate().reliable;}
};
inline double visualTime(double judged, int advance) {return judged + advance*.001;}

// Click on the song mixer's exact sample grid. No allocation or UI thread
// timing in the mixer. The first four beats are identical, unscored count-in.
constexpr int rate=48000, tapLength=2400;
struct Click {
    int16_t pcm[tapLength]{};
    Click(){
        for(int i=0;i<tapLength;++i){
            double a=double(i)/tapLength;
            double phase=6.28318530718*1100*i/rate;
            pcm[i]=int16_t(13500*std::min(1.,i/42.)*std::pow(1-a,4)*
                           (std::sin(phase)+.25*std::sin(phase*2)));
        }
    }
    void fill(int16_t* out,int frames,int64_t pos)const{
        std::fill(out,out+2*frames,0);
        for(int i=0;i<total;++i){
            int64_t first=int64_t(start[0]+i*beat)*rate/1000-pos;
            if(first>=frames)break;
            if(first+tapLength<=0)continue;
            for(int f=std::max(0,int(first));f<std::min(frames,int(first)+tapLength);++f)
                out[2*f]=out[2*f+1]=pcm[f-int(first)];
        }
    }
};
}
