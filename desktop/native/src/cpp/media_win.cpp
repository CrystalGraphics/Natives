// The system's media controls (SystemMediaTransportControls): the keyboard's play key and the card by the volume
// slider. Follows Chromium's components/system_media_controls/win/system_media_controls_win.cc (BSD-3-Clause).
#ifdef _WIN32
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.media.h>
#include <systemmediatransportcontrolsinterop.h>
#include <deque>
#include <mutex>
#include "win.h"

namespace desktop {
namespace {

using ABI::Windows::Foundation::TimeSpan;
using ABI::Windows::Media::IMusicDisplayProperties;
using ABI::Windows::Media::ISystemMediaTransportControls;
using ABI::Windows::Media::ISystemMediaTransportControlsButtonPressedEventArgs;
using ABI::Windows::Media::ISystemMediaTransportControlsDisplayUpdater;
using ABI::Windows::Media::SystemMediaTransportControlsButton;

const GUID INTEROP = {0xddb0472d, 0xc911, 0x4a1f, {0x86, 0xd9, 0xdc, 0x3d, 0x71, 0xa9, 0x5f, 0x5a}};
const GUID CONTROLS = {0x99fa3ff4, 0x1742, 0x42a6, {0x90, 0x2e, 0x08, 0x7d, 0x41, 0xf9, 0x65, 0xec}};
const GUID CONTROLS2 = {0xea98d2f6, 0x7f3c, 0x4af2, {0xa5, 0x86, 0x72, 0x88, 0x98, 0x08, 0xef, 0xb1}};
const GUID TIMELINE = {0x5125316a, 0xc3a2, 0x475b, {0x85, 0x07, 0x93, 0x53, 0x4d, 0xc8, 0x8f, 0x15}};
const GUID AGILE = {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}};
// TypedEventHandler<SystemMediaTransportControls, ...> for each event's arguments
const GUID ON_BUTTON = {0x0557e996, 0x7b23, 0x5bae, {0xaa, 0x81, 0xea, 0x0d, 0x67, 0x11, 0x43, 0xa4}};
const GUID ON_SEEK = {0x44e34f15, 0xbdc0, 0x50a7, {0xac, 0xe4, 0x39, 0xe9, 0x1f, 0xb7, 0x53, 0xf1}};

// The second version of the interfaces, which the toolchain's headers lack; methods in the SDK's order

struct ITimeline : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_StartTime(TimeSpan*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_StartTime(TimeSpan) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_EndTime(TimeSpan*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_EndTime(TimeSpan) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MinSeekTime(TimeSpan*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_MinSeekTime(TimeSpan) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MaxSeekTime(TimeSpan*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_MaxSeekTime(TimeSpan) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Position(TimeSpan*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Position(TimeSpan) = 0;
};

struct IControls2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_AutoRepeatMode(int*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AutoRepeatMode(int) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ShuffleEnabled(BYTE*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ShuffleEnabled(BYTE) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackRate(double*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_PlaybackRate(double) = 0;
    virtual HRESULT STDMETHODCALLTYPE UpdateTimelineProperties(ITimeline*) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_PlaybackPositionChangeRequested(IUnknown*, EventRegistrationToken*) = 0;
};

const GUID STREAM = {0x905a0fe1, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
const GUID STREAM_REFERENCES = {0x857309dc, 0x3fbf, 0x4e7d, {0x98, 0x6f, 0xef, 0x3b, 0x1a, 0x07, 0xa9, 0x64}};

struct IStreamReferences : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateFromFile(IInspectable*, IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateFromUri(IInspectable*, IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateFromStream(IInspectable*, IInspectable**) = 0;
};

struct ISeekArgs : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_RequestedPlaybackPosition(TimeSpan*) = 0;
};

std::mutex lock;
std::deque<MediaPress> presses;     // guarded by lock: the system calls on threads of its own

void press(int button, double position) {
    std::lock_guard<std::mutex> held(lock);
    if (presses.size() < 32) presses.push_back({button, position});
}

/** An event handler that lives as long as the process, callable from any thread. */
struct Handler : IUnknown {
    const GUID id;
    void (*const call)(IInspectable*);

    Handler(const GUID& id, void (*call)(IInspectable*)) : id(id), call(call) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID asked, void** out) override {
        if (!IsEqualGUID(asked, IID_IUnknown) && !IsEqualGUID(asked, AGILE) && !IsEqualGUID(asked, id)) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = this;
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    virtual HRESULT STDMETHODCALLTYPE Invoke(IInspectable*, IInspectable* args) {
        call(args);
        return S_OK;
    }
};

void onButton(IInspectable* args) {
    SystemMediaTransportControlsButton button;
    if (FAILED(((ISystemMediaTransportControlsButtonPressedEventArgs*) args)->get_Button(&button))) return;
    switch ((int) button) {
        case 0: press(MEDIA_PLAY, 0); break;
        case 1: press(MEDIA_PAUSE, 0); break;
        case 2: press(MEDIA_STOP, 0); break;
    }
}

void onSeek(IInspectable* args) {
    TimeSpan at = {};
    if (SUCCEEDED(((ISeekArgs*) args)->get_RequestedPlaybackPosition(&at))) press(MEDIA_SEEK, at.Duration / 1e7);
}

Handler buttons(ON_BUTTON, onButton);
Handler seeks(ON_SEEK, onSeek);

// Looked up as they're used, so the library still loads where Windows has no WinRT
struct Runtime {
    decltype(&::RoInitialize) initialize;
    decltype(&::RoGetActivationFactory) factory;
    decltype(&::RoActivateInstance) create;
    decltype(&::WindowsCreateString) string;
    decltype(&::WindowsDeleteString) release;

    bool load() {
        HMODULE base = LoadLibraryW(L"combase.dll");
        if (!base) return false;
        initialize = (decltype(initialize)) (void*) GetProcAddress(base, "RoInitialize");
        factory = (decltype(factory)) (void*) GetProcAddress(base, "RoGetActivationFactory");
        create = (decltype(create)) (void*) GetProcAddress(base, "RoActivateInstance");
        string = (decltype(string)) (void*) GetProcAddress(base, "WindowsCreateString");
        release = (decltype(release)) (void*) GetProcAddress(base, "WindowsDeleteString");
        return initialize && factory && create && string && release;
    }
} winrt;

struct Text {
    HSTRING value = nullptr;
    explicit Text(const std::wstring& s) { winrt.string(s.c_str(), (UINT32) s.size(), &value); }
    ~Text() { winrt.release(value); }
};

ISystemMediaTransportControls* controls = nullptr;
IControls2* timelined = nullptr;    // null before Windows 10 1703
intptr_t attached = 0;
std::string shownTitle, shownArtist;

/** Each thread joins the runtime once; one that already runs COM its own way is left as it is. */
void join() {
    static thread_local bool joined = false;
    if (!joined) winrt.initialize(RO_INIT_MULTITHREADED);
    joined = true;
}

bool attach(intptr_t window) {
    if (!window || (!winrt.factory && !winrt.load())) return false;
    join();
    if (controls && attached == window) return true;
    ISystemMediaTransportControlsInterop* interop = nullptr;
    Text type(L"Windows.Media.SystemMediaTransportControls");
    if (FAILED(winrt.factory(type.value, INTEROP, (void**) &interop))) return false;
    ISystemMediaTransportControls* made = nullptr;
    HRESULT done = interop->GetForWindow((HWND) window, CONTROLS, (void**) &made);
    interop->Release();
    if (FAILED(done) || !made) return false;
    if (controls) controls->Release();
    if (timelined) timelined->Release();
    controls = made;
    timelined = nullptr;
    attached = window;
    shownTitle.clear();

    EventRegistrationToken token;
    typedef ABI::Windows::Foundation::ITypedEventHandler<ABI::Windows::Media::SystemMediaTransportControls*,
            ABI::Windows::Media::SystemMediaTransportControlsButtonPressedEventArgs*> OnButton;
    controls->add_ButtonPressed(reinterpret_cast<OnButton*>(&buttons), &token);
    if (SUCCEEDED(controls->QueryInterface(CONTROLS2, (void**) &timelined)) && timelined) {
        timelined->add_PlaybackPositionChangeRequested(&seeks, &token);
    }
    return true;
}

void timeline(double position, double duration) {
    if (!timelined) return;
    Text type(L"Windows.Media.SystemMediaTransportControlsTimelineProperties");
    IInspectable* made = nullptr;
    if (FAILED(winrt.create(type.value, &made)) || !made) return;
    ITimeline* times = nullptr;
    if (SUCCEEDED(made->QueryInterface(TIMELINE, (void**) &times)) && times) {
        TimeSpan start = {0}, end = {0}, at = {0};
        // All zero takes the bar away, as a live stream has none
        if (duration > 0) {
            end.Duration = (INT64) (duration * 1e7);
            at.Duration = (INT64) (position * 1e7);
        }
        times->put_StartTime(start);
        times->put_MinSeekTime(start);
        times->put_EndTime(end);
        times->put_MaxSeekTime(end);
        times->put_Position(at);
        timelined->UpdateTimelineProperties(times);
        times->Release();
    }
    made->Release();
}

/** A stream reference over a copy of {@code image}, as the card's thumbnail takes one; null where Windows can't. */
IInspectable* reference(const std::string& image) {
    // Both synchronous, where filling a WinRT stream of its own would be an async write to wait on
    static const auto memory = (IStream* (WINAPI*)(const BYTE*, UINT)) (void*)
            GetProcAddress(LoadLibraryW(L"shlwapi.dll"), "SHCreateMemStream");
    static const auto over = (HRESULT (WINAPI*)(IStream*, int, REFIID, void**)) (void*)
            GetProcAddress(LoadLibraryW(L"shcore.dll"), "CreateRandomAccessStreamOverStream");
    if (!memory || !over) return nullptr;
    IStream* bytes = memory((const BYTE*) image.data(), (UINT) image.size());
    if (!bytes) return nullptr;
    IInspectable* stream = nullptr;
    IInspectable* made = nullptr;
    if (SUCCEEDED(over(bytes, 0, STREAM, (void**) &stream)) && stream) {
        IStreamReferences* references = nullptr;
        Text type(L"Windows.Storage.Streams.RandomAccessStreamReference");
        if (SUCCEEDED(winrt.factory(type.value, STREAM_REFERENCES, (void**) &references)) && references) {
            references->CreateFromStream(stream, &made);
            references->Release();
        }
        stream->Release();
    }
    bytes->Release();
    return made;
}

}

bool mediaArtwork(intptr_t window, const std::string& image) {
    if (!attach(window)) return false;
    ISystemMediaTransportControlsDisplayUpdater* display = nullptr;
    if (FAILED(controls->get_DisplayUpdater(&display)) || !display) return false;
    IInspectable* picture = image.empty() ? nullptr : reference(image);
    display->put_Type(ABI::Windows::Media::MediaPlaybackType_Music);
    display->put_Thumbnail(reinterpret_cast<ABI::Windows::Storage::Streams::IRandomAccessStreamReference*>(picture));
    display->Update();
    display->Release();
    if (picture) picture->Release();
    return image.empty() || picture;
}

bool mediaShow(intptr_t window, const MediaShowing& showing) {
    if (!attach(window)) return false;
    controls->put_IsEnabled(true);
    controls->put_IsPlayEnabled(true);
    controls->put_IsPauseEnabled(true);
    controls->put_IsStopEnabled(true);
    ISystemMediaTransportControlsDisplayUpdater* display = nullptr;
    bool renamed = showing.title != shownTitle || showing.artist != shownArtist;
    if (renamed && SUCCEEDED(controls->get_DisplayUpdater(&display)) && display) {
        shownTitle = showing.title;
        shownArtist = showing.artist;
        display->put_Type(ABI::Windows::Media::MediaPlaybackType_Music);
        IMusicDisplayProperties* music = nullptr;
        if (SUCCEEDED(display->get_MusicProperties(&music)) && music) {
            Text title(win::wide(showing.title.data(), showing.title.size()));
            Text artist(win::wide(showing.artist.data(), showing.artist.size()));
            music->put_Title(title.value);
            music->put_Artist(artist.value);
            music->Release();
        }
        display->Update();
        display->Release();
    }
    controls->put_PlaybackStatus(showing.playing ? ABI::Windows::Media::MediaPlaybackStatus_Playing
            : ABI::Windows::Media::MediaPlaybackStatus_Paused);
    timeline(showing.position, showing.duration);
    return true;
}

void mediaClear() {
    if (!controls) return;
    join();
    shownTitle.clear();
    shownArtist.clear();
    controls->put_PlaybackStatus(ABI::Windows::Media::MediaPlaybackStatus_Closed);
    ISystemMediaTransportControlsDisplayUpdater* display = nullptr;
    if (SUCCEEDED(controls->get_DisplayUpdater(&display)) && display) {
        display->ClearAll();
        display->Update();
        display->Release();
    }
    controls->put_IsEnabled(false);
    std::lock_guard<std::mutex> held(lock);
    presses.clear();
}

bool mediaPoll(MediaPress& out) {
    std::lock_guard<std::mutex> held(lock);
    if (presses.empty()) return false;
    out = presses.front();
    presses.pop_front();
    return true;
}

}
#endif
