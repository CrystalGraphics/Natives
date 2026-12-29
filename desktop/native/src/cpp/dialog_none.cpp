// Where this library has no open dialog yet.
#ifndef _WIN32
#include "desktop.h"

namespace desktop {

bool dialogSupported() {
    return false;
}

unsigned long dialogThread() {
    return 0;
}

std::vector<std::string> dialog(intptr_t, const DialogRequest&) {
    return std::vector<std::string>();
}

bool answerDialog(unsigned long, bool) {
    return false;
}

}
#endif
