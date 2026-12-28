// The systems that aren't written yet
#if !defined(_WIN32) && !defined(__APPLE__)
#include "desktop.h"

namespace desktop {

bool supported() { return false; }
long long sequence() { return 0; }
std::vector<std::string> formats() { return {}; }
bool read(const std::string&, Bytes&) { return false; }
bool write(const std::vector<Form>&) { return false; }
std::string isolate() { return ""; }
std::string station() { return ""; }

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
