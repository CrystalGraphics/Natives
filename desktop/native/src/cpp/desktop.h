// What each system's source answers. Names are MIME types, in UTF-8.
#ifndef CRYSTAL_DESKTOP_H
#define CRYSTAL_DESKTOP_H

#include <cstddef>
#include <cstdint>
#include <string>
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

// For tests: a hidden window, and what a drag from another program would do to it.
intptr_t testWindow();
int testDrop(intptr_t window, const std::vector<Form>& forms, int x, int y, int allowed);
std::string isolate();
std::string station();

}

#endif
