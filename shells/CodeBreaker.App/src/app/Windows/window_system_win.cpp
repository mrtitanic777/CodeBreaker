// cb-unity: alone
// app/Windows/window_system_win.cpp -- see window_system_win.hpp.
#include "app/Windows/window_system_win.hpp"

#include <commdlg.h>
#include <dwmapi.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "app/Windows/window_canvas_win.hpp"
#include "app/window/painter.hpp"
#include "core/env.hpp"
#include "core/win.hpp"

namespace cb::app::window {

namespace {

// A function of a DLL that may not be here; CB_OLD_WINDOWS=1 finds none of them.
template <typename Function>
Function* newer(const wchar_t* dll, const char* name) {
    if (env::flag("CB_OLD_WINDOWS") || LoadLibraryW(dll) == nullptr) return nullptr;
    return win::find_function<Function>(dll, name);
}

}  // namespace

// ---- dots per inch

UINT system_dpi() {
    static const auto ask = newer<UINT WINAPI()>(L"user32.dll", "GetDpiForSystem");
    if (ask != nullptr) return ask();
    const HDC screen = GetDC(nullptr);
    const int dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    return dpi > 0 ? static_cast<UINT>(dpi) : 96;
}

UINT window_dpi(HWND window) {
    static const auto ask = newer<UINT WINAPI(HWND)>(L"user32.dll", "GetDpiForWindow");
    return ask != nullptr ? ask(window) : system_dpi();
}

int system_metric(int index, UINT dpi) {
    static const auto ask = newer<int WINAPI(int, UINT)>(L"user32.dll", "GetSystemMetricsForDpi");
    return ask != nullptr ? ask(index, dpi) : GetSystemMetrics(index);
}

void use_monitor_dpi() {   // (the manifest says it too; this covers a copy without it)
    if (const auto set = newer<BOOL WINAPI(DPI_AWARENESS_CONTEXT)>(L"user32.dll", "SetProcessDpiAwarenessContext")) set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    else if (const auto old = newer<BOOL WINAPI()>(L"user32.dll", "SetProcessDPIAware")) old();
}

// ---- the desktop window manager

bool set_window_attribute(HWND window, DWORD attribute, const void* value, DWORD size) {
    static const auto set = newer<HRESULT WINAPI(HWND, DWORD, LPCVOID, DWORD)>(L"dwmapi.dll", "DwmSetWindowAttribute");
    return set != nullptr && SUCCEEDED(set(window, attribute, value, size));
}

bool extend_frame(HWND window) {
    static const auto extend = newer<HRESULT WINAPI(HWND, const MARGINS*)>(L"dwmapi.dll", "DwmExtendFrameIntoClientArea");
    const MARGINS all{-1, -1, -1, -1};
    return extend != nullptr && SUCCEEDED(extend(window, &all));
}

bool desktop_composed() {
    static const auto ask = newer<HRESULT WINAPI(BOOL*)>(L"dwmapi.dll", "DwmIsCompositionEnabled");
    BOOL on = FALSE;
    return ask != nullptr && SUCCEEDED(ask(&on)) && on != FALSE;
}

// ---- the registry

DWORD read_user_value(const std::wstring& key, const wchar_t* name, DWORD type, void* out, DWORD size) {
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE, &handle) != ERROR_SUCCESS) return 0;
    DWORD found = 0;
    const LSTATUS status = RegQueryValueExW(handle, name, nullptr, &found, static_cast<BYTE*>(out), &size);
    RegCloseKey(handle);
    return status == ERROR_SUCCESS && found == type ? size : 0;
}

// ---- the pickers: the ones of Windows Vista, else the ones before it

namespace {

ComPtr<IFileOpenDialog> open_dialog(const std::wstring& title, DWORD more_options) {
    ComPtr<IFileOpenDialog> dialog;
    if (env::flag("CB_OLD_WINDOWS") || FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put())))) return {};
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | more_options);
    dialog->SetTitle(title.c_str());
    return dialog;
}

std::vector<std::filesystem::path> chosen_in(IFileOpenDialog* dialog, HWND owner) {
    std::vector<std::filesystem::path> files;
    ComPtr<IShellItemArray> chosen;
    DWORD count = 0;
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResults(chosen.put())) || FAILED(chosen->GetCount(&count))) return files;
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        PWSTR path = nullptr;
        if (FAILED(chosen->GetItemAt(i, item.put())) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || path == nullptr) continue;
        files.emplace_back(path);
        CoTaskMemFree(path);
    }
    return files;
}

}  // namespace

std::vector<std::filesystem::path> pick_files(HWND owner, const std::string& title_text, const std::vector<FileKind>& file_kinds, bool several) {
    const std::wstring title = widen(title_text);
    struct Kind {
        std::wstring name, patterns;   // "Disc images", "*.iso;*.img"
    };
    std::vector<Kind> kinds;
    for (const FileKind& k : file_kinds) {
        std::wstring patterns;
        for (const std::string& e : k.endings) patterns += (patterns.empty() ? L"*" : L";*") + widen(e);
        kinds.push_back({widen(k.name), patterns.empty() ? L"*.*" : patterns});
    }
    if (const ComPtr<IFileOpenDialog> dialog = open_dialog(title, FOS_FILEMUSTEXIST | (several ? FOS_ALLOWMULTISELECT : 0))) {
        std::vector<COMDLG_FILTERSPEC> types;
        for (const Kind& k : kinds) types.push_back({k.name.c_str(), k.patterns.c_str()});
        if (!types.empty()) dialog->SetFileTypes(static_cast<UINT>(types.size()), types.data());
        return chosen_in(dialog.get(), owner);
    }
    std::wstring filter;   // each kind's name and its patterns, each ended by a zero, and one more at the end
    for (const Kind& k : kinds) filter += k.name + L'\0' + k.patterns + L'\0';
    std::wstring names(32768, L'\0');
    OPENFILENAMEW ask{};
    ask.lStructSize = sizeof ask;
    ask.hwndOwner = owner;
    ask.lpstrFilter = filter.empty() ? nullptr : filter.c_str();
    ask.lpstrFile = names.data();
    ask.nMaxFile = static_cast<DWORD>(names.size());
    ask.lpstrTitle = title.c_str();
    ask.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | (several ? OFN_ALLOWMULTISELECT : 0u);
    std::vector<std::filesystem::path> files;
    if (!GetOpenFileNameW(&ask)) return files;
    // one file: its path; several: their folder, then each name
    const std::filesystem::path first(names.c_str());
    for (const wchar_t* name = names.c_str() + first.native().size() + 1; *name != L'\0'; name += std::wstring_view(name).size() + 1) files.push_back(first / name);
    if (files.empty()) files.push_back(first);
    return files;
}

std::filesystem::path pick_folder(HWND owner, const std::string& title_text) {
    const std::wstring title = widen(title_text);
    if (const ComPtr<IFileOpenDialog> dialog = open_dialog(title, FOS_PICKFOLDERS)) {
        const std::vector<std::filesystem::path> chosen = chosen_in(dialog.get(), owner);
        return chosen.empty() ? std::filesystem::path() : chosen.front();
    }
    BROWSEINFOW ask{};
    ask.hwndOwner = owner;
    ask.lpszTitle = title.c_str();
    ask.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    const LPITEMIDLIST item = SHBrowseForFolderW(&ask);
    if (item == nullptr) return {};
    wchar_t path[MAX_PATH] = {};
    const BOOL got = SHGetPathFromIDListW(item, path);
    CoTaskMemFree(item);
    return got ? std::filesystem::path(path) : std::filesystem::path();
}

}  // namespace cb::app::window
