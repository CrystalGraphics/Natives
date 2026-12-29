// OLE drag and drop. The data object follows Chromium's ui/base/dragdrop/os_exchange_data_provider_win.cc (BSD-3).
#ifdef _WIN32
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <map>
#include "win.h"

namespace desktop {
namespace {

FORMATETC hglobal(UINT format) {
    FORMATETC out = {(CLIPFORMAT) format, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    return out;
}

/** Another program's data object, read by our names. */
struct Dragged : win::Source {
    IDataObject* data_;

    explicit Dragged(IDataObject* data) : data_(data) {}

    std::vector<UINT> list() {
        std::vector<UINT> out;
        IEnumFORMATETC* each = nullptr;
        if (FAILED(data_->EnumFormatEtc(DATADIR_GET, &each)) || !each) return out;
        FORMATETC format;
        while (each->Next(1, &format, nullptr) == S_OK) {
            if (format.tymed & TYMED_HGLOBAL) out.push_back(format.cfFormat);
            if (format.ptd) CoTaskMemFree(format.ptd);
        }
        each->Release();
        return out;
    }

    bool data(UINT format, Bytes& out) {
        FORMATETC wanted = hglobal(format);
        STGMEDIUM medium = {};
        if (FAILED(data_->GetData(&wanted, &medium))) return false;
        bool read = false;
        if (medium.tymed == TYMED_HGLOBAL) {
            size_t size = GlobalSize(medium.hGlobal);
            const uint8_t* locked = size <= win::LARGEST ? (const uint8_t*) GlobalLock(medium.hGlobal) : nullptr;
            if (locked) {
                out.assign(locked, locked + size);
                GlobalUnlock(medium.hGlobal);
                read = true;
            }
        }
        ReleaseStgMedium(&medium);
        return read;
    }
};

struct Arrived : Incoming {
    Dragged source;

    Arrived(HWND window, IDataObject* data, POINTL at, DWORD keyState, DWORD effects) : source(data) {
        POINT point = {at.x, at.y};
        ScreenToClient(window, &point);
        x = point.x;
        y = point.y;
        allowed = effects & 7;
        keys = keyState;
    }

    std::vector<std::string> formats() {
        return win::names(source);
    }

    bool read(const std::string& format, Bytes& out) {
        return win::decode(source, format, out);
    }
};

/** Ours on a window, passing what it refuses on to whoever took the window's drops before it. */
struct Dropper : IDropTarget {
    LONG references;
    HWND window;
    Target* target;
    IDropTarget* before;
    IDataObject* data;
    bool ours, files;

    Dropper(HWND w, Target* t, IDropTarget* b)
            : references(1), window(w), target(t), before(b), data(nullptr), ours(false), files(false) {}

    virtual ~Dropper() {
        delete target;
        if (before) before->Release();
        if (data) data->Release();
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) {
        if (id == IID_IUnknown || id == IID_IDropTarget) {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() {
        return InterlockedIncrement(&references);
    }

    ULONG STDMETHODCALLTYPE Release() {
        LONG left = InterlockedDecrement(&references);
        if (!left) delete this;
        return left;
    }

    /** A window that took WM_DROPFILES, as a GLFW one does, stops getting it once an OLE target is there. */
    bool takesMessages() {
        if (before || !(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_ACCEPTFILES)) return false;
        FORMATETC drop = hglobal(CF_HDROP);
        return data && data->QueryGetData(&drop) == S_OK;
    }

    void answer(DWORD keys, POINTL at, DWORD* effect) {
        DWORD allowed = *effect;
        Arrived arrived(window, data, at, keys, allowed);
        int wanted = target->over(arrived) & allowed;
        ours = wanted != 0;
        files = false;
        if (ours) {
            *effect = wanted;
        } else if (before) {
            *effect = allowed;
            before->DragOver(keys, at, effect);
        } else {
            files = takesMessages();
            *effect = files ? allowed & DROPEFFECT_COPY : DROPEFFECT_NONE;
        }
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* object, DWORD keys, POINTL at, DWORD* effect) {
        if (data) data->Release();
        data = object;
        data->AddRef();
        DWORD theirs = *effect;
        if (before) before->DragEnter(object, keys, at, &theirs);
        answer(keys, at, effect);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL at, DWORD* effect) {
        if (!data) *effect = DROPEFFECT_NONE;
        else answer(keys, at, effect);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragLeave() {
        target->leave();
        if (before) before->DragLeave();
        if (data) data->Release();
        data = nullptr;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Drop(IDataObject* object, DWORD keys, POINTL at, DWORD* effect) {
        DWORD allowed = *effect;
        if (ours) {
            Arrived arrived(window, object, at, keys, allowed);
            *effect = target->drop(arrived) & allowed;
            if (before) before->DragLeave();
        } else if (before) {
            target->leave();
            before->Drop(object, keys, at, effect);
        } else {
            target->leave();
            *effect = DROPEFFECT_NONE;
            FORMATETC wanted = hglobal(CF_HDROP);
            STGMEDIUM medium = {};
            // The window takes the handle over, and frees it with DragFinish
            if (files && SUCCEEDED(object->GetData(&wanted, &medium))) {
                if (PostMessageW(window, WM_DROPFILES, (WPARAM) medium.hGlobal, 0)) *effect = allowed & DROPEFFECT_COPY;
                else ReleaseStgMedium(&medium);
            }
        }
        if (data) data->Release();
        data = nullptr;
        return S_OK;
    }
};

struct Offered : IDataObject {
    LONG references;
    win::Natives natives;

    Offered() : references(1) {}

    virtual ~Offered() {}

    const Bytes* find(const FORMATETC* wanted) const {
        if (!(wanted->tymed & TYMED_HGLOBAL) || wanted->dwAspect != DVASPECT_CONTENT) return nullptr;
        for (size_t i = 0; i < natives.size(); i++) {
            if (natives[i].first == wanted->cfFormat) return &natives[i].second;
        }
        return nullptr;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) {
        if (id == IID_IUnknown || id == IID_IDataObject) {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() {
        return InterlockedIncrement(&references);
    }

    ULONG STDMETHODCALLTYPE Release() {
        LONG left = InterlockedDecrement(&references);
        if (!left) delete this;
        return left;
    }

    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* wanted, STGMEDIUM* medium) {
        const Bytes* bytes = find(wanted);
        if (!bytes) return DV_E_FORMATETC;
        medium->tymed = TYMED_HGLOBAL;
        medium->hGlobal = win::global(bytes->data(), bytes->size());
        medium->pUnkForRelease = nullptr;
        return medium->hGlobal ? S_OK : E_OUTOFMEMORY;
    }

    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* wanted) {
        return find(wanted) ? S_OK : DV_E_FORMATETC;
    }

    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) {
        out->ptd = nullptr;
        return E_NOTIMPL;
    }

    /** The shell's drag image helper sets formats of its own, and they're kept to be handed back. */
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC* format, STGMEDIUM* medium, BOOL release) {
        if (format->tymed != TYMED_HGLOBAL || medium->tymed != TYMED_HGLOBAL) return E_NOTIMPL;
        size_t size = GlobalSize(medium->hGlobal);
        const uint8_t* locked = (const uint8_t*) GlobalLock(medium->hGlobal);
        if (!locked) return E_OUTOFMEMORY;
        Bytes bytes(locked, locked + size);
        GlobalUnlock(medium->hGlobal);
        bool replaced = false;
        for (size_t i = 0; i < natives.size(); i++) {
            if (natives[i].first != format->cfFormat) continue;
            natives[i].second = bytes;
            replaced = true;
        }
        if (!replaced) natives.push_back(std::make_pair((UINT) format->cfFormat, bytes));
        if (release) ReleaseStgMedium(medium);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) {
        if (direction != DATADIR_GET) return E_NOTIMPL;
        std::vector<FORMATETC> formats;
        for (size_t i = 0; i < natives.size(); i++) formats.push_back(hglobal(natives[i].first));
        return SHCreateStdEnumFmtEtc((UINT) formats.size(), formats.data(), out);
    }

    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) {
        return OLE_E_ADVISENOTSUPPORTED;
    }

    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) {
        return OLE_E_ADVISENOTSUPPORTED;
    }

    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) {
        return OLE_E_ADVISENOTSUPPORTED;
    }
};

struct Source : IDropSource {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) {
        if (id == IID_IUnknown || id == IID_IDropSource) {
            *out = this;
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }

    // It lives on the dragging call's stack
    ULONG STDMETHODCALLTYPE AddRef() {
        return 1;
    }

    ULONG STDMETHODCALLTYPE Release() {
        return 1;
    }

    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) {
        if (escape) return DRAGDROP_S_CANCEL;
        return keys & (MK_LBUTTON | MK_RBUTTON) ? S_OK : DRAGDROP_S_DROP;
    }

    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) {
        return DRAGDROP_S_USEDEFAULTCURSORS;
    }
};

std::map<HWND, Dropper*> watched;

void (*ticking)(void*) = nullptr;
void* tickingWith = nullptr;

void CALLBACK ticked(HWND, UINT, UINT_PTR, DWORD) {
    if (ticking) ticking(tickingWith);
}

/** Initialised once a thread; GLFW and SDL have done it already on theirs. */
bool ole() {
    static thread_local bool tried = false, held = false;
    if (!tried) {
        tried = true;
        held = SUCCEEDED(OleInitialize(nullptr));
    }
    return held;
}

}

bool watch(intptr_t handle, Target* target) {
    HWND window = (HWND) handle;
    if (!ole() || !IsWindow(window) || watched.count(window)) {
        delete target;
        return false;
    }
    // Where OLE keeps a window's target; RegisterDragDrop refuses a second one
    IDropTarget* before = (IDropTarget*) GetPropW(window, L"OleDropTargetInterface");
    if (before) {
        before->AddRef();
        RevokeDragDrop(window);
    }
    Dropper* dropper = new Dropper(window, target, before);
    if (FAILED(RegisterDragDrop(window, dropper))) {
        if (before) RegisterDragDrop(window, before);
        dropper->Release();
        return false;
    }
    watched[window] = dropper;
    return true;
}

void unwatch(intptr_t handle) {
    std::map<HWND, Dropper*>::iterator found = watched.find((HWND) handle);
    if (found == watched.end()) return;
    Dropper* dropper = found->second;
    watched.erase(found);
    if (IsWindow(dropper->window)) {
        RevokeDragDrop(dropper->window);
        if (dropper->before) RegisterDragDrop(dropper->window, dropper->before);
    }
    dropper->Release();
}

int drag(const std::vector<Form>& forms, int allowed, void (*tick)(void*), void* context) {
    if (!ole()) return 0;
    Offered* offered = new Offered();
    win::encode(forms, offered->natives);
    Source source;
    DWORD effect = DROPEFFECT_NONE;
    ticking = tick;
    tickingWith = context;
    // DoDragDrop runs its own message loop, which delivers this
    UINT_PTR timer = tick ? SetTimer(nullptr, 0, 10, ticked) : 0;
    HRESULT result = DoDragDrop(offered, &source, allowed & 7, &effect);
    if (timer) KillTimer(nullptr, timer);
    ticking = nullptr;
    offered->Release();
    return result == DRAGDROP_S_DROP ? (int) effect : 0;
}

intptr_t testWindow() {
    return (intptr_t) CreateWindowExW(0, L"STATIC", L"crystal_desktop_test", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100,
            nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

int testDrop(intptr_t handle, const std::vector<Form>& forms, int x, int y, int allowed) {
    IDropTarget* registered = (IDropTarget*) GetPropW((HWND) handle, L"OleDropTargetInterface");
    if (!registered) return -1;
    // As a caller of COM does: the drop may unwatch
    registered->AddRef();
    Offered* offered = new Offered();
    win::encode(forms, offered->natives);
    POINT point = {x, y};
    ClientToScreen((HWND) handle, &point);
    POINTL at = {point.x, point.y};
    DWORD effect = allowed;
    registered->DragEnter(offered, MK_LBUTTON, at, &effect);
    effect = allowed;
    registered->DragOver(MK_LBUTTON, at, &effect);
    if (effect == DROPEFFECT_NONE) {
        registered->DragLeave();
    } else {
        effect = allowed;
        registered->Drop(offered, 0, at, &effect);
    }
    offered->Release();
    registered->Release();
    return (int) effect;
}

}
#endif
