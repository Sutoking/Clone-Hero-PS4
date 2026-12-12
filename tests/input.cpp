// SPDX-License-Identifier: GPL-3.0
// Host tests with the real toolchain types and simulated Pad devices.
#include "../riff_input.h"
#include "../game.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace riff;
static uint64_t nowUs = 100;
static int userCount = 1, opened = 0, closed = 0, filtered = 0;
static OrbisPadData device[4]{};
static bool borrow = false, failOpen = false, readError = false, failInfo = false;
static ClassReport parsed{};
uint64_t sceKernelGetProcessTime() { return nowUs; }
int sceUserServiceGetLoginUserIdList(OrbisUserServiceLoginUserIdList* l) {
    for (int i = 0; i < 4; ++i) l->userId[i] = i < userCount ? i + 1 : -1;
    return 0;
}
int scePadOpen(int u, int t, int index, void*) {
    assert(index == 0 && (u == 1 || u == 2) && (t == 0 || t == 2));
    if (failOpen && t == 2) return int(ORBIS_PAD_ERROR_INVALID_ARG);
    if (borrow) return int(ORBIS_PAD_ERROR_ALREADY_OPENED);
    ++opened;
    return (u-1)*2 + t/2;
}
int scePadOpenExt(int u, int t, int index, OrbisPadExtParam* p) {
    assert(p && p->vendorId == 0x0e6f && p->productId == 0x024a && t == 2);
    ++filtered;
    auto old = failOpen; failOpen = false;
    int rc = scePadOpen(u,t,index,nullptr);
    failOpen = old; return rc;
}
int scePadGetHandle(int u, uint32_t t, uint32_t) { return (u-1)*2+t/2; }
int scePadClose(int h) { assert(h >= 0); ++closed; return 0; }
int scePadReadState(int h, OrbisPadData* p) {
    assert(h >= 0 && h < 4);
    *p = device[h];
    return readError ? int(ORBIS_PAD_ERROR_INVALID_HANDLE) : 0;
}
int scePadGetControllerInformation(int h, OrbisPadInformation* p) {
    p->deviceClass = (h&1) ? ORBIS_PAD_DEVICE_CLASS_GUITAR : 0;
    return failInfo ? -1 : 0;
}
extern "C" int parseClass(int, const OrbisPadData*, ClassReport* p) { *p = parsed; return 0; }

static void reportTests() {
    uint8_t b[64] = {1,128,128,128,128,8};
    State s;
    assert(!decode(nullptr,64,s));
    for (int i = 0; i < 64; ++i) assert(!decode(b,i,s));
    b[0] = 2; assert(!decode(b,64,s)); b[0] = 1;
    b[5] = 9; assert(!decode(b,64,s)); b[5] = 8;
    b[31] = 4; assert(!decode(b,64,s)); b[31] = 0;
    for (int a = 0; a < 32; ++a) for (int c = 0; c < 32; ++c) {
        b[46] = a; b[47] = c;
        assert(decode(b,64,s));
        assert(lanes(s.buttons,frets) == (a|c));
    }
    b[46] = b[47] = 0;
    const unsigned flag[] = {0x20,0x40,0x80,0x10,0};
    for (int i = 0; i < 5; ++i) {
        b[5] = 8 | flag[i]; b[6] = (i == 4) | 0x40;
        assert(decode(b,64,s) && s.buttons == frets[i]);
    }
    b[5] = 8; b[6] = 0xa0; b[44] = 211; b[45] = 94;
    assert(decode(b,64,s) && s.whammy == 211 && s.tilt == 94);
    assert((s.buttons & power) && (s.buttons & ORBIS_PAD_BUTTON_OPTIONS));
    assert(!(power & (fretButtons(31)|ORBIS_PAD_BUTTON_OPTIONS)));
    b[6] = 0;
    for (int i = 0; i <= 8; ++i) {
        b[5] = i; assert(decode(b,64,s));
        assert(bool(s.buttons & ORBIS_PAD_BUTTON_UP) == (i == 0 || i == 1 || i == 7));
        assert(bool(s.buttons & ORBIS_PAD_BUTTON_DOWN) == (i >= 3 && i <= 5));
    }
    puts("PASS   1024 paired fret masks, 5 aliases, solo, hats, P1, Options, analog and bad reports");
}
static void playTests() {
    Edges edges;
    State s{};
    s.tilt = 234; assert(!edges.update(s,frets,true).pressed);
    s.tilt = 60; edges.update(s,frets,true);
    s.tilt = 210; assert(edges.update(s,frets,true).pressed & power);
    s.tilt = 184; assert(!edges.update(s,frets,true).pressed);
    s.tilt = 230; assert(!edges.update(s,frets,true).pressed);
    s.tilt = 80; edges.update(s,frets,true);
    s.tilt = 255; assert(edges.update(s,frets,true).pressed & power);
    Chart chart;
    int masks[] = {1,2,4,8,16,17,21,31,32};
    for (int m : masks) chart.notes.push_back({1.+chart.notes.size(),m});
    Game game; game.reset(&chart,3);
    uint8_t b[64] = {1,128,128,128,128,8};
    for (int i = 0; i < 9; ++i) {
        b[5] = i%2 ? 0 : 4;
        b[46] = masks[i] & 31;
        assert(decode(b,64,s));
        auto e = edges.update(s,frets,true);
        assert(e.strummed);
        game.strum(i+1.,e.held,e.newFrets,false);
        assert(!edges.update(s,frets,true).strummed);
        assert(game.notesHit == i+1 && !game.overstrums);
    }
    assert(edges.update({},frets,false).held == 0);
    puts("PASS   tilt hysteresis and 9 notes through the actual scoring engine, including chords and open strum");
}
static void routingTests() {
    Input input;
    input.initial = 1;
    OrbisPadData analog{};
    bool guitar = false;
    auto poll = [&]() { nowUs += 2100; return input.poll(analog,guitar); };
    device[0].connected = 1; device[0].buttons = ORBIS_PAD_BUTTON_OPTIONS;
    device[1].connected = 1; device[1].buttons = ORBIS_PAD_BUTTON_UP;
    parsed.valid = 1; parsed.device = 1; parsed.normal = 1; parsed.solo = 16;
    parsed.whammy = 70; parsed.tilt = 119;
    State s = poll();
    assert(s.x == 128 && s.y == 128);
    assert(guitar && s.whammy == 70 && s.tilt == 119 && lanes(s.buttons,frets)==17);
    assert((s.buttons & strum) && (s.buttons & ORBIS_PAD_BUTTON_OPTIONS));
    device[0].buttons = 0;
    device[1].connected = 0;
    assert(poll().buttons == 0);
    device[1].connected = 1; device[1].buttons = intercepted | frets[0];
    assert(poll().buttons == 0);
    device[1] = {}; userCount = 2; nowUs += 1100000;
    device[3].connected = 1; device[3].buttons = frets[2];
    assert(lanes(poll().buttons,frets) == 21);
    failInfo = true; nowUs += 1100000;
    assert(lanes(poll().buttons,frets) == 4); failInfo = false;
    nowUs += 1100000;
    input.mode.store(Filtered); poll(); assert(filtered == 2);
    input.usb.status = Live; input.usb.state.buttons = frets[3];
    input.mode.store(Usb);
    assert(poll().buttons == frets[3] && input.live.usingUsb);
    input.mode.store(Auto);
    assert(lanes(poll().buttons,frets) == 21 && !input.live.usingUsb);
    readError = true;
    for (int i=0; i < 13; ++i) assert(poll().buttons == 0);
    readError = false; nowUs += 1100000;
    assert(lanes(poll().buttons,frets) == 21);
    userCount = 1; nowUs += 1100000; input.usb = {};
    assert(poll().buttons == 0 && !guitar);
    input.finish(); assert(opened == closed);
    Input recovery;
    recovery.initial = 1; failOpen = true;
    recovery.poll(analog,guitar); nowUs += 1200000; recovery.poll(analog,guitar);
    assert(recovery.live.ports[1].filtered && recovery.live.ports[1].handle == 1);
    int opens = opened;
    nowUs += 1200000; recovery.poll(analog,guitar);
    assert(opens == opened && recovery.live.ports[1].filtered);
    recovery.usb.status = Live;
    recovery.usb.state.buttons = frets[1];
    assert(recovery.poll(analog,guitar).buttons == frets[1] && recovery.live.usingUsb);
    device[0].buttons = intercepted;
    assert(!recovery.poll(analog,guitar).buttons);
    device[0].buttons = 0;
    device[1].connected = 1; device[1].buttons = ORBIS_PAD_BUTTON_DOWN;
    assert(recovery.poll(analog,guitar).buttons & ORBIS_PAD_BUTTON_DOWN);
    assert(!recovery.live.usingUsb && !recovery.wantUsb.load());
    recovery.finish(); failOpen = false;
    borrow = true;
    Input borrowed;
    borrowed.initial = 1; borrowed.poll(analog,guitar); borrowed.finish();
    assert(opened == closed);
    puts("PASS   standard + special, second account, parser fallback, USB selection, lost handles, unplug and borrowed handles");
}
// Exercise the USB worker synchronously without access to USB hardware.
static Input* worker;
static int reads, releases, closes, exits;
static bool claimFails;
static uint8_t fakeHandle;
static auto* usbHandle = reinterpret_cast<libusb_device_handle*>(&fakeHandle);
int32_t sceSysmoduleIsLoaded(OrbisSysModule) { return -1; }
int32_t sceSysmoduleLoadModule(OrbisSysModule m) { assert(m == ORBIS_SYSMODULE_USBD); return 0; }
int32_t sceUsbdInit() { return 0; }
int32_t sceUsbdExit() { ++exits; return 0; }
int32_t sceKernelUsleep(uint32_t) { worker->stop.store(true); return 0; }
libusb_device_handle* sceUsbdOpenDeviceWithVidPid(uint16_t v, uint16_t p) {
    assert(v == 0x0e6f && p == 0x024a); return usbHandle;
}
int32_t sceUsbdClaimInterface(libusb_device_handle* h, int32_t iface) {
    assert(h == usbHandle && iface == 3); return claimFails ? -6 : 0;
}
int32_t sceUsbdReleaseInterface(libusb_device_handle* h, int32_t iface) {
    assert(h == usbHandle && iface == 3); ++releases; return 0;
}
void sceUsbdClose(libusb_device_handle* h) { assert(h == usbHandle); ++closes; }
int32_t sceUsbdInterruptTransfer(libusb_device_handle* h, unsigned char ep, unsigned char* b,
                                 int32_t n, int32_t* done, uint32_t ms) {
    assert(h == usbHandle && ep == 0x81 && n == 64 && ms > 0 && ms <= 50);
    ++reads;
    if (reads == 1) {
        b[0] = 1; b[1] = b[2] = 128; b[5] = 4; b[47] = 9; *done = 64; return 0;
    }
    assert(worker->usb.status == Live && worker->usb.reports == 1);
    assert(worker->usb.state.buttons == (frets[0]|frets[3]|ORBIS_PAD_BUTTON_DOWN));
    nowUs += 160000;
    return int(0x80240007u);
}
static void readerTests() {
    Input good, busy;
    worker = &good; good.wantUsb.store(true); good.usbLoop();
    assert(reads == 3 && releases == 1 && closes == 1 && exits == 1);
    assert(good.usb.status == TransferError && !good.usb.state.buttons);
    claimFails = true;
    worker = &busy; busy.wantUsb.store(true); busy.usbLoop();
    assert(reads == 3 && releases == 1 && closes == 2 && exits == 2);
    assert(busy.usb.status == Busy);
    puts("PASS   USB interface and endpoint, report delivery, timeout release, busy device and cleanup");
}
int main() { reportTests(); playTests(); routingTests(); readerTests(); }
