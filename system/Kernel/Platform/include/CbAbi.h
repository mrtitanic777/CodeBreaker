/* CbAbi.h: the conventions of the C ABI every CodeBreaker binary exports (system/RULES.md, rule 4). */
#ifndef CB_ABI_H
#define CB_ABI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#define CB_EXTERN_C_BEGIN extern "C" {
#define CB_EXTERN_C_END }
#else
#define CB_EXTERN_C_BEGIN
#define CB_EXTERN_C_END
#endif

/* On Windows the exports and their ordinals come from the .def file the build writes from component.json; elsewhere
   an exported function is marked visible. */
#if defined(_WIN32)
#define CB_API
#define CB_CALL __cdecl
#else
#define CB_API __attribute__((visibility("default")))
#define CB_CALL
#endif

/* A status: zero or positive succeeded, negative failed. The codes are in CbStatus.h. */
typedef int32_t CbStatus;

#define CB_SUCCEEDED(status) ((status) >= 0)
#define CB_FAILED(status) ((status) < 0)

#endif /* CB_ABI_H */
