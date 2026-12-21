// SPDX-License-Identifier: GPL-3.0
// Run from the project root. An output directory enables BGRA captures.
// A second argument also records 75 frames of the animated highway preview.
#define STB_IMAGE_IMPLEMENTATION
#include "../stb_image.h"
#include "../font_hd.h"
#include "../ui/screens.h"
#include "../ui/lyrics.h"
#include "../ui/encore.h"
#include "../frame_times.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace stage;

static Color fb[1920 * 1080];
static_assert(sizeof(fb) == 1920 * 1080 * 4, "Expected 32-bit pixels");

static Display sampleDisplay() {
    Display d{};
    auto set = [&](menu::Item key, const char* label, int raw = 0) {
        assert(d.value[key].empty());
        d.value[key] = label;
        d.raw[key] = raw;
    };
    set(menu::Difficulty, "Hard", 2);
    set(menu::Timing, "Standard", 1);
    set(menu::Window, "Auto 84 ms", 84);
    set(menu::FretGrace, "Auto 32 ms", -1);
    set(menu::FollowGrace, "Auto 45 ms", -1);
    set(menu::AllTaps, "Off");
    set(menu::Bot, "Off");
    set(menu::SoloGrace, "+35 ms", 35);
    set(menu::Advance, "+26 ms", 26);
    set(menu::PowerVolume, "55%", 55);
    set(menu::Calibrate, "Start");
    set(menu::FrameMeter, "Off");
    set(menu::StageVideo, "On", 1);

    set(menu::Speed, "110%", 110);
    set(menu::Size, "100%", 100);
    set(menu::Fade, "100 px", 100);
    set(menu::Opacity, "85%", 85);
    set(menu::Flames, "On", 1);
    set(menu::Effects, "Full", 2);
    set(menu::Milestones, "On", 1);
    set(menu::PowerGems, "On", 1);
    set(menu::Skin, "Electric", 2);
    set(menu::Shuffle, "Off");

    set(menu::Offset, "+5 ms", 5);
    set(menu::Feedback, "Auto");
    set(menu::Volume, "65%", 65);
    set(menu::Cooldown, "500 ms", 500);
    set(menu::Pitch, "+/-2%", 2);
    set(menu::Variation, "+/-6%", 6);
    set(menu::Stem, "50%", 50);
    set(menu::Crowd, "80%", 80);
    d.wav = true;

    set(menu::Test, "Open");
    set(menu::Input, "USB", 3);
    set(menu::Tilt, "200 / 255", 200);
    set(menu::Deadzone, "5%", 5);
    set(menu::Gain, "100%", 100);
    set(menu::Preset, "Riffmaster", 3);
    set(menu::Green, "X", 0x4000);
    set(menu::Red, "O", 0x2000);
    set(menu::Yellow, "TRI", 0x1000);
    set(menu::Blue, "SQ", 0x8000);
    set(menu::Orange, "L1", 0x0400);
    set(menu::Power, "P1 / Tilt / R2");
    d.held = 0b00101;
    d.tilt = 142;
    d.bar = 87;

    set(menu::Theme, "Clone Hero Cyber Slate");
    set(menu::Color, "Primary Neon Trim", 2);
    set(menu::Hue, "199 deg", 199);
    set(menu::Saturation, "78%", 78);
    set(menu::Brightness, "97%", 97);
    set(menu::ResetColor, "Restore");
    set(menu::Hud, "On", 1);
    set(menu::Lyrics, "On", 1);
    set(menu::Motion, "On", 1);
    constexpr Color palette[] = {
        0xff091f38, 0xff030d1c, 0xff37baf7, 0xfff5bc14,
        0xffffffff, 0xffa7b7cc, 0xff1c2633, 0xff25b7fa
    };
    for (int i = 0; i < 8; ++i) d.palette[i] = palette[i];

    set(menu::Backdrop, "Video", 1);
    set(menu::Pool, "Space + installed", 2);
    set(menu::Video, "Polar Lights.mp4", 1);
    set(menu::Priority, "On", 1);
    set(menu::Viewer, "Open");
    set(menu::RefreshVideos, "Rescan");
    set(menu::Poster, "On", 1);

    set(menu::Layout, "Album grid", 1);
    set(menu::Sort, sorting[0]);
    set(menu::Rescan, "Rescan");
    set(menu::Guide, "Open");
    return d;
}

static Library sampleLibrary() {
    struct Track {
        const char *title, *artist, *length;
        int score;
        bool fc;
    };
    constexpr Track songs[] = {
        {"Night Driver", "Amber Coast", "3:44", 174650, false},
        {"Fault Line", "Basalt", "4:21", 230970, true},
        {"Take the Long Way", "Copper Wire", "2:57", 113200, false},
        {"Loose Change", "Eastbound", "3:12", 145300, false},
        {"Heatwave", "Glass Harbour", "4:06", 180400, false},
        {"Black Ice", "Mercury Arc", "3:51", 241550, false},
        {"Static", "North Exit", "2:46", 106100, true},
        {"Spare Parts", "Oil & Water", "4:02", 157720, false},
        {"No Signal", "Paper Crown", "3:28", 154960, false},
        {"High Tide", "Rook", "5:17", 313240, false},
        {"All Night", "Silver Age", "3:18", 192400, true},
        {"Cut the Lights", "West Line", "3:53", 201180, false}
    };
    Library b{};
    b.grid = true;
    b.total = int(sizeof(songs) / sizeof(songs[0]));
    b.index = 5;
    for (int i = 0; i < b.total; ++i) {
        Song& song = b.list[i];
        song.name = songs[i].title;
        song.artist = songs[i].artist;
        song.length = songs[i].length;
        song.score = songs[i].score;
        song.fc = songs[i].fc;
        ++b.buckets[song.artist.front() - 'A' + 1];
    }
    b.pick = b.list[b.index];
    b.group = b.pick.artist.front() - 'A' + 1;
    return b;
}

int main(int argc, char** argv) {
    Screen ui(fb);
    const bool loaded = art.load("ui");
    assert(loaded && art.poster.size() == 1920 * 1080);
    if (!loaded) return 1;

    auto save = [&](const std::string& filename) {
        assert(std::any_of(fb, fb + 1920 * 1080, [](Color pixel) { return pixel != fb[0]; }));
        if (argc < 2) return;
        const auto path = std::string(argv[1]) + "/" + filename + ".raw";
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) {
            std::perror(path.c_str());
            std::exit(1);
        }
        const size_t written = std::fwrite(fb, 1, sizeof(fb), f);
        if (std::fclose(f) != 0 || written != sizeof(fb)) {
            std::fprintf(stderr, "Failed to write %s\n", path.c_str());
            std::exit(1);
        }
    };

    // A white backdrop and light custom font used to erase the pause screen.
    for(Color tint:{gold,coral,blue,0xffffffffu,0xff000000u,0xffcc4056u}){
        ui.setPalette(tint,0xffffffffu,0xffffffffu,0xff202020u);
        assert(ratio(ui.accent,contrast(ui.accent))>=4.5f);
        assert(ratio(ui.accent,night)>=4.5f && ratio(ui.secondary,ui.panel)>=4.5f);
        Display quick=sampleDisplay();
        for(const auto* opt:{static_cast<Display*>(nullptr),&quick}){
            ui.box(0,0,width,height,0xffffffffu);
            ui.pause("Test","Artist",400,0,2,false,false,"Verse","0 ms",opt);
            assert(fb[402*width+95]==night);
            assert(fb[66*width+60]==ui.panel);
            int bright=0;
            for(int y=375;y<420;++y)for(int x=110;x<355;++x)
                if(light(fb[y*width+x])>211)++bright;
            assert(bright>30);
        }
    }
    ui=Screen(fb);
    ui.box(0,0,width,height,night);
    ui.slash(150,100,50,70,gold);
    ui.disc(400,300,40,40,blue);
    assert(fb[100*width+161]!=night && fb[100*width+161]!=gold);
    assert(fb[300*width+440]!=night && fb[300*width+440]!=blue);
    puts("PASS   pause and quick settings on white, theme contrast and partial coverage at edges");
    syncgame::Trial sync;
    for(int t:{-1,4500,13900,18000,27000})ui.sync(sync,t,0,0);
    for(int r=0;r<2;r++)for(int j=0;j<12;j++)
        sync.strum(syncgame::start[r]+(j+4)*700+30);
    assert(sync.valid());
    ui.sync(sync,27000,0,0);
    save("sync");
    charge::Indicator indicator;
    assert(!indicator.update(49.99,false,0));
    assert(indicator.update(50,false,1)==charge::Ready);
    assert(!indicator.update(99.99,false,2));
    ui.power(75,indicator,2);
    assert(indicator.update(100,false,3)==charge::Full);
    assert(!indicator.update(100,false,4));
    ui.power(100,indicator,4);
    assert(!indicator.update(99,true,5)&&indicator.state==charge::Active);
    assert(!indicator.update(100,true,6));
    assert(!indicator.update(0,false,7));
    assert(indicator.update(50,false,8)==charge::Ready);
    puts("PASS   calibration screens, ready, full, no repeated threshold cues, activation and recharge");
    static stage::Lyrics lyrics;
    Chart chart;
    chart.lyrics={{4,6,"One two",{{4,"One"},{5,"two"}}},{10,11,"Second",{}}};
    lyrics.prepare(chart);
    assert(lyrics.index(chart,0)==-1 && lyrics.index(chart,2)==0);
    assert(lyrics.index(chart,7)==-1 && lyrics.index(chart,8)==1);
    lyrics.draw(fb,chart,4.25);
    auto before=std::vector<Color>(fb,fb+width*118);
    lyrics.draw(fb,chart,5.25);
    assert(!std::equal(before.begin(),before.end(),fb));
    assert(lyrics.current==0);
    lyrics.draw(fb,chart,10.25);assert(lyrics.current==1);
    lyrics.draw(fb,chart,4.25);assert(lyrics.current==0);
    lyrics.prepare(chart);assert(lyrics.current==-1);
    chart.lyrics={{4,5.88,"One two",{{4,"One"},{5.55,"two"}}},{6,7,"Three",{{6,"Three"}}}};
    lyrics.prepare(chart);
    assert(lyrics.index(chart,5.55)==0 && lyrics.index(chart,5.95)==0);
    assert(lyrics.index(chart,6)==1 && lyrics.index(chart,4.75)==0);
    puts("PASS   final word stays visible across closely spaced lyric phrases");
    FrameTimes meter;
    meter.sample(1);
    for(int n=1;n<=60;++n)meter.sample(n*16667+1);
    assert(meter.lastPeak==16667 && !meter.longFrames);
    meter.sample(1033354);assert(meter.longFrames==1);
    puts("PASS   lyric timing, cache invalidation and seek, frame timing and slow-frame counter");

    ui.home(0, false, "Riffmaster   /   USB", 128);
    save("home");
    ui.home(1, false, "Riffmaster   /   USB", 128);
    save("settings");
    ui.home(0, true, "Riffmaster   /   USB", 128);
    save("downloads");

    const Display d = sampleDisplay();
    {
        Game g;
        auto& s=g.performance;
        auto clear=[](){std::fill(std::begin(fb),std::end(fb),night);};
        auto changed=[](Color pixel){return pixel!=night;};
        for(auto cue:{encore::Clean,encore::Score,encore::Shred,encore::Overload}){
            s.call(cue,cue==encore::Clean?95:cue==encore::Score?1000000:25,10);
            clear();
            fx::badge(ui,s,10.25,2);
            assert(std::count_if(std::begin(fb),std::end(fb),changed)>35000);
            for(int y=0;y<height;++y)
                assert(std::none_of(fb+y*width,fb+y*width+1120,changed));
            clear();
            fx::badge(ui,s,12,2);
            assert(std::none_of(std::begin(fb),std::end(fb),changed));
        }
        g.combo=70;g.spActive=true;g.lastHitTime=10;
        s.surge=10;s.peak=2;
        for(int i=0;i<64;++i)s.strike(9.37+i*.01,i%2?31:32,400,8);
        fx::rails(ui,g,10.05,0);
        assert(std::none_of(std::begin(fb),std::end(fb),changed));
        fx::rails(ui,g,10.05,2);
        fx::embers(ui,g,10.05);
        assert(std::count_if(std::begin(fb),std::end(fb),changed)>5000);
        puts("PASS   score-hidden badges stay beside the lane, expiry and full-load effects");
    }

    int rows = 0;
    for (int i = 0; i < menu::groupCount; ++i) {
        menu::Cursor c{i, 0, true};
        for (int row = 0; row < c.count(); ++row) {
            assert(!d.value[c.key()].empty());
            ui.paper();
            ui.settings(c, d, false);
            if (c.row == 2) save(menu::headings[i]);
            c.move(1);
            ++rows;
        }
        assert(c.row == 0);
    }
    assert(rows == menu::ItemCount);
    menu::Cursor c{1, 0, false};
    ui.paper();
    ui.settings(c, d, false);
    save("categories");

    if (argc > 2) {
        c = menu::Cursor{1, 2, true};
        for (int j = 0; j < 75; ++j) {
            ui.frame = 2 * j;
            ui.paper();
            ui.settings(c, d, false);
            char name[16];
            std::snprintf(name, sizeof(name), "lane%03d", j);
            save(name);
        }
        ui.frame = 0;
    }

    Library b = sampleLibrary();
    ui.paper();
    ui.library(b);
    save("grid");
    b.grid = false;
    ui.paper();
    ui.library(b);
    save("list");
    ui.dialog("DIFFICULTY", b.pick.name, {"Easy", "Medium", "Hard", "Expert"}, 2);
    save("diff");

    ui.paper(false, 76);
    ui.pause("Black Ice", "Mercury Arc", 183400, 7, 2, false, false, "Solo 1", "+5 ms", nullptr);
    save("pause");
    ui.paper(false, 76);
    ui.pause("Black Ice", "Mercury Arc", 183400, 1, 2, false, false, "Solo 1", "+5 ms", &d);
    save("tune");
    ui.paper();
    ui.results("Black Ice", "Mercury Arc", 2, 2, 0, {241550, 468, 9, 1, 124, 5, 80, 60, 400, -2});
    save("results");
    ui.paper();
    ui.guide();
    save("guide");
    std::printf("PASS   host screens, %d settings rows, both song layouts and in-song menus\n", rows);
}
