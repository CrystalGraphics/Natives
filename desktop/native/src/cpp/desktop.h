// What each system's source answers. Names are MIME types, in UTF-8.
#ifndef CRYSTAL_DESKTOP_H
#define CRYSTAL_DESKTOP_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace desktop {

typedef std::vector<uint8_t> Bytes;

struct Form {
    std::string format;
    Bytes data;
};

bool supported();
long long sequence();
std::vector<std::string> formats();
bool read(const std::string& format, Bytes& out);
bool write(const std::vector<Form>& forms);
std::string isolate();
std::string station();

}

#endif
