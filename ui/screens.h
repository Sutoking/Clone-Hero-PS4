// SPDX-License-Identifier: GPL-3.0
#pragma once
#include <cstring>
#include "draw.h"
#include "../calibration.h"
#include "../power_cues.h"
#include "../highway.h"
namespace stage {
constexpr const char* difficulty[]={"Easy","Medium","Hard","Expert"};
constexpr const char* sorting[]={"Artist A-Z","Recently added","Last played","Most played"};
struct Display {
    string value[menu::ItemCount];
    int raw[menu::ItemCount]{};
    Color palette[8]{};
    const Color* deck=nullptr;
    int held=0,tilt=0,bar=0;
    bool wav=false;
};
struct Song {
    string name,artist,length;
    int score=0;
    bool fc=false,marked=false;
    const Color* cover=nullptr;
    int size=0;
};
struct Library {
    Song list[12],pick;
    int index=0,total=0,first=0,sort=0,marked=0,group=0;
    bool grid=false,jump=false;
    int buckets[28]{};
};
struct Report {int score,hits,misses,over,streak,stars,early,late,total,median;bool eligible=true;};
class Screen:public Canvas {
public:
    explicit Screen(Color* pixels): Canvas{pixels} {}
    void home(int selected,bool downloads,const string& device,int count,bool movie=false)const{
        paper(movie,movie?100:0);
        if(movie)box(0,0,792,944,night,186);
        mark(104,101);
        label(210,100,"RIFFMASTER",Body,ink);
        label(440,100,"PS4   /   R11",Small,accent);
        label(94,253,downloads?"DOWNLOADS":"CLONE HERO",Hero,text,770);
        const char* homeLabels[]={"QUICKPLAY","SETTINGS","DOWNLOADS","QUIT"};
        const char* storeLabels[]={"ENCHOR.US","RHYTHMVERSE","WALLPAPERS","BACK"};
        const char* info[]={"Songs","Songs","Videos",""};
        for(int i=0;i<4;i++){
            int y=430+i*112;
            bool on=i==selected;
            if(on)focus(94,y-47,579,94);
            Color c=on?contrast(accent):text;
            label(137,y,downloads?storeLabels[i]:homeLabels[i],Label,c,397);
            if(!downloads&&i==0)right(608,y,comma(count)+(count==1?" song":" songs"),Small,c,172);
            if(downloads)right(608,y,info[i],Small,c,140);
            if(on)arrow(638,y,c);
        }
        if(downloads)foot({{6,"Move"},{0,"Select"},{1,"Back"}},device);
        else foot({{6,"Move"},{0,"Select"},{5,"Input test"}},device);
    }
    void dialog(const string& title,const string& subtitle,const std::vector<string>& entries,int cursor,
                bool danger=false,const string& note="")const{
        int count=int(entries.size()),rows=std::min(8,count);
        int start=std::clamp(cursor-3,0,count-rows);
        int h=276+74*rows,y=(1060-h)/2;
        box(0,0,width,height,night,204);
        box(490,y,940,h,panel);box(490,y,940,7,danger?coral:accent);
        label(555,y+70,title,Label,danger?coral:ink,800);
        label(555,y+133,subtitle,Body,secondary,792);
        for(int i=start;i<start+rows;++i){
            int ry=y+211+(i-start)*74;
            Color c=danger?coral:accent;
            if(i==cursor){slash(537,ry-32,819,64,c);arrow(1323,ry,contrast(c));}
            label(568,ry,entries[i],Body,i==cursor?contrast(c):ink,718);
        }
        label(555,y+h-44,note.empty()?"Green / Cross   Select           Red / Circle   Back":note,Small,secondary,827);
    }
    void guide()const{
        head("PLAYER GUIDE","Riffmaster   /   PS4");
        const char* t[]={"GUITAR","TIMING","SONG FILES","FEEDBACK"};
        const char* p[]={
          "Strum to move. Green selects and red goes back. Yellow and blue adjust values. Orange restores defaults. Use P1 or raise the neck to activate star power.",
          "Run Calibration in Audio. Strum with the clicks, then with the moving markers. A positive audio offset moves the target later.",
          "Add a folder for each song under /data/GH/ or /mnt/usb0/GH/. Include notes.chart or notes.mid, song.ini and song audio. Press yellow in Quickplay to refresh.",
          "Green previews the highlighted sound in Audio. Auto plays a cue and lowers a separate guitar track. The cooldown limits sound frequency while scoring counts every miss."};
        for(int i=0;i<4;i++){
            int x=90+(i%2)*882,y=221+(i/2)*346;
            label(x,y+35,t[i],Label,accent);
            paragraph(x,y+104,768,p[i],ink,Body,42);
        }
        foot({{1,"Settings"}});
    }
#include "library.inc"
#include "settings.inc"
#include "performance.inc"
#include "live.inc"
};
}
