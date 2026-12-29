// Where no file icons come from this library.
#if !defined(_WIN32) && !defined(__APPLE__)
#include "desktop.h"

namespace desktop {

bool icon(const std::string&, bool, int, Bytes&) {
    return false;
}

}
#endif
