// Keeping the machine or its screen awake while something plays. After Chromium's services/device/wake_lock
// (power_save_blocker_win.cc, _mac.cc, _linux.cc; BSD-3-Clause).
#include "desktop.h"

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <cstdint>
#else
#include "dbus.h"
#endif

namespace desktop {

#if defined(_WIN32)

bool keepAwake(int level) {
    // A request of our own rather than SetThreadExecutionState, which holds only as long as the thread that said it
    static HANDLE request = nullptr;
    static bool system = false, display = false;
    if (!request) {
        REASON_CONTEXT reason = {};
        reason.Version = POWER_REQUEST_CONTEXT_VERSION;
        reason.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
        static wchar_t text[] = L"Playing media";
        reason.Reason.SimpleReasonString = text;
        request = PowerCreateRequest(&reason);
        if (request == INVALID_HANDLE_VALUE) request = nullptr;
    }
    if (!request) return level == AWAKE_NOT;
    bool wantSystem = level >= AWAKE_SYSTEM, wantDisplay = level >= AWAKE_DISPLAY;
    if (wantSystem != system) {
        if (wantSystem) PowerSetRequest(request, PowerRequestSystemRequired);
        else PowerClearRequest(request, PowerRequestSystemRequired);
        system = wantSystem;
    }
    if (wantDisplay != display) {
        if (wantDisplay) PowerSetRequest(request, PowerRequestDisplayRequired);
        else PowerClearRequest(request, PowerRequestDisplayRequired);
        display = wantDisplay;
    }
    return true;
}

#elif defined(__APPLE__)

bool keepAwake(int level) {
    typedef const void* CFString;
    static CFString (*make)(const void*, const char*, uint32_t) = nullptr;
    static int (*create)(CFString, uint32_t, CFString, uint32_t*) = nullptr;
    static int (*release)(uint32_t) = nullptr;
    static uint32_t held = 0;
    static int at = AWAKE_NOT;
    if (!make) {
        void* core = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
        void* io = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_LAZY);
        if (!core || !io) return level == AWAKE_NOT;
        create = (int (*)(CFString, uint32_t, CFString, uint32_t*)) dlsym(io, "IOPMAssertionCreateWithName");
        release = (int (*)(uint32_t)) dlsym(io, "IOPMAssertionRelease");
        make = (CFString (*)(const void*, const char*, uint32_t)) dlsym(core, "CFStringCreateWithCString");
        if (!create || !release) make = nullptr;
        if (!make) return level == AWAKE_NOT;
    }
    if (level == at) return true;
    if (held) release(held);
    held = 0;
    at = level;
    if (level == AWAKE_NOT) return true;
    const uint32_t utf8 = 0x08000100, on = 255;
    // The two strings live as long as the process: there are only these
    static CFString display = make(nullptr, "PreventUserIdleDisplaySleep", utf8);
    static CFString system = make(nullptr, "PreventUserIdleSystemSleep", utf8);
    static CFString name = make(nullptr, "Playing media", utf8);
    return create(level >= AWAKE_DISPLAY ? display : system, on, name, &held) == 0;
}

#else

namespace {

/* One inhibition: the service's answer to Inhibit, given back to UnInhibit */
struct Inhibit {
    const char* service;
    const char* object;
    unsigned cookie;
    bool held;

    void set(Connection* bus, bool on) {
        if (on == held) return;
        Message* call = dbus().new_method_call(service, object, service, on ? "Inhibit" : "UnInhibit");
        Iter to;
        dbus().init_append(call, &to);
        if (on) {
            string(&to, "CrystalGraphics");
            string(&to, "Playing media");
        } else {
            dbus().append_basic(&to, 'u', &cookie);
        }
        Error error;
        dbus().error_init(&error);
        Message* reply = dbus().send_with_reply_and_block(bus, call, 500, &error);
        dbus().error_free(&error);
        dbus().message_unref(call);
        held = false;
        if (!reply) return;
        Iter from;
        if (on && dbus().iter_init(reply, &from) && dbus().get_arg_type(&from) == 'u') {
            dbus().get_basic(&from, &cookie);
            held = true;
        }
        dbus().message_unref(reply);
    }
};

}

bool keepAwake(int level) {
    // Kept open: a service drops an inhibition whose connection goes
    static Connection* bus = nullptr;
    static Inhibit screen = {"org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", 0, false};
    static Inhibit power = {"org.freedesktop.PowerManagement.Inhibit", "/org/freedesktop/PowerManagement/Inhibit", 0, false};
    if (!bus) {
        if (level == AWAKE_NOT || !dbus().loaded) return level == AWAKE_NOT;
        Error error;
        dbus().error_init(&error);
        bus = dbus().bus_get_private(0, &error);
        dbus().error_free(&error);
        if (!bus) return false;
        dbus().set_exit_on_disconnect(bus, 0);
    }
    screen.set(bus, level >= AWAKE_DISPLAY);
    power.set(bus, level >= AWAKE_SYSTEM);
    return level == AWAKE_NOT || screen.held || power.held;
}

#endif

}
