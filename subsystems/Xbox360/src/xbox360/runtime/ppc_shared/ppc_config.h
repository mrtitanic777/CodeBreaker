#pragma once
#ifndef PPC_CONFIG_H_INCLUDED
#define PPC_CONFIG_H_INCLUDED

// The runtime's view of the recompiled code: ppc_context.h (the same registers for every title) and the shared indirect-call
// table. No module's image constants (PPC_IMAGE_BASE, PPC_CODE_BASE...) are visible here: the runtime gets them per module
// from modules.h.

#include "ppc_lookup.h"

#endif
