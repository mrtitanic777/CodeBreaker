/* CbFormatsConsoles.h: Formats.Consoles.dll, the driver of the consoles' programs: cartridge images and console
   executables, each through its console's adapter (the NES, the Game Boy ... src/driver/). Its one export is its entry
   point; everything else goes through Core (CbCore_OpenImage and the requests of CbDriver.h). */
#ifndef CB_FORMATS_CONSOLES_H
#define CB_FORMATS_CONSOLES_H

#include "CbDriver.h"

CB_EXTERN_C_BEGIN

/* Fills `dispatch` (CbDriverDispatch.size set by the caller) with the consoles driver's requests. */
CB_API CbStatus CB_CALL CbFormatsConsoles_DriverEntry(CbDriverDispatch* dispatch);

CB_EXTERN_C_END

#endif /* CB_FORMATS_CONSOLES_H */
