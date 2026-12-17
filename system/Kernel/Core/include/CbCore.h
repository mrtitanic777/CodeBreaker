/* CbCore.h: Core.dll, the kernel: the object manager and its namespace. */
#ifndef CB_CORE_H
#define CB_CORE_H

#include "CbAbi.h"
#include "CbObjectTypes.h"
#include "CbStatus.h"

CB_EXTERN_C_BEGIN

/* A handle to an open object; 0 is never a valid handle. */
typedef uint32_t CbHandle;
#define CB_INVALID_HANDLE ((CbHandle)0)

/* The version CbCore_GetVersion reports: major in the high 16 bits, minor in the low. */
#define CB_CORE_VERSION ((uint32_t)0x00000001)

/* Object flags. A permanent object stays in the namespace with no handle open. */
#define CB_OBJECT_PERMANENT ((uint32_t)0x00000001)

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

/* Starts and stops the object manager. Calls nest: the last CbCore_Shutdown destroys the namespace and closes every
   handle. */
CB_API CbStatus CB_CALL CbCore_Initialize(void);
CB_API CbStatus CB_CALL CbCore_Shutdown(void);
CB_API CbStatus CB_CALL CbCore_GetVersion(uint32_t* version);

/* Registers an object type, owned by the component `ownerBinary` ("Formats.PE.dll"); it appears as
   \ObjectTypes\<typeName>. */
CB_API CbStatus CB_CALL CbCore_RegisterObjectType(const char* typeName, const char* ownerBinary);

/* Creates an object of a registered type at `path` (its parent must exist) and opens a handle to it. */
CB_API CbStatus CB_CALL CbCore_CreateObject(const char* path, const char* typeName, uint32_t flags, CbHandle* handle);
CB_API CbStatus CB_CALL CbCore_OpenObject(const char* path, CbHandle* handle);
CB_API CbStatus CB_CALL CbCore_DuplicateHandle(CbHandle handle, CbHandle* duplicate);
CB_API CbStatus CB_CALL CbCore_CloseHandle(CbHandle handle);
/* Clears CB_OBJECT_PERMANENT: the object goes when its last handle closes and its last child goes. */
CB_API CbStatus CB_CALL CbCore_MakeTemporary(CbHandle handle);

CB_API CbStatus CB_CALL CbCore_QueryObject(CbHandle handle, CbObjectInfo* info);
CB_API CbStatus CB_CALL CbCore_QueryObjectByPath(const char* path, CbObjectInfo* info);
/* The object's full path. `required` gets the size the path needs, with its terminator; when `capacity` is smaller
   the call returns CB_STATUS_BUFFER_TOO_SMALL. */
CB_API CbStatus CB_CALL CbCore_QueryObjectPath(CbHandle handle, char* path, size_t capacity, size_t* required);

/* The name of the child at `index`, in name order; CB_STATUS_NO_MORE_ENTRIES past the last. `required` as above. */
CB_API CbStatus CB_CALL CbCore_EnumerateDirectory(CbHandle handle, uint32_t index, char* name, size_t capacity,
                                                  size_t* required);

CB_EXTERN_C_END

#endif /* CB_CORE_H */
