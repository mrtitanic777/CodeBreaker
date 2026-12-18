/* CbDriver.h: the contract between Core.dll and a format driver (Formats.NE.dll, Formats.PE.dll, ...).

   A driver is a DLL that exports one function, its entry point, named for its component: "Cb" + the DLL's name
   without dots, each part capitalized, + "_DriverEntry" (Formats.NE.dll exports CbFormatsNe_DriverEntry). Core loads
   the DLL through Platform, calls the entry point, and the driver fills a dispatch table: one function per request,
   as an NT driver fills its major-function table. Core then routes every request about an image to the driver that
   opened it.

   Core reads the whole file and hands the driver its bytes; they stay valid until the driver's CloseImage. Core calls
   a driver with its own lock held, so a driver never calls back into Core from a request. */
#ifndef CB_DRIVER_H
#define CB_DRIVER_H

#include "CbAbi.h"
#include "CbStatus.h"

CB_EXTERN_C_BEGIN

/* The dispatch table's layout version; a driver built for a newer one is refused. */
#define CB_DRIVER_VERSION ((uint32_t)2)

#define CB_DRIVER_NAME_LIMIT 63
#define CB_SECTION_NAME_LIMIT 31
#define CB_FUNCTION_NAME_LIMIT 127
#define CB_MODULE_NAME_LIMIT 63
#define CB_RESOURCE_NAME_LIMIT 63

/* What kind of bytes a section holds. */
#define CB_SECTION_CODE ((uint32_t)0x00000001)
#define CB_SECTION_DATA ((uint32_t)0x00000002)
#define CB_SECTION_READABLE ((uint32_t)0x00000004)
#define CB_SECTION_WRITABLE ((uint32_t)0x00000008)
#define CB_SECTION_EXECUTABLE ((uint32_t)0x00000010)

/* Why a function is known. */
#define CB_FUNCTION_ENTRY_POINT ((uint32_t)0x00000001)
#define CB_FUNCTION_EXPORTED ((uint32_t)0x00000002)

/* How an import names what it takes. */
#define CB_IMPORT_BY_ORDINAL ((uint32_t)0x00000001)
#define CB_IMPORT_DELAY_LOADED ((uint32_t)0x00000002)

/* What a relocation patches. */
#define CB_RELOCATION_ABSOLUTE_32 ((uint32_t)1)  /* a 32-bit address (PE HIGHLOW) */
#define CB_RELOCATION_ABSOLUTE_64 ((uint32_t)2)  /* a 64-bit address (PE DIR64) */
#define CB_RELOCATION_SEGMENT ((uint32_t)3)      /* a 16-bit selector (NE) */
#define CB_RELOCATION_FAR_POINTER ((uint32_t)4)  /* a 16:16 far pointer (NE) */
#define CB_RELOCATION_OFFSET ((uint32_t)5)       /* a 16-bit offset (NE) */
#define CB_RELOCATION_OTHER ((uint32_t)0xFF)

/* An image an open driver holds; the driver owns what it points to. */
typedef struct CbDriverImageState* CbDriverImage;

typedef struct CbImageInfo {
    uint32_t size;           /* the caller sets sizeof(CbImageInfo) */
    uint32_t sectionCount;
    uint32_t functionCount;
    uint32_t addressBits;    /* 16, 32 or 64: the width of an address in this image */
    uint64_t imageBase;      /* where the image wants to be loaded; 0 for segmented images */
    uint64_t entryPoint;     /* an address, as in CbSectionInfo.address; 0 when there is none */
    char format[16];         /* "NE", "PE" */
    char machine[16];        /* "x86", "x64", "68000" */
    char moduleName[64];     /* the name the image gives itself ("KERNEL"), or "" */
} CbImageInfo;

/* A section or segment. An address is what the image's code uses: for a segmented (16-bit) image the segment number
   in the high 16 bits of a 32-bit value and the offset in the low; for a flat image a virtual address. */
typedef struct CbSectionInfo {
    uint32_t size;  /* the caller sets sizeof(CbSectionInfo) */
    uint32_t flags; /* CB_SECTION_* */
    uint64_t address;
    uint64_t memorySize;
    uint64_t fileOffset;
    uint64_t fileSize;
    char name[CB_SECTION_NAME_LIMIT + 1];
} CbSectionInfo;

typedef struct CbFunctionInfo {
    uint32_t size;    /* the caller sets sizeof(CbFunctionInfo) */
    uint32_t flags;   /* CB_FUNCTION_* */
    uint32_t ordinal; /* the export ordinal, or 0 */
    uint32_t reserved;
    uint64_t address;
    char name[CB_FUNCTION_NAME_LIMIT + 1]; /* "" when it has none */
} CbFunctionInfo;

/* A function or variable the image takes from another module. */
typedef struct CbImportInfo {
    uint32_t size;    /* the caller sets sizeof(CbImportInfo) */
    uint32_t flags;   /* CB_IMPORT_* */
    uint32_t ordinal; /* by ordinal: the ordinal; by name: the hint, or 0 */
    uint32_t reserved;
    uint64_t address; /* where the loader writes it: the import's slot (PE), or the patched place (NE) */
    char module[CB_MODULE_NAME_LIMIT + 1];
    char name[CB_FUNCTION_NAME_LIMIT + 1]; /* "" when by ordinal */
} CbImportInfo;

/* A place the loader patches when the image is not where it wants to be, or takes a selector. */
typedef struct CbRelocationInfo {
    uint32_t size; /* the caller sets sizeof(CbRelocationInfo) */
    uint32_t kind; /* CB_RELOCATION_* */
    uint64_t address;
} CbRelocationInfo;

/* A resource: a type and a name, each a number or a string. */
typedef struct CbResourceInfo {
    uint32_t size;     /* the caller sets sizeof(CbResourceInfo) */
    uint32_t typeId;   /* the RT_* number, or 0 when `type` names it */
    uint32_t nameId;   /* the number, or 0 when `name` names it */
    uint32_t language; /* 0 when the format has none (NE) */
    uint64_t fileOffset; /* where its bytes are in the file; 0 when they are only in the decoded image (XEX) */
    uint64_t fileSize;
    uint64_t address;    /* where its bytes are in the image's memory; 0 when the format does not map it (NE) */
    char type[CB_RESOURCE_NAME_LIMIT + 1];
    char name[CB_RESOURCE_NAME_LIMIT + 1];
} CbResourceInfo;

/* The requests, one function each. Enumerations take an index from 0 and answer CB_STATUS_NO_MORE_ENTRIES past the
   last. */
typedef struct CbDriverDispatch {
    uint32_t size;    /* Core sets sizeof(CbDriverDispatch) before calling the entry point */
    uint32_t version; /* the driver sets CB_DRIVER_VERSION */
    char name[CB_DRIVER_NAME_LIMIT + 1]; /* the driver sets its DLL's name: "Formats.NE.dll" */
    /* How sure the driver is that `bytes` are its format: 0 (not mine) to 100 (certainly mine). */
    CbStatus (CB_CALL *Probe)(const uint8_t* bytes, size_t size, uint32_t* confidence);
    CbStatus (CB_CALL *OpenImage)(const uint8_t* bytes, size_t size, CbDriverImage* image);
    CbStatus (CB_CALL *QueryImage)(CbDriverImage image, CbImageInfo* info);
    CbStatus (CB_CALL *ListSections)(CbDriverImage image, uint32_t index, CbSectionInfo* section);
    /* Reads `size` bytes at an address; `bytesRead` gets fewer where the image has no bytes there. */
    CbStatus (CB_CALL *ReadBytes)(CbDriverImage image, uint64_t address, void* buffer, size_t size, size_t* bytesRead);
    CbStatus (CB_CALL *ListFunctions)(CbDriverImage image, uint32_t index, CbFunctionInfo* function);
    CbStatus (CB_CALL *CloseImage)(CbDriverImage image);
    /* Version 2. A driver whose format has none of them leaves the request NULL: CB_STATUS_NOT_IMPLEMENTED. */
    CbStatus (CB_CALL *ListImports)(CbDriverImage image, uint32_t index, CbImportInfo* import);
    CbStatus (CB_CALL *ListRelocations)(CbDriverImage image, uint32_t index, CbRelocationInfo* relocation);
    CbStatus (CB_CALL *ListResources)(CbDriverImage image, uint32_t index, CbResourceInfo* resource);
} CbDriverDispatch;

typedef CbStatus (CB_CALL *CbDriverEntryRoutine)(CbDriverDispatch* dispatch);

CB_EXTERN_C_END

#endif /* CB_DRIVER_H */
