    void miniHighway(const Display& d) const {
        constexpr int left = 1356, top = 260, w = 434, h = 350, cx = left + w/2;
        constexpr int target = top + 289;
        const int fade = d.raw[menu::Fade];
        const int opacity = highway::surfaceAlpha(d.raw[menu::Skin],d.raw[menu::Opacity]);
        auto coverage = [&](int distance) {
            return highway::alpha(highway::farY + distance,fade);
        };
        for (int y = 0; y < h; ++y) {
            const int dy = y*828/h;
            const int row = (top+y)*1920 + left;
            const Color back = mix(night, blue, 15 + y*57/h);
            box(left,top+y,w,1,back);
            if ((y+8)%50 < 2) box(left,top+y,w,1,secondary,32);
            if (d.deck) {
                // The gameplay cache holds premultiplied pixels, including rails and strings.
                const Color* src = d.deck + (252+dy)*1920 + 960;
                for (int x = 0; x < w; ++x) {
                    // Average four texels of the premultiplied deck. Keep
                    // alpha so a transparent skin still shows the preview.
                    const Color* p=src+(x-w/2)*5/2;
                    auto avg=[](Color a,Color b){
                        return (a&b)+(((a^b)&0xfefefefeu)>>1);
                    };
                    Color sample=avg(avg(p[0],p[1]),avg(p[1920],p[1921]));
                    fb[row+x] = highway::composite(sample,fb[row+x]);
                }
            } else {
                const int alpha = coverage(dy), span = (204 + dy*636/683)*2/5;
                const int x = cx - span/2, rail = 4+y/40;
                box(x,top+y,span,1,night,alpha*opacity/256);
                box(x-rail,top+y,rail,1,accent,alpha);
                box(x+span,top+y,rail,1,accent,alpha);
                for (int lane = 0; lane < 5; ++lane)
                    box(x+(2*lane+1)*span/10,top+y,2,1,secondary,alpha/2);
            }
        }
        box(cx-168,target-3,336,6,secondary,200);
        for (int l = 0; l < 5; ++l) {
            const int x = cx + (l-2)*336/5;
            disc(x,target,28,12,night);
            disc(x,target,25,10,buttons[l]);
            disc(x,target,20,8,night);
            disc(x,target-1,14,5,buttons[l],144);
        }
        // Advance by quarter-highway intervals. Freezing motion leaves a visible hit.
        const int lanes[] = {1,3,2,0,4,3,1,2};
        const double time = d.raw[menu::Motion] ? frame / 60. : 0.;
        const double beat = .16 + 4*time/highway::travelTime(d.raw[menu::Difficulty],d.raw[menu::Speed]);
        const int last = int(beat);
        const double phase = beat-last;
        const int size = std::clamp(d.raw[menu::Size],80,120);
        for (int n = 4; n >= 1; --n) {
            const double p = 1.-(n-phase)/4.;
            const int lane = lanes[(last+n)%8], a = coverage(int(683*p));
            const int span = int((204+636*p)*.4);
            const int x = cx + (lane-2)*span/5, y = top + int(289*p);
            const int r = std::max(5,span*size/1300), rY = std::max(3,r*2/5);
            disc(x,y+2,r+1,rY+1,night,a);
            disc(x,y,r,rY,buttons[lane],a);
            disc(x,y-2,r*3/4,rY*2/3,mix(buttons[lane],text,70),a);
            disc(x,y-2,r/2,std::max(2,rY/2),night,a);
            disc(x,y-2,r/4,std::max(1,rY/3),0xffffffffu,a);
        }
        if (d.raw[menu::Flames] && phase < .7) {
            const int lane = lanes[last%8], x = cx + (lane-2)*336/5;
            const int a = int(256*(1.-phase/.7));
            const int y = target-8-int(phase*36);
            disc(x,y-10,28,28,buttons[lane],a/3);
            disc(x-8,y-9,9,17,coral,a);
            disc(x+7,y-17,8,26,gold,a);
            disc(x,y-7,12,15,gold,a);
            disc(x,y,8,9,0xffffffffu,a);
        }
    }

    void settings(const menu::Cursor& cur, const Display& d, bool waiting) const {
        const menu::Item id = cur.key();
        const string group = menu::headings[cur.group];
        head("SETTINGS",group + "     " + to_string(cur.row+1) + " / " + to_string(cur.count()));
        const Color active = contrast(accent);
        for (int i = 0; i < menu::groupCount; ++i) {
            const int y = 253 + 90*i;
            const bool chosen = i == cur.group;
            if (chosen && !cur.inside) focus(81,y-35,318,70);
            if (chosen && cur.inside) box(84,y-24,5,48,accent);
            label(116,y,menu::headings[i],Body,chosen ? (cur.inside ? accent : active) : secondary,268);
        }
        box(445,207,2,685,line);
        const int count = std::min(9,cur.count());
        const int start = std::clamp(cur.row-4,0,cur.count()-count);
        for (int i = 0; i < count; ++i) {
            const int y = 249+76*i;
            const auto key = menu::Item(menu::first[cur.group]+start+i);
            const bool selected = cur.inside && id == key;
            if (selected) focus(484,y-34,764,68);
            label(516,y,menu::spec[key].label,Body,selected ? active : ink,365);
            const string& value = d.value[key];
            if (selected && waiting) right(1225,y,"Press a button",Body,active,338);
            else if (value.empty() && !menu::adjustable(key)) arrow(1205,y,selected ? active : accent);
            else right(1225,y,value,Body,selected ? active : accent,338);
        }
        if (count < cur.count()) {
            const int grip = 676*count/cur.count();
            box(1274,215,4,676,line);
            box(1274,215+(676-grip)*start/(cur.count()-count),4,grip,accent);
        }

        box(1316,207,516,685,panel);
        auto stat = [&](int y, menu::Item key) {
            label(1356,y,menu::spec[key].label,Small,secondary,434);
            label(1356,y+41,d.value[key],Body,text,434);
        };
        auto level = [&](int y, string name, string value, int n, int limit, Color c) {
            label(1356,y,name,Small,secondary,256);
            right(1790,y,value,Small,text,169);
            meter(1356,y+29,434,std::clamp(n,0,limit),limit,c);
        };
        switch (cur.group) {
        case menu::Highway:
            miniHighway(d);
            break;
        case menu::Gameplay: {
            const int ms = d.raw[menu::Window];
            center(1573,275,"HIT WINDOW",Body,secondary,434);
            center(1573,365,ms ? "± " + to_string(ms) + " ms" : d.value[menu::Window],Title,text,434);
            box(1356,458,434,8,line);
            const int reach = std::clamp(ms,0,150)*217/150;
            if (reach) box(1573-reach,452,2*reach,20,accent);
            box(1571,430,4,63,text);
            label(1356,519,"Early",Small,secondary,130);
            center(1573,519,"On time",Small,text,140);
            right(1790,519,"Late",Small,secondary,130);
            center(1573,587,d.value[menu::Timing],Body,accent,434);
            break;
        }
        case menu::Controller:
            label(1356,275,"LIVE INPUT",Body,text,434);
            for (int l = 0; l < 5; ++l) {
                const int x = 1401+l*86;
                disc(x,362,30,30,buttons[l]);
                if (!(d.held & (1<<l))) disc(x,362,24,24,panel);
                else disc(x,362,10,10,contrast(buttons[l]));
            }
            level(455,"Tilt",to_string(d.tilt),d.tilt,255,accent);
            if (d.raw[menu::Tilt] > 0)
                box(1356+d.raw[menu::Tilt]*434/255,478,3,25,text);
            level(555,"Whammy",to_string(d.bar),d.bar,255,blue);
            break;
        case menu::Appearance: {
            label(1356,274,d.value[menu::Theme],Loud,text,434);
            const int slot = std::clamp(d.raw[menu::Color],0,7);
            for (int i = 0; i < 8; ++i) {
                const int x = 1361+110*(i%4), y = 338+100*(i/4);
                if (i == slot) box(x-5,y-5,104,94,accent);
                box(x,y,94,84,d.palette[i]);
                if (i == slot) disc(x+47,y+42,9,9,contrast(d.palette[i]));
            }
            label(1356,579,d.value[menu::Color],Body,text,434);
            break;
        }
        case menu::Audio:
            if(id==menu::Calibrate || id==menu::Offset || id==menu::Advance){
                label(1356,272,"SYNC TEST",Loud,text,434);
                stat(378,menu::Offset);
                stat(495,menu::Advance);
                break;
            }
            if(id==menu::PowerVolume){
                label(1356,272,"STAR POWER",Loud,text,434);
                label(1356,359,"50%    READY",Body,green,434);
                label(1356,428,"100%    FULL",Body,gold,434);
                level(542,"Cue volume",d.value[id],d.raw[id],100,blue);
                break;
            }
            label(1356,266,"MISS SOUND",Small,secondary,434);
            label(1356,307,d.wav ? "Custom WAV" : "Built-in guitar",Body,text,434);
            level(378,"Miss volume",d.value[menu::Volume],d.raw[menu::Volume],100,accent);
            level(471,"Guitar dip",d.value[menu::Stem],d.raw[menu::Stem],100,blue);
            level(564,"Crowd volume",d.value[menu::Crowd],d.raw[menu::Crowd],100,gold);
            break;
        case menu::Library:
            label(1356,270,"QUICKPLAY",Loud,text,434);
            for (int i = 0; i < 4; ++i) {
                if (d.raw[menu::Layout]) box(1356+i*110,326,101,94,i ? line : accent);
                else box(1356,326+i*25,434,18,i ? line : accent);
            }
            stat(465,menu::Layout);
            stat(560,menu::Sort);
            break;
        case menu::Videos:
            stat(270,menu::Backdrop);
            stat(390,menu::Pool);
            stat(510,menu::Video);
            break;
        }
        box(1356,642,434,2,line);
        label(1356,683,menu::spec[id].label,Body,text,438);
        paragraph(1356,741,438,waiting ? "Press the new button on the controller. Options cancels." :
                  menu::spec[id].description,secondary);

        if (waiting) foot({{5,"Cancel"}},"Waiting for input");
        else if (!cur.inside) foot({{6,"Move"},{0,"Select"},{1,"Back"}});
        else if (menu::adjustable(id)) {
            const bool preview = id == menu::Crowd || id == menu::Volume || id == menu::PowerVolume;
            const bool cycle = menu::spec[id].cycle || menu::spec[id].high-menu::spec[id].low == 1;
            foot({{6,"Move"},{0,preview ? "Preview" : "Next"},{1,"Back"},
                  {2,cycle ? "Previous" : "Decrease"},{3,cycle ? "Next" : "Increase"},{4,"Reset"}});
        } else {
            const char* action = id >= menu::Green && id <= menu::Orange ? "Bind" :
                id == menu::ResetColor ? "Reset" :
                id == menu::RefreshVideos || id == menu::Rescan ? "Rescan" : "Open";
            foot({{6,"Move"},{0,action},{1,"Back"}});
        }
    }
