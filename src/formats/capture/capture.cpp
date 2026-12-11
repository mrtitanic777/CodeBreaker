#include "formats/capture/capture.hpp"

#include <format>

#include "core/error.hpp"

#ifdef _WIN32

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/bytes_read.hpp"
#include "core/fs.hpp"

// clang-format off
#include <windows.h>
#include <psapi.h>
// clang-format on

namespace cb::formats::capture {

namespace {

constexpr const char* kReader = "capture";

struct Handle {
    HANDLE h = nullptr;
    ~Handle() { if (h) CloseHandle(h); }
    Handle() = default;
    explicit Handle(HANDLE x) : h(x) {}
    Handle(Handle&& o) noexcept : h(o.h) { o.h = nullptr; }
    Handle& operator=(Handle&& o) noexcept { if (this != &o) { if (h) CloseHandle(h); h = o.h; o.h = nullptr; } return *this; }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return h != nullptr; }
};

std::wstring widen(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::wstring quote(const std::wstring& s) {
    if (!s.empty() && s.find_first_of(L" \t\"") == std::wstring::npos) return s;
    std::wstring r = L"\"";
    std::size_t bs = 0;
    for (wchar_t c : s) {
        if (c == L'\\') { ++bs; continue; }
        if (c == L'"') { r.append(bs * 2 + 1, L'\\'); r += L'"'; }
        else { r.append(bs, L'\\'); r += c; }
        bs = 0;
    }
    r.append(bs * 2, L'\\');
    return r + L'"';
}

Bytes read_remote(HANDLE proc, std::uint64_t addr, std::size_t len) {
    Bytes buf(len);
    SIZE_T got = 0;
    if (!ReadProcessMemory(proc, reinterpret_cast<LPCVOID>(addr), buf.data(), len, &got)) return {};
    buf.resize(got);
    return buf;
}

std::wstring lower(std::wstring s) { for (wchar_t& c : s) c = wchar_t(::towlower(c)); return s; }

// The executable's own file name (lower-cased, no path), to tell its module from the DLLs. From the launched path, or the
// running process when attaching.
std::wstring exe_leaf(HANDLE proc, const std::filesystem::path& launched) {
    if (!launched.empty()) return lower(launched.filename().wstring());
    wchar_t buf[1024];
    DWORD n = 1024;
    if (QueryFullProcessImageNameW(proc, 0, buf, &n)) return lower(std::filesystem::path(std::wstring(buf, n)).filename().wstring());
    return {};
}

// The main module's base and SizeOfImage: the loaded module whose file name is the executable's (NOT the first enumerated —
// for a 32-bit (WOW64) target enumerated from a 64-bit tool, module 0 is a system DLL). Retries while the loader maps it
// (right after a suspended launch it may not be enumerable yet). Returns {0,0} if it never appears.
std::pair<std::uint64_t, std::uint32_t> main_module(HANDLE proc, const std::wstring& leaf, unsigned deadline_ms) {
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        std::vector<HMODULE> mods(1024);
        DWORD need = 0;
        if (EnumProcessModulesEx(proc, mods.data(), DWORD(mods.size() * sizeof(HMODULE)), &need, LIST_MODULES_ALL)) {
            const std::size_t count = std::min<std::size_t>(mods.size(), need / sizeof(HMODULE));
            for (std::size_t i = 0; i < count; ++i) {
                wchar_t name[1024];
                if (GetModuleFileNameExW(proc, mods[i], name, 1024) == 0) continue;
                if (!leaf.empty() && lower(std::filesystem::path(name).filename().wstring()) != leaf) continue;
                MODULEINFO mi = {};
                if (GetModuleInformation(proc, mods[i], &mi, sizeof mi))
                    return {reinterpret_cast<std::uint64_t>(mi.lpBaseOfDll), mi.SizeOfImage};
            }
        }
        if (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() >= deadline_ms)
            return {0, 0};
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

// What a resolved pointer points at: the module and either the exported name or the ordinal.
struct Resolved { std::string dll, name; std::uint16_t ordinal = 0; bool by_ordinal = false; };

// Map every exported address of one module (absolute VA -> symbol). Reads the module's export directory out of the process.
void map_module_exports(HANDLE proc, std::uint64_t modbase, const std::string& dll, std::unordered_map<std::uint64_t, Resolved>& map) {
    const Bytes head = read_remote(proc, modbase, 0x1000);
    if (head.size() < 0x40 || head[0] != 'M' || head[1] != 'Z') return;
    const std::uint32_t pe = cb::endian::le32(head, 0x3C);
    if (pe + 24 + 2 > head.size()) return;
    const std::uint32_t opt = pe + 24;
    const bool is_plus = cb::endian::le16(head, opt) == 0x20b;
    const std::uint32_t dd = opt + (is_plus ? 112 : 96);
    if (dd + 8 > head.size()) return;
    const std::uint32_t exp_rva = cb::endian::le32(head, dd), exp_size = cb::endian::le32(head, dd + 4);
    if (exp_rva == 0 || exp_size < 40) return;
    const Bytes e = read_remote(proc, modbase + exp_rva, exp_size);
    if (e.size() < 40) return;
    const std::uint32_t ord_base = cb::endian::le32(e, 16), n_funcs = cb::endian::le32(e, 20), n_names = cb::endian::le32(e, 24);
    const std::uint32_t funcs = cb::endian::le32(e, 28), names = cb::endian::le32(e, 32), ords = cb::endian::le32(e, 36);
    // Read `len` bytes at a module rva, from the export block when it falls inside, else from the process.
    const auto at = [&](std::uint32_t rva, std::size_t len) -> Bytes {
        if (rva >= exp_rva && std::uint64_t(rva) + len <= std::uint64_t(exp_rva) + e.size())
            return Bytes(e.begin() + (rva - exp_rva), e.begin() + (rva - exp_rva) + len);
        return read_remote(proc, modbase + rva, len);
    };
    const auto cstr = [&](std::uint32_t rva) -> std::string {
        const Bytes b = at(rva, 256);
        const auto z = std::find(b.begin(), b.end(), std::uint8_t{0});
        return std::string(b.begin(), z);
    };
    std::unordered_map<std::uint32_t, std::string> name_of_index;
    for (std::uint32_t i = 0; i < n_names && i < 0x10000; ++i) {
        const Bytes nr = at(names + i * 4, 4), orr = at(ords + i * 2, 2);
        if (nr.size() < 4 || orr.size() < 2) continue;
        name_of_index[cb::endian::le16(orr, 0)] = cstr(cb::endian::le32(nr, 0));
    }
    for (std::uint32_t i = 0; i < n_funcs && i < 0x10000; ++i) {
        const Bytes fr = at(funcs + i * 4, 4);
        if (fr.size() < 4) continue;
        const std::uint32_t func_rva = cb::endian::le32(fr, 0);
        if (func_rva == 0) continue;
        if (func_rva >= exp_rva && func_rva < exp_rva + exp_size) continue;   // a forwarder string, not code in this module
        Resolved r; r.dll = dll;
        if (auto it = name_of_index.find(i); it != name_of_index.end()) r.name = it->second;
        else { r.ordinal = std::uint16_t(ord_base + i); r.by_ordinal = true; }
        map.emplace(modbase + func_rva, std::move(r));
    }
}

// Build the whole-process export map (every loaded module).
std::unordered_map<std::uint64_t, Resolved> process_exports(HANDLE proc) {
    std::unordered_map<std::uint64_t, Resolved> map;
    std::vector<HMODULE> mods(2048);
    DWORD need = 0;
    if (!EnumProcessModulesEx(proc, mods.data(), DWORD(mods.size() * sizeof(HMODULE)), &need, LIST_MODULES_ALL)) return map;
    const std::size_t count = std::min<std::size_t>(mods.size(), need / sizeof(HMODULE));
    for (std::size_t i = 0; i < count; ++i) {
        wchar_t name[1024];
        if (GetModuleFileNameExW(proc, mods[i], name, 1024) == 0) continue;
        MODULEINFO mi = {};
        if (!GetModuleInformation(proc, mods[i], &mi, sizeof mi)) continue;
        map_module_exports(proc, reinterpret_cast<std::uint64_t>(mi.lpBaseOfDll),
                           narrow(std::filesystem::path(name).filename().wstring()), map);
    }
    return map;
}

// Resolve the dumped image's IAT slots back to symbols. First the surviving import descriptors' FirstThunk arrays; if none
// resolve, scan the image for runs of resolvable pointers. `flat` is the module in virtual layout (index == rva).
std::vector<ImportThunk> resolve_imports(const Bytes& flat, const std::unordered_map<std::uint64_t, Resolved>& map) {
    std::vector<ImportThunk> out;
    if (flat.size() < 0x40 || flat[0] != 'M' || flat[1] != 'Z') return out;
    const std::uint32_t pe = cb::endian::le32(flat, 0x3C);
    if (std::uint64_t(pe) + 24 + 2 > flat.size()) return out;
    const std::uint32_t opt = pe + 24;
    const bool is_plus = cb::endian::le16(flat, opt) == 0x20b;
    const std::uint32_t width = is_plus ? 8 : 4;
    const auto slot = [&](std::uint32_t rva) -> std::uint64_t {
        return width == 4 ? cb::endian::le32(flat, rva) : cb::endian::le64(flat, rva);
    };
    const std::uint32_t dd = opt + (is_plus ? 112 : 96);
    if (dd + 16 <= flat.size()) {
        const std::uint32_t imp_rva = cb::endian::le32(flat, dd + 8);     // IMAGE_DIRECTORY_ENTRY_IMPORT
        for (std::uint32_t d = imp_rva; imp_rva && d + 20 <= flat.size(); d += 20) {
            const std::uint32_t first = cb::endian::le32(flat, d + 16);
            const std::uint32_t orig = cb::endian::le32(flat, d);
            if (first == 0 && orig == 0) break;                           // the terminator descriptor
            if (first == 0) continue;
            for (std::uint32_t j = 0; std::uint64_t(first) + (j + 1) * width <= flat.size(); ++j) {
                const std::uint64_t v = slot(first + j * width);
                if (v == 0) break;
                if (auto it = map.find(v); it != map.end())
                    out.push_back({first + j * width, it->second.dll, it->second.name, it->second.ordinal, it->second.by_ordinal});
            }
        }
    }
    if (!out.empty()) return out;

    // Fallback: scan for IAT-like runs (>= 3 consecutive resolvable pointers).
    std::vector<ImportThunk> run;
    const auto flush = [&] { if (run.size() >= 3) out.insert(out.end(), run.begin(), run.end()); run.clear(); };
    for (std::uint64_t rva = 0; rva + width <= flat.size() && out.size() < 0x8000; rva += width) {
        const std::uint64_t v = slot(std::uint32_t(rva));
        auto it = v ? map.find(v) : map.end();
        if (it != map.end()) run.push_back({std::uint32_t(rva), it->second.dll, it->second.name, it->second.ordinal, it->second.by_ordinal});
        else flush();
    }
    flush();
    return out;
}

std::uint32_t entry_rva_of(HANDLE proc, std::uint64_t base) {
    const Bytes head = read_remote(proc, base, 0x1000);
    if (head.size() < 0x40 || head[0] != 'M' || head[1] != 'Z') return 0x1000;
    const std::uint32_t pe = cb::endian::le32(head, 0x3C);
    if (pe + 24 > head.size()) return 0x1000;
    const std::uint32_t opt = pe + 24;
    if (opt + 20 > head.size()) return 0x1000;
    return cb::endian::le32(head, opt + 16);
}

}  // namespace

CaptureResult capture(const CaptureOptions& o) {
    CaptureResult result;

    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &li, sizeof li);
    }

    Handle proc, thread;
    if (o.pid) {
        proc = Handle(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, *o.pid));
        if (!proc) throw IoError(o.program, int(GetLastError()), "cannot open process " + std::to_string(*o.pid));
    } else {
        std::wstring cmd = quote(widen(fs::to_text(o.program)));
        for (const std::string& a : o.args) { cmd += L' '; cmd += quote(widen(a)); }
        STARTUPINFOW si = {}; si.cb = sizeof si;
        PROCESS_INFORMATION pi = {};
        std::wstring mutable_cmd = cmd;
        if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi))
            throw IoError(o.program, int(GetLastError()), "cannot launch program");
        proc = Handle(pi.hProcess);
        thread = Handle(pi.hThread);
        if (job) AssignProcessToJobObject(job.h, proc.h);
        ResumeThread(thread.h);
    }

    const std::wstring leaf = exe_leaf(proc.h, o.program);
    const auto [base, size] = main_module(proc.h, leaf, std::min<unsigned>(o.wait_ms, 5000));
    if (base == 0) throw FormatError(kReader, 0, "the program's main module never appeared in memory");

    // The on-disk bytes of the watched window, to tell a decrypted image from an unchanged one (only when we launched it).
    const std::uint32_t watch_rva = entry_rva_of(proc.h, base);
    constexpr std::size_t kWatch = 0x400;
    Bytes disk;
    if (!o.pid) {
        try {
            const Bytes f = fs::read_file(o.program);
            // Map the entry rva to a file offset through the section table (best effort; falls back to raw rva).
            if (f.size() >= 0x40 && f[0] == 'M' && f[1] == 'Z') {
                const std::uint32_t pe = cb::endian::le32(f, 0x3C);
                if (pe + 24 < f.size()) {
                    const std::uint16_t nsec = cb::endian::le16(f, pe + 6);
                    const std::uint16_t optsz = cb::endian::le16(f, pe + 20);
                    const std::uint32_t sect = pe + 24 + optsz;
                    for (std::uint16_t i = 0; i < nsec; ++i) {
                        const std::uint32_t s = sect + 40u * i;
                        if (s + 40 > f.size()) break;
                        const std::uint32_t va = cb::endian::le32(f, s + 12), vsz = cb::endian::le32(f, s + 8);
                        const std::uint32_t raw = cb::endian::le32(f, s + 20);
                        if (watch_rva >= va && watch_rva < va + vsz) {
                            const std::uint32_t off = raw + (watch_rva - va);
                            if (off + kWatch <= f.size()) disk.assign(f.begin() + off, f.begin() + off + kWatch);
                            break;
                        }
                    }
                }
            }
        } catch (const std::exception&) {
        }
        result.known_disk = !disk.empty();
    }

    // Wait for the watched code window to decrypt (differ from disk) and settle (stop changing).
    Bytes prev = read_remote(proc.h, base + watch_rva, kWatch);
    unsigned stable = 0;
    bool exited = false;
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(o.poll_ms));
        if (WaitForSingleObject(proc.h, 0) == WAIT_OBJECT_0) { exited = true; break; }   // the program ended on its own (a disc/driver check that failed, a crash)
        const Bytes now = read_remote(proc.h, base + watch_rva, kWatch);
        if (!now.empty() && now == prev) ++stable; else stable = 0;
        if (result.known_disk && !now.empty() && now != disk) result.changed = true;
        prev = now;
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        if (stable >= o.settle_polls && (!result.known_disk || result.changed)) { result.settled = true; break; }
        if (elapsed >= o.wait_ms) break;
    }
    result.exited = exited;

    // Read the whole module back out, region by region, at its RVAs.
    result.image.image_base = base;
    std::uint64_t addr = base;
    const std::uint64_t end = base + size;
    while (addr < end) {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQueryEx(proc.h, reinterpret_cast<LPCVOID>(addr), &mbi, sizeof mbi) == 0) break;
        const std::uint64_t region_end = reinterpret_cast<std::uint64_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && (mbi.Protect & PAGE_GUARD) == 0 && mbi.Protect != PAGE_NOACCESS) {
            const std::size_t len = std::size_t(std::min(region_end, end) - addr);
            Bytes b = read_remote(proc.h, addr, len);
            if (!b.empty()) result.image.regions.push_back({std::uint32_t(addr - base), std::move(b)});
        }
        addr = region_end <= addr ? addr + 0x1000 : region_end;
    }

    // Resolve the IAT back to symbols while the process (and the modules it imports) are still live.
    if (!result.image.regions.empty()) {
        try {
            const Bytes flat = build_virtual_image(result.image);
            result.image.imports = resolve_imports(flat, process_exports(proc.h));
        } catch (const std::exception&) {   // a damaged header page: leave imports unresolved rather than fail the capture
        }
    }

    if (thread) TerminateProcess(proc.h, 0);

    result.note = std::format("base {:#x}, {} bytes mapped, {} region(s) read, {} import(s) resolved; {}{}", base, size,
                             result.image.regions.size(), result.image.imports.size(),
                             result.exited ? "the program exited on its own before it settled (a failed disc/driver check, or a crash)" :
                             result.settled ? "settled" : "wait timed out before it settled",
                             result.known_disk ? (result.changed ? ", image decrypted in memory (differs from disk)" : ", image never differed from disk (maybe not protected)") : "");
    return result;
}

}  // namespace cb::formats::capture

#else   // not Windows

namespace cb::formats::capture {

CaptureResult capture(const CaptureOptions&) {
    throw UnsupportedError("capture", 0, "runtime image capture needs Windows (it launches and reads the target process)");
}

}  // namespace cb::formats::capture

#endif
