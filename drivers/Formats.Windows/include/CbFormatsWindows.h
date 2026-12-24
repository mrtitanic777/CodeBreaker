/* CbFormatsWindows.h: Formats.Windows.dll, the driver of the Windows family's formats: PE (32- and 64-bit Windows
   programs and DLLs) and NE (Windows 1.x to 3.x, and 16-bit Windows 95 modules). Its one export is its entry point;
   everything else goes through Core (CbCore_OpenImage and the requests of CbDriver.h). */
#ifndef CB_FORMATS_WINDOWS_H
#define CB_FORMATS_WINDOWS_H

#include "CbDriver.h"

CB_EXTERN_C_BEGIN

/* Fills `dispatch` (CbDriverDispatch.size set by the caller) with the Windows family driver's requests. */
CB_API CbStatus CB_CALL CbFormatsWindows_DriverEntry(CbDriverDispatch* dispatch);

CB_EXTERN_C_END

#endif /* CB_FORMATS_WINDOWS_H */
