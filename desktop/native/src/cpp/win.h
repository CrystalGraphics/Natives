// Windows' own clipboard formats to and from our MIME names, for the clipboard and for drags.
#ifndef CRYSTAL_DESKTOP_WIN_H
#define CRYSTAL_DESKTOP_WIN_H

#include <windows.h>
#include <utility>
#include "desktop.h"

namespace desktop {
namespace win {

const size_t LARGEST = 256u * 1024 * 1024;

/** Where formats are read from. */
struct Source {
    virtual ~Source() {}
    virtual std::vector<UINT> list() = 0;
    virtual bool data(UINT format, Bytes& out) = 0;
};

/** System formats and their bytes, ready to be handed over. */
typedef std::vector<std::pair<UINT, Bytes> > Natives;

std::wstring wide(const char* s, size_t length);
std::string utf8(const wchar_t* s, size_t length);
/** A movable global holding the bytes, which whoever takes it frees. */
HGLOBAL global(const void* bytes, size_t size);
std::vector<std::string> names(Source& from);
bool decode(Source& from, const std::string& format, Bytes& out);
bool encode(const std::vector<Form>& forms, Natives& to);

}
}
#endif
