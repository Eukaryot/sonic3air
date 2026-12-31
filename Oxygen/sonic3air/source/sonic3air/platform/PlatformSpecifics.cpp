/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "sonic3air/pch.h"
#include "sonic3air/platform/PlatformSpecifics.h"
#include "sonic3air/data/SharedDatabase.h"

#include "oxygen/platform/PlatformFunctions.h"

#if defined(PLATFORM_VITA)
	#include <vitasdk.h>
	#include <vitaGL.h>
	#include "sonic3air/platform/vita/trophies.h"
	#include "oxygen/drawing/gxm/GxmDevice.h"

	// "vita-elf-create" needs about 5 KB between code and data, and fails with "segment 1 overlaps" if the code happens to end right before a 64 KB boundary
	//  -> If that error comes up, change the size of this unused block by 8 KB
	extern "C" const char vitaSegmentPadding[0x2000] = { 1 };
#endif


#if defined(PLATFORM_VITA)
// Present an otherwise empty frame, so that system dialogs get updated and drawn
extern "C" void presentDialogFrame()
{
	if (GxmDevice::isActive())
		GxmDevice::instance().present();
	else
		vglSwapBuffers(GL_TRUE);
}
#endif


namespace
{
#if defined(PLATFORM_VITA)
	int init_msg_dialog(const char* msg)
	{
		SceMsgDialogUserMessageParam msg_param;
		memset(&msg_param, 0, sizeof(msg_param));
		msg_param.buttonType = SCE_MSG_DIALOG_BUTTON_TYPE_OK;
		msg_param.msg = (SceChar8*)msg;

		SceMsgDialogParam param;
		sceMsgDialogParamInit(&param);
		_sceCommonDialogSetMagicNumber(&param.commonParam);
		param.mode = SCE_MSG_DIALOG_MODE_USER_MSG;
		param.userMsgParam = &msg_param;

		return sceMsgDialogInit(&param);
	}

	void warning(const char* msg)
	{
		init_msg_dialog(msg);

		while (sceMsgDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED)
		{
			presentDialogFrame();
		}
		sceMsgDialogTerm();
	}

	void fatal_error(const char* msg)
	{
		vglInit(0);
		warning(msg);
		sceKernelExitProcess(0);
		while (1);
	}

	// IDs as defined in the trophy pack (TROPHY.TRP); ID 0 is the platinum trophy
	uint32 getTrophyId(uint32 achievementId)
	{
		switch (achievementId)
		{
			case SharedDatabase::Achievement::ACHIEVEMENT_300_RINGS:					return 1;
			case SharedDatabase::Achievement::ACHIEVEMENT_DOUBLE_INVINCIBILITY:		return 2;
			case SharedDatabase::Achievement::ACHIEVEMENT_CONTINUES:					return 3;
			case SharedDatabase::Achievement::ACHIEVEMENT_GOING_HYPER:					return 4;
			case SharedDatabase::Achievement::ACHIEVEMENT_SCORE:						return 5;
			case SharedDatabase::Achievement::ACHIEVEMENT_ELECTROCUTE:					return 6;
			case SharedDatabase::Achievement::ACHIEVEMENT_LONGPLAY:					return 7;
			case SharedDatabase::Achievement::ACHIEVEMENT_BS_PERFECT:					return 8;
			case SharedDatabase::Achievement::ACHIEVEMENT_GS_EXIT_TOP:					return 9;
			case SharedDatabase::Achievement::ACHIEVEMENT_SM_JACKPOT:					return 10;
			case SharedDatabase::Achievement::ACHIEVEMENT_AIZ_TIMEATTACK:				return 11;
			case SharedDatabase::Achievement::ACHIEVEMENT_MGZ_GIANTRINGS:				return 12;
			case SharedDatabase::Achievement::ACHIEVEMENT_ICZ_SNOWBOARDING:			return 13;
			case SharedDatabase::Achievement::ACHIEVEMENT_ICZ_KNUX_SUNRISE:			return 14;
			case SharedDatabase::Achievement::ACHIEVEMENT_LBZ_STAY_DRY:				return 15;
			case SharedDatabase::Achievement::ACHIEVEMENT_MHZ_OPEN_MONITORS:			return 16;
			case SharedDatabase::Achievement::ACHIEVEMENT_FBZ_FREE_ANIMALS:			return 17;
			case SharedDatabase::Achievement::ACHIEVEMENT_SSZ_DECOYS:					return 18;
			default: return 0;
		}
	}

	int file_exists(const char* path)
	{
		SceIoStat stat;
		return sceIoGetstat(path, &stat) >= 0;
	}
#endif
}


void PlatformSpecifics::platformStartup()
{
#if defined(PLATFORM_VITA)
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);

	// Use sceGXM directly, except if vitaGL is explicitly requested as a fallback by creating this file
	//  -> The shader compiler is needed for vitaGL only, as the VPK already includes all compiled shaders for sceGXM
	if (file_exists("ux0:data/sonic3air/use_vitagl") || !GxmDevice::instance().startup())
	{
		if (!file_exists("ur0:/data/libshacccg.suprx") && !file_exists("ur0:/data/external/libshacccg.suprx"))
			fatal_error("Error: libshacccg.suprx is not installed.");
		vglInitExtended(0, 960, 544, 12 * 1024 * 1024, SCE_GXM_MULTISAMPLE_NONE);
	}

	// Initing trophy system
	SceIoStat st;
	int r = trophies_init();
	if (r < 0 && sceIoGetstat("ux0:data/sonic3air/trophies.chk", &st) < 0)
	{
		FILE* f = fopen("ux0:data/sonic3air/trophies.chk", "w");
		fclose(f);
		warning("This game features unlockable trophies but NoTrpDrm is not installed. If you want to be able to unlock trophies, please install it.");
	}

	PlatformFunctions::changeWorkingDirectory(L"ux0:/data/sonic3air");
#endif
}

void PlatformSpecifics::onAchievementUnlocked(uint32 achievementId)
{
#if defined(PLATFORM_VITA)
	const uint32 trophyId = getTrophyId(achievementId);
	if (trophyId != 0)
		trophies_unlock(trophyId);
#endif
}
