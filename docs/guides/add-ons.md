[Documentation](../README.md) / Guides

# Add-ons

CodeBreaker is one file, and you can still add to it: a file format it doesn't know, or your own reader for one it does. Make a folder
`Addons` beside `CodeBreaker.exe` and put your DLL in it. CodeBreaker never makes that folder itself.

- An add-on is a **format driver**: a DLL with one export that fills in a table of functions
  ([CbDriver.h](../../kernel/Core/include/CbDriver.h) says what each one does). The drivers in CodeBreaker are made the same way.
- Add-ons are loaded first. One with the `name` of a driver in CodeBreaker takes its place, and of two drivers that are equally sure of a file
  the add-on gets it.
- `Judge.exe` and the kernel (`Core`) can't be replaced: the judge loads no add-on, so nothing you add can call a function verified.
- A 64-bit CodeBreaker loads 64-bit add-ons, a 32-bit one 32-bit add-ons.

> [!WARNING]
> An add-on is a program and can do everything you can do on your computer. Only use ones from people you trust.

## The smallest one

`MyConsole.c` reads a made-up format: four letters `MYC1`, then the program's code. The export's name is `Cb`, the DLL's name with one capital
letter, and `_DriverEntry`.

```c
#include <stdlib.h>
#include <string.h>

#include "CbDriver.h"

struct CbDriverImageState {
    const uint8_t* bytes;
    size_t size;
};

static CbStatus CB_CALL Probe(const uint8_t* bytes, size_t size, uint32_t* confidence) {
    *confidence = size > 4 && memcmp(bytes, "MYC1", 4) == 0 ? 100 : 0;
    return CB_STATUS_SUCCESS;
}

static CbStatus CB_CALL OpenImage(const uint8_t* bytes, size_t size, CbDriverImage* image) {
    *image = malloc(sizeof **image);
    if (*image == NULL) return CB_STATUS_NO_MEMORY;
    (*image)->bytes = bytes;
    (*image)->size = size;
    return CB_STATUS_SUCCESS;
}

static CbStatus CB_CALL CloseImage(CbDriverImage image) {
    free(image);
    return CB_STATUS_SUCCESS;
}

static CbStatus CB_CALL QueryImage(CbDriverImage image, CbImageInfo* info) {
    (void)image;
    info->sectionCount = 1;
    info->functionCount = 1;
    info->addressBits = 32;
    info->imageBase = 0x1000;
    info->entryPoint = 0x1000;
    strcpy(info->format, "MYC");
    strcpy(info->machine, "x86");
    strcpy(info->moduleName, "");
    return CB_STATUS_SUCCESS;
}

static CbStatus CB_CALL ListSections(CbDriverImage image, uint32_t index, CbSectionInfo* section) {
    if (index > 0) return CB_STATUS_NO_MORE_ENTRIES;
    section->flags = CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE;
    section->address = 0x1000;
    section->memorySize = section->fileSize = image->size - 4;
    section->fileOffset = 4;
    strcpy(section->name, "code");
    return CB_STATUS_SUCCESS;
}

static CbStatus CB_CALL ReadBytes(CbDriverImage image, uint64_t address, void* buffer, size_t size, size_t* bytesRead) {
    uint64_t at = address - 0x1000, length = image->size - 4;
    *bytesRead = address < 0x1000 || at >= length ? 0 : (size_t)(length - at < size ? length - at : size);
    if (*bytesRead != 0) memcpy(buffer, image->bytes + 4 + at, *bytesRead);
    return CB_STATUS_SUCCESS;
}

static CbStatus CB_CALL ListFunctions(CbDriverImage image, uint32_t index, CbFunctionInfo* function) {
    (void)image;
    if (index > 0) return CB_STATUS_NO_MORE_ENTRIES;
    function->flags = CB_FUNCTION_ENTRY_POINT;
    function->ordinal = 0;
    function->address = 0x1000;
    strcpy(function->name, "start");
    return CB_STATUS_SUCCESS;
}

__declspec(dllexport) CbStatus CB_CALL CbMyconsole_DriverEntry(CbDriverDispatch* dispatch) {
    memset((char*)dispatch + sizeof dispatch->size, 0, sizeof *dispatch - sizeof dispatch->size);
    dispatch->version = CB_DRIVER_VERSION;
    strcpy(dispatch->name, "MyConsole.dll");
    dispatch->Probe = Probe;
    dispatch->OpenImage = OpenImage;
    dispatch->QueryImage = QueryImage;
    dispatch->ListSections = ListSections;
    dispatch->ReadBytes = ReadBytes;
    dispatch->ListFunctions = ListFunctions;
    dispatch->CloseImage = CloseImage;
    return CB_STATUS_SUCCESS;
}
```

Build it with any compiler that makes a Windows DLL. With Visual Studio's, from CodeBreaker's source folder:

```powershell
cl /LD /I kernel\Core\include /I kernel\Platform\include MyConsole.c
```

Then see that it is there, and open a file of yours:

```powershell
CodeBreaker drivers
```

```powershell
CodeBreaker open game.myc
```
