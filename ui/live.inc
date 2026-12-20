    void power(double energy, const charge::Indicator& lamp, double time, bool motion=true)const{
        const bool ready=lamp.state!=charge::Charging;
        const Color tint=lamp.state==charge::Full?gold:lamp.state==charge::Active?blue:
                         ready?0xff55ecd9:soft;
        const int pct=std::clamp(int(energy),0,100);
        const char* state[]={"CHARGING","READY","FULL","ACTIVE"};
        const float elapsed=float(time-lamp.since);
        const int pulse=motion && ready && elapsed>=0 && elapsed<1.15f ?
            int((1.f-elapsed/1.15f)*165) : 0;
        constexpr int x=1402,y=603;
        box(x,y,351,157,night);
        box(x,y,6,157,tint);
        if(pulse)box(x+6,y,345,157,tint,pulse/3);
        label(x+26,y+33,"STAR POWER",Small,text,205);
        right(x+326,y+33,to_string(pct)+"%",Small,tint,94);
        label(x+24,y+86,state[lamp.state],Label,tint,304);
        for(int i=0;i<4;i++){
            int w=std::clamp(pct-25*i,0,25)*18/6;
            box(x+23+i*78,y+122,75,13,line);
            box(x+23+i*78,y+122,w,13,tint);
        }
        box(x+176,y+115,3,27,text);
        // Keep the cue directly under the receptors, clear of approaching notes.
        if(ready){
            box(633,999,654,7,night);
            box(635,1001,650,3,tint);
            if(pulse){
                box(634,1006,652,17,tint,pulse/2);
                box(635,1001,650,3,text,pulse);
            }
            const char* message=lamp.state==charge::Full?"STAR POWER FULL":
                lamp.state==charge::Ready?"STAR POWER READY":"STAR POWER ACTIVE";
            slash(788,982,344,42,tint);
            center(966,1003,message,Small,night,330);
        }
    }

    void sync(const syncgame::Trial& run,int t,int audio,int advance)const{
        using namespace syncgame;
        bool intro=t<0,done=t>=finish;
        int r=t>=change;
        box(0,0,width,height,night);
        head("CALIBRATION",intro?"SOUND + PICTURE":done?"YOUR TIMING":r?"02   /   PICTURE":"01   /   SOUND");
        auto ms=[](int n){return string(n>0?"+":"")+to_string(n)+" ms";};
        if(intro || done){
            for(int i=0;i<2;i++){
                int x=88+i*888;
                Color tint=i?blue:gold;
                box(x,245,854,460,panel);
                box(x,245,854,6,tint);
                label(x+45,321,i?"02    PICTURE":"01    SOUND",Label,tint,740);
                if(intro){
                    label(x+45,431,i?"Watch the markers":"Listen for the clicks",Loud,text,755);
                    paragraph(x+45,519,730,i?"Strum when the two markers meet in the middle. This round is silent.":
                        "Strum with each click. Keep a steady beat and look away from the screen if it helps.",soft,Body,44);
                }else{
                    const auto e=run.rounds[i].estimate();
                    label(x+45,438,e.reliable?ms(e.ms):"Retry",Title,e.reliable?text:coral,745);
                    label(x+45,545,to_string(e.kept)+" / 12 steady strums",Body,soft,745);
                    label(x+45,615,"Typical spread   "+(e.kept?to_string(e.spread)+" ms":"--"),Body,soft,745);
                }
            }
            center(960,790,intro?"Strum all 16 beats in each round. The first four are practice.":
                run.valid()?"Green saves both offsets. Blue runs the test again.":
                "Timing was uneven or out of range. Your settings are unchanged.",Body,text,1720);
            center(960,858, "Current     Audio offset   "+ms(audio)+"      Video lead   "+ms(advance),Small,soft,1580);
            if(intro)foot({{0,"Start"},{1,"Cancel"}},"About 27 seconds");
            else if(run.valid())foot({{0,"Apply"},{3,"Retry"},{1,"Discard"}});
            else foot({{3,"Retry"},{1,"Cancel"}});
            return;
        }
        int rel=t-start[r];
        bool transition=r && rel < -beat;
        center(960,310,transition?"Now watch the centre":r?"Strum when they meet":"Strum with the clicks",Title,text,1680);
        if(!r){
            // No moving guide in the audio test. Dots respond to strums only.
            center(960,520,"Follow the sound, even if the screen feels late.",Body,secondary,1660);
        }else if(!transition){
            int k=std::clamp((rel+beat-1-70)/beat,0,total-1);
            int remaining=std::clamp(k*beat-rel,0,beat);
            int distance=remaining*650/beat;
            bool lit=rel>=0 && rel%beat<=70;
            box(302,535,1316,4,line);
            box(958,464,4,146,lit?text:soft);
            disc(960,537,50,50,lit?text:blue);
            disc(960,537,44,44,lit?blue:night);
            for(int sign:{-1,1}){
                int x=960+distance*sign;
                disc(x,537,29,29,lit?text:blue);
                disc(x,537,17,17,night);
            }
        }else center(960,536,"This round is silent. Strum when the markers meet.",Body,soft,1550);
        const auto& round=run.rounds[r];
        for(int i=0;i<count;i++)disc(553+74*i,754,16,16,round.delta[i]==missing?line:(r?blue:gold));
        center(960,842,rel < warmup*beat-radius?"Warm up   /   4 beats":
                to_string(round.hits)+" / 12 strums",Body,soft,1120);
        foot({{1,"Cancel"}});
    }
