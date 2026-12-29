// File icons from NSWorkspace, drawn into pixels with CoreGraphics.
#ifdef __APPLE__
#include <cstring>
#include <vector>
#include "desktop.h"
#include "mac.h"

namespace desktop {
namespace {

using namespace mac;

struct Rect {
    double x, y, width, height;
};

struct Graphics {
    void* (*colorSpace)();
    void* (*context)(void*, size_t, size_t, size_t, size_t, void*, uint32_t);
    void (*draw)(void*, Rect, void*);
    void (*releaseContext)(void*);
    void (*releaseColorSpace)(void*);
    bool loaded;

    Graphics() : loaded(false) {
        void* cg = dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", RTLD_LAZY);
        if (!cg) return;
        colorSpace = (void* (*)()) dlsym(cg, "CGColorSpaceCreateDeviceRGB");
        context = (void* (*)(void*, size_t, size_t, size_t, size_t, void*, uint32_t)) dlsym(cg, "CGBitmapContextCreate");
        draw = (void (*)(void*, Rect, void*)) dlsym(cg, "CGContextDrawImage");
        releaseContext = (void (*)(void*)) dlsym(cg, "CGContextRelease");
        releaseColorSpace = (void (*)(void*)) dlsym(cg, "CGColorSpaceRelease");
        loaded = colorSpace && context && draw && releaseContext && releaseColorSpace;
    }
};

const uint32_t PREMULTIPLIED_LAST = 1;

}

bool icon(const std::string& path, bool real, int size, Bytes& out) {
    static const Graphics graphics;
    if (!runtime().loaded || !graphics.loaded || size <= 0) return false;
    Pool pool;
    id workspace = send<id>(named("NSWorkspace"), "sharedWorkspace");
    size_t dot = path.rfind('.');
    id image = real ? send<id>(workspace, "iconForFile:", string(path))
            : send<id>(workspace, "iconForFileType:", string(dot == std::string::npos ? "" : path.substr(dot + 1)));
    if (!image) return false;
    Rect area = {0, 0, (double) size, (double) size};
    // The representation nearest the rect's size, so a small icon is the small drawing
    void* drawing = send<void*>(image, "CGImageForProposedRect:context:hints:", &area, (id) nullptr, (id) nullptr);
    if (!drawing) return false;
    out.assign(8 + (size_t) size * size * 4, 0);
    int32_t header[2] = {size, size};
    memcpy(out.data(), header, 8);
    void* space = graphics.colorSpace();
    void* context = graphics.context(out.data() + 8, size, size, 8, (size_t) size * 4, space, PREMULTIPLIED_LAST);
    graphics.releaseColorSpace(space);
    if (!context) return false;
    Rect whole = {0, 0, (double) size, (double) size};
    graphics.draw(context, whole, drawing);
    graphics.releaseContext(context);
    for (size_t i = 8; i < out.size(); i += 4) {
        unsigned alpha = out[i + 3];
        if (alpha == 0 || alpha == 255) continue;
        for (size_t c = 0; c < 3; c++) {
            unsigned straight = out[i + c] * 255u / alpha;
            out[i + c] = (uint8_t) (straight > 255 ? 255 : straight);
        }
    }
    return true;
}

}
#endif
