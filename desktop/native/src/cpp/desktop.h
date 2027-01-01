// What each system's source answers. Names are MIME types, in UTF-8.
#ifndef CRYSTAL_DESKTOP_H
#define CRYSTAL_DESKTOP_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace desktop {

typedef std::vector<uint8_t> Bytes;

struct Form {
    std::string format;
    Bytes data;
};

bool supported();
long long sequence();
std::vector<std::string> formats();
bool read(const std::string& format, Bytes& out);
bool write(const std::vector<Form>& forms);

/** What a drag carries and where it is, readable only during the call it's handed to. */
struct Incoming {
    virtual ~Incoming() {}
    virtual std::vector<std::string> formats() = 0;
    virtual bool read(const std::string& format, Bytes& out) = 0;
    int x, y, allowed, keys;
};

/** A window's answer to what is dragged over it. Effects are 1 copy, 2 move, 4 link, 0 none. */
struct Target {
    virtual ~Target() {}
    virtual int over(Incoming& drag) = 0;
    virtual void leave() = 0;
    virtual int drop(Incoming& drag) = 0;
};

/** Takes the window's drops; the target is deleted by unwatch, or here when this fails. */
bool watch(intptr_t window, Target* target);
void unwatch(intptr_t window);
/** Drags the forms out from the calling thread, which it holds until the button is let go. */
int drag(const std::vector<Form>& forms, int allowed, void (*tick)(void*), void* context);

/** The picture the system shows for a file, as width and height ints then RGBA rows; real reads the file itself. */
bool icon(const std::string& path, bool real, int size, Bytes& out);

/** What the system's media controls show. A duration of 0 or less has no seek bar. */
struct MediaShowing {
    std::string title, artist;
    bool playing;
    double position, duration;   // seconds
};
enum { MEDIA_PLAY = 1, MEDIA_PAUSE = 2, MEDIA_STOP = 3, MEDIA_SEEK = 4 };
struct MediaPress {
    int button;
    double position;             // MEDIA_SEEK's
};
/** Shows it on the window's media controls; false where there are none. On the window's thread. */
bool mediaShow(intptr_t window, const MediaShowing& showing);
/** A PNG, JPEG or BMP file to show on the card, or empty for none. */
bool mediaArtwork(intptr_t window, const std::string& image);
void mediaClear();
bool mediaPoll(MediaPress& out);

/** How awake to keep the machine: as it pleases, from sleeping, or its screen on too. */
enum { AWAKE_NOT = 0, AWAKE_SYSTEM = 1, AWAKE_DISPLAY = 2 };
/** False where the system would not. Any thread, one at a time. */
bool keepAwake(int level);

/** The system's own open dialog. Names, patterns and paths are UTF-8; patterns are {@code *.png;*.jpg}. */
struct DialogRequest {
    std::string title, folder;
    std::vector<std::pair<std::string, std::string> > filters;
    bool folders, many;
};

bool dialogSupported();
/** Shows it over {@code window} and returns once answered, on a thread that has done nothing else; empty if cancelled. */
std::vector<std::string> dialog(intptr_t window, const DialogRequest& request);
/** The calling thread, for {@code answerDialog}. */
unsigned long dialogThread();
/** Answers the dialog showing on {@code thread}: false cancels it. False while there is none. */
bool answerDialog(unsigned long thread, bool accept);

/** The system's alert sound, or nothing where it has none. Any thread. */
void alert();
/** Windows' sound for a window pinned or unpinned; nothing elsewhere. Any thread. */
void pinSound(bool pinned);

// For tests: a hidden window, and what a drag from another program would do to it.
intptr_t testWindow();
int testDrop(intptr_t window, const std::vector<Form>& forms, int x, int y, int allowed);
std::string isolate();
std::string station();

#if !defined(_WIN32) && !defined(__APPLE__)
/** As watch above, with the toolkit's Display* the window's messages are read by. */
bool watch(intptr_t window, intptr_t display, Target* target);
/** Hands queued drags to their targets, on the thread that pumps the window. */
void pump();
/** Gives what we hold to the clipboard manager, before the process goes. */
void persist();

// For tests: the connection that holds testWindow, as a toolkit would, and reads it.
intptr_t testDisplay();
void testEvents();

// For tests: a second connection, as another program.
intptr_t testPeer();
std::vector<std::string> testPeerTargets(intptr_t peer);
bool testPeerRead(intptr_t peer, const std::string& target, Bytes& out);
bool testPeerWrite(intptr_t peer, const std::vector<Form>& forms);
void testPeerHang(intptr_t peer, int ms);
/** Moves the pointer to a place in the window, shown first; button 1 presses, 0 releases, -1 neither. */
bool testPointer(intptr_t window, int x, int y, int button);
#endif

}

#endif
