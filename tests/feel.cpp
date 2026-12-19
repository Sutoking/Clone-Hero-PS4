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
        // Check velocity, not just direction. The original R2 test allowed
        // gems to gain 32 percent in speed by the time they reached the line.
        for (int hz : {30, 60, 120}) {
            double dy = double(hit - farY) / (duration * hz);
            for (int i=1; i<duration*hz+.2*hz; ++i) {
                double ahead = duration - double(i)/hz;
                double p0 = project(ahead + 1./hz,duration);
                double p1 = project(ahead,duration);
                assert(std::abs((y(p1)-y(p0)) - dy) < .0002);
                for (int lane=0; lane<5; ++lane) {
                    double dx = (lane-2) * dy * slope / 5.;
                    assert(std::abs((offset(lane,p1)-offset(lane,p0))-dx) < .0002);
                }
            }
        }
        double last = -1;
        for (int k=0; k<=1100; ++k) {
            double p = project(duration * (1 - k/1000.),duration);
            assert(p > last && width(p) > width(last) && y(p) > y(last));
            last = p;
        }
    }
    assert(alpha(farY)==0 && alpha(farY+fadeHeight)==256 && alpha(farY+fadeHeight/2)==128);
    for (int i=-20; i<=fadeHeight+20; ++i) assert(alpha(farY+i)<=alpha(farY+i+1));
    puts("PASS   constant lane velocity at 30/60/120 Hz, five receptor centres, all 64 difficulty/speed pairs and horizon fade");
}

static void feedback() {
    using namespace miss;
    Game g;
    Chart c;
    for (int k=0; k<12; ++k) c.notes.push_back({1+k*.125, 1});
    g.reset(&c, 3);
    int picks = 0;
    for (int f=0; f<=180; ++f) {
        double t = f/60.;
        g.update(t);
        auto a = dispatch(g.feedback, t, Auto, defaultVolume, false);
        assert(!a.dip);
        if (a.pickPercent) ++picks;
    }
    assert(g.misses == 12 && picks == 1);

    // A wrong strum and the subsequent missed gem must not create two cues.
    g.reset(&c, 3);
    g.strum(1, 8);
    g.update(1.05,8);
    assert(dispatch(g.feedback,1.05,Pick,25,false).pickPercent == 25);
    g.update(1.09,8);
    assert(g.misses == 1 && g.overstrums == 1);
    assert(!dispatch(g.feedback,1.09,Pick,25,false).pickPercent);
    g.seekTo(1.1);
    assert(g.first == 1);
    g.strum(1.125, 1);
    g.update(1.34);
    auto a = dispatch(g.feedback,1.34,Auto,25,true);
    assert(a.dip && !a.pickPercent);
    g.strum(1.375,1);
    assert(!dispatch(g.feedback,1.375,Auto,25,true).dip);

    for (bool split : {false,true}) for (int mode = Auto; mode < ModeCount; ++mode) {
        Gate gate;
        gate.error(1.);
        auto event = dispatch(gate, 1., mode, 25, split);
        assert(event.dip == (split && (mode == Auto || mode == GuitarOnly)));
        assert(event.pickPercent == ((mode == Pick || (mode == Auto && !split)) ? 25 : 0));
        assert(!dispatch(gate,1.16,mode,25,split).dip);
    }
    Gate gate;
    gate.error(1);
    assert(gate.takeCue());
    gate.hit();
    gate.error(1.1);
    assert(!gate.takeCue());
    gate.hit();
    gate.error(1.4);
    assert(gate.takeCue());
    gate.error(1.9);
    assert(!gate.takeCue());
    gate.error(2.6);
    assert(gate.takeCue());
    assert(isGuitar("/songs/rock/guitar.opus",""));
    assert(isGuitar("track-guitar.ogg","track-"));
    assert(!isGuitar("/songs/Guitar/guitar-hero/song.ogg",""));
    assert(!isGuitar("/songs/guitar/rhythm.wav",""));

    GuitarGain gain;
    int prev = 2*GuitarGain::full;
    for (int i=0; i<576; ++i) {
        int next = gain.step(true);
        assert(prev - next == 4);
        prev = next;
    }
    assert(gain.step(true) == GuitarGain::full);
    assert(GuitarGain::sample(24000, GuitarGain::full) == 9000);
    for (int i=0; i<2304; ++i) {
        int next = gain.step(false);
        assert(next - prev == 1);
        prev = next;
    }
    for (int sample=-32768; sample<=32767; ++sample)
        assert(GuitarGain::sample(sample, gain.step(false)) == sample * 3 / 4);

    PickSound pick;
    pick.init();
    std::vector<short> audio(PickSound::frames*2 + 10);
    pick.start(defaultVolume);
    pick.mix(audio.data(), 512);
    pick.start(100); // cannot interrupt a cue already in flight
    pick.mix(audio.data()+1024, PickSound::frames - 512);
    int peak=0;
    for (int i=0; i<PickSound::frames; ++i) {
        peak = std::max(peak, std::abs(int(audio[2*i])));
        assert(audio[2*i] == audio[2*i+1]);
    }
    assert(!pick.active() && audio.front()==0 && audio[2*PickSound::frames-1]==0);
    assert(peak > 750 && peak < 2500);
    pick.start(0);
    assert(!pick.active());
    for (int i=0;i<PickSound::frames;++i) { audio[2*i]=32767; audio[2*i+1]=-32768; }
    pick.start(100);
    pick.mix(audio.data(), PickSound::frames);
    for (int i=0;i<PickSound::frames;++i)
        assert(audio[2*i] >= 22767 && audio[2*i+1] <= -22768);
    printf("PASS   12 misses, one cue, all miss modes, guitar ramps, stereo headroom and default peak %d/32768\n", peak);
}

static void strumStats() {
    Chart c;
    c.notes = {{1,3}, {2,1}, {3,2,0,true}, {4,4}, {5,8}, {6,16}, {7,1}};
    c.notes[3].isTap = true;
    Game g;
    g.reset(&c,3);
    g.strum(.975,1);
    g.update(1.005,3);
    assert(g.timing.count == 1 && g.timing.median() == -25);
    g.strum(2.025,1);
    assert(g.timing.median() == 0);
    g.update(3,2);                        // HOPO
    g.update(4,4);                        // tap
    g.judge(5,8,true,true);               // All-Taps
    g.registerHit(c.notes[5],5,6);        // bot
    g.strum(7.012,1);
    assert(g.notesHit == 7 && g.timing.count == 3);
    assert(g.timing.early == 1 && g.timing.late == 1 && g.timing.median() == 12);
    g.reset(&c, 0, 2);
    assert(g.timing.count == 0);
    g.update(1.38);
    assert(c.notes[0].missed && g.first == 0);
    g.update(1.9);
    assert(g.first == 1);
    puts("PASS   physical strum timestamps, median offset, assisted hit exclusions and missed gem lifetime");
}

int main() { timing(); chartReader(); midiReader(); camera(); feedback(); strumStats(); }
