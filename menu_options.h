// SPDX-License-Identifier: GPL-3.0
#pragma once
#include <algorithm>
#include <cstdio>
#include <string>

namespace menu {
enum Item {
    Difficulty, Timing, Window, FretGrace, FollowGrace, AllTaps, Bot, SoloGrace,
    Speed, Size, Fade, Opacity, Flames, Effects, Milestones, PowerGems, Skin, Shuffle,
    Calibrate, Offset, Advance, Feedback, Volume, Cooldown, Pitch, Variation, Stem, Crowd, PowerVolume,
    Test, Input, Tilt, Deadzone, Gain, Preset, Green, Red, Yellow, Blue, Orange, Power,
    Theme, Color, Hue, Saturation, Brightness, ResetColor, Hud, Lyrics, Motion, FrameMeter,
    StageVideo, Backdrop, Pool, Video, Priority, Viewer, RefreshVideos, Poster,
    Layout, Sort, Rescan, Guide, ItemCount
};
struct Spec {
    const char *label, *description;
    int low=0, high=1, initial=0, increment=1;
    const char* ini=nullptr;
    bool cycle=false;
};
constexpr Spec spec[]={
    {"Default difficulty","The difficulty selected when you start the game.",0,3,2,1,"default_difficulty",true},
    {"Timing preset","Choosing a preset restores its three timing values below.",0,2,1,1,nullptr,true},
    {"Hit window","Allowed time on either side of the note. Use Auto to follow the preset.",0,150,0,5,"hit_window_ms"},
    {"Fret grace","Time to finish a chord after strumming.",-1,100,-1,1,"fret_grace_ms"},
    {"HOPO grace","Accept a follow-up strum on the same hammer-on, pull-off or tap.",-1,100,-1,1,"follow_grace_ms"},
    {"All-taps","Play notes by fretting without strumming. Off preserves the chart's strum notes."},
    {"Autoplay","Let the game play the chart. Turn this off to play yourself."},
    {"Solo assist","Tap solo frets without strumming. Adds this much grace for repeats. Off uses chart rules.",0,70,35,5,"solo_grace_ms"},
    {"Note speed","Change how long notes stay in view. Tempo and hit timing stay the same.",75,150,100,5},
    {"Gem size","Scale the notes without moving their centres.",80,120,100,5,"gem_percent"},
    {"Fade-in","Distance at the top over which notes become visible. Zero removes the fade.",0,150,100,10,"fade_pixels"},
    {"Surface opacity","Show more of the stage through the highway. The clear skin stays clear.",0,100,100,5,"surface_opacity"},
    {"Hit flames","Light up the frets when you hit a note.",0,1,1,1,"hit_flames"},
    {"Highway effects","Flames grow with your multiplier. Full adds sparks, streaks and rail bursts.",0,2,2,1,"highway_effects",true},
    {"Milestones","Celebrate clean runs at 33%, 66% and 95%, big scores and fast streaks.",0,1,1,1,"milestones"},
    {"Star Power gems","Turn all gems electric blue while Star Power is active.",0,1,1,1,"power_gems"},
    {"Highway skin","Choose a fretboard. Turn shuffle off to keep it for every song.",0,20,0,1,nullptr,true},
    {"Shuffle skins","Pick another highway each time a song starts."},
    {"Calibration","Strum with sound, then moving markers. Review your offsets before saving."},
    {"Audio offset","Positive values move hit timing and the highway later. Run Calibration to measure.",-250,250,0,5},
    {"Video lead","Positive values draw notes earlier. This changes only the picture.",-250,250,0,5,"video_lead_ms"},
    {"Miss feedback","Auto plays the miss sound and dips a separate guitar track when one exists.",0,3,0,1,nullptr,true},
    {"Miss volume","Preview with green. The preview works even if feedback is off.",0,100,65,5},
    {"Miss cooldown","Minimum gap between sounds. Extra mistakes still count and never queue a sound.",300,1000,500,50},
    {"Pitch variation","Random pitch change per cue. Zero plays the original tuning.",0,4,2,1,"miss_pitch"},
    {"Level variation","Random volume change per cue. Zero keeps the same strength.",0,10,6,1,"miss_variation"},
    {"Guitar dip","How much a separate guitar track drops on a miss. Single mixes are unaffected.",0,100,50,5,"stem_reduction"},
    {"Crowd volume","Set the applause at the end of a song. Green plays a preview. Zero mutes it.",0,100,100,5,"crowd_volume"},
    {"Star Power volume","Two tones at 50%, three at full charge. Green previews the two cues in turn.",0,100,55,5,"power_volume"},
    {"Input test","Check both fret rows, strum, tilt and whammy. Options exits the test."},
    {"Input source","Auto tries native input first. Use a DualShock to recover if a forced source fails.",0,3,0,1,"input_source",true},
    {"Tilt threshold","Lower values trigger sooner. Use Input test to teach your resting and raised positions.",0,250,200,5,"tilt_threshold"},
    {"Whammy dead zone","Ignore small movements at rest. The monitor shows raw input.",0,50,0,5,"whammy_deadzone"},
    {"Whammy gain","Adjust sensitivity above the dead zone.",50,150,100,5,"whammy_gain"},
    {"Button preset","Replace the bindings with a guitar or gamepad layout.",0,3,3,1,nullptr,true},
    {"Green fret","Press green to start binding. Options cancels."},
    {"Red fret","Assign a button. Duplicate fret assignments swap places."},
    {"Yellow fret","Assign a button to the yellow lane."},
    {"Blue fret","Assign a button to the blue lane."},
    {"Orange fret","Assign a button to the orange lane."},
    {"Star power","Choose a button shortcut. Tilt works independently when the guitar reports it.",0,2,0,1,nullptr,true},
    {"Palette","Pick a starting palette. Changing palettes replaces custom colours.",0,7,0,1,nullptr,true},
    {"Colour slot","Pick a colour to edit below.",0,7,0,1,nullptr,true},
    {"Hue","Change the tint of this colour.",0,359,0,5,nullptr,true},
    {"Saturation","Reduce the colour towards grey.",0,100,100,5},
    {"Brightness","Change the brightness of this colour.",4,100,100,4},
    {"Reset colour","Restore just this colour from the current palette."},
    {"Score display","Show score, streak and multiplier during a song.",0,1,1,1,"show_hud"},
    {"Lyrics","Show lyrics on charts that include them.",0,1,1,1,"show_lyrics"},
    {"Menu motion","Animate the highway preview and the Star Power highlight.",0,1,1,1,"menu_motion"},
    {"Frame timing","Show recent frame times and long frames during a song.",0,1,0,1,"frame_meter"},
    {"Stage video","Turn off song videos to reduce CPU load. Changes apply on the next song.",0,1,1,1,"stage_video"},
    {"Menu backdrop","Use the poster or a video behind menus. Missing videos fall back to the poster.",0,1,1},
    {"Video pool","Choose where background videos come from.",0,2,2,1,nullptr,true},
    {"Choose video","Pick a background video or use a random one from the pool."},
    {"Prefer song video","Play the song's own video first when available.",0,1,1},
    {"Video viewer","Watch installed videos or manage your own files."},
    {"Rescan videos","Find new videos in your background folders."},
    {"Home poster","Keep the guitar poster on Home while other menus play videos.",0,1,1,1,"home_poster"},
    {"Song browser","Switch between a vertical setlist and a four-column album grid.",0,1,1},
    {"Sort songs","Change the order in Quickplay.",0,3,0,1,nullptr,true},
    {"Rescan songs","Refresh local songs and connected USB storage."},
    {"Player guide","See guitar controls, timing tips and supported song folders."}
};
static_assert(sizeof(spec)/sizeof(*spec)==ItemCount,"missing menu option");
enum Group {Gameplay, Highway, Audio, Controller, Appearance, Videos, Library, groupCount};
constexpr const char* headings[]={"Gameplay","Highway","Audio","Controller","Appearance","Videos","Library"};
constexpr Item first[]={Difficulty,Speed,Calibrate,Test,Theme,StageVideo,Layout,ItemCount};
inline int wrap(int n,int count){return (n%count+count)%count;}
struct Cursor {
    int group=0,row=0;
    bool inside=false;
    int count()const{return first[group+1]-first[group];}
    Item key()const{return Item(first[group]+row);}
    void enter(){inside=true;}
    bool back(){if(!inside)return false; inside=false; return true;}
    void move(int d){
        if(inside)row=wrap(row+d,count());
        else {group=wrap(group+d,groupCount);row=0;}
    }
};
inline bool adjustable(Item k) {
    return !(k==Calibrate || k==Test || (k>=Green && k<=Orange) || k==Video || k==Viewer ||
             k==RefreshVideos || k==Guide || k==Rescan || k==ResetColor);
}
inline int bound(Item k,int n){
    if(k==Window && n>0)return std::clamp(n,40,150);
    if(k==Tilt && n>0)return std::clamp(n,20,250);
    return std::clamp(n,spec[k].low,spec[k].high);
}
inline int step(Item k,int n,int d){
    const auto& s=spec[k];
    if(d<0 && ((k==Window && n<=40)||(k==Tilt && n<=20)))return 0;
    int v=n+s.increment*d;
    if(s.cycle||s.high-s.low==1)return s.low+wrap(v-s.low,s.high-s.low+1);
    return bound(k,v);
}
struct Options{
    int values[ItemCount]{};
    Options(){for(int i=0;i<ItemCount;++i)values[i]=spec[i].initial;}
    int get(Item k)const{return values[k];}
    bool read(const std::string& key,int v){
        for(int i=0;i<ItemCount;++i)if(spec[i].ini&&key==spec[i].ini){
            values[i]=bound(Item(i),v);
            return true;
        }
        return false;
    }
    void write(FILE* f)const{
        for(int i=0;i<ItemCount;++i)if(spec[i].ini)std::fprintf(f,"%s=%d\n",spec[i].ini,values[i]);
    }
};
inline int gridStep(int i,int d,int count){
    if(count<=0)return 0;
    int col=i%4, rows=(count-1-col)/4+1;
    return col+4*wrap(i/4+d,rows);
}
}
