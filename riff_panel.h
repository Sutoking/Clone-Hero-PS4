// SPDX-License-Identifier: GPL-3.0
// This panel is part of the title screen. No account IDs or input logs go to disk.
#pragma once
static void drawRiffPanel(uint32_t* fb, bool testing) {
    const auto d = g_input.snapshot();
    const auto ink = C(232,240,250), sub = C(160,180,203), accent = C(85,230,199);
    const auto muted = C(36,52,72), bg = C(12,22,37), amber = C(253,193,93);
    const int x = 1088, y = 244, width = 784;
    const int mode = g_input.mode.load();
    char buf[128];
    auto row = [&](int top, const char* label, const char* value, uint32_t color) {
        drawTextHD(fb,x+30,y+top,label,sub,false,232);
        drawTextHDRight(fb,x+width-30,y+top,value,color,false,488);
    };
    borderRect(fb,x,y,width,testing ? 710 : 404,2,bg,testing ? accent : muted);
    drawTextHD(fb,x+30,y+23,testing ? "INPUT TEST" : "RIFFMASTER",ink,true,415);
    snprintf(buf,sizeof buf,"%s   /   %s",riff::modeLabel[mode],
             d.usingUsb ? "USB HID" : d.guitars ? "GUITAR" :
             d.special ? "SPECIAL" : d.standard ? "STANDARD" : "WAITING");
    drawTextHDRight(fb,x+width-30,y+29,buf,accent,false,350);
    const uint32_t color[] = {C(71,211,123),C(253,92,94),C(255,214,70),C(97,169,255),C(255,149,63)};
    const char* letters[] = {"G","R","Y","B","O"};
    int held = g_held.load();
    for (int i = 0; i < 5; ++i) {
        int left = x+30+i*147;
        bool on = held & (1<<i);
        borderRect(fb,left,y+91,136,62,2,on ? color[i] : muted,on ? ink : muted);
        drawTextHDCentered(fb,left+68,y+109,letters[i],on ? C(2,8,15) : color[i],false);
    }
    snprintf(buf,sizeof buf,"UP %u     DOWN %u",d.up,d.down);
    row(177,"Strums",buf,ink);
    snprintf(buf,sizeof buf,"%u / 255     %u / 255",d.merged.whammy,d.merged.tilt);
    row(219,"Whammy / Tilt",buf,ink);
    snprintf(buf,sizeof buf,"%d pad     %d special     %d guitar",d.standard,d.special,d.guitars);
    row(261,"PS4 ports",buf,ink);
    if (testing) {
        snprintf(buf,sizeof buf,"%s   %08X",riff::usbLabel[d.usb.status],unsigned(d.usb.result));
        row(303,"USB receiver",buf,d.usingUsb ? accent : d.usb.status == riff::Idle ? sub : amber);
        snprintf(buf,sizeof buf,"%08X   /   %08X",d.merged.buttons,d.last);
        row(345,"Now / Last",buf,ink);
        snprintf(buf,sizeof buf,"%08X   /   %08X",unsigned(d.padInit),unsigned(d.worker));
        row(387,"Pad / Thread",buf,ink);
        for (int i = 0; i < 2; ++i) {
            const auto* p = &d.ports[i];
            for (int k = i; k < 2*riff::users; k+=2) {
                const auto& q = d.ports[k];
                if (q.connected && (!p->connected || q.raw || q.device == ORBIS_PAD_DEVICE_CLASS_GUITAR)) p = &q;
            }
            snprintf(buf,sizeof buf,"%08X  %08X  C%d  %08X",unsigned(p->openResult),unsigned(p->result),p->device,p->raw);
            row(429+i*42,i ? "Special" : "Standard",buf,p->connected ? accent : sub);
        }
        drawTextHD(fb,x+30,y+521,"Open / Read / Class / Buttons",sub,false,width-60);
        const riff::Port* gp = nullptr;
        for (auto& p : d.ports) if (p.connected && p.device == ORBIS_PAD_DEVICE_CLASS_GUITAR) gp = &p;
        if (gp && !d.usingUsb)
            snprintf(buf,sizeof buf,"Class %08X   Ext %08X   Data %u / %u",unsigned(gp->parse),
                     unsigned(gp->link.extResult),unsigned(gp->link.uniqueLength),unsigned(gp->link.extensionLength));
        else snprintf(buf,sizeof buf,"USB reports %u     User list %08X",d.usb.reports,unsigned(d.list));
        drawTextHD(fb,x+30,y+559,buf,sub,false,width-60);
        drawTextHD(fb,x+30,y+611,"Left / Right    Change input method",ink,false,width-60);
    }
    const int footer = testing ? 653 : 341;
    rect(fb,x+30,y+footer-16,width-60,2,muted);
    drawTextHD(fb,x+30,y+footer,testing ? "Options    Return to menu" : "Options    Test frets and switch inputs",accent,false,width-60);
}
