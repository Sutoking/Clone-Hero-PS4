// SPDX-License-Identifier: GPL-3.0
#pragma once
#include "draw.h"
#include "../game.h"

namespace stage {
// Prepare text, masks and word widths outside the gameplay frame loop. Only
// the current line needs two colours. During a word change just move the split.
struct Lyrics {
    struct Line {
        string caption;
        Face face=Loud;
        int size=0;
        std::vector<int> ends;
    };
    static constexpr int rows=118;
    Color white[rows*width]{},lit[rows*width]{};
    std::vector<Line> lines;
    int current=-1,left=0,right=0;
    void prepare(const Chart& c){
        current=-1;
        lines.clear();
        lines.reserve(c.lyrics.size());
        for(const auto& lyric:c.lyrics){
            Line line;
            if(lyric.words.empty())line.caption=lyric.text;
            else for(const auto& w:lyric.words){
                if(!line.caption.empty())line.caption+=' ';
                auto last=w.text.find_last_not_of("-=+");
                if(last!=string::npos)line.caption.append(w.text,0,last+1);
                line.ends.push_back(int(line.caption.size()));
            }
            for(auto f:{Loud,Body,Small}){
                line.face=f;
                line.size=measure(line.caption,f);
                if(line.size<=width-100)break;
            }
            if(art.ready){
                const char* p=line.caption.c_str();
                int x=0;
                for(int& end:line.ends){
                    while(*p && p-line.caption.c_str()<end)x+=art.table[line.face][glyphCode(p)].step;
                    end=x;
                }
            }
            lines.push_back(std::move(line));
        }
    }
    int index(const Chart& c,double now)const{
        // The lower line already previews the next phrase. Keep the current
        // words on top until the last highlight has had a chance to appear.
        auto it=std::upper_bound(c.lyrics.begin(),c.lyrics.end(),now+.02,
            [](double t,const LyricLine& l){return t<l.time;});
        if(it!=c.lyrics.begin()){
            const auto& prev=*(it-1);
            const double last=prev.words.empty()?prev.time:prev.words.back().time;
            if(now<std::max(prev.endTime+.33,last+.15)) return int(it-c.lyrics.begin())-1;
        }
        if(it==c.lyrics.end() || now+2.02<it->time)return -1;
        return int(it-c.lyrics.begin());
    }
    void draw(Color* dst,const Chart& c,double now){
        if(lines.empty())return;
        int i=index(c,now);
        if(i<0)return;
        const auto& line=lines[i];
        const auto& lyric=c.lyrics[i];
        int start=(width-std::min(width-100,line.size))/2;
        if(current!=i){
            current=i;
            int longest=line.size;
            if(i+1<int(lines.size()))longest=std::max(longest,measure(lines[i+1].caption,Small));
            left=std::max(22,(width-longest)/2-28);
            right=width-left;
            // These glyph sizes are centred safely inside the strip.
            Canvas a{white},b{lit};
            a.box(left,0,right-left,rows,night);
            if(i+1<int(lines.size()))
                a.center(width/2,89,lines[i+1].caption,Small,soft,width-100);
            std::memcpy(lit,white,sizeof lit);
            a.label(start,40,line.caption,line.face,text,width-100);
            b.label(start,40,line.caption,line.face,gold,width-100);
        }
        int split=left;
        if(lyric.words.empty() || !art.ready)split=now+.02>=lyric.time?right:left;
        else {
            auto end=std::upper_bound(lyric.words.begin(),lyric.words.end(),now+.02,
                [](double t,const LyricWord& w){return t<w.time;});
            if(end!=lyric.words.begin()){
                auto n=size_t(end-lyric.words.begin());
                split=n==line.ends.size()?right:std::clamp(start+line.ends[n-1]+3,left,right);
            }
        }
        int h=i+1<int(lines.size())?rows:78;
        for(int y=0;y<h;y++){
            int j=width*y;
            if(split>left)std::memcpy(dst+j+left,lit+j+left,(split-left)*sizeof(Color));
            if(split<right)std::memcpy(dst+j+split,white+j+split,(right-split)*sizeof(Color));
        }
    }
};
}
