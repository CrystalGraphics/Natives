// The desktop's own file chooser, through the XDG portal over D-Bus: GNOME's, KDE's, whichever the session runs.
// After Chromium's select_file_dialog_linux_portal.cc. libdbus is loaded at run time: the build has no D-Bus headers.
#ifdef __linux__
#include <dlfcn.h>
#include <pthread.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include "desktop.h"

namespace desktop {
namespace {

const char* const PORTAL = "org.freedesktop.portal.Desktop";
const char* const OBJECT = "/org/freedesktop/portal/desktop";
const char* const CHOOSER = "org.freedesktop.portal.FileChooser";
const char* const REQUEST = "org.freedesktop.portal.Request";

// Opaque to us, and larger than libdbus's own
struct Message;
struct Connection;
struct Iter { void* space[16]; };
struct Error { const char* name; const char* message; void* space[8]; };

struct DBus {
    void (*error_init)(Error*);
    void (*error_free)(Error*);
    int (*threads_init_default)();
    Connection* (*bus_get_private)(int, Error*);
    const char* (*bus_get_unique_name)(Connection*);
    void (*bus_add_match)(Connection*, const char*, Error*);
    void (*set_exit_on_disconnect)(Connection*, int);
    void (*close)(Connection*);
    void (*unref)(Connection*);
    Message* (*new_method_call)(const char*, const char*, const char*, const char*);
    Message* (*send_with_reply_and_block)(Connection*, Message*, int, Error*);
    int (*send)(Connection*, Message*, unsigned*);
    void (*flush)(Connection*);
    int (*read_write)(Connection*, int);
    Message* (*pop_message)(Connection*);
    int (*is_signal)(Message*, const char*, const char*);
    const char* (*get_path)(Message*);
    void (*message_unref)(Message*);
    void (*init_append)(Message*, Iter*);
    int (*append_basic)(Iter*, int, const void*);
    int (*append_fixed_array)(Iter*, int, const void*, int);
    int (*open_container)(Iter*, int, const char*, Iter*);
    int (*close_container)(Iter*, Iter*);
    int (*iter_init)(Message*, Iter*);
    int (*get_arg_type)(Iter*);
    void (*get_basic)(Iter*, void*);
    void (*recurse)(Iter*, Iter*);
    int (*next)(Iter*);
    bool loaded;

    template <class F>
    void load(void* library, F& function, const char* name) {
        function = (F) dlsym(library, name);
        loaded = loaded && function;
    }

    DBus() {
        void* library = dlopen("libdbus-1.so.3", RTLD_LAZY);
        loaded = library != nullptr;
        if (!loaded) return;
        load(library, error_init, "dbus_error_init");
        load(library, error_free, "dbus_error_free");
        load(library, threads_init_default, "dbus_threads_init_default");
        load(library, bus_get_private, "dbus_bus_get_private");
        load(library, bus_get_unique_name, "dbus_bus_get_unique_name");
        load(library, bus_add_match, "dbus_bus_add_match");
        load(library, set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect");
        load(library, close, "dbus_connection_close");
        load(library, unref, "dbus_connection_unref");
        load(library, new_method_call, "dbus_message_new_method_call");
        load(library, send_with_reply_and_block, "dbus_connection_send_with_reply_and_block");
        load(library, send, "dbus_connection_send");
        load(library, flush, "dbus_connection_flush");
        load(library, read_write, "dbus_connection_read_write");
        load(library, pop_message, "dbus_connection_pop_message");
        load(library, is_signal, "dbus_message_is_signal");
        load(library, get_path, "dbus_message_get_path");
        load(library, message_unref, "dbus_message_unref");
        load(library, init_append, "dbus_message_iter_init_append");
        load(library, append_basic, "dbus_message_iter_append_basic");
        load(library, append_fixed_array, "dbus_message_iter_append_fixed_array");
        load(library, open_container, "dbus_message_iter_open_container");
        load(library, close_container, "dbus_message_iter_close_container");
        load(library, iter_init, "dbus_message_iter_init");
        load(library, get_arg_type, "dbus_message_iter_get_arg_type");
        load(library, get_basic, "dbus_message_iter_get_basic");
        load(library, recurse, "dbus_message_iter_recurse");
        load(library, next, "dbus_message_iter_next");
        if (loaded) threads_init_default();
    }
};

DBus& dbus() {
    static DBus loaded;
    return loaded;
}

/** A connection of one dialog's own, so no thread shares another's replies. */
struct Bus {
    Connection* connection = nullptr;
    Bus() {
        if (!dbus().loaded) return;
        Error error;
        dbus().error_init(&error);
        connection = dbus().bus_get_private(0 /* the session bus */, &error);
        dbus().error_free(&error);
        if (connection) dbus().set_exit_on_disconnect(connection, 0);
    }
    ~Bus() {
        if (!connection) return;
        dbus().close(connection);
        dbus().unref(connection);
    }
    /** The reply, or null for an error. Takes the call. */
    Message* call(Message* message, int timeout) {
        Error error;
        dbus().error_init(&error);
        Message* reply = dbus().send_with_reply_and_block(connection, message, timeout, &error);
        dbus().error_free(&error);
        dbus().message_unref(message);
        return reply;
    }
};

void string(Iter* to, const std::string& text, char type = 's') {
    const char* chars = text.c_str();
    dbus().append_basic(to, type, &chars);
}

/** One {sv} of the options, its value written by {@code value}. */
template <class Value>
void option(Iter* options, const char* name, const char* signature, Value value) {
    Iter entry, variant;
    dbus().open_container(options, 'e', nullptr, &entry);
    string(&entry, name);
    dbus().open_container(&entry, 'v', signature, &variant);
    value(&variant);
    dbus().close_container(&entry, &variant);
    dbus().close_container(options, &entry);
}

void boolean(Iter* options, const char* name, bool on) {
    option(options, name, "b", [on](Iter* to) {
        unsigned value = on;
        dbus().append_basic(to, 'b', &value);
    });
}

// The portal matches patterns by case: "*.png" asks for "*.[pP][nN][gG]", as Chromium does
std::string anyCase(const std::string& pattern) {
    if (pattern == "*.*") return "*";
    std::string out;
    for (size_t i = 0; i < pattern.size(); i++) {
        unsigned char c = pattern[i];
        if (c < 128 && isalpha(c)) {
            out += '[';
            out += (char) tolower(c);
            out += (char) toupper(c);
            out += ']';
        } else {
            out += (char) c;
        }
    }
    return out;
}

/** (sa(us)): a name, and its glob patterns. */
void filter(Iter* to, const std::pair<std::string, std::string>& named) {
    Iter one, patterns;
    dbus().open_container(to, 'r', nullptr, &one);
    string(&one, named.first);
    dbus().open_container(&one, 'a', "(us)", &patterns);
    const std::string& all = named.second;
    for (size_t at = 0; at < all.size();) {
        size_t end = all.find(';', at);
        if (end == std::string::npos) end = all.size();
        Iter pair;
        dbus().open_container(&patterns, 'r', nullptr, &pair);
        unsigned glob = 0;
        dbus().append_basic(&pair, 'u', &glob);
        string(&pair, anyCase(all.substr(at, end - at)));
        dbus().close_container(&patterns, &pair);
        at = end + 1;
    }
    dbus().close_container(&one, &patterns);
    dbus().close_container(to, &one);
}

int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/** The path of a file:// URI; empty for any other. */
std::string path(const char* uri) {
    std::string out;
    if (strncmp(uri, "file://", 7)) return out;
    const char* at = strchr(uri + 7, '/');
    for (; at && *at; at++) {
        if (*at == '%' && hex(at[1]) >= 0 && hex(at[2]) >= 0) {
            out += (char) (hex(at[1]) * 16 + hex(at[2]));
            at += 2;
        } else {
            out += *at;
        }
    }
    return out;
}

/** The uris of a Response (u a{sv}); none where it was cancelled. */
void results(Message* response, std::vector<std::string>& out) {
    Iter args, entries;
    unsigned code = 1;
    if (!dbus().iter_init(response, &args) || dbus().get_arg_type(&args) != 'u') return;
    dbus().get_basic(&args, &code);
    if (code != 0 || !dbus().next(&args) || dbus().get_arg_type(&args) != 'a') return;
    for (dbus().recurse(&args, &entries); dbus().get_arg_type(&entries) == 'e'; dbus().next(&entries)) {
        Iter entry, variant, uris;
        dbus().recurse(&entries, &entry);
        const char* name = nullptr;
        dbus().get_basic(&entry, &name);
        if (!name || strcmp(name, "uris") || !dbus().next(&entry)) continue;
        dbus().recurse(&entry, &variant);
        if (dbus().get_arg_type(&variant) != 'a') continue;
        for (dbus().recurse(&variant, &uris); dbus().get_arg_type(&uris) == 's'; dbus().next(&uris)) {
            const char* uri = nullptr;
            dbus().get_basic(&uris, &uri);
            std::string file = path(uri);
            if (!file.empty()) out.push_back(file);
        }
    }
}

std::mutex lock;
/** Each open dialog's thread, and whether it was told to cancel. */
std::map<unsigned long, std::atomic<bool>*> showing;

/** The chooser's version: 0 with no portal, or one with no file chooser. Folders need 3. */
unsigned version() {
    static unsigned cached = [] () -> unsigned {
        Bus bus;
        if (!bus.connection) return 0;
        Message* ask = dbus().new_method_call(PORTAL, OBJECT, "org.freedesktop.DBus.Properties", "Get");
        Iter args;
        dbus().init_append(ask, &args);
        string(&args, CHOOSER);
        string(&args, "version");
        Message* reply = bus.call(ask, 5000);
        unsigned found = 0;
        Iter value, variant;
        if (reply && dbus().iter_init(reply, &value) && dbus().get_arg_type(&value) == 'v') {
            dbus().recurse(&value, &variant);
            if (dbus().get_arg_type(&variant) == 'u') dbus().get_basic(&variant, &found);
        }
        if (reply) dbus().message_unref(reply);
        return found;
    }();
    return cached;
}

}

bool dialogSupported() {
    return version() > 0;
}

unsigned long dialogThread() {
    return (unsigned long) pthread_self();
}

std::vector<std::string> dialog(intptr_t window, const DialogRequest& request) {
    std::vector<std::string> picked;
    if (!version() || (request.folders && version() < 3)) return picked;
    Bus bus;
    if (!bus.connection) return picked;

    // The request's path is known before the call, so its answer can't arrive unheard
    static std::atomic<unsigned> count(0);
    char token[48];
    snprintf(token, sizeof token, "crystal%u_%u", (unsigned) (dialogThread() & 0xffffff), ++count);
    std::string sender = dbus().bus_get_unique_name(bus.connection);
    sender = sender.substr(1);
    for (size_t i = 0; i < sender.size(); i++) {
        if (sender[i] == '.') sender[i] = '_';
    }
    std::string handle = std::string(OBJECT) + "/request/" + sender + "/" + token;
    Error error;
    dbus().error_init(&error);
    dbus().bus_add_match(bus.connection, "type='signal',interface='org.freedesktop.portal.Request',member='Response'", &error);
    dbus().bus_add_match(bus.connection,
            "type='signal',member='NameOwnerChanged',arg0='org.freedesktop.portal.Desktop'", &error);
    dbus().error_free(&error);

    std::atomic<bool> cancel(false);
    unsigned long thread = dialogThread();
    {
        std::lock_guard<std::mutex> held(lock);
        showing[thread] = &cancel;
    }
    struct Gone {
        unsigned long thread;
        ~Gone() {
            std::lock_guard<std::mutex> held(lock);
            showing.erase(thread);
        }
    } gone = {thread};

    Message* open = dbus().new_method_call(PORTAL, OBJECT, CHOOSER, "OpenFile");
    Iter args, options;
    dbus().init_append(open, &args);
    char parent[32] = "";
    if (window) snprintf(parent, sizeof parent, "x11:%lx", (unsigned long) window);
    string(&args, parent);
    string(&args, request.title.empty() ? (request.folders ? "Open Folder" : "Open File") : request.title);
    dbus().open_container(&args, 'a', "{sv}", &options);
    option(&options, "handle_token", "s", [&token](Iter* to) { string(to, token); });
    boolean(&options, "modal", true);
    boolean(&options, "multiple", request.many);
    if (request.folders) boolean(&options, "directory", true);
    if (!request.folder.empty()) {
        option(&options, "current_folder", "ay", [&request](Iter* to) {
            Iter bytes;
            dbus().open_container(to, 'a', "y", &bytes);
            const char* chars = request.folder.c_str();
            dbus().append_fixed_array(&bytes, 'y', &chars, (int) request.folder.size() + 1);
            dbus().close_container(to, &bytes);
        });
    }
    if (!request.folders && !request.filters.empty()) {
        option(&options, "filters", "a(sa(us))", [&request](Iter* to) {
            Iter list;
            dbus().open_container(to, 'a', "(sa(us))", &list);
            for (size_t i = 0; i < request.filters.size(); i++) filter(&list, request.filters[i]);
            dbus().close_container(to, &list);
        });
        option(&options, "current_filter", "(sa(us))", [&request](Iter* to) { filter(to, request.filters[0]); });
    }
    dbus().close_container(&args, &options);

    Message* opened = bus.call(open, 25000);
    if (!opened) return picked;
    Iter reply;
    if (dbus().iter_init(opened, &reply) && dbus().get_arg_type(&reply) == 'o') {
        const char* at = nullptr;
        dbus().get_basic(&reply, &at);
        if (at) handle = at;
    }
    dbus().message_unref(opened);

    bool waiting = true;
    while (waiting && dbus().read_write(bus.connection, 50)) {
        while (waiting) {
            Message* message = dbus().pop_message(bus.connection);
            if (!message) break;
            const char* from = dbus().get_path(message);
            if (dbus().is_signal(message, REQUEST, "Response") && from && handle == from) {
                results(message, picked);
                waiting = false;
            } else if (dbus().is_signal(message, "org.freedesktop.DBus", "NameOwnerChanged")) {
                waiting = false;   // the portal went, and its dialog with it
            }
            dbus().message_unref(message);
        }
        if (waiting && cancel.load()) {
            Message* close = dbus().new_method_call(PORTAL, handle.c_str(), REQUEST, "Close");
            dbus().send(bus.connection, close, nullptr);
            dbus().flush(bus.connection);
            dbus().message_unref(close);
            waiting = false;
        }
    }
    return picked;
}

// The portal offers no way to press its button: only cancelling
bool answerDialog(unsigned long thread, bool accept) {
    std::lock_guard<std::mutex> held(lock);
    std::map<unsigned long, std::atomic<bool>*>::iterator found = showing.find(thread);
    if (accept || found == showing.end()) return false;
    found->second->store(true);
    return true;
}

}
#endif
