// decompile/locals16.hpp -- a 16-bit function's locals named for what they are, where its code says so.
//
//     const int named = locals16::name(doc, import_names);   // doc (one function's L2) edited in place
//
// The decompiler names a local by its type and its order (iVar2, piVar1, uStack_8). Three things the code itself shows name one the
// way its author is likely to have, and nothing else does:
//
//   what it holds    every value assigned to it comes from Windows functions of one kind: the handle GlobalAlloc returns (hMem),
//                    the pointer GlobalLock returns (lpMem), the file OpenFile or _lopen returns (hf), a window (hwnd), a device
//                    context (hdc), a module (hModule), a resource (hRsrc), a length (cch, cb) -- the SDK's own names for them
//   what it is passed as  every pass of it (a parameter, or a local nothing above names) to a Windows function called by its prototype
//                    is at one handle type the SDK's spelling gives a name (HFILE: hf, HWND: hwnd ...)
//   how it counts    it steps by one inside a loop whose condition reads it: i, then j, k
//
// The 16-bit build keeps the decompiler's names in what it compiles (its passes read them: a name's first letter is its type to some)
// and writes these into the module's source form (build/source_form), where the image wmake links from it is checked to be the same.
//
// A name taken by anything else the function names (another local, a parameter, a function, a global) is not given; the registers
// as the function was entered (in_AX, unaff_DS) and the frame's slots of the build's own passes keep their names. Names change no
// code. A pass on each function's L2 tree before the C back end writes it (decompiler.c_from_l2), after globals16.
#pragma once

#include <map>
#include <string>
#include <string_view>

#include "core/json_fwd.hpp"
#include "decompile/structs16.hpp"

namespace cb::decompile::locals16 {

// {the import's symbol in the decompiled text (KERNEL_18): its real name (GlobalLock)}
using ImportNames = std::map<std::string, std::string>;

// The name a value returned by `function` (its real name) is given, or "" for one whose result is not named.
std::string result_name(std::string_view function);

// {placeholder: name} for the function's locals (nothing changed).
// `params`: each prototyped import's parameter types, in the header's order (the calls are in that order): a parameter or a local passed
// only as one named handle type takes its name.
std::map<std::string, std::string> plan(const Json& doc, const ImportNames& imports, const structs16::ParamTypes* params = nullptr);
// The plan applied to the document; how many.
int name(Json& doc, const ImportNames& imports, const structs16::ParamTypes* params = nullptr);

// {import symbol (USER_66): the SDK header's result type (HDC)}
using ResultTypes = std::map<std::string, std::string>;

// The SDK's handle types a variable is declared with (HWND, HDC, HANDLE, GLOBALHANDLE, ATOM: a word; BOOL, HFILE: an int), else "".
// The plain spelling, without FAR or const; "" for any other type (a pointer, a DWORD, a WORD the SDK does not name).
std::string sdk_variable_type(std::string_view sdk_type);

// {variable: SDK type} for the function's locals and parameters of one word (nothing changed), by the same evidence as plan():
//
//   what it holds        every value assigned to it, but a number, is the result of Windows functions of one handle type (GetDC: HDC)
//   what it is passed as every pass of it to a Windows function called by its prototype is at that type
//
// The two must not disagree. A variable the decompiler made signed (int) and the type is a word (unsigned) is typed only where every
// use of it is the same code either way: assigned, assigned to a word, passed, returned, compared for (in)equality, tested, cast to a
// word -- never compared for order, divided, shifted or widened. The source form writes the declarations so (build/source_form), where
// the image wmake links from it is checked to be the same.
std::map<std::string, std::string> types(const Json& doc, const ResultTypes& results, const structs16::ParamTypes* params = nullptr);

}  // namespace cb::decompile::locals16
