// decompiler -- CodeBreaker's decompiler: machine code in, C out, for any processor it has a
// language description for and any file format someone can describe to it.
//
// It does not read executables. Whoever calls it has already taken the file apart and says, in a
// plain description, where the bytes go in memory and what is known for certain about the code:
//
//   arch   <language id>                      e.g. x86:LE:32:default:windows
//                                                  PowerPC:BE:64:Xenon:homed
//   bytes  <hexVA> <file> <hexOffset> <hexSize>    these bytes of that file are at this address
//   F      <hexVA> <name> <pop>               a function; pop = bytes of arguments it removes on
//                                             return (x86 `ret N`), -1 when unknown/not applicable
//   I      <hexVA> <name> <pop>               an import slot (a pointer the loader fills in) and
//                                             the function it will hold
//   X      <hexVA> <name> <pop> [<model>]     a function outside the image, at an address the
//                                             describer chose (16-bit imports are patched in as
//                                             far pointers to such addresses)
//   reg    <register> <hexValue>              a register's value everywhere, e.g. DS = the data
//                                             segment of a 16-bit module
//   P      <hexVA> <result> <args> [noreturn] the prototype of the F or X function at hexVA (or of the I import whose slot it is), for
//                                             code that does not state it (PowerPC). Types are
//                                             <bytes>[i|u|p|x|f][:name] (signed, unsigned,
//                                             pointer, unknown, float), comma separated, `...`
//                                             last for varargs, `void`, or `-` (left to the
//                                             analysis). Stated parts are locked. noreturn: a
//                                             call to it ends the caller's path.
//                                             e.g. P 800716e8 void 4u:Code,4u,4u,4u,4u noreturn
//                                             A type may also be a structure by name, `*<type>`
//                                             (pointer), `[N]<type>` (array): `*IRP:Irp`.
//   T      <Name> <hexSize> <hexOff>:<type>:<field> ...   a structure (each field its own column)
//   G      <hexVA> <type> <name>              a global variable's name and type
//   regtype <register> <type> <name>          a register's value on entry to every function, as
//                                             a variable of that type: regtype r13 *KPCR pcr
//
// F may carry a fifth field, the calling-convention model by name (e.g. __stdcall16far), or
// the word `inline`: a compiler helper that is part of every caller's prologue or epilogue
// (PowerPC register save/restore runs), whose instructions are read as the caller's own.
//
// (tab separated). The analysis itself -- exact instruction semantics, data flow, stack and type
// recovery, control-flow structuring, C printing -- is the Ghidra decompiler core in core/,
// linked in (Apache-2.0; see core/LICENSE and core/NOTICE). What is added here is that nothing
// is guessed that the binary states: function starts and names, calling convention and argument
// count from each function's own return, and imports resolved to named functions.
//
//   decompiler <description> [--at <hexVA>...]      every function listed, or only those
//
// CB_STRUCTS=1 recovers structures from field accesses (the section "Structures" below).
// CB_THREADS=N analyses N functions at once (each thread its own analysis of the whole
// description); the output is the same, in the same order.
//
// For processors other than 32-bit x86, each pointer-typed local or parameter is reported as
// `/*@P <name> <bytes> */` (16-bit code has near and far pointers; the C text does not say which).
// Each function is preceded by `/*@@ <name> <hexVA> */`; each global it touches is reported as
// `/*@G <hexVA> <bytes> <bytes pointed at, or 0> */` (the printed name of an unnamed global
// carries neither its size nor, for a pointer, the size of what it points at).
// CB_LANGUAGES names the folder of language files (*.sla, *.ldefs, *.pspec, *.cspec).
// CB_CRASH_TRACE=1: a crash writes where it happened on stderr (crash_trace, below).
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#endif

#include "decompile/engine/governor.hh"
#include "decompile/engine/session.hh"

// CB_CRASH_TRACE=1: a crash (an access violation, a stack overflow) writes where it happened on
// stderr -- each frame's function, file and line, read from the program's .pdb where there is one
// (a RelWithDebInfo build) -- before the process ends as it would. Where the native program dies
// on a function, this says in what part of the analysis or the printers.
#ifdef _WIN32
LONG WINAPI crash_trace(EXCEPTION_POINTERS* ep) {
  DWORD code = ep->ExceptionRecord->ExceptionCode;
  // (a crash only: the analysis's own C++ exceptions pass through here too, and are caught)
  if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
      code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_ARRAY_BOUNDS_EXCEEDED)
    return EXCEPTION_CONTINUE_SEARCH;
  HMODULE dh = LoadLibraryA("dbghelp.dll");
  char buf[600];
  int n = std::snprintf(buf, sizeof buf, "[crash: exception %08lx at %p]\n",
                        ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
  _write(2, buf, n);
  if (dh == nullptr) return EXCEPTION_CONTINUE_SEARCH;
  // (DbgHelp by its entry points, so the program needs no import library for it)
  typedef BOOL(WINAPI * Init)(HANDLE, PCSTR, BOOL);
  typedef DWORD(WINAPI * Opt)(DWORD);
  typedef BOOL(WINAPI * FromAddr)(HANDLE, DWORD64, PDWORD64, void*);
  typedef BOOL(WINAPI * Line)(HANDLE, DWORD64, PDWORD, void*);
  typedef USHORT(WINAPI * Capture)(ULONG, ULONG, PVOID*, PULONG);
  auto init = (Init)GetProcAddress(dh, "SymInitialize");
  auto opt = (Opt)GetProcAddress(dh, "SymSetOptions");
  auto from = (FromAddr)GetProcAddress(dh, "SymFromAddr");
  auto line = (Line)GetProcAddress(dh, "SymGetLineFromAddr64");
  if (!init || !opt || !from || !line) return EXCEPTION_CONTINUE_SEARCH;
  HANDLE proc = GetCurrentProcess();
  opt(0x00000002 | 0x00000010);                       // SYMOPT_UNDNAME | SYMOPT_LOAD_LINES
  init(proc, nullptr, TRUE);
  // the faulting instruction first, then the stack as it stands from the handler: the exception
  // dispatcher's frames, then the crashed ones
  void* frames[64];
  USHORT got = RtlCaptureStackBackTrace(0, 64, frames, nullptr);
  for (int k = -1; k < (int)got; ++k) {
    void* pc = k < 0 ? ep->ExceptionRecord->ExceptionAddress : frames[k];
    alignas(8) char symbuf[sizeof(DWORD) * 32 + 512];
    std::memset(symbuf, 0, sizeof symbuf);
    struct Sym { ULONG SizeOfStruct, TypeIndex; ULONG64 Reserved[2]; ULONG Index, Size; ULONG64 ModBase;
                 ULONG Flags; ULONG64 Value, Address; ULONG Register, Scope, Tag, NameLen, MaxNameLen; CHAR Name[1]; };
    Sym* s = (Sym*)symbuf;
    s->SizeOfStruct = 88;                              // sizeof(SYMBOL_INFO)
    s->MaxNameLen = 400;
    DWORD64 disp = 0;
    struct { DWORD SizeOfStruct; PVOID Key; DWORD LineNumber; PCHAR FileName; DWORD64 Address; } ln = {sizeof ln};
    DWORD d2 = 0;
    const char* name = from(proc, (DWORD64)pc, &disp, s) ? s->Name : "?";
    bool hasLine = line(proc, (DWORD64)pc, &d2, &ln) != 0;
    n = std::snprintf(buf, sizeof buf, "  %p %s%s%s:%lu\n", pc, name, hasLine ? "  " : "",
                      hasLine ? ln.FileName : "", hasLine ? ln.LineNumber : 0);
    _write(2, buf, n);
  }
  return EXCEPTION_CONTINUE_SEARCH;
}
#endif

int main(int argc, char** argv) {
  namespace session = decompiler_session;
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <description> [--at <hexVA>...]\n", argv[0]);
    return 2;
  }
  const char* specs = std::getenv("CB_LANGUAGES");
  if (!specs) { std::fprintf(stderr, "FAIL: CB_LANGUAGES is not set\n"); return 1; }
#ifdef _WIN32
  if (std::getenv("CB_CRASH_TRACE")) {
    ULONG room = 256 * 1024;                          // (stack left for the handler after an overflow)
    using Guarantee = BOOL(WINAPI*)(PULONG);   // (looked up: the first Windows XP has none)
    void* const found = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadStackGuarantee"));
    if (found != nullptr) reinterpret_cast<Guarantee>(found)(&room);
    AddVectoredExceptionHandler(0, crash_trace);
  }
#endif
  governor::set_up();

  std::set<uint64_t> only;
  for (int i = 2; i < argc; ++i)
    if (std::string(argv[i]) == "--at")
      for (++i; i < argc && argv[i][0] != '-'; ++i) only.insert(strtoull(argv[i], nullptr, 16));
  session::Options options;
  if (const char* sv = std::getenv("CB_STRUCTS")) options.structs = std::atoi(sv) != 0;
  if (const char* lv = std::getenv("CB_L2")) options.l2 = std::atoi(lv) != 0;
  if (const char* fv = std::getenv("CB_FRAME16")) options.frame16 = std::atoi(fv) != 0;
  if (const char* mx = std::getenv("CB_MAX_INSTRUCTIONS")) options.max_instructions = (unsigned)std::atoi(mx);   // (a large function is tried again with more)

  std::string error;
  std::shared_ptr<const session::Program> program;
  {
    std::ifstream in(argv[1]);
    if (!in) { std::fprintf(stderr, "FAIL: cannot read %s\n", argv[1]); return 1; }
    program = session::read(in, argv[1], only, options, error);
  }
  if (!program || !session::start(specs, error)) {
    std::fprintf(stderr, "FAIL: %s\n", error.c_str());
    return 1;
  }

  // CB_PROGRESS_FILE: a line appended for each function finished, so the caller can count them while this works
  FILE* progress = nullptr;
  if (const char* p = std::getenv("CB_PROGRESS_FILE"); p != nullptr && *p) progress = std::fopen(p, "ab");
  auto note_finished = [progress] {
    if (progress == nullptr) return;
    std::fputc('\n', progress);
    std::fflush(progress);
  };

  if (governor::threads == 1) {
    // One thread: each function's marker is written before it is analysed, so a process that
    // dies on a function shows which (codebreaker/decompile/decompiler.py: _run_resuming)
    // (The marker's std::endl writes it out; the text after it waits for the function's end.)
    std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
    governor::claim_slot();
    try {
      session::Analyst analyst(program);
      for (size_t i = 0; i < program->count(); ++i) {
        analyst.decompile(i, std::cout);
        std::cout.flush();
        note_finished();
      }
      if (!analyst.messages().empty()) std::fprintf(stderr, "%s\n", analyst.messages().c_str());
    } catch (const std::exception& e) {
      std::fprintf(stderr, "FAIL: %s\n", e.what());
      return 1;
    }
    return 0;
  }

  // CB_THREADS=N: N threads, each with its own analysis of the whole description, take the
  // functions in turn. Each function's text is written whole, in the description's order, as soon
  // as it and every one before it are done -- the output is what one thread writes.
  const size_t total = program->count();
  std::mutex out_mu;
  std::atomic<size_t> next{0};
  std::vector<std::string> text(total);
  std::vector<char> ready(total, 0);
  size_t written = 0;
  std::string failed, warnings;
  auto work = [&] {
    governor::claim_slot();
    try {
      session::Analyst analyst(program);
      for (size_t i; (i = next.fetch_add(1)) < total;) {
        std::ostringstream out;
        analyst.decompile(i, out);
        std::lock_guard<std::mutex> lock(out_mu);
        text[i] = out.str();
        ready[i] = 1;
        for (; written < total && ready[written]; ++written) {
          std::fwrite(text[written].data(), 1, text[written].size(), stdout);
          std::string().swap(text[written]);
          note_finished();
        }
        std::fflush(stdout);
      }
      std::lock_guard<std::mutex> lock(out_mu);
      if (warnings.empty()) warnings = analyst.messages();  // (every analysis reads the same files)
    } catch (const std::exception& e) {
      std::lock_guard<std::mutex> lock(out_mu);
      failed = e.what();
      next = total;
    }
  };
  const int n = (int)std::min<size_t>((size_t)governor::threads, std::max<size_t>(total, 1));
  std::vector<std::thread> pool;
  for (int k = 0; k < n; ++k) pool.emplace_back(work);
  for (auto& th : pool) th.join();
  if (!warnings.empty()) std::fprintf(stderr, "%s\n", warnings.c_str());
  if (!failed.empty()) {
    std::fprintf(stderr, "FAIL: %s\n", failed.c_str());
    return 1;
  }
  return 0;
}

