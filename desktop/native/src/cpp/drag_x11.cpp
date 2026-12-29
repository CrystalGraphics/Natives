// XDND, version 5, both ends (freedesktop.org/wiki/Specifications/XDND). The source follows Chromium's
// ui/base/x/x11_drag_drop_client.cc (BSD-3).
//
// The messages for a watched window reach only the toolkit's connection, so they are taken out where that connection
// decodes them, before the toolkit sees them. They are queued and handed to the target by pump(), on the window's own
// thread. XdndProxy can't do this: GTK 4 honours it for the first position only (gdk_x11_drag_find_surface, 4.14).
#if !defined(_WIN32) && !defined(__APPLE__)
#include <dlfcn.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <thread>
#include "x11.h"

namespace desktop {

using x11::Atom;
using x11::Connection;
using x11::Event;
using x11::Window;
using x11::x;

namespace {

const int VERSION = 5, COPY = 1, MOVE = 2, LINK = 4;
const int SHIFT_KEY = 4, CONTROL_KEY = 8, ALT_KEY = 32;          // What Incoming::keys holds
const unsigned SHIFT_MASK = 1, CONTROL_MASK = 4, MOD1_MASK = 8, BUTTONS = 0x100 | 0x200 | 0x400;
const unsigned long ESCAPE_KEYSYM = 0xff1b;
const int STATUS_MS = 1000, FINISHED_MS = 3000, FRAME_MS = 8, REPEAT_MS = 200;
const int REST_MS = 50;                                            // Chrome's dragover interval

typedef std::chrono::steady_clock Clock;

long since(Clock::time_point from) {
    return (long) std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from).count();
}

struct Atoms {
    Atom aware, proxy, enter, position, status, leave, drop, finished, selection, types, actions, copy, move, link;

    explicit Atoms(Connection& on)
            : aware(on.atom("XdndAware")), proxy(on.atom("XdndProxy")), enter(on.atom("XdndEnter")),
              position(on.atom("XdndPosition")), status(on.atom("XdndStatus")), leave(on.atom("XdndLeave")),
              drop(on.atom("XdndDrop")), finished(on.atom("XdndFinished")), selection(on.atom("XdndSelection")),
              types(on.atom("XdndTypeList")), actions(on.atom("XdndActionList")),
              copy(on.atom("XdndActionCopy")), move(on.atom("XdndActionMove")), link(on.atom("XdndActionLink")) {}

    int effect(Atom action) const {
        return action == copy ? COPY : action == move ? MOVE : action == link ? LINK : 0;
    }

    Atom action(int effects) const {
        return effects & COPY ? copy : effects & MOVE ? move : effects & LINK ? link : 0;
    }
};

/** The same ids on every connection to a display. */
const Atoms& atoms(Connection& on) {
    static Atoms all(on);
    return all;
}

void send(Connection& on, Window to, Window about, Atom message, long a, long b, long c, long d, long e) {
    Event out;
    memset(&out, 0, sizeof out);
    out.message.type = x11::CLIENT_MESSAGE;
    out.message.window = about;
    out.message.message = message;
    out.message.format = 32;
    long values[5] = {a, b, c, d, e};
    memcpy(out.message.data, values, sizeof values);
    x.XSendEvent(on.display, to, 0, 0, &out);
    x.XFlush(on.display);
}

bool value(Connection& on, Window of, Atom name, unsigned long& out) {
    std::vector<Atom> all = on.atomProperty(of, name);
    if (all.empty()) return false;
    out = all[0];
    return true;
}

void setValue(Connection& on, Window of, Atom name, Atom type, unsigned long to) {
    x.XChangeProperty(on.display, of, name, type, 32, x11::REPLACE, (const unsigned char*) &to, 1);
}

/** Where messages for {@code window} go: the proxy it names, where that one vouches for itself. */
Window proxyOf(Connection& on, Window window) {
    const Atoms& a = atoms(on);
    unsigned long proxy = 0, itself = 0;
    return value(on, window, a.proxy, proxy) && value(on, proxy, a.proxy, itself) && itself == proxy ? proxy : window;
}

// ── The target ──────────────────────────────────────────────────────────────────────────────────

struct Watched {
    // Shared with a call in progress, which may unwatch from inside itself
    std::shared_ptr<Target> target;
    bool hadAware;
};

struct Arrival {
    enum Kind { OVER, DROP, LEAVE } kind;
    Window window, source;
    std::vector<Atom> types;
    int x, y, allowed, keys;
};

std::mutex state;
std::map<Window, Watched> watched;
std::deque<Arrival> inbox;
std::atomic<bool> waiting(false);

/** The drag over us now. The connection's thread's alone. */
struct Visit {
    Window source = 0, window = 0;
    std::vector<Atom> types;
    int listed = 0;
} visit;

int keysOf(unsigned mask) {
    return (mask & SHIFT_MASK ? SHIFT_KEY : 0) | (mask & CONTROL_MASK ? CONTROL_KEY : 0)
            | (mask & MOD1_MASK ? ALT_KEY : 0);
}

void arrive(const Arrival& next) {
    std::lock_guard<std::mutex> held(state);
    // Only the newest position matters
    if (!inbox.empty() && next.kind == Arrival::OVER && inbox.back().kind == Arrival::OVER
            && inbox.back().window == next.window) inbox.back() = next;
    else inbox.push_back(next);
    waiting = true;
}

void gone(Connection& on) {
    if (!visit.source) return;
    if (visit.window) arrive({Arrival::LEAVE, visit.window, visit.source, {}, 0, 0, 0, 0});
    if (visit.source != on.window) x.XSelectInput(on.display, visit.source, 0);
    visit = Visit();
}

void targeted(Connection& on, const Event& event) {
    const Atoms& a = atoms(on);
    if (event.type == x11::DESTROY_NOTIFY) {
        if (event.destroy.window == visit.source) gone(on);
        return;
    }
    const long* data = event.message.data;
    Atom message = event.message.message;
    Window source = (Window) data[0];
    if (message == a.enter) {
        gone(on);
        visit.source = source;
        if (data[1] & 1) visit.types = on.atomProperty(source, a.types);
        else for (int i = 2; i < 5; i++) if (data[i]) visit.types.push_back((Atom) data[i]);
        for (Atom each : on.atomProperty(source, a.actions)) visit.listed |= a.effect(each);
        // A source that dies sends no XdndLeave
        if (source != on.window) x.XSelectInput(on.display, source, x11::STRUCTURE_NOTIFY_MASK);
        return;
    }
    if (source != visit.source || !source) return;
    if (message == a.position) {
        visit.window = event.message.window;
        int root_x = (int) ((data[2] >> 16) & 0xffff), root_y = (int) (data[2] & 0xffff), wx = 0, wy = 0;
        Window child = 0, root = 0, under = 0;
        x.XTranslateCoordinates(on.display, on.root, visit.window, root_x, root_y, &wx, &wy, &child);
        int rx = 0, ry = 0, px = 0, py = 0;
        unsigned mask = 0;
        x.XQueryPointer(on.display, on.root, &root, &under, &rx, &ry, &px, &py, &mask);
        int keys = keysOf(mask);
        int allowed = a.effect((Atom) data[4]) | visit.listed;
        arrive({Arrival::OVER, visit.window, source, visit.types, wx, wy, allowed ? allowed : COPY, keys});
    } else if (message == a.leave) {
        gone(on);
    } else if (message == a.drop) {
        arrive({Arrival::DROP, visit.window, source, visit.types, 0, 0, 0, 0});
        if (source != on.window) x.XSelectInput(on.display, source, 0);
        visit = Visit();
    }
}

struct Dragged : Incoming {
    Connection& on;
    const std::vector<Atom>& types;

    Dragged(Connection& c, const Arrival& from) : on(c), types(from.types) {
        x = from.x;
        y = from.y;
        allowed = from.allowed;
        keys = from.keys;
    }

    std::vector<std::string> formats() {
        std::vector<std::string> out;
        on.run([&] { out = x11::mimeNames(on.names(types)); });
        return out;
    }

    bool read(const std::string& format, Bytes& out) {
        bool found = false;
        on.run([&] { found = x11::readForm(on, atoms(on).selection, types, format, out); });
        return found;
    }
};

/** What the last position was answered with, which a drop is then held to. The window thread's alone. */
std::map<Window, Arrival> last;
std::map<Window, int> answered;
/** Windows a drag is over, and when each target was last asked. The window thread's alone. */
std::map<Window, Clock::time_point> resting;

/**
 * Moves {@code at} to where the pointer is now, while a button holds it. A source skips motion while it waits for an
 * answer and may never send where the pointer came to rest (GTK does), and OLE gives the live position on Windows.
 */
void follow(Connection& on, Arrival& at) {
    on.run([&] {
        Window root = 0, child = 0;
        int rx = 0, ry = 0, wx = 0, wy = 0;
        unsigned mask = 0;
        if (!x.XQueryPointer(on.display, at.window, &root, &child, &rx, &ry, &wx, &wy, &mask) || !(mask & BUTTONS)) return;
        at.x = wx;
        at.y = wy;
        at.keys = keysOf(mask);
    });
}

/**
 * Asks the target under a drag and tells the source. A resting pointer sends no positions, and a source drops on the
 * last answer it heard, so the target is asked again as OLE asks on Windows, and a changed answer is sent unprompted.
 */
void offerTo(Connection& on, Target& target, Arrival at, bool always) {
    const Atoms& a = atoms(on);
    follow(on, at);
    last[at.window] = at;
    Dragged drag(on, at);
    int effect = target.over(drag) & at.allowed;
    resting[at.window] = Clock::now();
    if (!always && effect == answered[at.window]) return;
    answered[at.window] = effect;
    on.run([&] {
        // Bit 1: keep sending positions
        send(on, at.source, at.source, a.status, (long) at.window, (effect ? 1 : 0) | 2, 0, 0, (long) a.action(effect));
    });
}

std::mutex hooking;
std::map<x11::Display*, x11::WireToEvent> decoders;

/** In the toolkit's Xlib, under its lock: no calls to X from here. */
int intercept(x11::Display* display, Event* event, void* wire) {
    x11::WireToEvent decode;
    {
        std::lock_guard<std::mutex> held(hooking);
        decode = decoders[display];
    }
    if (!decode(display, event, wire)) return 0;
    if (event->type != x11::CLIENT_MESSAGE) return 1;
    Connection& on = *x11::shared();
    const Atoms& a = atoms(on);
    Atom message = event->message.message;
    if (message != a.enter && message != a.position && message != a.leave && message != a.drop) return 1;
    {
        std::lock_guard<std::mutex> held(state);
        if (!watched.count(event->message.window)) return 1;
    }
    on.post(*event);
    return 0;
}

// Again at every watch: a display opened where a closed one was has its own decoder
void hook(x11::Display* display) {
    std::lock_guard<std::mutex> held(hooking);
    x11::WireToEvent before = x.XESetWireToEvent(display, x11::CLIENT_MESSAGE, intercept);
    if (before != intercept) decoders[display] = before;
}

void listen(Connection& on) {
    static std::once_flag once;
    std::call_once(once, [&] {
        on.run([&] {
            atoms(on);
            on.other = [&on](const Event& e) { targeted(on, e); };
        });
    });
}

/** The connection standing for a window toolkit in tests. */
x11::Display* testHost() {
    static x11::Display* host = x11::shared() ? x.XOpenDisplay(nullptr) : nullptr;
    return host;
}

// ── The source ──────────────────────────────────────────────────────────────────────────────────

/** A drag of ours. Its fields are the connection's thread's. */
struct Source {
    Connection& on;
    int allowed;
    Window target = 0, proxy = 0;
    int version = 0, x_ = -1, y_ = -1;
    bool waitingStatus = false, finished = false;
    Atom accepted = 0, performed = 0;
    Clock::time_point sent;

    Source(Connection& c, int effects) : on(c), allowed(effects) {}

    bool begin(const std::vector<Form>& forms) {
        const Atoms& a = atoms(on);
        x11::Owned content = x11::offer(on, forms);
        std::vector<Atom> types = content.order;
        if (!on.own(a.selection, std::move(content))) return false;
        x.XChangeProperty(on.display, on.window, a.types, x11::ATOM_TYPE, 32, x11::REPLACE,
                (const unsigned char*) types.data(), (int) types.size());
        std::vector<Atom> actions;
        for (int bit : {COPY, MOVE, LINK}) if (allowed & bit) actions.push_back(a.action(bit));
        x.XChangeProperty(on.display, on.window, a.actions, x11::ATOM_TYPE, 32, x11::REPLACE,
                (const unsigned char*) actions.data(), (int) actions.size());
        return true;
    }

    /** The first window under the point, from the top down, that takes drags. */
    Window awareAt(int rx, int ry) {
        const Atoms& a = atoms(on);
        Window from = on.root, at = on.root;
        for (int depth = 0; depth < 32; depth++) {
            int wx = 0, wy = 0;
            Window child = 0;
            if (!x.XTranslateCoordinates(on.display, from, at, rx, ry, &wx, &wy, &child)) return 0;
            if (!child) return 0;
            unsigned long version_ = 0;
            if (value(on, proxyOf(on, child), a.aware, version_) && version_ >= 3) return child;
            at = child;
        }
        return 0;
    }

    void enter(Window window) {
        const Atoms& a = atoms(on);
        leave();
        if (!window) return;
        unsigned long theirs = 0;
        proxy = proxyOf(on, window);
        if (!value(on, proxy, a.aware, theirs)) return;
        target = window;
        version = (int) std::min<unsigned long>(theirs, VERSION);
        std::vector<Atom> types = on.atomProperty(on.window, a.types);
        long three[3] = {0, 0, 0};
        for (size_t i = 0; i < types.size() && i < 3; i++) three[i] = (long) types[i];
        send(on, proxy, target, a.enter, (long) on.window, ((long) version << 24) | (types.size() > 3 ? 1 : 0),
                three[0], three[1], three[2]);
    }

    void position(int rx, int ry, unsigned mask) {
        const Atoms& a = atoms(on);
        if (!target || (waitingStatus && since(sent) < STATUS_MS)) return;
        // Repeated while still, so a target can scroll or open what is hovered
        if (rx == x_ && ry == y_ && since(sent) < REPEAT_MS) return;
        int wanted = (mask & CONTROL_MASK) && (mask & SHIFT_MASK) ? LINK : mask & SHIFT_MASK ? MOVE : COPY;
        Atom action = a.action(wanted & allowed ? wanted & allowed : allowed);
        x_ = rx;
        y_ = ry;
        waitingStatus = true;
        sent = Clock::now();
        send(on, proxy, target, a.position, (long) on.window, 0, ((long) rx << 16) | (ry & 0xffff), (long) on.now(),
                (long) action);
    }

    void leave() {
        if (target) send(on, proxy, target, atoms(on).leave, (long) on.window, 0, 0, 0, 0);
        forget();
    }

    void forget() {
        target = 0;
        waitingStatus = false;
        accepted = 0;
        x_ = y_ = -1;
    }

    void drop() {
        send(on, proxy, target, atoms(on).drop, (long) on.window, 0, (long) on.now(), 0, 0);
    }

    void heard(const Event& event) {
        const Atoms& a = atoms(on);
        if (event.type != x11::CLIENT_MESSAGE || (Window) event.message.data[0] != target || !target) return;
        if (event.message.message == a.status) {
            waitingStatus = false;
            accepted = event.message.data[1] & 1 ? (Atom) event.message.data[4] : 0;
        } else if (event.message.message == a.finished) {
            finished = true;
            // Version 5 says whether it was done
            performed = version < 5 ? accepted : event.message.data[1] & 1 ? (Atom) event.message.data[2] : 0;
        }
    }

    /** Takes the source's messages off the connection; the rest go on to whoever had them. */
    std::function<void(const Event&)> before;

    void attach() {
        const Atoms& a = atoms(on);
        before = on.other;
        on.other = [this, &a](const Event& e) {
            if (e.type == x11::CLIENT_MESSAGE && (e.message.message == a.status || e.message.message == a.finished)) {
                heard(e);
            } else if (before) before(e);
        };
    }

    void end() {
        const Atoms& a = atoms(on);
        on.other = before;
        x.XDeleteProperty(on.display, on.window, a.actions);
        on.own(a.selection, x11::Owned());
    }

    /** Releases over the target, calling {@code between} while it answers, and returns the effect it performed. */
    int release(const std::function<void()>& between) {
        const Atoms& a = atoms(on);
        auto wait = [&](int ms, const std::function<bool()>& until) {
            Clock::time_point from = Clock::now();
            while (since(from) < ms) {
                between();
                bool is = false;
                on.run([&] { is = until(); });
                if (is) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return false;
        };
        wait(STATUS_MS, [this] { return !waitingStatus; });
        bool taken = false;
        on.run([&] {
            taken = target && accepted && !waitingStatus;
            if (taken) drop();
            else leave();
        });
        if (!taken) return 0;
        wait(FINISHED_MS, [this] { return finished; });
        int effect = 0;
        on.run([&] { effect = finished ? a.effect(performed) & allowed : 0; });
        return effect;
    }
};

/** The cursor the watched window shows while the button holds it, which is whatever that window's is. */
void showCursor(Connection& on, Window window, int effect) {
    if (!window || !x.loadCursor) return;
    static std::map<int, x11::Cursor> loaded;
    if (!loaded.count(effect)) {
        const char* name = effect == COPY ? "copy" : effect == MOVE ? "move" : effect == LINK ? "alias" : "no-drop";
        loaded[effect] = x.loadCursor(on.display, name);
    }
    if (loaded[effect]) x.XDefineCursor(on.display, window, loaded[effect]);
}

}

// ── The window ──────────────────────────────────────────────────────────────────────────────────

bool watch(intptr_t handle, intptr_t display, Target* given) {
    std::shared_ptr<Target> target(given);
    Connection* on = x11::shared();
    Window window = (Window) handle;
    if (!on || !window || !display) return false;
    listen(*on);
    bool done = false;
    on->run([&] {
        std::lock_guard<std::mutex> held(state);
        if (watched.count(window)) return;
        const Atoms& a = atoms(*on);
        unsigned long version = 0;
        Watched each = {target, value(*on, window, a.aware, version)};
        if (!each.hadAware) setValue(*on, window, a.aware, x11::ATOM_TYPE, VERSION);
        watched[window] = each;
        done = true;
    });
    if (done) hook((x11::Display*) display);
    return done;
}

void unwatch(intptr_t handle) {
    Connection* on = x11::shared();
    if (!on) return;
    Window window = (Window) handle;
    // Released out here, on the window's thread
    std::shared_ptr<Target> target;
    on->run([&] {
        std::lock_guard<std::mutex> held(state);
        auto found = watched.find(window);
        if (found == watched.end()) return;
        if (!found->second.hadAware) x.XDeleteProperty(on->display, window, atoms(*on).aware);
        target = found->second.target;
        watched.erase(found);
    });
    last.erase(window);
    answered.erase(window);
    resting.erase(window);
}

void pump() {
    // The whole cost of a frame with no drag
    if (!waiting.load(std::memory_order_acquire) && resting.empty()) return;
    Connection& on = *x11::shared();
    const Atoms& a = atoms(on);
    for (;;) {
        Arrival next;
        std::shared_ptr<Target> target;
        {
            std::lock_guard<std::mutex> held(state);
            if (inbox.empty()) {
                waiting = false;
                break;
            }
            next = inbox.front();
            inbox.pop_front();
            auto found = watched.find(next.window);
            if (found != watched.end()) target = found->second.target;
        }
        if (!target) continue;
        if (next.kind == Arrival::OVER) {
            offerTo(on, *target, next, true);
        } else if (next.kind == Arrival::DROP) {
            resting.erase(next.window);
            int effect = answered[next.window];
            if (effect) {
                Arrival where = last[next.window];
                where.types = next.types;
                Dragged drag(on, where);
                effect = target->drop(drag) & where.allowed;
            } else target->leave();
            answered[next.window] = 0;
            on.run([&] {
                send(on, next.source, next.source, a.finished, (long) next.window, effect ? 1 : 0,
                        (long) a.action(effect), 0, 0);
            });
        } else {
            resting.erase(next.window);
            answered[next.window] = 0;
            target->leave();
        }
    }
    std::vector<Window> due;
    for (const auto& each : resting) if (since(each.second) >= REST_MS) due.push_back(each.first);
    for (Window window : due) {
        std::shared_ptr<Target> target;
        {
            std::lock_guard<std::mutex> held(state);
            auto found = watched.find(window);
            if (found != watched.end()) target = found->second.target;
        }
        if (target) offerTo(on, *target, last[window], false);
    }
}

int drag(const std::vector<Form>& forms, int allowed, void (*tick)(void*), void* context) {
    Connection* on = x11::shared();
    allowed &= COPY | MOVE | LINK;
    if (!on || forms.empty() || !allowed) return 0;
    listen(*on);
    Source source(*on, allowed);
    Window window = 0;
    bool started = false;
    unsigned char escape = 0;
    on->run([&] {
        {
            std::lock_guard<std::mutex> held(state);
            if (!watched.empty()) window = watched.begin()->first;
        }
        started = source.begin(forms);
        if (started) source.attach();
        escape = x.XKeysymToKeycode(on->display, ESCAPE_KEYSYM);
    });
    if (!started) return 0;

    auto between = [&] {
        pump();
        if (tick) tick(context);
    };
    bool released = false, cancelled = false;
    int shown = -1;
    while (!released && !cancelled) {
        Clock::time_point frame = Clock::now();
        on->run([&] {
            Window root = 0, child = 0;
            int rx = 0, ry = 0, wx = 0, wy = 0;
            unsigned mask = 0;
            x.XQueryPointer(on->display, on->root, &root, &child, &rx, &ry, &wx, &wy, &mask);
            char keys[32] = {0};
            x.XQueryKeymap(on->display, keys);
            cancelled = escape && (keys[escape / 8] & (1 << (escape % 8)));
            released = !(mask & BUTTONS);
            if (cancelled || released) return;
            Window under = source.awareAt(rx, ry);
            if (under != source.target) source.enter(under);
            source.position(rx, ry, mask);
            int effect = atoms(*on).effect(source.accepted);
            if (effect != shown) showCursor(*on, window, shown = effect);
        });
        between();
        std::this_thread::sleep_for(std::chrono::milliseconds(std::max<long>(1, FRAME_MS - since(frame))));
    }
    int effect = 0;
    if (released) effect = source.release(between);
    on->run([&] {
        if (cancelled) source.leave();
        source.end();
        if (window && shown >= 0) x.XUndefineCursor(on->display, window);
    });
    return effect;
}

// ── Tests ───────────────────────────────────────────────────────────────────────────────────────

intptr_t testWindow() {
    x11::Display* host = testHost();
    if (!host) return 0;
    Window window = x.XCreateSimpleWindow(host, x.XDefaultRootWindow(host), 0, 0, 200, 100, 0, 0, 0);
    // There for our connection before this returns
    x.XSync(host, 0);
    return (intptr_t) window;
}

intptr_t testDisplay() {
    return (intptr_t) testHost();
}

void testEvents() {
    x11::Display* host = testHost();
    if (!host) return;
    Event event;
    while (x.XPending(host)) x.XNextEvent(host, &event);
}

bool testPointer(intptr_t handle, int px, int py, int button) {
    typedef int (*Motion)(x11::Display*, int, int, int, unsigned long);
    typedef int (*Button)(x11::Display*, unsigned, int, unsigned long);
    static void* library = dlopen("libXtst.so.6", RTLD_LAZY);
    static Motion motion = library ? (Motion) dlsym(library, "XTestFakeMotionEvent") : nullptr;
    static Button press = library ? (Button) dlsym(library, "XTestFakeButtonEvent") : nullptr;
    Connection* on = x11::shared();
    if (!on || !motion || !press) return false;
    on->run([&] {
        Window window = (Window) handle, child = 0;
        int rx = 0, ry = 0;
        x.XMapRaised(on->display, window);
        x.XTranslateCoordinates(on->display, window, on->root, px, py, &rx, &ry, &child);
        motion(on->display, -1, rx, ry, 0);
        if (button >= 0) press(on->display, 1, button, 0);
    });
    return true;
}

/** A second connection drags to the window and lets go, as another program would, with no pointer moved. */
int testDrop(intptr_t handle, const std::vector<Form>& forms, int px, int py, int allowed) {
    Window window = (Window) handle;
    {
        std::lock_guard<std::mutex> held(state);
        if (!watched.count(window)) return -1;
    }
    static Connection* peer = Connection::open();
    if (!peer) return -1;
    Source source(*peer, allowed & (COPY | MOVE | LINK));
    bool started = false;
    peer->run([&] {
        started = source.begin(forms);
        if (!started) return;
        source.attach();
        int rx = 0, ry = 0;
        Window child = 0;
        x.XTranslateCoordinates(peer->display, window, peer->root, px, py, &rx, &ry, &child);
        source.enter(window);
        source.position(rx, ry, 0);
    });
    if (!started) return -1;
    auto host = [] {
        testEvents();
        pump();
    };
    // Rests where it is, saying nothing more
    for (Clock::time_point from = Clock::now(); since(from) < 4 * REST_MS;) {
        host();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    int effect = source.release(host);
    peer->run([&] { source.end(); });
    // The leave of a refused drag is still on its way
    Clock::time_point from = Clock::now();
    while (since(from) < 100) {
        host();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return effect;
}

}
#endif
