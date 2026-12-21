// SPDX-License-Identifier: GPL-3.0
#include "../game.h"
#include <cassert>
#include <cstdio>

using namespace encore;

static void progression() {
    Game g;
    Chart c;
    for(int i=0;i<100;++i)c.notes.push_back({2+.25*i,5});
    g.reset(&c,3);
    auto& s=g.performance;
    auto tick=[&](double t){
        s.update(t,g.combo,g.activeMultiplier(),g.notesHit,int(c.notes.size()),g.score,g.isFullCombo());
    };
    g.seekTo(.2,true);
    assert(s.eligible && !g.earnedFC());
    for(int n=1;n<=100;++n){
        Note& note=c.notes[n-1];
        g.registerHit(note,n-1,note.time);
        tick(note.time);
        assert(s.checkpoint==(n>=95?95:n>=66?66:n>=33?33:0));
        assert(s.recent(0).points==100*g.activeMultiplier());
        assert(g.earnedFC()==(n==100));
        if(n==33 || n==66 || n==95){
            assert(s.cue==Clean && s.value==n);
            tick(note.time+.05);
            assert(s.since==note.time);
        }
    }
    assert(s.count==Performance::capacity && s.recent(s.count-1).time==c.notes[52].time);
    g.overstrum(27);tick(27);
    assert(!g.earnedFC() && s.cue==Quiet);
    g.reset(&c,3);
    assert(!s.count && !s.checkpoint && s.eligible);
    g.misses=1;g.notesHit=99;tick(28);
    assert(!s.checkpoint && !g.earnedFC());
    g.reset(&c,3);
    g.seekTo(14);
    g.notesHit=100;tick(29);
    assert(!s.eligible && !s.checkpoint && !g.earnedFC());
    g.reset(&c,3);
    s.autoPlayed=true;g.notesHit=100;g.score=500000;tick(30);
    assert(!g.earnedFC() && s.cue==Quiet && !s.checkpoint);
    puts("PASS   FC milestones count chords once, require a clean run and reset on retry");
}

static void pressure() {
    Performance s;
    auto play=[&](double t,int points=200){
        s.strike(t,1,points,4);
        s.update(t,35,4,35,500,14000,false);
    };
    for(int i=0;i<13;++i)play(.08*i);
    assert(s.peak==0);
    play(1.04);
    assert(s.peak==1 && s.cue==Shred && s.value==14);
    for(int i=14;i<22;++i)play(.08*i);
    assert(s.peak==2 && s.cue==Overload && s.value==22);
    s.update(1.8,0,1,35,500,14000,false);
    assert(!s.peak && s.cue==Quiet);
    for(int i=0;i<10;++i)play(5+i*.19,800);
    assert(s.peak==2 && s.cue==Quiet); // Visuals resume during the callout cooldown.
    s.update(10,45,4,45,500,22000,false);
    assert(!s.peak);
    for(int i=0;i<10;++i)play(12+i*.19,800);
    assert(s.peak==2 && s.cue==Overload && s.value==10);
    assert(flameScale(0,8,2)==1 && flameScale(1,8,2)==1.15f);
    float prev=0;
    for(int m:{1,2,3,4,6,8}){
        float next=flameScale(2,m,0);
        assert(next>prev);
        prev=next;
    }
    assert(flameScale(2,8,2)>prev && flameScale(2,8,2)<=2.f);
    puts("PASS   rapid hits, powered chords, cooldown, flame growth and capped hit history");
}

static void priority() {
    Performance s;
    s.update(1,32,4,32,100,99999,true);
    assert(s.cue==Quiet);
    s.update(2,33,4,33,100,100000,true);
    assert(s.cue==Clean && s.value==33 && s.pendingScore==100000);
    s.update(3.73,34,4,34,100,100200,true);
    assert(s.cue==Score && s.value==100000 && !s.pendingScore);
    s.update(6,35,4,35,100,100400,true);
    assert(s.cue==Quiet);
    for(int k:{250,500,750,1000,1500,2000}){
        assert(Performance::scoreMark(k*1000-1)<k*1000);
        assert(Performance::scoreMark(k*1000)==k*1000);
    }
    puts("PASS   simultaneous score and FC thresholds, one-shot announcements and million-point runs");
}

int main() {
    progression();
    pressure();
    priority();
}
