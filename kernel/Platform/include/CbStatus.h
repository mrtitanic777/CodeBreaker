/* CbStatus.h: the one registry of status codes (RULES.md, rule 7). NT-style values: 0x0... success,
   0x8... a warning, 0xC... an error. A warning is negative, so CB_FAILED is true for it, as NT_SUCCESS is false:
   CB_STATUS_NO_MORE_ENTRIES ends an enumeration. Add a code here, once, and to the name table in
   src/StatusNames.cpp. Never renumber a code. */
#ifndef CB_STATUS_H
#define CB_STATUS_H

#include "CbAbi.h"

#define CB_STATUS_SUCCESS ((CbStatus)0x00000000)
#define CB_STATUS_NO_MORE_ENTRIES ((CbStatus)0x8000001A)
#define CB_STATUS_UNSUCCESSFUL ((CbStatus)0xC0000001) /* what was asked for was tried and could not be done */
#define CB_STATUS_NOT_IMPLEMENTED ((CbStatus)0xC0000002)
#define CB_STATUS_INVALID_HANDLE ((CbStatus)0xC0000008)
#define CB_STATUS_INVALID_PARAMETER ((CbStatus)0xC000000D)
#define CB_STATUS_END_OF_FILE ((CbStatus)0xC0000011)
#define CB_STATUS_NO_MEMORY ((CbStatus)0xC0000017)
#define CB_STATUS_BUFFER_TOO_SMALL ((CbStatus)0xC0000023)
#define CB_STATUS_OBJECT_TYPE_MISMATCH ((CbStatus)0xC0000024)
#define CB_STATUS_OBJECT_NAME_INVALID ((CbStatus)0xC0000033)
#define CB_STATUS_OBJECT_NAME_NOT_FOUND ((CbStatus)0xC0000034)
#define CB_STATUS_OBJECT_NAME_COLLISION ((CbStatus)0xC0000035)
#define CB_STATUS_OBJECT_PATH_NOT_FOUND ((CbStatus)0xC000003A)
#define CB_STATUS_IO_ERROR ((CbStatus)0xC0000185)
#define CB_STATUS_NOT_INITIALIZED ((CbStatus)0xC0000300)
#define CB_STATUS_FILE_NOT_FOUND ((CbStatus)0xC000000F)
#define CB_STATUS_CANCELLED ((CbStatus)0xC0000120) /* stopped because the caller asked for it */
#define CB_STATUS_SYMBOL_NOT_FOUND ((CbStatus)0xC0000139)
#define CB_STATUS_UNHANDLED_EXCEPTION ((CbStatus)0xC0000144) /* what was asked for crashed; the kernel goes on */
#define CB_STATUS_REVISION_MISMATCH ((CbStatus)0xC0000059)
#define CB_STATUS_INVALID_IMAGE_FORMAT ((CbStatus)0xC000007B)
#define CB_STATUS_NOT_FOUND ((CbStatus)0xC0000225) /* nothing is kept under that key */
#define CB_STATUS_FILE_TOO_LARGE ((CbStatus)0xC0000904)

#endif /* CB_STATUS_H */
