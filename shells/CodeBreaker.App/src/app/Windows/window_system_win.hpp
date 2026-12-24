// app/Windows/window_system_win.hpp -- what the window asks of Windows that not every Windows has: the newer function where it is, and
// what stood in its place before it where it is not (Windows XP to 8.1).
#pragma once

#include <windows.h>

#include <filesystem>
#include <string>
#include <vector>

namespace cb::app::window {

// Dots per inch of the system and of a window's monitor (before Windows 10 1607: one for the whole desktop).
UINT system_dpi();
UINT window_dpi(HWND window);
// GetSystemMetrics at that many dots per inch.
int system_metric(int index, UINT dpi);
// Each monitor its own scale (Windows 10 1703), else one for the system (Vista).
void use_monitor_dpi();

// The desktop window manager: false where there is none (before Vista) or it has no such attribute.
bool set_window_attribute(HWND window, DWORD attribute, const void* value, DWORD size);
bool extend_frame(HWND window);   // the whole window is glass
// Whether windows are composed on the desktop: without it Windows paints a window's frame into the window itself.
bool desktop_composed();

// A value of HKEY_CURRENT_USER: how many bytes were read, 0 when it is not there or of another type.
DWORD read_user_value(const std::wstring& key, const wchar_t* name, DWORD type, void* out, DWORD size);

// The system's pickers; nothing when the person cancels.
struct FileKind {
    std::wstring name, patterns;   // "Disc images", "*.iso;*.img"
};
std::vector<std::filesystem::path> choose_files(HWND owner, const std::wstring& title, const std::vector<FileKind>& kinds, bool several);
std::filesystem::path choose_folder(HWND owner, const std::wstring& title);

}  // namespace cb::app::window
