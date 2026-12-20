#include "../calibration.h"
#include "../power_cues.h"
#include <cassert>
#include <cstdio>
using namespace syncgame;
int main(){
    for(int a:{-213,-60,0,75,222})for(int v:{-90,0,25,114}){
        Trial test;
        for(int r=0;r<2;r++)for(int i=0;i<total;i++){
            if(i==8)continue;
            int t=start[r]+i*beat+(i==7?275:(r?v:a))+i%5-2;
            test.strum(t);
            test.strum(t+20);
        }
        assert(test.valid());
        Estimate A=test.rounds[0].estimate(),V=test.rounds[1].estimate();
        assert(A.kept==10&&V.kept==10&&std::abs(A.ms-a)<=2&&std::abs(V.ms-v)<=2);
        // A player whose sight-to-strum delay is V now presses on audio A.
        assert(std::abs(visualTime(2.-v*.001,V.ms)-2.)<.003);
    }
    puts("PASS   sync game independent signed offsets, miss, double tap, outlier and sight alignment");
    for(int k=0;k<5;k++){
        Trial t;
        for(int i=0;i<total;i++){
            int time=start[0]+i*beat;
            if(k==0 && i>=warmup+7)continue;
            int d=k==1?260:k==2?((i%2)?-120:120):k==3?(i<10?-30:30):k==4?330:0;
            t.strum(time+d);
        }
        assert(!t.rounds[0].estimate().reliable && !t.valid());
    }
    puts("PASS   insufficient, out-of-range, unstable, drifting and off-grid rounds reject changes");
    Click c; int16_t buf[1024]; int peaks=0;
    for(int f=0;f<finish*48;f+=512){
        c.fill(buf,512,f);
        for(int i=0;i<512;i++){
            int p=f+i-start[0]*48;
            assert(buf[2*i]==buf[2*i+1]);
            if(p<0||p>=total*beat*48||p%(beat*48)>=tapLength)assert(!buf[2*i]);
            else if(p%(beat*48)==55){assert(buf[2*i]);peaks++;}
        }
    }
    assert(peaks==total);
    puts("PASS   16 mixer clicks across 512-frame boundaries, silent visual round");
    static charge::Chimes tones;
    tones.bake();
    assert(!tones.active());
    for(int k=0;k<2;k++){
        assert(!tones.voices[k][0] && !tones.voices[k][charge::Chimes::length-1]);
        tones.start(k+1,100);
        int volume=0;
        while(tones.active()){
            std::fill(buf,buf+1024,0);
            tones.mix(buf,512);
            for(int i=0;i<1024;i+=2){assert(buf[i]==buf[i+1]);volume+=std::abs(buf[i]);}
        }
        assert(volume>1000000);
    }
    assert(!std::equal(tones.voices[0],tones.voices[0]+charge::Chimes::length,tones.voices[1]));
    tones.start(charge::Ready,0);
    assert(!tones.active());
    puts("PASS   distinct power harmonics, stereo, mute, release and clean stop");
}
