// SPDX-License-Identifier: GPL-3.0
#pragma once
#include <algorithm>
#include <cstdint>

namespace encore {
enum Cue { Quiet, Shred, Overload, Score, Clean };
struct Hit { double time; int mask, points, level; };
struct Performance {
    // A chord is one judged event. Its points still reflect every fret.
    static constexpr int capacity=48;
    Hit hits[capacity]{};
    int head=0,count=0,peak=0,previous=1;
    bool eligible=true,autoPlayed=false,canUpgrade=false;
    int checkpoint=0,announcedScore=0,pendingScore=0;
    double hotUntil=-100, lastCall=-100;
    double surge=-100, since=-100;
    Cue cue=Quiet;
    int value=0;

    void seek(bool skipRest) {
        if(!skipRest)eligible=false;
        count=head=peak=pendingScore=0;
        previous=1;
        hotUntil=lastCall=surge=since=-100;
        cue=Quiet;
    }
    void strike(double t,int mask,int points,int multiplier) {
        hits[head]={t,mask,points,multiplier};
        head=(head+1)%capacity;
        count=std::min(count+1,capacity);
    }
    const Hit& recent(int i)const{return hits[(head-1-i+capacity)%capacity];}
    void call(Cue next,int amount,double t) {
        cue=next;value=amount;since=t;
    }
    static int scoreMark(int score) {
        if(score>=1000000)return score/500000*500000;
        if(score>=250000)return score/250000*250000;
        return score>=100000?100000:0;
    }
    double duration()const{return cue==Clean?1.72:1.36;}
    void update(double t,int combo,int mult,int hit,int total,int score,bool clean) {
        if(t-since>=duration())cue=Quiet;
        if(!clean || !eligible || autoPlayed) {
            if(cue==Clean)cue=Quiet;
        }
        if(mult>previous && combo>0)surge=t;
        previous=mult;
        if(combo<30){
            peak=0;hotUntil=-100;
            if(!combo)surge=-100;
            if(cue==Shred || cue==Overload)cue=Quiet;
        }
        if(t>=hotUntil)peak=0;
        if(!peak)canUpgrade=false;
        if(autoPlayed){cue=Quiet;pendingScore=0;return;}

        // Crossing a checkpoint takes priority over everything else. Check
        // integer ratios so skipped render frames cannot lose the event.
        if(eligible && clean && total>0 && hit>0){
            int reached=0;
            for(int pct:{33,66,95})
                if(100LL*hit>=int64_t(pct)*total)reached=pct;
            if(reached>checkpoint) {
                checkpoint=reached;
                call(Clean,reached,t);
            }
        }
        const int mark=scoreMark(score);
        if(mark>announcedScore && eligible){
            announcedScore=pendingScore=mark;
        }
        if(pendingScore && cue!=Clean) {
            call(Score,pendingScore,t);
            pendingScore=0;
        }

        // Two seconds of uninterrupted hits. Chords and Star Power can
        // reach the upper tier even at a lower note density.
        if(combo<30 || !count || t-recent(0).time>.15)return;
        int notes=0,points=0;
        for(int i=0;i<std::min(count,combo);++i) {
            const auto& h=recent(i);
            if(t-h.time>2.)break;
            ++notes;
            points+=h.points;
        }
        int tier=notes>=22 || (notes>=10 && points>=7800)?2:
                 notes>=14 || (notes>=8 && points>=4200)?1:0;
        if(tier) {
            if(tier>peak && (cue==Quiet || cue==Shred) &&
               (t-lastCall>=9. || (tier==2 && canUpgrade))) {
                call(tier==2?Overload:Shred,notes,t);
                // Only a Shredding callout on this same uninterrupted run
                // earns an exception to the cooldown.
                canUpgrade=tier==1;
                lastCall=t;
            }
            if(tier>=peak){peak=tier;hotUntil=t+1.15;}
        }
    }
};
inline float flameScale(int mode,int mult,int peak) {
    if(!mode)return 1.f;
    float scale=mult>=8?1.78f:mult>=6?1.59f:mult>=4?1.39f:mult>=3?1.16f:mult>=2?.96f:.76f;
    return mode==1?std::min(scale,1.15f):scale+.11f*peak;
}
} // namespace encore
