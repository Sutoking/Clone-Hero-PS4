// SPDX-License-Identifier: GPL-3.0
#pragma once
#include "../menu_options.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>
#include <utility>

namespace stage {
using std::string;
using std::to_string;
using Color=uint32_t;
constexpr int width=1920,height=1080;
constexpr Color night=0xff0a0f19, text=0xfffff5df, soft=0xffb4c0cf, line=0xff364051;
constexpr Color coral=0xffff6944, gold=0xffffbb45, green=0xff66e0a1, blue=0xff63baff;
constexpr Color buttons[]={green,0xffff6769,0xffffd153,blue,0xffff904b};
inline Color mix(Color a,Color b,unsigned t){
    unsigned rb=((a&0xff00ff)*(256-t)+(b&0xff00ff)*t)&0xff00ff00;
    unsigned g=((a&0xff00)*(256-t)+(b&0xff00)*t)&0xff0000;
    return 0xff000000|((rb|g)>>8);
}
inline int light(Color c){return (54*((c>>16)&255)+183*((c>>8)&255)+19*(c&255))>>8;}
inline float luminance(Color c){
    auto linear=[](unsigned v){
        float n=(v&255)/255.f;
        return n<=.04045f?n/12.92f:std::pow((n+.055f)/1.055f,2.4f);
    };
    return .2126f*linear(c>>16)+.7152f*linear(c>>8)+.0722f*linear(c);
}
inline float ratio(Color a,Color b){
    float x=luminance(a),y=luminance(b);
    return (std::max(x,y)+.05f)/(std::min(x,y)+.05f);
}
inline Color contrast(Color c){
    if(ratio(c,night)>=4.5f)return night;
    return luminance(c)>.179f?0xff000000u:0xffffffffu;
}
struct Glyph {const unsigned char* data;int w,h,x,y,step;};
struct Assets {
    std::vector<Color> poster;
    std::vector<unsigned char> masks;
    Glyph table[6][224]{};
    bool ready=false;
    bool load(const string& path){
        ready=false;
        int w=0,h=0,n=0;
        auto* rgb=stbi_load((path+"/cover.jpg").c_str(),&w,&h,&n,3);
        if(rgb && w>0 && h>0){
            poster.resize(width*height);
            for(int y=0;y<height;y++)for(int x=0;x<width;x++){
                // Scale once at load, sampling pixel centres instead of repeating columns.
                const float u=std::max(0.f,(x+.5f)*w/width-.5f),v=std::max(0.f,(y+.5f)*h/height-.5f);
                int l=int(u),r=std::min(l+1,w-1),t=int(v),b=std::min(t+1,h-1);
                auto sample=[&](int i,int j){
                    auto* px=rgb+3*(j*w+i);
                    return 0xff000000u|(px[0]<<16)|(px[1]<<8)|px[2];
                };
                unsigned a=unsigned((u-l)*256);
                poster[y*width+x]=mix(mix(sample(l,t),sample(r,t),a),mix(sample(l,b),sample(r,b),a),
                                      unsigned((v-t)*256));
            }
        }
        stbi_image_free(rgb);
        FILE* file=fopen((path+"/letters.dat").c_str(),"rb");
        if(!file)return false;
        std::vector<char> packed(512*1024);
        int length=int(fread(packed.data(),1,packed.size(),file));
        fclose(file);
        masks.resize(6*1024*1024);
        int size=stbi_zlib_decode_buffer(reinterpret_cast<char*>(masks.data()),int(masks.size()),packed.data(),length);
        int off=0;
        for(auto& face:table)for(auto& glyph:face){
            if(off+5>size)return false;
            auto* a=masks.data()+off;
            glyph={a+5,a[0],a[1],int8_t(a[2]),int8_t(a[3]),a[4]};
            off+=5+glyph.w*glyph.h;
        }
        ready=off==size;
        return ready;
    }
};
inline Assets art;
enum Face {Small,Body,Loud,Label,Title,Hero};
inline int glyphCode(const char*& s){
    unsigned c=uint8_t(*s++);
    if(c>=192){
        int n=c<224?1:c<240?2:3;
        c&=(1<<(6-n))-1;
        while(n-- && (uint8_t(*s)&192)==128)c=(c<<6)|(uint8_t(*s++)&63);
        if(c==0x2019||c==0x2018)c=39;
        if(c==0x2014||c==0x2013)c=45;
        if(c==0x2022)c=183;
    }
    return c>=32&&c<=255?int(c)-32:31;
}
inline int measure(const string& s, Face f){
    if(!art.ready)return getTextWidthHD(s.c_str(),f>=Label);
    int len=0;auto p=s.c_str();
    while(*p)len+=art.table[f][glyphCode(p)].step;
    return len;
}
inline string comma(int v){
    string s=to_string(v);
    for(int i=int(s.size())-3;i>0;i-=3)s.insert(i,",");
    return s;
}
struct Canvas {
    Color* fb;
    Color accent=gold,panel=0xff141d2c,ink=text,secondary=soft;
    int frame=0;
    void setPalette(Color trim,Color bg,Color primary,Color sub){
        panel=mix(0xff141d2c,bg,42);
        auto readable=[&](Color c,Color fallback){
            if(ratio(c,panel)<4.5f || ratio(c,0xff303742)<4.5f)return fallback;
            return c;
        };
        accent=readable(trim,gold);
        ink=readable(primary,text);
        secondary=readable(sub,soft);
    }
    void box(int x,int y,int w,int h,Color c,int alpha=256)const{
        int x1=std::min(width,x+w),y1=std::min(height,y+h);
        x=std::max(0,x);
        if(x>=x1||alpha<=0)return;
        for(int j=std::max(0,y);j<y1;++j){
            auto* p=fb+j*width;
            if(alpha>=256)std::fill(p+x,p+x1,c);
            else for(int i=x;i<x1;i++)p[i]=mix(p[i],c,alpha);
        }
    }
    // Only the two boundary pixels need coverage blending. The interior
    // stays on the fast opaque fill path for long selection bars.
    void span(float l,float r,int y,Color c,int a=256)const{
        if(r<=l || unsigned(y)>=height || a<=0)return;
        int first=int(std::floor(l)),last=int(std::floor(r));
        if(first==last){box(first,y,1,1,c,int((r-l)*a+.5f));return;}
        box(first,y,1,1,c,int((first+1-l)*a+.5f));
        box(first+1,y,last-first-1,1,c,a);
        box(last,y,1,1,c,int((r-last)*a+.5f));
    }
    void slash(int x,int y,int w,int h,Color c,int slope=12)const{
        for(int j=0;j<h;++j){
            float left=x+(h-j-.5f)*slope/h;
            span(left,left+w,y+j,c);
        }
    }
    void disc(int x,int y,int rx,int ry,Color c,int a=256)const{
        if(rx<=0||ry<=0)return;
        for(int j=-ry;j<=ry;j++){
            float dy=std::abs(j)/float(ry);
            float dx=rx*std::sqrt(1.f-dy*dy);
            // At a shallow tangent, horizontal coverage alone misses the cap.
            if(std::abs(j)*4>=ry*3){
                float edge=std::max(.0f,(std::abs(j)-.5f)/ry);
                int bound=int(rx*std::sqrt(1.f-edge*edge)+.5f);
                float full=std::min(1.f,(std::abs(j)+.5f)/ry);
                int inner=std::min(bound,int(rx*std::sqrt(1.f-full*full)));
                if(inner>0)box(x-inner,y+j,inner*2+1,1,c,a);
                for(int i=(inner>0?inner+1:0);i<=bound;++i){
                    float u=std::min(1.f,i/float(rx));
                    float coverage=std::clamp(ry*std::sqrt(1-u*u)-std::abs(j)+.5f,0.f,1.f);
                    int alpha=int(a*coverage+.5f);
                    box(x+i,y+j,1,1,c,alpha);
                    if(i)box(x-i,y+j,1,1,c,alpha);
                }
            }else span(x+.5f-dx,x+.5f+dx,y+j,c,a);
        }
    }
    void arrow(int x,int y,Color c,int d=1)const{
        for(int j=-11;j<=11;j++){
            float start=x-std::abs(j)*d-.5f;
            span(start,start+6,y+j,c,std::abs(j)==11?128:256);
        }
    }
    void label(int x,int mid,const string& str,Face face,Color color,int limit=1800,int align=0)const{
        int len=measure(str,face);
        x-=align*std::min(limit,len)/2;
        if(!art.ready){
            drawTextHD(fb,x,mid-(face>=Label?20:12),str.c_str(),color,face>=Label,limit);
            return;
        }
        const char* s=str.c_str();
        const int end=x+limit;
        bool shortened=len>limit;
        while(*s){
            auto& g=art.table[face][glyphCode(s)];
            if(shortened && x+g.step>end-3*art.table[face]['.'-32].step){
                s="..."; shortened=false; continue;
            }
            if(x+g.step>end)break;
            for(int j=0;j<g.h;++j){
                int py=mid+g.y+j;
                if(unsigned(py)>=height)continue;
                auto* row=fb+py*width;
                auto* a=g.data+j*g.w;
                for(int i=0;i<g.w;i++){
                    int px=x+g.x+i;
                    if(a[i]&&unsigned(px)<width)row[px]=mix(row[px],color,a[i]+(a[i]==255));
                }
            }
            x+=g.step;
        }
    }
    void right(int x,int y,const string& s,Face f,Color c,int w=1800)const{label(x,y,s,f,c,w,2);}
    void center(int x,int y,const string& s,Face f,Color c,int w=1800)const{label(x,y,s,f,c,w,1);}
    void paragraph(int x,int y,int w,const string& str,Color c=soft,Face face=Small,int lineHeight=33)const{
        string row;
        for(size_t k=0;k<str.size();){
            auto end=str.find(' ',k);
            string word=str.substr(k,end-k);
            if(!row.empty()&&measure(row+" "+word,face)>w){label(x,y,row,face,c,w);row.clear();y+=lineHeight;}
            row+=(row.empty()?"":" ")+word;
            if(end==string::npos)break;
            k=end+1;
        }
        label(x,y,row,face,c,w);
    }
    void paper(bool video=false,int darkness=212)const{
        if(!video){
            if(!art.poster.empty())std::memcpy(fb,art.poster.data(),width*height*4);
            else box(0,0,width,height,panel);
        }
        if(darkness)box(0,0,width,height,mix(night,panel,42),darkness);
    }
    void mark(int x,int y)const{for(int i=0;i<5;i++)slash(x+16*i,y-16,10,32,buttons[i],9);}
    void head(const string& title,const string& sub)const{
        mark(86,92);
        label(199,91,title,Title,ink,940);
        right(1830,94,sub,Body,accent,642);
        box(86,159,1748,2,line);
    }
    void hint(int& x,int button,const string& name)const{
        if(button<5){
            disc(x+16,1001,17,17,buttons[button]);
            int cx=x+16;
            if(button==0)for(int j=-7;j<=7;++j){span(cx+j-2.5f,cx+j+3.5f,1001+j,night);span(cx-j-2.5f,cx-j+3.5f,1001+j,night);}
            if(button==1){disc(cx,1001,10,10,night);disc(cx,1001,6,6,buttons[button]);}
            if(button==2){for(int j=0;j<16;++j){span(cx-j*.55f-1.5f,cx-j*.55f+2,991+j,night);span(cx+j*.55f-1,cx+j*.55f+2.5f,991+j,night);}box(cx-9,1005,19,3,night);}
            if(button==3){box(cx-8,993,17,17,night);box(cx-5,996,11,11,buttons[button]);}
            if(button==4)center(cx,1001,"L1",Small,night);
            x+=46;
        }else{
            const string key=button==5?"OPTIONS":button==6?"STRUM":button==7?"R2":"L / R";
            label(x,1001,key,Small,accent);
            x+=measure(key,Small)+14;
        }
        label(x,1001,name,Small,ink);
        x+=measure(name,Small)+48;
    }
    void foot(std::initializer_list<std::pair<int,string>> hints,const string& side="")const{
        box(0,944,width,136,night,240);box(84,944,1752,2,line);
        int x=88;
        for(auto& h:hints)hint(x,h.first,h.second);
        if(x<1815)right(1832,1001,side,Small,secondary,1832-x);
    }
    void toast(const string& str)const{
        int w=std::min(1500,measure(str,Small)+66);
        box(960-w/2,864,w,65,accent);
        center(960,897,str,Small,contrast(accent),w-55);
    }
    void meter(int x,int y,int w,int v,int max,Color c)const{
        box(x,y,w,10,line);box(x,y,w*std::clamp(v,0,max)/std::max(1,max),10,c);
    }
    void focus(int x,int y,int w,int h)const{
        slash(x,y,w,h,accent);
        slash(x+w+6,y,5,h,accent);
    }
};
}
