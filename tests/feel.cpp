// Portable regressions for the timing, camera and actual file readers.
#include "../highway.h"
#include "../midi.h"
#include <cassert>
#include <fstream>

static bool closeTo(double a, double b) { return std::abs(a - b) < 1e-7; }
static void timing() {
    Game g;
    Chart c;
    c.notes = {{1, 1}};
    for (int diff = 0; diff < 4; ++diff) {
        for (int profile = 0; profile < 3; ++profile) {
            double window = Game::windowFor(diff, profile);
            if (diff == 3) assert(closeTo(window, .070 + profile*.010));
            for (int side : {-1, 1}) {
                g.reset(&c, diff, profile);
                g.strum(1 + side*window, 1);
                assert(g.notesHit == 1 && g.isFullCombo());
                g.reset(&c, diff, profile);
                g.strum(1 + side*(window + .001), 1);
                assert(g.notesHit == 0 && g.overstrums == 1);
            }
        }
    }
    c.notes = {{1,5}};
    g.reset(&c, 3);
    g.strum(1.079, 1);
    g.update(1.092, 1);
    assert(!g.misses && !g.notesHit);
    g.judge(1.111, 5, false, false);
    assert(g.notesHit == 1 && g.isFullCombo());
    g.reset(&c, 3);
    g.strum(1, 7);
    g.update(1.033, 5);
    g.update(1.100, 5);
    assert(g.notesHit == 0 && g.overstrums == 1 && g.misses == 1);
    g.reset(&c, 3);
    g.strum(1, 1);
    g.strum(1.010, 5);
    assert(g.overstrums == 1 && g.notesHit == 1);
    g.reset(&c, 3);
    g.strum(.99, 0);
    g.seekTo(.96);
    g.update(1,5);
    assert(!g.notesHit && !g.overstrums);
    c.notes = {{1,1},{1.2,4,0,true},{1.4,1,0,true},{1.6,32,0,true}};
    g.reset(&c, 3);
    g.strum(1, 1);
    g.judge(1.04, 5, false, false);
    g.update(1.120, 5);
    assert(g.combo == 2);
    g.strum(1.2, 5);
    assert(g.combo == 2 && !g.overstrums);
    g.judge(1.37, 1, false, false);
    g.judge(1.59, 0, false, false);
    assert(g.combo == 4 && g.isFullCombo());
    g.strum(1.60, 0);
    g.strum(1.61, 0);
    assert(g.overstrums == 1);
    g.reset(&c, 3);
    g.strum(1,1);
    g.judge(1.4, 1, false, false);
    assert(g.misses == 1 && !g.combo && !c.notes[2].hit);
    g.strum(1.41, 1);
    assert(g.combo == 1 && c.notes[2].hit);
    c.notes = {{1,2},{1.2,2},{1.4,32}};
    for (auto& n : c.notes) n.isTap = true;
    g.reset(&c, 3);
    g.judge(1, 2, false, false);
    g.update(1.2, 2);
    assert(g.notesHit == 1);
    g.judge(1.21, 0, false, false);
    g.judge(1.22, 2, false, false);
    g.judge(1.4, 0, false, false);
    assert(g.combo == 3 && g.isFullCombo());
    c.notes = {{1,32},{1.25,4}};
    c.notes[0].isTap = true;
    g.reset(&c, 3);
    g.update(1,0);
    assert(!g.notesHit);
    g.strum(1.01,0);
    g.judge(1.245,5,true,false);
    assert(g.combo == 2);
    puts("PASS   early/late boundaries, chord grace, anchored HOPOs, pull-offs, taps, retriggers and misses");
}

static void chartReader() {
    const char* file = "build/feel.chart";
    std::ofstream(file) << R"([Song]
{
 Resolution = 192
 Offset = 0.125
}
[SyncTrack]
{
 0 = B 120000
 192 = B 60000
}
[ExpertSingle]
{
 0 = S 2 130
 0 = N 0 0
 65 = N 1 0
 130 = N 5 0
 130 = N 2 0
 196 = N 3 0
 262 = N 4 0
 262 = N 5 0
 324 = N 2 0
 324 = N 4 0
 324 = N 6 0
 324 = N 5 0
 390 = N 7 192
 490 = N 5 0
}
[EasySingle]
{
 0 = N 4 0
 24 = N 3 0
 48 = N 2 0
}
)";
    Chart c;
    assert(loadChart(file,3,c));
    auto& n = c.notes;
    assert(n.size() == 7 && closeTo(n[0].time, .125) && c.tempos.size() == 2);
    assert(!n[0].isHopo && n[1].isHopo && !n[2].isHopo && !n[3].isHopo && n[4].isHopo);
    assert(n[0].isStarPower && n[1].isStarPower && !n[2].isStarPower);
    assert(n[5].mask == 20 && n[5].isTap && !n[5].isHopo);
    assert(n[6].mask == 32 && closeTo(n[6].sustain,1));
    assert(closeTo(n[3].time, .625 + 4./192));
    std::vector<double> beats;
    highway::beats(c, .125, 1.626, [&](double t, int i) {
        assert(i == int(beats.size()));
        beats.push_back(t);
    });
    assert((beats == std::vector<double>{.125,.375,.625,1.125,1.625}));
    std::ofstream("build/feel.ini") << "hopo_frequency = 64\n";
    assert(loadChart(file,3,c,"build/feel.ini") && !n[1].isHopo && n[2].isHopo);
    std::ofstream("build/feel.ini") << "eighthnote_hopo = True\n";
    assert(loadChart(file,3,c,"build/feel.ini") && n[3].isHopo && !n[4].isHopo);
    assert(loadChart(file,0,c) && n.size() == 3 && n[0].mask == 16);
    puts("PASS   .chart thresholds, song.ini overrides, forced notes, chords, opens, phrases, authored Easy and tempo changes");
}

static void midiReader() {
    std::vector<uint8_t> track = {0,255,3,11,'P','A','R','T',' ','G','U','I','T','A','R'};
    auto append = [&](std::initializer_list<uint8_t> bytes) {
        track.insert(track.end(), bytes);
    };
    auto note = [&](uint8_t delta, uint8_t key) {
        append({delta,144,key,100,10,128,key,0});
    };
    note(0,96);
    note(55,97);
    append({55,144,102,100});
    note(0,98);
    append({0,144,102,0,70,144,101,100});
    note(0,99);
    append({0,128,101,0,70,144,104,100});
    note(0,100);
    append({0,128,104,0,70,240,8,80,83,0,0,3,1,1,247});
    note(0,96);
    append({0,240,8,80,83,0,0,3,1,0,247,70,240,8,80,83,0,0,255,4,1,247});
    note(0,96);
    append({0,240,8,80,83,0,0,255,4,0,247});
    note(70,96);
    append({0,255,47,0});
    assert(track.size() <= 255);
    uint8_t header[] = {'M','T','h','d',0,0,0,6,0,0,0,1,0,192,'M','T','r','k',0,0,0,uint8_t(track.size())};
    const char* file = "build/feel.mid";
    std::ofstream(file,std::ios::binary).write((char*)header,sizeof header).write((char*)track.data(),track.size());
    Chart c;
    assert(loadMidi(file,3,c));
    const auto& n = c.notes;
    assert(n.size() == 8 && !n[0].isHopo && n[1].isHopo && !n[2].isHopo && n[3].isHopo);
    assert(n[4].isTap && n[5].mask == 32 && !n[5].isTap && n[6].isTap && !n[7].isTap);
    puts("PASS   MIDI natural and forced HOPO, forced strum, tap marker, open and tap SysEx");
}

static void camera() {
    using namespace highway;
    for (int diff=0; diff<4; ++diff) for (int speed=75; speed<=150; speed+=5) {
        double duration = travelTime(diff, speed);
        assert(y(project(0,duration)) == hit && width(project(0,duration)) == bottom);
        assert(y(project(duration,duration)) == farY);
        for (int lane=0; lane<5; ++lane) assert(offset(lane,1)==(lane-2)*168);
        double last = -1;
        for (int k=0; k<=1100; ++k) {
            double p = project(duration * (1 - k/1000.),duration);
            assert(p > last && width(p) > width(last) && y(p) > y(last));
            last = p;
        }
    }
    assert(alpha(farY)==0 && alpha(farY+fadeHeight)==256 && alpha(farY+fadeHeight/2)==128);
    for (int i=-20; i<=fadeHeight+20; ++i) assert(alpha(farY+i)<=alpha(farY+i+1));
    puts("PASS   monotonic perspective, five receptor centres, all 64 difficulty/speed pairs and horizon fade");
}
int main() { timing(); chartReader(); midiReader(); camera(); }
