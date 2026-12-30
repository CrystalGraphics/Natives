// File icons as Explorer draws them: the icon source's own picture of the size asked for, else the shell's
// image lists, which keep only a few sizes.
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <shlwapi.h>
#include <algorithm>
#include <cstring>
#include <utility>
#include "win.h"

namespace desktop {
namespace {

const GUID IMAGE_LIST = {0x46eb5926, 0x582e, 0x4017, {0x9f, 0xdf, 0xe8, 0x99, 0x8d, 0xaa, 0x09, 0x50}};

/** The shell is COM; a thread joins once and stays, so its handlers aren't loaded again per icon. */
void joinCom() {
    static thread_local bool joined = false;
    if (joined) return;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    joined = true;
}

bool bits(HDC dc, HBITMAP bitmap, int width, int height, Bytes& out) {
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    out.resize((size_t) width * height * 4);
    return GetDIBits(dc, bitmap, 0, height, out.data(), &info, DIB_RGB_COLORS) == height;
}

/** Width and height, then straight-alpha RGBA rows from the top. */
bool pixels(HICON icon, Bytes& out) {
    ICONINFO parts = {};
    if (!GetIconInfo(icon, &parts)) return false;
    BITMAP size = {};
    bool done = false;
    if (parts.hbmColor && GetObjectW(parts.hbmColor, sizeof(size), &size)) {
        int width = size.bmWidth, height = size.bmHeight;
        HDC dc = GetDC(nullptr);
        Bytes color, mask;
        if (bits(dc, parts.hbmColor, width, height, color)) {
            bool alpha = false;
            for (size_t i = 3; i < color.size() && !alpha; i += 4) alpha = color[i] != 0;
            // An icon from before alpha says what shows through in its mask: white is clear
            if (!alpha) {
                bool masked = bits(dc, parts.hbmMask, width, height, mask);
                for (size_t i = 0; i < color.size(); i += 4) color[i + 3] = masked && mask[i] ? 0 : 255;
            }
            out.resize(8 + color.size());
            int32_t header[2] = {width, height};
            memcpy(out.data(), header, 8);
            for (size_t i = 0; i < color.size(); i += 4) {
                out[8 + i] = color[i + 2];
                out[9 + i] = color[i + 1];
                out[10 + i] = color[i];
                out[11 + i] = color[i + 3];
            }
            done = true;
        }
        ReleaseDC(nullptr, dc);
    }
    if (parts.hbmColor) DeleteObject(parts.hbmColor);
    if (parts.hbmMask) DeleteObject(parts.hbmMask);
    return done;
}

bool fromList(int list, int index, int overlay, Bytes& out) {
    IImageList* images = nullptr;
    if (FAILED(SHGetImageList(list, IMAGE_LIST, (void**) &images)) || !images) return false;
    HICON icon = nullptr;
    bool done = SUCCEEDED(images->GetIcon(index, ILD_TRANSPARENT | INDEXTOOVERLAYMASK(overlay), &icon)) && icon
            && pixels(icon, out);
    if (icon) DestroyIcon(icon);
    images->Release();
    return done;
}

/** A program with nothing over 48 pixels comes back from the 256 list as a small picture in one corner. */
bool cornerOnly(const Bytes& picture) {
    int32_t size[2];
    memcpy(size, picture.data(), 8);
    for (int y = 0; y < size[1]; y++) {
        for (int x = y < 48 ? 48 : 0; x < size[0]; x++) {
            if (picture[8 + ((size_t) y * size[0] + x) * 4 + 3]) return false;
        }
    }
    return size[0] > 48;
}

/** One picture of an icon: the fields a .ico file and a program's icon group share. */
struct Frame {
    int width = 0, depth = 0;
    uint32_t length = 0, at = 0;   // at: the offset in a .ico, the resource id in a program
};

/** The narrowest frame at least {@code size} wide, the deepest of that width; none when all are narrower. */
bool choose(const uint8_t* entries, int count, int stride, int size, Frame& best) {
    for (int i = 0; i < count; i++) {
        const uint8_t* entry = entries + (size_t) i * stride;
        Frame frame;
        frame.width = entry[0] ? entry[0] : 256;
        uint16_t depth, id;
        memcpy(&depth, entry + 6, 2);
        memcpy(&frame.length, entry + 8, 4);
        if (stride == 16) memcpy(&frame.at, entry + 12, 4);
        else {
            memcpy(&id, entry + 12, 2);
            frame.at = id;
        }
        frame.depth = depth;
        if (frame.width < size) continue;
        if (!best.width || frame.width < best.width || (frame.width == best.width
                && std::make_pair(frame.depth, frame.length) > std::make_pair(best.depth, best.length))) {
            best = frame;
        }
    }
    return best.width != 0;
}

bool decode(const uint8_t* data, uint32_t length, int width, Bytes& out) {
    HICON icon = CreateIconFromResourceEx(const_cast<PBYTE>(data), length, TRUE, 0x00030000, width, width,
            LR_DEFAULTCOLOR);
    bool done = icon && pixels(icon, out);
    if (icon) DestroyIcon(icon);
    return done;
}

bool fromIcoFile(const std::wstring& file, int size, Bytes& out) {
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD length = GetFileSize(handle, nullptr), read = 0;
    Bytes data;
    if (length > 6 && length < 16u << 20) {
        data.resize(length);
        if (!ReadFile(handle, data.data(), length, &read, nullptr) || read != length) data.clear();
    }
    CloseHandle(handle);
    if (data.empty() || data[0] || data[1] || data[2] != 1) return false;
    int count = data[4] | data[5] << 8;
    Frame best;
    if (6 + (size_t) count * 16 > data.size() || !choose(data.data() + 6, count, 16, size, best)) return false;
    if (best.at > data.size() || best.length > data.size() - best.at) return false;
    return decode(data.data() + best.at, best.length, best.width, out);
}

const uint8_t* resource(HMODULE module, LPCWSTR name, LPCWSTR type, uint32_t& length) {
    HRSRC found = FindResourceW(module, name, type);
    if (!found) return nullptr;
    length = SizeofResource(module, found);
    HGLOBAL loaded = LoadResource(module, found);
    return loaded ? (const uint8_t*) LockResource(loaded) : nullptr;
}

/** Finds the icon group numbered {@code left} from the file's first. */
struct Nth {
    int left;
    const uint8_t* group = nullptr;
    uint32_t length = 0;
};

BOOL CALLBACK nth(HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR data) {
    Nth& at = *(Nth*) data;
    if (at.left--) return TRUE;
    at.group = resource(module, name, type, at.length);
    return FALSE;
}

/** {@code index} counts the program's icon groups from 0; negative, it is a resource id. */
bool fromProgram(const std::wstring& file, int index, int size, Bytes& out) {
    HMODULE module = LoadLibraryExW(file.c_str(), nullptr,
            LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!module) return false;
    Nth at{index};
    if (index < 0) at.group = resource(module, MAKEINTRESOURCEW(-index), (LPCWSTR) RT_GROUP_ICON, at.length);
    else EnumResourceNamesW(module, (LPCWSTR) RT_GROUP_ICON, nth, (LONG_PTR) &at);
    bool done = false;
    Frame best;
    if (at.group && at.length >= 6) {
        int count = std::min<int>(at.group[4] | at.group[5] << 8, (at.length - 6) / 14);
        uint32_t length = 0;
        if (choose(at.group + 6, count, 14, size, best)) {
            const uint8_t* data = resource(module, MAKEINTRESOURCEW(best.at), (LPCWSTR) RT_ICON, length);
            done = data && decode(data, length, best.width, out);
        }
    }
    FreeLibrary(module);
    return done;
}

bool endsWith(const std::wstring& name, const wchar_t* extension) {
    return name.size() > 4 && !_wcsicmp(name.c_str() + name.size() - 4, extension);
}

/**
 * The file and entry holding the icon of {@code name}: the file itself for a program or an icon, else its type's
 * registered default icon, taken only where the shell puts it at {@code cached} in its image lists too.
 */
bool source(const std::wstring& name, bool real, int cached, std::wstring& file, int& index) {
    // Explorer draws these with their own first icon, though it lists them under slots of their own
    if (real && (endsWith(name, L".exe") || endsWith(name, L".scr") || endsWith(name, L".ico"))) {
        file = name;
        index = 0;
        return true;
    }
    size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    wchar_t found[MAX_PATH], expanded[MAX_PATH];
    DWORD length = MAX_PATH;
    if (FAILED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_DEFAULTICON, name.c_str() + dot, nullptr, found, &length))) {
        return false;
    }
    index = PathParseIconLocationW(found);
    DWORD filled = ExpandEnvironmentStringsW(found, expanded, MAX_PATH);
    if (!filled || filled > MAX_PATH) return false;
    file = expanded;
    return Shell_GetCachedImageIndexW(file.c_str(), index, 0) == cached;
}

bool ownFrame(const std::wstring& name, bool real, int cached, int size, Bytes& out) {
    std::wstring file;
    int index = 0;
    if (!source(name, real, cached, file, index)) return false;
    if (endsWith(file, L".ico")) return fromIcoFile(file, size, out);
    return fromProgram(file, index, size, out);
}

}

bool icon(const std::string& path, bool real, int size, Bytes& out) {
    joinCom();
    std::wstring name = win::wide(path.data(), path.size());
    SHFILEINFOW info = {};
    // Without a real file the shell answers from the name's extension and reads nothing
    UINT flags = SHGFI_SYSICONINDEX | (real ? SHGFI_ICON | SHGFI_OVERLAYINDEX : SHGFI_USEFILEATTRIBUTES);
    if (!SHGetFileInfoW(name.c_str(), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info), flags)) return false;
    if (info.hIcon) DestroyIcon(info.hIcon);
    int index = info.iIcon & 0xffffff, overlay = (info.iIcon >> 24) & 0xff;
    // Only the image lists draw an overlay, such as a shortcut's arrow
    if (!overlay && ownFrame(name, real, index, size, out)) return true;
    int list = size <= 16 ? SHIL_SMALL : size <= 32 ? SHIL_LARGE : size <= 48 ? SHIL_EXTRALARGE : SHIL_JUMBO;
    if (!fromList(list, index, overlay, out)) return false;
    return list != SHIL_JUMBO || !cornerOnly(out) || fromList(SHIL_EXTRALARGE, index, overlay, out);
}

}
#endif
