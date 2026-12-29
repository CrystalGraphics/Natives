// The Explorer's own open dialog, IFileOpenDialog.
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <cstring>
#include "win.h"

namespace desktop {
namespace {

const GUID OPEN_DIALOG = {0xdc1c5a9c, 0xe88a, 0x4dde, {0xa5, 0xa1, 0x60, 0xf8, 0x2a, 0x20, 0xae, 0xf7}};
const GUID OPEN_INTERFACE = {0xd57c7288, 0xd4ad, 0x4768, {0xbe, 0x02, 0x9d, 0x96, 0x95, 0x32, 0xd9, 0x60}};
const GUID SHELL_ITEM = {0x43826d1e, 0xe718, 0x42ee, {0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe}};

std::wstring wide(const std::string& s) {
    return win::wide(s.data(), s.size());
}

void path(IShellItem* item, std::vector<std::string>& out) {
    PWSTR chars = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &chars)) && chars) {
        out.push_back(win::utf8(chars, wcslen(chars)));
        CoTaskMemFree(chars);
    }
}

void configure(IFileOpenDialog* dialog, const DialogRequest& request) {
    DWORD options = 0;
    dialog->GetOptions(&options);
    options |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (request.folders ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST);
    if (request.many) options |= FOS_ALLOWMULTISELECT;
    dialog->SetOptions(options);
    if (!request.title.empty()) dialog->SetTitle(wide(request.title).c_str());

    std::vector<std::wstring> text;
    text.reserve(request.filters.size() * 2);   // the specs point into it
    std::vector<COMDLG_FILTERSPEC> specs;
    for (size_t i = 0; i < request.filters.size(); i++) {
        text.push_back(wide(request.filters[i].first));
        text.push_back(wide(request.filters[i].second));
        COMDLG_FILTERSPEC spec = {text[i * 2].c_str(), text[i * 2 + 1].c_str()};
        specs.push_back(spec);
    }
    if (!specs.empty() && !request.folders) dialog->SetFileTypes((UINT) specs.size(), specs.data());

    IShellItem* start = nullptr;
    if (!request.folder.empty()
            && SUCCEEDED(SHCreateItemFromParsingName(wide(request.folder).c_str(), nullptr, SHELL_ITEM, (void**) &start))) {
        dialog->SetFolder(start);
        start->Release();
    }
}

struct Answer {
    bool accept, done;
};

BOOL CALLBACK answer(HWND window, LPARAM context) {
    wchar_t type[16] = {};
    if (!IsWindowVisible(window) || !GetClassNameW(window, type, 16) || wcscmp(type, L"#32770")) return TRUE;
    Answer* to = (Answer*) context;
    PostMessageW(window, WM_COMMAND, to->accept ? IDOK : IDCANCEL, 0);
    to->done = true;
    return FALSE;
}

}

bool dialogSupported() {
    return true;
}

unsigned long dialogThread() {
    return GetCurrentThreadId();
}

std::vector<std::string> dialog(intptr_t window, const DialogRequest& request) {
    std::vector<std::string> picked;
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(OPEN_DIALOG, nullptr, CLSCTX_INPROC_SERVER, OPEN_INTERFACE, (void**) &dialog))) {
        configure(dialog, request);
        IShellItemArray* results = nullptr;
        if (SUCCEEDED(dialog->Show((HWND) window)) && SUCCEEDED(dialog->GetResults(&results))) {
            DWORD count = 0;
            results->GetCount(&count);
            for (DWORD i = 0; i < count; i++) {
                IShellItem* item = nullptr;
                if (FAILED(results->GetItemAt(i, &item))) continue;
                path(item, picked);
                item->Release();
            }
            results->Release();
        }
        dialog->Release();
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return picked;
}

bool answerDialog(unsigned long thread, bool accept) {
    Answer to = {accept, false};
    EnumThreadWindows(thread, answer, (LPARAM) &to);
    return to.done;
}

}
#endif
