// SPDX-License-Identifier: GPL-3.0
#pragma once
#include "draw.h"
#include "../highway.h"

namespace stage::fx {
constexpr Color white=0xfffbffff, ice=0xff60ecff, electric=0xff0ab9fc;
inline float saturate(float v){return std::clamp(v,0.f,1.f);}
inline unsigned noise(unsigned x){
    x=(x^(x>>16))*0x7feb352du;
    x=(x^(x>>15))*0x846ca68bu;
    return x^(x>>16);
}
inline Color accent(const Game& g){
    return g.spActive?ice:g.performance.peak==2?0xffff7354:0xffffc34a;
}

// Soft, tapered streaks use subpixel coverage even at the thin end.
inline void spark(const Canvas& c,float x,float y,float slope,int length,Color color,int a){
    if(a<7)return;
    int top=int(y);
    for(int j=0;j<length;j++){
        float f=1.f-float(j)/length;
        float px=x+j*slope, w=.6f+f*1.3f;
        int alpha=int(a*f);
        c.span(px-w*2.5f,px+w*2.5f,top+j,color,alpha/5);
        c.span(px-w,px+w,top+j,color,alpha);
        if(j<4)c.span(px-.85f,px+.85f,top+j,white,alpha);
    }
}
// Draw before the notes so a dense run can never bury the next gem.
inline void rails(const Canvas& c,const Game& g,double t,int mode) {
    auto& s=g.performance;
    int mult=g.activeMultiplier();
    if(!mode || (mult<2 && !s.peak))return;
    float kick=saturate(1.f-float(t-g.lastHitTime)*5.8f);
    float lift=float(t-s.surge);
    float burst=lift>=0?saturate(1.f-lift*1.6f):0;
    float strength=std::min(1.f,.18f*g.baseMultiplier()+.12f*s.peak+.22f*kick);
    int alpha=int((mode==1?120:226)*strength);
    Color tint=accent(g), hot=mix(tint,white,168);
    // Send a bright travelling front from the strike line to the horizon.
    for(int y=highway::farY;y<height;y++){
        float z=(y-highway::farY)/float(highway::hit-highway::farY);
        float edge=highway::width(z)*.5f+9+22*z;
        float wave=burst*saturate(1.f-std::abs(z-1+lift*1.98f)*6.f);
        float core=1.f+z*1.65f+wave*4;
        int a=int(saturate(z*3)*std::min(255.f,alpha*(.48f+.48f*z)+wave*185));
        for(int d:{-1,1}){
            float x=960+d*edge;
            if(mode==2){
                float glow=3+z*(4+2*mult+6*s.peak)+wave*40;
                c.span(x-glow,x+glow,y,tint,a/10);
                c.span(x-glow*.5f,x+glow*.5f,y,tint,a/6);
            }
            c.span(x-core*2.5f,x+core*2.5f,y,tint,a/2);
            c.span(x-core,x+core,y,wave>.3f?white:hot,a);
        }
    }
    // Four stacked light bars on either side mirror the base multiplier.
    for(int d:{-1,1})for(int i=0;i<g.baseMultiplier();i++){
        int y=911-i*23;
        for(int j=0;j<14;j++){
            float x=960+d*(454-i*11+.48f*j);
            float w=(14-j)*.64f+13;
            c.span(x-w,x+w,y+j,night,212);
            if(j>=2 && j<=11)c.span(x-w+3,x+w-3,y+j,j<=4?white:tint,alpha+25);
        }
    }
    if(mode<2 || (!s.peak && !burst && mult<4))return;
    // Thin outward lanes of light. Intensity follows recent playing, never wall time.
    float drive=std::max(burst,saturate(1.f-float(t-g.lastHitTime)*1.7f));
    if(drive<=0)return;
    for(unsigned i=0;i<unsigned(12+10*s.peak+int(18*burst));++i){
        unsigned h=noise(i+36);
        float phase=float((h&1023)/1024.+t*(.81+((h>>12)&15)*.044));
        phase-=std::floor(phase);
        int d=i&1?1:-1;
        float k=.57f+.00155f*((h>>16)&255);
        float y=320+755*phase;
        float x=960+d*(130+(y-252)*k);
        float f=4*phase*(1-phase);
        spark(c,x,y,k*d,9+int((28+s.peak*34)*f),tint,int(f*drive*(92+55*s.peak)));
    }
}

inline void embers(const Canvas& c,const Game& g,double t) {
    auto& s=g.performance;
    int remaining=96;
    for(int i=0;i<s.count && remaining>0;i++) {
        const auto& hit=s.recent(i);
        float age=float(t-hit.time);
        if(age>.51f)break;
        if(age<0 || hit.level<2)continue;
        const bool open=hit.mask&32;
        for(int lane=0;lane<5 && remaining>0;++lane) {
            if(!open && !(hit.mask&(1<<lane)))continue;
            int count=open?3:std::min(12,hit.level+2+s.peak);
            const Color tint=accent(g);
            for(int p=0;p<count && remaining>0;++p,--remaining){
                unsigned h=noise(unsigned(std::max(0.,hit.time)*1000)+lane*127+p);
                float speed=280+(h&255)*1.4f+hit.level*17;
                float vx=(int((h>>8)&255)-127)*1.82f;
                float life=saturate(1.f-age/(.32f+.19f*((h>>23)&255)/255.f));
                float x=960+(lane-2)*168+vx*age;
                float y=highway::hit-10-speed*age+504*age*age;
                spark(c,x,y,-vx/speed,4+int(14*life),p%3?tint:white,int(225*life));
            }
        }
    }
}

// An angled strike plate with a cut-metal star. The reveal, type and light
// sweep share a single clock and remain independent of the score HUD.
inline void star(const Canvas& c,int x,int y,float r,Color color,int a) {
    static constexpr float px[]={0,.25f,.951f,.401f,.588f,0,-.588f,-.401f,-.951f,-.25f};
    static constexpr float py[]={-1,-.34f,-.309f,.13f,.809f,.42f,.809f,.13f,-.309f,-.34f};
    for(int j=-int(r);j<=int(r);++j){
        float crossings[10],v=(j+.5f)/r;
        int n=0;
        for(int i=0,k=9;i<10;k=i++) if((py[i]>v)!=(py[k]>v)){
            float q=px[i]+(v-py[i])*(px[k]-px[i])/(py[k]-py[i]);
            crossings[n++]=x+(q-.13f*v)*r;
        }
        for(int i=1;i<n;++i)for(int k=i;k>0 && crossings[k]<crossings[k-1];--k)
            std::swap(crossings[k],crossings[k-1]);
        for(int i=1;i<n;i+=2)c.span(crossings[i-1],crossings[i],y+j,color,a);
    }
}
inline void type(const Canvas& c,int x,int y,const string& s,Face face,Color color,int alpha){
    if(!art.ready){c.center(x,y,s,face,color,345);return;}
    x-=measure(s,face)/2;
    for(auto* p=s.c_str();*p;){
        const auto& glyph=art.table[face][glyphCode(p)];
        for(int j=0;j<glyph.h;++j){
            int dy=glyph.y+j;
            int left=x+glyph.x-int(dy*.16f);
            const auto* line=glyph.data+j*glyph.w;
            if(unsigned(y+dy)>=height)continue;
            auto* row=c.fb+(y+dy)*width;
            for(int i=0;i<glyph.w;++i)if(line[i] && unsigned(left+i)<width)
                row[left+i]=mix(row[left+i],color,(line[i]*alpha)>>8);
        }
        x+=glyph.step;
    }
}

inline void badge(const Canvas& c,const encore::Performance& s,double t,int mode) {
    if(s.cue==encore::Quiet)return;
    float age=float(t-s.since);
    if(age<0 || age>=s.duration())return;
    float intro=saturate(age*7), out=saturate(float(s.duration()-age)*4);
    int a=int(256*intro*out);
    const bool fc=s.cue==encore::Clean,score=s.cue==encore::Score;
    Color tint=fc?0xffffd25a:score?0xff84f7d9:s.cue==encore::Overload?0xffff7551:ice;
    int x=1506+int((mode==2?101:26)*(1-intro)*(1-intro));
    int y=409-int((1-out)*36);
    if(mode==2){
        for(int i=0;i<32;++i){
            unsigned h=noise(i+101);
            int dir=i%2?1:-1;
            float k=(int((h>>8)&255)-128)/96.f;
            float dist=(1-out)*48+(1-std::exp(-age*4))*(38+(h&127));
            spark(c,x-140+dir*dist,y+k*dist,-dir*.67f,4+int(20*(1-intro)),tint,int(a*(1-age*.65f)));
        }
    }
    for(int j=-64;j<=64;++j){
        float l=x-182-j*.23f,r=x+216-j*.23f;
        c.span(l-4,r+6,y+j+6,night,a*3/4);
        c.span(l,r,y+j,std::abs(j)>60?tint:0xff0c1424,a);
        c.span(r+5,r+13,y+j,tint,a);
        c.span(r+18,r+21,y+j,tint,a/2);
        if(std::abs(j)<=60){
            c.span(l,l+82,y+j,tint,a/7);
            c.span(l+84,l+86,y+j,tint,a/2);
            if(age<.62f && mode==2) {
                float sweep=l-50+age*850;
                c.span(std::max(l,sweep),std::min(r,sweep+39),y+j,white,a/9);
            }
        }
    }
    for(int i=0;i<3;++i){
        for(int j=0;j<9;j++){
            float left=x-272+i*18-j*2;
            c.span(left,x-167,y-19+i*16+j,tint,a);
        }
    }
    star(c,x-147,y+3,61,night,a);
    star(c,x-147,y+3,53,tint,a);
    star(c,x-147,y+3,30,night,a);
    star(c,x-147,y+3,20,white,a);
    string top=fc?"FULL COMBO":score?"SCORE MILESTONE":
        to_string(s.value)+" NOTES  /  2 SEC";
    string main=fc?to_string(s.value)+"%":score?
        (s.value%1000000==0?to_string(s.value/1000000)+"M":to_string(s.value/1000)+"K"):
        s.cue==encore::Overload?"FACE MELTER":"SHREDDING";
    type(c,x+62,y-33,top,Small,tint,a);
    Face f=measure(main,Title)<=278?Title:measure(main,Label)<=280?Label:Loud;
    type(c,x+55,y+15,main,f,white,a);
    if(fc)for(int i=0;i<3;++i){
        int q=x-55+i*70;
        for(int j=0;j<5;++j)c.span(q-j*.4f,q+63-j*.4f,y+49+j,tint,s.value>=(i==0?33:i==1?66:95)?a:a/4);
    }
}
} // namespace stage::fx
