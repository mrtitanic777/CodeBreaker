// flame.cpp -- what a run of CodeBreaker costs, from outside: processor, memory, disk and graphics card, of the program and every program it starts.
//
//     flame.exe -out run.json [-title TEXT] [-heap FOLDER] [-seconds N] [-every MS] program.exe arguments...
//
// Every few milliseconds each thread is stopped for as long as it takes to copy its stack, and the processor cycles it used since the last look are
// put to that stack. The same look shares its real time among the threads that were running: the "time" graph, which shows what the other cores
// waited for. With -heap, the programs are the copies flame.cmd links, which note who holds the memory (heap_note.hpp).
// Names come from the .map beside each module, which has the functions of anonymous namespaces too; a system library's from its exports.
// The program runs in a job, which says which processes are its own.
#include <windows.h>
#include <dbghelp.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <timeapi.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "heap_note.hpp"

namespace {

using std::string;
using u64 = std::uint64_t;

// ---- modules and names ------------------------------------------------------------------------------------------------------------------------

struct Symbol {
    std::uint32_t rva;
    string name;
};

struct Image {
    string path, file;
    char* local = nullptr;               // the file as Windows would map it, in this process
    std::uint32_t size = 0, pdata_count = 0;
    bool wide = false;                   // 64 bits
    RUNTIME_FUNCTION* pdata = nullptr;
    std::vector<Symbol> symbols;
    bool has_map = false;

    const RUNTIME_FUNCTION* function_at(std::uint32_t rva) const {
        const RUNTIME_FUNCTION* const end = pdata + pdata_count;
        const RUNTIME_FUNCTION* at = std::upper_bound<const RUNTIME_FUNCTION*>(pdata, end, rva, [](std::uint32_t r, const RUNTIME_FUNCTION& f) { return r < f.BeginAddress; });
        if (at == pdata) return nullptr;
        --at;
        return rva < at->EndAddress ? at : nullptr;
    }
};

string undecorated(const string& name) {
    if (name.empty() || name[0] != '?') return name;
    char out[4096];
    const DWORD n = UnDecorateSymbolName(name.c_str(), out, sizeof out, UNDNAME_NAME_ONLY);
    return n != 0 ? string(out, n) : name;
}

// `std::vector<cb::Fact,std::allocator<cb::Fact> >::_Emplace` -> `std::vector::_Emplace`
string short_name(const string& name) {
    string out;
    int depth = 0;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (depth == 0 && name.compare(i, 8, "operator") == 0) {
            std::size_t end = i + 8;
            while (end < name.size() && std::string_view("<>=-!()[]+*/&|^%~ ").find(name[end]) != std::string_view::npos && end < i + 12) ++end;
            out += name.substr(i, end - i);
            i = end - 1;
        } else if (c == '<' && !(i + 7 < name.size() && name.compare(i, 7, "<lambda") == 0)) ++depth;
        else if (c == '<') {
            if (depth == 0) out += "lambda";
            const std::size_t end = name.find('>', i);
            i = end == string::npos ? name.size() : end;
        } else if (c == '>') depth = std::max(0, depth - 1);
        else if (depth == 0) out += c;
    }
    for (const char* noise : {"`anonymous namespace'::", "`anonymous-namespace'::"})
        for (std::size_t at; (at = out.find(noise)) != string::npos;) out.erase(at, std::strlen(noise));
    if (out.rfind("??@", 0) == 0) out = "(a name too long to print)";
    if (out.size() > 110) out = out.substr(0, 107) + "...";
    return out;
}

std::unordered_map<string, std::unique_ptr<Image>> images;

Image* image_of(const string& path) {
    auto& slot = images[path];
    if (slot) return slot.get();
    slot = std::make_unique<Image>();
    Image& m = *slot;
    m.path = path;
    m.file = std::filesystem::path(path).filename().string();
    const HANDLE file = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return &m;
    const HANDLE map = CreateFileMappingA(file, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
    CloseHandle(file);
    if (map == nullptr) return &m;
    m.local = static_cast<char*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0));
    CloseHandle(map);
    if (m.local == nullptr) return &m;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(m.local + reinterpret_cast<const IMAGE_DOS_HEADER*>(m.local)->e_lfanew);
    m.wide = nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    m.size = nt->OptionalHeader.SizeOfImage;
    if (!m.wide) return &m;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    m.pdata = reinterpret_cast<RUNTIME_FUNCTION*>(m.local + dir.VirtualAddress);
    m.pdata_count = dir.VirtualAddress != 0 ? dir.Size / sizeof(RUNTIME_FUNCTION) : 0;
    std::ifstream text(std::filesystem::path(path).replace_extension(std::filesystem::path(path).extension().string() + ".map"));
    if (text) {   // ` 0001:00000000       ?name@@YAXXZ   0000000140001000 f   lib:obj`
        const u64 preferred = nt->OptionalHeader.ImageBase;
        u64 written = 0;
        string line;
        while (std::getline(text, line)) {
            if (const auto at = line.find("Preferred load address is "); at != string::npos) written = std::strtoull(line.c_str() + at + 26, nullptr, 16);
            if (line.size() < 22 || line[0] != ' ' || line[5] != ':') continue;
            std::istringstream in(line);
            string place, name, address;
            in >> place >> name >> address;
            if (address.size() != 16) continue;
            const u64 va = std::strtoull(address.c_str(), nullptr, 16), base = written != 0 ? written : preferred;
            if (va > base && va < base + m.size && name[0] != '$' && name.rfind("__real@", 0) != 0 && name.rfind("__catch$", 0) != 0) m.symbols.push_back({static_cast<std::uint32_t>(va - base), name});
        }
        m.has_map = !m.symbols.empty();
    }
    if (const auto pdb = std::filesystem::path(path).replace_extension(".pdb"); !m.has_map && std::filesystem::exists(pdb)) {   // (a module built elsewhere)
        static const bool ready = [] { SymSetOptions(SYMOPT_UNDNAME | SYMOPT_NO_PROMPTS); return SymInitialize(GetCurrentProcess(), nullptr, FALSE) != FALSE; }();
        static u64 next = 0x10000000;
        const u64 base = next;
        next += (m.size + 0xFFFFFull) & ~0xFFFFull;
        if (ready && SymLoadModuleEx(GetCurrentProcess(), nullptr, path.c_str(), nullptr, base, m.size, nullptr, 0) != 0) {
            struct Into { Image* image; u64 base; } into{&m, base};
            SymEnumSymbols(GetCurrentProcess(), base, "*", [](PSYMBOL_INFO s, ULONG, PVOID to) -> BOOL {
                const auto& in = *static_cast<Into*>(to);
                if (s->Address > in.base && s->Address < in.base + in.image->size) in.image->symbols.push_back({static_cast<std::uint32_t>(s->Address - in.base), s->Name});
                return TRUE;
            }, &into);
        }
        m.has_map = !m.symbols.empty();
    }
    if (!m.has_map && nt->OptionalHeader.DataDirectory[0].VirtualAddress != 0) {
        const auto* e = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(m.local + nt->OptionalHeader.DataDirectory[0].VirtualAddress);
        const auto* names = reinterpret_cast<const std::uint32_t*>(m.local + e->AddressOfNames);
        const auto* numbers = reinterpret_cast<const std::uint16_t*>(m.local + e->AddressOfNameOrdinals);
        const auto* places = reinterpret_cast<const std::uint32_t*>(m.local + e->AddressOfFunctions);
        for (std::uint32_t i = 0; i < e->NumberOfNames; ++i) m.symbols.push_back({places[numbers[i]], m.local + names[i]});
    }
    std::stable_sort(m.symbols.begin(), m.symbols.end(), [](const Symbol& a, const Symbol& b) { return a.rva < b.rva; });
    return &m;
}

struct Loaded {
    u64 base = 0;
    Image* image = nullptr;
};
using Modules = std::map<u64, Loaded>;    // by base

const Loaded* module_at(const Modules& all, u64 address) {
    auto it = all.upper_bound(address);
    if (it == all.begin()) return nullptr;
    --it;
    return address < it->second.base + it->second.image->size ? &it->second : nullptr;
}

std::unordered_map<u64, string> named;    // (image pointer and rva)

const string& name_of(const Loaded& in, u64 address) {
    const auto rva = static_cast<std::uint32_t>(address - in.base);
    string& name = named[reinterpret_cast<u64>(in.image) << 20 ^ rva];
    if (!name.empty()) return name;
    const Image& m = *in.image;
    const string stem = m.file.substr(0, m.file.rfind('.'));
    const RUNTIME_FUNCTION* f = m.function_at(rva);
    // (a part of a function that was laid elsewhere is chained to the function)
    while (f != nullptr) {
        const auto* info = reinterpret_cast<const std::uint8_t*>(m.local + f->UnwindData);
        if ((info[0] >> 3 & UNW_FLAG_CHAININFO) == 0) break;
        f = reinterpret_cast<const RUNTIME_FUNCTION*>(info + 4 + (info[2] + 1 & ~1) * 2);
    }
    const std::uint32_t begin = f != nullptr ? f->BeginAddress : rva;
    auto it = std::upper_bound(m.symbols.begin(), m.symbols.end(), begin, [](std::uint32_t r, const Symbol& s) { return r < s.rva; });
    if (it == m.symbols.begin()) return name = "inside " + m.file;
    --it;
    const bool windows = m.path.size() > 11 && _strnicmp(m.path.c_str() + 1, ":\\Windows\\", 10) == 0;
    if (!m.has_map && !windows) return name = "inside " + m.file;
    if (!m.has_map) return name = "[Windows] " + stem + "!" + (f == nullptr || it->rva == begin ? it->name : it->name + " (near)");
    if (f != nullptr && it->rva != begin) return name = stem + "!unnamed near " + short_name(undecorated(it->name));
    return name = short_name(undecorated(it->name));
}

// ---- the flame tree ---------------------------------------------------------------------------------------------------------------------------

struct Node {
    double value = 0, self = 0;
    std::map<string, std::unique_ptr<Node>> kids;
};

void add(Node& root, const std::vector<string>& path, double weight) {   // path: outermost first
    Node* at = &root;
    at->value += weight;
    for (const string& n : path) {
        auto& kid = at->kids[n];
        if (!kid) kid = std::make_unique<Node>();
        at = kid.get();
        at->value += weight;
    }
    at->self += weight;
}

bool is_std(const string& n) { return n.rfind("std::", 0) == 0 || n.rfind("Concurrency::", 0) == 0; }
bool is_start(const string& n) {
    static const std::set<string> start = {"__scrt_common_main_seh", "invoke_main", "mainCRTStartup", "wmainCRTStartup", "thread_start", "main", "wmain",
                                           "[Windows] KERNEL32!BaseThreadInitThunk", "[Windows] ntdll!RtlUserThreadStart", "__scrt_common_main"};
    return start.count(n) != 0;
}

// The names of a stack (innermost first as given), outermost first: without what starts every thread, one line for a run of the standard
// library's own calls and for a function that calls itself.
std::vector<string> readable(const string& program, const std::vector<string>& innermost) {
    std::vector<string> out = {program};
    for (auto it = innermost.rbegin(); it != innermost.rend(); ++it) {
        if (is_start(*it) || it->rfind("std::_Func_", 0) == 0 || *it == "std::thread::_Invoke") continue;
        if (is_std(*it) && (out.size() == 1 || is_std(out.back()))) continue;
        if (*it == out.back() || (out.size() > 2 && *it == out[out.size() - 2])) continue;   // (f f, and f g f g)
        out.push_back(*it);
    }
    return out;
}

string quoted(const string& s) {
    string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) >= 32) out += c;
    }
    return out + "\"";
}

struct Names {
    std::map<string, int> number;
    std::vector<string> all;
    int of(const string& s) {
        const auto [it, fresh] = number.try_emplace(s, static_cast<int>(all.size()));
        if (fresh) all.push_back(s);
        return it->second;
    }
};

void write_tree(std::ostream& out, const string& name, const Node& n, double least, Names& names) {   // [name, value, self, [kids]]
    char numbers[80];
    std::snprintf(numbers, sizeof numbers, "%.5g,%.5g", n.value, n.self);
    out << '[' << names.of(name) << ',' << numbers;
    std::vector<const std::pair<const string, std::unique_ptr<Node>>*> kids;
    for (const auto& k : n.kids)
        if (k.second->value >= least) kids.push_back(&k);
    std::sort(kids.begin(), kids.end(), [](auto* a, auto* b) { return a->second->value > b->second->value; });
    if (!kids.empty()) {
        out << ",[";
        for (std::size_t i = 0; i < kids.size(); ++i) {
            if (i != 0) out << ',';
            write_tree(out, kids[i]->first, *kids[i]->second, least, names);
        }
        out << ']';
    }
    out << ']';
}

// ---- the processes ----------------------------------------------------------------------------------------------------------------------------

struct Thread {
    HANDLE handle = nullptr;
    u64 cycles = 0, stack_base = 0;
    bool dead = false;
};
struct Process {
    HANDLE handle = nullptr;
    string name;
    bool wide = true;
    Modules modules;
    ULONGLONG listed = 0;
    std::map<DWORD, Thread> threads;
    u64 peak_private = 0;
};

using QueryThread = LONG(NTAPI*)(HANDLE, int, PVOID, ULONG, PULONG);
QueryThread query_thread = nullptr;

void list_modules(Process& p) {
    p.listed = GetTickCount64();
    HMODULE all[1024];
    DWORD bytes = 0;
    if (!EnumProcessModulesEx(p.handle, all, sizeof all, &bytes, LIST_MODULES_ALL)) return;
    for (DWORD i = 0; i < std::min<DWORD>(bytes / sizeof(HMODULE), 1024); ++i) {
        const u64 base = reinterpret_cast<u64>(all[i]);
        if (p.modules.count(base)) continue;
        char path[MAX_PATH];
        if (GetModuleFileNameExA(p.handle, all[i], path, MAX_PATH) == 0) continue;
        p.modules[base] = {base, image_of(path)};
    }
}

struct Walker {
    std::vector<char> stack = std::vector<char>(4 << 20);

    // the thread's return addresses, innermost first. The thread is stopped only while its registers and stack are copied; the walk is done on the
    // copy, with the images mapped here, by Windows' own unwinder: what points into the thread's stack is turned to point into the copy.
    bool copy(Process& p, Thread& t, CONTEXT& c, u64& from, std::size_t& size) {
        c.ContextFlags = CONTEXT_FULL;
        if (!GetThreadContext(t.handle, &c)) return false;
        from = c.Rsp;
        size = t.stack_base > from ? std::min<std::size_t>(t.stack_base - from, stack.size()) : 4096;
        SIZE_T got = 0;
        if (!ReadProcessMemory(p.handle, reinterpret_cast<void*>(from), stack.data(), size, &got)) return false;
        size = got;
        return true;
    }

    void walk(const Process& p, CONTEXT& c, u64 from, std::size_t size, std::vector<u64>& out) {
        const u64 here = reinterpret_cast<u64>(stack.data());
        const auto turn = [&](DWORD64& r) { if (r >= from && r < from + size) r = r - from + here; };
        const auto inside = [&](u64 r) { return r >= here && r + 8 <= here + size; };
        turn(c.Rsp);
        for (int depth = 0; depth < 600 && c.Rip != 0; ++depth) {
            out.push_back(c.Rip);
            if (!inside(c.Rsp)) return;
            const Loaded* m = module_at(p.modules, c.Rip);
            if (m == nullptr || m->image->local == nullptr) {
                // (code made while the program runs, which has no unwind table: the next address on the stack that is after a call in a function of a module)
                u64 at = c.Rsp;
                for (; inside(at); at += 8) {
                    const u64 word = *reinterpret_cast<const u64*>(at);
                    const Loaded* k = module_at(p.modules, word);
                    if (k == nullptr || k->image->local == nullptr) continue;
                    const auto rva = static_cast<std::uint32_t>(word - k->base);
                    if (rva < 8 || k->image->function_at(rva) == nullptr) continue;
                    const auto* b = reinterpret_cast<const std::uint8_t*>(k->image->local + rva);
                    if (b[-5] == 0xE8 || (b[-2] == 0xFF && (b[-1] & 0x38) == 0x10) || (b[-3] == 0xFF && (b[-2] & 0x38) == 0x10) || (b[-6] == 0xFF && (b[-5] & 0x38) == 0x10)) break;
                }
                if (!inside(at)) return;
                c.Rip = *reinterpret_cast<const u64*>(at);
                c.Rsp = at + 8;
                continue;
            }
            const auto rva = static_cast<std::uint32_t>(c.Rip - m->base);
            auto* const f = const_cast<RUNTIME_FUNCTION*>(m->image->function_at(rva));
            if (f == nullptr) {
                c.Rip = *reinterpret_cast<const u64*>(c.Rsp);
                c.Rsp += 8;
                continue;
            }
            for (DWORD64* r : {&c.Rbx, &c.Rbp, &c.Rsi, &c.Rdi, &c.R12, &c.R13, &c.R14, &c.R15}) turn(*r);
            const u64 local = reinterpret_cast<u64>(m->image->local);
            if (!step(local, local + rva, f, c)) return;
            turn(c.Rsp);
        }
    }

    static bool step(u64 base, u64 pc, RUNTIME_FUNCTION* f, CONTEXT& c) {
        __try {
            void* data = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, pc, f, &c, &data, &frame, nullptr);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }
};

u64 of(const FILETIME& f) { return static_cast<u64>(f.dwHighDateTime) << 32 | f.dwLowDateTime; }

struct Moment {
    double at = 0, cores = 0, private_mb = 0, working_mb = 0, read_mb = 0, write_mb = 0, gpu = 0, gpu_mb = 0;
    int processes = 0;
};

// What a process's private memory is, by what it was reserved as: the small blocks' pools (64 GB ranges of addresses), code made while running, and the
// other pieces of a megabyte or more by size; the rest is the heap's small segments.
std::map<string, double> regions_of(HANDLE process) {
    std::map<string, double> out;
    std::map<u64, std::pair<u64, double>> pieces;   // by reservation: its extent, its committed private bytes
    std::set<u64> code;
    MEMORY_BASIC_INFORMATION m{};
    for (u64 at = 0; VirtualQueryEx(process, reinterpret_cast<void*>(at), &m, sizeof m) == sizeof m; at = reinterpret_cast<u64>(m.BaseAddress) + m.RegionSize) {
        if (m.State == MEM_FREE) continue;
        const bool writable = (m.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY)) != 0;
        const double mb = static_cast<double>(m.RegionSize) / 1048576;
        if (m.Type == MEM_IMAGE) { if (m.State == MEM_COMMIT && writable) out["the modules' variables"] += mb; continue; }
        if (m.Type != MEM_PRIVATE) continue;
        const u64 base = reinterpret_cast<u64>(m.AllocationBase);
        pieces[base].first += m.RegionSize;
        if (m.State == MEM_COMMIT) pieces[base].second += mb;
        if (m.State == MEM_COMMIT && (m.Protect & PAGE_EXECUTE_READWRITE) != 0) code.insert(base);
    }
    for (const auto& [base, p] : pieces) {
        if (p.second == 0) continue;
        if (p.first >= u64{60} << 30) out["pool of small blocks"] += p.second;
        else if (code.count(base)) out["the emulator's code buffers"] += p.second;
        else if (p.first >= u64{1} << 20 && p.second > static_cast<double>(p.first) / 1048576 * 0.95) {
            char name[60];
            std::snprintf(name, sizeof name, "pieces of %.0f MB", static_cast<double>(p.first) / 1048576);
            out[name] += p.second;
        } else out["heap segments, stacks and the rest"] += p.second;
    }
    return out;
}

// the graphics card's use by these processes
struct Gpu {
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER engine = nullptr, memory = nullptr;
    std::vector<char> buffer;

    void open() {
        if (PdhOpenQueryA(nullptr, 0, &query) != ERROR_SUCCESS) return;
        PdhAddEnglishCounterA(query, "\\GPU Engine(*)\\Utilization Percentage", 0, &engine);
        PdhAddEnglishCounterA(query, "\\GPU Process Memory(*)\\Dedicated Usage", 0, &memory);
        PdhCollectQueryData(query);
    }
    // the busiest engine's percentage (as Task Manager counts it), or the sum of the bytes
    double read(PDH_HCOUNTER counter, const std::set<DWORD>& mine, bool busiest) {
        if (counter == nullptr) return 0;
        DWORD bytes = 0, count = 0;
        if (PdhGetFormattedCounterArrayA(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA)) return 0;
        buffer.resize(bytes);
        auto* const items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_A*>(buffer.data());
        if (PdhGetFormattedCounterArrayA(counter, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS) return 0;
        std::map<string, double> by_engine;
        double sum = 0;
        for (DWORD i = 0; i < count; ++i) {
            const string name = items[i].szName;
            if (name.rfind("pid_", 0) != 0 || !mine.count(std::strtoul(name.c_str() + 4, nullptr, 10))) continue;
            const std::size_t rest = name.find("_luid");
            by_engine[rest == string::npos ? name : name.substr(rest)] += items[i].FmtValue.doubleValue;
            sum += items[i].FmtValue.doubleValue;
        }
        if (!busiest) return sum;
        double most = 0;
        for (const auto& [n, v] : by_engine) most = std::max(most, v);
        return most;
    }
};

}  // namespace

int main(int argc, char** argv) {
    string out_path, title, heap, command, folder, program;
    unsigned seconds = 0, every = 8;
    int i = 1;
    for (; i + 1 < argc && argv[i][0] == '-'; i += 2) {
        const string o = argv[i];
        if (o == "-out") out_path = argv[i + 1];
        else if (o == "-title") title = argv[i + 1];
        else if (o == "-heap") heap = argv[i + 1];
        else if (o == "-in") folder = argv[i + 1];
        else if (o == "-seconds") seconds = std::strtoul(argv[i + 1], nullptr, 10);
        else if (o == "-every") every = std::max(1ul, std::strtoul(argv[i + 1], nullptr, 10));
        else break;
    }
    if (i >= argc || out_path.empty()) return std::puts("flame -out run.json [-title TEXT] [-heap FOLDER] [-in FOLDER] [-seconds N] [-every MS] program.exe arguments..."), 2;
    program = argv[i];
    for (; i < argc; ++i) command += (command.empty() ? "\"" : " \"") + string(argv[i]) + "\"";
    query_thread = reinterpret_cast<QueryThread>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread")));
    if (!heap.empty()) {
        std::filesystem::create_directories(heap);
        heap = std::filesystem::absolute(heap).string();
        SetEnvironmentVariableA("FLAME_HEAP", heap.c_str());
    }
    LARGE_INTEGER hz{}, q0{};
    QueryPerformanceFrequency(&hz);
    // (a thread's cycles are the processor's fixed clock's)
    QueryPerformanceCounter(&q0);
    const u64 c0 = __rdtsc();
    Sleep(200);
    LARGE_INTEGER q1{};
    QueryPerformanceCounter(&q1);
    const double cycles_per_second = static_cast<double>(__rdtsc() - c0) * static_cast<double>(hz.QuadPart) / static_cast<double>(q1.QuadPart - q0.QuadPart);

    // (the names of the program's own modules are read before it starts, not while its time is taken)
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(program).parent_path()))
        if (std::filesystem::exists(entry.path().string() + ".map") && (entry.path().extension() == ".exe" || entry.path().extension() == ".dll")) image_of(entry.path().string());
    timeBeginPeriod(1);
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    const HANDLE job = CreateJobObjectA(nullptr, nullptr);
    JOBOBJECT_BASIC_LIMIT_INFORMATION limits{};   // (before other sessions' work on a busy computer)
    limits.LimitFlags = JOB_OBJECT_LIMIT_PRIORITY_CLASS;
    limits.PriorityClass = ABOVE_NORMAL_PRIORITY_CLASS;
    SetInformationJobObject(job, JobObjectBasicLimitInformation, &limits, sizeof limits);
    STARTUPINFOA si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | NORMAL_PRIORITY_CLASS, nullptr, folder.empty() ? nullptr : folder.c_str(), &si, &pi))
        return std::printf("cannot start %s\n", command.c_str()), 1;
    AssignProcessToJobObject(job, pi.hProcess);
    std::mutex gpu_lock;
    std::set<DWORD> gpu_mine;
    std::atomic<double> gpu_now{0}, gpu_mb{0};
    std::atomic<bool> gpu_stop{false};
    std::thread watcher([&] {   // (on its own thread: the counters of every program take a tenth of a second to read)
        Gpu gpu;
        gpu.open();
        while (!gpu_stop) {
            Sleep(400);
            std::set<DWORD> mine;
            { const std::lock_guard hold(gpu_lock); mine = gpu_mine; }
            if (gpu.query == nullptr || PdhCollectQueryData(gpu.query) != ERROR_SUCCESS) continue;
            gpu_now = gpu.read(gpu.engine, mine, true);
            gpu_mb = gpu.read(gpu.memory, mine, false) / 1048576;
        }
    });
    QueryPerformanceCounter(&q0);
    ResumeThread(pi.hThread);

    std::map<DWORD, Process> processes;
    std::set<DWORD> gone;
    Walker walker;
    Node cpu, wall;
    std::vector<Moment> moments;
    double last_look = 0, last_list = -1, last_moment = 0, last_gpu = 0, sampled = 0;
    JOBOBJECT_BASIC_AND_IO_ACCOUNTING_INFORMATION before{}, now_job{};
    double peak_private = 0, peak_regions = 0;
    std::map<string, double> regions;      // what the largest process's memory was, near its highest point
    std::size_t looks = 0, stacks = 0;
    std::map<string, double> at_peak;      // each program's memory at the highest point
    const auto seconds_now = [&] {
        LARGE_INTEGER q;
        QueryPerformanceCounter(&q);
        return static_cast<double>(q.QuadPart - q0.QuadPart) / static_cast<double>(hz.QuadPart);
    };
    DWORD first_thread = 0;                // of the program itself: what it waits for when nothing runs
    struct Taken {
        Process* process;
        double cpu;
        std::vector<u64> pc;
    };
    for (;;) {
        const bool ended = WaitForSingleObject(pi.hProcess, every) != WAIT_TIMEOUT;
        const double now = seconds_now();
        if (ended || now - last_list > 0.1) {   // the processes and threads there are now
            last_list = now;
            struct { JOBOBJECT_BASIC_PROCESS_ID_LIST list; ULONG_PTR more[1023]; } ids{};
            QueryInformationJobObject(job, JobObjectBasicProcessIdList, &ids, sizeof ids, nullptr);
            for (DWORD k = 0; k < ids.list.NumberOfProcessIdsInList; ++k) {
                const auto id = static_cast<DWORD>(ids.list.ProcessIdList[k]);
                if (processes.count(id)) continue;
                const HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, id);
                if (h == nullptr) continue;
                Process& p = processes[id];
                p.handle = h;
                char path[MAX_PATH] = "";
                DWORD n = MAX_PATH;
                QueryFullProcessImageNameA(h, 0, path, &n);
                p.name = std::filesystem::path(path).filename().string();
                BOOL thin = FALSE;
                IsWow64Process(h, &thin);
                p.wide = !thin;
            }
            const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            THREADENTRY32 t{};
            t.dwSize = sizeof t;
            for (BOOL more = Thread32First(snap, &t); more; more = Thread32Next(snap, &t)) {
                const auto p = processes.find(t.th32OwnerProcessID);
                if (p == processes.end() || p->second.threads.count(t.th32ThreadID)) continue;
                const HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, t.th32ThreadID);
                if (h == nullptr) continue;
                Thread th;
                th.handle = h;
                struct { LONG status; void* teb; void* client[2]; ULONG_PTR affinity; LONG priority[2]; } basic{};
                if (query_thread != nullptr && query_thread(h, 0, &basic, sizeof basic, nullptr) >= 0 && basic.teb != nullptr)
                    ReadProcessMemory(p->second.handle, static_cast<char*>(basic.teb) + 8, &th.stack_base, 8, nullptr);
                p->second.threads[t.th32ThreadID] = th;
                if (first_thread == 0 && t.th32OwnerProcessID == pi.dwProcessId) first_thread = t.th32ThreadID;
            }
            CloseHandle(snap);
        }
        std::vector<Taken> taken;
        const double gap = now - last_look;
        last_look = now;
        ++looks;
        for (auto& [id, p] : processes) {
            for (auto& [tid, t] : p.threads) {
                if (t.dead) continue;
                if (SuspendThread(t.handle) == static_cast<DWORD>(-1)) {
                    t.dead = true;
                    CloseHandle(t.handle);
                    continue;
                }
                u64 cycles = 0;
                QueryThreadCycleTime(t.handle, &cycles);
                const double used = static_cast<double>(cycles - t.cycles) / cycles_per_second;
                CONTEXT c{};
                u64 from = 0;
                std::size_t size = 0;
                const bool running = used > 0.00005;
                const bool have = running && p.wide && walker.copy(p, t, c, from, size);
                ResumeThread(t.handle);
                if (!running) continue;
                t.cycles = cycles;
                sampled += used;
                Taken one{&p, used, {}};
                if (have) {
                    ++stacks;
                    if (p.modules.empty() || (module_at(p.modules, c.Rip) == nullptr && GetTickCount64() - p.listed > 300)) list_modules(p);
                    walker.walk(p, c, from, size, one.pc);
                }
                taken.push_back(std::move(one));
            }
        }
        double in_look = 0;
        for (const Taken& one : taken) in_look += one.cpu;
        // The real time of this look: as much as was worked goes to the threads that worked; the rest, where nothing ran, to what the program waits for.
        const double worked = in_look > gap / 2 ? gap : in_look;   // (a thread is also stopped while it is looked at)
        const auto names_of = [](const Taken& one) {
            std::vector<string> names;
            for (std::size_t k = 0; k < one.pc.size(); ++k) {
                const u64 at = one.pc[k] - (k != 0 ? 1 : 0);
                const Loaded* m = module_at(one.process->modules, at);
                names.push_back(m != nullptr && m->image->local != nullptr ? name_of(*m, at) : "[code the emulator made]");
            }
            return readable(one.process->name, names);
        };
        for (const Taken& one : taken) {
            const std::vector<string> path = names_of(one);
            add(cpu, path, one.cpu);
            if (in_look > 0) add(wall, path, worked * one.cpu / in_look);
        }
        if (worked < gap) {
            Taken still{};
            const auto program = processes.find(pi.dwProcessId);
            if (program != processes.end() && program->second.wide)
                if (const auto it = program->second.threads.find(first_thread); it != program->second.threads.end() && !it->second.dead && SuspendThread(it->second.handle) != static_cast<DWORD>(-1)) {
                    CONTEXT c{};
                    u64 from = 0;
                    std::size_t size = 0;
                    const bool have = walker.copy(program->second, it->second, c, from, size);
                    ResumeThread(it->second.handle);
                    still.process = &program->second;
                    if (have) walker.walk(program->second, c, from, size, still.pc);
                }
            std::vector<string> path = still.process != nullptr ? names_of(still) : std::vector<string>{};
            path.insert(path.begin(), "waiting, or for programs too short-lived to look into");
            add(wall, path, gap - worked);
        }
        if (now - last_gpu > 0.5) {
            last_gpu = now;
            const std::lock_guard hold(gpu_lock);
            for (const auto& [id, p] : processes) gpu_mine.insert(id);
        }
        if (ended || now - last_moment > 0.1) {
            QueryInformationJobObject(job, JobObjectBasicAndIoAccountingInformation, &now_job, sizeof now_job, nullptr);
            const double span = std::max(0.001, now - last_moment);
            Moment m;
            m.at = now;
            const auto ticks = [](const auto& j) { return static_cast<double>(j.BasicInfo.TotalUserTime.QuadPart + j.BasicInfo.TotalKernelTime.QuadPart) / 1e7; };
            m.cores = (ticks(now_job) - ticks(before)) / span;
            m.read_mb = static_cast<double>(now_job.IoInfo.ReadTransferCount - before.IoInfo.ReadTransferCount) / 1048576 / span;
            m.write_mb = static_cast<double>(now_job.IoInfo.WriteTransferCount - before.IoInfo.WriteTransferCount) / 1048576 / span;
            m.gpu = gpu_now.load(), m.gpu_mb = gpu_mb.load();
            std::map<string, double> each;
            HANDLE largest = nullptr;
            double most = 0;
            for (auto& [id, p] : processes) {
                PROCESS_MEMORY_COUNTERS_EX mem{};
                if (gone.count(id) || WaitForSingleObject(p.handle, 0) == WAIT_OBJECT_0) { gone.insert(id); continue; }
                if (!GetProcessMemoryInfo(p.handle, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof mem)) continue;
                m.private_mb += static_cast<double>(mem.PrivateUsage) / 1048576;
                m.working_mb += static_cast<double>(mem.WorkingSetSize) / 1048576;
                p.peak_private = std::max<u64>(p.peak_private, mem.PrivateUsage);
                each[p.name] += static_cast<double>(mem.PrivateUsage) / 1048576;
                if (static_cast<double>(mem.PrivateUsage) / 1048576 > most) most = static_cast<double>(mem.PrivateUsage) / 1048576, largest = p.handle;
                ++m.processes;
            }
            if (m.private_mb > peak_private) peak_private = m.private_mb, at_peak = each;
            if (most > peak_regions * 1.05 + 5) peak_regions = most, regions = regions_of(largest);
            before = now_job;
            last_moment = now;
            moments.push_back(m);
        }
        if (ended) break;
        if (seconds != 0 && now > seconds) {
            TerminateJobObject(job, 3);
            WaitForSingleObject(pi.hProcess, 10000);
            break;
        }
    }
    const double wall_seconds = seconds_now();
    gpu_stop = true;
    watcher.join();
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    QueryInformationJobObject(job, JobObjectBasicAndIoAccountingInformation, &now_job, sizeof now_job, nullptr);

    // the memory: each program's notes, its call stacks named with the modules that were seen in it
    Node held, churned;
    double heap_total = 0, heap_peaks = 0, heap_lost = 0;
    if (!heap.empty()) {
        for (const auto& entry : std::filesystem::directory_iterator(heap)) {
            const string file = entry.path().filename().string();
            if (file.rfind("heap-", 0) != 0) continue;
            const HANDLE h = CreateFileA(entry.path().string().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            const HANDLE map = CreateFileMappingA(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
            const auto* t = map != nullptr ? static_cast<const heap_note::Table*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0)) : nullptr;
            if (t != nullptr && t->magic == 0x4E4F5445 && processes.count(t->pid)) {
                const Process& p = processes[t->pid];
                heap_total += static_cast<double>(t->total), heap_peaks += static_cast<double>(t->peak), heap_lost += static_cast<double>(t->lost);
                for (const heap_note::Stack& s : t->stacks) {
                    if (s.hash == 0) continue;
                    std::vector<string> names;
                    for (std::uint32_t k = 0; k < s.frames; ++k) {
                        const Loaded* m = module_at(p.modules, s.pc[k] - 1);
                        names.push_back(m != nullptr && m->image->local != nullptr ? name_of(*m, s.pc[k] - 1) : "[code the emulator made]");
                    }
                    if (s.frames == heap_note::kFrames) names.push_back("(deeper calls)");
                    const std::vector<string> path = readable(p.name, names);
                    if (s.peak > 0) add(held, path, static_cast<double>(s.peak) / 1048576);
                    add(churned, path, static_cast<double>(s.total) / 1048576);
                }
            }
            if (t != nullptr) UnmapViewOfFile(t);
            if (map != nullptr) CloseHandle(map);
            CloseHandle(h);
        }
    }

    const double cpu_seconds = static_cast<double>(now_job.BasicInfo.TotalUserTime.QuadPart + now_job.BasicInfo.TotalKernelTime.QuadPart) / 1e7;
    const double kernel_seconds = static_cast<double>(now_job.BasicInfo.TotalKernelTime.QuadPart) / 1e7;
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    std::ofstream out(out_path, std::ios::binary);
    out.precision(6);
    out << "{\"title\":" << quoted(title) << ",\"wall\":" << wall_seconds << ",\"cpu\":" << cpu_seconds << ",\"kernel\":" << kernel_seconds << ",\"sampled\":" << sampled
        << ",\"processors\":" << system.dwNumberOfProcessors << ",\"exit\":" << code << ",\"looks\":" << looks << ",\"stacks\":" << stacks << ",\"started\":" << now_job.BasicInfo.TotalProcesses
        << ",\"peak_private\":" << peak_private << ",\"read_mb\":" << static_cast<double>(now_job.IoInfo.ReadTransferCount) / 1048576
        << ",\"write_mb\":" << static_cast<double>(now_job.IoInfo.WriteTransferCount) / 1048576 << ",\"reads\":" << now_job.IoInfo.ReadOperationCount << ",\"writes\":" << now_job.IoInfo.WriteOperationCount
        << ",\"faults\":" << now_job.BasicInfo.TotalPageFaultCount << ",\"heap_total_mb\":" << heap_total / 1048576 << ",\"heap_peaks_mb\":" << heap_peaks / 1048576 << ",\"heap_lost_mb\":" << heap_lost / 1048576;
    out << ",\"at_peak\":{";
    bool first = true;
    for (const auto& [n, mb] : at_peak) out << (first ? "" : ",") << quoted(n) << ':' << mb, first = false;
    out << "},\"regions_of_mb\":" << peak_regions << ",\"regions\":{";
    first = true;
    for (const auto& [n, mb] : regions) out << (first ? "" : ",") << quoted(n) << ':' << mb, first = false;
    out << "},\"moments\":[";
    for (std::size_t k = 0; k < moments.size(); ++k) {
        const Moment& m = moments[k];
        char line[200];
        std::snprintf(line, sizeof line, "%s[%.2f,%.2f,%.1f,%.1f,%.1f,%.1f,%.1f,%.0f,%d]", k == 0 ? "" : ",", m.at, m.cores, m.private_mb, m.working_mb, m.read_mb, m.write_mb, m.gpu, m.gpu_mb, m.processes);
        out << line;
    }
    out << ']';
    Names names;
    for (const auto& [key, tree] : {std::pair<const char*, const Node*>{"cpu_tree", &cpu}, {"wall_tree", &wall}, {"held_tree", &held}, {"churn_tree", &churned}}) {
        out << ",\"" << key << "\":";
        write_tree(out, "everything", *tree, tree->value / 2500, names);
    }
    out << ",\"names\":[";
    for (std::size_t k = 0; k < names.all.size(); ++k) out << (k == 0 ? "" : ",") << quoted(names.all[k]);
    out << "]}\n";
    std::printf("flame: %.1f s, processor %.1f s (%.1f s in stacks), highest memory %.0f MB (%.0f MB noted), exit %lu\n", wall_seconds, cpu_seconds, sampled, peak_private, heap_peaks / 1048576, code);
    return 0;
}
