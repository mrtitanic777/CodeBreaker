// decompile/windows_records.cpp -- see windows_records.hpp.
#include "decompile/windows_records.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <utility>

#include "core/text.hpp"

namespace cb::decompile::windows_records {

namespace {

// Name, then the fields in their order: `left` is four bytes, `bmPlanes:2` two; `-32`: so many bytes no field names.
constexpr std::array<std::string_view, 23> kRecords = {
    "RECT left top right bottom",
    "POINT x y",
    "SIZE cx cy",
    "MSG hwnd message wParam lParam time pt_x pt_y",
    "PAINTSTRUCT hdc fErase rcPaint_left rcPaint_top rcPaint_right rcPaint_bottom fRestore fIncUpdate -32",
    "TEXTMETRICA tmHeight tmAscent tmDescent tmInternalLeading tmExternalLeading tmAveCharWidth tmMaxCharWidth tmWeight tmOverhang "
    "tmDigitizedAspectX tmDigitizedAspectY tmFirstChar:1 tmLastChar:1 tmDefaultChar:1 tmBreakChar:1 tmItalic:1 tmUnderlined:1 tmStruckOut:1 "
    "tmPitchAndFamily:1 tmCharSet:1 -3",
    "BITMAP bmType bmWidth bmHeight bmWidthBytes bmPlanes:2 bmBitsPixel:2 bmBits",
    "LOGFONTA lfHeight lfWidth lfEscapement lfOrientation lfWeight lfItalic:1 lfUnderline:1 lfStrikeOut:1 lfCharSet:1 lfOutPrecision:1 "
    "lfClipPrecision:1 lfQuality:1 lfPitchAndFamily:1 -32",
    "LOGPEN lopnStyle lopnWidth_x lopnWidth_y lopnColor",
    "LOGBRUSH lbStyle lbColor lbHatch",
    "WNDCLASSA style lpfnWndProc cbClsExtra cbWndExtra hInstance hIcon hCursor hbrBackground lpszMenuName lpszClassName",
    "WINDOWPLACEMENT length flags showCmd ptMinPosition_x ptMinPosition_y ptMaxPosition_x ptMaxPosition_y rcNormalPosition_left "
    "rcNormalPosition_top rcNormalPosition_right rcNormalPosition_bottom",
    "FILETIME dwLowDateTime dwHighDateTime",
    "SYSTEMTIME wYear:2 wMonth:2 wDayOfWeek:2 wDay:2 wHour:2 wMinute:2 wSecond:2 wMilliseconds:2",
    "STARTUPINFOA cb lpReserved lpDesktop lpTitle dwX dwY dwXSize dwYSize dwXCountChars dwYCountChars dwFillAttribute dwFlags wShowWindow:2 "
    "cbReserved2:2 lpReserved2 hStdInput hStdOutput hStdError",
    "PROCESS_INFORMATION hProcess hThread dwProcessId dwThreadId",
    "CRITICAL_SECTION DebugInfo LockCount RecursionCount OwningThread LockSemaphore Reserved",
    "SYSTEM_INFO dwOemId dwPageSize lpMinimumApplicationAddress lpMaximumApplicationAddress dwActiveProcessorMask dwNumberOfProcessors "
    "dwProcessorType dwAllocationGranularity wProcessorLevel:2 wProcessorRevision:2",
    "OSVERSIONINFOA dwOSVersionInfoSize dwMajorVersion dwMinorVersion dwBuildNumber dwPlatformId -128",
    "MEMORYSTATUS dwLength dwMemoryLoad dwTotalPhys dwAvailPhys dwTotalPageFile dwAvailPageFile dwTotalVirtual dwAvailVirtual",
    "WIN32_FIND_DATAA dwFileAttributes ftCreationTime_low ftCreationTime_high ftLastAccessTime_low ftLastAccessTime_high ftLastWriteTime_low "
    "ftLastWriteTime_high nFileSizeHigh nFileSizeLow dwReserved0 dwReserved1 -276",
    "SECURITY_ATTRIBUTES nLength lpSecurityDescriptor bInheritHandle",
    "OVERLAPPED Internal InternalHigh Offset OffsetHigh hEvent",
};

using Records = std::map<std::string, Record, std::less<>>;

const Records& records() {
    static const Records all = [] {
        constexpr std::uint32_t kWord = 4;
        Records out;
        for (const std::string_view line : kRecords) {
            Record r;
            for (const std::string_view word : text::split(line, ' ')) {
                if (r.name.empty()) {
                    r.name = word;
                } else if (word.starts_with('-')) {
                    r.size += text::parse_int<std::uint32_t>(word.substr(1)).value_or(0);
                } else {
                    const std::size_t colon = word.find(':');
                    const std::uint32_t size =
                        colon == std::string_view::npos ? kWord : text::parse_int<std::uint32_t>(word.substr(colon + 1)).value_or(kWord);
                    r.fields.push_back({std::string(word.substr(0, colon)), r.size, size});
                    r.size += size;
                }
            }
            std::string name = r.name;
            out.emplace(std::move(name), std::move(r));
        }
        return out;
    }();
    return all;
}

}  // namespace

const Field* Record::at(std::uint32_t offset, std::uint32_t bytes) const {
    const auto it = std::ranges::find_if(fields, [&](const Field& f) { return f.offset == offset && f.size == bytes; });
    return it == fields.end() ? nullptr : &*it;
}

const Record* named(std::string_view name) {
    const auto it = records().find(name);
    return it == records().end() ? nullptr : &it->second;
}

const Record* pointed_to(std::string_view type) {
    constexpr std::array<std::string_view, 8> kNoName = {"", "const", "CONST", "FAR", "far", "struct", "IN", "OUT"};
    std::string spaced(type);
    const auto stars = std::ranges::count(spaced, '*');
    std::ranges::replace(spaced, '*', ' ');
    std::string name;
    for (const std::string_view word : text::split(spaced, ' '))
        if (std::ranges::find(kNoName, word) == kNoName.end()) name = word;
    if (name.starts_with("_")) name.erase(0, 1);
    if (name.starts_with("tag")) name.erase(0, 3);
    if (stars == 1) {
        if (const Record* r = named(name)) return r;
        return named(name + "A");
    }
    if (stars != 0) return nullptr;
    for (const std::string_view prefix : {"LPC", "LP", "PC", "NP", "P"})
        if (name.starts_with(prefix))
            if (const Record* r = named(std::string_view(name).substr(prefix.size()))) return r;
    return nullptr;
}

const Record* given(std::string_view function, std::size_t index, std::string_view type,
                    const std::function<std::optional<std::int64_t>(std::size_t)>& number) {
    if (function == "GetObjectA" && index == 2) {
        const std::optional<std::int64_t> size = number(1);
        for (const std::string_view name : {"BITMAP", "LOGFONTA", "LOGPEN", "LOGBRUSH"})
            if (const Record* r = named(name); size && r->size == *size) return r;
        return nullptr;
    }
    const Record* r = pointed_to(type);
    if (r == nullptr || r->name != "POINT") return r;
    if (function.starts_with("Poly")) return nullptr;
    if (function == "LPtoDP" || function == "DPtoLP" || function == "MapWindowPoints") {   // (so many points: two are a rectangle)
        const std::optional<std::int64_t> count = number(index + 1);
        return count == 1 ? r : count == 2 ? named("RECT") : nullptr;
    }
    return r;
}

}  // namespace cb::decompile::windows_records
