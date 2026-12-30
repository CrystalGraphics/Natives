// Systems whose media controls we don't answer yet.
#ifndef _WIN32
#include "desktop.h"

namespace desktop {

bool mediaShow(intptr_t, const MediaShowing&) { return false; }
bool mediaArtwork(intptr_t, const std::string&) { return false; }
void mediaClear() {}
bool mediaPoll(MediaPress&) { return false; }

}
#endif
