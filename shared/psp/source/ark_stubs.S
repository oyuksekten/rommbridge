	.set noreorder

#include "pspimport.s"

/* The one ARK-4 export the plugin uses (psp/source/pspos/entropy.cpp). NID from ARK-4 (commit 7c03c37)
 * libs/SystemCtrlForUser/SystemCtrlForUser.S, as the spike's ark_stubs.S; psp/tools/check_prx.py checks it. */
	IMPORT_START "SystemCtrlForUser",0x40090000
	IMPORT_FUNC  "SystemCtrlForUser",0xB364FBB4,sctrlKernelRand
