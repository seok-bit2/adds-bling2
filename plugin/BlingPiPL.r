// PiPL resource: tells Premiere / After Effects what this effect is.
// Global_OutFlags must match out_flags set in GlobalSetup (PF_OutFlag_DEEP_COLOR_AWARE = 0x02000000).
#include "AEConfig.h"
#include "AE_EffectVers.h"

#ifndef AE_OS_WIN
	#include <AE_General.r>
#endif

resource 'PiPL' (16000) {
	{
		Kind { AEEffect },
		Name { "ADD'S Bling 2" },
		Category { "ADD'S" },
#ifdef AE_OS_WIN
		CodeWin64X86 {"EffectMain"},
#else
		CodeMacIntel64 {"EffectMain"},
		CodeMacARM64 {"EffectMain"},
#endif
		AE_PiPL_Version { 2, 0 },
		AE_Effect_Spec_Version { PF_PLUG_IN_VERSION, PF_PLUG_IN_SUBVERS },
		AE_Effect_Version { 524289 },	/* PF_VERSION(1,0,0,DEVELOP,1) */
		AE_Effect_Info_Flags { 0 },
		AE_Effect_Global_OutFlags { 0x02000000 },
		AE_Effect_Global_OutFlags_2 { 0x00000000 },
		AE_Effect_Match_Name { "ADDS Bling2" },
		AE_Reserved_Info { 0 },
		AE_Effect_Support_URL { "https://addsfactory.com" }
	}
};
