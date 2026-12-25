// cb-unity: alone (the Windows headers' macros)
// core/crash_trace.cpp -- see crash_trace.hpp.
#include "core/crash_trace.hpp"

#include <cstdio>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <io.h>
#ifdef _MSC_VER
#pragma warning(disable : 4191)   // (functions looked up by name)
#endif
#else
#include <unistd.h>
#endif

namespace cb::crash_trace {

void write(int stream, const char* text, std::size_t size) {
#ifdef _WIN32
    _write(stream, text, static_cast<unsigned>(size));
#else
    if (::write(stream, text, size) < 0) return;
#endif
}

#ifdef _WIN32

namespace {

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
  write(2, buf, static_cast<std::size_t>(n));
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
    write(2, buf, static_cast<std::size_t>(n));
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void on() {
    ULONG room = 256 * 1024;   // (stack left for the handler after an overflow)
    using Guarantee = BOOL(WINAPI*)(PULONG);   // (looked up: the first Windows XP has none)
    void* const found = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadStackGuarantee"));
    if (found != nullptr) reinterpret_cast<Guarantee>(found)(&room);
    AddVectoredExceptionHandler(0, crash_trace);
}

#else

void on() {}

#endif

}  // namespace cb::crash_trace
