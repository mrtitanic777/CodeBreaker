/* CbCache.h: Core.dll's Cc functions: results kept on disk, each under a hash of everything it was made from.

   A cache keeps results by kind ("objects", "decompiled") and key. A kind's results are made by one generation of the code
   that makes them; results of another generation of a kind in the state folder are dropped when the kind is first used. The
   shared folder holds what every checkout can use. Both folders are held under a limit: past it, the results used longest
   ago go first. Any thread may call; two kinds never wait for each other. A cache appears as \Caches\<name> and closes with
   its last handle. */
#ifndef CB_CACHE_H
#define CB_CACHE_H

#include "CbCore.h"

CB_EXTERN_C_BEGIN

typedef struct CbCacheRequest {
    uint32_t size;            /* the caller sets sizeof(CbCacheRequest) */
    uint32_t objectFlags;     /* 0, CB_OBJECT_PERMANENT, CB_OBJECT_UNIQUE_NAME or both */
    const char* name;         /* its name in \Caches (UTF-8) */
    const char* stateFolder;  /* results of this checkout (UTF-8) */
    const char* sharedFolder; /* results every checkout may use (UTF-8); "": none */
    uint64_t stateLimit;      /* bytes on disk */
    uint64_t sharedLimit;
} CbCacheRequest;

#define CB_CACHE_KIND_SHARED ((uint32_t)0x00000001) /* kept in the shared folder */
#define CB_CACHE_OWN_LIMIT UINT64_MAX               /* CcHoldLimit: the limit the cache was opened with */

typedef struct CbCacheGeneration {
    const char* name;
    uint32_t isCurrent; /* CcPruneCache leaves it */
} CbCacheGeneration;

/* One kind, as a routine is told of it: good only during the call. */
typedef struct CbCacheKindInfo {
    uint32_t size;
    uint32_t flags; /* CB_CACHE_KIND_* */
    const char* name;
    uint64_t bytes; /* on disk, every generation */
    uint64_t resultCount;
    uint64_t foundCount; /* lookups since the cache was opened */
    uint64_t missedCount;
    const char* current; /* the generation of a declared kind, or NULL */
    const CbCacheGeneration* generations;
    size_t generationCount;
} CbCacheKindInfo;

/* Routines the kernel calls back before the function they were given to returns. They must not throw or call it again. */
typedef void(CB_CALL* CbCacheResultRoutine)(void* context, const void* data, size_t size);
typedef void(CB_CALL* CbCacheKindRoutine)(void* context, const CbCacheKindInfo* kind);

CB_API CbStatus CB_CALL CcOpenCache(const CbCacheRequest* request, CbHandle* cache);
/* Says how a kind is kept, before its first use (later, nothing changes). `generation`: any text that changes with the code
   that makes the results; "": one generation. */
CB_API CbStatus CB_CALL CcDeclareKind(CbHandle cache, const char* kind, uint32_t flags, const char* generation);

/* Gives the result kept under `key` to `routine`, or CB_STATUS_NOT_FOUND. `schema`: the layout it was written with; a result
   of another layout, or a damaged one, is not found. */
CB_API CbStatus CB_CALL CcReadResult(CbHandle cache, const char* kind, const char* key, uint32_t schema,
                                     CbCacheResultRoutine routine, void* context);
/* Keeps a result. One that cannot be written is only not kept: that is no error. */
CB_API CbStatus CB_CALL CcWriteResult(CbHandle cache, const char* kind, const char* key, uint32_t schema, const void* data,
                                      size_t size);
/* Results of a kind written between the two are kept in one go: for many written one after the other, with nothing slow between
   them (another process writing the kind waits). Pairs may be nested; every begin needs its end. */
CB_API CbStatus CB_CALL CcBeginWrites(CbHandle cache, const char* kind);
CB_API CbStatus CB_CALL CcEndWrites(CbHandle cache, const char* kind);
/* Where a tool that writes its own file puts the result (UTF-8). `required` gets the size with the terminator. */
CB_API CbStatus CB_CALL CcQueryResultPath(CbHandle cache, const char* kind, const char* key, char* path, size_t capacity,
                                          size_t* required);

/* Brings both folders under their limits, the state folder's being `stateLimit`; `freed` (may be NULL) gets the bytes. */
CB_API CbStatus CB_CALL CcHoldLimit(CbHandle cache, uint64_t stateLimit, uint64_t* freed);
/* What is on disk, kind by kind: the state folder's, then the shared folder's. */
CB_API CbStatus CB_CALL CcEnumerateKinds(CbHandle cache, CbCacheKindRoutine routine, void* context);
/* The kinds looked in since the cache was opened: only name, foundCount and missedCount. */
CB_API CbStatus CB_CALL CcEnumerateLookups(CbHandle cache, CbCacheKindRoutine routine, void* context);
/* Drops the state folder's results of other generations and holds the limits; the routine is told what went. */
CB_API CbStatus CB_CALL CcPruneCache(CbHandle cache, CbCacheKindRoutine routine, void* context);
/* Empties the state folder. */
CB_API CbStatus CB_CALL CcClearCache(CbHandle cache, uint64_t* freed);
/* Closes the cache's files until they are next used. */
CB_API CbStatus CB_CALL CcCloseFiles(CbHandle cache);

CB_EXTERN_C_END

#endif /* CB_CACHE_H */
