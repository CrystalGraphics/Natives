// NSPasteboard through the Objective-C runtime, loaded at run time: the build has no AppKit headers.
// Format choices follow Chromium's ui/base/clipboard/clipboard_mac.mm (BSD-3).
#ifdef __APPLE__
#include <dlfcn.h>
#include <cstring>
#include "desktop.h"

namespace desktop {
namespace {

typedef void* id;
typedef void* SEL;

const unsigned long LARGEST = 256ul * 1024 * 1024;

const char* const TEXT_TYPE = "public.utf8-plain-text";
const char* const HTML_TYPE = "public.html";
const char* const PNG_TYPE = "public.png";
const char* const SVG_TYPE = "public.svg-image";
const char* const TIFF_TYPE = "public.tiff";
const char* const FILE_TYPE = "public.file-url";
// What other programs are told the HTML's bytes are
const char* const CHARSET = "<meta charset='utf-8'>";

struct Runtime {
    id (*getClass)(const char*);
    SEL (*selector)(const char*);
    void* send;
    void* (*push)();
    void (*pop)(void*);
    bool loaded;

    Runtime() : getClass(nullptr), selector(nullptr), send(nullptr), push(nullptr), pop(nullptr), loaded(false) {
        void* objc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_LAZY | RTLD_GLOBAL);
        void* appKit = dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_LAZY | RTLD_GLOBAL);
        if (!objc || !appKit) return;
        getClass = (id (*)(const char*)) dlsym(objc, "objc_getClass");
        selector = (SEL (*)(const char*)) dlsym(objc, "sel_registerName");
        send = dlsym(objc, "objc_msgSend");
        push = (void* (*)()) dlsym(objc, "objc_autoreleasePoolPush");
        pop = (void (*)(void*)) dlsym(objc, "objc_autoreleasePoolPop");
        loaded = getClass && selector && send && push && pop;
    }
};

Runtime& runtime() {
    static Runtime loaded;
    return loaded;
}

/** A message, cast to its exact signature, which arm64 needs. */
template <class R, class... A>
R send(id to, const char* message, A... args) {
    typedef R (*Signature)(id, SEL, A...);
    return ((Signature) runtime().send)(to, runtime().selector(message), args...);
}

/** Frees what a call made autoreleased, since a Java thread has no pool of its own. */
struct Pool {
    void* pool;
    Pool() : pool(runtime().push()) {}
    ~Pool() { runtime().pop(pool); }
};

id named(const char* type) {
    return runtime().getClass(type);
}

id string(const std::string& text) {
    return send<id>(named("NSString"), "stringWithUTF8String:", text.c_str());
}

std::string text(id from) {
    const char* chars = from ? send<const char*>(from, "UTF8String") : nullptr;
    return chars ? chars : "";
}

id data(const uint8_t* bytes, size_t size) {
    return send<id>(named("NSData"), "dataWithBytes:length:", (const void*) bytes, (unsigned long) size);
}

bool copy(id from, Bytes& out) {
    if (!from) return false;
    unsigned long size = send<unsigned long>(from, "length");
    if (size > LARGEST) return false;
    const uint8_t* bytes = (const uint8_t*) send<const void*>(from, "bytes");
    if (size && !bytes) return false;
    out.assign(bytes, bytes + size);
    return true;
}

/** A test's own pasteboard, else null for the system's. */
id isolated = nullptr;

id board() {
    return isolated ? isolated : send<id>(named("NSPasteboard"), "generalPasteboard");
}

std::vector<std::string> types() {
    std::vector<std::string> out;
    id list = send<id>(board(), "types");
    unsigned long count = list ? send<unsigned long>(list, "count") : 0;
    for (unsigned long i = 0; i < count; i++) out.push_back(text(send<id>(list, "objectAtIndex:", i)));
    return out;
}

bool has(const std::vector<std::string>& list, const std::string& name) {
    for (size_t i = 0; i < list.size(); i++) if (list[i] == name) return true;
    return false;
}

void add(std::vector<std::string>& formats, const std::string& name) {
    if (!has(formats, name)) formats.push_back(name);
}

// A pasteboard item takes only a uniform type identifier, which has no slash: any other name is kept as hex under ours
const std::string OWN = "com.crystalgraphics.mime.";

std::string own(const std::string& format) {
    const char* const digits = "0123456789abcdef";
    std::string out = OWN;
    for (size_t i = 0; i < format.size(); i++) {
        out += digits[(unsigned char) format[i] >> 4];
        out += digits[format[i] & 15];
    }
    return out;
}

/** The name own() hid, or "" for a type that isn't one of ours. */
std::string named_by(const std::string& kept) {
    if (kept.compare(0, OWN.size(), OWN) != 0) return "";
    std::string out;
    for (size_t at = OWN.size(); at + 1 < kept.size(); at += 2) {
        int high = kept[at] <= '9' ? kept[at] - '0' : kept[at] - 'a' + 10;
        int low = kept[at + 1] <= '9' ? kept[at + 1] - '0' : kept[at + 1] - 'a' + 10;
        out += (char) (high * 16 + low);
    }
    return out;
}

/** The pasteboard type a MIME name is kept under. */
std::string type(const std::string& format) {
    if (format == "text/plain") return TEXT_TYPE;
    if (format == "text/html") return HTML_TYPE;
    if (format == "image/png") return PNG_TYPE;
    if (format == "image/svg+xml") return SVG_TYPE;
    return own(format);
}

bool dataOf(const char* kept, Bytes& out) {
    return copy(send<id>(board(), "dataForType:", string(kept)), out);
}

/** Every file, since each is an item of its own. */
bool readFiles(Bytes& out) {
    id items = send<id>(board(), "pasteboardItems");
    unsigned long count = items ? send<unsigned long>(items, "count") : 0;
    std::string list;
    for (unsigned long i = 0; i < count; i++) {
        id item = send<id>(items, "objectAtIndex:", i);
        std::string url = text(send<id>(item, "stringForType:", string(FILE_TYPE)));
        // Finder gives a file by its id, which only this process can resolve
        if (url.compare(0, 14, "file:///.file/") == 0) {
            id reference = send<id>(named("NSURL"), "URLWithString:", string(url));
            url = text(send<id>(send<id>(reference, "filePathURL"), "absoluteString"));
        }
        if (!url.empty()) list += url + "\r\n";
    }
    out.assign(list.begin(), list.end());
    return !list.empty();
}

/** A screenshot can be TIFF alone, which is handed on as the PNG every program reads. */
bool readPng(Bytes& out) {
    if (dataOf(PNG_TYPE, out)) return true;
    id tiff = send<id>(board(), "dataForType:", string(TIFF_TYPE));
    if (!tiff) return false;
    id picture = send<id>(named("NSBitmapImageRep"), "imageRepWithData:", tiff);
    if (!picture) return false;
    id none = send<id>(named("NSDictionary"), "dictionary");
    // NSBitmapImageFileTypePNG
    return copy(send<id>(picture, "representationUsingType:properties:", (unsigned long) 4, none), out);
}

}

bool supported() {
    return runtime().loaded;
}

long long sequence() {
    Pool pool;
    return send<long>(board(), "changeCount");
}

std::vector<std::string> formats() {
    Pool pool;
    std::vector<std::string> out, list = types();
    for (size_t i = 0; i < list.size(); i++) {
        const std::string& kept = list[i];
        if (kept == TEXT_TYPE) add(out, "text/plain");
        else if (kept == HTML_TYPE) add(out, "text/html");
        else if (kept == PNG_TYPE || kept == TIFF_TYPE) add(out, "image/png");
        else if (kept == SVG_TYPE) add(out, "image/svg+xml");
        else if (kept == FILE_TYPE) add(out, "text/uri-list");
        else if (!named_by(kept).empty()) add(out, named_by(kept));
        // Another program's, declared by its MIME name
        else if (kept.find('/') != std::string::npos) add(out, kept);
    }
    return out;
}

bool read(const std::string& format, Bytes& out) {
    Pool pool;
    if (format == "text/uri-list") return readFiles(out);
    if (format == "image/png") return readPng(out);
    if (!dataOf(type(format).c_str(), out) && !dataOf(format.c_str(), out)) return false;
    size_t charset = strlen(CHARSET);
    if (format == "text/html" && out.size() >= charset && memcmp(out.data(), CHARSET, charset) == 0) {
        out.erase(out.begin(), out.begin() + charset);
    }
    return true;
}

bool write(const std::vector<Form>& forms) {
    Pool pool;
    send<long>(board(), "clearContents");
    if (forms.empty()) return true;
    id items = send<id>(named("NSMutableArray"), "array");
    id first = send<id>(send<id>(named("NSPasteboardItem"), "alloc"), "init");
    send<id>(first, "autorelease");
    send<void>(items, "addObject:", first);
    bool all = true;
    for (size_t i = 0; i < forms.size(); i++) {
        const Form& form = forms[i];
        if (form.format == "text/uri-list") {
            std::string list(form.data.begin(), form.data.end());
            id item = first;
            for (size_t at = 0; at < list.size();) {
                size_t end = list.find_first_of("\r\n", at);
                if (end == std::string::npos) end = list.size();
                if (end > at) {
                    if (!item) {
                        item = send<id>(send<id>(named("NSPasteboardItem"), "alloc"), "init");
                        send<id>(item, "autorelease");
                        send<void>(items, "addObject:", item);
                    }
                    all &= send<signed char>(item, "setString:forType:", string(list.substr(at, end - at)),
                            string(FILE_TYPE)) != 0;
                    item = nullptr;
                }
                at = end + 1;
            }
            continue;
        }
        Bytes marked;
        const Bytes* bytes = &form.data;
        if (form.format == "text/html") {
            marked.assign(CHARSET, CHARSET + strlen(CHARSET));
            marked.insert(marked.end(), form.data.begin(), form.data.end());
            bytes = &marked;
        }
        all &= send<signed char>(first, "setData:forType:", data(bytes->data(), bytes->size()),
                string(type(form.format))) != 0;
    }
    return send<signed char>(board(), "writeObjects:", items) != 0 && all;
}

std::string station() {
    if (!isolated) return "";
    Pool pool;
    return text(send<id>(isolated, "name"));
}

std::string isolate() {
    Pool pool;
    isolated = send<id>(send<id>(named("NSPasteboard"), "pasteboardWithUniqueName"), "retain");
    return station();
}

// Drags aren't written for macOS: they need a view of the window's to be the dragging destination.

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
