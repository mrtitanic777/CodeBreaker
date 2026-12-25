/* CbKnowledge.h: Core.dll's Cm functions: the knowledge base, what CodeBreaker knows about every platform and program.

   A piece of knowledge is (platform, kind, key) with a value: ("win32", "prototype", "GetDlgItem"). The kernel keeps a value as
   the bytes its caller made, with the digest the caller gives, and never looks inside. A body is a function's code by its digest;
   a name given to one holds in every module with that body. A base appears as \Knowledge\<name> and closes with its last
   handle. Any thread may call; readers do not wait for each other. */
#ifndef CB_KNOWLEDGE_H
#define CB_KNOWLEDGE_H

#include "CbCore.h"

CB_EXTERN_C_BEGIN

typedef struct CbKnowledgeRequest {
    uint32_t size;        /* the caller sets sizeof(CbKnowledgeRequest) */
    uint32_t objectFlags; /* 0, CB_OBJECT_PERMANENT, CB_OBJECT_UNIQUE_NAME or both */
    const char* name;     /* its name in \Knowledge (UTF-8) */
    const char* file;     /* the base's file, made when there is none (UTF-8) */
} CbKnowledgeRequest;

#define CB_KNOWLEDGE_REMOVE ((uint32_t)0x00000001) /* CmWriteValues: take the piece away */

/* A piece, as given to the kernel or told by it. What a routine is told is good only during the call. */
typedef struct CbKnowledgeValue {
    uint32_t size;  /* sizeof(CbKnowledgeValue) */
    uint32_t flags; /* CB_KNOWLEDGE_REMOVE or 0 */
    const char* platform;
    const char* kind;
    const char* key;
    const void* value; /* NULL when told: the row is damaged */
    size_t valueSize;
    const char* digest;
    const char* source; /* what it was read or worked out from */
    const char* origin; /* "authored", "derived", "learned" or "given" */
    double made;        /* told only: seconds since 1970 */
} CbKnowledgeValue;

/* The pieces of a kind that came one way. */
typedef struct CbKnowledgeKindInfo {
    uint32_t size;
    const char* platform;
    const char* kind;
    const char* origin;
    const char* source; /* what the whole kind was made from */
    int64_t keyCount;
    int64_t bytes;
} CbKnowledgeKindInfo;

/* A function's body in a module. `name` and `source` may be NULL: it has none. */
typedef struct CbBodyInfo {
    uint32_t size; /* sizeof(CbBodyInfo) */
    const char* address;
    const char* digest;
    const char* name;
    const char* source;
} CbBodyInfo;

typedef struct CbBodyCounts {
    uint32_t size; /* the caller sets sizeof(CbBodyCounts) */
    int64_t recorded;
    int64_t distinct;
    int64_t inSeveralModules;
    int64_t copies;  /* the functions that are copies of such a body */
    int64_t modules; /* with a digest: the modules that have that body */
} CbBodyCounts;

/* Routines the kernel calls back before the function they were given to returns. They must not throw. */
typedef void(CB_CALL* CbKnowledgeValueRoutine)(void* context, const CbKnowledgeValue* value);
typedef void(CB_CALL* CbKnowledgeKindRoutine)(void* context, const CbKnowledgeKindInfo* kind);
typedef void(CB_CALL* CbBodyRoutine)(void* context, const CbBodyInfo* body);
typedef void(CB_CALL* CbTextRoutine)(void* context, const char* text);

CB_API CbStatus CB_CALL CmOpenBase(const CbKnowledgeRequest* request, CbHandle* base);

/* Tells of one piece, or CB_STATUS_NOT_FOUND. */
CB_API CbStatus CB_CALL CmReadValue(CbHandle base, const char* platform, const char* kind, const char* key,
                                    CbKnowledgeValueRoutine routine, void* context);
/* Tells of a kind's pieces: a whole make's in its order, then the others in the order they came. `platform` and `kind` NULL:
   every piece. `origin` (may be NULL): only those. */
CB_API CbStatus CB_CALL CmEnumerateValues(CbHandle base, const char* platform, const char* kind, const char* origin,
                                          CbKnowledgeValueRoutine routine, void* context);
/* Writes or takes away pieces, in order: all or none. */
CB_API CbStatus CB_CALL CmWriteValues(CbHandle base, const CbKnowledgeValue* values, size_t count);
/* Makes a whole kind again under `stamp`: its authored and derived pieces are replaced, learned and given ones stay. */
CB_API CbStatus CB_CALL CmReplaceKind(CbHandle base, const char* platform, const char* kind, const char* stamp, const char* source,
                                      const CbKnowledgeValue* values, size_t count);
/* The stamp a kind was made under, or CB_STATUS_NOT_FOUND. */
CB_API CbStatus CB_CALL CmQueryStamp(CbHandle base, const char* platform, const char* kind, CbTextRoutine routine, void* context);
CB_API CbStatus CB_CALL CmSetStamp(CbHandle base, const char* platform, const char* kind, const char* stamp, const char* source);
/* A piece's digest; with `key` NULL, one over every piece of the kind. CB_STATUS_NOT_FOUND when there is nothing. */
CB_API CbStatus CB_CALL CmQueryDigest(CbHandle base, const char* platform, const char* kind, const char* key, CbTextRoutine routine,
                                      void* context);
/* Every kind of a platform (NULL: of all), once for each way its pieces came. */
CB_API CbStatus CB_CALL CmEnumerateKinds(CbHandle base, const char* platform, CbKnowledgeKindRoutine routine, void* context);
/* A small note kept by name. */
CB_API CbStatus CB_CALL CmQueryMark(CbHandle base, const char* what, CbTextRoutine routine, void* context);
CB_API CbStatus CB_CALL CmSetMark(CbHandle base, const char* what, const char* mark);

CB_API CbStatus CB_CALL CmRegisterModule(CbHandle base, const char* module, const char* name, const char* platform);
/* The bodies of a module, in place of those it had. */
CB_API CbStatus CB_CALL CmSetBodies(CbHandle base, const char* module, const CbBodyInfo* bodies, size_t count);
CB_API CbStatus CB_CALL CmEnumerateBodies(CbHandle base, const char* module, CbBodyRoutine routine, void* context);
/* Gives bodies names, by digest (`address` is not read): all or none. */
CB_API CbStatus CB_CALL CmNameBodies(CbHandle base, const CbBodyInfo* names, size_t count);
/* The name given to a body, else the one every module that names it agrees on, else CB_STATUS_NOT_FOUND. */
CB_API CbStatus CB_CALL CmQueryBodyName(CbHandle base, const char* digest, CbBodyRoutine routine, void* context);
/* The names a module's bodies have by hand or from other modules, by address. `module` NULL: every name given by hand. */
CB_API CbStatus CB_CALL CmEnumerateBodyNames(CbHandle base, const char* module, CbBodyRoutine routine, void* context);
/* `digest` NULL: the counts of the whole base; else only `modules`. */
CB_API CbStatus CB_CALL CmQueryBodyCounts(CbHandle base, const char* digest, CbBodyCounts* counts);

CB_EXTERN_C_END

#endif /* CB_KNOWLEDGE_H */
