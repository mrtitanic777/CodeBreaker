/* CbDotNet.h: DotNet.dll, CodeBreaker's .NET: the decompiler (ILSpy, ported), the C# writer and the reader of an
   assembly's tables. The program loads it when a .NET program or C# output is first asked for. C++ callers use
   dotnet_client/dotnet_client.hpp, which is these functions with C++ types.

   Every function hands its answer to a sink, piece by piece, in the order given with it; a piece's bytes are valid
   only during that call. A function that fails returns a negative status after two pieces: CB_DOTNET_FAILURE_KIND (the
   error's type, "FormatError") and CB_DOTNET_FAILURE_TEXT. Text is UTF-8 and has no terminator. The functions may be
   called from several threads at once. */
#ifndef CB_DOTNET_H
#define CB_DOTNET_H

#include "CbAbi.h"
#include "CbStatus.h"

CB_EXTERN_C_BEGIN

/* The version CbDotNet_QueryVersion reports: a caller made for another major version (the high 16 bits) does not call on. */
#define CB_DOTNET_VERSION ((uint32_t)0x00010000)

/* What a piece is. */
#define CB_DOTNET_FAILURE_KIND ((uint32_t)1)
#define CB_DOTNET_FAILURE_TEXT ((uint32_t)2)
#define CB_DOTNET_OUTPUT ((uint32_t)10)         /* RunDecompiler: what it writes to the standard output */
#define CB_DOTNET_ERROR_OUTPUT ((uint32_t)11)   /* ... and to the standard error */
#define CB_DOTNET_FILE_NAME ((uint32_t)20)      /* WriteCSharp: a file, its name and then its text */
#define CB_DOTNET_FILE_TEXT ((uint32_t)21)
#define CB_DOTNET_DECLINED_WHERE ((uint32_t)22) /* ... and what it declined: where, what kind of construct, why */
#define CB_DOTNET_DECLINED_KIND ((uint32_t)23)
#define CB_DOTNET_DECLINED_WHY ((uint32_t)24)
#define CB_DOTNET_ASSEMBLY_NAME ((uint32_t)30)
#define CB_DOTNET_REFERENCE_NAME ((uint32_t)31)
#define CB_DOTNET_TYPE_NAMESPACE ((uint32_t)32) /* a type: its namespace (may be empty) and then its name */
#define CB_DOTNET_TYPE_NAME ((uint32_t)33)
#define CB_DOTNET_RESOURCE_NAME ((uint32_t)40)  /* a resource, then its bytes; a resource kept elsewhere has none */
#define CB_DOTNET_RESOURCE_BYTES ((uint32_t)41)

typedef void(CB_CALL* CbDotNetSink)(void* context, uint32_t piece, const void* bytes, size_t size);

CB_API CbStatus CB_CALL CbDotNet_QueryVersion(uint32_t* version);

/* Runs the decompiler as ilspycmd's command line does, with the same options, files and exit codes. */
CB_API CbStatus CB_CALL CbDotNet_RunDecompiler(const char* const* arguments, uint32_t count, CbDotNetSink sink, void* context,
                                               int32_t* exitCode);

/* The runtime files a program restated from another language needs beside it: their names without ".cs", and their folder. */
typedef struct CbDotNetRuntimeFiles {
    uint32_t size; /* the caller sets sizeof(CbDotNetRuntimeFiles): newer fields are added at the end */
    uint32_t count;
    const char* const* names;
    const char* folder;
} CbDotNetRuntimeFiles;

/* Writes C# from L2 units: `units` is a JSON array of Unit documents (config/translate/l2.schema.json). `restated` is
   NULL, or the runtime files of Java units that were restated as C#'s (without it Java units are declined). */
CB_API CbStatus CB_CALL CbDotNet_WriteCSharp(const char* units, size_t size, const CbDotNetRuntimeFiles* restated, CbDotNetSink sink,
                                             void* context);

/* What DescribeAssembly is asked for, one or more; the answer comes in this order. */
#define CB_DOTNET_WANT_NAME ((uint32_t)1)
#define CB_DOTNET_WANT_REFERENCES ((uint32_t)2)
#define CB_DOTNET_WANT_TYPES ((uint32_t)4) /* the types that are not inside another */

/* Reads the assembly at `path`, or the one in `image` when that is not NULL (`path` is then only its name). */
CB_API CbStatus CB_CALL CbDotNet_DescribeAssembly(const char* path, const void* image, size_t imageSize, uint32_t wanted,
                                                  CbDotNetSink sink, void* context);

/* The resources of the assembly at `path`. */
CB_API CbStatus CB_CALL CbDotNet_ReadResources(const char* path, CbDotNetSink sink, void* context);

CB_EXTERN_C_END

#endif /* CB_DOTNET_H */
