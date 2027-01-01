// The session's media controls: an MPRIS player on D-Bus, which GNOME, KDE and the media keys drive. Follows Chromium's
// components/system_media_controls/linux/system_media_controls_linux.cc (BSD-3-Clause) and the MPRIS 2.2 specification.
#ifdef __linux__
#include <time.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include "dbus.h"
#include "desktop.h"

namespace desktop {
namespace {

const char* const OBJECT = "/org/mpris/MediaPlayer2";
const char* const ROOT = "org.mpris.MediaPlayer2";
const char* const PLAYER = "org.mpris.MediaPlayer2.Player";
const char* const PROPERTIES = "org.freedesktop.DBus.Properties";
const char* const TRACK = "/org/mpris/MediaPlayer2/CrystalGraphics/Track";

std::mutex lock;                    // guards everything below
Connection* connection = nullptr;
MediaShowing now = {};
bool showing = false;
double shownAt = 0;
std::deque<MediaPress> presses;

double seconds() {
    timespec at;
    clock_gettime(CLOCK_MONOTONIC, &at);
    return at.tv_sec + at.tv_nsec / 1e9;
}

double position() {
    double at = now.position + (showing && now.playing ? seconds() - shownAt : 0);
    return now.duration > 0 && at > now.duration ? now.duration : at;
}

void press(int button, double at) {
    if (presses.size() < 32) presses.push_back({button, at});
}

bool open() {
    if (connection) return true;
    if (!dbus().loaded) return false;
    Error error;
    dbus().error_init(&error);
    connection = dbus().bus_get_private(0 /* the session bus */, &error);
    dbus().error_free(&error);
    if (!connection) return false;
    dbus().set_exit_on_disconnect(connection, 0);
    char name[96];
    snprintf(name, sizeof name, "org.mpris.MediaPlayer2.crystalgraphics.instance%d", (int) getpid());
    dbus().error_init(&error);
    dbus().request_name(connection, name, 4 /* do not queue */, &error);
    dbus().error_free(&error);
    return true;
}

/* A variant holding one basic value */
void value(Iter* to, char type, const void* at) {
    const char signature[2] = {type, 0};
    Iter variant;
    dbus().open_container(to, 'v', signature, &variant);
    dbus().append_basic(&variant, type, at);
    dbus().close_container(to, &variant);
}

void entry(Iter* array, const char* key, char type, const void* at) {
    Iter pair;
    dbus().open_container(array, 'e', nullptr, &pair);
    string(&pair, key);
    value(&pair, type, at);
    dbus().close_container(array, &pair);
}

void strings(Iter* to, const std::string* one) {
    Iter variant, list;
    dbus().open_container(to, 'v', "as", &variant);
    dbus().open_container(&variant, 'a', "s", &list);
    if (one) string(&list, *one);
    dbus().close_container(&variant, &list);
    dbus().close_container(to, &variant);
}

void metadata(Iter* to) {
    Iter variant, inner;
    dbus().open_container(to, 'v', "a{sv}", &variant);
    dbus().open_container(&variant, 'a', "{sv}", &inner);
    if (showing) {
        const char* track = TRACK;
        entry(&inner, "mpris:trackid", 'o', &track);
        if (now.duration > 0) {
            long long length = (long long) (now.duration * 1e6);
            entry(&inner, "mpris:length", 'x', &length);
        }
        const char* title = now.title.c_str();
        entry(&inner, "xesam:title", 's', &title);
        if (!now.artist.empty()) {
            Iter pair;
            dbus().open_container(&inner, 'e', nullptr, &pair);
            string(&pair, "xesam:artist");
            strings(&pair, &now.artist);
            dbus().close_container(&inner, &pair);
        }
    }
    dbus().close_container(&variant, &inner);
    dbus().close_container(to, &variant);
}

const char* const ROOT_PROPERTIES[] = {"CanQuit", "CanRaise", "HasTrackList", "Identity", "SupportedUriSchemes",
        "SupportedMimeTypes"};
const char* const PLAYER_PROPERTIES[] = {"PlaybackStatus", "Rate", "MinimumRate", "MaximumRate", "Volume", "Position",
        "Metadata", "CanGoNext", "CanGoPrevious", "CanPlay", "CanPause", "CanSeek", "CanControl"};

void flag(Iter* to, bool on) {
    unsigned b = on;
    value(to, 'b', &b);
}

void words(Iter* to, const char* text) {
    value(to, 's', &text);
}

/* Writes one property's variant into {@code to}; false for a name the interface hasn't */
bool property(Iter* to, const char* interface, const char* name) {
    const std::string is = name;
    if (!strcmp(interface, ROOT)) {
        if (is == "CanQuit" || is == "CanRaise" || is == "HasTrackList") flag(to, false);
        else if (is == "Identity") words(to, "CrystalGraphics");
        else if (is == "SupportedUriSchemes" || is == "SupportedMimeTypes") strings(to, nullptr);
        else return false;
        return true;
    }
    if (strcmp(interface, PLAYER)) return false;
    if (is == "PlaybackStatus") words(to, !showing ? "Stopped" : now.playing ? "Playing" : "Paused");
    else if (is == "Rate" || is == "MinimumRate" || is == "MaximumRate" || is == "Volume") {
        double one = 1;
        value(to, 'd', &one);
    } else if (is == "Position") {
        long long at = (long long) (position() * 1e6);
        value(to, 'x', &at);
    } else if (is == "Metadata") metadata(to);
    else if (is == "CanGoNext" || is == "CanGoPrevious") flag(to, false);
    else if (is == "CanPlay" || is == "CanPause") flag(to, showing);
    else if (is == "CanSeek") flag(to, showing && now.duration > 0);
    else if (is == "CanControl") flag(to, true);
    else return false;
    return true;
}

void properties(Iter* to, const char* interface) {
    Iter array;
    dbus().open_container(to, 'a', "{sv}", &array);
    bool root = !strcmp(interface, ROOT), player = !strcmp(interface, PLAYER);
    const char* const* names = root ? ROOT_PROPERTIES : PLAYER_PROPERTIES;
    int count = root ? 6 : player ? 13 : 0;
    for (int i = 0; i < count; i++) {
        Iter pair;
        dbus().open_container(&array, 'e', nullptr, &pair);
        string(&pair, names[i]);
        property(&pair, interface, names[i]);
        dbus().close_container(&array, &pair);
    }
    dbus().close_container(to, &array);
}

void send(Message* message) {
    dbus().send(connection, message, nullptr);
    dbus().message_unref(message);
}

void changed() {
    Message* signal = dbus().new_signal(OBJECT, PROPERTIES, "PropertiesChanged");
    Iter to, invalidated;
    dbus().init_append(signal, &to);
    string(&to, PLAYER);
    properties(&to, PLAYER);
    dbus().open_container(&to, 'a', "s", &invalidated);
    dbus().close_container(&to, &invalidated);
    send(signal);
    dbus().flush(connection);
}

bool next(Iter* from, int type, void* out) {
    if (dbus().get_arg_type(from) != type) return false;
    dbus().get_basic(from, out);
    dbus().next(from);
    return true;
}

/* One call: answered, and what it asks for kept as a press */
void handle(Message* call) {
    const char* interface = dbus().get_interface(call);
    const char* member = dbus().get_member(call);
    const char* path = dbus().get_path(call);
    if (!interface || !member || !path || strcmp(path, OBJECT)) return;
    Message* reply = dbus().new_method_return(call);
    Iter from, to;
    bool read = dbus().iter_init(call, &from);
    dbus().init_append(reply, &to);
    if (!strcmp(interface, PROPERTIES)) {
        const char* of = "";
        const char* name = "";
        if (read) next(&from, 's', &of);
        if (!strcmp(member, "GetAll")) {
            properties(&to, of);
        } else if (!strcmp(member, "Get") && next(&from, 's', &name)) {
            if (!property(&to, of, name)) {
                dbus().message_unref(reply);
                reply = dbus().new_error(call, "org.freedesktop.DBus.Error.UnknownProperty", name);
            }
        }
    } else if (!strcmp(interface, PLAYER)) {
        if (!strcmp(member, "Play")) press(MEDIA_PLAY, 0);
        else if (!strcmp(member, "Pause")) press(MEDIA_PAUSE, 0);
        else if (!strcmp(member, "PlayPause")) press(now.playing ? MEDIA_PAUSE : MEDIA_PLAY, 0);
        else if (!strcmp(member, "Stop")) press(MEDIA_STOP, 0);
        else if (!strcmp(member, "Seek")) {
            long long by = 0;
            if (read && next(&from, 'x', &by)) {
                double at = position() + by / 1e6;
                press(MEDIA_SEEK, at < 0 ? 0 : at);
            }
        } else if (!strcmp(member, "SetPosition")) {
            const char* track = "";
            long long at = 0;
            if (read && next(&from, 'o', &track) && next(&from, 'x', &at) && at >= 0) press(MEDIA_SEEK, at / 1e6);
        }
    }
    send(reply);
}

void pumpBus() {
    if (!connection) return;
    dbus().read_write(connection, 0);
    while (Message* message = dbus().pop_message(connection)) {
        handle(message);
        dbus().message_unref(message);
    }
    dbus().flush(connection);
}

}

bool mediaShow(intptr_t, const MediaShowing& shown) {
    std::lock_guard<std::mutex> held(lock);
    if (!open()) return false;
    now = shown;
    showing = true;
    shownAt = seconds();
    changed();
    return true;
}

// artUrl wants a file or a web address, and neither is to hand
bool mediaArtwork(intptr_t, const std::string&) { return false; }

void mediaClear() {
    std::lock_guard<std::mutex> held(lock);
    showing = false;
    presses.clear();
    if (connection) changed();
}

bool mediaPoll(MediaPress& out) {
    std::lock_guard<std::mutex> held(lock);
    pumpBus();
    if (presses.empty()) return false;
    out = presses.front();
    presses.pop_front();
    return true;
}

}
#endif
