// Now Playing: the card in Control Centre and the keyboard's media keys, through MediaPlayer.framework. Follows
// Chromium's components/system_media_controls/mac/now_playing_info_center_delegate_cocoa.mm (BSD-3-Clause).
#ifdef __APPLE__
#include <deque>
#include <mutex>
#include "desktop.h"
#include "mac.h"

namespace desktop {
namespace {

using mac::id;
using mac::SEL;
using mac::send;

std::mutex lock;
std::deque<MediaPress> presses;     // guarded by lock: the commands arrive on the main thread
bool playing = false;
id target = nullptr;
void* framework = nullptr;

void press(int button, double position) {
    std::lock_guard<std::mutex> held(lock);
    if (presses.size() < 32) presses.push_back({button, position});
}

// MPRemoteCommandHandlerStatusSuccess is 0
long onPlay(id, SEL, id) { press(MEDIA_PLAY, 0); return 0; }
long onPause(id, SEL, id) { press(MEDIA_PAUSE, 0); return 0; }
long onToggle(id, SEL, id) { press(playing ? MEDIA_PAUSE : MEDIA_PLAY, 0); return 0; }
long onStop(id, SEL, id) { press(MEDIA_STOP, 0); return 0; }
long onSeek(id, SEL, id event) {
    press(MEDIA_SEEK, send<double>(event, "positionTime"));
    return 0;
}

/* The object the commands call: a class made at run time, since there are no blocks to hand them */
bool attach() {
    if (target) return true;
    if (!mac::runtime().loaded) return false;
    framework = dlopen("/System/Library/Frameworks/MediaPlayer.framework/MediaPlayer", RTLD_LAZY | RTLD_GLOBAL);
    void* objc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_LAZY);
    if (!framework || !objc) return false;
    auto allocate = (id (*)(id, const char*, unsigned long)) dlsym(objc, "objc_allocateClassPair");
    auto method = (bool (*)(id, SEL, void*, const char*)) dlsym(objc, "class_addMethod");
    auto done = (void (*)(id)) dlsym(objc, "objc_registerClassPair");
    id commands = send<id>(mac::named("MPRemoteCommandCenter"), "sharedCommandCenter");
    if (!allocate || !method || !done || !commands) return false;

    id type = allocate(mac::named("NSObject"), "CrystalDesktopMediaCommands", 0);
    if (!type) return false;
    struct { const char* selector; void* call; const char* command; } handlers[] = {
            {"play:", (void*) onPlay, "playCommand"},
            {"pause:", (void*) onPause, "pauseCommand"},
            {"toggle:", (void*) onToggle, "togglePlayPauseCommand"},
            {"stop:", (void*) onStop, "stopCommand"},
            {"seek:", (void*) onSeek, "changePlaybackPositionCommand"},
    };
    for (const auto& each : handlers) method(type, mac::runtime().selector(each.selector), each.call, "q@:@");
    done(type);
    target = send<id>(send<id>(type, "alloc"), "init");
    for (const auto& each : handlers) {
        id command = send<id>(commands, each.command);
        send<void>(command, "addTarget:action:", target, mac::runtime().selector(each.selector));
    }
    return true;
}

/* A key of the framework's own, an NSString it exports */
id key(const char* name) {
    id* at = (id*) dlsym(framework, name);
    return at ? *at : nullptr;
}

void set(id info, const char* name, id value) {
    id at = key(name);
    if (at && value) send<void>(info, "setObject:forKey:", value, at);
}

id number(double n) {
    return send<id>(mac::named("NSNumber"), "numberWithDouble:", n);
}

}

bool mediaShow(intptr_t, const MediaShowing& showing) {
    if (!attach()) return false;
    mac::Pool pool;
    playing = showing.playing;
    id info = send<id>(mac::named("NSMutableDictionary"), "dictionary");
    set(info, "MPMediaItemPropertyTitle", mac::string(showing.title));
    set(info, "MPMediaItemPropertyArtist", mac::string(showing.artist));
    set(info, "MPNowPlayingInfoPropertyElapsedPlaybackTime", number(showing.position));
    set(info, "MPNowPlayingInfoPropertyPlaybackRate", number(showing.playing ? 1 : 0));
    if (showing.duration > 0) set(info, "MPMediaItemPropertyPlaybackDuration", number(showing.duration));
    id center = send<id>(mac::named("MPNowPlayingInfoCenter"), "defaultCenter");
    send<void>(center, "setNowPlayingInfo:", info);
    // MPNowPlayingPlaybackState: playing 1, paused 2
    send<void>(center, "setPlaybackState:", (long) (showing.playing ? 1 : 2));
    return true;
}

// MPMediaItemArtwork takes a block, which this build has no compiler for
bool mediaArtwork(intptr_t, const std::string&) { return false; }

void mediaClear() {
    if (!target) return;
    mac::Pool pool;
    id center = send<id>(mac::named("MPNowPlayingInfoCenter"), "defaultCenter");
    send<void>(center, "setNowPlayingInfo:", (id) nullptr);
    send<void>(center, "setPlaybackState:", (long) 3);
    std::lock_guard<std::mutex> held(lock);
    presses.clear();
}

bool mediaPoll(MediaPress& out) {
    std::lock_guard<std::mutex> held(lock);
    if (presses.empty()) return false;
    out = presses.front();
    presses.pop_front();
    return true;
}

}
#endif
