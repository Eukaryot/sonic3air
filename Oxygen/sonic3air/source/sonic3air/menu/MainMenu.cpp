/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "sonic3air/pch.h"
#include "sonic3air/menu/MainMenu.h"
#include "sonic3air/menu/GameApp.h"
#include "sonic3air/menu/MenuBackground.h"
#include "sonic3air/menu/SharedResources.h"
#include "sonic3air/audio/AudioOut.h"
#include "sonic3air/data/SharedDatabase.h"
#include "sonic3air/ConfigurationImpl.h"
#include "sonic3air/Game.h"
#include "sonic3air/version.inc"

#include "oxygen/application/Application.h"
#include "oxygen/application/gameview/GameView.h"
#include "oxygen/application/input/InputManager.h"
#include "oxygen/engine/EngineMain.h"
#include "oxygen/engine/modding/ModManager.h"
#include "oxygen/helper/Utils.h"


namespace mainmenu
{
	enum Entry
	{
		NORMAL_GAME	= 0x01,
		ACT_SELECT	= 0x02,
		TIME_ATTACK	= 0x03,
		OPTIONS		= 0x10,
		EXTRAS		= 0x11,
		MODS		= 0x12,
		DEBUG_STAGE	= 0x13,
		EXIT		= 0xff
	};

	struct DebugStage
	{
		uint16 mCode;
		const char* mName;
	};
	static const DebugStage DEBUG_STAGES[] =
	{
		{ 0x0000, "ANGEL ISLAND 1" },		{ 0x0001, "ANGEL ISLAND 2" },
		{ 0x0100, "HYDROCITY 1" },			{ 0x0101, "HYDROCITY 2" },
		{ 0x0200, "MARBLE GARDEN 1" },		{ 0x0201, "MARBLE GARDEN 2" },
		{ 0x0300, "CARNIVAL NIGHT 1" },		{ 0x0301, "CARNIVAL NIGHT 2" },
		{ 0x0500, "ICECAP 1" },				{ 0x0501, "ICECAP 2" },
		{ 0x0600, "LAUNCH BASE 1" },		{ 0x0601, "LAUNCH BASE 2" },
		{ 0x0700, "MUSHROOM HILL 1" },		{ 0x0701, "MUSHROOM HILL 2" },
		{ 0x0400, "FLYING BATTERY 1" },		{ 0x0401, "FLYING BATTERY 2" },
		{ 0x0800, "SANDOPOLIS 1" },			{ 0x0801, "SANDOPOLIS 2" },
		{ 0x0900, "LAVA REEF 1" },			{ 0x0901, "LAVA REEF 2" },
		{ 0x1600, "LAVA REEF BOSS" },		{ 0x1601, "HIDDEN PALACE" },
		{ 0x0a00, "SKY SANCTUARY" },		{ 0x0a01, "SKY SANCTUARY (KNUX)" },
		{ 0x0b00, "DEATH EGG 1" },			{ 0x0b01, "DEATH EGG 2" },
		{ 0x1700, "DEATH EGG BOSS" },		{ 0x0c00, "DOOMSDAY" },
		{ 0x1300, "BONUS: GUMBALLS" },		{ 0x1400, "BONUS: GLOWING SPHERES" },	{ 0x1500, "BONUS: SLOT MACHINE" },
		{ 0x4000, "SPECIAL STAGE 1" },		{ 0x4001, "SPECIAL STAGE 2" },			{ 0x4002, "SPECIAL STAGE 3" },
		{ 0x4003, "SPECIAL STAGE 4" },		{ 0x4004, "SPECIAL STAGE 5" },			{ 0x4005, "SPECIAL STAGE 6" },
		{ 0x4006, "SPECIAL STAGE 7" },
		{ 0x4100, "SPECIAL STAGE 8" },		{ 0x4101, "SPECIAL STAGE 9" },			{ 0x4102, "SPECIAL STAGE 10" },
		{ 0x4103, "SPECIAL STAGE 11" },		{ 0x4104, "SPECIAL STAGE 12" },			{ 0x4105, "SPECIAL STAGE 13" },
		{ 0x4106, "SPECIAL STAGE 14" }
	};
	static const char* DEBUG_CHARACTERS[] = { "S+T", "SONIC", "TAILS", "KNUX" };

	bool isDebugStageSelectEnabled()
	{
	#if defined(PLATFORM_VITA)
		if (FTX::FileSystem->exists(L"ux0:data/sonic3air/debugmenu.enable"))
			return true;
	#endif
		return EngineMain::getDelegate().useDeveloperFeatures();
	}
}


MainMenu::MainMenu(MenuBackground& menuBackground) :
	mMenuBackground(&menuBackground)
{
	// Build up menu structure
	{
		mMenuEntries.reserve(6);
		mMenuEntries.addEntry("NORMAL GAME", mainmenu::NORMAL_GAME);
		mMenuEntries.addEntry("ACT SELECT",  mainmenu::ACT_SELECT);
		mMenuEntries.addEntry("TIME ATTACK", mainmenu::TIME_ATTACK);
		mMenuEntries.addEntry("OPTIONS",	 mainmenu::OPTIONS);
		mMenuEntries.addEntry("EXTRAS",		 mainmenu::EXTRAS);
		mMenuEntries.addEntry("MODS",		 mainmenu::MODS);

		// Only for debugging: Direct start of any stage
		if (mainmenu::isDebugStageSelectEnabled())
		{
			GameMenuEntry& entry = mMenuEntries.addEntry("DEBUG STAGE", mainmenu::DEBUG_STAGE);
			for (const mainmenu::DebugStage& stage : mainmenu::DEBUG_STAGES)
				entry.addOption(stage.mName, stage.mCode);
		}

	#if !defined(PLATFORM_ANDROID) && !defined(PLATFORM_IOS) && !defined(PLATFORM_WEB)
		mMenuEntries.addEntry("EXIT",		 mainmenu::EXIT);
	#endif
	}

	// Set defaults
	mMenuEntries.mSelectedEntryIndex = 0;
}

MainMenu::~MainMenu()
{
}

GameMenuBase::BaseState MainMenu::getBaseState() const
{
	switch (mState)
	{
		case State::APPEAR:				 return BaseState::FADE_IN;
		case State::SHOW:				 return BaseState::SHOW;
		case State::FADE_TO_TITLESCREEN: return BaseState::FADE_OUT;
		case State::FADE_TO_DATASELECT:	 return BaseState::FADE_OUT;
		case State::FADE_TO_SUBMENU:	 return BaseState::FADE_OUT;
		default:						 return BaseState::INACTIVE;
	}
}

void MainMenu::setBaseState(BaseState baseState)
{
	switch (baseState)
	{
		case BaseState::INACTIVE: mState = State::INACTIVE;  break;
		case BaseState::FADE_IN:  mState = State::APPEAR;  break;
		case BaseState::SHOW:	  mState = State::SHOW;  break;
		case BaseState::FADE_OUT: mState = State::FADE_TO_EXIT;  break;
	}
}

void MainMenu::onFadeIn()
{
	mState = State::APPEAR;

	mMenuBackground->showPreview(false);
	mMenuBackground->startTransition(MenuBackground::Target::SPLIT);

	AudioOut::instance().stopSoundContext(AudioOut::CONTEXT_INGAME + AudioOut::CONTEXT_MUSIC);

	// Play "Data Select" music inside this menu
	AudioOut::instance().setMenuMusic(0x2f);

	for (size_t i = 0; i < mMenuEntries.size(); ++i)
	{
		mMenuEntries[i].mAnimation.mVisibility = ((int)i == mMenuEntries.mSelectedEntryIndex) ? 1.0f : 0.0f;
	}

	// Check for unlocked secrets (needed when new game versions added secrets or reduced requirements)
	Game::instance().checkForUnlockedSecrets(true);
}

bool MainMenu::canBeRemoved()
{
	return (mState == State::INACTIVE && mVisibility <= 0.0f);
}

void MainMenu::initialize()
{
}

void MainMenu::deinitialize()
{
}

void MainMenu::keyboard(const rmx::KeyboardEvent& ev)
{
}

void MainMenu::update(float timeElapsed)
{
	GameMenuBase::update(timeElapsed);

	// Don't react to input during transitions
	if (mState == State::SHOW)
	{
		// Update menu entries
		const GameMenuEntries::UpdateResult result = mMenuEntries.update();
		if (result != GameMenuEntries::UpdateResult::NONE)
		{
			playMenuSound(0x5b);
		}

		if (!FTX::keyState(SDLK_LALT) && !FTX::keyState(SDLK_RALT))
		{
			const InputManager::ControllerScheme& keys = InputManager::instance().getController(0);
			const uint32 selectedData = mMenuEntries.selected().mData;

			if (keys.Start.justPressed() || keys.A.justPressed() || keys.X.justPressed())
			{
				switch (selectedData)
				{
					case mainmenu::NORMAL_GAME:
						triggerStartNormalGame();
						break;

					case mainmenu::ACT_SELECT:
						triggerStartActSelect();
						break;

					case mainmenu::TIME_ATTACK:
						openTimeAttack();
						break;

					case mainmenu::OPTIONS:
						openOptions();
						break;

					case mainmenu::EXTRAS:
						openExtras();
						break;

					case mainmenu::MODS:
						openMods();
						break;

					case mainmenu::DEBUG_STAGE:
						playMenuSound(0x63);
						mState = State::FADE_TO_DEBUGSTAGE;
						GameApp::instance().getGameView().startFadingOut();
						break;

					case mainmenu::EXIT:
						exitGame();
						break;
				}
			}
			else if (selectedData == mainmenu::DEBUG_STAGE && result == GameMenuEntries::UpdateResult::NONE && (keys.Left.justPressed() || keys.Right.justPressed()))
			{
				// Already at the first or last stage, so wrap around
				GameMenuEntry& entry = mMenuEntries.selected();
				entry.mSelectedIndex = keys.Left.justPressed() ? (entry.mOptions.size() - 1) : 0;
				playMenuSound(0x5b);
			}
			else if (selectedData == mainmenu::DEBUG_STAGE && keys.Y.justPressed())
			{
				playMenuSound(0x5b);
				mDebugStageCharacters = (mDebugStageCharacters + 1) % 4;
			}
			else if (keys.B.justPressed() || keys.Back.justPressed())
			{
				mState = State::FADE_TO_TITLESCREEN;
				GameApp::instance().getGameView().startFadingOut();
			}
		}
	}

	// Update animation
	{
		const float maxStep = timeElapsed * 10.0f;
		for (size_t i = 0; i < mMenuEntries.size(); ++i)
		{
			const float target = ((int)i == mMenuEntries.mSelectedEntryIndex) ? 1.0f : 0.0f;
			mMenuEntries[i].mAnimation.mVisibility += clamp(target - mMenuEntries[i].mAnimation.mVisibility, -maxStep, maxStep);
		}
	}

	if (mState == State::APPEAR)
	{
		if (updateFadeIn(timeElapsed * 4.0f))
		{
			mState = State::SHOW;
		}
	}
	else if (mState > State::SHOW)
	{
		if (updateFadeOut(timeElapsed * 4.0f))
		{
			switch (mState)
			{
				case State::FADE_TO_TITLESCREEN:
					mMenuBackground->setGameStartedMenu();
					GameApp::instance().openTitleScreen();
					break;

				case State::FADE_TO_DATASELECT:
					startNormalGame();
					break;

				case State::FADE_TO_ACTSELECT:
					openActSelectMenu();
					break;

				case State::FADE_TO_DEBUGSTAGE:
					Game::instance().startIntoStage((uint16)mMenuEntries.selected().selected().mValue, mDebugStageCharacters);
					GameApp::instance().onStartGame();
					mMenuBackground->setGameStartedMenu();
					break;

				case State::FADE_TO_EXIT:
					FTX::System->quit();
					break;

				default:
					break;
			}
			mState = State::INACTIVE;
		}
	}
}

void MainMenu::render()
{
	GuiBase::render();

	Drawer& drawer = EngineMain::instance().getDrawer();

	static const int POSITION_Y[] = { 31, 58, 85,  125, 146, 167,  195 };
	static const int POSITION_Y_DEBUG[] = { 31, 58, 85,  118, 137, 156,  175, 201 };
	const int* positionY = (mMenuEntries.size() > 7) ? POSITION_Y_DEBUG : POSITION_Y;
	for (size_t line = 0; line < mMenuEntries.size(); ++line)
	{
		bool isMainEntry = (line < 3);

		const auto& entry = mMenuEntries[line];
		std::string text = entry.mOptions.empty() ? entry.mText : entry.mOptions[entry.mSelectedIndex].mText;
		if (entry.mData == mainmenu::DEBUG_STAGE)
			text = "< " + text + " > " + mainmenu::DEBUG_CHARACTERS[mDebugStageCharacters];

		const int lineOffset = (mState < State::SHOW) ? (int)(mMenuEntries.size() - 1 - line) : (int)line;
		const int px = (isMainEntry ? 218 : 232) + roundToInt(saturate(1.0f - mVisibility - lineOffset * 0.1f) * 200.0f - mMenuEntries[line].mAnimation.mVisibility * 10.0f);
		const int py = positionY[line];
		const bool isSelected = ((int)line == mMenuEntries.mSelectedEntryIndex);
		const bool isSelectable = entry.isFullyInteractable();
		const Color colorBG = isSelectable ? (isSelected ? Color(1.0f, 1.0f, 0.5f, mVisibility) : Color(0.5f, 0.75f, 1.0f, mVisibility)) : Color(0.4f, 0.4f, 0.4f, mVisibility * 0.25f);
		const Color color   = isSelectable ? (isSelected ? Color(1.0f, 1.0f, 0.0f, mVisibility) : Color(1.0f, 1.0f, 1.0f, mVisibility)) : Color(0.4f, 0.4f, 0.4f, mVisibility * 0.75f);

		const int underlineOffset = isMainEntry ? 15 : 9;
		drawer.drawRect(Recti(px-6, py+underlineOffset+1, 250, 3), Color(0.0f, 0.0f, 0.0f, colorBG.a * mVisibility));	// Squared alpha for the shadow is intentional
		drawer.drawRect(Recti(px-7, py+underlineOffset, 250, 3), colorBG);

		if (isMainEntry)
		{
			drawer.printText(global::mSonicFontC, Recti(px, py, 200, 18), text, 4, color);
		}
		else
		{
			DrawerPrintOptions printOptions;
			printOptions.mAlignment = 4;
			printOptions.mTintColor = color;
			printOptions.mSpacing = 1;
			Font* font = &global::mOxyfontRegular;
			if (entry.mData == mainmenu::DEBUG_STAGE)
			{
				// Make sure that even long stage names fit in
				printOptions.mSpacing = 0;
				const int maxWidth = (int)mRect.width - 226;
				if (font->getWidth(text) > maxWidth)
					font = &global::mOxyfontSmall;
				if (font->getWidth(text) > maxWidth)
					font = &global::mOxyfontTiny;
			}
			drawer.printText(*font, Recti(px, py, 200, 10), text, printOptions);
		}
	}

	// Version info
	{
		// Make place for FPS display if it's shown
		int px = (int)(mRect.width - ((Configuration::instance().mPerformanceDisplay != 0) ? 32 : 2) + (1.0f - mVisibility) * 100.0f);
		std::wstring text = L"\x02c5" BUILD_STRING L" " BUILD_VARIANT;
		drawer.printText(global::mSmallfont, Vec2i(px, 1), text, 3, Color(0.2f, 0.2f, 0.2f, mVisibility * 0.3f));

		// Show whether dev mode is active, or one of the non-default glitch fix settings
		px -= 6 + global::mSmallfont.getWidth(text);
		if (EngineMain::getDelegate().useDeveloperFeatures())
		{
			drawer.printText(global::mSmallfont, Vec2i(px, 1), "DEV MODE", 3, Color(0.6f, 0.2f, 0.2f, mVisibility * 0.3f));
		}
		else
		{
			const uint32 value = ConfigurationImpl::instance().mActiveGameSettings->getValue((uint32)SharedDatabase::Setting::SETTING_FIX_GLITCHES);
			if (value < 2)
			{
				const char* txt = (value == 0) ? "NO GLITCH FIXES" : "ONLY BASIC FIXES";
				drawer.printText(global::mSmallfont, Vec2i(px, 1), txt, 3, Color(0.6f, 0.2f, 0.2f, mVisibility * 0.3f));
			}
		}
	}

	drawer.performRendering();
}

void MainMenu::triggerStartNormalGame()
{
	playMenuSound(0x63);
	mState = State::FADE_TO_DATASELECT;
	GameApp::instance().getGameView().startFadingOut();
}

void MainMenu::triggerStartActSelect()
{
	playMenuSound(0x63);
	mState = State::FADE_TO_ACTSELECT;
	GameApp::instance().getGameView().startFadingOut();
}

void MainMenu::startNormalGame()
{
	// Init simulation
	Game::instance().startIntoDataSelect();
	GameApp::instance().onStartGame();
	mMenuBackground->setGameStartedMenu();
}

void MainMenu::openActSelectMenu()
{
	// Init simulation
	Game::instance().startIntoActSelect();
	GameApp::instance().onStartGame();
	mMenuBackground->setGameStartedMenu();
}

void MainMenu::openTimeAttack()
{
	playMenuSound(0x63);
	mMenuBackground->openTimeAttackMenu();
	mState = State::FADE_TO_SUBMENU;
}

void MainMenu::openOptions()
{
	playMenuSound(0x63);
	mMenuBackground->openOptions();
	mState = State::FADE_TO_SUBMENU;
}

void MainMenu::openExtras()
{
	playMenuSound(0x63);
	mMenuBackground->openExtras();
	mState = State::FADE_TO_SUBMENU;
}

void MainMenu::openMods()
{
	playMenuSound(0x63);
	mMenuBackground->openMods();
	mState = State::FADE_TO_SUBMENU;
}

void MainMenu::exitGame()
{
	AudioOut::instance().fadeOutChannel(0, 0.25f);
	GameApp::instance().getGameView().startFadingOut(0.25f);
	mMenuBackground->startTransition(MenuBackground::Target::TITLE);
	mState = State::FADE_TO_EXIT;
}
