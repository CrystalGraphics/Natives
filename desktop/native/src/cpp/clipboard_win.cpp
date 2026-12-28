// The Win32 clipboard. Format choices and the retry count follow Chromium's ui/base/clipboard/clipboard_win.cc
// and clipboard_util_win.cc (BSD-3).
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "desktop.h"

namespace desktop {
namespace {

const size_t LARGEST = 256u * 1024 * 1024;

std::wstring wide(const char* s, size_t length) {
    int count = MultiByteToWideChar(CP_UTF8, 0, s, (int) length, nullptr, 0);
    std::wstring out(count, L'\0');
    if (count) MultiByteToWideChar(CP_UTF8, 0, s, (int) length, &out[0], count);
    return out;
}

std::string utf8(const wchar_t* s, size_t length) {
    int count = WideCharToMultiByte(CP_UTF8, 0, s, (int) length, nullptr, 0, nullptr, nullptr);
    std::string out(count, '\0');
    if (count) WideCharToMultiByte(CP_UTF8, 0, s, (int) length, &out[0], count, nullptr, nullptr);
    return out;
}

UINT registered(const std::string& name) {
    return RegisterClipboardFormatW(wide(name.data(), name.size()).c_str());
}

UINT htmlFormat() { static UINT f = registered("HTML Format"); return f; }
UINT pngFormat() { static UINT f = registered("PNG"); return f; }
UINT effectFormat() { static UINT f = registered("Preferred DropEffect"); return f; }

/** A window of our own owns what we write: with none, SetClipboardData refuses. Its thread is the caller's. */
HWND owner() {
    static HWND window = nullptr;
    static DWORD thread = 0;
    if (!window || thread != GetCurrentThreadId() || !IsWindow(window)) {
        window = CreateWindowExW(0, L"STATIC", L"crystal_desktop", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                GetModuleHandleW(nullptr), nullptr);
        thread = GetCurrentThreadId();
    }
    return window;
}

/** Held by one program at a time, so it's asked for a few times. */
struct Open {
    bool held;

    Open() : held(false) {
        for (int attempt = 0; attempt < 5 && !held; attempt++) {
            if (attempt) Sleep(5);
            held = OpenClipboard(owner()) != 0;
        }
    }

    ~Open() {
        if (held) CloseClipboard();
    }
};

bool data(UINT format, Bytes& out) {
    HANDLE handle = GetClipboardData(format);
    if (!handle) return false;
    size_t size = GlobalSize(handle);
    if (size > LARGEST) return false;
    const uint8_t* locked = (const uint8_t*) GlobalLock(handle);
    if (!locked) return false;
    out.assign(locked, locked + size);
    GlobalUnlock(handle);
    return true;
}

bool put(UINT format, const void* bytes, size_t size) {
    HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE, size ? size : 1);
    if (!global) return false;
    void* locked = GlobalLock(global);
    if (!locked) {
        GlobalFree(global);
        return false;
    }
    if (size) memcpy(locked, bytes, size);
    GlobalUnlock(global);
    // The system owns it once it's taken
    if (SetClipboardData(format, global)) return true;
    GlobalFree(global);
    return false;
}

// -- text

bool readText(Bytes& out) {
    Bytes raw;
    if (!data(CF_UNICODETEXT, raw)) return false;
    const wchar_t* chars = (const wchar_t*) raw.data();
    size_t length = 0, most = raw.size() / sizeof(wchar_t);
    while (length < most && chars[length]) length++;
    std::string text = utf8(chars, length);
    out.clear();
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
        out.push_back((uint8_t) text[i]);
    }
    return true;
}

bool writeText(const Bytes& utf) {
    std::string crlf;
    crlf.reserve(utf.size());
    for (size_t i = 0; i < utf.size(); i++) {
        if (utf[i] == '\n' && (i == 0 || utf[i - 1] != '\r')) crlf.push_back('\r');
        crlf.push_back((char) utf[i]);
    }
    std::wstring text = wide(crlf.data(), crlf.size());
    return put(CF_UNICODETEXT, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
}

// -- HTML: CF_HTML is UTF-8 behind a header of byte offsets

long offset(const std::string& header, const char* key) {
    size_t at = header.find(key);
    return at == std::string::npos ? -1 : strtol(header.c_str() + at + strlen(key), nullptr, 10);
}

bool readHtml(Bytes& out) {
    Bytes raw;
    if (!data(htmlFormat(), raw)) return false;
    std::string all((const char*) raw.data(), raw.size());
    all.resize(strlen(all.c_str()));
    long start = offset(all, "StartFragment:"), end = offset(all, "EndFragment:");
    if (start < 0 || end < start) {
        start = offset(all, "StartHTML:");
        end = offset(all, "EndHTML:");
    }
    if (start < 0 || end < start || (size_t) end > all.size()) return false;
    out.assign(all.begin() + start, all.begin() + end);
    return true;
}

bool writeHtml(const Bytes& fragment) {
    const std::string before = "<html>\r\n<body>\r\n<!--StartFragment-->", after = "<!--EndFragment-->\r\n</body>\r\n</html>";
    const char* header = "Version:0.9\r\nStartHTML:%010u\r\nEndHTML:%010u\r\nStartFragment:%010u\r\nEndFragment:%010u\r\n";
    char filled[160];
    unsigned head = (unsigned) snprintf(filled, sizeof filled, header, 0u, 0u, 0u, 0u);
    unsigned start = head + (unsigned) before.size(), end = start + (unsigned) fragment.size();
    snprintf(filled, sizeof filled, header, head, end + (unsigned) after.size(), start, end);
    std::string all = filled + before;
    all.append((const char*) fragment.data(), fragment.size());
    all += after;
    return put(htmlFormat(), all.c_str(), all.size() + 1);
}

// -- files: CF_HDROP to and from file: URIs

std::string uri(const std::wstring& path) {
    std::string text = utf8(path.data(), path.size());
    for (size_t i = 0; i < text.size(); i++) if (text[i] == '\\') text[i] = '/';
    // \\server\share is file://server/share
    std::string out = text.compare(0, 2, "//") == 0 ? "file:" : "file:///";
    for (size_t i = 0; i < text.size(); i++) {
        unsigned char c = (unsigned char) text[i];
        if (isalnum(c) && c < 128) out.push_back((char) c);
        else if (c && strchr("/:-._~!$&'()*+,;=@", c)) out.push_back((char) c);
        else {
            char escaped[4];
            snprintf(escaped, sizeof escaped, "%%%02X", c);
            out += escaped;
        }
    }
    return out;
}

std::wstring path(const std::string& uri) {
    if (uri.compare(0, 5, "file:") != 0) return std::wstring();
    std::string rest = uri.substr(5);
    if (rest.compare(0, 3, "///") == 0) rest = rest.substr(3);
    else if (rest.compare(0, 2, "//") != 0) return std::wstring();
    std::string out;
    for (size_t i = 0; i < rest.size(); i++) {
        if (rest[i] == '%' && i + 2 < rest.size()) {
            out.push_back((char) strtol(rest.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else out.push_back(rest[i] == '/' ? '\\' : rest[i]);
    }
    return wide(out.data(), out.size());
}

bool readFiles(Bytes& out) {
    HDROP drop = (HDROP) GetClipboardData(CF_HDROP);
    if (!drop) return false;
    UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    std::string list;
    for (UINT i = 0; i < count; i++) {
        std::wstring file(DragQueryFileW(drop, i, nullptr, 0), L'\0');
        if (file.empty()) continue;
        DragQueryFileW(drop, i, &file[0], (UINT) file.size() + 1);
        list += uri(file) + "\r\n";
    }
    out.assign(list.begin(), list.end());
    return count > 0;
}

bool writeFiles(const Bytes& list) {
    std::wstring files;
    std::string text((const char*) list.data(), list.size());
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find_first_of("\r\n", at);
        if (end == std::string::npos) end = text.size();
        std::wstring file = path(text.substr(at, end - at));
        if (!file.empty()) files.append(file).push_back(L'\0');
        at = end + 1;
    }
    if (files.empty()) return false;
    files.push_back(L'\0');
    DROPFILES header = {};
    header.pFiles = sizeof header;
    header.fWide = TRUE;
    Bytes all((const uint8_t*) &header, (const uint8_t*) &header + sizeof header);
    all.insert(all.end(), (const uint8_t*) files.data(), (const uint8_t*) (files.data() + files.size()));
    return put(CF_HDROP, all.data(), all.size());
}

bool cut() {
    Bytes effect;
    // DROPEFFECT_MOVE
    return data(effectFormat(), effect) && !effect.empty() && (effect[0] & 2);
}

// -- pictures: a DIB to and from width, height and RGBA rows from the top

uint32_t channel(uint32_t pixel, uint32_t mask) {
    if (!mask) return 0;
    int shift = __builtin_ctz(mask);
    uint32_t most = mask >> shift;
    return ((pixel & mask) >> shift) * 255 / most;
}

bool readBitmap(UINT format, Bytes& out) {
    Bytes dib;
    if (!data(format, dib) || dib.size() < sizeof(BITMAPINFOHEADER)) return false;
    BITMAPINFOHEADER info;
    memcpy(&info, dib.data(), sizeof info);
    int width = info.biWidth, height = info.biHeight < 0 ? -info.biHeight : info.biHeight;
    int bits = info.biBitCount;
    if (width <= 0 || height <= 0 || (bits != 24 && bits != 32) || info.biSize < sizeof info) return false;
    if (info.biCompression != BI_RGB && info.biCompression != BI_BITFIELDS) return false;
    uint32_t red = 0x00FF0000, green = 0x0000FF00, blue = 0x000000FF, alpha = bits == 32 ? 0xFF000000 : 0;
    size_t start = info.biSize + (size_t) info.biClrUsed * 4;
    if (info.biCompression == BI_BITFIELDS) {
        // After a plain header, or the fields at the same place in a longer one
        if (dib.size() < sizeof info + 12) return false;
        memcpy(&red, dib.data() + sizeof info, 4);
        memcpy(&green, dib.data() + sizeof info + 4, 4);
        memcpy(&blue, dib.data() + sizeof info + 8, 4);
        alpha = 0;
        if (info.biSize == sizeof info) start += 12;
        else if (info.biSize >= 56) memcpy(&alpha, dib.data() + sizeof info + 12, 4);
    }
    size_t stride = ((size_t) width * bits + 31) / 32 * 4;
    if ((size_t) width * height > LARGEST / 4 || start + stride * height > dib.size()) return false;
    out.resize(8 + (size_t) width * height * 4);
    int32_t size[2] = {width, height};
    memcpy(out.data(), size, 8);
    uint8_t* to = out.data() + 8;
    bool seen = false;
    for (int y = 0; y < height; y++) {
        const uint8_t* row = dib.data() + start + stride * (info.biHeight < 0 ? y : height - 1 - y);
        for (int x = 0; x < width; x++, to += 4) {
            uint32_t pixel = 0;
            memcpy(&pixel, row + (size_t) x * (bits / 8), bits / 8);
            to[0] = (uint8_t) channel(pixel, red);
            to[1] = (uint8_t) channel(pixel, green);
            to[2] = (uint8_t) channel(pixel, blue);
            to[3] = alpha ? (uint8_t) channel(pixel, alpha) : 255;
            seen = seen || to[3] != 0;
        }
    }
    // Many programs leave the fourth byte empty in a picture that is solid
    if (!seen) for (size_t i = 11; i < out.size(); i += 4) out[i] = 255;
    return true;
}

bool writeBitmap(const Bytes& picture) {
    if (picture.size() < 8) return false;
    int32_t size[2];
    memcpy(size, picture.data(), 8);
    size_t pixels = (size_t) size[0] * size[1] * 4;
    if (size[0] <= 0 || size[1] <= 0 || picture.size() != 8 + pixels) return false;
    BITMAPV5HEADER header = {};
    header.bV5Size = sizeof header;
    header.bV5Width = size[0];
    header.bV5Height = size[1];
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5SizeImage = (DWORD) pixels;
    header.bV5RedMask = 0x00FF0000;
    header.bV5GreenMask = 0x0000FF00;
    header.bV5BlueMask = 0x000000FF;
    header.bV5AlphaMask = 0xFF000000;
    header.bV5CSType = 0x73524742; // 'sRGB'
    header.bV5Intent = LCS_GM_IMAGES;
    Bytes dib(sizeof header + pixels);
    memcpy(dib.data(), &header, sizeof header);
    uint8_t* to = dib.data() + sizeof header;
    for (int y = size[1] - 1; y >= 0; y--) {
        const uint8_t* from = picture.data() + 8 + (size_t) y * size[0] * 4;
        for (int x = 0; x < size[0]; x++, from += 4, to += 4) {
            to[0] = from[2];
            to[1] = from[1];
            to[2] = from[0];
            to[3] = from[3];
        }
    }
    return put(CF_DIBV5, dib.data(), dib.size());
}

/** The MIME name a system format stands for, or empty. */
std::string mime(UINT format) {
    if (format == CF_UNICODETEXT) return "text/plain";
    if (format == CF_HDROP) return "text/uri-list";
    if (format == CF_DIB || format == CF_DIBV5) return "image/x-cg-bitmap";
    if (format == htmlFormat()) return "text/html";
    if (format == pngFormat()) return "image/png";
    if (format < 0xC000) return "";
    wchar_t name[256];
    int length = GetClipboardFormatNameW(format, name, 256);
    std::string out = utf8(name, length);
    return out.find('/') == std::string::npos ? "" : out;
}

void add(std::vector<std::string>& formats, const std::string& name) {
    if (name.empty()) return;
    for (size_t i = 0; i < formats.size(); i++) if (formats[i] == name) return;
    formats.push_back(name);
}

std::string stationName(HWINSTA station) {
    wchar_t name[256];
    DWORD bytes = 0;
    if (!station || !GetUserObjectInformationW(station, UOI_NAME, name, sizeof name, &bytes)) return "";
    return utf8(name, wcslen(name));
}

}

bool supported() {
    return true;
}

long long sequence() {
    return GetClipboardSequenceNumber();
}

std::vector<std::string> formats() {
    std::vector<std::string> out;
    Open open;
    if (!open.held) return out;
    for (UINT format = EnumClipboardFormats(0); format; format = EnumClipboardFormats(format)) {
        add(out, mime(format));
    }
    if (IsClipboardFormatAvailable(effectFormat()) && cut()) add(out, "application/x-cg-cut");
    return out;
}

bool read(const std::string& format, Bytes& out) {
    Open open;
    if (!open.held) return false;
    if (format == "text/plain") return readText(out);
    if (format == "text/html") return readHtml(out);
    if (format == "text/uri-list") return readFiles(out);
    if (format == "application/x-cg-cut") {
        out.clear();
        return cut();
    }
    if (format == "image/x-cg-bitmap") {
        // The first of the two listed is the one the writer gave; the system makes the other from it
        for (UINT each = EnumClipboardFormats(0); each; each = EnumClipboardFormats(each)) {
            if (each == CF_DIB || each == CF_DIBV5) return readBitmap(each, out);
        }
        return false;
    }
    if (format == "image/png" && IsClipboardFormatAvailable(pngFormat())) return data(pngFormat(), out);
    return data(registered(format), out);
}

bool write(const std::vector<Form>& forms) {
    Open open;
    if (!open.held || !EmptyClipboard()) return false;
    bool all = true;
    for (size_t i = 0; i < forms.size(); i++) {
        const Form& form = forms[i];
        if (form.format == "text/plain") all &= writeText(form.data);
        else if (form.format == "text/html") all &= writeHtml(form.data);
        else if (form.format == "text/uri-list") all &= writeFiles(form.data);
        else if (form.format == "image/x-cg-bitmap") all &= writeBitmap(form.data);
        else if (form.format == "image/png") all &= put(pngFormat(), form.data.data(), form.data.size());
        else if (form.format == "application/x-cg-cut") {
            DWORD move = 2;
            all &= put(effectFormat(), &move, sizeof move);
        } else all &= put(registered(form.format), form.data.data(), form.data.size());
    }
    return all;
}

std::string station() {
    return stationName(GetProcessWindowStation());
}

std::string isolate() {
    HWINSTA made = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    if (!made || !SetProcessWindowStation(made)) return "";
    HDESK desk = CreateDesktopW(L"crystal_desktop_test", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) return "";
    return station();
}

}
#endif
