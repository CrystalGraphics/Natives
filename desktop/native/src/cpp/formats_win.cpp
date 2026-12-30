// Format choices follow Chromium's ui/base/clipboard/clipboard_win.cc and clipboard_util_win.cc (BSD-3).
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "win.h"

namespace desktop {
namespace win {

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

HGLOBAL global(const void* bytes, size_t size) {
    HGLOBAL out = GlobalAlloc(GMEM_MOVEABLE, size ? size : 1);
    if (!out) return nullptr;
    void* locked = GlobalLock(out);
    if (!locked) {
        GlobalFree(out);
        return nullptr;
    }
    if (size) memcpy(locked, bytes, size);
    GlobalUnlock(out);
    return out;
}

namespace {

UINT registered(const std::string& name) {
    return RegisterClipboardFormatW(wide(name.data(), name.size()).c_str());
}

UINT htmlFormat() { static UINT f = registered("HTML Format"); return f; }
UINT pngFormat() { static UINT f = registered("PNG"); return f; }
UINT effectFormat() { static UINT f = registered("Preferred DropEffect"); return f; }

bool add(Natives& to, UINT format, const void* bytes, size_t size) {
    to.push_back(std::make_pair(format, Bytes((const uint8_t*) bytes, (const uint8_t*) bytes + size)));
    return true;
}

// -- text

bool readText(Source& from, Bytes& out) {
    Bytes raw;
    if (!from.data(CF_UNICODETEXT, raw)) return false;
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

bool writeText(const Bytes& utf, Natives& to) {
    std::string crlf;
    crlf.reserve(utf.size());
    for (size_t i = 0; i < utf.size(); i++) {
        if (utf[i] == '\n' && (i == 0 || utf[i - 1] != '\r')) crlf.push_back('\r');
        crlf.push_back((char) utf[i]);
    }
    std::wstring text = wide(crlf.data(), crlf.size());
    return add(to, CF_UNICODETEXT, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
}

// -- HTML: CF_HTML is UTF-8 behind a header of byte offsets

long offset(const std::string& header, const char* key) {
    size_t at = header.find(key);
    return at == std::string::npos ? -1 : strtol(header.c_str() + at + strlen(key), nullptr, 10);
}

bool readHtml(Source& from, Bytes& out) {
    Bytes raw;
    if (!from.data(htmlFormat(), raw)) return false;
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

bool writeHtml(const Bytes& fragment, Natives& to) {
    const std::string before = "<html>\r\n<body>\r\n<!--StartFragment-->", after = "<!--EndFragment-->\r\n</body>\r\n</html>";
    const char* header = "Version:0.9\r\nStartHTML:%010u\r\nEndHTML:%010u\r\nStartFragment:%010u\r\nEndFragment:%010u\r\n";
    char filled[160];
    unsigned head = (unsigned) snprintf(filled, sizeof filled, header, 0u, 0u, 0u, 0u);
    unsigned start = head + (unsigned) before.size(), end = start + (unsigned) fragment.size();
    snprintf(filled, sizeof filled, header, head, end + (unsigned) after.size(), start, end);
    std::string all = filled + before;
    all.append((const char*) fragment.data(), fragment.size());
    all += after;
    return add(to, htmlFormat(), all.c_str(), all.size() + 1);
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

void dropFiles(Source& from, std::vector<std::wstring>& files) {
    Bytes raw;
    if (!from.data(CF_HDROP, raw)) return;
    HGLOBAL drop = global(raw.data(), raw.size());
    if (!drop) return;
    UINT count = DragQueryFileW((HDROP) drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; i++) {
        std::wstring file(DragQueryFileW((HDROP) drop, i, nullptr, 0), L'\0');
        if (file.empty()) continue;
        DragQueryFileW((HDROP) drop, i, &file[0], (UINT) file.size() + 1);
        files.push_back(file);
    }
    GlobalFree(drop);
}

/** The id list at `offset`, or null where it would run off the end: another program wrote it. */
const ITEMIDLIST* idAt(const Bytes& bytes, size_t offset) {
    for (size_t at = offset; at + sizeof(USHORT) <= bytes.size();) {
        USHORT length;
        memcpy(&length, bytes.data() + at, sizeof length);
        if (!length) return (const ITEMIDLIST*) (bytes.data() + offset);
        at += length;
    }
    return nullptr;
}

/** A CIDA: a count, then the offsets of a folder's id list and of each item's within it. */
void shellItems(Source& from, std::vector<std::wstring>& files) {
    Bytes raw;
    if (!from.data(registered("Shell IDList Array"), raw) || raw.size() < sizeof(UINT)) return;
    UINT count, offset;
    memcpy(&count, raw.data(), sizeof count);
    if (count >= raw.size() / sizeof(UINT) - 1) return;
    memcpy(&offset, raw.data() + sizeof(UINT), sizeof offset);
    const ITEMIDLIST* folder = idAt(raw, offset);
    for (UINT i = 0; folder && i < count; i++) {
        memcpy(&offset, raw.data() + sizeof(UINT) * (i + 2), sizeof offset);
        const ITEMIDLIST* item = idAt(raw, offset);
        if (!item) continue;
        PIDLIST_ABSOLUTE whole = ILCombine((PCIDLIST_ABSOLUTE) folder, (PCUIDLIST_RELATIVE) item);
        PWSTR path = nullptr;
        // What is no file, as inside a zip, has no such name
        if (whole && SUCCEEDED(SHGetNameFromIDList(whole, SIGDN_FILESYSPATH, &path))) {
            std::wstring file = path;
            CoTaskMemFree(path);
            if (file.compare(0, 8, L"\\\\?\\UNC\\") == 0) file.erase(2, 6);
            else if (file.compare(0, 4, L"\\\\?\\") == 0) file.erase(0, 4);
            files.push_back(file);
        }
        ILFree(whole);
    }
}

bool readFiles(Source& from, Bytes& out) {
    std::vector<std::wstring> files;
    dropFiles(from, files);
    // Explorer lists a path of 260 characters or more here and then fails to hand the list over
    if (files.empty()) shellItems(from, files);
    std::string list;
    for (size_t i = 0; i < files.size(); i++) list += uri(files[i]) + "\r\n";
    out.assign(list.begin(), list.end());
    return !files.empty();
}

bool writeFiles(const Bytes& list, Natives& to) {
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
    return add(to, CF_HDROP, all.data(), all.size());
}

bool cut(Source& from) {
    Bytes effect;
    // DROPEFFECT_MOVE
    return from.data(effectFormat(), effect) && !effect.empty() && (effect[0] & 2);
}

// -- pictures: a DIB to and from width, height and RGBA rows from the top

uint32_t channel(uint32_t pixel, uint32_t mask) {
    if (!mask) return 0;
    int shift = __builtin_ctz(mask);
    uint32_t most = mask >> shift;
    return ((pixel & mask) >> shift) * 255 / most;
}

bool readBitmap(Source& from, UINT format, Bytes& out) {
    Bytes dib;
    if (!from.data(format, dib) || dib.size() < sizeof(BITMAPINFOHEADER)) return false;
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

bool writeBitmap(const Bytes& picture, Natives& to) {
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
    uint8_t* out = dib.data() + sizeof header;
    for (int y = size[1] - 1; y >= 0; y--) {
        const uint8_t* from = picture.data() + 8 + (size_t) y * size[0] * 4;
        for (int x = 0; x < size[0]; x++, from += 4, out += 4) {
            out[0] = from[2];
            out[1] = from[1];
            out[2] = from[0];
            out[3] = from[3];
        }
    }
    return add(to, CF_DIBV5, dib.data(), dib.size());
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

void name(std::vector<std::string>& formats, const std::string& name) {
    if (name.empty()) return;
    for (size_t i = 0; i < formats.size(); i++) if (formats[i] == name) return;
    formats.push_back(name);
}

}

std::vector<std::string> names(Source& from) {
    std::vector<std::string> out;
    std::vector<UINT> list = from.list();
    bool effect = false;
    for (size_t i = 0; i < list.size(); i++) {
        name(out, mime(list[i]));
        effect |= list[i] == effectFormat();
    }
    if (effect && cut(from)) name(out, "application/x-cg-cut");
    return out;
}

bool decode(Source& from, const std::string& format, Bytes& out) {
    if (format == "text/plain") return readText(from, out);
    if (format == "text/html") return readHtml(from, out);
    if (format == "text/uri-list") return readFiles(from, out);
    if (format == "application/x-cg-cut") {
        out.clear();
        return cut(from);
    }
    if (format == "image/x-cg-bitmap") {
        // The first of the two listed is the one the writer gave; the system makes the other from it
        std::vector<UINT> list = from.list();
        for (size_t i = 0; i < list.size(); i++) {
            if (list[i] == CF_DIB || list[i] == CF_DIBV5) return readBitmap(from, list[i], out);
        }
        return false;
    }
    if (format == "image/png" && from.data(pngFormat(), out)) return true;
    return from.data(registered(format), out);
}

bool encode(const std::vector<Form>& forms, Natives& to) {
    bool all = true;
    for (size_t i = 0; i < forms.size(); i++) {
        const Form& form = forms[i];
        if (form.format == "text/plain") all &= writeText(form.data, to);
        else if (form.format == "text/html") all &= writeHtml(form.data, to);
        else if (form.format == "text/uri-list") all &= writeFiles(form.data, to);
        else if (form.format == "image/x-cg-bitmap") all &= writeBitmap(form.data, to);
        else if (form.format == "image/png") all &= add(to, pngFormat(), form.data.data(), form.data.size());
        else if (form.format == "application/x-cg-cut") {
            DWORD move = 2;
            all &= add(to, effectFormat(), &move, sizeof move);
        } else all &= add(to, registered(form.format), form.data.data(), form.data.size());
    }
    return all;
}

}
}
#endif
