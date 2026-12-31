/* assert.h -- what must be true. Each time it is included, NDEBUG says anew whether it is checked. */
#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif
void _LIB_CALL _assert(void *text, void *file, unsigned line);
#ifdef __cplusplus
}
#endif

#undef assert
#ifdef NDEBUG
#define assert(it) ((void)0)
#else
#define assert(it) ((void)((it) || (_assert(#it, __FILE__, __LINE__), 0)))
#endif
