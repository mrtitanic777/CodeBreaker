/* CbFormatsXbox.h: Formats.Xbox.dll, the driver of the Xbox family's programs: Xbox 360 XEX files, decoded (decrypted,
   decompressed) into the image the console loads. Its one export is its entry point; everything else goes through Core
   (CbCore_OpenImage and the requests of CbDriver.h). */
#ifndef CB_FORMATS_XBOX_H
#define CB_FORMATS_XBOX_H

#include "CbDriver.h"

CB_EXTERN_C_BEGIN

/* Fills `dispatch` (CbDriverDispatch.size set by the caller) with the Xbox family driver's requests. */
CB_API CbStatus CB_CALL CbFormatsXbox_DriverEntry(CbDriverDispatch* dispatch);

CB_EXTERN_C_END

#endif /* CB_FORMATS_XBOX_H */
