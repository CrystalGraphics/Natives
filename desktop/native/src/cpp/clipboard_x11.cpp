// The X11 CLIPBOARD selection, and what each MIME name is called there. The connection is x11.cpp's.
// Wayland sessions are reached through XWayland.
#if !defined(_WIN32) && !defined(__APPLE__)
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>
#include "x11.h"

namespace desktop {

using x11::Atom;
using x11::Connection;
using x11::Owned;
using x11::Shared;

namespace {

const char* const TEXT = "text/plain";
const char* const URIS = "text/uri-list";
const char* const CUT = "application/x-cg-cut";
const char* const BITMAP = "image/x-cg-bitmap";
const char* const GNOME = "x-special/gnome-copied-files";
const char* const KDE = "application/x-kde-cutselection";
const char* const BMPS[] = {"image/bmp", "image/x-bmp", "image/x-MS-bmp"};

// ── Pictures: ours are width, height and RGBA rows from the top; theirs are BMP files ────────────

const uint32_t FILE_HEADER = 14, V4_HEADER = 108;

void put16(uint8_t* to, uint32_t value) {
    to[0] = value & 255;
    to[1] = (value >> 8) & 255;
}

void put32(uint8_t* to, uint32_t value) {
    put16(to, value);
    put16(to + 2, value >> 16);
}

uint32_t get16(const uint8_t* from) {
    return from[0] | (from[1] << 8);
}

uint32_t get32(const uint8_t* from) {
    return get16(from) | (get16(from + 2) << 16);
}

/** A 32-bit BMP with its alpha, under a V4 header so that readers keep it. */
Bytes toBmp(const Bytes& picture) {
    if (picture.size() < 8) return Bytes();
    uint32_t width = get32(&picture[0]), height = get32(&picture[4]);
    uint64_t pixels = (uint64_t) width * height * 4;
    if (!width || !height || pixels > x11::LARGEST || picture.size() < 8 + pixels) return Bytes();
    Bytes out(FILE_HEADER + V4_HEADER + (size_t) pixels);
    out[0] = 'B';
    out[1] = 'M';
    put32(&out[2], (uint32_t) out.size());
    put32(&out[10], FILE_HEADER + V4_HEADER);
    uint8_t* header = &out[FILE_HEADER];
    put32(header, V4_HEADER);
    put32(header + 4, width);
    put32(header + 8, height);
    put16(header + 12, 1);
    put16(header + 14, 32);
    put32(header + 16, 3);  // BI_BITFIELDS
    put32(header + 20, (uint32_t) pixels);
    put32(header + 40, 0x00ff0000);
    put32(header + 44, 0x0000ff00);
    put32(header + 48, 0x000000ff);
    put32(header + 52, 0xff000000);
    put32(header + 56, 0x73524742);  // sRGB
    for (uint32_t row = 0; row < height; row++) {
        const uint8_t* from = &picture[8 + (size_t) row * width * 4];
        uint8_t* to = &out[FILE_HEADER + V4_HEADER + (size_t) (height - 1 - row) * width * 4];
        for (uint32_t i = 0; i < width; i++, from += 4, to += 4) {
            to[0] = from[2];
            to[1] = from[1];
            to[2] = from[0];
            to[3] = from[3];
        }
    }
    return out;
}

/** One channel of a pixel, by its mask. */
struct Channel {
    uint32_t mask, shift, most;

    explicit Channel(uint32_t m) : mask(m), shift(0), most(0) {
        if (!m) return;
        while (!(m & 1)) {
            m >>= 1;
            shift++;
        }
        most = m;
    }

    uint8_t of(uint32_t pixel, uint8_t absent) const {
        return most ? (uint8_t) (((uint64_t) ((pixel & mask) >> shift) * 255 + most / 2) / most) : absent;
    }
};

/** A 24 or 32-bit BMP, which is what programs put on a clipboard; anything else is refused. */
bool fromBmp(const Bytes& file, Bytes& out) {
    if (file.size() < FILE_HEADER + 40 || file[0] != 'B' || file[1] != 'M') return false;
    const uint8_t* header = &file[FILE_HEADER];
    uint32_t headerSize = get32(header), offset = get32(&file[10]);
    int32_t width = (int32_t) get32(header + 4), height = (int32_t) get32(header + 8);
    uint32_t bits = get16(header + 14), compression = get32(header + 16);
    bool top = height < 0;
    if (top) height = -height;
    if (headerSize < 40 || width <= 0 || height <= 0 || (bits != 24 && bits != 32)) return false;
    if (compression != 0 && !(compression == 3 && bits == 32)) return false;
    uint64_t stride = (((uint64_t) width * bits + 31) / 32) * 4;
    uint64_t pixels = (uint64_t) width * height * 4;
    if (pixels > x11::LARGEST || offset > file.size() || stride * height > file.size() - offset) return false;

    uint32_t red = 0x00ff0000, green = 0x0000ff00, blue = 0x000000ff, alpha = 0;
    if (compression == 3) {
        // After a 40-byte header, or inside a longer one: the same place
        if (file.size() < FILE_HEADER + 52) return false;
        red = get32(header + 40);
        green = get32(header + 44);
        blue = get32(header + 48);
        if (headerSize >= 56 && file.size() >= FILE_HEADER + 56) alpha = get32(header + 52);
    }
    Channel r(red), g(green), b(blue), a(alpha);
    out.resize(8 + (size_t) pixels);
    put32(&out[0], (uint32_t) width);
    put32(&out[4], (uint32_t) height);
    for (int32_t row = 0; row < height; row++) {
        const uint8_t* from = &file[offset + (size_t) (top ? row : height - 1 - row) * (size_t) stride];
        uint8_t* to = &out[8 + (size_t) row * width * 4];
        for (int32_t i = 0; i < width; i++, to += 4) {
            uint32_t pixel = bits == 32 ? get32(from + (size_t) i * 4)
                    : from[i * 3] | (from[i * 3 + 1] << 8) | (from[i * 3 + 2] << 16);
            to[0] = r.of(pixel, 0);
            to[1] = g.of(pixel, 0);
            to[2] = b.of(pixel, 0);
            to[3] = a.of(pixel, 255);
        }
    }
    return true;
}

// ── Files ───────────────────────────────────────────────────────────────────────────────────────

/** A file manager's list: what to do on its first line, then a URI a line. */
Bytes gnomeList(const Bytes& uris, bool cut) {
    std::string list = cut ? "cut" : "copy", all(uris.begin(), uris.end());
    for (size_t at = 0; at < all.size();) {
        size_t end = all.find_first_of("\r\n", at);
        if (end == std::string::npos) end = all.size();
        if (end > at) list += "\n" + all.substr(at, end - at);
        at = end + 1;
    }
    return Bytes(list.begin(), list.end());
}

Bytes urisOf(const Bytes& gnome) {
    std::string all(gnome.begin(), gnome.end()), out;
    for (size_t at = all.find('\n'); at != std::string::npos;) {
        size_t end = all.find('\n', at + 1);
        std::string line = all.substr(at + 1, end == std::string::npos ? std::string::npos : end - at - 1);
        while (!line.empty() && (line.back() == '\r' || line.back() == '\0')) line.pop_back();
        if (!line.empty()) out += line + "\r\n";
        at = end;
    }
    return Bytes(out.begin(), out.end());
}

bool among(Connection& on, const std::vector<Atom>& targets, const std::string& name) {
    return std::find(targets.begin(), targets.end(), on.atom(name)) != targets.end();
}

/** Whether the files offered were cut, as GNOME and KDE mark them. */
bool cut(Connection& on, Atom selection, const std::vector<Atom>& targets) {
    Bytes data;
    if (among(on, targets, CUT)) return true;
    if (among(on, targets, GNOME) && on.convert(selection, on.atom(GNOME), data) && data.size() >= 3
            && memcmp(data.data(), "cut", 3) == 0) return true;
    return among(on, targets, KDE) && on.convert(selection, on.atom(KDE), data) && !data.empty() && data[0] == '1';
}

std::mutex isolation;
std::string isolatedName;

// The formats of one clipboard content; the connection thread's
long long listedAt = -1;
std::vector<std::string> listed;

}

namespace x11 {

std::string latinToUtf8(const Bytes& in) {
    std::string out;
    out.reserve(in.size());
    for (uint8_t c : in) {
        if (c < 0x80) out += (char) c;
        else {
            out += (char) (0xc0 | (c >> 6));
            out += (char) (0x80 | (c & 0x3f));
        }
    }
    return out;
}

Bytes utf8ToLatin(const Bytes& in) {
    Bytes out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();) {
        uint8_t c = in[i];
        size_t length = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        uint32_t point = length == 1 ? c : c & (0x7f >> length);
        for (size_t j = 1; j < length && i + j < in.size(); j++) point = (point << 6) | (in[i + j] & 0x3f);
        out.push_back(point < 256 ? (uint8_t) point : '?');
        i += length;
    }
    return out;
}

Owned offer(Connection& on, const std::vector<Form>& forms) {
    Owned out;
    bool cutting = false, bmp = false;
    for (const Form& form : forms) {
        cutting |= form.format == CUT;
        bmp |= form.format == BMPS[0];
    }
    for (const Form& form : forms) {
        // One copy, shared by every name it goes under and every transfer of it
        Shared data = std::make_shared<const Bytes>(form.data);
        out.add(on.atom(form.format), data);
        if (form.format == TEXT) {
            out.add(on.utf8, data);
            out.add(on.atom("text/plain;charset=utf-8"), data);
            out.add(on.atom("TEXT"), on.utf8, [data] { return data; });
            out.add(on.latin, on.latin, [data] { return std::make_shared<const Bytes>(utf8ToLatin(*data)); });
        } else if (form.format == URIS) {
            out.add(on.atom(GNOME), on.atom(GNOME), [data, cutting] {
                return std::make_shared<const Bytes>(gnomeList(*data, cutting));
            });
            if (cutting) out.add(on.atom(KDE), std::make_shared<const Bytes>(1, '1'));
        } else if (form.format == BITMAP && !bmp) {
            out.add(on.atom(BMPS[0]), on.atom(BMPS[0]), [data] { return std::make_shared<const Bytes>(toBmp(*data)); });
        }
    }
    return out;
}

std::vector<std::string> mimeNames(const std::vector<std::string>& targets) {
    std::vector<std::string> out;
    auto add = [&out](const std::string& name) {
        if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
    };
    bool gnome = false, bmp = false;
    for (const std::string& name : targets) {
        if (name == GNOME) gnome = true;
        else if (name == "UTF8_STRING" || name == "STRING" || name == "TEXT" || name.compare(0, 10, TEXT) == 0) add(TEXT);
        // Protocol targets have no slash
        else if (name != KDE && name.find('/') != std::string::npos) add(name);
        for (const char* each : BMPS) bmp |= name == each;
    }
    if (gnome) add(URIS);
    if (bmp) add(BITMAP);
    return out;
}

bool readForm(Connection& on, Atom selection, const std::vector<Atom>& targets, const std::string& format, Bytes& out) {
    if (format == CUT) {
        out.clear();
        return cut(on, selection, targets);
    }
    if (format == TEXT) {
        const Atom names[] = {on.utf8, on.atom("text/plain;charset=utf-8"), on.atom(TEXT), on.atom("TEXT"), on.latin};
        for (Atom name : names) {
            Atom type = 0;
            if (std::find(targets.begin(), targets.end(), name) == targets.end()
                    || !on.convert(selection, name, out, &type)) continue;
            if (type == on.latin) {
                std::string utf8 = latinToUtf8(out);
                out.assign(utf8.begin(), utf8.end());
            }
            return true;
        }
        return false;
    }
    if (among(on, targets, format)) return on.convert(selection, on.atom(format), out);
    if (format == URIS && among(on, targets, GNOME)) {
        Bytes list;
        if (!on.convert(selection, on.atom(GNOME), list)) return false;
        out = urisOf(list);
        return !out.empty();
    }
    if (format == BITMAP) {
        for (const char* name : BMPS) {
            Bytes file;
            if (among(on, targets, name) && on.convert(selection, on.atom(name), file)) return fromBmp(file, out);
        }
    }
    return false;
}

}

bool supported() {
    return x11::shared() != nullptr;
}

long long sequence() {
    Connection* on = x11::shared();
    if (!on) return 0;
    // Without XFixes nothing says when it changed, so it always may have
    return on->watchesChanges ? on->changes.load() : ++on->changes;
}

std::vector<std::string> formats() {
    Connection* on = x11::shared();
    std::vector<std::string> out;
    if (!on) return out;
    on->run([&] {
        long long at = on->changes.load();
        if (on->watchesChanges && listedAt == at) {
            out = listed;
            return;
        }
        std::vector<Atom> targets;
        if (!on->clipboardTargets(targets)) return;
        out = x11::mimeNames(on->names(targets));
        if (std::find(out.begin(), out.end(), CUT) == out.end() && cut(*on, on->clipboard, targets)) out.push_back(CUT);
        listedAt = at;
        listed = out;
    });
    return out;
}

bool read(const std::string& format, Bytes& out) {
    Connection* on = x11::shared();
    if (!on) return false;
    bool found = false;
    on->run([&] {
        std::vector<Atom> targets;
        found = on->clipboardTargets(targets) && x11::readForm(*on, on->clipboard, targets, format, out);
    });
    return found;
}

bool write(const std::vector<Form>& forms) {
    Connection* on = x11::shared();
    if (!on) return false;
    bool held = false;
    on->run([&] {
        held = on->own(on->clipboard, x11::offer(*on, forms));
        on->changes++;
    });
    return held;
}

void persist() {
    Connection* on = x11::shared();
    if (!on) return;
    on->run([&] {
        auto mine = on->owned.find(on->clipboard);
        if (mine == on->owned.end() || on->clipboard != on->atom("CLIPBOARD")
                || !x11::x.XGetSelectionOwner(on->display, on->clipboardManager)) return;
        Atom list = on->atom("CRYSTAL_SAVE");
        const std::vector<Atom>& order = mine->second.order;
        x11::x.XChangeProperty(on->display, on->window, list, x11::ATOM_TYPE, 32, x11::REPLACE,
                (const unsigned char*) order.data(), (int) order.size());
        x11::x.XConvertSelection(on->display, on->clipboardManager, on->saveTargets, list, on->window, on->now());
        // It asks us for each form before it answers
        on->await(2000, [&](const x11::Event& e) {
            return e.type == x11::SELECTION_NOTIFY && e.notify.selection == on->clipboardManager;
        });
    });
}

std::string station() {
    std::lock_guard<std::mutex> held(isolation);
    return isolatedName;
}

/** A selection of the test's own in place of CLIPBOARD. */
std::string isolate() {
    Connection* on = x11::shared();
    if (!on) return "";
    std::lock_guard<std::mutex> held(isolation);
    isolatedName = "CRYSTAL_TEST_" + std::to_string(getpid());
    on->run([&] { on->watchClipboard(on->atom(isolatedName)); });
    return isolatedName;
}

// ── A second connection, which tests use as the other program ────────────────────────────────────

intptr_t testPeer() {
    std::string name = station();
    if (name.empty()) return 0;
    Connection* peer = Connection::open();
    if (!peer) return 0;
    peer->run([&] { peer->watchClipboard(peer->atom(name)); });
    return (intptr_t) peer;
}

std::vector<std::string> testPeerTargets(intptr_t handle) {
    Connection* peer = (Connection*) handle;
    std::vector<std::string> out;
    peer->run([&] {
        Bytes list;
        if (!peer->convert(peer->clipboard, peer->targets, list)) return;
        std::vector<Atom> atoms(list.size() / sizeof(Atom));
        if (!atoms.empty()) memcpy(atoms.data(), list.data(), atoms.size() * sizeof(Atom));
        out = peer->names(atoms);
    });
    return out;
}

bool testPeerRead(intptr_t handle, const std::string& target, Bytes& out) {
    Connection* peer = (Connection*) handle;
    bool found = false;
    peer->run([&] { found = peer->convert(peer->clipboard, peer->atom(target), out); });
    return found;
}

/** Each form's name is offered as it is, with none of the others a real write adds. */
bool testPeerWrite(intptr_t handle, const std::vector<Form>& forms) {
    Connection* peer = (Connection*) handle;
    bool held = false;
    peer->run([&] {
        Owned content;
        for (const Form& form : forms) content.add(peer->atom(form.format), std::make_shared<const Bytes>(form.data));
        held = peer->own(peer->clipboard, std::move(content));
    });
    return held;
}

/** Stops the peer answering for {@code ms}, as a hung program does. */
void testPeerHang(intptr_t handle, int ms) {
    Connection* peer = (Connection*) handle;
    std::thread([peer, ms] {
        peer->run([ms] { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); });
    }).detach();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

}
#endif
