// The connection and the ICCCM selection transfer, both ways: TARGETS, MULTIPLE, TIMESTAMP and INCR.
// Follows Chromium's ui/base/x/selection_owner.cc and selection_requestor.cc (BSD-3).
#if !defined(_WIN32) && !defined(__APPLE__)
#include <dlfcn.h>
#include <poll.h>
#include <unistd.h>
#include <algorithm>
#include <cstring>
#include <thread>
#include "x11.h"

namespace desktop {
namespace x11 {

Xlib x;

namespace {

const int REPLY_MS = 1000, TARGETS_MS = 250;

ErrorHandler previous = nullptr;
std::atomic<Display*> ourDisplays[4];

// A program that asked and closed its window would otherwise end the process. Errors of the host's connections are its own.
int ignoreOurs(Display* display, ErrorEvent* error) {
    for (auto& each : ourDisplays) {
        if (each.load() == display) return 0;
    }
    return previous ? previous(display, error) : 0;
}

bool load() {
    static const bool loaded = [] {
        void* library = dlopen("libX11.so.6", RTLD_LAZY | RTLD_GLOBAL);
        if (!library) return false;
#define LOAD(function, result, ...) \
        x.function = (result (*)(__VA_ARGS__)) dlsym(library, #function); \
        if (!x.function) return false;
        XLIB(LOAD)
#undef LOAD
        // Both optional: changes go uncounted without one, drags keep their cursor without the other
        if (void* fixes = dlopen("libXfixes.so.3", RTLD_LAZY)) {
            x.queryFixes = (int (*)(Display*, int*, int*)) dlsym(fixes, "XFixesQueryExtension");
            x.selectFixes = (void (*)(Display*, Window, Atom, unsigned long)) dlsym(fixes, "XFixesSelectSelectionInput");
        }
        if (void* cursors = dlopen("libXcursor.so.1", RTLD_LAZY)) {
            x.loadCursor = (Cursor (*)(Display*, const char*)) dlsym(cursors, "XcursorLibraryLoadCursor");
        }
        return true;
    }();
    return loaded;
}

}

void Owned::add(Atom target, Atom type, const std::function<Shared()>& make) {
    if (!offers.count(target)) order.push_back(target);
    Offer each = {type, make, Shared()};
    offers[target] = each;
}

void Owned::add(Atom target, const Shared& data) {
    add(target, target, [data] { return data; });
}

Connection* Connection::open() {
    if (!load()) return nullptr;
    Display* display = x.XOpenDisplay(nullptr);
    if (!display) return nullptr;
    static std::once_flag handling;
    std::call_once(handling, [] { previous = x.XSetErrorHandler(ignoreOurs); });
    for (auto& each : ourDisplays) {
        Display* empty = nullptr;
        if (each.compare_exchange_strong(empty, display)) break;
    }

    Connection* c = new Connection();
    c->display = display;
    c->root = x.XDefaultRootWindow(display);
    c->window = x.XCreateSimpleWindow(display, c->root, 0, 0, 1, 1, 0, 0, 0);
    x.XSelectInput(display, c->window, PROPERTY_CHANGE_MASK);
    c->clipboard = c->atom("CLIPBOARD");
    c->targets = c->atom("TARGETS");
    c->incr = c->atom("INCR");
    c->utf8 = c->atom("UTF8_STRING");
    c->latin = STRING_TYPE;
    c->timestamp = c->atom("TIMESTAMP");
    c->multiple = c->atom("MULTIPLE");
    c->atomPair = c->atom("ATOM_PAIR");
    c->saveTargets = c->atom("SAVE_TARGETS");
    c->clipboardManager = c->atom("CLIPBOARD_MANAGER");
    c->stamp = c->atom("CRYSTAL_STAMP");
    for (int i = 0; i < 4; i++) {
        c->transfer[i] = c->atom("CRYSTAL_DESKTOP_" + std::to_string(i));
        c->targetsProperty[i] = c->atom("CRYSTAL_TARGETS_" + std::to_string(i));
    }

    long units = x.XExtendedMaxRequestSize(display);
    if (units <= 0) units = x.XMaxRequestSize(display);
    c->chunk = std::min<size_t>((size_t) units * 4 - 1024, 1u << 20);

    if (x.queryFixes && x.selectFixes) {
        int event = 0, error = 0;
        if (x.queryFixes(display, &event, &error)) {
            c->fixesEvent = event;
            c->watchesChanges = true;
        }
    }
    if (pipe(c->wake) != 0) return nullptr;
    c->watchClipboard(c->clipboard);
    std::thread(&Connection::loop, c).detach();
    return c;
}

Connection* shared() {
    static Connection* opened = Connection::open();
    return opened;
}

void Connection::run(const std::function<void()>& next) {
    std::lock_guard<std::mutex> one(calls);
    std::unique_lock<std::mutex> held(lock);
    job = &next;
    done = false;
    // 0 asks for the job; 1 says events were posted
    char byte = 0;
    if (::write(wake[1], &byte, 1) != 1) return;
    finished.wait(held, [this] { return done; });
}

void Connection::post(const Event& event) {
    {
        std::lock_guard<std::mutex> held(posting);
        posted.push_back(event);
    }
    char byte = 1;
    if (::write(wake[1], &byte, 1) != 1) return;
}

void Connection::drain() {
    Event event;
    while (x.XPending(display)) {
        x.XNextEvent(display, &event);
        handle(event);
    }
    for (;;) {
        {
            std::lock_guard<std::mutex> held(posting);
            if (posted.empty()) return;
            event = posted.front();
            posted.pop_front();
        }
        handle(event);
    }
}

void Connection::loop() {
    for (;;) {
        drain();
        pollfd fds[2] = {{x.XConnectionNumber(display), POLLIN, 0}, {wake[0], POLLIN, 0}};
        poll(fds, 2, -1);
        if (!(fds[1].revents & POLLIN)) continue;
        char byte;
        if (::read(wake[0], &byte, 1) != 1) continue;
        // What arrived before the call is seen by it
        drain();
        if (byte) continue;
        std::lock_guard<std::mutex> held(lock);
        (*job)();
        x.XFlush(display);
        done = true;
        finished.notify_all();
    }
}

bool Connection::await(int ms, const std::function<bool(const Event&)>& wanted) {
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    x.XFlush(display);
    for (;;) {
        while (x.XPending(display)) {
            Event event;
            x.XNextEvent(display, &event);
            if (wanted(event)) return true;
            handle(event);
            // A predicate on state the handler sets
            Event nothing;
            nothing.type = 0;
            if (wanted(nothing)) return true;
        }
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
        if (left <= 0) return false;
        pollfd fd = {x.XConnectionNumber(display), POLLIN, 0};
        poll(&fd, 1, (int) left);
    }
}

Atom Connection::atom(const std::string& name) {
    return x.XInternAtom(display, name.c_str(), 0);
}

std::vector<std::string> Connection::names(const std::vector<Atom>& atoms) {
    std::vector<std::string> out;
    if (atoms.empty()) return out;
    std::vector<char*> chars(atoms.size(), nullptr);
    // One round trip for all of them
    x.XGetAtomNames(display, const_cast<Atom*>(atoms.data()), (int) atoms.size(), chars.data());
    for (char* each : chars) {
        out.push_back(each ? each : "");
        if (each) x.XFree(each);
    }
    return out;
}

Time Connection::now() {
    Time at = 0;
    // Appending nothing still reports the change, with the server's time
    x.XChangeProperty(display, window, stamp, STRING_TYPE, 8, APPEND, nullptr, 0);
    await(REPLY_MS, [&](const Event& e) {
        if (e.type != PROPERTY_NOTIFY || e.property.window != window || e.property.atom != stamp) return false;
        at = e.property.time;
        return true;
    });
    return at;
}

bool Connection::own(Atom selection, Owned content) {
    content.since = now();
    bool empty = content.offers.empty();
    x.XSetSelectionOwner(display, selection, empty ? 0 : window, content.since);
    bool held = empty || x.XGetSelectionOwner(display, selection) == window;
    if (empty || !held) owned.erase(selection);
    else owned[selection] = std::move(content);
    return held;
}

bool Connection::property(Window from, Atom name, bool remove, Bytes& out, Atom& type) {
    int format = 0;
    unsigned long count = 0, left = 0;
    unsigned char* data = nullptr;
    if (x.XGetWindowProperty(display, from, name, 0, (long) (LARGEST / 4), remove, 0, &type, &format, &count, &left,
            &data) != 0) return false;
    // 32-bit items arrive as longs
    size_t size = count * (format == 32 ? sizeof(long) : format / 8);
    if (data) {
        out.insert(out.end(), data, data + size);
        x.XFree(data);
    }
    return type != 0 && !left;
}

std::vector<Atom> Connection::atomProperty(Window from, Atom name) {
    Bytes bytes;
    Atom type = 0;
    std::vector<Atom> out;
    if (!property(from, name, false, bytes, type)) return out;
    out.resize(bytes.size() / sizeof(Atom));
    if (!out.empty()) memcpy(out.data(), bytes.data(), out.size() * sizeof(Atom));
    return out;
}

bool Connection::convert(Atom selection, Atom target, Bytes& out, Atom* as) {
    out.clear();
    auto mine = owned.find(selection);
    if (mine != owned.end()) {
        auto found = mine->second.offers.find(target);
        if (found == mine->second.offers.end()) return false;
        out = *found->second.bytes();
        if (as) *as = found->second.type;
        return true;
    }
    if (!x.XGetSelectionOwner(display, selection)) return false;
    // A property of the request's own and its time: a late reply to one given up on can't be taken for this
    Atom into = transfer[turn++ % 4];
    x.XDeleteProperty(display, window, into);
    Time at = now();
    x.XConvertSelection(display, selection, target, into, window, at);
    Atom answered = 0;
    if (!await(REPLY_MS, [&](const Event& e) {
        if (e.type != SELECTION_NOTIFY || e.notify.selection != selection || e.notify.target != target
                || e.notify.time != at) return false;
        answered = e.notify.property;
        return true;
    }) || answered != into) return false;

    Atom type = 0;
    Bytes value;
    if (!property(window, into, true, value, type)) return false;
    if (type != incr) {
        out.swap(value);
        if (as) *as = type;
        return true;
    }
    // In pieces, each asked for by deleting the last; an empty one ends it
    if (value.size() >= sizeof(long)) {
        long expected = 0;
        memcpy(&expected, value.data(), sizeof expected);
        if (expected > 0 && (size_t) expected <= LARGEST) out.reserve((size_t) expected);
    }
    for (;;) {
        if (!await(REPLY_MS, [&](const Event& e) {
            return e.type == PROPERTY_NOTIFY && e.property.window == window && e.property.atom == into
                    && e.property.state == NEW_VALUE;
        })) return false;
        size_t before = out.size();
        if (!property(window, into, true, out, type) || out.size() > LARGEST) return false;
        if (as) *as = type;
        if (out.size() == before) return true;
    }
}

bool Connection::give(Owned& from, Window requestor, Atom target, Atom property) {
    if (target == targets) {
        std::vector<Atom> list = from.order;
        list.push_back(targets);
        list.push_back(timestamp);
        list.push_back(multiple);
        x.XChangeProperty(display, requestor, property, ATOM_TYPE, 32, REPLACE, (const unsigned char*) list.data(),
                (int) list.size());
        return true;
    }
    if (target == timestamp) {
        long at = (long) from.since;
        x.XChangeProperty(display, requestor, property, CARDINAL_TYPE, 32, REPLACE, (const unsigned char*) &at, 1);
        return true;
    }
    auto found = from.offers.find(target);
    if (found == from.offers.end()) return false;
    const Shared& data = found->second.bytes();
    Atom type = found->second.type;
    if (data->size() <= chunk) {
        x.XChangeProperty(display, requestor, property, type, 8, REPLACE, data->data(), (int) data->size());
        return true;
    }
    if (requestor != window) x.XSelectInput(display, requestor, PROPERTY_CHANGE_MASK);
    long size = (long) data->size();
    x.XChangeProperty(display, requestor, property, incr, 32, REPLACE, (const unsigned char*) &size, 1);
    Outgoing out = {data, type, 0};
    sending[std::make_pair(requestor, property)] = out;
    return true;
}

void Connection::answer(const RequestEvent& asked) {
    // An obsolete client leaves the property out
    Atom property = asked.property ? asked.property : asked.target;
    bool filled = false;
    auto found = owned.find(asked.selection);
    if (found != owned.end()) {
        if (asked.target == multiple && asked.property) {
            std::vector<Atom> pairs = atomProperty(asked.requestor, property);
            for (size_t i = 0; i + 1 < pairs.size(); i += 2) {
                if (!give(found->second, asked.requestor, pairs[i], pairs[i + 1])) pairs[i + 1] = 0;
            }
            x.XChangeProperty(display, asked.requestor, property, atomPair, 32, REPLACE,
                    (const unsigned char*) pairs.data(), (int) pairs.size());
            filled = true;
        } else filled = give(found->second, asked.requestor, asked.target, property);
    }
    Event reply;
    memset(&reply, 0, sizeof reply);
    reply.notify.type = SELECTION_NOTIFY;
    reply.notify.requestor = asked.requestor;
    reply.notify.selection = asked.selection;
    reply.notify.target = asked.target;
    reply.notify.property = filled ? property : 0;
    reply.notify.time = asked.time;
    x.XSendEvent(display, asked.requestor, 0, 0, &reply);
    x.XFlush(display);
}

void Connection::watchClipboard(Atom selection) {
    clipboard = selection;
    if (watchesChanges) x.selectFixes(display, window, selection, 1);
    changes++;
    x.XFlush(display);
}

void Connection::askTargets() {
    askedOf = changes.load();
    askedAt = std::chrono::steady_clock::now();
    Atom into = targetsProperty[++asks % 4];
    x.XDeleteProperty(display, window, into);
    x.XConvertSelection(display, clipboard, targets, into, window, 0);
    x.XFlush(display);
}

bool Connection::clipboardTargets(std::vector<Atom>& out) {
    auto mine = owned.find(clipboard);
    if (mine != owned.end()) {
        out = mine->second.order;
        return true;
    }
    if (!x.XGetSelectionOwner(display, clipboard)) {
        out.clear();
        return true;
    }
    long long current = changes.load();
    if (!watchesChanges || targetsOf != current) {
        if (!watchesChanges || askedOf != current) {
            if (!watchesChanges) changes++;
            current = changes.load();
            askTargets();
        }
        // An owner that has not answered in this long is not waited for again; its answer is still taken when it comes
        auto spent = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - askedAt);
        int left = TARGETS_MS - (int) spent.count();
        if (left > 0) await(left, [&](const Event&) { return targetsOf == current; });
        if (targetsOf != current) return false;
    }
    out = offeredTargets;
    return true;
}

void Connection::handle(const Event& event) {
    if (event.type == SELECTION_REQUEST) answer(event.request);
    else if (event.type == SELECTION_CLEAR) {
        // Ours again already, where the clear is for an earlier ownership
        if (x.XGetSelectionOwner(display, event.request.requestor) == window) return;
        // XSelectionClearEvent puts the selection where a request has its requestor
        owned.erase((Atom) event.request.requestor);
    } else if (event.type == SELECTION_NOTIFY && event.notify.selection == clipboard && event.notify.target == targets
            && (event.notify.property == targetsProperty[asks % 4] || !event.notify.property)) {
        offeredTargets = event.notify.property ? atomProperty(window, event.notify.property) : std::vector<Atom>();
        targetsOf = askedOf;
    } else if (event.type == PROPERTY_NOTIFY && event.property.state == DELETED) {
        auto found = sending.find(std::make_pair(event.property.window, event.property.atom));
        if (found == sending.end()) return;
        Outgoing& out = found->second;
        size_t size = std::min(chunk, out.data->size() - out.at);
        x.XChangeProperty(display, found->first.first, found->first.second, out.type, 8, REPLACE,
                out.data->data() + out.at, (int) size);
        out.at += size;
        if (!size) sending.erase(found);
        x.XFlush(display);
    } else if (fixesEvent >= 0 && event.type == fixesEvent) {
        changes++;
        // Asked now, so whoever wants to know has no wait
        if (!owned.count(clipboard) && x.XGetSelectionOwner(display, clipboard)) askTargets();
    } else if ((event.type == CLIENT_MESSAGE || event.type == DESTROY_NOTIFY) && other) other(event);
}

}
}
#endif
