// A title's own start, compiled with its program; the runtime is Xbox360.dll beside it (x360.cmake). X360_TITLE_MODULE: the
// title as a module of another program's process (title_module.cpp, library_module.cpp: their exports are passed on by the linker).
#include "modules.h"

extern const modules::RecompiledModule g_titleModule;   // module_info.cpp

namespace
{
    [[maybe_unused]] const bool g_stated = modules::SetTitle(g_titleModule, sizeof(PPCContext));
}

#ifdef X360_TITLE_MODULE

#include <windows.h>
#include <delayimp.h>

#include <cstring>
#include <string>

namespace
{
    // The other program lies elsewhere, and Windows looks for a DLL's DLLs beside the program: this one's is beside this DLL.
    FARPROC WINAPI FindRuntime(unsigned event, DelayLoadInfo* info)
    {
        if (event != dliNotePreLoadLibrary || _stricmp(info->szDll, "Xbox360.dll") != 0)
            return nullptr;
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&FindRuntime), &self);
        std::wstring path(32768, L'\0');
        path.resize(GetModuleFileNameW(self, path.data(), DWORD(path.size())));
        path.replace(path.find_last_of(L'\\') + 1, std::wstring::npos, L"Xbox360.dll");
        return reinterpret_cast<FARPROC>(LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH));
    }
}

extern "C" const PfnDliHook __pfnDliNotifyHook2 = FindRuntime;

#else

extern "C" int X360Main(int argc, char** argv);   // main.cpp

int main(int argc, char** argv)
{
    return X360Main(argc, argv);
}

#endif
