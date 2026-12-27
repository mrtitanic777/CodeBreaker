/* CbCore.h: Core.dll, the kernel: the object manager and its namespace. */
#ifndef CB_CORE_H
#define CB_CORE_H

#include "CbAbi.h"
#include "CbDriver.h"
#include "CbObjectTypes.h"
#include "CbStatus.h"

CB_EXTERN_C_BEGIN

/* A handle to an open object; 0 is never a valid handle. */
typedef uint32_t CbHandle;
#define CB_INVALID_HANDLE ((CbHandle)0)

/* The version KeGetVersion reports: major in the high 16 bits, minor in the low. */
#define CB_CORE_VERSION ((uint32_t)0x00000001)

/* Object flags. A permanent object stays in the namespace with no handle open. */
#define CB_OBJECT_PERMANENT ((uint32_t)0x00000001)
/* For IoOpenImage, OpenImageBytes and OpenVolume: a name that is taken gets "~2", "~3" ... after it, so two files
   of one name (two versions of a program) can be open at once. Without it that is CB_STATUS_OBJECT_NAME_COLLISION. */
#define CB_OBJECT_UNIQUE_NAME ((uint32_t)0x00000002)

#define CB_OBJECT_NAME_LIMIT 255
#define CB_TYPE_NAME_LIMIT 31

typedef struct CbObjectInfo {
    uint32_t size; /* the caller sets sizeof(CbObjectInfo): newer fields are added at the end */
    uint32_t flags;
    uint32_t handleCount;
    uint32_t referenceCount; /* handles + children + 1 when permanent */
    uint32_t childCount;
    uint32_t reserved;
    uint64_t creationTime; /* 100 ns units since 1601 (CbPlatform_QuerySystemTime) */
    char typeName[CB_TYPE_NAME_LIMIT + 1];
    char name[CB_OBJECT_NAME_LIMIT + 1]; /* the last part of its path; "\" for the root */
} CbObjectInfo;

/* Starts and stops the object manager. Calls nest: the last KeShutdown destroys the namespace and closes every
   handle. */
CB_API CbStatus CB_CALL KeInitialize(void);
CB_API CbStatus CB_CALL KeShutdown(void);
CB_API CbStatus CB_CALL KeGetVersion(uint32_t* version);

/* Registers an object type, owned by the component `ownerBinary` ("Formats.Windows.dll"); it appears as
   \ObjectTypes\<typeName>. */
CB_API CbStatus CB_CALL ObRegisterObjectType(const char* typeName, const char* ownerBinary);

/* Creates an object of a registered type at `path` (its parent must exist) and opens a handle to it. */
CB_API CbStatus CB_CALL ObCreateObject(const char* path, const char* typeName, uint32_t flags, CbHandle* handle);
CB_API CbStatus CB_CALL ObOpenObject(const char* path, CbHandle* handle);
CB_API CbStatus CB_CALL ObDuplicateHandle(CbHandle handle, CbHandle* duplicate);
CB_API CbStatus CB_CALL ObCloseHandle(CbHandle handle);
/* Clears CB_OBJECT_PERMANENT: the object goes when its last handle closes and its last child goes. */
CB_API CbStatus CB_CALL ObMakeTemporary(CbHandle handle);

CB_API CbStatus CB_CALL ObQueryObject(CbHandle handle, CbObjectInfo* info);
CB_API CbStatus CB_CALL ObQueryObjectByPath(const char* path, CbObjectInfo* info);
/* The object's full path. `required` gets the size the path needs, with its terminator; when `capacity` is smaller
   the call returns CB_STATUS_BUFFER_TOO_SMALL. */
CB_API CbStatus CB_CALL ObQueryObjectPath(CbHandle handle, char* path, size_t capacity, size_t* required);

/* The name of the child at `index`, in name order; CB_STATUS_NO_MORE_ENTRIES past the last. `required` as above. */
CB_API CbStatus CB_CALL ObEnumerateDirectory(CbHandle handle, uint32_t index, char* name, size_t capacity,
                                                  size_t* required);

/* Drivers (CbDriver.h). IoLoadDriver loads a driver DLL by path and calls its entry point;
   IoRegisterDriver takes an entry point already in the process. Either way the driver appears as
   \Drivers\<its name>. */
CB_API CbStatus CB_CALL IoRegisterDriver(CbDriverEntryRoutine entry);
CB_API CbStatus CB_CALL IoLoadDriver(const char* path);

/* Reads the file at `path` (UTF-8), asks every driver which of them it belongs to, and opens it in that driver as
   \Modules\<file name>; `flags` 0, CB_OBJECT_PERMANENT, CB_OBJECT_UNIQUE_NAME or both. CB_STATUS_INVALID_IMAGE_FORMAT when no driver claims it. */
CB_API CbStatus CB_CALL IoOpenImage(const char* path, uint32_t flags, CbHandle* module);
/* The same for a file that is in memory: `name` is its file name. Core keeps a copy of the bytes. */
CB_API CbStatus CB_CALL IoOpenImageBytes(const char* name, const void* bytes, size_t size, uint32_t flags,
                                              CbHandle* module);

/* Requests on an open module, answered by its driver. Enumerations end with CB_STATUS_NO_MORE_ENTRIES. */
CB_API CbStatus CB_CALL IoQueryImage(CbHandle module, CbImageInfo* info);
CB_API CbStatus CB_CALL IoEnumerateSections(CbHandle module, uint32_t index, CbSectionInfo* section);
CB_API CbStatus CB_CALL IoReadImage(CbHandle module, uint64_t address, void* buffer, size_t size,
                                         size_t* bytesRead);
CB_API CbStatus CB_CALL IoEnumerateFunctions(CbHandle module, uint32_t index, CbFunctionInfo* function);
/* What the module imports, where it is relocated, and its resources; CB_STATUS_NOT_IMPLEMENTED when its driver has
   no such request. */
CB_API CbStatus CB_CALL IoEnumerateImports(CbHandle module, uint32_t index, CbImportInfo* import);
CB_API CbStatus CB_CALL IoEnumerateRelocations(CbHandle module, uint32_t index, CbRelocationInfo* relocation);
CB_API CbStatus CB_CALL IoEnumerateResources(CbHandle module, uint32_t index, CbResourceInfo* resource);

/* The name of the driver that serves an open module or volume ("Formats.Windows.dll"). `required` gets the size the
   name takes with its NUL; CB_STATUS_BUFFER_TOO_SMALL when `capacity` is less. */
CB_API CbStatus CB_CALL IoQueryDriverName(CbHandle object, char* name, size_t capacity, size_t* required);

/* Volumes (CbDriver.h): opens the index-th volume of a file as \Volumes\<file name> (":<index>" after it for any but
   the first), through the driver most sure of it. CB_STATUS_INVALID_IMAGE_FORMAT when none claims the file;
   CB_STATUS_NO_MORE_ENTRIES when it holds fewer volumes. */
CB_API CbStatus CB_CALL IoOpenVolume(const char* path, uint32_t index, uint32_t flags, CbHandle* volume);
CB_API CbStatus CB_CALL IoQueryVolume(CbHandle volume, CbVolumeInfo* info);
CB_API CbStatus CB_CALL IoEnumerateEntries(CbHandle volume, uint32_t index, CbEntryInfo* entry);
CB_API CbStatus CB_CALL IoReadEntry(CbHandle volume, uint32_t index, uint64_t offset, void* buffer, size_t size,
                                         size_t* bytesRead);

CB_EXTERN_C_END

#endif /* CB_CORE_H */
