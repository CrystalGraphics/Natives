// File icons from the shell's image lists, the ones Explorer draws.
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <cstring>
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
    int list = size <= 16 ? SHIL_SMALL : size <= 32 ? SHIL_LARGE : size <= 48 ? SHIL_EXTRALARGE : SHIL_JUMBO;
    if (!fromList(list, index, overlay, out)) return false;
    return list != SHIL_JUMBO || !cornerOnly(out) || fromList(SHIL_EXTRALARGE, index, overlay, out);
}

}
#endif
