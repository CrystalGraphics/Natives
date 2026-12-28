// The X11 CLIPBOARD selection (ICCCM), with XFixes counting its changes. Xlib is loaded at run time: the build has no
// X headers. A thread of our own holds a connection and answers other programs for as long as we own the selection.
// Wayland sessions are reached through XWayland.
#if !defined(_WIN32) && !defined(__APPLE__)
#include <dlfcn.h>
#include <poll.h>
#include <unistd.h>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include "desktop.h"

namespace desktop {
namespace {

typedef unsigned long Atom;
typedef unsigned long Window;
struct Display;

// Xlib's event layouts on 64-bit
struct AnyEvent { int type; unsigned long serial; int sent; Display* display; Window window; };
struct RequestEvent {
    int type; unsigned long serial; int sent; Display* display;
    Window owner, requestor; Atom selection, target, property; unsigned long time;
};
struct NotifyEvent {
    int type; unsigned long serial; int sent; Display* display;
    Window requestor; Atom selection, target, property; unsigned long time;
};
struct PropertyEvent {
    int type; unsigned long serial; int sent; Display* display;
    Window window; Atom atom; unsigned long time; int state;
};
union Event {
    int type;
    AnyEvent any;
    RequestEvent request;
    NotifyEvent notify;
    PropertyEvent property;
    long size[24];
};
struct ErrorEvent { int type; Display* display; };
typedef int (*ErrorHandler)(Display*, ErrorEvent*);

const int PROPERTY_NOTIFY = 28, SELECTION_CLEAR = 29, SELECTION_REQUEST = 30, SELECTION_NOTIFY = 31;
const int NEW_VALUE = 0, DELETED = 1;
const long PROPERTY_CHANGE_MASK = 1L << 22;
const Atom ATOM_TYPE = 4;
const size_t LARGEST = 256u * 1024 * 1024;

#define XLIB(X) \
    X(XOpenDisplay, Display*, const char*) \
    X(XDefaultRootWindow, Window, Display*) \
    X(XCreateSimpleWindow, Window, Display*, Window, int, int, unsigned, unsigned, unsigned, unsigned long, unsigned long) \
    X(XInternAtom, Atom, Display*, const char*, int) \
    X(XGetAtomName, char*, Display*, Atom) \
    X(XFree, int, void*) \
    X(XSetSelectionOwner, int, Display*, Atom, Window, unsigned long) \
    X(XGetSelectionOwner, Window, Display*, Atom) \
    X(XConvertSelection, int, Display*, Atom, Atom, Atom, Window, unsigned long) \
    X(XChangeProperty, int, Display*, Window, Atom, Atom, int, int, const unsigned char*, int) \
    X(XGetWindowProperty, int, Display*, Window, Atom, long, long, int, Atom, Atom*, int*, unsigned long*, unsigned long*, unsigned char**) \
    X(XDeleteProperty, int, Display*, Window, Atom) \
    X(XSendEvent, int, Display*, Window, int, long, Event*) \
    X(XSelectInput, int, Display*, Window, long) \
    X(XFlush, int, Display*) \
    X(XPending, int, Display*) \
    X(XNextEvent, int, Display*, Event*) \
    X(XConnectionNumber, int, Display*) \
    X(XMaxRequestSize, long, Display*) \
    X(XSetErrorHandler, ErrorHandler, ErrorHandler)

struct Xlib {
#define DECLARE(name, result, ...) result (*name)(__VA_ARGS__);
    XLIB(DECLARE)
#undef DECLARE
    int (*queryFixes)(Display*, int*, int*);
    void (*selectFixes)(Display*, Window, Atom, unsigned long);
};

Xlib x;
Display* ours = nullptr;
ErrorHandler previous = nullptr;

// A program that asked and closed its window would otherwise end the process. Errors of the host's connections are its own.
int ignoreOurs(Display* display, ErrorEvent* error) {
    if (display == ours) return 0;
    return previous ? previous(display, error) : 0;
}

struct Outgoing { Atom type; Bytes data; size_t at; };

/** Everything the thread holds. Never freed: the thread runs until the process ends. */
struct Board {
    Window window = 0;
    Atom selection = 0, targets = 0, incr = 0, utf8 = 0, transfer = 0, gnome = 0, kde = 0;
    int fixesEvent = -1;
    size_t chunk = 64 * 1024;
    long long changes = 0;
    bool isolated = false;
    std::string isolatedName;
    std::map<Atom, Bytes> offered;
    std::vector<Atom> order;
    std::map<std::pair<Window, Atom>, Outgoing> sending;

    // One call at a time from the outside, run on the thread
    std::mutex calls, lock;
    std::condition_variable finished;
    std::function<void()> job;
    bool done = false;
    int wake[2] = {-1, -1};

    Atom atom(const std::string& name) { return x.XInternAtom(ours, name.c_str(), 0); }

    std::string name(Atom of) {
        char* chars = x.XGetAtomName(ours, of);
        if (!chars) return "";
        std::string out = chars;
        x.XFree(chars);
        return out;
    }

    void offer(const std::string& format, const Bytes& data) {
        Atom as = atom(format);
        if (!offered.count(as)) order.push_back(as);
        offered[as] = data;
    }

    void answer(const RequestEvent& asked) {
        Atom property = asked.property ? asked.property : asked.target;
        bool filled = false;
        if (asked.selection == selection && asked.target == targets) {
            std::vector<unsigned long> list(order.begin(), order.end());
            list.insert(list.begin(), targets);
            x.XChangeProperty(ours, asked.requestor, property, ATOM_TYPE, 32, 0, (const unsigned char*) list.data(),
                    (int) list.size());
            filled = true;
        } else if (asked.selection == selection && offered.count(asked.target)) {
            const Bytes& data = offered[asked.target];
            if (data.size() <= chunk) {
                x.XChangeProperty(ours, asked.requestor, property, asked.target, 8, 0, data.data(), (int) data.size());
            } else {
                if (asked.requestor != window) x.XSelectInput(ours, asked.requestor, PROPERTY_CHANGE_MASK);
                unsigned long size = data.size();
                x.XChangeProperty(ours, asked.requestor, property, incr, 32, 0, (const unsigned char*) &size, 1);
                Outgoing out = {asked.target, data, 0};
                sending[std::make_pair(asked.requestor, property)] = out;
            }
            filled = true;
        }
        Event reply;
        memset(&reply, 0, sizeof reply);
        reply.notify.type = SELECTION_NOTIFY;
        reply.notify.requestor = asked.requestor;
        reply.notify.selection = asked.selection;
        reply.notify.target = asked.target;
        reply.notify.property = filled ? property : 0;
        reply.notify.time = asked.time;
        x.XSendEvent(ours, asked.requestor, 0, 0, &reply);
        x.XFlush(ours);
    }

    void handle(const Event& event) {
        if (event.type == SELECTION_REQUEST) answer(event.request);
        else if (event.type == SELECTION_CLEAR) {
            offered.clear();
            order.clear();
        } else if (event.type == PROPERTY_NOTIFY && event.property.state == DELETED) {
            auto found = sending.find(std::make_pair(event.property.window, event.property.atom));
            if (found == sending.end()) return;
            Outgoing& out = found->second;
            size_t size = out.data.size() - out.at < chunk ? out.data.size() - out.at : chunk;
            // An empty piece ends it
            x.XChangeProperty(ours, found->first.first, found->first.second, out.type, 8, 0, out.data.data() + out.at,
                    (int) size);
            out.at += size;
            if (!size) sending.erase(found);
            x.XFlush(ours);
        } else if (fixesEvent >= 0 && event.type == fixesEvent) changes++;
    }

    /** Handles events until one is wanted, or a second passes with none. */
    bool await(const std::function<bool(const Event&)>& wanted, Event& event) {
        auto until = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        x.XFlush(ours);
        for (;;) {
            while (x.XPending(ours)) {
                x.XNextEvent(ours, &event);
                if (wanted(event)) return true;
                handle(event);
            }
            if (std::chrono::steady_clock::now() > until) return false;
            pollfd fd = {x.XConnectionNumber(ours), POLLIN, 0};
            poll(&fd, 1, 50);
        }
    }

    /** The property's whole value, which is deleted, telling a sender in pieces to go on. */
    bool take(Atom& type, Bytes& out) {
        int format = 0;
        unsigned long count = 0, left = 0;
        unsigned char* data = nullptr;
        if (x.XGetWindowProperty(ours, window, transfer, 0, (long) (LARGEST / 4), 1, 0, &type, &format, &count, &left,
                &data) != 0) return false;
        // 32-bit items arrive as longs
        size_t size = count * (format == 32 ? sizeof(long) : format / 8);
        if (data) out.insert(out.end(), data, data + size);
        if (data) x.XFree(data);
        return type != 0 && !left;
    }

    bool convert(Atom target, Bytes& out) {
        if (!x.XGetSelectionOwner(ours, selection)) return false;
        x.XDeleteProperty(ours, window, transfer);
        x.XConvertSelection(ours, selection, target, transfer, window, 0);
        Event event;
        Atom wantedProperty = transfer;
        Window self = window;
        if (!await([&](const Event& e) { return e.type == SELECTION_NOTIFY && e.notify.target == target; }, event)) return false;
        if (!event.notify.property) return false;
        Atom type = 0;
        Bytes value;
        if (!take(type, value)) return false;
        if (type != incr) {
            out.swap(value);
            return true;
        }
        out.clear();
        for (;;) {
            x.XFlush(ours);
            if (!await([&](const Event& e) {
                return e.type == PROPERTY_NOTIFY && e.property.window == self && e.property.atom == wantedProperty
                        && e.property.state == NEW_VALUE;
            }, event)) return false;
            size_t before = out.size();
            if (!take(type, out) || out.size() > LARGEST) return false;
            if (out.size() == before) return true;
        }
    }

    std::vector<std::string> targetNames() {
        std::vector<std::string> out;
        Bytes list;
        if (!convert(targets, list)) return out;
        for (size_t at = 0; at + sizeof(long) <= list.size(); at += sizeof(long)) {
            unsigned long each = 0;
            memcpy(&each, list.data() + at, sizeof each);
            out.push_back(name((Atom) each));
        }
        return out;
    }

    /** Files copied to be moved, as GNOME and KDE mark them. */
    bool cut() {
        Bytes data;
        if (convert(gnome, data) && data.size() >= 3 && memcmp(data.data(), "cut", 3) == 0) return true;
        data.clear();
        return convert(kde, data) && !data.empty() && data[0] == '1';
    }

    void run() {
        for (;;) {
            Event event;
            while (x.XPending(ours)) {
                x.XNextEvent(ours, &event);
                handle(event);
            }
            pollfd fds[2] = {{x.XConnectionNumber(ours), POLLIN, 0}, {wake[0], POLLIN, 0}};
            poll(fds, 2, -1);
            if (!(fds[1].revents & POLLIN)) continue;
            char byte;
            if (::read(wake[0], &byte, 1) != 1) continue;
            std::lock_guard<std::mutex> held(lock);
            job();
            done = true;
            finished.notify_all();
        }
    }
};

Board* open() {
    void* library = dlopen("libX11.so.6", RTLD_LAZY | RTLD_GLOBAL);
    if (!library) return nullptr;
#define LOAD(function, result, ...) \
    x.function = (result (*)(__VA_ARGS__)) dlsym(library, #function); \
    if (!x.function) return nullptr;
    XLIB(LOAD)
#undef LOAD
    ours = x.XOpenDisplay(nullptr);
    if (!ours) return nullptr;
    previous = x.XSetErrorHandler(ignoreOurs);
    Board* board = new Board();
    board->window = x.XCreateSimpleWindow(ours, x.XDefaultRootWindow(ours), 0, 0, 1, 1, 0, 0, 0);
    x.XSelectInput(ours, board->window, PROPERTY_CHANGE_MASK);
    board->selection = board->atom("CLIPBOARD");
    board->targets = board->atom("TARGETS");
    board->incr = board->atom("INCR");
    board->utf8 = board->atom("UTF8_STRING");
    board->transfer = board->atom("CRYSTAL_DESKTOP");
    board->gnome = board->atom("x-special/gnome-copied-files");
    board->kde = board->atom("application/x-kde-cutselection");
    long most = x.XMaxRequestSize(ours) * 4 - 1024;
    if (most > 0 && (size_t) most < board->chunk) board->chunk = (size_t) most;
    void* fixes = dlopen("libXfixes.so.3", RTLD_LAZY);
    if (fixes) {
        x.queryFixes = (int (*)(Display*, int*, int*)) dlsym(fixes, "XFixesQueryExtension");
        x.selectFixes = (void (*)(Display*, Window, Atom, unsigned long)) dlsym(fixes, "XFixesSelectSelectionInput");
        int event = 0, error = 0;
        if (x.queryFixes && x.selectFixes && x.queryFixes(ours, &event, &error)) {
            board->fixesEvent = event;
            x.selectFixes(ours, board->window, board->selection, 1);
        }
    }
    x.XFlush(ours);
    if (pipe(board->wake) != 0) return nullptr;
    std::thread(&Board::run, board).detach();
    return board;
}

Board* board() {
    static Board* opened = open();
    return opened;
}

/** Runs on the thread that owns the connection, and waits for it. */
void on(Board* to, const std::function<void()>& job) {
    std::lock_guard<std::mutex> one(to->calls);
    std::unique_lock<std::mutex> held(to->lock);
    to->job = job;
    to->done = false;
    char byte = 0;
    if (::write(to->wake[1], &byte, 1) != 1) return;
    to->finished.wait(held, [to] { return to->done; });
}

}

bool supported() {
    return board() != nullptr;
}

long long sequence() {
    Board* b = board();
    if (!b) return 0;
    long long out = 0;
    // Without XFixes nothing says when it changed, so it always may have
    on(b, [&] { out = b->fixesEvent >= 0 ? b->changes : ++b->changes; });
    return out;
}

std::vector<std::string> formats() {
    std::vector<std::string> out;
    Board* b = board();
    if (!b) return out;
    on(b, [&] {
        std::vector<std::string> names = b->targetNames();
        bool marked = false;
        for (size_t i = 0; i < names.size(); i++) {
            std::string name = names[i];
            if (name == "x-special/gnome-copied-files" || name == "application/x-kde-cutselection") {
                marked = true;
                continue;
            }
            if (name == "UTF8_STRING" || name.compare(0, 10, "text/plain") == 0) name = "text/plain";
            if (name.find('/') == std::string::npos) continue;
            bool listed = false;
            for (size_t j = 0; j < out.size(); j++) listed |= out[j] == name;
            if (!listed) out.push_back(name);
        }
        bool listed = false;
        for (size_t j = 0; j < out.size(); j++) listed |= out[j] == "application/x-cg-cut";
        if (marked && !listed && b->cut()) out.push_back("application/x-cg-cut");
    });
    return out;
}

bool read(const std::string& format, Bytes& out) {
    Board* b = board();
    if (!b) return false;
    bool found = false;
    on(b, [&] {
        if (format == "text/plain") {
            found = b->convert(b->utf8, out) || b->convert(b->atom("text/plain;charset=utf-8"), out)
                    || b->convert(b->atom("text/plain"), out);
        } else if (format == "application/x-cg-cut") {
            out.clear();
            found = b->cut();
        } else found = b->convert(b->atom(format), out);
    });
    return found;
}

bool write(const std::vector<Form>& forms) {
    Board* b = board();
    if (!b) return false;
    bool held = false;
    on(b, [&] {
        b->offered.clear();
        b->order.clear();
        bool cut = false;
        for (size_t i = 0; i < forms.size(); i++) cut |= forms[i].format == "application/x-cg-cut";
        for (size_t i = 0; i < forms.size(); i++) {
            const Form& form = forms[i];
            // The pixels have no name here: a PNG is written beside them
            if (form.format == "image/x-cg-bitmap") continue;
            b->offer(form.format, form.data);
            if (form.format == "text/plain") {
                b->offer("UTF8_STRING", form.data);
                b->offer("text/plain;charset=utf-8", form.data);
            }
            if (form.format == "text/uri-list") {
                // File managers ask for this, with what to do on its first line
                std::string list = cut ? "cut" : "copy", uris(form.data.begin(), form.data.end());
                for (size_t at = 0; at < uris.size();) {
                    size_t end = uris.find_first_of("\r\n", at);
                    if (end == std::string::npos) end = uris.size();
                    if (end > at) list += "\n" + uris.substr(at, end - at);
                    at = end + 1;
                }
                b->offer("x-special/gnome-copied-files", Bytes(list.begin(), list.end()));
                if (cut) b->offer("application/x-kde-cutselection", Bytes(1, '1'));
            }
        }
        x.XSetSelectionOwner(ours, b->selection, forms.empty() ? 0 : b->window, 0);
        held = forms.empty() || x.XGetSelectionOwner(ours, b->selection) == b->window;
        b->changes++;
        x.XFlush(ours);
    });
    return held;
}

std::string station() {
    Board* b = board();
    return b && b->isolated ? b->isolatedName : "";
}

/** A selection of the test's own in place of CLIPBOARD. */
std::string isolate() {
    Board* b = board();
    if (!b) return "";
    on(b, [&] {
        b->isolatedName = "CRYSTAL_TEST_" + std::to_string(getpid());
        b->selection = b->atom(b->isolatedName);
        b->isolated = true;
        if (b->fixesEvent >= 0) x.selectFixes(ours, b->window, b->selection, 1);
        x.XFlush(ours);
    });
    return b->isolatedName;
}

// Drags aren't written for X11: they are XDND messages to the window, whose events the toolkit reads.

bool watch(intptr_t, Target* target) {
    delete target;
    return false;
}

void unwatch(intptr_t) {
}

int drag(const std::vector<Form>&, int, void (*)(void*), void*) {
    return 0;
}

intptr_t testWindow() {
    return 0;
}

int testDrop(intptr_t, const std::vector<Form>&, int, int, int) {
    return 0;
}

}
#endif
