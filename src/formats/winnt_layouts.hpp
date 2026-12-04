// formats/winnt_layouts.hpp -- winnt.h's layouts of the MZ, PE, NE and LE headers, written out so that they build on any platform:
// IMAGE_DOS_HEADER, IMAGE_FILE_HEADER, IMAGE_OPTIONAL_HEADER32/64, IMAGE_SECTION_HEADER, IMAGE_EXPORT_DIRECTORY,
// IMAGE_IMPORT_DESCRIPTOR, IMAGE_OS2_HEADER and IMAGE_VXD_HEADER, field for field under winnt.h's names. On Windows,
// winnt_layouts_check.cpp proves every size and every field offset equal to the Windows SDK's own declarations, so these are
// still Microsoft's layouts and still share nothing with the .fmt descriptions (format_compare_winnt.cpp reads through them).
#pragma once

#include <cstdint>

namespace cb::formats::winnt {

using BYTE = std::uint8_t;
using CHAR = char;
using WORD = std::uint16_t;
using DWORD = std::uint32_t;
using LONG = std::int32_t;
using ULONGLONG = std::uint64_t;

inline constexpr WORD kDosSignature = 0x5A4D;          // IMAGE_DOS_SIGNATURE ("MZ")
inline constexpr DWORD kNtSignature = 0x00004550;      // IMAGE_NT_SIGNATURE ("PE\0\0")
inline constexpr WORD kNtOptionalHdr64Magic = 0x20B;   // IMAGE_NT_OPTIONAL_HDR64_MAGIC
inline constexpr int kNumberOfDirectoryEntries = 16;   // IMAGE_NUMBEROF_DIRECTORY_ENTRIES
inline constexpr int kSizeOfShortName = 8;             // IMAGE_SIZEOF_SHORT_NAME
inline constexpr int kDirectoryEntryExport = 0;        // IMAGE_DIRECTORY_ENTRY_EXPORT
inline constexpr int kDirectoryEntryImport = 1;        // IMAGE_DIRECTORY_ENTRY_IMPORT
inline constexpr std::uint32_t kOrdinalFlag32 = 0x80000000u;              // IMAGE_ORDINAL_FLAG32
inline constexpr std::uint64_t kOrdinalFlag64 = 0x8000000000000000ull;    // IMAGE_ORDINAL_FLAG64

#pragma pack(push, 2)
struct IMAGE_DOS_HEADER {
    WORD e_magic, e_cblp, e_cp, e_crlc, e_cparhdr, e_minalloc, e_maxalloc, e_ss, e_sp, e_csum, e_ip, e_cs, e_lfarlc, e_ovno;
    WORD e_res[4];
    WORD e_oemid, e_oeminfo;
    WORD e_res2[10];
    LONG e_lfanew;
};
#pragma pack(pop)

struct IMAGE_FILE_HEADER {
    WORD Machine;
    WORD NumberOfSections;
    DWORD TimeDateStamp;
    DWORD PointerToSymbolTable;
    DWORD NumberOfSymbols;
    WORD SizeOfOptionalHeader;
    WORD Characteristics;
};

struct IMAGE_DATA_DIRECTORY {
    DWORD VirtualAddress;
    DWORD Size;
};

struct IMAGE_OPTIONAL_HEADER32 {
    WORD Magic;
    BYTE MajorLinkerVersion, MinorLinkerVersion;
    DWORD SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData, AddressOfEntryPoint, BaseOfCode, BaseOfData;
    DWORD ImageBase, SectionAlignment, FileAlignment;
    WORD MajorOperatingSystemVersion, MinorOperatingSystemVersion, MajorImageVersion, MinorImageVersion;
    WORD MajorSubsystemVersion, MinorSubsystemVersion;
    DWORD Win32VersionValue, SizeOfImage, SizeOfHeaders, CheckSum;
    WORD Subsystem, DllCharacteristics;
    DWORD SizeOfStackReserve, SizeOfStackCommit, SizeOfHeapReserve, SizeOfHeapCommit;
    DWORD LoaderFlags, NumberOfRvaAndSizes;
    IMAGE_DATA_DIRECTORY DataDirectory[kNumberOfDirectoryEntries];
};

#pragma pack(push, 4)
struct IMAGE_OPTIONAL_HEADER64 {
    WORD Magic;
    BYTE MajorLinkerVersion, MinorLinkerVersion;
    DWORD SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData, AddressOfEntryPoint, BaseOfCode;
    ULONGLONG ImageBase;
    DWORD SectionAlignment, FileAlignment;
    WORD MajorOperatingSystemVersion, MinorOperatingSystemVersion, MajorImageVersion, MinorImageVersion;
    WORD MajorSubsystemVersion, MinorSubsystemVersion;
    DWORD Win32VersionValue, SizeOfImage, SizeOfHeaders, CheckSum;
    WORD Subsystem, DllCharacteristics;
    ULONGLONG SizeOfStackReserve, SizeOfStackCommit, SizeOfHeapReserve, SizeOfHeapCommit;
    DWORD LoaderFlags, NumberOfRvaAndSizes;
    IMAGE_DATA_DIRECTORY DataDirectory[kNumberOfDirectoryEntries];
};
#pragma pack(pop)

struct IMAGE_SECTION_HEADER {
    BYTE Name[kSizeOfShortName];
    union {
        DWORD PhysicalAddress;
        DWORD VirtualSize;
    } Misc;
    DWORD VirtualAddress, SizeOfRawData, PointerToRawData, PointerToRelocations, PointerToLinenumbers;
    WORD NumberOfRelocations, NumberOfLinenumbers;
    DWORD Characteristics;
};

struct IMAGE_EXPORT_DIRECTORY {
    DWORD Characteristics, TimeDateStamp;
    WORD MajorVersion, MinorVersion;
    DWORD Name, Base, NumberOfFunctions, NumberOfNames, AddressOfFunctions, AddressOfNames, AddressOfNameOrdinals;
};

struct IMAGE_IMPORT_DESCRIPTOR {
    union {
        DWORD Characteristics;
        DWORD OriginalFirstThunk;
    };
    DWORD TimeDateStamp, ForwarderChain, Name, FirstThunk;
};

#pragma pack(push, 2)
struct IMAGE_OS2_HEADER {
    WORD ne_magic;
    CHAR ne_ver, ne_rev;
    WORD ne_enttab, ne_cbenttab;
    LONG ne_crc;
    WORD ne_flags, ne_autodata, ne_heap, ne_stack;
    LONG ne_csip, ne_sssp;
    WORD ne_cseg, ne_cmod, ne_cbnrestab, ne_segtab, ne_rsrctab, ne_restab, ne_modtab, ne_imptab;
    LONG ne_nrestab;
    WORD ne_cmovent, ne_align, ne_cres;
    BYTE ne_exetyp, ne_flagsothers;
    WORD ne_pretthunks, ne_psegrefbytes, ne_swaparea, ne_expver;
};

struct IMAGE_VXD_HEADER {
    WORD e32_magic;
    BYTE e32_border, e32_worder;
    DWORD e32_level;
    WORD e32_cpu, e32_os;
    DWORD e32_ver, e32_mflags, e32_mpages, e32_startobj, e32_eip, e32_stackobj, e32_esp, e32_pagesize, e32_lastpagesize;
    DWORD e32_fixupsize, e32_fixupsum, e32_ldrsize, e32_ldrsum, e32_objtab, e32_objcnt, e32_objmap, e32_itermap, e32_rsrctab;
    DWORD e32_rsrccnt, e32_restab, e32_enttab, e32_dirtab, e32_dircnt, e32_fpagetab, e32_frectab, e32_impmod, e32_impmodcnt;
    DWORD e32_impproc, e32_pagesum, e32_datapage, e32_preload, e32_nrestab, e32_cbnrestab, e32_nressum, e32_autodata;
    DWORD e32_debuginfo, e32_debuglen, e32_instpreload, e32_instdemand, e32_heapsize;
    BYTE e32_res3[12];
    DWORD e32_winresoff, e32_winreslen;
    WORD e32_devid, e32_ddkver;
};
#pragma pack(pop)

}  // namespace cb::formats::winnt
