// SPDX-License-Identifier: GPL-3.0
// Single-player PS4 input. Only the poll thread touches Pad handles. The USB
// worker does blocking transfers separately, never on the mixer or render thread.
#pragma once
#include "riffmaster.h"
#include <orbis/Sysmodule.h>
#include <orbis/Usbd.h>
#include <orbis/UserService.h>
#include <orbis/Pad.h>
#include <orbis/libkernel.h>
#include <atomic>
#include <pthread.h>

namespace riff {
enum Mode { Auto, Pad, Filtered, Usb, ModeCount };
constexpr const char* modeLabel[] = {"AUTO", "PAD", "PAD + ID", "USB"};
enum UsbStatus { Idle, ModuleError, InitError, Searching, Busy, Reading, Live, BadPacket, TransferError, ThreadError };
constexpr const char* usbLabel[] = {"STANDBY","MODULE","INIT","NO RECEIVER","CLAIM FAILED","WAITING","LIVE","BAD REPORT","READ ERROR","THREAD ERROR"};
struct UsbSample {
    State state{};
    UsbStatus status = Idle;
    int result = 0;
    uint32_t reports = 0;
};
// OpenOrbis names these arrays ext and unknown. Only inspect the bounded
// extension and device-unique payloads described by the PS4 Pad layout.
// A payload is NOT itself a USB report. Accept a candidate only after its
// two independent masks agree with the actual buttons on distinct chords.
static_assert(offsetof(OrbisPadData,ext)==88 && offsetof(OrbisPadData,unknown)==105);
struct Payload {
    int offset=-1;
    uint8_t first[9]{};
    bool read(const uint8_t* bytes,int len,int capacity,int mask,bool modifier,
              State& s,TiltSource source) {
        if(len<4 || len>capacity)return false;
        int found=-1;
        for(int i=0;i+4<=len;++i){
            if(offset>=0 && i!=offset)continue;
            const auto* b=bytes+i; // whammy, tilt, main, solo
            if((b[2]|b[3])!=mask || (b[3] && !modifier && offset<0)){
                first[i]=0; continue;
            }
            if(offset<0){
                if(!mask || (modifier && !b[3]))continue;
                // A repeated sample is not independent evidence. Two
                // colours, or both rows reporting the same bit, suffice.
                if(!(b[2]&b[3]) && (!first[i] || first[i]==mask)){
                    first[i]=mask; continue;
                }
            }
            if(found>=0)return false;
            found=i;
        }
        if(found<0)return false;
        offset=found;
        s.whammy=bytes[found];s.tilt=bytes[found+1];
        s.normal=bytes[found+2];s.solo=bytes[found+3];
        s.tiltSource=source;
        return true;
    }
};
struct GuitarLink {
    RowHistory rows;
    Payload unique,extension;
    bool axes=false, classAxes=false, split=false, extended=false;
    int extResult=-1;
    uint64_t nextProbe=0;
    uint8_t uniqueLength=0,extensionLength=0;
};
struct Port {
    GuitarLink link{};
    int uid = -1, type = 0, handle = -1, openResult = 0, result = 0;
    int device = -1, connection = -1, parse = -1;
    bool owned = false, connected = false, filtered = false;
    unsigned errors = 0;
    uint32_t raw = 0;
    uint8_t count = 0;
    bool special() const { return type == ORBIS_PAD_PORT_TYPE_SPECIAL; }
    void close() {
        if (owned && handle >= 0) scePadClose(handle);
        *this = {};
    }
    void open(int user, int kind, bool useId) {
        if (handle >= 0 && uid == user && type == kind && filtered == useId) return;
        close();
        if (user < 0) return;
        uid = user; type = kind; filtered = useId;
        if (useId) {
            OrbisPadExtParam filter{};
            filter.vendorId = vendor;
            filter.productId = filter.productId_2 = product;
            openResult = scePadOpenExt(user, kind, 0, &filter);
        } else openResult = scePadOpen(user, kind, 0, nullptr);
        owned = openResult >= 0;
        handle = uint32_t(openResult) == ORBIS_PAD_ERROR_ALREADY_OPENED
                 ? scePadGetHandle(user, kind, 0) : openResult;
    }
    bool read(OrbisPadData& pd, bool refresh) {
        raw = 0;
        if (handle < 0) return false;
        result = scePadReadState(handle, &pd);
        if (result != 0 || !pd.connected || (pd.buttons & intercepted)) {
            connected = false; link={};
            if (result != 0 && uint32_t(result) != ORBIS_PAD_ERROR_DEVICE_NOT_CONNECTED && ++errors >= 12) {
                if (owned) scePadClose(handle);
                owned = false; handle = -1;
            }
            return false;
        }
        if (!connected || refresh || pd.count != count) {
            if(!connected || pd.count!=count)link={};
            OrbisPadInformation info{};
            if (scePadGetControllerInformation(handle, &info) == 0) {
                device = info.deviceClass; connection = info.connectionType;
            } else device = connection = -1;
        }
        errors = 0; connected = true; count = pd.count; raw = pd.buttons;
        return true;
    }
};
// OpenOrbis 0.5.4 exports the parser but leaves its parameter list unspecified.
// Use the PS4 class-data layout documented by shadPS4 (pad.h), with extra room
// for reserved fields. Only use valid guitar replies. Button aliases still work
// when the system does not provide class data.
struct ClassReport {
    int32_t device;
    uint8_t valid, padding[3], tone, whammy, tilt, normal, solo, reserved[51];
};
static_assert(offsetof(ClassReport, normal) == 11 && sizeof(ClassReport) == 64);
extern "C" int parseClass(int, const OrbisPadData*, ClassReport*) __asm__("scePadDeviceClassParseData");
inline State guitarData(Port& port, const OrbisPadData& pd) {
    State s;
    // L3 can be the solo modifier. Keep it out of the analog click handler.
    s.buttons = pd.buttons & ~uint32_t(ORBIS_PAD_BUTTON_L3);
    // Some special ports leave all analog fields zero at rest.
    if (pd.leftStick.x || pd.leftStick.y) { s.x = pd.leftStick.x; s.y = pd.leftStick.y; }
    auto& link=port.link;
    const bool modifier=pd.buttons & ORBIS_PAD_BUTTON_L3;
    const int aliases=lanes(s.buttons,frets);
    ClassReport c{};
    port.parse=parseClass(port.handle,&pd,&c);
    auto valid=[](const ClassReport& r,int rc){
        return rc==0 && r.valid && r.device==ORBIS_PAD_DEVICE_CLASS_GUITAR;
    };
    bool parsed=valid(c,port.parse);
    if(!parsed)c={};
    // Some firmware gives the class tag but leaves the fields zero. Probe
    // the extended reader without dropping ordinary digital input on errors.
    OrbisPadData extra{};
    const OrbisPadData* data=&pd;
    const uint64_t now=sceKernelGetProcessTime();
    if((!link.axes || !link.split || link.extended) && now>=link.nextProbe){
        link.extResult=scePadReadStateExt(port.handle,&extra);
        if(link.extResult!=0 || !extra.connected){
            link.extended=false;
            link.nextProbe=now+1000000;
        }else if(!(extra.buttons&intercepted) && lanes(extra.buttons,frets)==aliases &&
                 !((pd.buttons^extra.buttons)&ORBIS_PAD_BUTTON_L3)){
            ClassReport other{};
            int rc=parseClass(port.handle,&extra,&other);
            if(valid(other,rc)){
                // A partial reply must not erase good fields from the other reader.
                if(!(c.normal|c.solo) && (other.normal|other.solo)){
                    c.normal=other.normal;c.solo=other.solo;
                    link.extended=true;
                }
                if(!(c.whammy|c.tilt) && (other.whammy|other.tilt)){
                    c.whammy=other.whammy;c.tilt=other.tilt;
                    link.extended=true;
                }
                parsed=true;
            }
            if((extra.unknown[2] && !pd.unknown[2]) || (extra.ext[5] && !pd.ext[5])){
                data=&extra;link.extended=true;
            }
            if(!link.extended)link.nextProbe=now+100000;
        }
    }
    link.uniqueLength=data->unknown[2];
    link.extensionLength=data->ext[5];
    if(parsed && (c.whammy || c.tilt))link.classAxes=true;
    const bool classRows=parsed && (c.normal || c.solo || (!aliases && link.split));
    bool payload=false;
    if(!link.classAxes || !classRows){
        payload=link.unique.read(data->unknown+3,link.uniqueLength,12,aliases,modifier,s,UniqueTilt) ||
                link.extension.read(data->ext+6,link.extensionLength,10,aliases,modifier,s,ExtensionTilt);
    }
    if(classRows && (!payload || (c.normal&c.solo))){
        s.normal=c.normal&31;s.solo=c.solo&31;
    }
    if(parsed && link.classAxes){
        s.whammy=c.whammy;s.tilt=c.tilt;
        s.tiltSource=PadTilt;
    }
    if(s.whammy || s.tilt)link.axes=true;
    if(s.normal || s.solo)link.split=true;
    s.buttons|=fretButtons(s.normal|s.solo);
    link.rows.apply(s,modifier,payload || classRows);
    return s;
}

constexpr int users = ORBIS_USER_SERVICE_MAX_LOGIN_USERS;
struct Snapshot {
    Port ports[users * 2]{};
    UsbSample usb{};
    State merged{};
    uint32_t last = 0, up = 0, down = 0;
    int padInit = 0, list = 0, worker = 0;
    int standard = 0, special = 0, guitars = 0;
    bool usingUsb = false, tiltArmed = false;
    unsigned tiltFires = 0;
};
struct Input {
    std::atomic<int> mode{Auto};
    std::atomic<bool> stop{false}, wantUsb{false};
    pthread_t usbThread{}, inputThread{};
    bool hasUsbThread = false, hasInputThread = false;
    int initial = -1;
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    Snapshot live{}, display{};
    UsbSample usb{};

    Snapshot snapshot() {
        pthread_mutex_lock(&lock);
        Snapshot copy = display;
        pthread_mutex_unlock(&lock);
        return copy;
    }
    void publish(const UsbSample& data) {
        pthread_mutex_lock(&lock);
        usb = data;
        pthread_mutex_unlock(&lock);
    }
    void delay(int ms) {
        for (int i = 0; i < ms && !stop.load(); i += 25) sceKernelUsleep(25000);
    }
    void usbLoop() {
        UsbSample sample;
        bool initialized = false;
        while (!stop.load()) {
            if (!wantUsb.load()) {
                sample.status = Idle; sample.result = 0; sample.state = {};
                publish(sample); delay(100); continue;
            }
            if (!initialized) {
                if (sceSysmoduleIsLoaded(ORBIS_SYSMODULE_USBD) != 0 &&
                    (sample.result = sceSysmoduleLoadModule(ORBIS_SYSMODULE_USBD)) < 0) {
                    sample.status = ModuleError; publish(sample); return;
                }
                sample.result = sceUsbdInit();
                if (sample.result < 0) { sample.status = InitError; publish(sample); return; }
                initialized = true;
            }
            // PDP 0e6f:024a only. Interface 3 is HID; 0-2 are headset audio.
            // Do not detach a driver, reset the device or send output reports.
            auto h = sceUsbdOpenDeviceWithVidPid(vendor, product);
            if (!h) {
                sample.status = Searching; sample.result = 0; publish(sample); delay(1400); continue;
            }
            constexpr int iface = 3;
            sample.result = sceUsbdClaimInterface(h, iface);
            if (sample.result < 0) {
                sample.status = Busy; publish(sample); sceUsbdClose(h); delay(1800); continue;
            }
            sample.status = Reading; publish(sample);
            RowHistory rows;
            uint64_t good = sceKernelGetProcessTime();
            while (!stop.load() && wantUsb.load()) {
                uint8_t b[64]{}; int n = 0;
                int rc = sceUsbdInterruptTransfer(h, 0x81, b, sizeof b, &n, 30);
                if (rc == -7 || uint32_t(rc) == 0x80240007u) {
                    if (sceKernelGetProcessTime() - good < 300000) continue;
                    sample.status = TransferError; sample.result = rc; break;
                }
                if (rc != 0) { sample.status = TransferError; sample.result = rc; break; }
                if (!decode(b, n, sample.state, &rows)) {
                    sample.status = BadPacket; sample.result = n; break;
                }
                good = sceKernelGetProcessTime();
                sample.status = Live; sample.result = 0; ++sample.reports;
                publish(sample);
            }
            sample.state = {};
            if (sample.status == Live || sample.status == Reading) sample.status = Idle;
            publish(sample);
            sceUsbdReleaseInterface(h, iface);
            sceUsbdClose(h);
            delay(900);
        }
        if (initialized) sceUsbdExit();
    }

    void refreshUsers(Mode m) {
        int ids[users];
        for (auto& id : ids) id = -1;
        int count = 0;
        OrbisUserServiceLoginUserIdList list{};
        live.list = sceUserServiceGetLoginUserIdList(&list);
        if (live.list == 0) {
            for (int id : list.userId) if (id == initial && id >= 0) { ids[count++] = id; break; }
            for (int id : list.userId) {
                if (id < 0 || id == initial || id == ORBIS_USER_SERVICE_USER_ID_SYSTEM) continue;
                bool known = false;
                for (int k = 0; k < count; ++k) known |= id == ids[k];
                if (!known && count < users) ids[count++] = id;
            }
        }
        if (!count) ids[0] = initial;
        // Close moved slots first so a borrowed handle cannot be invalidated later.
        for (int i = 0; i < users * 2; ++i)
            if (live.ports[i].uid != ids[i/2]) live.ports[i].close();
        for (int i = 0; i < users; ++i) {
            live.ports[2*i].open(ids[i], ORBIS_PAD_PORT_TYPE_STANDARD, false);
            Port& special = live.ports[2*i+1];
            // Keep a working filtered handle across re-scans. Closing it every
            // second would lose the first frame of a held chord.
            bool filter = m == Filtered || (m == Auto && (
                          (special.handle >= 0 && special.filtered) ||
                          (special.handle < 0 && special.openResult < 0 && !special.filtered)));
            special.open(m == Usb ? -1 : ids[i], ORBIS_PAD_PORT_TYPE_SPECIAL, filter);
            if (m == Auto && filter && special.handle < 0) special.open(ids[i], ORBIS_PAD_PORT_TYPE_SPECIAL, false);
        }
    }
    uint64_t nextRefresh = 0, started = 0, lastGuitar = 0;
    int lastMode = -1;
    State poll(OrbisPadData& sticks, bool& isGuitar) {
        uint64_t now = sceKernelGetProcessTime();
        Mode m = Mode(mode.load());
        if (!started) started = now;
        bool refresh = now >= nextRefresh || int(m) != lastMode;
        if (refresh) {
            refreshUsers(m);
            nextRefresh = now + 1000000; lastMode = m;
        }
        State s{};
        sticks = {};
        sticks.leftStick = sticks.rightStick = {128,128};
        live.standard = live.special = live.guitars = 0;
        pthread_mutex_lock(&lock);
        live.usb = usb;
        pthread_mutex_unlock(&lock);
        isGuitar = false;
        bool havePad = false, interceptedNow = false;
        State native{};
        bool usable=false;
        for (Port& p : live.ports) {
            if (p.handle < 0) continue;
            OrbisPadData pd{};
            if (!p.read(pd, refresh)) {
                interceptedNow |= (pd.buttons & intercepted) != 0;
                continue;
            }
            if (p.special()) ++live.special; else ++live.standard;
            bool instrument = p.device == ORBIS_PAD_DEVICE_CLASS_GUITAR || p.special();
            if (instrument) {
                if (p.device == ORBIS_PAD_DEVICE_CLASS_GUITAR) ++live.guitars;
                if (m == Usb) continue;
                State g = guitarData(p, pd);
                // Class identity alone does not prove analog or split-row support.
                usable |= p.link.axes && p.link.split && g.tiltSource!=NoTilt;
                native.split |= g.split;
                native.buttons |= g.buttons;
                native.normal |= g.normal;
                native.solo |= g.solo;
                native.whammy = std::max(native.whammy, g.whammy);
                if (g.tiltSource != NoTilt) {
                    native.tiltSource = g.tiltSource;
                    native.tilt = std::max(native.tilt, g.tilt);
                }
                native.x = g.x; native.y = g.y;
                isGuitar = true;
            } else {
                s.buttons |= pd.buttons;
                if (!havePad) sticks = pd;
                havePad = true;
            }
        }
        // Give the OS first chance. Never double-count a report from both drivers.
        if(usable)lastGuitar=now;
        bool tryUsb = m == Usb || (m == Auto && !usable && now - started > 2000000 &&
                                   (!lastGuitar || now - lastGuitar > 5000000));
        wantUsb.store(tryUsb);
        live.usingUsb = tryUsb && !interceptedNow && live.usb.status == Live;
        // Keep digital Pad working during a USB probe. Once live use one
        // guitar report path, plus buttons from a separate standard pad.
        const auto padButtons = s.buttons;
        s = live.usingUsb ? live.usb.state : native;
        s.buttons |= padButtons;
        isGuitar |= live.usingUsb;
        live.merged = s;
        if (s.buttons) live.last = s.buttons;
        return s;
    }
    void show(const Edges::Event& e, bool armed) {
        const uint32_t pressed = e.pressed;
        live.tiltArmed = armed;
        if (e.tilted) ++live.tiltFires;
        if (pressed & ORBIS_PAD_BUTTON_UP) ++live.up;
        if (pressed & ORBIS_PAD_BUTTON_DOWN) ++live.down;
        pthread_mutex_lock(&lock);
        display = live;
        pthread_mutex_unlock(&lock);
    }
    void start(int uid, void* (*reader)(void*)) {
        initial = uid;
        live.padInit = scePadInit();
        hasUsbThread = pthread_create(&usbThread, nullptr, [](void* arg)->void* {
            static_cast<Input*>(arg)->usbLoop(); return nullptr;
        }, this) == 0;
        if (!hasUsbThread) usb.status = ThreadError;
        int rc = pthread_create(&inputThread, nullptr, reader, nullptr);
        hasInputThread = rc == 0;
        if (rc) display.worker = rc;
    }
    void finish() {
        stop.store(true);
        if (hasInputThread) pthread_join(inputThread, nullptr);
        if (hasUsbThread) pthread_join(usbThread, nullptr);
        for (auto& p : live.ports) p.close();
    }
};
} // namespace riff
