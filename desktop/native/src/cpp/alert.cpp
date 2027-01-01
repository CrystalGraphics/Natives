// The system's own sounds. The alert: Windows' Default Beep, which a blocked dialog plays there, macOS' alert, X11's
// bell. Pinning: Windows' two files that PowerToys' Always On Top plays.
#include "desktop.h"
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#elif defined(__APPLE__)
#include "mac.h"
#else
#include "x11.h"
#endif

namespace desktop {

void alert() {
#ifdef _WIN32
    MessageBeep(MB_OK);
#elif defined(__APPLE__)
    if (!mac::runtime().loaded) return;   // loads AppKit, which holds NSBeep
    static void (*beep)() = (void (*)()) dlsym(RTLD_DEFAULT, "NSBeep");
    if (beep) beep();
#else
    x11::Connection* on = x11::shared();
    if (!on) return;
    on->run([on] {
        x11::x.XBell(on->display, 0);   // the desktop's own volume
        x11::x.XFlush(on->display);
    });
#endif
}

void pinSound(bool pinned) {
#ifdef _WIN32
    // Found under the Windows folder; silent rather than the default beep where the file is gone
    PlaySoundW(pinned ? L"Media\\Speech On.wav" : L"Media\\Speech Sleep.wav", nullptr,
               SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
#else
    (void) pinned;
#endif
}

}
