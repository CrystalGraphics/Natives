// The systems that aren't written yet
#ifndef _WIN32
#include "desktop.h"

namespace desktop {

bool supported() { return false; }
long long sequence() { return 0; }
std::vector<std::string> formats() { return {}; }
bool read(const std::string&, Bytes&) { return false; }
bool write(const std::vector<Form>&) { return false; }
std::string isolate() { return ""; }
std::string station() { return ""; }

}
#endif
