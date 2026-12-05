// formats/winnt_layouts_check.cpp -- on Windows, every size and field offset of winnt_layouts.hpp against the Windows SDK's winnt.h,
// so the written-out layouts are Microsoft's own. Nothing here runs: the build fails if one differs.
#ifdef _WIN32

#include <cstddef>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "formats/winnt_layouts.hpp"

namespace w = cb::formats::winnt;

#define CB_SAME_SIZE(S) static_assert(sizeof(w::S) == sizeof(::S), #S)
#define CB_SAME_FIELD(S, f) \
    static_assert(offsetof(w::S, f) == offsetof(::S, f) && sizeof(w::S::f) == sizeof(::S::f), #S "::" #f)

static_assert(w::kDosSignature == IMAGE_DOS_SIGNATURE && w::kNtSignature == IMAGE_NT_SIGNATURE);
static_assert(w::kNtOptionalHdr64Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC);
static_assert(w::kNumberOfDirectoryEntries == IMAGE_NUMBEROF_DIRECTORY_ENTRIES && w::kSizeOfShortName == IMAGE_SIZEOF_SHORT_NAME);
static_assert(w::kDirectoryEntryExport == IMAGE_DIRECTORY_ENTRY_EXPORT && w::kDirectoryEntryImport == IMAGE_DIRECTORY_ENTRY_IMPORT);
static_assert(w::kOrdinalFlag32 == IMAGE_ORDINAL_FLAG32 && w::kOrdinalFlag64 == IMAGE_ORDINAL_FLAG64);

CB_SAME_SIZE(IMAGE_DOS_HEADER);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_magic);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_cblp);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_cp);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_crlc);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_cparhdr);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_minalloc);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_maxalloc);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_ss);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_sp);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_csum);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_ip);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_cs);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_lfarlc);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_ovno);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_res);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_oemid);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_oeminfo);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_res2);
CB_SAME_FIELD(IMAGE_DOS_HEADER, e_lfanew);

CB_SAME_SIZE(IMAGE_FILE_HEADER);
CB_SAME_FIELD(IMAGE_FILE_HEADER, Machine);
CB_SAME_FIELD(IMAGE_FILE_HEADER, NumberOfSections);
CB_SAME_FIELD(IMAGE_FILE_HEADER, TimeDateStamp);
CB_SAME_FIELD(IMAGE_FILE_HEADER, PointerToSymbolTable);
CB_SAME_FIELD(IMAGE_FILE_HEADER, NumberOfSymbols);
CB_SAME_FIELD(IMAGE_FILE_HEADER, SizeOfOptionalHeader);
CB_SAME_FIELD(IMAGE_FILE_HEADER, Characteristics);

CB_SAME_SIZE(IMAGE_DATA_DIRECTORY);
CB_SAME_FIELD(IMAGE_DATA_DIRECTORY, VirtualAddress);
CB_SAME_FIELD(IMAGE_DATA_DIRECTORY, Size);

#define CB_SAME_OPTIONAL_COMMON(S)                      \
    CB_SAME_SIZE(S);                                    \
    CB_SAME_FIELD(S, Magic);                            \
    CB_SAME_FIELD(S, MajorLinkerVersion);               \
    CB_SAME_FIELD(S, MinorLinkerVersion);               \
    CB_SAME_FIELD(S, SizeOfCode);                       \
    CB_SAME_FIELD(S, SizeOfInitializedData);            \
    CB_SAME_FIELD(S, SizeOfUninitializedData);          \
    CB_SAME_FIELD(S, AddressOfEntryPoint);              \
    CB_SAME_FIELD(S, BaseOfCode);                       \
    CB_SAME_FIELD(S, ImageBase);                        \
    CB_SAME_FIELD(S, SectionAlignment);                 \
    CB_SAME_FIELD(S, FileAlignment);                    \
    CB_SAME_FIELD(S, MajorOperatingSystemVersion);      \
    CB_SAME_FIELD(S, MinorOperatingSystemVersion);      \
    CB_SAME_FIELD(S, MajorImageVersion);                \
    CB_SAME_FIELD(S, MinorImageVersion);                \
    CB_SAME_FIELD(S, MajorSubsystemVersion);            \
    CB_SAME_FIELD(S, MinorSubsystemVersion);            \
    CB_SAME_FIELD(S, Win32VersionValue);                \
    CB_SAME_FIELD(S, SizeOfImage);                      \
    CB_SAME_FIELD(S, SizeOfHeaders);                    \
    CB_SAME_FIELD(S, CheckSum);                         \
    CB_SAME_FIELD(S, Subsystem);                        \
    CB_SAME_FIELD(S, DllCharacteristics);               \
    CB_SAME_FIELD(S, SizeOfStackReserve);               \
    CB_SAME_FIELD(S, SizeOfStackCommit);                \
    CB_SAME_FIELD(S, SizeOfHeapReserve);                \
    CB_SAME_FIELD(S, SizeOfHeapCommit);                 \
    CB_SAME_FIELD(S, LoaderFlags);                      \
    CB_SAME_FIELD(S, NumberOfRvaAndSizes);              \
    CB_SAME_FIELD(S, DataDirectory)

CB_SAME_OPTIONAL_COMMON(IMAGE_OPTIONAL_HEADER32);
CB_SAME_FIELD(IMAGE_OPTIONAL_HEADER32, BaseOfData);
CB_SAME_OPTIONAL_COMMON(IMAGE_OPTIONAL_HEADER64);

CB_SAME_SIZE(IMAGE_SECTION_HEADER);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, Name);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, Misc);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, VirtualAddress);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, SizeOfRawData);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, PointerToRawData);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, PointerToRelocations);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, PointerToLinenumbers);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, NumberOfRelocations);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, NumberOfLinenumbers);
CB_SAME_FIELD(IMAGE_SECTION_HEADER, Characteristics);

CB_SAME_SIZE(IMAGE_EXPORT_DIRECTORY);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, Characteristics);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, TimeDateStamp);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, MajorVersion);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, MinorVersion);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, Name);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, Base);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, NumberOfFunctions);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, NumberOfNames);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, AddressOfFunctions);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, AddressOfNames);
CB_SAME_FIELD(IMAGE_EXPORT_DIRECTORY, AddressOfNameOrdinals);

CB_SAME_SIZE(IMAGE_IMPORT_DESCRIPTOR);
CB_SAME_FIELD(IMAGE_IMPORT_DESCRIPTOR, OriginalFirstThunk);
CB_SAME_FIELD(IMAGE_IMPORT_DESCRIPTOR, TimeDateStamp);
CB_SAME_FIELD(IMAGE_IMPORT_DESCRIPTOR, ForwarderChain);
CB_SAME_FIELD(IMAGE_IMPORT_DESCRIPTOR, Name);
CB_SAME_FIELD(IMAGE_IMPORT_DESCRIPTOR, FirstThunk);

CB_SAME_SIZE(IMAGE_OS2_HEADER);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_magic);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_ver);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_rev);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_enttab);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_cbenttab);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_crc);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_flags);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_autodata);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_heap);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_stack);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_csip);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_sssp);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_cseg);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_cmod);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_cbnrestab);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_segtab);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_rsrctab);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_restab);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_modtab);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_imptab);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_nrestab);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_cmovent);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_align);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_cres);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_exetyp);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_flagsothers);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_pretthunks);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_psegrefbytes);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_swaparea);
CB_SAME_FIELD(IMAGE_OS2_HEADER, ne_expver);

CB_SAME_SIZE(IMAGE_VXD_HEADER);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_magic);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_border);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_worder);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_level);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_cpu);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_os);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_ver);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_mflags);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_mpages);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_startobj);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_eip);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_stackobj);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_esp);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_pagesize);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_lastpagesize);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_fixupsize);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_fixupsum);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_ldrsize);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_ldrsum);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_objtab);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_objcnt);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_objmap);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_itermap);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_rsrctab);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_rsrccnt);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_restab);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_enttab);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_dirtab);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_dircnt);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_fpagetab);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_frectab);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_impmod);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_impmodcnt);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_impproc);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_pagesum);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_datapage);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_preload);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_nrestab);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_cbnrestab);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_nressum);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_autodata);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_debuginfo);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_debuglen);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_instpreload);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_instdemand);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_heapsize);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_res3);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_winresoff);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_winreslen);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_devid);
CB_SAME_FIELD(IMAGE_VXD_HEADER, e32_ddkver);

#endif  // _WIN32
