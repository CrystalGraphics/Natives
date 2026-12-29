// AppKit through the Objective-C runtime, loaded at run time: the build has no Apple headers.
#ifndef CRYSTAL_DESKTOP_MAC_H
#define CRYSTAL_DESKTOP_MAC_H

#include <dlfcn.h>
#include <string>

namespace desktop {
namespace mac {

typedef void* id;
typedef void* SEL;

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

inline Runtime& runtime() {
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

inline id named(const char* type) {
    return runtime().getClass(type);
}

inline id string(const std::string& text) {
    return send<id>(named("NSString"), "stringWithUTF8String:", text.c_str());
}

}
}
#endif
