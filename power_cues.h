// SPDX-License-Identifier: GPL-3.0
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace charge {
enum State { Charging, Ready, Full, Active };
inline State status(double energy,bool active){
    return active?Active:energy>=100?Full:energy>=50?Ready:Charging;
}
struct Indicator {
    State state=Charging;
    double since=-20;
    // Thresholds are evaluated against real charge, never a smoothed gauge.
    int update(double energy,bool active,double now){
        State next=status(energy,active);
        if(next==state)return 0;
        state=next;
        since=now;
        return next==Ready || next==Full ? int(next):0;
    }
};
// Two rising harmonics for ready, a higher resolving third for full. Render
// once before starting the audio thread, then mix with a short release.
struct Chimes {
    static constexpr int length=18432, spacing=4464;
    int16_t voices[2][length]{};
    int which=0,pos=length,level=0;
    void bake(){
        constexpr double hz[]={659.255,987.767,1318.51};
        for(int k=0;k<2;k++)for(int i=0;i<length;++i){
            double v=0;
            for(int j=0;j<k+2;++j){
                double t=(i-j*spacing)/48000.;
                if(t<=0 || t>=.19)continue;
                double p=6.28318530718*hz[j]*t;
                double env=std::min(t/.004,1.)*std::pow(1-t/.19,2);
                v+=env*(std::sin(p)+.24*std::sin(2*p)+.10*std::sin(3*p));
            }
            voices[k][i]=int16_t(v*9200);
        }
    }
    void start(int id,int vol){
        which=id==Full;level=std::clamp(vol,0,100);
        pos=level?0:length;
    }
    bool active()const{return pos<length;}
    void mix(int16_t* out,int frames){
        for(int i=0;i<frames && pos<length;++i,++pos){
            int v=voices[which][pos]*level/100;
            for(int c=2*i;c<2*i+2;++c)out[c]=int16_t(std::clamp(out[c]+v,-32768,32767));
        }
    }
};
}
