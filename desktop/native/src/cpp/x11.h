// What the X11 clipboard and drag code share: Xlib loaded at run time (the build has no X headers), and a connection
// with a thread of its own that serves our selections and reads other programs'.
#ifndef CRYSTAL_X11_H
#define CRYSTAL_X11_H

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include "desktop.h"

namespace desktop {
namespace x11 {

typedef unsigned long Atom;
typedef unsigned long Window;
typedef unsigned long Cursor;
typedef unsigned long Time;
struct Display;

// Xlib's event layouts on 64-bit
struct AnyEvent { int type; unsigned long serial; int sent; Display* display; Window window; };
struct RequestEvent {
    int type; unsigned long serial; int sent; Display* display;
    Window owner, requestor; Atom selection, target, property; Time time;
};
struct NotifyEvent {
    int type; unsigned long serial; int sent; Display* display;
    Window requestor; Atom selection, target, property; Time time;
};
struct PropertyEvent {
    int type; unsigned long serial; int sent; Display* display;
    Window window; Atom atom; Time time; int state;
};
struct MessageEvent {
    int type; unsigned long serial; int sent; Display* display;
    Window window; Atom message; int format; long data[5];
};
struct DestroyEvent { int type; unsigned long serial; int sent; Display* display; Window from, window; };
union Event {
    int type;
    AnyEvent any;
    RequestEvent request;
    NotifyEvent notify;
    PropertyEvent property;
    MessageEvent message;
    DestroyEvent destroy;
    long size[24];
};
struct ErrorEvent { int type; Display* display; };
typedef int (*ErrorHandler)(Display*, ErrorEvent*);
/** How Xlib turns the server's bytes into an event of one type, per connection. */
typedef int (*WireToEvent)(Display*, Event*, void*);

enum {
    DESTROY_NOTIFY = 17, PROPERTY_NOTIFY = 28, SELECTION_CLEAR = 29, SELECTION_REQUEST = 30, SELECTION_NOTIFY = 31,
    CLIENT_MESSAGE = 33
};
enum { NEW_VALUE = 0, DELETED = 1, REPLACE = 0, APPEND = 2 };
const long STRUCTURE_NOTIFY_MASK = 1L << 17, PROPERTY_CHANGE_MASK = 1L << 22;
const Atom ATOM_TYPE = 4, CARDINAL_TYPE = 6, STRING_TYPE = 31, WINDOW_TYPE = 33;
const size_t LARGEST = 256u * 1024 * 1024;

#define XLIB(X) \
    X(XOpenDisplay, Display*, const char*) \
    X(XDefaultRootWindow, Window, Display*) \
    X(XCreateSimpleWindow, Window, Display*, Window, int, int, unsigned, unsigned, unsigned, unsigned long, unsigned long) \
    X(XDestroyWindow, int, Display*, Window) \
    X(XInternAtom, Atom, Display*, const char*, int) \
    X(XGetAtomNames, int, Display*, Atom*, int, char**) \
    X(XFree, int, void*) \
    X(XSetSelectionOwner, int, Display*, Atom, Window, Time) \
    X(XGetSelectionOwner, Window, Display*, Atom) \
    X(XConvertSelection, int, Display*, Atom, Atom, Atom, Window, Time) \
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
    X(XExtendedMaxRequestSize, long, Display*) \
    X(XQueryPointer, int, Display*, Window, Window*, Window*, int*, int*, int*, int*, unsigned*) \
    X(XTranslateCoordinates, int, Display*, Window, Window, int, int, int*, int*, Window*) \
    X(XQueryKeymap, int, Display*, char*) \
    X(XKeysymToKeycode, unsigned char, Display*, unsigned long) \
    X(XDefineCursor, int, Display*, Window, Cursor) \
    X(XMapRaised, int, Display*, Window) \
    X(XSync, int, Display*, int) \
    X(XESetWireToEvent, WireToEvent, Display*, int, WireToEvent) \
    X(XUndefineCursor, int, Display*, Window) \
    X(XSetErrorHandler, ErrorHandler, ErrorHandler) \
    X(XBell, int, Display*, int)

struct Xlib {
#define DECLARE(name, result, ...) result (*name)(__VA_ARGS__);
    XLIB(DECLARE)
#undef DECLARE
    int (*queryFixes)(Display*, int*, int*);
    void (*selectFixes)(Display*, Window, Atom, unsigned long);
    Cursor (*loadCursor)(Display*, const char*);
};

extern Xlib x;

typedef std::shared_ptr<const Bytes> Shared;

/** One form of an owned selection, made when it is first asked for. */
struct Offer {
    Atom type;
    std::function<Shared()> make;
    Shared made;
    const Shared& bytes() {
        if (!made) made = make();
        return made;
    }
};

/** What a connection holds while it owns a selection. */
struct Owned {
    std::vector<Atom> order;
    std::map<Atom, Offer> offers;
    Time since = 0;

    void add(Atom target, Atom type, const std::function<Shared()>& make);
    void add(Atom target, const Shared& data);
};

/**
 * A connection to the display and the thread that alone uses it. Everything but {@link run} is called inside a job.
 *
 *   connection->run([&] { connection->convert(selection, target, out); });
 */
class Connection {
public:
    /** Opens one, or null with no display or no libX11. Never closed: its thread runs as long as the process. */
    static Connection* open();

    /** Runs {@code job} on the connection's thread and waits for it. */
    void run(const std::function<void()>& job);

    /** Handles an event another connection read, on the connection's thread. Any thread. */
    void post(const Event& event);

    Display* display = nullptr;
    Window root = 0, window = 0;
    size_t chunk = 0;
    /** Counts the clipboard's changes, as XFixes reports them and as we make them. */
    std::atomic<long long> changes;
    bool watchesChanges = false;
    Atom clipboard = 0, targets = 0, incr = 0, utf8 = 0, latin = 0, timestamp = 0, multiple = 0, atomPair = 0,
            saveTargets = 0, clipboardManager = 0;

    /** Selections of ours. Absent means another program's, or nobody's. */
    std::map<Atom, Owned> owned;
    /** Client messages and destroyed windows, for drag and drop. */
    std::function<void(const Event&)> other;

    Atom atom(const std::string& name);
    std::vector<std::string> names(const std::vector<Atom>& atoms);
    /** The server's clock, which selections are owned and asked by. */
    Time now();
    /** Takes {@code selection} with what {@code content} holds; an empty one gives it up. */
    bool own(Atom selection, Owned content);
    /**
     * The selection's content as {@code target}; false where the owner refuses, or says nothing for a second.
     * {@code type} is what it came as.
     */
    bool convert(Atom selection, Atom target, Bytes& out, Atom* type = nullptr);
    /** A property's value, of up to LARGEST bytes. */
    bool property(Window from, Atom name, bool remove, Bytes& out, Atom& type);
    std::vector<Atom> atomProperty(Window from, Atom name);
    /** Handles events until {@code wanted} takes one or answers true, or {@code ms} pass. */
    bool await(int ms, const std::function<bool(const Event&)>& wanted);
    void handle(const Event& event);

    // ── The clipboard's targets, asked for as soon as it changes ──────────────────────────────

    /** Watches {@code selection} as the clipboard. */
    void watchClipboard(Atom selection);
    /** The clipboard owner's targets, waiting at most 250 ms after they were first asked for. */
    bool clipboardTargets(std::vector<Atom>& out);

private:
    struct Outgoing { Shared data; Atom type; size_t at; };
    std::map<std::pair<Window, Atom>, Outgoing> sending;
    std::vector<Atom> offeredTargets;
    long long targetsOf = -1, askedOf = -1;
    Atom targetsProperty[4] = {}, transfer[4] = {}, stamp = 0;
    unsigned turn = 0, asks = 0;
    int fixesEvent = -1;
    std::chrono::steady_clock::time_point askedAt;

    std::mutex calls, lock, posting;
    std::deque<Event> posted;
    std::condition_variable finished;
    const std::function<void()>* job = nullptr;
    bool done = false;
    int wake[2] = {-1, -1};

    Connection() : changes(1) {}
    void loop();
    void answer(const RequestEvent& asked);
    bool give(Owned& from, Window requestor, Atom target, Atom property);
    void askTargets();
    void drain();
};

/** The connection the clipboard and drags of this process use. */
Connection* shared();

std::string latinToUtf8(const Bytes& in);
Bytes utf8ToLatin(const Bytes& in);

/** Offers {@code forms} under every name other programs ask for them by. */
Owned offer(Connection& on, const std::vector<Form>& forms);
/** The MIME names behind targets, with those we can make from what's there. */
std::vector<std::string> mimeNames(const std::vector<std::string>& targets);
/** Reads {@code format} from a selection offering {@code targets}. */
bool readForm(Connection& on, Atom selection, const std::vector<Atom>& targets, const std::string& format, Bytes& out);

}
}

#endif
