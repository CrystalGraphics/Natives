// The Win32 clipboard. The retry count follows Chromium's ui/base/clipboard/clipboard_win.cc (BSD-3).
#ifdef _WIN32
#include <windows.h>
#include <cstring>
#include "win.h"

namespace desktop {
namespace {

/** A window of our own owns what we write: with none, SetClipboardData refuses. Its thread is the caller's. */
HWND owner() {
    static HWND window = nullptr;
    static DWORD thread = 0;
    if (!window || thread != GetCurrentThreadId() || !IsWindow(window)) {
        window = CreateWindowExW(0, L"STATIC", L"crystal_desktop", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                GetModuleHandleW(nullptr), nullptr);
        thread = GetCurrentThreadId();
    }
    return window;
}

/** Held by one program at a time, so it's asked for a few times. */
struct Open {
    bool held;

    Open() : held(false) {
        for (int attempt = 0; attempt < 5 && !held; attempt++) {
            if (attempt) Sleep(5);
            held = OpenClipboard(owner()) != 0;
        }
    }

    ~Open() {
        if (held) CloseClipboard();
    }
};

struct Clipboard : win::Source {
    std::vector<UINT> list() {
        std::vector<UINT> out;
        for (UINT format = EnumClipboardFormats(0); format; format = EnumClipboardFormats(format)) out.push_back(format);
        return out;
    }

    bool data(UINT format, Bytes& out) {
        HANDLE handle = GetClipboardData(format);
        if (!handle) return false;
        size_t size = GlobalSize(handle);
        if (size > win::LARGEST) return false;
        const uint8_t* locked = (const uint8_t*) GlobalLock(handle);
        if (!locked) return false;
        out.assign(locked, locked + size);
        GlobalUnlock(handle);
        return true;
    }
};

std::string stationName(HWINSTA station) {
    wchar_t name[256];
    DWORD bytes = 0;
    if (!station || !GetUserObjectInformationW(station, UOI_NAME, name, sizeof name, &bytes)) return "";
    return win::utf8(name, wcslen(name));
}

}

bool supported() {
    return true;
}

long long sequence() {
    return GetClipboardSequenceNumber();
}

std::vector<std::string> formats() {
    Open open;
    Clipboard clipboard;
    return open.held ? win::names(clipboard) : std::vector<std::string>();
}

bool read(const std::string& format, Bytes& out) {
    Open open;
    Clipboard clipboard;
    return open.held && win::decode(clipboard, format, out);
}

bool write(const std::vector<Form>& forms) {
    win::Natives natives;
    bool all = win::encode(forms, natives);
    Open open;
    if (!open.held || !EmptyClipboard()) return false;
    for (size_t i = 0; i < natives.size(); i++) {
        HGLOBAL global = win::global(natives[i].second.data(), natives[i].second.size());
        // The system owns it once it's taken
        if (global && SetClipboardData(natives[i].first, global)) continue;
        if (global) GlobalFree(global);
        all = false;
    }
    return all;
}

std::string station() {
    return stationName(GetProcessWindowStation());
}

std::string isolate() {
    HWINSTA made = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    if (!made || !SetProcessWindowStation(made)) return "";
    HDESK desk = CreateDesktopW(L"crystal_desktop_test", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) return "";
    return station();
}

}
#endif
