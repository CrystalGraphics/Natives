// Where no file icons come from this library.
#ifndef _WIN32
#include "desktop.h"

namespace desktop {

bool icon(const std::string&, bool, int, Bytes&) {
    return false;
}

}
#endif
