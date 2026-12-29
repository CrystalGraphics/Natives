// NSOpenPanel, as a sheet on the program's key window. After Chromium's select_file_dialog_bridge.mm.
//
// AppKit belongs to the main thread: every call is posted to the main queue, which the window's event loop drains, and
// the panel answers through a completion block, so the program keeps drawing behind it.
#ifdef __APPLE__
#include <pthread.h>
#include <condition_variable>
#include <map>
#include <mutex>
#include "desktop.h"
#include "mac.h"

namespace desktop {
namespace {

using mac::id;

struct Pending {
    const DialogRequest* request = nullptr;
    std::vector<std::string> picked;
    id panel = nullptr;
    bool done = false;
};

// GCD's main queue, loaded like AppKit: a symbol of libSystem, which every process has
void onMain(void* context, void (*work)(void*)) {
    typedef void (*Async)(void*, void*, void (*)(void*));
    static Async async = (Async) dlsym(RTLD_DEFAULT, "dispatch_async_f");
    static void* queue = dlsym(RTLD_DEFAULT, "_dispatch_main_q");
    async(queue, context, work);
}

void release(void* object) {
    mac::send<void>((id) object, "release");
}

std::mutex lock;
std::condition_variable answered;
std::map<unsigned long, Pending*> showing;

// The layout of an Objective-C block, which the runtime publishes: there is no compiler support for them here
struct Descriptor {
    unsigned long reserved, size;
};
struct Block {
    void* isa;
    int flags, reserved;
    void (*invoke)(Block*, long);
    const Descriptor* descriptor;
    Pending* pending;
};
const Descriptor descriptor = {0, sizeof(Block)};

std::string utf8(id string) {
    const char* chars = string ? mac::send<const char*>(string, "UTF8String") : nullptr;
    return chars ? chars : "";
}

void completed(Block* block, long response) {
    Pending* pending = block->pending;
    mac::Pool pool;
    if (response == 1) {   // NSModalResponseOK
        id urls = mac::send<id>(pending->panel, "URLs");
        unsigned long count = mac::send<unsigned long>(urls, "count");
        for (unsigned long i = 0; i < count; i++) {
            std::string path = utf8(mac::send<id>(mac::send<id>(urls, "objectAtIndex:", i), "path"));
            if (!path.empty()) pending->picked.push_back(path);
        }
    }
    std::lock_guard<std::mutex> held(lock);
    pending->done = true;
    answered.notify_all();
}

// "*.png;*.jpg" into png, jpg. The panel has no list of types to choose from, so every filter's are allowed at once
id extensions(const DialogRequest& request) {
    id allowed = mac::send<id>(mac::named("NSMutableArray"), "array");
    for (size_t i = 0; i < request.filters.size(); i++) {
        const std::string& patterns = request.filters[i].second;
        for (size_t at = 0; at < patterns.size();) {
            size_t end = patterns.find(';', at);
            if (end == std::string::npos) end = patterns.size();
            std::string pattern = patterns.substr(at, end - at);
            at = end + 1;
            if (pattern == "*" || pattern == "*.*") return nullptr;
            if (pattern.compare(0, 2, "*.") == 0) mac::send<void>(allowed, "addObject:", mac::string(pattern.substr(2)));
        }
    }
    return mac::send<unsigned long>(allowed, "count") ? allowed : nullptr;
}

void open(void* context) {
    Pending* pending = (Pending*) context;
    const DialogRequest& request = *pending->request;
    mac::Pool pool;
    id app = mac::send<id>(mac::named("NSApplication"), "sharedApplication");
    id panel = mac::send<id>(mac::named("NSOpenPanel"), "openPanel");
    mac::send<void>(panel, "setCanChooseFiles:", (signed char) !request.folders);
    mac::send<void>(panel, "setCanChooseDirectories:", (signed char) request.folders);
    mac::send<void>(panel, "setCanCreateDirectories:", (signed char) request.folders);
    mac::send<void>(panel, "setAllowsMultipleSelection:", (signed char) request.many);
    if (!request.title.empty()) {
        mac::send<void>(panel, "setTitle:", mac::string(request.title));
        mac::send<void>(panel, "setMessage:", mac::string(request.title));   // a sheet shows no title
    }
    if (!request.folder.empty()) {
        id url = mac::send<id>(mac::named("NSURL"), "fileURLWithPath:", mac::string(request.folder));
        mac::send<void>(panel, "setDirectoryURL:", url);
    }
    if (!request.folders) {
        if (id allowed = extensions(request)) mac::send<void>(panel, "setAllowedFileTypes:", allowed);
    }

    Block block = {dlsym(RTLD_DEFAULT, "_NSConcreteStackBlock"), 0, 0, completed, &descriptor, pending};
    id parent = mac::send<id>(app, "keyWindow");
    if (!parent) parent = mac::send<id>(app, "mainWindow");
    {
        std::lock_guard<std::mutex> held(lock);
        pending->panel = mac::send<id>(panel, "retain");
    }
    // AppKit copies the block before either call returns
    if (parent) mac::send<void>(panel, "beginSheetModalForWindow:completionHandler:", parent, (void*) &block);
    else mac::send<void>(panel, "beginWithCompletionHandler:", (void*) &block);
}

struct Press {
    unsigned long thread;
    bool accept;
};

void press(void* context) {
    Press* to = (Press*) context;
    id panel = nullptr;
    {
        std::lock_guard<std::mutex> held(lock);
        std::map<unsigned long, Pending*>::iterator found = showing.find(to->thread);
        if (found != showing.end() && !found->second->done) panel = found->second->panel;
    }
    if (panel) {
        mac::Pool pool;
        mac::send<void>(panel, to->accept ? "ok:" : "cancel:", (id) nullptr);
    }
    delete to;
}

}

bool dialogSupported() {
    return mac::runtime().loaded;
}

unsigned long dialogThread() {
    return (unsigned long) pthread_self();
}

std::vector<std::string> dialog(intptr_t, const DialogRequest& request) {
    // Waiting on the main thread for the main queue would never end
    if (!mac::runtime().loaded || pthread_main_np()) return std::vector<std::string>();
    Pending pending;
    pending.request = &request;
    unsigned long thread = dialogThread();
    std::unique_lock<std::mutex> held(lock);
    showing[thread] = &pending;
    onMain(&pending, open);
    answered.wait(held, [&pending] { return pending.done; });
    showing.erase(thread);
    held.unlock();
    if (pending.panel) onMain(pending.panel, release);
    return pending.picked;
}

bool answerDialog(unsigned long thread, bool accept) {
    {
        std::lock_guard<std::mutex> held(lock);
        std::map<unsigned long, Pending*>::iterator found = showing.find(thread);
        if (found == showing.end() || !found->second->panel || found->second->done) return false;
    }
    onMain(new Press{thread, accept}, press);
    return true;
}

}
#endif
