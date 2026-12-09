#include "stdafx.h"
#include "MainMenu.hpp"
#include "Function.hpp"
#include "Map.hpp"
#include "Game.hpp"
#include "PathData.hpp"
#include "DebugHelpers.hpp"
#include "StringFormatters.hpp"
#include "CreditsController.hpp"
#include "MusicController.hpp"
#include "Sfx.hpp"
#include "Sound/Midi.hpp"
#include "Abe.hpp"
#include "Psx.hpp"
#include "Particle.hpp"
#include "CameraSwapper.hpp"
#include "Movie.hpp"
#include "MainMenuTransition.hpp"
#include "Text.hpp"
#include "Sound/Sound.hpp"
#include "Path.hpp"
#include "Abe.hpp"
#include "PauseMenu.hpp"
#include "Io.hpp"
#include "GameEnderController.hpp"
#include "Glukkon.hpp"
#include "LvlArchive.hpp"
#include "Sys.hpp"
#include "BaseGameAutoPlayer.hpp"

// SATURN (D-T1): French text read out of the user's Exoddus.exe by
// tools/ae/ae_text.py into build/generated/ae (gitignored game data). The four
// .inc files are written together, a text arm also requires the French atlas
// (RELIVE's US rects draw the French sheets' accents wrong or blank), and
// TETHYS_LANG_EN keeps RELIVE's English.
// SATURN (11.14, the language discs): TETHYS_LANG_ES compiles the Spanish set
// (ae_text.py --lang es: tethys_ae_*_es.inc, the same macros), under the same
// rule; TETHYS_AE_MAINMENU_FR then means "localized tables", and the `fr`
// argument of TETHYS_AE_MM_TEXT the localized text.
#if defined(TETHYS_SATURN) && defined(TETHYS_LANG_ES) && __has_include("ae/tethys_ae_mainmenu_es.inc") && __has_include("ae/tethys_ae_font_atlas_es.inc")
#include "ae/tethys_ae_mainmenu_es.inc"
#define TETHYS_AE_MAINMENU_FR 1
#define TETHYS_AE_MM_TEXT(fr, en) fr
// The Saturn-only prompt of the remap page, in the Spanish disc's words.
#define TETHYS_AE_MM_START_CANCEL "o Start para cancelar"
#elif defined(TETHYS_SATURN) && !defined(TETHYS_LANG_EN) && !defined(TETHYS_LANG_ES) && __has_include("ae/tethys_ae_mainmenu_fr.inc") && __has_include("ae/tethys_ae_font_atlas_fr.inc")
#include "ae/tethys_ae_mainmenu_fr.inc"
#define TETHYS_AE_MAINMENU_FR 1
#define TETHYS_AE_MM_TEXT(fr, en) fr
#else
#define TETHYS_AE_MAINMENU_FR 0
#define TETHYS_AE_MM_TEXT(fr, en) en
#endif
#ifndef TETHYS_AE_MM_START_CANCEL
#define TETHYS_AE_MM_START_CANCEL "ou Start pour annuler"
#endif

#ifdef TETHYS_SATURN
extern "C" [[noreturn]] void Tethys_Fatal(const char_type* msg); // SATURN: src/main.cxx
#include "TethysObjectHooks.hpp" // SATURN: the chant glow's arm and disarm (src/glow_ae.cxx)
#endif

#if defined(TETHYS_AE_START_CAM) && TETHYS_AE_START_CAM > 0
// SATURN (U4 T15): the debug boot spawn (HandleMainMenuUpdate), armed by
// tethys_start_ae.mk; the live pad-0 word src/sys_saturn.cxx publishes.
extern "C" volatile u32 Tethys_gPadWord;
static u8 sTethysStartDone = 0;
#endif

MainMenuController* MainMenuController::gMainMenuController = nullptr;

ALIVE_VAR(1, 0xbb4400, s32, sMainMenuObjectCounter_BB4400, 0);
ALIVE_VAR(1, 0x5c1b92, s16, sMainMenuFontLoaded_5C1B92, 0);

u8 pal_560F80[] = {
    0x00, 0x00, 0x21, 0x84, 0x42, 0x88, 0x63, 0x8C, 0x84, 0x90,
    0xA5, 0x94, 0xE7, 0x9C, 0x08, 0x21, 0x29, 0x25, 0x4A, 0x29,
    0x6B, 0x2D, 0x8C, 0x31, 0xAD, 0x35, 0xEF, 0x3D, 0x10, 0x42,
    0x73, 0x4E};

ALIVE_VAR(1, 0x5c1bee, s8, sEnableCheatLevelSelect_5C1BEE, 0);
ALIVE_VAR(1, 0x5c1bec, s8, sEnableCheatFMV_5C1BEC, 0);

ALIVE_VAR(1, 0x5c1b9e, s16, sDemoIdChosenFromDemoMenu_5C1B9E, 0);

ALIVE_VAR(1, 0x561538, s16, sMenuItemCount_561538, 0);
ALIVE_VAR(1, 0x5C1B50, PerPathMudStats, sSavedKilledMudsPerZulag_5C1B50, {});

union DemoOrFmv
{
    PerLvlData* mDemoRec;
    MenuFMV* mFmvRec;
};

ALIVE_VAR(1, 0xbb4414, DemoOrFmv, pDemosOrFmvs_BB4414, {});
ALIVE_VAR(1, 0x5c2f68, const char_type, byte_5C2F68, 0);

// HACK HACK FIX ME - all of these buttons are in one contiguous array in the real game
// we need to replicate this as the game will access this array with the index of the PREVIOUS screen
// which will be out of bounds

MainMenuButton sBtnArray_FrontEnd_560FA0[] = {
    {MainMenuButtonType::eCircularSelectableButton, 33, 82, 0, 13912},   // Begin
    {MainMenuButtonType::eCircularSelectableButton, 32, 104, 0, 13912},  // Quit
    {MainMenuButtonType::eCircularSelectableButton, 337, 219, 0, 13912}, // Load
    {MainMenuButtonType::eCircularSelectableButton, 337, 239, 0, 13912}, // Options
    {MainMenuButtonType::eCircularSelectableButton, 33, 62, 0, 13912},   // Gamespeak
    {0, 0, 0, 0, 0}};

MainMenuButton sBtnArray_Cheat_Level_Or_FMVSelection_560FE8[] = {
    {MainMenuButtonType::eUnused_3, 34, 65, 0, 13912},
    {0, 0, 0, 0, 0}};

MainMenuButton sBtnArray_InputKeys_561000[] = {
    // first column
    {MainMenuButtonType::eUnused_2, 51, 119, 0, 13912}, // Run
    {MainMenuButtonType::eUnused_2, 46, 151, 0, 13912}, // Sneak
    {MainMenuButtonType::eUnused_2, 46, 182, 0, 13912}, // Jump
    {MainMenuButtonType::eUnused_2, 55, 211, 0, 13912}, // Speak I
    // second column
    {MainMenuButtonType::eUnused_2, 314, 119, 0, 13912}, // Action
    {MainMenuButtonType::eUnused_2, 323, 151, 0, 13912}, // Throw
    {MainMenuButtonType::eUnused_2, 323, 182, 0, 13912}, // Fart/Roll
    {MainMenuButtonType::eUnused_2, 317, 211, 0, 13912}, // Speak II
    {MainMenuButtonType::eUnused_3, 166, 240, 0, 13924},
    {0, 0, 0, 0, 0}};

MainMenuButton sBtnArray_Unknown_5610C0[] = {
    {MainMenuButtonType::eUnused_2, 150, 26, 0, 13900},
    {MainMenuButtonType::eUnused_2, 198, 26, 0, 13900},
    {MainMenuButtonType::eUnused_2, 292, 35, 0, 13900},
    {0, 0, 0, 0, 0}};

MainMenuButton sBtnArray_Game_BackStory_Or_NewGame_561420[] = {
    {MainMenuButtonType::eCircularSelectableButton, 59, 199, 0, 13912},  // Show me what happened
    {MainMenuButtonType::eCircularSelectableButton, 248, 199, 0, 13912}, // Just start the game
    {MainMenuButtonType::eUnused_3, 180, 240, 0, 13912},
    {0, 0, 0, 0, 0}};

MainMenuButton sBtnArray_Gamespeak_561310[] = {
    {MainMenuButtonType::eCircularSelectableButton, 153, 122, 0, 13912}, // Abe
    {MainMenuButtonType::eCircularSelectableButton, 153, 143, 0, 13912}, // Slig
    {MainMenuButtonType::eCircularSelectableButton, 153, 164, 0, 13912}, // Glukkon
    {MainMenuButtonType::eCircularSelectableButton, 153, 184, 0, 13912}, // Scrab
    {MainMenuButtonType::eCircularSelectableButton, 153, 205, 0, 13912}, // Paramite
    {MainMenuButtonType::eUnused_3, 313, 240, 0, 13924},
    {0, 0, 0, 0, 0}};

MainMenuButton sBtnArray_Options_561368[] = {
    {MainMenuButtonType::eCircularSelectableButton, 33, 62, 0, 13912},  // Controls
    {MainMenuButtonType::eCircularSelectableButton, 336, 61, 0, 13912}, // Demos
    {MainMenuButtonType::eUnused_3, 332, 240, 0, 13912},
    {0, 0, 0, 0, 0}};

MainMenuButton sBtnArray_PSX_1Player_Or_2Player_NewGame_5613C8[] = {
    {MainMenuButtonType::eCircularSelectableButton, 33, 62, 0, 13912},  // One player
    {MainMenuButtonType::eCircularSelectableButton, 336, 60, 0, 13912}, // Two players
    {MainMenuButtonType::eUnused_3, 331, 240, 0, 13912},
    {0, 0, 0, 0, 0}};

MainMenuButton sBtnArray_Cooperative_Mode_Prompt_5613F8[] = {
    {MainMenuButtonType::eCircularSelectableButton, 31, 62, 0, 13912}, // Begin
    {MainMenuButtonType::eUnused_3, 331, 240, 0, 13912},
    {0, 0, 0, 0, 0}};

MainMenuButton sBtnArray_LoadGame_561450[] = {
    {MainMenuButtonType::eCircularSelectableButton, 32, 62, 0, 13912}, // probably used to be the select button, isn't actually rendered
    {MainMenuButtonType::eUnused_3, 331, 239, 0, 13912},
    {0, 0, 0, 0, 0},
};



// Sfx Arrays

// TODO: repetition with `Paramite.cpp`
SfxDefinition mainMenu_stru_55D7C0[] = {
    {0u, 5u, 60u, 90u, -520, -520},
    {0u, 5u, 61u, 75u, -520, -520},
    {0u, 5u, 62u, 50u, -520, -520},
    {0u, 5u, 64u, 40u, -520, -520},
    {0u, 5u, 65u, 40u, -520, -520},
    {0u, 5u, 66u, 30u, -520, -520},
    {0u, 5u, 66u, 50u, 0, 0},
    {0u, 5u, 67u, 40u, -520, -520},
    {0u, 5u, 68u, 30u, -520, -520},
    {0u, 0u, 0u, 0u, 0, 0},
    {0u, 0u, 0u, 0u, 0, 0},
    {0u, 0u, 0u, 0u, 0, 0}};

ALIVE_ARY(1, 0x561960, MainMenuPage, 24, sMainMenuPages_561960,
          {{// Page 0: Controller selection menu
            MainMenuCams::eControllerSelectionCam,
            0, 0, 0, -1, 0,
            FALSE,
            &MainMenuController::ControllerMenu_Update_4D16D0,
            &MainMenuController::ControllerMenu_Render_Text_4D26C0,
            nullptr,
            &MainMenuController::ControllerMenu_Load_4D16B0,
            nullptr},
           {// Page 1: Input remapping menu
            MainMenuCams::eRemapInputsCam,
            0, 0, 0, -1, 0,
            FALSE,
            &MainMenuController::RemapInput_Update_4D1820,
            &MainMenuController::RemapInput_Render_4D2A10,
            nullptr,
            &MainMenuController::RemapInput_Load_4D17E0,
            nullptr},
           {// Page 2: Dummy blank screen for quitting
            MainMenuCams::eDummyBlankCam,
            0, 0, 0, -1, 0,
            FALSE,
            nullptr,
            nullptr,
            nullptr,
            &MainMenuController::Game_Force_Quit_Load_4D1A90,
            nullptr},
           {// Page 3: Main menu screen where abe says hello
            MainMenuCams::eMainMenuCam,
            0, 0, 0, -1, NO_SELECTABLE_BUTTONS,
            TRUE,
            &MainMenuController::Page_Front_Update_4D0720,
            &MainMenuController::Page_Front_Render_4D24B0,
            sBtnArray_FrontEnd_560FA0,
            nullptr,
            nullptr},
           {// Page 4: Gamespeak character selection screen
            MainMenuCams::eGamespeakCharacterSelectionCam,
            0, 900, 1, 0, 4,
            FALSE,
            &MainMenuController::Gamespeak_Update_4D1FC0,
            &MainMenuController::Gamespeak_Render_4D24F0,
            sBtnArray_Gamespeak_561310,
            nullptr,
            nullptr},
           {// Page 5: Options
            MainMenuCams::eOptionsCam,
            0, 900, 1, 0, 3,
            TRUE,
            &MainMenuController::Options_Update_4D1AB0,
            &MainMenuController::Options_Render_4D2540,
            sBtnArray_Options_561368,
            nullptr,
            nullptr},
           {// Page 6: Abe's motions
            MainMenuCams::eAbesMotionKeysCam,
            0, 1600, 3, 0, 0,
            FALSE,
            &MainMenuController::AbeMotions_Update_4D1F50,
            &MainMenuController::AbeMotions_Render_4D25E0,
            nullptr,
            nullptr,
            nullptr},
           {// Page 7: Load game menu
            MainMenuCams::eLoadGameMenuCam,
            0, 1000, 1, 0, 2,
            FALSE,
            &MainMenuController::tLoadGame_Input_4D3EF0,
            &MainMenuController::tLoadGame_Render_4D44D0,
            sBtnArray_LoadGame_561450,
            &MainMenuController::tLoadGame_Load_4D42F0,
            &MainMenuController::tLoadGame_Unload_4D4360},
           {// Page 8: Solo or Co-op newgame selection (PSX only, unused on PC)
            MainMenuCams::eRemapInputsCam,
            0, 900, 1, 0, 0,
            TRUE,
            &MainMenuController::PSX_Gamemode_Selection_Update_4D48C0,
            nullptr,
            sBtnArray_PSX_1Player_Or_2Player_NewGame_5613C8,
            nullptr,
            nullptr},
           {// Page 9: Cooperative mode (2-player) description screen (PSX only, unused on PC)
            MainMenuCams::eDummyBlankCam,
            0, 1800, 5, 0, 1,
            FALSE,
            &MainMenuController::PSX_Cooperative_Mode_Update_4D49B0,
            nullptr,
            sBtnArray_Cooperative_Mode_Prompt_5613F8,
            nullptr,
            nullptr},
           {// Page 10: FMV selection cheat menu
            MainMenuCams::eCheatMenu_SelectFMVCam,
            0, 0, 1, 0, 0,
            FALSE,
            &MainMenuController::Page_FMV_Level_Update_4D4AB0,
            &MainMenuController::Demo_And_FMV_List_Render_4D4F30,
            sBtnArray_Cheat_Level_Or_FMVSelection_560FE8,
            &MainMenuController::t_Unload_AbeSpeak_Res_4D49F0,
            &MainMenuController::t_Load_AbeSpeak_Res_4D4A20},
           {// Page 11: Level selection cheat menu
            MainMenuCams::eCheatMenu_SelectLevelCam,
            0, 0, 1, 0, 0,
            FALSE,
            &MainMenuController::Page_FMV_Level_Update_4D4AB0,
            &MainMenuController::Demo_And_FMV_List_Render_4D4F30,
            sBtnArray_Cheat_Level_Or_FMVSelection_560FE8,
            nullptr,
            nullptr},
           {// Page 12: Demo selection menu
            MainMenuCams::eDemoSelectionCam,
            0, 0, 1, 0, 1,
            FALSE,
            &MainMenuController::DemoSelect_Update_4D0E10,
            &MainMenuController::Demo_And_FMV_List_Render_4D4F30,
            nullptr,
            nullptr,
            nullptr},
           {// Page 13: "Game is loading" splash screen
            MainMenuCams::eGameIsLoading_ShaddapCam,
            0, 0, 0, -1, NO_SELECTABLE_BUTTONS,
            FALSE,
            &MainMenuController::LoadNewGame_Update_4D0920,
            nullptr,
            nullptr,
            nullptr,
            nullptr},
           {// Page 14: "Demo is loading" splash screen
            MainMenuCams::eDemoIsLoading_ShaddapCam,
            0, 0, 0, -1, NO_SELECTABLE_BUTTONS,
            FALSE,
            &MainMenuController::LoadDemo_Update_4D1040,
            nullptr,
            nullptr,
            nullptr,
            nullptr},
           {// Page 15: Unknown, possibly startup-related?
            MainMenuCams::eUnknown20Cam,
            0, 150, 25, 1, NO_SELECTABLE_BUTTONS, FALSE, nullptr, nullptr, nullptr, nullptr, nullptr},
           {// Page 16: Copyright boot screen
            MainMenuCams::eGameBootCopyrightSplashCam,
            0, 150, 1, 7, 0, FALSE, nullptr, nullptr, nullptr, nullptr, nullptr},
           {// Page 17: Unknown, possibly startup-related?
            MainMenuCams::eControllerSelectionCam,
            0, 150, 25, 1, NO_SELECTABLE_BUTTONS, FALSE, nullptr, nullptr, nullptr, nullptr, nullptr},
           {// Page 18: Abe Gamespeak screen
            MainMenuCams::eAbeGamespeakCam,
            0, 1600, 2, 0, 0,
            TRUE,
            &MainMenuController::AbeSpeak_Update_4D2D20,
            &MainMenuController::AbeSpeak_Render_4D2060,
            nullptr,
            nullptr,
            nullptr},
           {// Page 19: Slig Gamespeak screen
            MainMenuCams::eSligGamespeakCam,
            0, 1600, 2, 0, 1,
            TRUE,
            &MainMenuController::SligSpeak_Update_4D3280,
            &MainMenuController::SligSpeak_Render_4D2370,
            nullptr,
            &MainMenuController::SligSpeak_Load_4D3090,
            &MainMenuController::SligSpeak_Unload_4D3170},
           {// Page 20: Glukkon Gamespeak screen
            MainMenuCams::eGlukkonGamespeakCam,
            0, 1600, 2, 0, 2,
            TRUE,
            &MainMenuController::GlukkonSpeak_Update_4D3670,
            &MainMenuController::GlukkonSpeak_Render_4D23C0,
            nullptr,
            &MainMenuController::GlukkonSpeak_Load_4D3480,
            &MainMenuController::GlukkonSpeak_Unload_4D3560},
           {// Page 21: Scrab Gamespeak screen
            MainMenuCams::eScrabGamespeakCam,
            0, 1600, 2, 0, 3,
            TRUE,
            &MainMenuController::ScrabSpeak_Update_4D3A60,
            &MainMenuController::ScrabSpeak_Render_4D2410,
            nullptr,
            &MainMenuController::ScrabSpeak_Load_4D3870,
            &MainMenuController::ScrabSpeak_Unload_4D3950},
           {// Page 22: Paramite Gamespeak screen
            MainMenuCams::eParamiteGamespeakCam,
            0, 1600, 2, 0, 4,
            TRUE,
            &MainMenuController::ParamiteSpeak_Update_4D3D60,
            &MainMenuController::ParamiteSpeak_Render_4D2460,
            nullptr,
            &MainMenuController::ParamiteSpeak_Load_4D3B70,
            &MainMenuController::ParamiteSpeak_Unload_4D3C50},
           {// Page 23: Backstory Or Just Start a New Game screen
            MainMenuCams::eBackstory_Or_NewGameCam,
            0, 900, 1, 0, 0,
            FALSE,
            &MainMenuController::BackStory_Or_NewGame_Update_4D1C60,
            &MainMenuController::BackStory_Or_NewGame_Render_4D2630,
            sBtnArray_Game_BackStory_Or_NewGame_561420,
            &MainMenuController::BackStory_Or_NewGame_Load_4D1BA0,
            &MainMenuController::BackStory_Or_NewGame_Unload_4D1BE0}});

#if TETHYS_AE_MAINMENU_FR
MenuFMV sFmvs_561540[TETHYS_AE_MM_FMVS_COUNT] = {TETHYS_AE_MM_FMVS_ROWS};
#else
MenuFMV sFmvs_561540[28] = {
    {"GT Logo", LevelIds::eMenu_0, -1, -1, 3, -1, -1},
    {"Oddworld Intro", LevelIds::eMenu_0, -1, -1, 1, -1, -1},
    {"Abe's Exoddus", LevelIds::eMenu_0, -1, -1, 5, -1, -1},
    {"Backstory", LevelIds::eMenu_0, -1, -1, 4, -1, -1},
    {"Prophecy", LevelIds::eMines_1, -1, -1, 1, -1, -1},
    {"Vision", LevelIds::eMines_1, -1, -1, 24, -1, -1},
    {"Game Opening", LevelIds::eMines_1, -1, -1, 2, -1, -1},
    {"Brew", LevelIds::eMines_1, -1, -1, 26, -1, -1},
    {"Brew Transition", LevelIds::eMines_1, -1, -1, 31, -1, -1},
    {"Escape", LevelIds::eMines_1, -1, -1, 25, -1, -1},
    {"Reward", LevelIds::eNecrum_2, -1, -1, 22, -1, -1},
    {"FeeCo", LevelIds::eFeeCoDepot_5, -1, -1, 4, -1, -1},
    {"Information Booth", LevelIds::eFeeCoDepot_5, -1, -1, 3, -1, -1},
    {"Train 1", LevelIds::eBarracks_6, -1, -1, 5, -1, -1},
    {"Train 2", LevelIds::eBrewery_9, -1, -1, 15, -1, -1},
    {"Train 3", LevelIds::eBonewerkz_8, -1, -1, 6, -1, -1},
    {"Aslik Info", LevelIds::eFeeCoDepot_5, -1, -1, 2, -1, -1},
    {"Aslik Explodes", LevelIds::eFeeCoDepot_5, -1, -1, 1, -1, -1},
    {"Dripek Info", LevelIds::eBarracks_6, -1, -1, 4, -1, -1},
    {"Dripek Explodes", LevelIds::eBarracks_6, -1, -1, 3, -1, -1},
    {"Phleg Info", LevelIds::eBonewerkz_8, -1, -1, 4, -1, -1},
    {"Phleg Explodes", LevelIds::eBonewerkz_8, -1, -1, 5, -1, -1},
    {"Soulstorm Info", LevelIds::eBrewery_9, -1, -1, 14, -1, -1},
    {"Ingredient", LevelIds::eBrewery_9, -1, -1, 16, -1, -1},
    {"Conference", LevelIds::eBrewery_9, -1, -1, 13, -1, -1},
    {"Happy Ending", LevelIds::eBrewery_9, -1, -1, 17, -1, -1},
    {"Sad Ending", LevelIds::eBrewery_9, -1, -1, 18, -1, -1},
    {"Credits", LevelIds::eCredits_16, -1, -1, -1, -1, -1}};
#endif

// Used by the level skip cheat/ui/menu
#if TETHYS_AE_MAINMENU_FR
PerLvlData gPerLvlData_561700[TETHYS_AE_MM_LEVELS_COUNT] = {TETHYS_AE_MM_LEVELS_ROWS};
#else
PerLvlData gPerLvlData_561700[17] = {
    {"Mines", LevelIds::eMines_1, 1, 4, 65535u, 2712, 1300},
    {"Mines Ender", LevelIds::eMines_1, 6, 10, 65535u, 2935, 2525},
    {"Necrum", LevelIds::eNecrum_2, 2, 1, 65535u, 2885, 1388},
    {"Mudomo Vault", LevelIds::eMudomoVault_3, 1, 1, 65535u, 110, 917},
    {"Mudomo Vault Ender", LevelIds::eMudomoVault_Ender_11, 13, 1, 65535u, 437, 454},
    {"Mudanchee Vault", LevelIds::eMudancheeVault_4, 6, 3, 65535u, 836, 873},
    {"Mudanchee Vault Ender", LevelIds::eMudancheeVault_Ender_7, 9, 4, 65534u, 1600, 550},
    {"FeeCo Depot", LevelIds::eFeeCoDepot_5, 1, 1, 65535u, 4563, 972},
    {"FeeCo Depot Ender", LevelIds::eFeeCoDepot_Ender_12, 11, 5, 65535u, 1965, 1650},
    {"Barracks", LevelIds::eBarracks_6, 1, 4, 65535u, 1562, 1651},
    {"Barracks Ender", LevelIds::eBarracks_Ender_13, 11, 5, 65535u, 961, 1132},
    {"Bonewerkz", LevelIds::eBonewerkz_8, 1, 1, 65535u, 813, 451},
    {"Bonewerkz Ender", LevelIds::eBonewerkz_Ender_14, 14, 10, 65535u, 810, 710},
    {"Brewery", LevelIds::eBrewery_9, 16, 6, 65535u, 1962, 1232},
    {"Game Ender", LevelIds::eBrewery_Ender_10, 1, 1, 65535u, 460, 968},
    {"Credits", LevelIds::eCredits_16, 1, 1, 65535u, 0, 0},
    {"Menu", LevelIds::eMenu_0, 1, 1, 65535u, 0, 0}};
#endif

#if TETHYS_AE_MAINMENU_FR
PerLvlData sDemos_5617F0[TETHYS_AE_MM_DEMOS_COUNT] = {TETHYS_AE_MM_DEMOS_ROWS};
#else
PerLvlData sDemos_5617F0[23] = {
    {"Mudokons 1", LevelIds::eMines_1, 8, 5, 0, 0, 0},
    {"Mudokons 2", LevelIds::eMines_1, 8, 32, 1, 0, 0},
    {"Mudokons 3", LevelIds::eMines_1, 8, 21, 2, 0, 0},
    {"Flying Slig", LevelIds::eMines_1, 9, 18, 4, 0, 0},
    {"Blind Mudokons 1", LevelIds::eMines_1, 11, 27, 5, 0, 0},
    {"Blind Mudokons 2", LevelIds::eMines_1, 11, 22, 3, 0, 0},
    {"Minecar", LevelIds::eMines_1, 12, 2, 6, 0, 0},
    {"Fleeches", LevelIds::eNecrum_2, 7, 1, 7, 0, 0},
    {"Paramite Chase", LevelIds::eMudomoVault_3, 2, 13, 8, 0, 0},
    {"Paramites Talk", LevelIds::eMudomoVault_3, 6, 8, 27, 0, 0},
    {"Scrab and Fleeches", LevelIds::eMudancheeVault_4, 12, 2, 9, 0, 0},
    {"Invisibility", LevelIds::eMudancheeVault_4, 13, 5, 10, 0, 0},
    {"Farts-a-poppin'", LevelIds::eFeeCoDepot_5, 6, 3, 12, 0, 0},
    {"Flying Sligs 2", LevelIds::eFeeCoDepot_5, 12, 1, 14, 0, 0},
    {"Baggage Claim", LevelIds::eFeeCoDepot_Ender_12, 13, 1, 15, 0, 0},
    {"Shrykull", LevelIds::eBarracks_6, 3, 10, 16, 0, 0},
    {"Crawling Sligs", LevelIds::eBarracks_6, 4, 6, 17, 0, 0},
    {"Slogs Attack", LevelIds::eBonewerkz_8, 11, 7, 18, 0, 0},
    {"Glukkon", LevelIds::eBonewerkz_Ender_14, 13, 9, 19, 0, 0},
    {"Angry Mudokons", LevelIds::eBrewery_9, 13, 10, 22, 0, 0},
    {"Sligs", LevelIds::eBrewery_9, 26, 4, 23, 0, 0},
    {"Tortured Mudokons", LevelIds::eBrewery_9, 27, 7, 24, 0, 0},
    {"Greeters Go Boom", LevelIds::eBrewery_9, 28, 4, 25, 0, 0}};
#endif

MainMenuFrameTable sMainMenuFrameTable_561CC8[49] = {
    {AnimId::None, 0, 0, 0, 0},
    {AnimId::MenuAbeSpeak_Idle, 1, -1, 1, 0},
    {AnimId::MenuAbeSpeak_IdleBlink, 1, -1, 1, 0},
    {AnimId::MenuAbeSpeak_Hello, 1, 3, 1, 0},
    {AnimId::MenuAbeSpeak_Ok, 1, 12, 1, 14},
    {AnimId::MenuAbeSpeak_FollowMe, 0, 4, 1, 0},
    {AnimId::MenuAbeSpeak_Goodbye, 0, 11, 1, 14},
    {AnimId::MenuAbeSpeak_Wait, 0, 6, 1, 0},
    {AnimId::MenuAbeSpeak_Anger, 0, 5, 1, 14},
    {AnimId::MenuDoor, 3, -1, 10, 0},
    {AnimId::AbeIntro, 2, -1, 11, 0},
    {AnimId::MenuAbeSpeak_IdleBlink, 1, -1, 3, 0},
    {AnimId::MenuAbeSpeak_Chant, 0, -1, 0, 0},
    {AnimId::MenuAbeSpeak_ChantEnd, 0, -1, 1, 0},
    {AnimId::MenuAbeSpeak_Work, 0, 25, 1, 0},
    {AnimId::MenuAbeSpeak_AllYa, 0, 17, 1, 0},
    {AnimId::MenuAbeSpeak_StopIt, 0, 26, 1, 0},
    {AnimId::MenuAbeSpeak_Sympathy, 0, 27, 1, 14},
    {AnimId::MenuSligSpeak_Idle, 7, -1, 18, 0},
    {AnimId::MenuSligSpeak_Freeze, 7, 8, 18, 0},
    {AnimId::MenuSligSpeak_GetEm, 7, 2, 18, 0},
    {AnimId::MenuSligSpeak_HereBoy, 7, 1, 18, 0},
    {AnimId::MenuSligSpeak_Laugh, 7, 3, 18, 14},
    {AnimId::MenuSligSpeak_LookOut, 7, 6, 18, 14},
    {AnimId::MenuSligSpeak_Bs, 7, 5, 18, 0},
    {AnimId::MenuSligSpeak_SmoBs, 7, 7, 18, 0},
    {AnimId::MenuSligSpeak_Hi, 7, 0, 18, 0},
    {AnimId::MenuGlukkonSpeak_Idle, 8, -1, 27, 0},
    {AnimId::MenuGlukkonSpeak_IdleVariation, 8, -1, 27, 0},
    {AnimId::MenuGlukkonSpeak_KillEm, 8, 8, 27, 17},
    {AnimId::MenuGlukkonSpeak_Laugh, 8, 7, 27, 0},
    {AnimId::MenuGlukkonSpeak_StayHere, 8, 2, 27, 0},
    {AnimId::MenuGlukkonSpeak_Commere, 8, 3, 27, 17},
    {AnimId::MenuGlukkonSpeak_DoIt, 8, 1, 27, 17},
    {AnimId::MenuGlukkonSpeak_Help, 8, 6, 27, 17},
    {AnimId::MenuGlukkonSpeak_Hey, 8, 0, 27, 0},
    {AnimId::MenuGlukkonSpeak_AllOYa, 8, 4, 27, 0},
    {AnimId::MenuScrabSpeak_Idle, 9, -1, 37, 0},
    {AnimId::MenuScrabSpeak_IdleVariation, 9, -1, 37, 0},
    {AnimId::MenuScrabSpeak_ShredPower, 9, 8, 37, 0},
    {AnimId::MenuScrabSpeak_Howl, 9, 0, 37, 0},
    {AnimId::MenuParamiteSpeak_Idle, 10, -1, 41, 0},
    {AnimId::MenuParamiteSpeak_IdleVariation, 10, -1, 41, 0},
    {AnimId::MenuParamiteSpeak_Attack, 10, 9, 41, 0},
    {AnimId::MenuParamiteSpeak_Howdy, 10, 5, 41, 14},
    {AnimId::MenuParamiteSpeak_Cmon, 10, 0, 41, 14},
    {AnimId::MenuParamiteSpeak_Stay, 10, 1, 41, 14},
    {AnimId::MenuParamiteSpeak_DoIt, 10, 2, 41, 14},
    {AnimId::MenuParamiteSpeak_AllAYa, 10, 0, 41, 14}};

#ifdef TETHYS_SATURN
// SATURN (GameSpeak split, AO 313.ao.1's recipe; Romain 2026-10-19, "Page
// GameSpeak, decoupe comme Oddysee"): THE SPEAKERS' HEADS, ONE PHRASE AT A TIME.
//
// Without a RAM cartridge a speaker's talking head was ONE record staged as one
// block of its whole sectors: SLGSPEAK.BAN 688,128 B and GLKSPEAK.BAN
// 768,000 B on an 838,856 B heap, so 469.ae.1 refused those two pages. The
// converter now also cuts each of the four heads (tools/ae/ae_rules.py,
// section 6), beside the whole records the cartridge path keeps loading, into:
//   - an IDLE piece, "MSPKnn.BAN" with nn the speaker's first idle entry of the
//     table above (18, 27, 37, 41): its idle table(s) only, under the head's own
//     chunk id, so the pages' GetLoadedResource lines are unchanged (without a
//     cart the whole head is never loaded, so the id names one block);
//   - one PHRASE piece per entry that plays a voice (slot 7..10, sound != -1),
//     "MSPKnn.BAN" with nn THAT entry, chunk id kTethysSpeakIdBase + nn. One id
//     per FILE: the idle piece and a phrase piece are resident together, and
//     GetLoadedResource returns the FIRST block of a (type, id) by address
//     (AO 449.ao.2: ten pieces sharing id 130 under a keep-cache gave orphans
//     and wrong bytes).
// A piece is the whole head's own bytes for the tables it keeps (the same CLUT,
// the same cels), compacted with its first kept table as the TSAT base, so the
// COMPILED offsets these sites pass translate inside it (Animation.cpp). The
// palette is not reloaded between the idle and a phrase piece of one slot
// (AnimationAndSoundLogic_4CFE80 compares slots, not blocks): the converter
// asserts the CLUT equality, tools/ae/check_pack_ae.py re-reads it.
// Measured: the worst moment on a page, idle piece resident + largest phrase
// piece staged, is Scrab's 277,144 B (Slig 222,920, Glukkon 212,972, Paramite
// 228,616), against the 644,964 B of Abe's two heads that the main menu holds.
// A first phrase costs one CD read of 26 to 72 sectors (about 0.25 to 0.55 s,
// the loop stopped, like AO's phrases), a repeat costs nothing. With a cart
// nothing changes: the whole heads, as the PC.
extern "C" volatile u32 Tethys_gCartHeapBytes; // src/main.cxx: 0 = no cartridge
u32 Tethys_HeapLargestFree();                  // AE ResourceManager.cpp (AO 425.ao.1)
bool Tethys_MenuPinsRelease();                 // AE ResourceManager.cpp (the menu pins, a loan)

static const u32 kTethysSpeakIdBase = 14000;              // tools/ae/ae_rules.py SPEAK_PIECE_ID_BASE
static const char_type kTethysSpeakName[] = "MSPK00.BAN"; // tools/ae/ae_rules.py SPEAK_PIECE_PATTERN

// SATURN: the piece of frame-table entry idx (0..99), "MSPKnn.BAN".
static void Tethys_SpeakPieceName(char_type* pOut, s32 idx)
{
    memcpy(pOut, kTethysSpeakName, sizeof(kTethysSpeakName));
    while (idx >= 10) // tens by subtraction: the SH-2 has no divide instruction
    {
        idx -= 10;
        pOut[4]++;
    }
    pOut[5] = static_cast<char_type>(pOut[5] + idx);
}

// SATURN: a speaker's phrase, as opposed to its idles: one of the four
// speakers' slots and a voice (every idle entry of the table has sound -1).
static bool Tethys_IsSpeakPhrase(s32 idx)
{
    return idx > 0 && idx < static_cast<s32>(ALIVE_COUNTOF(sMainMenuFrameTable_561CC8))
        && sMainMenuFrameTable_561CC8[idx].field_4_menu_res_id >= MenuResIds::eSligSpeak
        && sMainMenuFrameTable_561CC8[idx].field_6_sound != -1;
}

// SATURN: the file a speaker page loads: the whole head with a cart, else its
// idle piece (named into pBuf). Out of line: four page loads call it, and the
// pool pays for every inlined copy (measured on the object).
__attribute__((noinline)) static const char_type* Tethys_SpeakIdleFile(const char_type* pWhole, s32 idleIdx, char_type* pBuf)
{
    if (Tethys_gCartHeapBytes != 0)
    {
        return pWhole;
    }
    Tethys_SpeakPieceName(pBuf, idleIdx);
    return pBuf;
}

// SATURN: the block menu entry idx animates with. Unchanged for every entry but
// a speaker's phrase without a cart, which lives in its own piece, held in slot
// eUnknown (never used by the PC, set null by the constructor, freed by the
// destructor and by Load_AbeSpeakResources), read HERE, before the voice the
// caller starts (AO 416.ao.1), the previous piece dropped first: one phrase
// piece is resident at a time. nullptr = refused (no room, no record): the
// caller drops the request.
static u8** Tethys_MenuAnimRes(MainMenuController& m, s16 idx)
{
    u8** ppSlot = m.field_F4_resources.field_0_resources[sMainMenuFrameTable_561CC8[idx].field_4_menu_res_id];
    if (Tethys_gCartHeapBytes != 0 || !Tethys_IsSpeakPhrase(idx) || !ppSlot)
    {
        return ppSlot;
    }
    const u32 id = kTethysSpeakIdBase + static_cast<u32>(idx);
    u8**& ppPhrase = m.field_F4_resources.field_0_resources[MenuResIds::eUnknown];
    if (ppPhrase && ResourceManager::Get_Header_49C410(ppPhrase)->field_C_id == id)
    {
        return ppPhrase; // the same phrase again: no read
    }
    if (ppPhrase)
    {
        // AO 449.ao.1's twin: the animation never stays on a freed block. It goes
        // back on the speaker's idle (resident) the same tick, never drawn when the
        // read below succeeds. Defensive: input waits for a phrase to end
        // (HandleMainMenuUpdate, eBit22), so it is normally on the idle already.
        if (m.field_20_animation.field_20_ppBlock == ppPhrase)
        {
            const s16 idleIdx = sMainMenuFrameTable_561CC8[idx].field_8_anim_enum;
            const AnimRecord& idleRec = AnimRec(sMainMenuFrameTable_561CC8[idleIdx].field_0_animation);
            m.field_20_animation.Set_Animation_Data_409C80(idleRec.mFrameTableOffset, ppSlot);
        }
        ResourceManager::FreeResource_49C330(ppPhrase); // a real free flushes the cel cache
        ppPhrase = nullptr;
    }
    char_type name[sizeof(kTethysSpeakName)];
    Tethys_SpeakPieceName(name, idx);
    const LvlFileRecord* pRec = sLvlArchive_5BC520.Find_File_Record_433160(name);
    if (!pRec)
    {
        return nullptr;
    }
    // Never the loader's ten-second wedge (ResourceManager.cpp, the staging
    // valve): the whole staging block must exist as one free run first, after
    // a compaction and, failing that, after the menu pins (a loan) go back.
    const u32 need = static_cast<u32>(pRec->field_10_num_sectors) << 11;
    if (Tethys_HeapLargestFree() < need)
    {
        ResourceManager::Reclaim_Memory_49C470(0);
        if (Tethys_HeapLargestFree() < need && Tethys_MenuPinsRelease())
        {
            ResourceManager::Reclaim_Memory_49C470(0);
        }
        if (Tethys_HeapLargestFree() < need)
        {
            return nullptr;
        }
    }
    ResourceManager::LoadResourceFile_49C170(name, nullptr);
    // The only reference this object takes: FreeResource then really frees.
    ppPhrase = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, id, TRUE, FALSE);
    return ppPhrase;
}
#endif

#if DEVELOPER_MODE
bool gBootToLoadScreen = false;
#endif

MainMenuController* MainMenuController::ctor_4CE9A0(Path_TLV* /*pTlv*/, TlvItemInfoUnion tlvOffsetLevelIdPathId)
{
    BaseAnimatedWithPhysicsGameObject_ctor_424930(0);


    SetVTable(this, 0x547958);
    SetVTable(&field_158_animation, 0x544290);

    sMainMenuObjectCounter_BB4400++;
    field_6_flags.Set(BaseGameObject::eUpdateDuringCamSwap_Bit10);

    gMainMenuController = this;

    if (!sMainMenuFontLoaded_5C1B92)
    {
        sFont1Context_5BC5C8.LoadFontType_433400(1);
        sMainMenuFontLoaded_5C1B92 = 1;
    }

    field_120_font.ctor_433590(240, pal_560F80, &sFont1Context_5BC5C8);
    field_F4_resources = {};

    field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespek2ResID, TRUE, FALSE);
    field_F4_resources.field_0_resources[MenuResIds::eOptionFlare] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kOptionFlareResID, TRUE, FALSE);

    field_F4_resources.field_0_resources[MenuResIds::eUnknown] = nullptr;
    field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] = nullptr;

#ifdef TETHYS_SATURN
    // SATURN 490.ae.1: THE DEMO LIST IS REBORN WITHOUT THE DOOR AND THE INTRO,
    // as the film list already is. A demo chosen on the demo page comes back to
    // that page (DemoPlayback -> eDemoSelectionCam) and the menu is built again
    // there; upstream then loads ABEINTRO.BAN and STDOOR.BAN for an entry it
    // never plays: Set_Anim(eAbe_EnterThroughDoor) below is for eMainMenuCam
    // only, and a menu that WALKED to this page holds neither any more (Update
    // frees both once played, cases eAbe_EnterThroughDoor / 2). On the PC they
    // are 50 KB of nothing; here they killed the page.
    //   [Mednafen 1.32.1, 478.ae.5 FR, no cartridge, 2026-12-06] every demo
    // chosen on that page ended on "TETHYS FATAL: wz STP01C30 464k",
    // us445536/904392 fr458856 mx440800, 7 times of 7 (natural end or stopped
    // by a button). Heap read from a save state: STDOOR.BAN (Anim 8001,
    // 32,120 B) sat in the one free run that can take the 475,136 B staging
    // block of ABESPEAK.BAN asked for below, and ABEINTRO.BAN (Anim 131,
    // 18,340 B) under the locked path blocks.
    //   Not enough alone: without them that run is 472,920 B, 2,216 short. The
    // other half is in Map::GoTo_Camera_481890 (the Anim and Palt leftovers go
    // before the path is locked).
    //   [Mednafen 1.32.1, test disc of this tree, FR, no cartridge, 2026-12-06]
    // with both halves the list comes back (a demo stopped by a button, a demo
    // left to its end), the run is 500,340 B when ABESPEAK.BAN is asked for
    // (25,204 B to spare) and 25,552 B stay free once it is in, against
    // 25,604 B for a menu that walked to this page. Never run on a console.
    if (gMap_5C3030.field_4_current_camera == MainMenuCams::eCheatMenu_SelectFMVCam
        || gMap_5C3030.field_4_current_camera == MainMenuCams::eDemoSelectionCam)
#else
    if (gMap_5C3030.field_4_current_camera == MainMenuCams::eCheatMenu_SelectFMVCam)
#endif
    {
        field_F4_resources.field_0_resources[MenuResIds::eAbeIntro] = nullptr;
        field_F4_resources.field_0_resources[MenuResIds::eMenuDoor] = nullptr;
        const AnimRecord& abeIdleRec = AnimRec(AnimId::MenuAbeSpeak_Idle);
        Animation_Init_424E10(abeIdleRec.mFrameTableOffset, abeIdleRec.mMaxW, abeIdleRec.mMaxH, field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2], 1, 1);
    }
    else
    {
        ResourceManager::LoadResourceFile_49C170("ABEINTRO.BAN", nullptr);
        field_F4_resources.field_0_resources[MenuResIds::eAbeIntro] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbeintroResID, TRUE, FALSE);
        ResourceManager::LoadResourceFile_49C170("STDOOR.BAN", nullptr);
        field_F4_resources.field_0_resources[MenuResIds::eMenuDoor] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kMenuDoorResID, TRUE, FALSE);
        const AnimRecord& rec = AnimRec(AnimId::MenuDoor);
        Animation_Init_424E10(rec.mFrameTableOffset, rec.mMaxW, rec.mMaxH, field_F4_resources.field_0_resources[MenuResIds::eMenuDoor], 1, 1);
    }

    field_20_animation.field_A_b = 127;
    field_20_animation.field_9_g = 127;
    field_20_animation.field_8_r = 127;


    field_F4_resources.field_0_resources[MenuResIds::eResHighLite] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, kHighliteResID, TRUE, FALSE);
    const AnimRecord& rec = AnimRec(AnimId::MenuHighlight_Circle);
    field_158_animation.Init_40A030(rec.mFrameTableOffset, gObjList_animations_5C1A24, this, rec.mMaxW, rec.mMaxH, field_F4_resources.field_0_resources[MenuResIds::eResHighLite], 1, 0, 0);

    field_158_animation.field_14_scale = field_CC_sprite_scale;

    field_158_animation.field_4_flags.Clear(AnimFlags::eBit16_bBlending);
    field_158_animation.field_4_flags.Set(AnimFlags::eBit15_bSemiTrans);

    field_158_animation.field_C_render_layer = Layer::eLayer_MainMenuButton_38;
    field_158_animation.field_B_render_mode = TPageAbr::eBlend_1;

    field_1FE_highlite_alpha = 40;
    field_200_highlite_glow_speed = -8;
    field_1F0_tlvOffsetLevelIdPathId = tlvOffsetLevelIdPathId.all; // TODO: Should probably be using the same types here, depending on how it gets used

    field_214_page_index = static_cast<s16>(GetPageIndexFromCam_4D05A0(gMap_5C3030.field_4_current_camera));
    field_21C_camSwapEffectState = camTransEffectState::eConstructed_1;
    field_21E_changeScreenState = 0;
    field_1F8_page_timeout = 0;
    field_220_frame_table_idx = 1;
    field_228_res_idx = 0;
    field_22A_anim_frame_num = 0;
    field_22C_T80_animation_delay = 0;
    field_224_timer_anim_delay = 0;
    field_202_input_hold_down_timer = 15;
    field_204_prev_pressed = 0;
    field_230_target_entry_index = 0; // Double check

    field_23C_T80.Clear(Flags::eBit17_bDisableChangingSelection);
    field_23C_T80.Clear(Flags::eBit18_Loading);
    field_23C_T80.Clear(Flags::eBit22_GameSpeakPlaying);
    field_23C_T80.Clear(Flags::eBit23_unused);
    field_23C_T80.Clear(Flags::eBit24_Chant_Seq_Playing);

    if (gMap_5C3030.field_4_current_camera == MainMenuCams::eMainMenuCam)
    {
        MainMenuController::Set_Anim_4D05E0(eAbe_EnterThroughDoor, 0);
        field_23C_T80.Set(Flags::eBit17_bDisableChangingSelection);
#if DEVELOPER_MODE
        if (gBootToLoadScreen)
        {
            // So we don't have to wait all year for abe to say hello
            field_23C_T80.Clear(Flags::eBit17_bDisableChangingSelection);
        }
#endif
    }

    field_23C_T80.Clear(Flags::eBit19_unused);
    field_23C_T80.Clear(Flags::eBit21_LoadingSave);
    field_23C_T80.Clear(Flags::eBit25_CheatLevelSelectLoading);

    field_1FC_button_index = 0;
    field_208_transition_obj = 0;
    field_20C_pUnused = nullptr;
    field_210_pUnused = nullptr;
    field_23A_Inside_LoadGame_Screen = 0;
    field_234_pStr = &byte_5C2F68;
    field_238_unused = 0;
    field_25C_Inside_FMV_Screen = 0;
    field_25E_Inside_CheatLevelSelect_Screen = 0;

    sSavedKilledMudsPerZulag_5C1B50 = {};

    sEnableCheatFMV_5C1BEC = 0;
    sEnableCheatLevelSelect_5C1BEE = 0;
    sKilledMudokons_5C1BC0 = 0;
    sRescuedMudokons_5C1BC2 = 0;
    gAttract_5C1BA0 = 0;
    sSavedKilledMudsPerZulag_5C1B50.mData[ALIVE_COUNTOF(sSavedKilledMudsPerZulag_5C1B50.mData) - 1] = 0;
    sFeeco_Restart_KilledMudCount_5C1BC6 = 0;
    sFeecoRestart_SavedMudCount_5C1BC8 = 0;

    if (gMap_5C3030.field_4_current_camera == MainMenuCams::eCheatMenu_SelectFMVCam)
    {
        field_1FC_button_index = 0;
        field_250_selected_entry_index = 0;
        field_254 = FP_FromInteger(0);
        field_258 = FP_FromInteger(0);
        field_25C_Inside_FMV_Screen = 1;
        pDemosOrFmvs_BB4414.mFmvRec = &sFmvs_561540[0];
        sMenuItemCount_561538 = ALIVE_COUNTOF(sFmvs_561540);
        const AnimRecord& abeIdleRec = AnimRec(AnimId::MenuAbeSpeak_Idle);
        field_20_animation.Set_Animation_Data_409C80(abeIdleRec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2]);
        Load_Anim_Pal_4D06A0(&field_20_animation);
        return this;
    }

    if (gMap_5C3030.field_4_current_camera == MainMenuCams::eDemoSelectionCam)
    {
        ResourceManager::Reclaim_Memory_49C470(0);
        if (!ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, 0, 0))
        {
            ResourceManager::LoadResourceFile_49C130("ABESPEAK.BAN", reinterpret_cast<ResourceManager::TLoaderFn>(callback_4D06E0), reinterpret_cast<Camera*>(this), 0);
        }

        pResourceManager_5C1BB0->LoadingLoop_465590(false);
        field_1FC_button_index = 0;
        field_250_selected_entry_index = sDemoIdChosenFromDemoMenu_5C1B9E;
        field_254 = FP_FromInteger(0);
        field_258 = FP_FromInteger(0);
        pDemosOrFmvs_BB4414.mDemoRec = &sDemos_5617F0[0];
        sMenuItemCount_561538 = ALIVE_COUNTOF(sDemos_5617F0);
        field_230_target_entry_index = sDemoIdChosenFromDemoMenu_5C1B9E;
        const AnimRecord& abeIdleRec = AnimRec(AnimId::MenuAbeSpeak_Idle);
        field_20_animation.Set_Animation_Data_409C80(abeIdleRec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2]);
        Load_Anim_Pal_4D06A0(&field_20_animation);
    }
    return this;
}

BaseGameObject* MainMenuController::vdtor_4CEF00(s32 flags)
{
    dtor_4CEF30();
    if (flags & 1)
    {
        ae_delete_free_495540(this);
    }
    return this;
}

void MainMenuController::dtor_4CEF30()
{
    SetVTable(this, 0x547958);
#ifdef TETHYS_SATURN
    Tethys_GlowChantDisarmAE(); // SATURN: the chant glow and its CRAM pin leave with the menu
#endif

    Path::TLV_Reset_4DB8E0(field_1F0_tlvOffsetLevelIdPathId, -1, 0, 0);
    field_158_animation.vCleanUp_40C630();

    for (auto& res : field_F4_resources.field_0_resources)
    {
        ResourceManager::FreeResource_49C330(res);
    }

    sMainMenuObjectCounter_BB4400--;

    field_120_font.dtor_433540();
    BaseAnimatedWithPhysicsGameObject_dtor_424AD0();
}

BaseGameObject* MainMenuController::VDestructor(s32 flags)
{
    return vdtor_4CEF00(flags);
}

void MainMenuController::VUpdate()
{
    Update_4CF010();
}

void MainMenuController::VRender(PrimHeader** ppOt)
{
    Render_4CF4C0(ppOt);
}

void MainMenuController::Render_4CF4C0(PrimHeader** ppOt)
{
    if (field_20_animation.field_4_flags.Get(AnimFlags::eBit2_Animate)
        && sMainMenuPages_561960[field_214_page_index].field_E_show_character
        && field_20_animation.field_4_flags.Get(AnimFlags::eBit3_Render))
    {
        field_20_animation.vRender_40B820(184, 162, ppOt, 0, 0);
        PSX_RECT pRect = {};
        field_20_animation.Get_Frame_Rect_409E10(&pRect);
        pScreenManager_5BB5F4->InvalidateRect_40EC90(pRect.x, pRect.y, pRect.w, pRect.h, pScreenManager_5BB5F4->field_3A_idx);
    }

    const MainMenuButton* pButtons = sMainMenuPages_561960[field_214_page_index].field_18_buttons;
    if (pButtons)
    {
        if (!field_23C_T80.Get(Flags::eBit17_bDisableChangingSelection))
        {
            if (field_1FC_button_index != NO_SELECTABLE_BUTTONS)
            {
                field_158_animation.vRender_40B820(pButtons[field_1FC_button_index].field_2_x, pButtons[field_1FC_button_index].field_4_y, ppOt, 0, 0);
                PSX_RECT rect = {};
                field_158_animation.Get_Frame_Rect_409E10(&rect);
                pScreenManager_5BB5F4->InvalidateRect_40EC90(rect.x, rect.y, rect.w, rect.h, pScreenManager_5BB5F4->field_3A_idx);
            }
        }
    }

    auto renderFunc = sMainMenuPages_561960[field_214_page_index].field_14_fn_render;
    if (renderFunc)
    {
        (this->*renderFunc)(ppOt);
    }
}

// Main Menu Text Data
#if TETHYS_AE_MAINMENU_FR
MainMenuText sMMT_FrontPage_5623A0[TETHYS_AE_MMT_sMMT_FrontPage_5623A0_COUNT] = {TETHYS_AE_MMT_sMMT_FrontPage_5623A0_ROWS};
#else
MainMenuText sMMT_FrontPage_5623A0[1] = {{35, 205, "x", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u}};
#endif

// Paramite speak text data
#if TETHYS_AE_MAINMENU_FR
const MainMenuText sParamiteSpeak_5622C8[TETHYS_AE_MMT_sParamiteSpeak_5622C8_COUNT] = {TETHYS_AE_MMT_sParamiteSpeak_5622C8_ROWS};
#else
const MainMenuText sParamiteSpeak_5622C8[9] = {
    {153, 212, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {75, 55, kSpeak1, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {240, 57, kSpeak2, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {62, 85, kHello, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {57, 117, kFollowMe, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {57, 148, kWait, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {66, 175, kWork, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {308, 85, kAnger, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {317, 115, kAllYa, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u}};
#endif

#if TETHYS_AE_MAINMENU_FR
const MainMenuText sAbeGameSpeak_561F38[TETHYS_AE_MMT_sAbeGameSpeak_561F38_COUNT] = {TETHYS_AE_MMT_sAbeGameSpeak_561F38_ROWS};
#else
const MainMenuText sAbeGameSpeak_561F38[12] = {
    {184, 25, kChant, 3u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {153, 212, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {75, 57, kSpeak1, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {240, 57, kSpeak2, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {55, 85, kHello, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {52, 112, kFollowMe, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {55, 151, kWait, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {64, 177, kWork, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {307, 85, kAnger, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {314, 115, kAllYa, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {319, 145, kSorry, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {306, 175, kStopIt, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u}};
#endif

#if TETHYS_AE_MAINMENU_FR
const MainMenuText sSligGameSpeak_562058[TETHYS_AE_MMT_sSligGameSpeak_562058_COUNT] = {TETHYS_AE_MMT_sSligGameSpeak_562058_ROWS};
#else
const MainMenuText sSligGameSpeak_562058[11] = {
    {153, 212, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {75, 55, kSpeak1, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {240, 57, kSpeak2, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {55, 82, kHello, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {51, 105, kFollowMe, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {51, 144, kWait, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {51, 171, kWork, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {317, 84, kAnger, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {317, 108, kAllYa, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {317, 131, kSorry, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {317, 173, kStopIt, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u}};
#endif

#if TETHYS_AE_MAINMENU_FR
const MainMenuText sGlukkonGameSpeak_562160[TETHYS_AE_MMT_sGlukkonGameSpeak_562160_COUNT] = {TETHYS_AE_MMT_sGlukkonGameSpeak_562160_ROWS};
#else
const MainMenuText sGlukkonGameSpeak_562160[11] = {
    {153, 212, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {75, 55, kSpeak1, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {240, 57, kSpeak2, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {55, 80, kHello, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {42, 107, kFollowMe, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {43, 137, kWait, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {53, 177, kWork, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {317, 85, kAnger, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {325, 117, kAllYa, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {321, 147, kSorry, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {313, 178, kStopIt, 1u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u}};
#endif

#if TETHYS_AE_MAINMENU_FR
const MainMenuText sScrabGameSpeak_562268[TETHYS_AE_MMT_sScrabGameSpeak_562268_COUNT] = {TETHYS_AE_MMT_sScrabGameSpeak_562268_ROWS};
#else
const MainMenuText sScrabGameSpeak_562268[4] = {
    {153, 215, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {75, 55, kSpeak1, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {60, 86, kHello, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u},
    {60, 133, kFollowMe, 2u, 0u, 0u, 0u, 0.0, 0u, 0u, 0u, 0u}};
#endif

#if TETHYS_AE_MAINMENU_FR
const MainMenuText sAbeMotions_562448[TETHYS_AE_MMT_sAbeMotions_562448_COUNT] = {TETHYS_AE_MMT_sAbeMotions_562448_ROWS};
#else
const MainMenuText sAbeMotions_562448[15] = {
    {55, 182, "X", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {153, 211, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {175, 60, kRight, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},             //walk right arrow        //rebindables are in []
    {175, 79, kSneak "+ " kRight, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u}, //sneak [alt] + right arrow
    {175, 98, kRun "+ " kRight, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},   //run [shift] + right arrow
    {175, 117, kJump, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},             //jump [space]
    {175, 136, kRun "+" kJump, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},    //runjump [shift]+[space]
    {175, 158, kDown, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},             //crouch down arrow
    {330, 60, kRight, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},             //roll from crouch right arrow
    {330, 79, kUp, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},                //zturn up arrow
    {330, 98, kAction, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},            //action [ctrl]
    {334, 117, kThrow "+" kDPad, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},  //throw [z] + Dpad
    {330, 136, kFart, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},             //fart [x]
    {330, 155, kSorry, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},            //sympathy [7]
    {330, 174, kAnger, 2u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u},            //angry slap [5]
};
#endif

void MainMenuController::AbeSpeak_Render_4D2060(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, &sAbeGameSpeak_561F38[0], ALIVE_COUNTOF(sAbeGameSpeak_561F38), 1);
}

MainMenuNextCam MainMenuController::AbeSpeak_Update_4D2D20(u32 input_held)
{
    // 8 is when returning to previous screen
    if (field_230_target_entry_index != 8 && field_23C_T80.Get(Flags::eBit24_Chant_Seq_Playing))
    {
        // Only 1 when chanting
        if (field_230_target_entry_index == 1 && (sGnFrame_5C1B84 % 8) == 0)
        {
            // Spawn chant star/flare particle at random locations around abes head
            const AnimRecord& flareRec = AnimRec(AnimId::OptionChantOrb_Particle);
            field_F4_resources.field_0_resources[MenuResIds::eOptionFlare] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, flareRec.mResourceId, FALSE, FALSE);
            Particle* pParticle = ae_new<Particle>();
            if (pParticle)
            {
                const s16 randX = Math_RandomRange_496AB0(-40, 40) + 184;
                const s16 randY = Math_RandomRange_496AB0(30, 90);

#ifdef TETHYS_SATURN
                // SATURN (U3 T10, U1c A6): whole numbers, so FP_FromInteger is
                // the exact same value without the soft-double round trip.
                const FP xpos = pScreenManager_5BB5F4->field_20_pCamPos->field_0_x + FP_FromInteger(randX);
                FP ypos = pScreenManager_5BB5F4->field_20_pCamPos->field_4_y + FP_FromInteger(randY);
#else
                const FP xpos = pScreenManager_5BB5F4->field_20_pCamPos->field_0_x + FP_FromDouble(randX);
                FP ypos = pScreenManager_5BB5F4->field_20_pCamPos->field_4_y + FP_FromDouble(randY);
#endif
                ypos.fpValue += 0x44D60C; // TODO: 68.83 ??

                pParticle->ctor_4CC4C0(
                    xpos,
                    ypos,
                    flareRec.mFrameTableOffset,
                    flareRec.mMaxW,
                    flareRec.mMaxH,
                    field_F4_resources.field_0_resources[MenuResIds::eOptionFlare]);

                if (pParticle)
                {
                    pParticle->field_20_animation.field_B_render_mode = TPageAbr::eBlend_1;
#ifdef TETHYS_SATURN
                    // SATURN (U1c MM18, AO 383.ao.1 twin): THE CHANT FLARE GOES
                    // UNDER ABE. eBlend_1 is additive, which the renderer gets
                    // from VDP2 colour calculation, against the BACKGROUND only:
                    // VDP1 cannot blend one sprite with another, so over Abe the
                    // flare would REPLACE his texels (AO's tester saw his face go
                    // "black and blue"). Under him every flare texel lands on the
                    // camera and adds light, and Abe stays whole. 25 is below his
                    // eLayer_27 (Animation_Init's scale-1 default) and no AE menu
                    // page draws on 22..26 (its labels are 32, 38, 39 and 41).
                    pParticle->field_20_animation.field_C_render_layer = Layer::eLayer_BeforeShadow_25;
#else
                    pParticle->field_20_animation.field_C_render_layer = Layer::eLayer_Above_FG1_39;
#endif
                }
            }
        }
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }

    return HandleGameSpeakInput(input_held, [&](InputCommands::Enum cmd)
                                {
                                    switch (cmd)
                                    {
                                        case InputCommands::Enum::eChant:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Chant);
                                            break;
                                        case InputCommands::Enum::eGameSpeak1:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Hello);
                                            break;
                                        case InputCommands::Enum::eGameSpeak2:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_FollowMe);
                                            break;
                                        case InputCommands::Enum::eGameSpeak3:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Wait);
                                            break;
                                        case InputCommands::Enum::eGameSpeak4:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Work);
                                            break;
                                        case InputCommands::Enum::eGameSpeak5:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Anger);
                                            break;
                                        case InputCommands::Enum::eGameSpeak6:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_AllYa);
                                            break;
                                        case InputCommands::Enum::eGameSpeak7:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Sympathy);
                                            break;
                                        case InputCommands::Enum::eGameSpeak8:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_StopIt);
                                            break;
                                        case InputCommands::Enum::eBack:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_GoodBye);
                                            // Stop chanting music
                                            SND_SEQ_Stop_4CAE60(SeqId::MudokonChant1_10);

                                            // TODO: Extra case for Abe - recover the type
                                            if (field_20C_pUnused)
                                            {
                                                ALIVE_FATAL("Never expected to be used");
                                            }
                                            return MainMenuNextCam(MainMenuCams::eGamespeakCharacterSelectionCam);

                                        default:
                                            return MainMenuNextCam(MainMenuCams::eNoChange);
                                    }

                                    return MainMenuNextCam(MainMenuCams::eNoChange);
                                });
}

void MainMenuController::SligSpeak_Render_4D2370(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, &sSligGameSpeak_562058[0], ALIVE_COUNTOF(sSligGameSpeak_562058), 1);
}

void MainMenuController::GlukkonSpeak_Render_4D23C0(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, &sGlukkonGameSpeak_562160[0], ALIVE_COUNTOF(sGlukkonGameSpeak_562160), 1);
}

void MainMenuController::ScrabSpeak_Render_4D2410(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, &sScrabGameSpeak_562268[0], ALIVE_COUNTOF(sScrabGameSpeak_562268), 1);
}

MainMenuNextCam MainMenuController::SligSpeak_Update_4D3280(u32 input_held)
{
    return HandleGameSpeakInput(input_held, [&](InputCommands::Enum cmd)
                                {
                                    switch (cmd)
                                    {
                                        case InputCommands::Enum::eGameSpeak1:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_Hi);
                                            break;
                                        case InputCommands::Enum::eGameSpeak2:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_HereBoy);
                                            break;
                                        case InputCommands::Enum::eGameSpeak3:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_Freeze);
                                            break;
                                        case InputCommands::Enum::eGameSpeak4:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_GetEm);
                                            break;
                                        case InputCommands::Enum::eGameSpeak5:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_SmoBs);
                                            break;
                                        case InputCommands::Enum::eGameSpeak6:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_Bs);
                                            break;
                                        case InputCommands::Enum::eGameSpeak7:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_LookOut);
                                            break;
                                        case InputCommands::Enum::eGameSpeak8:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_Laugh);
                                            break;
                                        case InputCommands::Enum::eBack:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_Laugh);
                                            return MainMenuNextCam(MainMenuCams::eGamespeakCharacterSelectionCam, 1);

                                        default:
                                            return MainMenuNextCam(MainMenuCams::eNoChange);
                                    }

                                    return MainMenuNextCam(MainMenuCams::eNoChange);
                                });
}

void MainMenuController::SligSpeak_Unload_4D3170()
{
    Unload_Resource(field_F4_resources.field_0_resources[MenuResIds::eSligSpeak]);
    Load_AbeSpeakResources();
    Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Idle);
}

void MainMenuController::SligSpeak_Load_4D3090()
{
    Unload_AbeSpeakResources();

#ifdef TETHYS_SATURN
    // SATURN (GameSpeak split): without a cart the idle piece, under the head's
    // own id (see Tethys_MenuAnimRes).
    char_type tethysName[sizeof(kTethysSpeakName)];
    ResourceManager::LoadResourceFile_49C170(Tethys_SpeakIdleFile("SLGSPEAK.BAN", eSlig_Idle, tethysName), nullptr);
#else
    ResourceManager::LoadResourceFile_49C170("SLGSPEAK.BAN", nullptr);
#endif
    field_F4_resources.field_0_resources[MenuResIds::eSligSpeak] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kSligSpeakResID, TRUE, FALSE);
    const AnimRecord& rec = AnimRec(AnimId::MenuSligSpeak_Idle);
    field_20_animation.Set_Animation_Data_409C80(rec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eSligSpeak]);
    Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eSlig_Idle);
}

MainMenuNextCam MainMenuController::GlukkonSpeak_Update_4D3670(u32 input_held)
{
    return HandleGameSpeakInput(input_held, [&](InputCommands::Enum cmd)
                                {
                                    switch (cmd)
                                    {
                                        case InputCommands::Enum::eGameSpeak1:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_Hey);
                                            break;
                                        case InputCommands::Enum::eGameSpeak2:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_Commere);
                                            break;
                                        case InputCommands::Enum::eGameSpeak3:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_StayHere);
                                            break;
                                        case InputCommands::Enum::eGameSpeak4:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_DoIt);
                                            break;
                                        case InputCommands::Enum::eGameSpeak5:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_KillEm);
                                            break;
                                        case InputCommands::Enum::eGameSpeak6:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_AllOYa);
                                            break;
                                        case InputCommands::Enum::eGameSpeak7:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_Help);
                                            break;
                                        case InputCommands::Enum::eGameSpeak8:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_Laugh);
                                            break;
                                        case InputCommands::Enum::eBack:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_Laugh);
                                            return MainMenuNextCam(MainMenuCams::eGamespeakCharacterSelectionCam, 2);

                                        default:
                                            return MainMenuNextCam(MainMenuCams::eNoChange);
                                    }

                                    return MainMenuNextCam(MainMenuCams::eNoChange);
                                });
}

void MainMenuController::GlukkonSpeak_Unload_4D3560()
{
    Unload_Resource(field_F4_resources.field_0_resources[MenuResIds::eGlukkonSpeak]);
    Load_AbeSpeakResources();
    Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Idle);
}

void MainMenuController::GlukkonSpeak_Load_4D3480()
{
    Unload_AbeSpeakResources();

#ifdef TETHYS_SATURN
    // SATURN (GameSpeak split): without a cart the idle piece (Idle and
    // IdleVariation), under the head's own id (see Tethys_MenuAnimRes).
    char_type tethysName[sizeof(kTethysSpeakName)];
    ResourceManager::LoadResourceFile_49C170(Tethys_SpeakIdleFile("GLKSPEAK.BAN", eGlukkon_Idle, tethysName), nullptr);
#else
    ResourceManager::LoadResourceFile_49C170("GLKSPEAK.BAN", nullptr);
#endif
    field_F4_resources.field_0_resources[MenuResIds::eGlukkonSpeak] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kGlukkonSpeakResID, TRUE, FALSE);
    const AnimRecord& rec = AnimRec(AnimId::MenuGlukkonSpeak_Idle);
    field_20_animation.Set_Animation_Data_409C80(rec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eGlukkonSpeak]);
    Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eGlukkon_Idle);
}

MainMenuNextCam MainMenuController::ScrabSpeak_Update_4D3A60(u32 input_held)
{
    return HandleGameSpeakInput(input_held, [&](InputCommands::Enum cmd)
                                {
                                    switch (cmd)
                                    {
                                        case InputCommands::Enum::eGameSpeak1:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eScrab_ShredPower);
                                            break;
                                        case InputCommands::Enum::eGameSpeak2:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eScrab_Howl);
                                            break;
                                        case InputCommands::Enum::eGameSpeak3:
                                            break; // Scrabs don't have much to say.
                                        case InputCommands::Enum::eGameSpeak4:
                                            break;
                                        case InputCommands::Enum::eGameSpeak5:
                                            break;
                                        case InputCommands::Enum::eGameSpeak6:
                                            break;
                                        case InputCommands::Enum::eGameSpeak7:
                                            break;
                                        case InputCommands::Enum::eGameSpeak8:
                                            break;
                                        case InputCommands::Enum::eBack:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eScrab_ShredPower);
                                            return MainMenuNextCam(MainMenuCams::eGamespeakCharacterSelectionCam, 3);

                                        default:
                                            return MainMenuNextCam(MainMenuCams::eNoChange);
                                    }

                                    return MainMenuNextCam(MainMenuCams::eNoChange);
                                });
}

void MainMenuController::ScrabSpeak_Unload_4D3950()
{
    Unload_Resource(field_F4_resources.field_0_resources[MenuResIds::eScrabSpeak]);
    Load_AbeSpeakResources();
    Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Idle);
}

void MainMenuController::ScrabSpeak_Load_4D3870()
{
    Unload_AbeSpeakResources();

#ifdef TETHYS_SATURN
    // SATURN (GameSpeak split): without a cart the idle piece (Idle and
    // IdleVariation), under the head's own id (see Tethys_MenuAnimRes).
    char_type tethysName[sizeof(kTethysSpeakName)];
    ResourceManager::LoadResourceFile_49C170(Tethys_SpeakIdleFile("SCRSPEAK.BAN", eScrab_Idle, tethysName), nullptr);
#else
    ResourceManager::LoadResourceFile_49C170("SCRSPEAK.BAN", nullptr);
#endif
    field_F4_resources.field_0_resources[MenuResIds::eScrabSpeak] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kScrabSpeakResID, TRUE, FALSE);
    const AnimRecord& rec = AnimRec(AnimId::MenuScrabSpeak_Idle);
    field_20_animation.Set_Animation_Data_409C80(rec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eScrabSpeak]);
    Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eScrab_Idle);
}

void MainMenuController::ParamiteSpeak_Render_4D2460(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, &sParamiteSpeak_5622C8[0], ALIVE_COUNTOF(sParamiteSpeak_5622C8), 1);
}

MainMenuNextCam MainMenuController::ParamiteSpeak_Update_4D3D60(u32 input_held)
{
    return HandleGameSpeakInput(input_held, [&](InputCommands::Enum cmd)
                                {
                                    switch (cmd)
                                    {
                                        case InputCommands::Enum::eGameSpeak1:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eParamite_Howdy);
                                            break;
                                        case InputCommands::Enum::eGameSpeak2:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eParamite_Cmon);
                                            break;
                                        case InputCommands::Enum::eGameSpeak3:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eParamite_Stay);
                                            break;
                                        case InputCommands::Enum::eGameSpeak4:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eParamite_DoIt);
                                            break;
                                        case InputCommands::Enum::eGameSpeak5:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eParamite_Attack);
                                            break;
                                        case InputCommands::Enum::eGameSpeak6:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eParamite_AllAYa);
                                            break;
                                        case InputCommands::Enum::eGameSpeak7:
                                            break; // Paramites don't have as much to say.
                                        case InputCommands::Enum::eGameSpeak8:
                                            break;
                                        case InputCommands::Enum::eBack:
                                            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eParamite_Attack);
                                            return MainMenuNextCam(MainMenuCams::eGamespeakCharacterSelectionCam, 4);

                                        default:
                                            return MainMenuNextCam(MainMenuCams::eNoChange);
                                    }

                                    return MainMenuNextCam(MainMenuCams::eNoChange);
                                });
}

void MainMenuController::ParamiteSpeak_Unload_4D3C50()
{
    Unload_Resource(field_F4_resources.field_0_resources[MenuResIds::eParamiteSpeak]);
    Load_AbeSpeakResources();
    Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_Idle);
}

void MainMenuController::ParamiteSpeak_Load_4D3B70()
{
    Unload_AbeSpeakResources();

#ifdef TETHYS_SATURN
    // SATURN (GameSpeak split): without a cart the idle piece (Idle and
    // IdleVariation), under the head's own id (see Tethys_MenuAnimRes).
    char_type tethysName[sizeof(kTethysSpeakName)];
    ResourceManager::LoadResourceFile_49C170(Tethys_SpeakIdleFile("PARSPEAK.BAN", eParamite_Idle, tethysName), nullptr);
#else
    ResourceManager::LoadResourceFile_49C170("PARSPEAK.BAN", nullptr);
#endif
    field_F4_resources.field_0_resources[MenuResIds::eParamiteSpeak] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kParamiteSpeakResID, TRUE, FALSE);
    const AnimRecord& rec = AnimRec(AnimId::MenuParamiteSpeak_Idle);
    field_20_animation.Set_Animation_Data_409C80(rec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eParamiteSpeak]);
    Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eParamite_Idle);
}

static s32 DrawMenuStringWithShadow(PrimHeader** ppOt, Alive::Font& field_120_font, const char_type* text, s16 x, s16 y, u8 r, u8 g, u8 b, s32& polyOffset)
{
    s32 polyOff = polyOffset;
    polyOff = field_120_font.DrawString_4337D0(
        ppOt,
        text,
        x,
        y,
        TPageAbr::eBlend_0,
        1,
        0,
        Layer::eLayer_AbeMenu_32,
        r,
        g,
        b,
        polyOff,
        FP_FromInteger(1),
        640,
        0);

    polyOffset = field_120_font.DrawString_4337D0(
        ppOt,
        text,
        x + 2,
        y + 2,
        TPageAbr::eBlend_0,
        1,
        0,
        Layer::eLayer_AbeMenu_32,
        0,
        0,
        0,
        polyOff,
        FP_FromInteger(1),
        640,
        0);
    return polyOffset;
}

ALIVE_VAR(1, 0xBB43F0, FP, sTextYPos_BB43F0, {});
ALIVE_VAR(1, 0xBB43E4, FP, dword_BB43E4, {});

static void RenderScrollableTextEntries(
    PrimHeader** ot, s32& targetEntry, s32& selectedEntry, s32 totalItemsCount,
    FP& TextYPos, FP& TextYPos2, const char_type* field_234_pStr, const SaveFileRec* stringList, Alive::Font& field_120_font, s32& polyOffset)
{
    s32 i_start = 0;
    s32 i_end = 0;
    s32 entryPicker = selectedEntry;

    if (selectedEntry != targetEntry && TextYPos > FP_FromInteger(0))
    {
        entryPicker = targetEntry;
        selectedEntry = targetEntry;
    }

    if (selectedEntry == targetEntry)
    {
        if (TextYPos == FP_FromInteger(0))
        {
            i_start = -2;
            i_end = 2;
        }
        else if (TextYPos < FP_FromInteger(0))
        {
            TextYPos += TextYPos2;
            if (TextYPos >= FP_FromInteger(0))
            {
                TextYPos = FP_FromInteger(0);
                i_start = -2;
                i_end = 2;
            }
            else
            {
                TextYPos2 -= FP_FromDouble(0.2);
                if (TextYPos2 <= FP_FromInteger(0))
                {
                    TextYPos2 = FP_FromInteger(0);
                }
                i_start = -2;
                i_end = 3;
            }
        }
        else if (TextYPos - TextYPos2 > FP_FromInteger(0))
        {
            TextYPos -= TextYPos2;
            TextYPos2 -= FP_FromDouble(0.2);
            if (TextYPos2 <= FP_FromInteger(0))
            {
                TextYPos2 = FP_FromInteger(0);
            }
            i_start = -3;
            i_end = 2;
        }
        else
        {
            TextYPos = FP_FromInteger(0);
            i_start = -2;
            i_end = 2;
        }
    }
    else if (selectedEntry > targetEntry)
    {
        targetEntry = selectedEntry;
        TextYPos = FP_FromInteger(26) - FP_FromDouble(4.5);
        TextYPos2 = FP_FromDouble(4.5) - FP_FromDouble(0.2);
        i_start = -3;
        i_end = 2;
    }
    else if (selectedEntry < targetEntry)
    {
        targetEntry = selectedEntry;
        TextYPos = FP_FromDouble(4.5) - FP_FromInteger(26);
        TextYPos2 = FP_FromDouble(4.5) - FP_FromDouble(0.2);
        i_start = -2;
        i_end = 3;
    }

    for (s32 i = i_start; i <= i_end; i++)
    {
        s32 v9 = entryPicker + i;
        if (v9 >= 0 && v9 < totalItemsCount)
        {
            field_234_pStr = stringList[v9].field_0_fileName;
            s32 currEntryWidth = field_120_font.MeasureWidth_4336C0(field_234_pStr, FP_FromInteger(1));

            //Entry X alignment (of questionable quality) for long words
            s16 x = currEntryWidth >= 336 ? 16 : (368 - static_cast<s16>(currEntryWidth)) / 2;
            //TextYPos is entry height?
            s16 y = FP_GetExponent(TextYPos + FP_FromDouble(0.5)) + static_cast<s16>(26 * i) + 112;
            if (i)
            {
                //Draw non-highlighted entry
                polyOffset = DrawMenuStringWithShadow(ot, field_120_font, field_234_pStr, x, y, 210, 150, 80, polyOffset);
            }
            else
            {
                //Draw highlighted entry
                polyOffset = DrawMenuStringWithShadow(ot, field_120_font, field_234_pStr, x, y, 255, 218, 140, polyOffset);
            }
            entryPicker = selectedEntry;
        }
    }
}

#if TETHYS_AE_MAINMENU_FR
const MainMenuText sControllerMenuButtonCaptions_Text_562628[TETHYS_AE_MMT_sControllerMenuButtonCaptions_Text_562628_COUNT] = {TETHYS_AE_MMT_sControllerMenuButtonCaptions_Text_562628_ROWS};
#else
const MainMenuText sControllerMenuButtonCaptions_Text_562628[3] = {
    {34, 27, "x", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {331, 204, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {32, 203, "c", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u}};
#endif

const SaveFileRec aKeyboard_1[2] = //used SaveFileRec as workaround for RenderScrollableTextEntries()
    {
        {"Keyboard", 0},
        {"Game Pad", 0}};

ALIVE_VAR(1, 0xBB43D8, s32, sControllerEntryToSelect_BB43D8, 0);
ALIVE_VAR(1, 0xBB43F4, s32, sSelectedControllerEntry_BB43F4, 0);
ALIVE_VAR(1, 0x55E838, s32, sControllerCount_55E838, ALIVE_COUNTOF(aKeyboard_1));

void MainMenuController::ControllerMenu_Render_Text_4D26C0(PrimHeader** ot)
{
    s32 polyOffset = 0;
    RenderScrollableTextEntries(ot, sControllerEntryToSelect_BB43D8, sSelectedControllerEntry_BB43F4, sControllerCount_55E838, sTextYPos_BB43F0, dword_BB43E4, field_234_pStr, aKeyboard_1, field_120_font, polyOffset);

    for (s32 i = 0; i < ALIVE_COUNTOF(sControllerMenuButtonCaptions_Text_562628); i++)
    {
        MainMenuController::DrawMenuText_4D20D0(&sControllerMenuButtonCaptions_Text_562628[i], ot, &field_120_font, &polyOffset, 1);
    }
}

ALIVE_VAR(1, 0xBB4418, s16, word_BB4418, 0);

void MainMenuController::Demo_And_FMV_List_Render_4D4F30(PrimHeader** ppOt)
{
    if (word_BB4418)
    {
        word_BB4418 = sDoesCreditsControllerExist_5C1B90;
        return;
    }

    word_BB4418 = sDoesCreditsControllerExist_5C1B90;

    if (field_230_target_entry_index != field_250_selected_entry_index)
    {
        if (field_254 != FP_FromInteger(0))
        {
            field_230_target_entry_index = field_250_selected_entry_index;
        }
        else if (field_230_target_entry_index <= field_250_selected_entry_index)
        {
            if (field_230_target_entry_index < field_250_selected_entry_index)
            {
                field_254 = FP_FromInteger(-26);
                field_258 = FP_FromInteger(6);
                field_250_selected_entry_index = field_230_target_entry_index;
            }
        }
        else
        {
            field_254 = FP_FromInteger(26);
            field_258 = FP_FromInteger(6);
            field_250_selected_entry_index = field_230_target_entry_index;
        }
    }

    if (field_254 > FP_FromInteger(0))
    {
        field_254 -= field_258;

        if (field_254 <= FP_FromInteger(0))
        {
            field_254 = FP_FromInteger(0);
        }
        else
        {
            field_258 -= FP_FromDouble(0.2);
            if (field_258 <= FP_FromInteger(0))
            {
                field_258 = FP_FromInteger(0);
            }
        }
    }
    else if (field_254 < FP_FromInteger(0))
    {
        field_254 += field_258;

        if (field_254 >= FP_FromInteger(0))
        {
            field_254 = FP_FromInteger(0);
        }
        else
        {
            field_258 -= FP_FromDouble(0.2);
            if (field_258 <= FP_FromInteger(0))
            {
                field_258 = FP_FromInteger(0);
            }
        }
    }

#if TETHYS_AE_MAINMENU_FR
    const MainMenuText stru_5625F8[TETHYS_AE_MMT_stru_5625F8_COUNT] = {TETHYS_AE_MMT_stru_5625F8_ROWS};
#else
    const MainMenuText stru_5625F8[2] = {
        {32, 27, "x", 3u, 0u, 0u, 0u, 0.75f, 0u, 0u, 0u, 0u},
        {331, 204, "esc", 3u, 0u, 0u, 0u, 0.75f, 0u, 0u, 0u, 0u}};
#endif

    s32 polyIndex = 0;
    for (const MainMenuText& text : stru_5625F8)
    {
        DrawMenuText_4D20D0(&text, ppOt, &field_120_font, &polyIndex, 1);
    }

    s32 loopCount = -2;
    do
    {
        s32 idx = field_230_target_entry_index + loopCount;
        if (idx >= 0 && idx <= sMenuItemCount_561538 - 1)
        {
            field_234_pStr = pDemosOrFmvs_BB4414.mDemoRec[idx].field_0_display_name;
            s32 textWidth = field_120_font.MeasureWidth_4336C0(field_234_pStr, FP_FromInteger(1));
            s16 nextTextXPos = 0;
            if (textWidth >= 336)
            {
                nextTextXPos = 16;
            }
            else
            {
                nextTextXPos = static_cast<s16>((368 - textWidth) / 2);
            }

            const s16 textYPos = static_cast<s16>((FP_GetExponent(field_254 + FP_FromDouble(0.5))) + 26 * loopCount + 117);
            if (loopCount)
            {
                polyIndex = field_120_font.DrawString_4337D0(ppOt, field_234_pStr, nextTextXPos, textYPos, TPageAbr::eBlend_0, 1, 0, Layer::eLayer_AbeMenu_32, 210, 150, 80, polyIndex, FP_FromInteger(1), 640, 0);
            }
            else
            {
                polyIndex = field_120_font.DrawString_4337D0(ppOt, field_234_pStr, nextTextXPos, textYPos, TPageAbr::eBlend_0, 1, 0, Layer::eLayer_AbeMenu_32, 255, 218, 140, polyIndex, FP_FromInteger(1), 640, 0);
            }
            polyIndex = field_120_font.DrawString_4337D0(ppOt, field_234_pStr, nextTextXPos + 2, textYPos + 2, TPageAbr::eBlend_0, 1, 0, Layer::eLayer_AbeMenu_32, 0, 0, 0, polyIndex, FP_FromInteger(1), 640, 0);
        }
        loopCount++;
    }
    while (loopCount < 2);
}

void MainMenuController::t_Unload_AbeSpeak_Res_4D49F0()
{
    ResourceManager::FreeResource_49C330(field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak]);
    field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] = nullptr;
}


void MainMenuController::t_Load_AbeSpeak_Res_4D4A20()
{
    ResourceManager::Reclaim_Memory_49C470(0);

    if (!ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, FALSE, FALSE))
    {
        ResourceManager::LoadResourceFile_49C170("ABESPEAK.BAN", 0);
    }

    field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, TRUE, FALSE);

    field_25C_Inside_FMV_Screen = 0;
    field_25E_Inside_CheatLevelSelect_Screen = 0;
}

ALIVE_VAR(1, 0x55C128, s32, dword_55C128, 0);

MainMenuNextCam MainMenuController::Page_FMV_Level_Update_4D4AB0(u32 input_held)
{
    sEnableCheatFMV_5C1BEC = 0;
    sEnableCheatLevelSelect_5C1BEE = 0;

    if (sMovie_ref_count_BB4AE4 > 0)
    {
        // Do nothing if a movie is playing
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }

    s32 inputToUse = 0;
    if (field_204_prev_pressed && field_204_prev_pressed == sInputObject_5BD4E0.field_0_pads[sCurrentControllerIndex_5C1BBE].field_0_pressed)
    {
        field_202_input_hold_down_timer--;
        if (field_202_input_hold_down_timer == 0)
        {
            inputToUse = field_204_prev_pressed;
            field_202_input_hold_down_timer = 4;
        }
        else
        {
            inputToUse = input_held;
        }
    }
    else
    {
        field_202_input_hold_down_timer = 15;
        field_204_prev_pressed = sInputObject_5BD4E0.field_0_pads[sCurrentControllerIndex_5C1BBE].field_0_pressed;
        inputToUse = input_held;
    }

    if (inputToUse & (InputCommands::Enum::eLeft | InputCommands::Enum::eUp))
    {
        if (field_230_target_entry_index > 0 && field_254 == FP_FromInteger(0))
        {
            field_230_target_entry_index--;
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
        }
    }
    else if (inputToUse & (InputCommands::Enum::eRight | InputCommands::Enum::eDown))
    {
        if (field_230_target_entry_index < sMenuItemCount_561538 - 1 && field_254 == FP_FromInteger(0))
        {
            field_230_target_entry_index++;
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
        }
    }

    if (inputToUse & InputCommands::Enum::ePageUp)
    {
        if (field_254 == FP_FromInteger(0))
        {
            if (field_230_target_entry_index <= 3)
            {
                field_230_target_entry_index = 0;
            }
            else
            {
                field_230_target_entry_index -= 3;
            }
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
        }
    }
    else if (inputToUse & InputCommands::Enum::ePageDown)
    {
        if (field_254 == FP_FromInteger(0))
        {
            if (field_230_target_entry_index >= sMenuItemCount_561538 - 3)
            {
                field_230_target_entry_index = sMenuItemCount_561538 - 1;
            }
            else
            {
                field_230_target_entry_index += 3;
            }
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
        }
    }

    if (inputToUse & InputCommands::Enum::eBack)
    {
        field_23C_T80.Clear(Flags::eBit25_CheatLevelSelectLoading);
        return MainMenuNextCam(MainMenuCams::eMainMenuCam);
    }

    if (!(inputToUse & InputCommands::Enum::eUnPause_OrConfirm))
    {
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }

    if (field_25C_Inside_FMV_Screen)
    {
        MenuFMV* pMenuFMV = &pDemosOrFmvs_BB4414.mFmvRec[field_230_target_entry_index];
        if (pMenuFMV->field_A_fmv_id >= 0)
        {
            FmvInfo* pFmvRecord = Path_Get_FMV_Record_460F70(pMenuFMV->field_4_level_id, pMenuFMV->field_A_fmv_id);
            Get_fmvs_sectors_494460(pFmvRecord->field_0_pName, 0, 0, &input_held, 0, 0);
            sLevelId_dword_5CA408 = static_cast<u32>(pMenuFMV->field_4_level_id);

            dword_55C128 = -1;

            auto pMovie = ae_new<Movie>();
            if (pMovie)
            {
                pMovie->ctor_4DFDE0(pFmvRecord->field_4_id, input_held, pFmvRecord->field_6_flags & 1, pFmvRecord->field_8_flags, pFmvRecord->field_A_volume);
            }

            while (sMovie_ref_count_BB4AE4)
            {
                if (pMovie->field_6_flags.Get(BaseGameObject::eUpdatable_Bit2))
                {
                    if (!pMovie->field_6_flags.Get(BaseGameObject::eDead_Bit3) && (!sNum_CamSwappers_5C1B66 || pMovie->field_6_flags.Get(BaseGameObject::eUpdateDuringCamSwap_Bit10)))
                    {
                        pMovie->VUpdate();
                    }
                }
            }
            stru_5C3110.Free_433130();
            gPsxDisplay_5C1130.PutCurrentDispEnv_41DFA0();
            pScreenManager_5BB5F4->DecompressCameraToVRam_40EF60(reinterpret_cast<u16**>(gMap_5C3030.field_2C_camera_array[0]->field_C_pCamRes));
            pScreenManager_5BB5F4->MoveImage_40EB70();
            pScreenManager_5BB5F4->field_40_flags |= 0x10000; // Render enable flag
            GetSoundAPI().SND_Restart();
        }
        else
        {
            sDoesCreditsControllerExist_5C1B90 = 1;
            field_240_credits_current_cam = 1;
            field_1F4_credits_next_frame = sGnFrame_5C1B84 + 160;
            gMap_5C3030.SetActiveCam_480D30(LevelIds::eCredits_16, 1, 1, CameraSwapEffects::eInstantChange_0, 0, 0);
        }
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }

    field_23C_T80.Set(Flags::eBit25_CheatLevelSelectLoading);

    field_244_lvl_id = pDemosOrFmvs_BB4414.mDemoRec[field_230_target_entry_index].field_4_level;
    field_246_path_id = pDemosOrFmvs_BB4414.mDemoRec[field_230_target_entry_index].field_6_path;
    field_248_camera = pDemosOrFmvs_BB4414.mDemoRec[field_230_target_entry_index].field_8_camera;
    field_24A_abeXOff = pDemosOrFmvs_BB4414.mDemoRec[field_230_target_entry_index].field_C_abe_x_off;
    field_24C_abeYOff = pDemosOrFmvs_BB4414.mDemoRec[field_230_target_entry_index].field_E_abe_y_off;
    field_24E_start_scale = pDemosOrFmvs_BB4414.mDemoRec[field_230_target_entry_index].field_A_id; // some how id and scale ??

    return MainMenuNextCam(MainMenuCams::eGameIsLoading_ShaddapCam, NO_SELECTABLE_BUTTONS);
}

#if TETHYS_AE_MAINMENU_FR
MainMenuText sLoadButtonGraphics[TETHYS_AE_MMT_sLoadButtonGraphics_COUNT] = {TETHYS_AE_MMT_sLoadButtonGraphics_ROWS};
#else
MainMenuText sLoadButtonGraphics[2] = {
    {32, 27, "x", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {331, 204, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u}};
#endif

ALIVE_VAR(1, 0xBB43E8, s32, sSelectedSavedGameIdx_BB43E8, 0);

void MainMenuController::tLoadGame_Render_4D44D0(PrimHeader** ot)
{
    s32 polyOffset = 0;
    RenderScrollableTextEntries(
        ot, sSavedGameToLoadIdx_BB43FC, sSelectedSavedGameIdx_BB43E8, sTotalSaveFilesCount_BB43E0,
        sTextYPos_BB43F0, dword_BB43E4, field_234_pStr, sSaveFileRecords_BB31D8, field_120_font, polyOffset);

    if (sTotalSaveFilesCount_BB43E0 <= 0) // max save files count
    {
        DrawMenuStringWithShadow(ot, field_120_font, TETHYS_AE_MM_TEXT(TETHYS_AE_MM_NO_SAVED_GAMES, "No Saved Games"), 120, 110, 255, 218, 140, polyOffset);
    }
    for (auto& menuGraphic : sLoadButtonGraphics)
    {
        DrawMenuText_4D20D0(&menuGraphic, ot, &field_120_font, &polyOffset, 1);
    }
}

void MainMenuController::AbeMotions_Render_4D25E0(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, &sAbeMotions_562448[0], ALIVE_COUNTOF(sAbeMotions_562448), 0);
}

#ifdef TETHYS_SATURN
u32 Tethys_ResHeapSize(); // SATURN: AE ResourceManager.cpp, the bound heap's size

// SATURN (review RV1, R3's open item; retargeted by the GameSpeak split): the
// most a speaker page asks of the heap once Abe's two heads are freed
// (SligSpeak_Load_4D3090 and its three twins). With a cart, its whole head, one
// block of its whole sectors (a cartridge's heap always passes). Without one,
// its idle piece plus its LARGEST phrase piece, one phrase piece being resident
// at a time (Tethys_MenuAnimRes): 213 to 277 KB, where the whole Slig and
// Glukkon heads staged 688,128 and 768,000 B on the 838,856 B heap and made
// 469.ae.1 refuse those pages. A speaker whose pieces are not ALL in this
// level's archive is refused too: its idle would load nothing and a phrase
// would play on the wrong block. Refused = the error sound, the page stays (a
// record that cannot fit would wedge the loader ten seconds before its named
// fatal). Bytes, not contiguity: the load compacts first and the locked blocks
// sit at the top (last-fit).
static bool Tethys_SpeakerFits(s32 speaker, u8** ppAbe, u8** ppAbe2)
{
    static const char_type* const kWhole[5] = {nullptr, "SLGSPEAK.BAN", "GLKSPEAK.BAN", "SCRSPEAK.BAN", "PARSPEAK.BAN"};
    static const s16 kIdle[5] = {0, MainMenuController::eSlig_Idle, MainMenuController::eGlukkon_Idle,
                                 MainMenuController::eScrab_Idle, MainMenuController::eParamite_Idle};
    const u32 kSlack = 16384; // block headers, alignment, the loader's own small blocks
    char_type name[sizeof(kTethysSpeakName)];
    const char_type* pFile = Tethys_SpeakIdleFile(kWhole[speaker], kIdle[speaker], name);
    const LvlFileRecord* pRec = sLvlArchive_5BC520.Find_File_Record_433160(pFile);
    if (!pRec)
    {
        return false;
    }
    u32 need = (static_cast<u32>(pRec->field_10_num_sectors) << 11) + kSlack;
    if (pFile == name)
    {
        u32 most = 0;
        for (s32 i = 1; i < static_cast<s32>(ALIVE_COUNTOF(sMainMenuFrameTable_561CC8)); i++)
        {
            if (sMainMenuFrameTable_561CC8[i].field_4_menu_res_id == MenuResIds::eSligSpeak + speaker - 1
                && Tethys_IsSpeakPhrase(i))
            {
                Tethys_SpeakPieceName(name, i);
                const LvlFileRecord* pPiece = sLvlArchive_5BC520.Find_File_Record_433160(name);
                if (!pPiece)
                {
                    return false;
                }
                if (static_cast<u32>(pPiece->field_10_num_sectors) > most)
                {
                    most = static_cast<u32>(pPiece->field_10_num_sectors);
                }
            }
        }
        need += most << 11;
    }
    u32 freed = 0;
    if (ppAbe)
    {
        freed += ResourceManager::Get_Header_49C410(ppAbe)->field_0_size;
    }
    if (ppAbe2)
    {
        freed += ResourceManager::Get_Header_49C410(ppAbe2)->field_0_size;
    }
    const u32 used = sManagedMemoryUsedSize_AB4A04 > freed ? sManagedMemoryUsedSize_AB4A04 - freed : 0u;
    return used + need <= Tethys_ResHeapSize();
}
#endif

MainMenuNextCam MainMenuController::Gamespeak_Update_4D1FC0(u32 input_held)
{
    field_230_target_entry_index = 0;

    if (input_held & InputCommands::Enum::eBack)
    {
        return MainMenuNextCam(MainMenuCams::eMainMenuCam);
    }

    if (!(input_held & InputCommands::Enum::eUnPause_OrConfirm))
    {
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }

#ifdef TETHYS_SATURN
    // SATURN (review RV1, the GameSpeak split): see Tethys_SpeakerFits.
    if (field_1FC_button_index >= 1 && field_1FC_button_index <= 4
        && !Tethys_SpeakerFits(field_1FC_button_index,
                               field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak],
                               field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2]))
    {
        SFX_Play_46FA90(SoundEffect::ElectricZap_39, 0);
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }
#endif

    switch (field_1FC_button_index)
    {
        case 0:
            return MainMenuNextCam(MainMenuCams::eAbeGamespeakCam, NO_SELECTABLE_BUTTONS);
        case 1:
            return MainMenuNextCam(MainMenuCams::eSligGamespeakCam, NO_SELECTABLE_BUTTONS);
        case 2:
            return MainMenuNextCam(MainMenuCams::eGlukkonGamespeakCam, NO_SELECTABLE_BUTTONS);
        case 3:
            return MainMenuNextCam(MainMenuCams::eScrabGamespeakCam, NO_SELECTABLE_BUTTONS);
        case 4:
            return MainMenuNextCam(MainMenuCams::eParamiteGamespeakCam, NO_SELECTABLE_BUTTONS);
        default:
            return MainMenuNextCam(MainMenuCams::eNoChange);
    }
}

void MainMenuController::RenderOnScreenTextHelper(PrimHeader** ot, const MainMenuText* menuTextArray, s32 count, s8 isSingleChar)
{
    s32 polyIndex = 0;

    for (s32 i = 0; i < count; i++)
    {
        MainMenuController::DrawMenuText_4D20D0(&menuTextArray[i], ot, &field_120_font, &polyIndex, isSingleChar);
    }
}

#if TETHYS_AE_MAINMENU_FR
MainMenuText sMTxt_Gamespeak_5623B8[TETHYS_AE_MMT_sMTxt_Gamespeak_5623B8_COUNT] = {TETHYS_AE_MMT_sMTxt_Gamespeak_5623B8_ROWS};
#else
MainMenuText sMTxt_Gamespeak_5623B8[2] = {
    {330, 204, "esc", 3u, 0u, 0u, 0u, 0.75f, 0u, 0u, 0u, 0u},
    {35, 205, "x", 3u, 0u, 0u, 0u, 0.75f, 0u, 0u, 0u, 0u},
};
#endif

#if TETHYS_AE_MAINMENU_FR
MainMenuText sMTxt_Gamespeak_5623E8[TETHYS_AE_MMT_sMTxt_Gamespeak_5623E8_COUNT] = {TETHYS_AE_MMT_sMTxt_Gamespeak_5623E8_ROWS};
#else
MainMenuText sMTxt_Gamespeak_5623E8[2] = {
    {35, 205, "x", 3u, 0u, 0u, 0u, 0.75f, 0u, 0u, 0u, 0u},
    {331, 205, "esc", 3u, 0u, 0u, 0u, 0.75f, 0u, 0u, 0u, 0u},
};
#endif

#if TETHYS_AE_MAINMENU_FR
MainMenuText sMTxt_NewGame_562598[TETHYS_AE_MMT_sMTxt_NewGame_562598_COUNT] = {TETHYS_AE_MMT_sMTxt_NewGame_562598_ROWS};
#else
MainMenuText sMTxt_NewGame_562598[3] = {
    {165, 211, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {161, 164, "x", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
};
#endif

void MainMenuController::Gamespeak_Render_4D24F0(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, sMTxt_Gamespeak_5623B8, 2, 1);
}

void MainMenuController::Options_Render_4D2540(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, sMTxt_Gamespeak_5623E8, 2, 1);
}

void MainMenuController::BackStory_Or_NewGame_Render_4D2630(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, sMTxt_NewGame_562598, 2, 1);
}

MainMenuNextCam MainMenuController::Page_Front_Update_4D0720(u32 input)
{
#if DEVELOPER_MODE
    static bool first = true;
    if (first && gBootToLoadScreen)
    {
        first = false;
        // Force enter pressed
        input |= InputCommands::Enum::eUnPause_OrConfirm;
        // Force load game selected
        field_1FC_button_index = 2;
    }

#endif
    // Reset time out if any input detected
    if (sInputObject_5BD4E0.field_0_pads[0].field_0_pressed)
    {
        field_1F8_page_timeout = 0;
        bLongerTimeoutToNextDemo_5C1B9A = 0;
    }

    // Go to loading a demo screen if no input after time out, after one demo plays the next time out is lower if input isn't pressed
#if defined(TETHYS_SATURN) && !TETHYS_AE_SAV_RECORDS_CURRENT
    // SATURN (D-T3): no attract demo until the ATTR records are current (QuikSave.hpp).
    if (false)
#else
    if (field_1F8_page_timeout > (bLongerTimeoutToNextDemo_5C1B9A ? 300 : 1500))
#endif
    {
        bLongerTimeoutToNextDemo_5C1B9A = 1;
        field_1FC_button_index = 0;
        return MainMenuNextCam(MainMenuCams::eDemoIsLoading_ShaddapCam, NO_SELECTABLE_BUTTONS);
    }

    // Enter pressed on selected menu item?
    if (input & InputCommands::Enum::eUnPause_OrConfirm)
    {
        if (field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak])
        {
            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_OK);
        }

        switch (field_1FC_button_index)
        {
            case 0:
                // Begin
                return MainMenuNextCam(MainMenuCams::eBackstory_Or_NewGameCam);
            case 1:
                // Quit
                Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_GoodBye);
                return MainMenuNextCam(MainMenuCams::eDummyBlankCam);
            case 2:
                // Load
                field_230_target_entry_index = 0;
                return MainMenuNextCam(MainMenuCams::eLoadGameMenuCam, NO_SELECTABLE_BUTTONS);
            case 3:
                // Options
                return MainMenuNextCam(MainMenuCams::eOptionsCam);
            case 4:
                // Game speak
                field_230_target_entry_index = 0;
                return MainMenuNextCam(MainMenuCams::eGamespeakCharacterSelectionCam);
        }
    }

    if (sEnableCheatFMV_5C1BEC)
    {
        // To FMV list menu
        sEnableCheatFMV_5C1BEC = 0;
        field_25C_Inside_FMV_Screen = 1;
        pDemosOrFmvs_BB4414.mFmvRec = &sFmvs_561540[0];
        sMenuItemCount_561538 = ALIVE_COUNTOF(sFmvs_561540);
        field_230_target_entry_index = 0;
        field_250_selected_entry_index = 0;
        field_254 = FP_FromInteger(0);
        field_258 = FP_FromInteger(0);
        return MainMenuNextCam(MainMenuCams::eCheatMenu_SelectFMVCam, NO_SELECTABLE_BUTTONS);
    }

    if (sEnableCheatLevelSelect_5C1BEE)
    {
        // To level select menu
        sEnableCheatLevelSelect_5C1BEE = 0;
        field_25E_Inside_CheatLevelSelect_Screen = 1;
        pDemosOrFmvs_BB4414.mDemoRec = &gPerLvlData_561700[0];
        sMenuItemCount_561538 = ALIVE_COUNTOF(gPerLvlData_561700) - 2; // exclude menu and credits levels
        field_230_target_entry_index = 0;
        field_250_selected_entry_index = 0;
        field_254 = FP_FromInteger(0);
        field_258 = FP_FromInteger(0);
        return MainMenuNextCam(MainMenuCams::eCheatMenu_SelectLevelCam, NO_SELECTABLE_BUTTONS);
    }

    return MainMenuNextCam(MainMenuCams::eNoChange);
}

void MainMenuController::Page_Front_Render_4D24B0(PrimHeader** ot)
{
    RenderOnScreenTextHelper(ot, &sMMT_FrontPage_5623A0[0], ALIVE_COUNTOF(sMMT_FrontPage_5623A0), 1);
}

ALIVE_VAR(1, 0xbb43dc, s16, word_BB43DC, 0);
ALIVE_VAR(1, 0x5c1b88, s32, sGameStartedFrame_5C1B88, 0);
#ifdef TETHYS_SATURN
extern "C" void Tethys_PlayClockSet(u32 seconds); // src/save_saturn.cxx: the time played (509)
#endif

MainMenuNextCam MainMenuController::LoadNewGame_Update_4D0920(u32 /*input*/)
{
    // TODO: De-dupe the big parts of duplicated code in here
    if (field_23C_T80.Get(Flags::eBit21_LoadingSave))
    {
        if (field_23C_T80.Get(Flags::eBit18_Loading))
        {
            // Wait for load to complete
            if (!field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak])
            {
                pResourceManager_5C1BB0->LoadingLoop_465590(FALSE);
            }
            const AnimRecord& abeSpeakRec = AnimRec(AnimId::MenuAbeSpeak_Idle);
            field_20_animation.Set_Animation_Data_409C80(abeSpeakRec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2]);

            ResourceManager::FreeResource_49C330(field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak]);
            field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] = nullptr;

            ResourceManager::Reclaim_Memory_49C470(0);

            if (!pPauseMenu_5C9300)
            {
                pPauseMenu_5C9300 = ae_new<PauseMenu>();
                if (pPauseMenu_5C9300)
                {
                    pPauseMenu_5C9300->ctor_48FB80();
                }
            }

            if (sActiveHero_5C1B68 == spAbe_554D5C)
            {
                sActiveHero_5C1B68 = ae_new<Abe>();
                if (sActiveHero_5C1B68)
                {
                    const AnimRecord& mudWalkRec = AnimRec(AnimId::Mudokon_Walk);
                    sActiveHero_5C1B68->ctor_44AD10(mudWalkRec.mFrameTableOffset, 85, 57, 55);
                }
            }

            if (field_208_transition_obj)
            {
                field_208_transition_obj->field_6_flags.Set(BaseGameObject::eDead_Bit3);
            }

            if (field_20C_pUnused)
            {
                field_20C_pUnused->field_6_flags.Set(BaseGameObject::eDead_Bit3);
            }

            if (field_210_pUnused)
            {
                field_210_pUnused->field_6_flags.Set(BaseGameObject::eDead_Bit3);
            }

            field_6_flags.Set(BaseGameObject::eDead_Bit3);

            sActiveHero_5C1B68->field_B8_xpos = FP_FromInteger(0);
            sActiveHero_5C1B68->field_BC_ypos = FP_FromInteger(0);

            Quicksave_LoadActive_4C9170();

            return MainMenuNextCam(MainMenuCams::eNoChange);
        }

        field_23C_T80.Set(Flags::eBit18_Loading);
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }

    if (!field_23C_T80.Get(Flags::eBit18_Loading))
    {
        field_23C_T80.Set(Flags::eBit18_Loading);
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }

    if (!field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak])
    {
        pResourceManager_5C1BB0->LoadingLoop_465590(FALSE);
    }

    const AnimRecord& abeIdleRec = AnimRec(AnimId::MenuAbeSpeak_Idle);
    field_20_animation.Set_Animation_Data_409C80(abeIdleRec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2]);

    ResourceManager::FreeResource_49C330(field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak]);
    field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] = nullptr;
    ResourceManager::Reclaim_Memory_49C470(0);

    if (!pPauseMenu_5C9300)
    {
        pPauseMenu_5C9300 = ae_new<PauseMenu>();
        if (pPauseMenu_5C9300)
        {
            pPauseMenu_5C9300->ctor_48FB80();
        }
    }

    if (sActiveHero_5C1B68 == spAbe_554D5C)
    {
        sActiveHero_5C1B68 = ae_new<Abe>();
        if (sActiveHero_5C1B68)
        {
            const AnimRecord& rec = AnimRec(AnimId::Mudokon_Walk);
            sActiveHero_5C1B68->ctor_44AD10(rec.mFrameTableOffset, 85, 57, 55);
        }
    }

    if (field_23C_T80.Get(Flags::eBit25_CheatLevelSelectLoading))
    {
        field_23C_T80.Clear(Flags::eBit25_CheatLevelSelectLoading);

        sActiveHero_5C1B68->SetUpdateDelay(1);
        gMap_5C3030.SetActiveCam_480D30(field_244_lvl_id, field_246_path_id, field_248_camera, CameraSwapEffects::eInstantChange_0, 0, 0);

        const PathBlyRec* pPathData = Path_Get_Bly_Record_460F30(field_244_lvl_id, field_246_path_id);
        sActiveHero_5C1B68->field_B8_xpos = FP_FromInteger(field_24A_abeXOff - pPathData->field_4_pPathData->field_1A_abe_start_xpos);
        sActiveHero_5C1B68->field_BC_ypos = FP_FromInteger(field_24C_abeYOff - pPathData->field_4_pPathData->field_1C_abe_start_ypos);

        if (field_24E_start_scale == -1)
        {
            sActiveHero_5C1B68->field_CC_sprite_scale = FP_FromDouble(1.0);
            sActiveHero_5C1B68->field_D6_scale = 1;
            sActiveHero_5C1B68->field_20_animation.field_C_render_layer = Layer::eLayer_AbeMenu_32;
        }
        else if (field_24E_start_scale == -2)
        {
            sActiveHero_5C1B68->field_CC_sprite_scale = FP_FromDouble(0.5);
            sActiveHero_5C1B68->field_D6_scale = 0;
            sActiveHero_5C1B68->field_20_animation.field_C_render_layer = Layer::eLayer_AbeMenu_Half_13;
        }
    }
    else
    {
        gMap_5C3030.SetActiveCam_480D30(LevelIds::eMines_1, 1, 4, CameraSwapEffects::ePlay1FMV_5, 12402, 0);
        sActiveHero_5C1B68->field_B8_xpos = FP_FromInteger(837);
        sActiveHero_5C1B68->field_BC_ypos = FP_FromInteger(1300);
        sActiveHero_5C1B68->field_F8_LastLineYPos = FP_FromInteger(1400);
    }

    if (field_208_transition_obj)
    {
        field_208_transition_obj->field_6_flags.Set(BaseGameObject::eDead_Bit3);
    }

    if (field_20C_pUnused)
    {
        field_20C_pUnused->field_6_flags.Set(BaseGameObject::eDead_Bit3);
    }

    if (field_210_pUnused)
    {
        field_210_pUnused->field_6_flags.Set(BaseGameObject::eDead_Bit3);
    }

    field_6_flags.Set(BaseGameObject::eDead_Bit3);

    return MainMenuNextCam(MainMenuCams::eNoChange);
}

EXPORT MainMenuNextCam MainMenuController::BackStory_Or_NewGame_Update_4D1C60(u32 input_held)
{
    if (input_held & InputCommands::Enum::eUnPause_OrConfirm)
    {
        if (field_1FC_button_index == 0) // Show backstory
        {
            FmvInfo* pFmvRecord = Path_Get_FMV_Record_460F70(LevelIds::eMenu_0, 4u);

            if (!GetGameAutoPlayer().IsRecording() && !GetGameAutoPlayer().IsPlaying())
            {
                while (Input_IsVKPressed_4EDD40(VK_RETURN))
                {
                    SYS_EventsPump_494580();
                }
            }

            u32 fmvSector = 0;
            Get_fmvs_sectors_494460(pFmvRecord->field_0_pName, nullptr, nullptr, &fmvSector, 0, 0);
            sLevelId_dword_5CA408 = 0;

            auto pMovie = ae_new<Movie>();
            if (pMovie)
            {
                pMovie->ctor_4DFDE0(
                    pFmvRecord->field_4_id,
                    input_held,
                    pFmvRecord->field_6_flags & 1,
                    pFmvRecord->field_8_flags,
                    pFmvRecord->field_A_volume);
            }

            while (sMovie_ref_count_BB4AE4)
            {
                if (pMovie->field_6_flags.Get(BaseGameObject::eUpdatable_Bit2))
                {
                    if (!(pMovie->field_6_flags.Get(BaseGameObject::eDead_Bit3) && (!sNum_CamSwappers_5C1B66 || (pMovie->field_6_flags.Get(BaseGameObject::eUpdateDuringCamSwap_Bit10)))))
                    {
                        pMovie->VUpdate();
                    }
                }
            }

            gPsxDisplay_5C1130.PutCurrentDispEnv_41DFA0();
            pScreenManager_5BB5F4->DecompressCameraToVRam_40EF60((u16**) gMap_5C3030.field_2C_camera_array[0]->field_C_pCamRes);
            pScreenManager_5BB5F4->MoveImage_40EB70();
            pScreenManager_5BB5F4->field_40_flags |= 0x10000; // Render enable flag
            GetSoundAPI().SND_Restart();
            field_1FC_button_index = 1; // Select start game
            return MainMenuNextCam(MainMenuCams::eNoChange);
        }
        else if (field_1FC_button_index == 1) // Start game
        {
            sCurrentControllerIndex_5C1BBE = 0;
            sGameStartedFrame_5C1B88 = sGnFrame_5C1B84;
#ifdef TETHYS_SATURN
            Tethys_PlayClockSet(0); // SATURN 509: the time played starts again (src/save_saturn.cxx)
#endif
            return MainMenuNextCam(MainMenuCams::eGameIsLoading_ShaddapCam, NO_SELECTABLE_BUTTONS);
        }
    }
    else if (input_held & InputCommands::Enum::eBack) // Escape/back
    {
        ResourceManager::Reclaim_Memory_49C470(0);
        if (!ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, FALSE, FALSE))
        {
            // TODO: Fix the types
            ResourceManager::LoadResourceFile_49C130("ABESPEAK.BAN",
                                                     reinterpret_cast<ResourceManager::TLoaderFn>(callback_4D06E0),
                                                     reinterpret_cast<Camera*>(this), nullptr);
        }
        word_BB43DC = 1;
        field_23C_T80.Clear(Flags::eBit25_CheatLevelSelectLoading);
        return MainMenuNextCam(MainMenuCams::eMainMenuCam);
    }

    return MainMenuNextCam(MainMenuCams::eNoChange);
}

void MainMenuController::BackStory_Or_NewGame_Load_4D1BA0()
{
    ResourceManager::FreeResource_49C330(field_F4_resources.field_0_resources[MenuResIds::eAbeIntro]);
    field_F4_resources.field_0_resources[MenuResIds::eAbeIntro] = nullptr;
    word_BB43DC = 0;
}

void MainMenuController::BackStory_Or_NewGame_Unload_4D1BE0()
{
    if (!word_BB43DC)
    {
        ResourceManager::Reclaim_Memory_49C470(0);
        if (!ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, FALSE, FALSE))
        {
            // TODO: Fix the types
            ResourceManager::LoadResourceFile_49C130("ABESPEAK.BAN",
                                                     reinterpret_cast<ResourceManager::TLoaderFn>(callback_4D06E0),
                                                     reinterpret_cast<Camera*>(this), nullptr);
        }
    }
    pResourceManager_5C1BB0->LoadingLoop_465590(FALSE);
}

void MainMenuController::remove_ISO9660_Suffix_4D1660(char_type* out, const char_type* in)
{
    while (*in)
    {
        if (*in == ';')
        {
            *out = '\0';
            break;
        }

        *out = static_cast<s8>(tolower(*in));
        in++;
        out++;
    }
}

s8 MainMenuController::checkIfDemoFileExists_4D1430(char_type* input)
{
#if defined(TETHYS_SATURN)
    // SATURN (U1c MM12, T10): the PC looked for a demo's level file in its CD
    // emulation folders and on its drives (access_impl, MainMenu.cpp below).
    // Every level of the game is on this one disc (cd/data_ae, read by name
    // through the CD seam), so the answer is always yes. The demo then loads
    // its ATTRnnnn.SAV record from ST.LVL, converted to big-endian offline
    // (tools/ae/ae_save_schema.py), and plays the camera's own Demo chunk.
    (void) input;
    return 1;
#else
    char_type* inputMod = input;
    if (inputMod[0] == '\\')
    {
        inputMod++;
    }
    char_type buffer[256] = {};
    MainMenuController::remove_ISO9660_Suffix_4D1660(buffer, inputMod);

    char_type fileName[256] = {};
    strcpy(fileName, sCdEmu_Path1_C14620);
    strcat(fileName, buffer);
    if (access_impl(fileName, 0) == 0)
    {
        return 1;
    }
    strcpy(fileName, sCdEmu_Path2_C144C0);
    strcat(fileName, buffer);
    if (access_impl(fileName, 0) == 0)
    {
        return 1;
    }

    if (!sCdRomDrives_5CA488[0])
    {
        return 0;
    }
    strcpy(fileName, sCdEmu_Path3_C145A0);
    strcat(fileName, buffer);
    fileName[0] = sCdRomDrives_5CA488[0];

    while (access_impl(fileName, 0) != 0)
    {
        fileName[0] = (sCdRomDrives_5CA488++)[1];
        if (!fileName[0])
        {
            return 0;
        }
    }
    if (fileName[0])
    {
        return 1;
    }
    else
    {
        return 0;
    }
#endif // TETHYS_SATURN: checkIfDemoFileExists_4D1430
}

// true if demo was started manually from the demos menu,
// false if demo was started automatically due to idling
ALIVE_VAR(1, 0x5C1B9C, s16, gIsDemoStartedManually_5C1B9C, FALSE);

ALIVE_VAR(1, 0x5C1BA2, u8, sCurrentDemoIdForIdlingDemoPlayback_5C1BA2, 0);
MainMenuNextCam MainMenuController::LoadDemo_Update_4D1040(u32)
{
    const s32 maxDemoId = ALIVE_COUNTOF(sDemos_5617F0);
#if defined(TETHYS_SATURN) && !TETHYS_AE_SAV_RECORDS_CURRENT
    // SATURN (D-T3): no record is played until the ATTR records are current
    // (QuikSave.hpp); back where the demo came from, as the PC's skipped demo.
    field_1F8_page_timeout = 0;
    return MainMenuNextCam(gIsDemoStartedManually_5C1B9C ? MainMenuCams::eDemoSelectionCam : MainMenuCams::eMainMenuCam);
#endif

    if (field_23C_T80.Get(Flags::eBit18_Loading))
    {
        s16 demoId = sDemoIdChosenFromDemoMenu_5C1B9E;
        if (!gIsDemoStartedManually_5C1B9C)
        {
            demoId = sCurrentDemoIdForIdlingDemoPlayback_5C1BA2;
        }
        if (demoId >= maxDemoId)
        {
            demoId = 0;
        }
        const s32 levelId = static_cast<s32>(sDemos_5617F0[demoId].field_4_level);
        char_type lvFilename[256] = {};
        strcpy(lvFilename, "ATTRACT");
        memset(&lvFilename[8], 0, 0xF8u);
        strcpy(&lvFilename[7], CdLvlName(sDemos_5617F0[demoId].field_4_level));
        auto lvFilenameNoPrefix = &lvFilename[7];

        while (!MainMenuController::checkIfDemoFileExists_4D1430(lvFilenameNoPrefix) && !MainMenuController::checkIfDemoFileExists_4D1430(lvFilename))
        {
            sLevelId_dword_5CA408 = levelId;
            if (gIsDemoStartedManually_5C1B9C)
            {
                dword_55C128 = -1;
            }
            if (!Display_Full_Screen_Message_Blocking_465820(Path_Get_Unknown(sDemos_5617F0[demoId].field_4_level), MessageType::eSkipDemo_2))
            {
                field_1F8_page_timeout = 0;
                if (gIsDemoStartedManually_5C1B9C)
                {
                    return MainMenuNextCam(MainMenuCams::eDemoSelectionCam);
                }
                else
                {
                    return MainMenuNextCam(MainMenuCams::eMainMenuCam);
                }
            }
        }

        if (field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] == 0)
        {
            pResourceManager_5C1BB0->LoadingLoop_465590(0);
        }
        const AnimRecord& abeIdleRec = AnimRec(AnimId::MenuAbeSpeak_Idle);
        field_20_animation.Set_Animation_Data_409C80(abeIdleRec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2]);
        ResourceManager::FreeResource_49C330(field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak]);
        field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] = nullptr;
        ResourceManager::Reclaim_Memory_49C470(0);

        if (sActiveHero_5C1B68 == spAbe_554D5C)
        {
            auto abe = ae_new<Abe>();
            if (abe)
            {
                const AnimRecord& rec = AnimRec(AnimId::Mudokon_Walk);
                sActiveHero_5C1B68 = abe->ctor_44AD10(rec.mFrameTableOffset, 85, 57, 55);
                sActiveHero_5C1B68->field_B8_xpos = FP_FromInteger(0);
                sActiveHero_5C1B68->field_BC_ypos = FP_FromInteger(0);
            }
            else
            {
                sActiveHero_5C1B68 = nullptr;
            }
        }

        gAttract_5C1BA0 = 1;

        if (field_208_transition_obj)
        {
            field_208_transition_obj->field_6_flags.Set(Options::eDead_Bit3);
        }
        if (field_20C_pUnused)
        {
            field_20C_pUnused->field_6_flags.Set(Options::eDead_Bit3);
        }
        if (field_210_pUnused)
        {
            field_210_pUnused->field_6_flags.Set(Options::eDead_Bit3);
        }
        field_6_flags.Set(Options::eDead_Bit3);

        demoId = sDemoIdChosenFromDemoMenu_5C1B9E;
        if (gIsDemoStartedManually_5C1B9C)
        {
            // play the manually picked demo
            demoId = sDemoIdChosenFromDemoMenu_5C1B9E;
        }
        else
        {
#if defined(TETHYS_SATURN)
            // SATURN: the image's own arithmetic (French LoadDemo_Update,
            // 0x4D12C2): the counter is incremented FIRST, wraps to 1 past the
            // list length, and the demo is entry counter - 1. RELIVE's
            // post-increment reaches entry maxDemoId, one past the table, before
            // it wraps: a garbage ATTR id, a resource that is not there, a null
            // dereferenced by the copy below.
            if (++sCurrentDemoIdForIdlingDemoPlayback_5C1BA2 > maxDemoId)
            {
                sCurrentDemoIdForIdlingDemoPlayback_5C1BA2 = 1;
            }
            demoId = static_cast<s16>(sCurrentDemoIdForIdlingDemoPlayback_5C1BA2 - 1);
#else
            if (sCurrentDemoIdForIdlingDemoPlayback_5C1BA2 > maxDemoId)
            {
                // all the "idling" demos have been played, wrap around
                sCurrentDemoIdForIdlingDemoPlayback_5C1BA2 = 0;
            }
            demoId = sCurrentDemoIdForIdlingDemoPlayback_5C1BA2++; // take the pre-incremented value
#endif
        }

        char_type file[32] = {};
        sprintf(file, "ATTR%04d.SAV", sDemos_5617F0[demoId].field_A_id);
        ResourceManager::LoadResourceFile_49C170(file, nullptr);
        u8** resource = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::ResourceType::Resource_NxtP, AEResourceID::kUnknownResID_0, 1, 0);
#ifdef TETHYS_SATURN
        // SATURN (review RV1): CheatController tests this handle, the PC did not
        // here. ST.LVL carries ATTR0000..0027 today; a missing record would copy
        // 8 KB of the low address space into the quicksave: named instead.
        if (!resource)
        {
            Tethys_Fatal("demo: ATTR record missing");
        }
#endif
        sActiveQuicksaveData_BAF7F8 = *(reinterpret_cast<Quicksave*>(*resource));
        ResourceManager::FreeResource_49C330(resource);

        if (gIsDemoStartedManually_5C1B9C)
        {
            sActiveQuicksaveData_BAF7F8.field_200_accumulated_obj_count = 1024;
        }
        Quicksave_LoadActive_4C9170();
    }
    else
    {
        field_23C_T80.Set(Flags::eBit18_Loading);
    }
    return MainMenuNextCam(MainMenuCams::eNoChange);
}

MainMenuNextCam MainMenuController::DemoSelect_Update_4D0E10(u32 input)
{
    gAttract_5C1BA0 = 0;
    gIsDemoStartedManually_5C1B9C = FALSE;

    s32 input_or_field_204 = input;
    if (field_204_prev_pressed && field_204_prev_pressed == sInputObject_5BD4E0.field_0_pads[sCurrentControllerIndex_5C1BBE].field_0_pressed)
    {
        field_202_input_hold_down_timer--;
        if (field_202_input_hold_down_timer == 0)
        {
            input_or_field_204 = field_204_prev_pressed;
            field_202_input_hold_down_timer = 4;
        }
    }
    else
    {
        field_202_input_hold_down_timer = 15;
        field_204_prev_pressed = sInputObject_5BD4E0.field_0_pads[sCurrentControllerIndex_5C1BBE].field_0_pressed;
    }

    if (input_or_field_204 & (InputCommands::Enum::eUp | InputCommands::Enum::eLeft))
    {
        // move to previous entry
        if (field_230_target_entry_index > 0 && field_254 == FP_FromInteger(0))
        {
            field_230_target_entry_index--;
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
        }
    }
    else if (input_or_field_204 & (InputCommands::Enum::eDown | InputCommands::Enum::eRight))
    {
        // move to next entry
        if (field_230_target_entry_index < sMenuItemCount_561538 - 1 && field_254 == FP_FromInteger(0))
        {
            field_230_target_entry_index++;
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
        }
    }

    if (input_or_field_204 & InputCommands::Enum::ePageUp)
    {
        // move one whole page back
        if (field_230_target_entry_index > 0 && field_254 == FP_FromInteger(0))
        {
            field_230_target_entry_index -= 3;
            if (field_230_target_entry_index < 0)
            {
                field_230_target_entry_index = 0;
            }
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
        }
    }
    else if (input_or_field_204 & InputCommands::Enum::ePageDown)
    {
        // move one whole page forward
        if (field_230_target_entry_index < sMenuItemCount_561538 - 1 && field_254 == FP_FromInteger(0))
        {
            field_230_target_entry_index += 3;
            if (field_230_target_entry_index > sMenuItemCount_561538 - 1)
            {
                field_230_target_entry_index = sMenuItemCount_561538 - 1;
            }
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
        }
    }

    if (input_or_field_204 & InputCommands::Enum::eBack)
    {
        return MainMenuNextCam(MainMenuCams::eOptionsCam, 1); //Esc Pressed
    }

    if (input_or_field_204 & InputCommands::Enum::eUnPause_OrConfirm)
    {
#if defined(TETHYS_SATURN) && !TETHYS_AE_SAV_RECORDS_CURRENT
        // SATURN (D-T3): the ATTR records are not current yet (QuikSave.hpp).
        SFX_Play_46FA90(SoundEffect::ElectricZap_39, 0);
        return MainMenuNextCam(MainMenuCams::eNoChange);
#endif
        // selected a demo for playing
        gIsDemoStartedManually_5C1B9C = TRUE;
        sDemoIdChosenFromDemoMenu_5C1B9E = field_230_target_entry_index;
        return MainMenuNextCam(MainMenuCams::eDemoIsLoading_ShaddapCam, NO_SELECTABLE_BUTTONS); //Enter Pressed
    }

    return MainMenuNextCam(MainMenuCams::eNoChange); // Nothing Pressed
}

EXPORT MainMenuNextCam MainMenuController::tLoadGame_Input_4D3EF0(u32 input)
{
    bool indexChanged = false;

    // Escape ?
    if (input & InputCommands::Enum::eBack)
    {
        // Go back to start page
        field_23C_T80.Clear(Flags::eBit21_LoadingSave);
        field_23A_Inside_LoadGame_Screen = 0;
        return MainMenuNextCam(MainMenuCams::eMainMenuCam, 2);
    }
    // Up a single save
    else if (input & InputCommands::Enum::eUp)
    {
        if (sSelectedSavedGameIdx_BB43E8 > 0 && !sTextYPos_BB43F0.fpValue)
        {
            sSelectedSavedGameIdx_BB43E8--;
            indexChanged = true;
        }
    }
    // Down a single save
    else if (input & InputCommands::Enum::eDown)
    {
        if (sSelectedSavedGameIdx_BB43E8 < sTotalSaveFilesCount_BB43E0 - 1 && !sTextYPos_BB43F0.fpValue)
        {
            sSelectedSavedGameIdx_BB43E8++;
            indexChanged = true;
        }
    }
    else if (input & InputCommands::Enum::ePageUp)
    {
        // Page up underflow
        if (sSelectedSavedGameIdx_BB43E8 >= 3 && !sTextYPos_BB43F0.fpValue)
        {
            sSelectedSavedGameIdx_BB43E8 -= 3;
            indexChanged = true;
        }
        else
        {
            sSelectedSavedGameIdx_BB43E8 = 0;
            indexChanged = true;
        }
    }
    else if (input & InputCommands::Enum::ePageDown)
    {
        // Page down overflow
        if (sSelectedSavedGameIdx_BB43E8 < sTotalSaveFilesCount_BB43E0 - 3 && !sTextYPos_BB43F0.fpValue)
        {
            sSelectedSavedGameIdx_BB43E8 += 3;
            indexChanged = true;
        }
        else
        {
            sSelectedSavedGameIdx_BB43E8 = sTotalSaveFilesCount_BB43E0 - 1;
            indexChanged = true;
        }
    }

    if (indexChanged)
    {
        SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
    }

    if (input & InputCommands::Enum::eUnPause_OrConfirm)
    {
        // No save to load, go back
        if (sTotalSaveFilesCount_BB43E0 == 0)
        {
            // Go back to start page
            field_23C_T80.Clear(Flags::eBit21_LoadingSave);
            field_23A_Inside_LoadGame_Screen = 0;
            return MainMenuNextCam(MainMenuCams::eMainMenuCam, 2);
        }

#ifdef TETHYS_SATURN
        // SATURN (U1c T10/SG5, decision D-T2): the list holds the backup-RAM
        // slots of the device as "<slot digit> <camera code>"
        // (Quicksave_FindSaves_4D4150); the digit names the slot, read and
        // checksummed into the quicksave (QuikSave.cpp). A slot that fails
        // leaves the page as the PC's missing file did.
        if (!Quicksave_ReadSlot_Saturn(sSaveFileRecords_BB31D8[sSavedGameToLoadIdx_BB43FC].field_0_fileName[0] - '1'))
        {
            SFX_Play_46FA90(SoundEffect::ElectricZap_39, 0);
            return MainMenuNextCam(MainMenuCams::eNoChange);
        }
#else
        // Load selected save
        char_type filename[40] = {};
        strcpy(filename, sSaveFileRecords_BB31D8[sSavedGameToLoadIdx_BB43FC].field_0_fileName);
        strcat(filename, ".sav");

        std::string strPath = FS::GetPrefPath() + filename;
        IO_FileHandleType hFile = IO_Open(strPath.c_str(), "rb");

        if (!hFile)
        {
            return MainMenuNextCam(MainMenuCams::eNoChange);
        }

        IO_Read(hFile, &sActiveQuicksaveData_BAF7F8, sizeof(Quicksave), 1u);
        IO_Close(hFile);
#endif

        field_23C_T80.Set(Flags::eBit21_LoadingSave);
        return MainMenuNextCam(MainMenuCams::eGameIsLoading_ShaddapCam, NO_SELECTABLE_BUTTONS);
    }

    return MainMenuNextCam(MainMenuCams::eNoChange);
}

void MainMenuController::tLoadGame_Load_4D42F0()
{
    field_23A_Inside_LoadGame_Screen = 6;
    field_230_target_entry_index = 0;
    field_1FC_button_index = NO_SELECTABLE_BUTTONS;
    Quicksave_FindSaves_4D4150();
    sSelectedSavedGameIdx_BB43E8 = sSavedGameToLoadIdx_BB43FC;
    field_23C_T80.Clear(Flags::eBit15_unused);
    field_1F4_credits_next_frame = 0;
}

EXPORT void sub_4A2D40()
{
    NOT_IMPLEMENTED();
}


MainMenuNextCam MainMenuController::Options_Update_4D1AB0(u32 input)
{
    if (!(input & InputCommands::Enum::eUnPause_OrConfirm))
    {
        if (input & InputCommands::Enum::eBack)
        {
            Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_OK, 0);
            return MainMenuNextCam(MainMenuCams::eMainMenuCam);
        }
        else
        {
            return MainMenuNextCam(MainMenuCams::eNoChange);
        }
    }
    Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_OK, 0);

    switch (field_1FC_button_index)
    {
        case 0:
        {
#ifdef TETHYS_SATURN
            // SATURN (U1c MM17, AO ao261.24 twin): one input device, the pad, so
            // the Keyboard / Game Pad chooser has nothing to choose: straight to
            // the remap page (sJoystickEnabled_5C9F70 is 1 on this port).
            return MainMenuNextCam(MainMenuCams::eRemapInputsCam);
#else
            return MainMenuNextCam(MainMenuCams::eControllerSelectionCam);
#endif
        }
        case 1:
        {
            field_250_selected_entry_index = 0;
            field_254 = FP_FromInteger(0);
            field_258 = FP_FromInteger(0);
            pDemosOrFmvs_BB4414.mDemoRec = &sDemos_5617F0[0];
            sMenuItemCount_561538 = ALIVE_COUNTOF(sDemos_5617F0);
            const AnimRecord& abeIdleRec = AnimRec(AnimId::MenuAbeSpeak_Idle);
            field_20_animation.Set_Animation_Data_409C80(abeIdleRec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2]);
            Load_Anim_Pal_4D06A0(&field_20_animation);
            field_230_target_entry_index = 0;
            return MainMenuNextCam(MainMenuCams::eDemoSelectionCam, NO_SELECTABLE_BUTTONS);
        }
        default:
        {
            if (input & InputCommands::Enum::eBack)
            {
                Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_OK, 0);
                return MainMenuNextCam(MainMenuCams::eMainMenuCam);
            }
            else
            {
                return MainMenuNextCam(MainMenuCams::eNoChange);
            }
        }
    }
}

MainMenuNextCam MainMenuController::AbeMotions_Update_4D1F50(u32 input)
{
    if (sNum_CamSwappers_5C1B66 > 0)
    {
        // Camera is changing - stay in this screen
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }

    // To the game speak screen
    if (input & InputCommands::Enum::eUnPause_OrConfirm)
    {
        SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
        return MainMenuNextCam(MainMenuCams::eGamespeakCharacterSelectionCam);
    }

    // Return to previous screen
    if (input & InputCommands::Enum::eBack)
    {
        return MainMenuNextCam(MainMenuCams::eOptionsCam);
    }
    else
    {
        // No input - stay in this screen
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }
}

MainMenuNextCam MainMenuController::PSX_Cooperative_Mode_Update_4D49B0(u32 /*input*/)
{
    const u32 held = sInputObject_5BD4E0.field_0_pads[0].field_C_held;
    if (held & (InputCommands::Enum::eUnPause_OrConfirm | InputCommands::Enum::eBack))
    {
        return MainMenuNextCam(MainMenuCams::eBackstory_Or_NewGameCam);
    }

    return MainMenuNextCam(MainMenuCams::eNoChange);
}

MainMenuNextCam MainMenuController::PSX_Gamemode_Selection_Update_4D48C0(u32 input)
{
    if (input & InputCommands::Enum::eUnPause_OrConfirm)
    {
        sGameStartedFrame_5C1B88 = sGnFrame_5C1B84;
#ifdef TETHYS_SATURN
        Tethys_PlayClockSet(0); // SATURN 509: the time played starts again (src/save_saturn.cxx)
#endif
        sCurrentControllerIndex_5C1BBE = 0;
        const Bool32 twoPlayerModeSelected = field_1FC_button_index == 1;

        MainMenuController::Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_FollowMe);
        if (field_23C_T80.Get(Flags::eBit25_CheatLevelSelectLoading))
        {
            return MainMenuNextCam(MainMenuCams::eGameIsLoading_ShaddapCam);
        }

        // apparently cam 11 was originally for the cooperative mode
        // description screen on the PSX
        return twoPlayerModeSelected ? MainMenuNextCam(MainMenuCams::eDummyBlankCam) : MainMenuNextCam(MainMenuCams::eBackstory_Or_NewGameCam);
    }
    else if (input & InputCommands::Enum::eBack)
    {
        if (field_23C_T80.Get(Flags::eBit25_CheatLevelSelectLoading))
        {
            return MainMenuNextCam(MainMenuCams::eCheatMenu_SelectLevelCam);
        }

        MainMenuController::Set_Anim_4D05E0(MainMenuGamespeakAnimIds::eAbe_OK);
        return MainMenuNextCam(MainMenuCams::eMainMenuCam);
    }

    return MainMenuNextCam(MainMenuCams::eNoChange);
}

ALIVE_VAR(1, 0xBB43F8, s32, dword_BB43F8, 0);
ALIVE_VAR(1, 0xBB43EC, s32, sButtonToRemapIdx_BB43EC, 0);

void MainMenuController::RemapInput_Load_4D17E0()
{
    const AnimRecord& rec = AnimRec(AnimId::MenuHighlight_ButtonRemapSquare);
    field_158_animation.Set_Animation_Data_409C80(rec.mFrameTableOffset, nullptr);
    sButtonToRemapIdx_BB43EC = 0;
    dword_BB43F8 = 0;
}

void MainMenuController::ControllerMenu_Load_4D16B0()
{
    sControllerEntryToSelect_BB43D8 = sJoystickEnabled_5C9F70;
    sSelectedControllerEntry_BB43F4 = sJoystickEnabled_5C9F70;
}

#if TETHYS_AE_MAINMENU_FR
const char_type* sInputButtonNames_562790[8] = {TETHYS_AE_MM_INPUT_NAMES_ROWS};
#else
const char_type* sInputButtonNames_562790[8] = {
    "Run",
    "Sneak",
    "Jump",
    "Speak 1",
    "Action",
    "Throw",
    "Fart/Roll",
    "Speak 2"};
#endif


#if TETHYS_AE_MAINMENU_FR
const MainMenuText kTextInfo_5626A0[TETHYS_AE_MMT_kTextInfo_5626A0_COUNT] = {TETHYS_AE_MMT_kTextInfo_5626A0_ROWS};
#else
const MainMenuText kTextInfo_5626A0[10] = {
    {35, 34, "x", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {331, 204, "esc", 3u, 0u, 0u, 0u, 0.75, 0u, 0u, 0u, 0u},
    {152, 75, kRun, 3u, 0u, 0u, 0u, 0.88f, 1u, 0u, 0u, 0u},
    {152, 107, kSneak, 3u, 0u, 0u, 0u, 0.88f, 1u, 0u, 0u, 0u},
    {152, 140, kJump, 3u, 0u, 0u, 0u, 0.88f, 1u, 0u, 0u, 0u},
    {152, 172, kSpeak1, 3u, 0u, 0u, 0u, 0.88f, 1u, 0u, 0u, 0u},
    {250, 75, kAction, 3u, 0u, 0u, 0u, 0.88f, 1u, 0u, 0u, 0u},
    {250, 107, kThrow, 3u, 0u, 0u, 0u, 0.88f, 1u, 0u, 0u, 0u},
    {250, 140, kFart, 3u, 0u, 0u, 0u, 0.88f, 1u, 0u, 0u, 0u},
    {250, 172, kSpeak2, 3u, 0u, 0u, 0u, 0.88f, 1u, 0u, 0u, 0u}};
#endif

void MainMenuController::RemapInput_Render_4D2A10(PrimHeader** ppOt)
{
    s32 polyIndex = 0;
    if (dword_BB43F8 == 3)
    {
        if (sJoystickEnabled_5C9F70)
        {
            field_234_pStr = TETHYS_AE_MM_TEXT(TETHYS_AE_MM_PRESS_BUTTON, "Press button to use");
        }
        else
        {
            field_234_pStr = TETHYS_AE_MM_TEXT(TETHYS_AE_MM_PRESS_KEY, "Press key to use");
        }

        s32 textWidth = field_120_font.MeasureWidth_4336C0(field_234_pStr, FP_FromInteger(1));
        s32 nextTextXPos = 0;
        if (textWidth >= 336)
        {
            nextTextXPos = 16;
        }
        else
        {
            nextTextXPos = (368 - textWidth) / 2;
        }
        polyIndex = field_120_font.DrawString_4337D0(ppOt, field_234_pStr, nextTextXPos, 88, TPageAbr::eBlend_0, 1, 0, Layer::eLayer_Menu_41, 40, 20, 0, polyIndex, FP_FromInteger(1), 640, 0);
        char_type buffer[512] = {};
        sprintf(buffer, TETHYS_AE_MM_TEXT(TETHYS_AE_MM_FOR_FMT, "for %s"), sInputButtonNames_562790[sButtonToRemapIdx_BB43EC]);
        field_234_pStr = buffer;
        textWidth = field_120_font.MeasureWidth_4336C0(buffer, FP_FromInteger(1));
        if (textWidth >= 336)
        {
            nextTextXPos = 16;
        }
        else
        {
            nextTextXPos = (368 - textWidth) / 2;
        }
        polyIndex = field_120_font.DrawString_4337D0(ppOt, field_234_pStr, nextTextXPos, 120, TPageAbr::eBlend_0, 1, 0, Layer::eLayer_Menu_41, 40, 20, 0, polyIndex, FP_FromInteger(1), 640, 0);
#ifdef TETHYS_SATURN
        // SATURN (U1c MM21, AO 307.ao.1 twin): the pad remap swaps two buttons
        // and START cancels (src/sys_saturn.cxx Input_Remap_492680): there is no
        // BackSpace, no Esc, and no unbound state. The Oddysee disc's words.
        field_234_pStr = TETHYS_AE_MM_TEXT(TETHYS_AE_MM_START_CANCEL, "or Start to cancel");
#else
        field_234_pStr = TETHYS_AE_MM_TEXT(TETHYS_AE_MM_BACKSPACE_ESC, "Press BackSpace for none, Esc to exit");
#endif
        textWidth = field_120_font.MeasureWidth_4336C0(field_234_pStr, FP_FromInteger(1));
        if (textWidth >= 336)
        {
            nextTextXPos = 16;
        }
        else
        {
            nextTextXPos = (368 - textWidth) / 2;
        }
        field_120_font.DrawString_4337D0(ppOt, field_234_pStr, nextTextXPos, 152, TPageAbr::eBlend_0, 1, 0, Layer::eLayer_Menu_41, 40, 20, 0, polyIndex, FP_FromInteger(1), 640, 0);
    }
    else
    {
        if (!sJoystickEnabled_5C9F70)
        {
            // Speak 1
#if TETHYS_AE_MAINMENU_FR
            const MainMenuText speak1Stru_562760 = TETHYS_AE_MMT_speak1Stru_562760_ROWS;
#else
            const MainMenuText speak1Stru_562760 = {152, 174, "-", 3u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u};
#endif

            // Speak 2
#if TETHYS_AE_MAINMENU_FR
            const MainMenuText speak2Stru_562778 = TETHYS_AE_MMT_speak2Stru_562778_ROWS;
#else
            const MainMenuText speak2Stru_562778 = {250, 174, "-", 3u, 0u, 0u, 0u, 0.88f, 0u, 0u, 0u, 0u};
#endif

            DrawMenuText_4D20D0(&speak1Stru_562760, ppOt, &field_120_font, &polyIndex, 1);
            DrawMenuText_4D20D0(&speak2Stru_562778, ppOt, &field_120_font, &polyIndex, 1);
        }

        // Note: OG renders this list backwards
        for (const MainMenuText& item : kTextInfo_5626A0)
        {
            DrawMenuText_4D20D0(&item, ppOt, &field_120_font, &polyIndex, 1);
        }

        // Render "glowing" box around the selected buttons
        u8 rgb = static_cast<u8>(3 * field_1FE_highlite_alpha);
        field_158_animation.field_8_r = rgb;
        field_158_animation.field_A_b = rgb;
        field_158_animation.field_9_g = rgb;
        field_158_animation.vRender_40B820(
            kTextInfo_5626A0[sButtonToRemapIdx_BB43EC + 2].field_0_x - 18,
            kTextInfo_5626A0[sButtonToRemapIdx_BB43EC + 2].field_4_y + 8,
            ppOt, 0, 0);
    }
}

MainMenuNextCam MainMenuController::ControllerMenu_Update_4D16D0(u32 input)
{
    if (input & InputCommands::Enum::eUp)
    {
        if (sSelectedControllerEntry_BB43F4 > 0 && sTextYPos_BB43F0 == FP_FromInteger(0))
        {
            sSelectedControllerEntry_BB43F4--;
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 45, 400);
        }
    }
    else if (input & InputCommands::Enum::eDown)
    {
        if (sSelectedControllerEntry_BB43F4 < sControllerCount_55E838 - 1 && sTextYPos_BB43F0 == FP_FromInteger(0))
        {
            sSelectedControllerEntry_BB43F4++;
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 45, 400);
        }
    }

    if (input & InputCommands::Enum::eBack)
    {
        return MainMenuNextCam(MainMenuCams::eOptionsCam);
    }

    // Enter - set active input device
    if (input & InputCommands::Enum::eUnPause_OrConfirm)
    {
        sJoystickEnabled_5C9F70 = sControllerEntryToSelect_BB43D8;
        Input_Init_Names_491870();
        Input_SaveSettingsIni_492840();
        return MainMenuNextCam(MainMenuCams::eOptionsCam);
    }

#if MISC_PC_MENU_FIXES // OG Change - Allows player to select "Configure Controller" using their gamepad (Square/Circle Button)
    const bool configButtonPressed = input & (InputCommands::Enum::eConfigure | InputCommands::Enum::eDoAction | InputCommands::Enum::eThrowItem);
#else
    const bool configButtonPressed = input & InputCommands::Enum::eConfigure;
#endif

    if (configButtonPressed)
    {
        // c configure controller
        sJoystickEnabled_5C9F70 = sControllerEntryToSelect_BB43D8;
        Input_Init_Names_491870();
        return MainMenuNextCam(MainMenuCams::eRemapInputsCam);
    }
    else
    {
        // Nothing pressed, stay on this screen
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }
}

const InputCommands::Enum kIdxToInput_561F14[8] = {
    InputCommands::Enum::eRun,
    InputCommands::Enum::eSneak,
    InputCommands::Enum::eHop,
    InputCommands::Enum::eSpeak1,
    InputCommands::Enum::eDoAction,
    InputCommands::Enum::eThrowItem,
    InputCommands::Enum::eFartOrRoll,
    InputCommands::Enum::eSpeak2};

MainMenuNextCam MainMenuController::RemapInput_Update_4D1820(u32 input)
{
    if (dword_BB43F8)
    {
        if (dword_BB43F8 == 1 && sInputObject_5BD4E0.IsReleased(InputCommands::Enum::eUnPause_OrConfirm))
        {
            dword_BB43F8 = 2;
            return MainMenuNextCam(MainMenuCams::eNoChange);
        }

        if (field_208_transition_obj->field_26_bDone)
        {
            dword_BB43F8 = 3;
            if (Input_Remap_492680(kIdxToInput_561F14[sButtonToRemapIdx_BB43EC]))
            {
                dword_BB43F8 = 0;
                field_208_transition_obj->StartTrans_464370(Layer::eLayer_FadeFlash_40, 0, 0, 16);
            }
        }
    }
    else
    {
        // prepare animating the blinking outline of the rectangular input slots
        const AnimRecord& rec = AnimRec(AnimId::MenuHighlight_ButtonRemapSquare);
        field_158_animation.Set_Animation_Data_409C80(rec.mFrameTableOffset, nullptr);

        if (input & InputCommands::Enum::eUp)
        {
            sButtonToRemapIdx_BB43EC--;

            if (sButtonToRemapIdx_BB43EC < 0)
            {
                sButtonToRemapIdx_BB43EC = 7;
            }

            if (!sJoystickEnabled_5C9F70 && (sButtonToRemapIdx_BB43EC == 7 || sButtonToRemapIdx_BB43EC == 3))
            {
                sButtonToRemapIdx_BB43EC--;
            }

            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 45, 400);
        }

        if (input & InputCommands::Enum::eDown)
        {
            sButtonToRemapIdx_BB43EC++;

            if (!sJoystickEnabled_5C9F70 && (sButtonToRemapIdx_BB43EC == 7 || sButtonToRemapIdx_BB43EC == 3))
            {
                sButtonToRemapIdx_BB43EC++;
            }

            if (sButtonToRemapIdx_BB43EC > 7)
            {
                sButtonToRemapIdx_BB43EC = 0;
            }
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 45, 400);
        }

        if (input & InputCommands::Enum::eLeft)
        {
            if (sButtonToRemapIdx_BB43EC >= 4)
            {
                sButtonToRemapIdx_BB43EC -= 4;
            }
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 45, 400);
        }

        if (input & InputCommands::Enum::eRight)
        {
            if (sButtonToRemapIdx_BB43EC < 4)
            {
                sButtonToRemapIdx_BB43EC += 4;
            }
            SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 45, 400);
        }

        if (input & InputCommands::Enum::eBack)
        {
            Input_SaveSettingsIni_492840();
            field_1FC_button_index = NO_SELECTABLE_BUTTONS;
            return MainMenuNextCam(MainMenuCams::eAbesMotionKeysCam);
        }

        if (input & InputCommands::Enum::eUnPause_OrConfirm)
        {
            field_208_transition_obj->StartTrans_464370(Layer::eLayer_FadeFlash_40, 1, 0, 16);
            dword_BB43F8 = 1;
            return MainMenuNextCam(MainMenuCams::eNoChange);
        }
    }
    return MainMenuNextCam(MainMenuCams::eNoChange);
}

void MainMenuController::tLoadGame_Unload_4D4360()
{
    field_23C_T80.Clear(Flags::eBit15_unused);

    sub_4A2D40();

    if (field_23C_T80.Get(Flags::eBit21_LoadingSave))
    {
        for (auto& ppRes : field_F4_resources.field_0_resources)
        {
            if (field_20_animation.field_20_ppBlock != ppRes)
            {
                ResourceManager::FreeResource_49C330(ppRes);
                ppRes = nullptr;
            }
        }
    }
}

#if defined(TETHYS_SATURN)
extern "C" void Tethys_ReturnToBios(void); // src/sys_saturn.cxx (AO 306.ao.1)
#endif

void MainMenuController::Game_Force_Quit_Load_4D1A90()
{
#if defined(TETHYS_SATURN)
    // SATURN (U4 T11, decision D-S5, AO 306.ao.1 twin): QUIT GOES BACK TO THE
    // BIOS, this platform's desktop, which is the faithful reading of the PC's
    // exit. Here and not after the game loop: the loop's exit runs AE's PC
    // shutdown chain (resource manager, every object, sound and display
    // teardown), which only delays a reset on a console. This page loads once
    // the quit transition is over, so the screen is already black. Should
    // SYS_Exit ever return, the PC path below ends the loop and main.cxx parks
    // on a named fatal.
    Tethys_ReturnToBios();
#endif
    sBreakGameLoop_5C2FE0 = TRUE;
}

#ifdef TETHYS_SATURN
template <typename TFnOnGameSpeak> // SATURN: member template, see MainMenu.hpp
MainMenuNextCam MainMenuController::HandleGameSpeakInput(u32 input_held, TFnOnGameSpeak fnOnGameSpeak)
#else
MainMenuNextCam MainMenuController::HandleGameSpeakInput(u32 input_held, std::function<MainMenuNextCam(InputCommands::Enum cmd)> fnOnGameSpeak)
#endif
{
    field_20_animation.field_4_flags.Set(AnimFlags::eBit3_Render);
    field_20_animation.field_4_flags.Set(AnimFlags::eBit2_Animate);

    if (field_230_target_entry_index == 8)
    {
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }

    if (Input_IsChanting_45F260())
    {
        field_230_target_entry_index = 1;
        return fnOnGameSpeak(InputCommands::Enum::eChant);
    }
    // Hi
    else if (input_held & InputCommands::Enum::eGameSpeak1) // 0x400
    {
        field_230_target_entry_index = 0;
        return fnOnGameSpeak(InputCommands::Enum::eGameSpeak1);
    }
    // Git 'im
    else if (input_held & InputCommands::Enum::eGameSpeak4) // 0x2000
    {
        field_230_target_entry_index = 1;
        return fnOnGameSpeak(InputCommands::Enum::eGameSpeak4);
    }
    // Freeze
    else if (input_held & InputCommands::Enum::eGameSpeak3) // 0x1000
    {
        field_230_target_entry_index = 2;
        return fnOnGameSpeak(InputCommands::Enum::eGameSpeak3);
    }
    // Here boy
    else if (input_held & InputCommands::Enum::eGameSpeak2) // 0x800
    {
        field_230_target_entry_index = 3;
        return fnOnGameSpeak(InputCommands::Enum::eGameSpeak2);
    }
    // Bs
    else if (input_held & InputCommands::Enum::eGameSpeak6) // 0x8000
    {
        field_230_target_entry_index = 4;
        return fnOnGameSpeak(InputCommands::Enum::eGameSpeak6);
    }
    // Look out
    else if (input_held & InputCommands::Enum::eGameSpeak7) // 0x10000
    {
        field_230_target_entry_index = 5;
        return fnOnGameSpeak(InputCommands::Enum::eGameSpeak7);
    }
    // S'mo bs
    else if (input_held & InputCommands::Enum::eGameSpeak5) // 0x4000
    {
        field_230_target_entry_index = 6;
        return fnOnGameSpeak(InputCommands::Enum::eGameSpeak5);
    }
    // Laugh
    else if (input_held & InputCommands::Enum::eGameSpeak8) // 0x20000
    {
        field_230_target_entry_index = 7;
        return fnOnGameSpeak(InputCommands::Enum::eGameSpeak8);
    }
    else if (input_held & InputCommands::Enum::eBack) // 0x200000
    {
        // Exit

        field_230_target_entry_index = 8;
        field_1FC_button_index = NO_SELECTABLE_BUTTONS;

        if (field_210_pUnused)
        {
            // TODO: Recover type
            u16* pUnknown = (u16*) field_210_pUnused;
            pUnknown[124] = 1;
            field_210_pUnused = nullptr;
        }

        return fnOnGameSpeak(InputCommands::Enum::eBack);
    }
    else
    {
        if (field_210_pUnused)
        {
            // TODO: Recover type
            u16* pUnknown = (u16*) field_210_pUnused;
            pUnknown[124] = 1;
            field_210_pUnused = nullptr;
        }
        return MainMenuNextCam(MainMenuCams::eNoChange);
    }
}

void MainMenuController::HandleCreditsControllerUpdate()
{
    if (sInputObject_5BD4E0.isPressed(InputCommands::Enum::eBack))
    {
        sDoesCreditsControllerExist_5C1B90 = 0;
        gMap_5C3030.SetActiveCam_480D30(LevelIds::eMenu_0, 1, 6, CameraSwapEffects::eInstantChange_0, 0, 0);
        return;
    }

    if (field_1F4_credits_next_frame <= static_cast<s32>(sGnFrame_5C1B84))
    {
        const auto currentCam = field_240_credits_current_cam + 1;
        field_240_credits_current_cam = currentCam;
        field_1F4_credits_next_frame = sGnFrame_5C1B84 + 160;
        if (gMap_5C3030.field_2_current_path == 2)
        {
            if (currentCam > 22)
            {
                field_240_credits_current_cam = 1;
                gMap_5C3030.SetActiveCam_480D30(LevelIds::eCredits_16, 1, static_cast<s16>(field_240_credits_current_cam), CameraSwapEffects::eTopToBottom_3, 0, 0);
            }
            else
            {
                gMap_5C3030.SetActiveCam_480D30(LevelIds::eCredits_16, 2, static_cast<s16>(currentCam), CameraSwapEffects::eTopToBottom_3, 0, 0);
            }
        }
        else
        {
            if (currentCam > 36)
            {
                sDoesCreditsControllerExist_5C1B90 = 0;
                gMap_5C3030.SetActiveCam_480D30(LevelIds::eMenu_0, 1, 6, CameraSwapEffects::eInstantChange_0, 0, 0);
                return;
            }
            gMap_5C3030.SetActiveCam_480D30(LevelIds::eCredits_16, 1, static_cast<s16>(field_240_credits_current_cam), CameraSwapEffects::eTopToBottom_3, 0, 0);
        }
    }
}

// Todo: needs cleanup
void MainMenuController::HandleMainMenuUpdate()
{
    if (gMap_5C3030.field_4_current_camera == MainMenuCams::eRemapInputsCam || gMap_5C3030.field_4_current_camera == MainMenuCams::eDummyBlankCam || gMap_5C3030.field_4_current_camera == MainMenuCams::eLoadGameMenuCam)
    {
        MusicController::PlayMusic_47FD60(MusicController::MusicTypes::eTension_4, this, 0, 0);
    }
    else if (gMap_5C3030.field_4_current_camera == MainMenuCams::eBackstory_Or_NewGameCam || gMap_5C3030.field_4_current_camera == MainMenuCams::eGameIsLoading_ShaddapCam)
    {
        MusicController::PlayMusic_47FD60(MusicController::MusicTypes::eSoftChase_8, this, 0, 0);
    }
    else
    {
        MusicController::PlayMusic_47FD60(MusicController::MusicTypes::eNone_0, this, 0, 0);
    }

    UpdateHighliteGlow_4D0630();

    if (ChangeScreenAndIntroLogic_4CF640())
    {
        AnimationAndSoundLogic_4CFE80();
        return;
    }

    AnimationAndSoundLogic_4CFE80();

    if (field_23C_T80.Get(Flags::eBit17_bDisableChangingSelection))
    {
        return;
    }

    MainMenuPage* pPage = &sMainMenuPages_561960[field_214_page_index];

#if defined(TETHYS_AE_START_CAM) && TETHYS_AE_START_CAM > 0
    // SATURN (U4 T15, decision D-K1): THE DEBUG BOOT SPAWN, the twin of AO's
    // tethys_start.mk knob (tethys_start_ae.mk; compiled out when its camera is
    // 0, the default). It goes through the game's OWN level select: the cheat
    // page's arming (Page_FMV_Level_Update_4D4AB0) and then LoadNewGame_Update,
    // which creates the pause menu and Abe and places him the way the level
    // select places him. Nothing is invented, only the menus and the logo film
    // are skipped. Window: the copyright splash (page 16, 150 updates); with
    // TETHYS_AE_START_HOLD it fires only while THROW + SNEAK (C + Z) are held,
    // so the same disc still boots normally.
    if (!sTethysStartDone && pPage->field_0_cam_id == MainMenuCams::eGameBootCopyrightSplashCam && !field_21E_changeScreenState)
    {
#if TETHYS_AE_START_HOLD
        const bool bTethysFire = (Tethys_gPadWord & 0xC0u) == 0xC0u; // eThrowItem | eSneak
#else
        const bool bTethysFire = true;
#endif
        if (bTethysFire)
        {
            sTethysStartDone = 1;
            field_23C_T80.Set(Flags::eBit25_CheatLevelSelectLoading);
            field_244_lvl_id = static_cast<LevelIds>(TETHYS_AE_START_LEVEL);
            field_246_path_id = TETHYS_AE_START_PATH;
            field_248_camera = TETHYS_AE_START_CAM;
            // The knob is Abe's WORLD position (what DDCheat's flight HUD prints
            // as heroxy); the level select stores it plus the path's own start,
            // which LoadNewGame_Update_4D0920 subtracts again.
            const PathData* pTethysPath = Path_Get_Bly_Record_460F30(field_244_lvl_id, TETHYS_AE_START_PATH)->field_4_pPathData;
            field_24A_abeXOff = static_cast<s16>(TETHYS_AE_START_X + pTethysPath->field_1A_abe_start_xpos);
            field_24C_abeYOff = static_cast<s16>(TETHYS_AE_START_Y + pTethysPath->field_1C_abe_start_ypos);
            field_24E_start_scale = -1; // full scale, the level select's 65535
            field_218_target_page_index = static_cast<s16>(GetPageIndexFromCam_4D05A0(MainMenuCams::eGameIsLoading_ShaddapCam));
            field_21A_target_button_index = NO_SELECTABLE_BUTTONS;
            field_21C_camSwapEffectState = camTransEffectState::eDone_0;
            field_21E_changeScreenState = 1;
            return;
        }
    }
#endif

    const auto currentCamId = pPage->field_0_cam_id;
    if (sInputObject_5BD4E0.field_0_pads[0].field_0_pressed && currentCamId != MainMenuCams::eGameBootCopyrightSplashCam && currentCamId != MainMenuCams::eUnknown20Cam && currentCamId != MainMenuCams::eControllerSelectionCam)
    {
        field_1F8_page_timeout = 0;
    }
    else
    {
        ++field_1F8_page_timeout;
    }

    if (pPage->field_4_time_out <= 0 || pPage->field_8_next_idx <= 0 || field_1F8_page_timeout <= pPage->field_4_time_out)
    {
        const MainMenuButton* btnArray = pPage->field_18_buttons;
        const u32 inputHeld = sInputObject_5BD4E0.field_0_pads[0].field_C_held;

        if (btnArray)
        {
            if (field_1FC_button_index != NO_SELECTABLE_BUTTONS)
            {
                if (inputHeld & (InputCommands::Enum::eLeft | InputCommands::Enum::eUp))
                {
                    if (pPage->field_0_cam_id != MainMenuCams::eLoadGameMenuCam)
                    {
                        for (;;)
                        {
                            field_1FC_button_index--;
                            if (field_1FC_button_index < 0)
                            {
                                s16 lastIndex = 0;
                                while (btnArray[lastIndex].field_0_type == MainMenuButtonType::eCircularSelectableButton)
                                {
                                    lastIndex++;
                                }
                                field_1FC_button_index = lastIndex;
                            }
                            else if (btnArray[field_1FC_button_index].field_0_type == MainMenuButtonType::eCircularSelectableButton)
                            {
                                break;
                            }
                        }
                    }

                    field_158_animation.Set_Animation_Data_409C80(pPage->field_18_buttons[field_1FC_button_index].field_8_frameTableOffset, 0);

                    SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
                }

                if (inputHeld & (InputCommands::Enum::eRight | InputCommands::Enum::eDown))
                {
                    if (pPage->field_0_cam_id != MainMenuCams::eLoadGameMenuCam)
                    {
                        for (;;)
                        {
                            field_1FC_button_index++;
                            if (btnArray[field_1FC_button_index].field_0_type == MainMenuButtonType::eNoButton)
                            {
                                field_1FC_button_index = 0;
                                break;
                            }
                            else if (btnArray[field_1FC_button_index].field_0_type == MainMenuButtonType::eCircularSelectableButton)
                            {
                                break;
                            }
                        }
                    }

                    field_158_animation.Set_Animation_Data_409C80(pPage->field_18_buttons[field_1FC_button_index].field_8_frameTableOffset, 0);
                    SFX_Play_46FBA0(SoundEffect::MenuNavigation_52, 35, 400);
                }
            }
        }

        if (field_21E_changeScreenState)
        {
            return;
        }

        if (field_23C_T80.Get(Flags::eBit22_GameSpeakPlaying))
        {
            return;
        }

        if (!pPage->field_10_fn_update)
        {
            return;
        }

        const MainMenuNextCam pageUpdateReturnedCam = (this->*(pPage->field_10_fn_update))(inputHeld);

        if (pageUpdateReturnedCam.page_update_camera == MainMenuCams::eNoChange || pageUpdateReturnedCam.page_update_camera == gMap_5C3030.field_4_current_camera)
        {
            // stay on the same screen
            return;
        }

        field_218_target_page_index = static_cast<s16>(GetPageIndexFromCam_4D05A0(pageUpdateReturnedCam.page_update_camera));
        field_21A_target_button_index = pageUpdateReturnedCam.button_idx_to_highlight;

        // Originally was:
        //field_21C_bDoScreenTransistionEffect = BYTE1(pageUpdateReturnedCam.page_update_camera);
        // No need to read BYTE1 of the cam though, as it's always 0.
        field_21C_camSwapEffectState = camTransEffectState::eDone_0;
    }
    else
    {
        field_1F8_page_timeout = 0;
        field_218_target_page_index = static_cast<s16>(GetPageIndexFromCam_4D05A0(pPage->field_8_next_idx));
        field_21A_target_button_index = pPage->field_C_initial_button_idx_to_highlight;
        field_21C_camSwapEffectState = static_cast<camTransEffectState>(pPage->field_A_transition_effect);
    }

    field_21E_changeScreenState = 1;
}

void MainMenuController::Unload_Resource(u8**& res)
{
    // Resource might be pending, wait for it to load if so
    if (!res)
    {
        pResourceManager_5C1BB0->LoadingLoop_465590(FALSE);
    }

    // Now we can free it
    ResourceManager::FreeResource_49C330(res);
    res = nullptr;

    // Prevent animation since its now unloaded
    field_20_animation.field_4_flags.Clear(AnimFlags::eBit2_Animate);
}

void MainMenuController::Update_4CF010()
{
    if (sDoesCreditsControllerExist_5C1B90)
    {
        HandleCreditsControllerUpdate();
    }
    else
    {
        HandleMainMenuUpdate();
    }
}

s32 CCSTD MainMenuController::GetPageIndexFromCam_4D05A0(s32 camId)
{
    for (s32 i = 0; i < 24; i++)
    {
        if (camId == sMainMenuPages_561960[i].field_0_cam_id)
        {
            return i;
        }
    }

    return 0;
}

void MainMenuController::Set_Anim_4D05E0(s16 frameTableIdx, s16 animFrameNum)
{
    if (frameTableIdx != this->field_220_frame_table_idx || sMainMenuFrameTable_561CC8[frameTableIdx].field_8_anim_enum == frameTableIdx)
    {
        this->field_228_res_idx = frameTableIdx;
        this->field_22A_anim_frame_num = animFrameNum;
    }
}

void MainMenuController::Load_Anim_Pal_4D06A0(Animation* pAnim)
{
    // TODO: If this is duplicated a lot it can be moved to a helper
    const FrameInfoHeader* pFrameInfo = pAnim->Get_FrameHeader_40B730(0);
    const FrameHeader* pFrameHeader = reinterpret_cast<const FrameHeader*>(&(*pAnim->field_20_ppBlock)[pFrameInfo->field_0_frame_header_offset]);
    pAnim->Load_Pal_40A530(pAnim->field_20_ppBlock, pFrameHeader->field_0_clut_offset);
}

ALIVE_VAR(1, 0x5ca408, u32, sLevelId_dword_5CA408, 0);

s32 MainMenuController::ChangeScreenAndIntroLogic_4CF640()
{
    if (field_21E_changeScreenState == 0 || field_23C_T80.Get(Flags::eBit22_GameSpeakPlaying) || field_228_res_idx != 0)
    {
        return 0;
    }

    CameraSwapEffects screenChangeEffect = CameraSwapEffects::eInstantChange_0;

    switch (field_21E_changeScreenState)
    {
        case 1:
            if (field_21C_camSwapEffectState != camTransEffectState::eDone_0)
            {
                if (field_21C_camSwapEffectState != camTransEffectState::eDone_2)
                {
                    field_21E_changeScreenState = 2;
                    return 1;
                }

                if (field_208_transition_obj)
                {
                    field_208_transition_obj->StartTrans_464370(Layer::eLayer_FadeFlash_40, 1, 0, 16);
                    field_21E_changeScreenState = 2;
                    return 1;
                }

                field_208_transition_obj = ae_new<MainMenuTransition>();
                if (field_208_transition_obj)
                {
                    field_208_transition_obj->ctor_464110(Layer::eLayer_FadeFlash_40, 1, 0, 16, TPageAbr::eBlend_2);
                    field_21E_changeScreenState = 2;
                    return 1;
                }
            }
            else
            {
                if (field_208_transition_obj)
                {
                    field_208_transition_obj->StartTrans_464370(Layer::eLayer_FadeFlash_40, 1, 0, 16);
                    field_21E_changeScreenState = 2;
                    return 1;
                }

                field_208_transition_obj = ae_new<MainMenuTransition>();
                if (field_208_transition_obj)
                {
                    field_208_transition_obj->ctor_464110(Layer::eLayer_FadeFlash_40, 1, 0, 16, TPageAbr::eBlend_1);
                    field_21E_changeScreenState = 2;
                    return 1;
                }
            }
            // ae_new failure case
            field_21E_changeScreenState = 2;
            return 1;

        case 2:
            if (sMainMenuPages_561960[field_214_page_index].field_A_transition_effect == camTransEffectState::eUnknown_7)
            {
                char_type buffer[256] = {};
                // Use path 2
                strcpy(buffer, sCdEmu_Path2_C144C0);
                strcat(buffer, "movies");

                if (!IO_DirectoryExists(buffer))
                {
                    // Can't enumerate anything at all in path 2, try path 3
                    strcpy(buffer, sCdEmu_Path3_C145A0);
                    strcat(buffer, "movies");
                }

                // Find the record for GTILOGO.STR
                FmvInfo* pFmvRecord = Path_Get_FMV_Record_460F70(LevelIds::eMenu_0, 3u);
                if (!GetGameAutoPlayer().IsRecording() && !GetGameAutoPlayer().IsPlaying())
                {
                    while (Input_IsVKPressed_4EDD40(VK_RETURN))
                    {
                        SYS_EventsPump_494580();
                    }
                }

                u32 pos = 0; // Gets set to 0x11111111
                Get_fmvs_sectors_494460(pFmvRecord->field_0_pName, 0, 0, &pos, 0, 0);
                sLevelId_dword_5CA408 = 0;

                // Create a movie object for the GTI logo
                auto pMovie = ae_new<Movie>();
                if (pMovie)
                {
                    pMovie->ctor_4DFDE0(
                        pFmvRecord->field_4_id,
                        pos,
                        pFmvRecord->field_6_flags & 1,
                        pFmvRecord->field_8_flags,
                        pFmvRecord->field_A_volume);
                }

                // Run the movie till its done
                while (sMovie_ref_count_BB4AE4 > 0)
                {
                    if (pMovie->field_6_flags.Get(BaseGameObject::eUpdatable_Bit2))
                    {
                        if (pMovie->field_6_flags.Get(BaseGameObject::eDead_Bit3) == false && (!sNum_CamSwappers_5C1B66 || pMovie->field_6_flags.Get(BaseGameObject::eUpdateDuringCamSwap_Bit10)))
                        {
                            pMovie->VUpdate();
                        }
                    }
                }

                if (!GetGameAutoPlayer().IsRecording() && !GetGameAutoPlayer().IsPlaying())
                {
                    while (Input_IsVKPressed_4EDD40(VK_RETURN))
                    {
                        SYS_EventsPump_494580();
                    }
                }

                // Create movie object for the DD logo
                Get_fmvs_sectors_494460("DDLOGO.STR", 0, 0, &pos, 0, 0);
                sLevelId_dword_5CA408 = 0;
                pMovie = ae_new<Movie>();

                if (pMovie)
                {
                    pMovie->ctor_4DFDE0(
                        pFmvRecord->field_4_id,
                        pos,
                        pFmvRecord->field_6_flags & 1,
                        pFmvRecord->field_8_flags,
                        pFmvRecord->field_A_volume);
                }

                // Run the movie till its done
                while (sMovie_ref_count_BB4AE4 > 0)
                {
                    if (pMovie->field_6_flags.Get(BaseGameObject::eUpdatable_Bit2))
                    {
                        if (pMovie->field_6_flags.Get(BaseGameObject::eDead_Bit3) == false && (!sNum_CamSwappers_5C1B66 || pMovie->field_6_flags.Get(BaseGameObject::eUpdateDuringCamSwap_Bit10)))
                        {
                            pMovie->VUpdate();
                        }
                    }
                }

                gPsxDisplay_5C1130.PutCurrentDispEnv_41DFA0();

                gMap_5C3030.SetActiveCam_480D30(LevelIds::eMenu_0, 1, 1, CameraSwapEffects::ePlay1FMV_5, 10502, 0);
                const AnimRecord& rec = AnimRec(AnimId::MenuDoor);
                field_20_animation.Set_Animation_Data_409C80(rec.mFrameTableOffset, field_F4_resources.field_0_resources[MenuResIds::eMenuDoor]);
                Load_Anim_Pal_4D06A0(&field_20_animation);

                field_23C_T80.Set(Flags::eBit17_bDisableChangingSelection);
                field_220_frame_table_idx = 9;
                field_228_res_idx = 0;
                field_21E_changeScreenState = 3;
                return 1;
            }

            switch (field_21C_camSwapEffectState)
            {
            case camTransEffectState::eDone_0:
            case camTransEffectState::eDone_2:
                if (field_208_transition_obj->field_26_bDone)
                {
                    break;
                }
                return 1;

            case camTransEffectState::eTopToBottom_3:
                screenChangeEffect = CameraSwapEffects::eTopToBottom_3;
                break;

            case camTransEffectState::eBottomToTop_4:
                screenChangeEffect = CameraSwapEffects::eBottomToTop_4;
                break;

            case camTransEffectState::eLeftToRight_5:
                screenChangeEffect = CameraSwapEffects::eLeftToRight_1;
                break;

            case camTransEffectState::eRightToLeft_6:
                screenChangeEffect = CameraSwapEffects::eRightToLeft_2;
                break;

            default:
                break;
            }

            gMap_5C3030.SetActiveCam_480D30(
                LevelIds::eMenu_0,
                1,
                sMainMenuPages_561960[field_218_target_page_index].field_0_cam_id,
                screenChangeEffect,
                0,
                0);

            field_20_animation.field_4_flags.Clear(AnimFlags::eBit3_Render);
            field_20_animation.field_4_flags.Clear(AnimFlags::eBit2_Animate);
            field_21E_changeScreenState = 3;
            return 1;

        case 3:
            if (sMainMenuPages_561960[field_214_page_index].field_20_fn_on_free)
            {
                (this->*sMainMenuPages_561960[field_214_page_index].field_20_fn_on_free)();
            }
            field_21E_changeScreenState = 4;
            return 1;

        case 4:
        {
            if (sNum_CamSwappers_5C1B66 > 0)
            {
                return 1;
            }

            if (field_21C_camSwapEffectState == camTransEffectState::eDone_0 || field_21C_camSwapEffectState == camTransEffectState::eDone_2)
            {
                field_208_transition_obj->StartTrans_464370(Layer::eLayer_FadeFlash_40, 0, 0, 16);
            }

            field_20_animation.field_4_flags.Set(AnimFlags::eBit3_Render);
            field_216_previous_page_index = field_214_page_index;
            field_214_page_index = field_218_target_page_index;
            field_21E_changeScreenState = 5;
            const MainMenuPage targetPage = sMainMenuPages_561960[field_218_target_page_index];

            if (targetPage.field_18_buttons != nullptr)
            {
                field_1FC_button_index = field_21A_target_button_index;

                // PSX leftover:
                // This logic only seems to have been used on the PSX loadgame page,
                // as that's the only page which has NO_SELECTABLE_BUTTONS set,
                // yet still has a button with field_0_type == eCircularSelectableButton in its btnArray.
                //
                // What it does is it searches for the first highlightable button
                // on the loadgame page, if any (i.e. when there are valid saves on the memory card).
                //
                // Useless on PC as the loadgame page layout is different and does not have
                // any highlightable/selectable buttons, only static ones.
                //
                //if (field_1FC_button_index == NO_SELECTABLE_BUTTONS)
                //{
                //MainMenuButton* pButtonsIter = targetPage.field_18_buttons;
                //s16 useButtonIdx = 0;
                //for (;;)
                //{
                //    // Last row of buttons, don't look further
                //    if (pButtonsIter->field_0_type == MainMenuButtonType::eNoButton)
                //    {
                //        break;
                //    }
                //
                //    // Found button to highlight
                //    if (pButtonsIter->field_0_type == MainMenuButtonType::eCircularSelectableButton)
                //    {
                //        field_1FC_button_index = useButtonIdx;
                //        break;
                //    }
                //
                //    useButtonIdx++;
                //    pButtonsIter++;
                //}
                //}

                if (field_1FC_button_index != NO_SELECTABLE_BUTTONS)
                {
                    // prepare for animating the blinking outline of the currently highlighted button
                    field_158_animation.Set_Animation_Data_409C80(
                        targetPage.field_18_buttons[field_1FC_button_index].field_8_frameTableOffset,
                        nullptr);
                }
            }


            if (sMainMenuPages_561960[field_214_page_index].field_1C_fn_on_load)
            {
                (this->*targetPage.field_1C_fn_on_load)();
            }

            return 1;
        }

        case 5:
            if (field_21C_camSwapEffectState != camTransEffectState::eUnknown_7)
            {
                field_20_animation.field_4_flags.Set(AnimFlags::eBit2_Animate);
                field_20_animation.field_4_flags.Set(AnimFlags::eBit3_Render);
            }

            if ((field_21C_camSwapEffectState == camTransEffectState::eDone_0 || field_21C_camSwapEffectState == camTransEffectState::eDone_2) 
                && !field_208_transition_obj->field_26_bDone)
            {
                return 1;
            }

            field_21E_changeScreenState = 0;
            return 0;
        default:
            return 0;
    }
}

// TODO: repetition with `Scrab.cpp`
const SfxDefinition mainMenu_sScrabSfx_560330[10] = {
    {0u, 4u, 60u, 55u, 0, 0},
    {0u, 4u, 61u, 70u, 0, 0},
    {0u, 4u, 62u, 80u, 0, 0},
    {0u, 4u, 63u, 80u, 0, 0},
    {0u, 4u, 64u, 60u, -127, 127},
    {0u, 4u, 66u, 90u, 0, 0},
    {0u, 4u, 67u, 50u, -511, 0},
    {0u, 4u, 67u, 50u, 0, 511},
    {0u, 4u, 68u, 110u, -1791, -1791},
    {0u, 0u, 0u, 0u, 0, 0}};



void MainMenuController::AnimationAndSoundLogic_4CFE80()
{
    if (!sMainMenuPages_561960[field_214_page_index].field_E_show_character)
    {
        field_22C_T80_animation_delay = 0;
        return;
    }

    if (field_20_animation.field_4_flags.Get(AnimFlags::eBit18_IsLastFrame) && !field_22C_T80_animation_delay)
    {
        if (!field_228_res_idx)
        {
            Set_Anim_4D05E0(
                sMainMenuFrameTable_561CC8[field_220_frame_table_idx].field_8_anim_enum,
                sMainMenuFrameTable_561CC8[field_220_frame_table_idx].field_A_frame_number);
        }

        switch (field_220_frame_table_idx)
        {
            case MainMenuGamespeakAnimIds::eAbe_Idle:
                if (field_224_timer_anim_delay <= static_cast<s32>(sGnFrame_5C1B84))
                {
                    Set_Anim_4D05E0(eAbe_IdleBlinking, 0);
                    field_224_timer_anim_delay = sGnFrame_5C1B84 + Math_RandomRange_496AB0(120, 450);
                }
                break;

            case MainMenuGamespeakAnimIds::eAbe_EnterThroughDoor:
                field_6_flags.Clear(BaseGameObject::eUpdateDuringCamSwap_Bit10);
                field_22C_T80_animation_delay = 15;

                if (!ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, FALSE, FALSE))
                {
                    // TODO: Fix the types
                    ResourceManager::LoadResourceFile_49C130("ABESPEAK.BAN",
                                                             reinterpret_cast<ResourceManager::TLoaderFn>(callback_4D06E0),
                                                             reinterpret_cast<Camera*>(this), nullptr);
                }
                [[fallthrough]];
            case MainMenuGamespeakAnimIds::eAbe_EnterThroughDoor2:
                ResourceManager::FreeResource_49C330(field_F4_resources.field_0_resources[sMainMenuFrameTable_561CC8[field_220_frame_table_idx].field_4_menu_res_id]);
                field_F4_resources.field_0_resources[sMainMenuFrameTable_561CC8[field_220_frame_table_idx].field_4_menu_res_id] = nullptr;
                break;

            case MainMenuGamespeakAnimIds::eAbe_EnterThroughDoorHello:
                ResourceManager::Reclaim_Memory_49C470(0);
                if (!ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, 0, 0))
                {
                    // TODO: Fix the types
                    ResourceManager::LoadResourceFile_49C130("ABESPEAK.BAN",
                                                             reinterpret_cast<ResourceManager::TLoaderFn>(callback_4D06E0),
                                                             reinterpret_cast<Camera*>(this), nullptr);
                }
                field_23C_T80.Clear(Flags::eBit17_bDisableChangingSelection);
                field_224_timer_anim_delay = sGnFrame_5C1B84 + Math_RandomRange_496AB0(300, 450);
                break;

            case MainMenuGamespeakAnimIds::eAbe_Chant:
                if (Input_IsChanting_45F260())
                {
                    Set_Anim_4D05E0(0); // what??
                }
                else
                {
                    SND_SEQ_Stop_4CAE60(SeqId::MudokonChant1_10);

                    if (field_20C_pUnused)
                    {
                        ALIVE_FATAL("Never expected field_20C to be used");
                    }

                    if (field_210_pUnused)
                    {
                        ALIVE_FATAL("Never expected field_210_pUnknown to be used");
                    }


                    field_23C_T80.Clear(Flags::eBit24_Chant_Seq_Playing);
                    Set_Anim_4D05E0(eAbe_ChantEnd);
                }
                break;

            case MainMenuGamespeakAnimIds::eSlig_Idle:
                break;

            case MainMenuGamespeakAnimIds::eGlukkon_Idle:
                if (field_224_timer_anim_delay <= static_cast<s32>(sGnFrame_5C1B84))
                {
                    Set_Anim_4D05E0(eGlukkon_IdleVariation);
                    field_224_timer_anim_delay = sGnFrame_5C1B84 + Math_RandomRange_496AB0(120, 450);
                }
                break;

            case MainMenuGamespeakAnimIds::eScrab_Idle:
                if (field_224_timer_anim_delay <= static_cast<s32>(sGnFrame_5C1B84))
                {
                    Set_Anim_4D05E0(eScrab_IdleVariation);
                    field_224_timer_anim_delay = sGnFrame_5C1B84 + Math_RandomRange_496AB0(120, 450);
                }
                break;

            case MainMenuGamespeakAnimIds::eParamite_Idle:
                if (field_224_timer_anim_delay <= static_cast<s32>(sGnFrame_5C1B84))
                {
                    Set_Anim_4D05E0(eParamite_IdleVariation);
                    field_224_timer_anim_delay = sGnFrame_5C1B84 + Math_RandomRange_496AB0(120, 450);
                }
                break;

            default:
                field_23C_T80.Clear(Flags::eBit22_GameSpeakPlaying);
                break;
        }
    }

    if (sMainMenuFrameTable_561CC8[field_220_frame_table_idx].field_4_menu_res_id == eParamiteSpeak)
    {
        if (field_220_frame_table_idx != eParamite_Idle && field_220_frame_table_idx != eParamite_IdleVariation)
        {
            s32 doSpeakSoundFrame = 0;
            switch (field_220_frame_table_idx)
            {
                case eParamite_Attack:
                    doSpeakSoundFrame = 0;
                    break;

                case eParamite_Howdy:
                    doSpeakSoundFrame = 0;
                    break;

                case eParamite_Cmon:
                    doSpeakSoundFrame = 10;
                    break;

                case eParamite_Stay:
                    doSpeakSoundFrame = 12;
                    break;

                case eParamite_DoIt:
                    doSpeakSoundFrame = 4;
                    break;

                case eParamite_AllAYa:
                    doSpeakSoundFrame = 10;
                    break;
            }

            if (field_20_animation.field_92_current_frame == doSpeakSoundFrame)
            {
                if (field_220_frame_table_idx == eParamite_AllAYa)
                {
                    SFX_SfxDefinition_Play_4CA700(&mainMenu_stru_55D7C0[sMainMenuFrameTable_561CC8[field_220_frame_table_idx].field_6_sound], 127, 127, 64, 64);
                }
                // Attack
                else if (sMainMenuFrameTable_561CC8[field_220_frame_table_idx].field_6_sound == 9)
                {
                    SND_SEQ_Play_4CAB10(SeqId::MainMenuParamiteAttack_20, 1, 127, 127);
                }
                // All other Paramite speak
                else
                {
                    SFX_SfxDefinition_Play_4CA700(&mainMenu_stru_55D7C0[sMainMenuFrameTable_561CC8[field_220_frame_table_idx].field_6_sound], 127, 127, 0x7FFF, 0x7FFF);
                }
            }
        }
    }

    if (field_22C_T80_animation_delay)
    {
        field_22C_T80_animation_delay--;
    }

    if (field_20_animation.field_4_flags.Get(AnimFlags::eBit18_IsLastFrame)
        || field_220_frame_table_idx == eAbe_Idle
        || field_220_frame_table_idx == eAbe_IdleBlinking
        || field_220_frame_table_idx == eSlig_Idle
        || field_220_frame_table_idx == eGlukkon_Idle
        || field_220_frame_table_idx == eGlukkon_IdleVariation
        || field_220_frame_table_idx == eScrab_Idle
        || field_220_frame_table_idx == eScrab_IdleVariation
        || field_220_frame_table_idx == eParamite_Idle
        || field_220_frame_table_idx == eParamite_IdleVariation)
    {
        if (!field_22C_T80_animation_delay)
        {
#ifdef TETHYS_SATURN
            // SATURN (GameSpeak split): the block this entry animates with. A
            // speaker's phrase without a cart is read HERE, before its voice
            // below (AO 416.ao.1: voice and animation start on the same tick). A
            // refused piece drops the request instead of retrying it every frame:
            // a page change waits for it (ChangeScreenAndIntroLogic_4CF640).
            u8** ppTethysRes = Tethys_MenuAnimRes(*this, field_228_res_idx);
            if (!ppTethysRes && Tethys_gCartHeapBytes == 0 && Tethys_IsSpeakPhrase(field_228_res_idx))
            {
                field_228_res_idx = 0;
            }
            if (ppTethysRes)
#else
            if (field_F4_resources.field_0_resources[sMainMenuFrameTable_561CC8[field_228_res_idx].field_4_menu_res_id])
#endif
            {
                if (field_228_res_idx > 0)
                {
                    const s16 sound = sMainMenuFrameTable_561CC8[field_228_res_idx].field_6_sound;
                    if (sound != -1)
                    {
                        switch (sMainMenuFrameTable_561CC8[field_228_res_idx].field_4_menu_res_id)
                        {
                            case eAbeSpeak:
                            case eAbeSpeak2:
                                Mudokon_SFX_457EC0(static_cast<MudSounds>(sMainMenuFrameTable_561CC8[field_228_res_idx].field_6_sound), 0, 0, nullptr);
                                field_23C_T80.Set(Flags::eBit22_GameSpeakPlaying); // BYTE2(0x20)
                                break;

                            case eSligSpeak:
                                Slig_GameSpeak_SFX_4C04F0(static_cast<SligSpeak>(sMainMenuFrameTable_561CC8[field_228_res_idx].field_6_sound), 0, 0, 0);
                                field_23C_T80.Set(Flags::eBit22_GameSpeakPlaying);
                                break;

                            case eGlukkonSpeak:
                                Glukkon::PlaySound_GameSpeak_444AF0(static_cast<GlukkonSpeak>(sMainMenuFrameTable_561CC8[field_228_res_idx].field_6_sound), 0, 0, 0);
                                field_23C_T80.Set(Flags::eBit22_GameSpeakPlaying);
                                break;

                            case eScrabSpeak:
                                SFX_SfxDefinition_Play_4CA700(
                                    &mainMenu_sScrabSfx_560330[sound],
                                    mainMenu_sScrabSfx_560330[sound].field_3_default_volume,
                                    mainMenu_sScrabSfx_560330[sound].field_3_default_volume,
                                    0x7FFF,
                                    0x7FFF);
                                field_23C_T80.Set(Flags::eBit22_GameSpeakPlaying);
                                break;

                            case eParamiteSpeak:
                                field_23C_T80.Set(Flags::eBit22_GameSpeakPlaying);
                                break;

                            default:
                                break;
                        }
                    }

                    if (field_228_res_idx > 0)
                    {

                        if (field_228_res_idx == eAbe_Chant)
                        {
                            SND_SEQ_PlaySeq_4CA960(SeqId::MudokonChant1_10, 0, 1);
                            field_23C_T80.Set(Flags::eBit24_Chant_Seq_Playing);
                        }

                        field_20_animation.field_4_flags.Set(AnimFlags::eBit2_Animate);

                        const AnimRecord& rec = AnimRec(sMainMenuFrameTable_561CC8[field_228_res_idx].field_0_animation);
#ifdef TETHYS_SATURN
                        field_20_animation.Set_Animation_Data_409C80(rec.mFrameTableOffset, ppTethysRes); // SATURN: the split's block
#else
                        field_20_animation.Set_Animation_Data_409C80(
                            rec.mFrameTableOffset,
                            field_F4_resources.field_0_resources[sMainMenuFrameTable_561CC8[field_228_res_idx].field_4_menu_res_id]);
#endif
                        if (sMainMenuFrameTable_561CC8[field_228_res_idx].field_4_menu_res_id != sMainMenuFrameTable_561CC8[field_220_frame_table_idx].field_4_menu_res_id)
                        {
                            Load_Anim_Pal_4D06A0(&field_20_animation);
                        }

                        field_20_animation.SetFrame_409D50(field_22A_anim_frame_num);
#ifdef TETHYS_SATURN
                        // SATURN (Exoddus, AO 387.ao.1's route 3): the chant glow
                        // (src/glow_ae.cxx) arms with the chant and drops with any other
                        // animation of the controller; the orbs are the Particles
                        // AbeSpeak_Update spawns from the eOptionFlare block.
                        if (field_228_res_idx == eAbe_Chant)
                        {
                            Tethys_GlowChantArmAE(&field_20_animation, field_F4_resources.field_0_resources[MenuResIds::eOptionFlare]);
                        }
                        else
                        {
                            Tethys_GlowChantDisarmAE();
                        }
#endif

                        if (field_228_res_idx != eAbe_Chant && field_23C_T80.Get(Flags::eBit24_Chant_Seq_Playing))
                        {
                            SND_SEQ_Stop_4CAE60(SeqId::MudokonChant1_10);
                            field_23C_T80.Clear(Flags::eBit24_Chant_Seq_Playing);
                        }

                        field_220_frame_table_idx = field_228_res_idx;
                        field_228_res_idx = 0;
                        field_22A_anim_frame_num = 0;
                    }
                }
            }
        }
    }
}

void MainMenuController::UpdateHighliteGlow_4D0630()
{
    field_1FE_highlite_alpha += field_200_highlite_glow_speed;

    // Invert glow speed to make ping pong effect.
    if (field_1FE_highlite_alpha < 40 || field_1FE_highlite_alpha > 80)
    {
        field_1FE_highlite_alpha += -field_200_highlite_glow_speed;
        field_200_highlite_glow_speed = -field_200_highlite_glow_speed;
    }

    field_158_animation.field_8_r = static_cast<u8>(field_1FE_highlite_alpha);
    field_158_animation.field_A_b = static_cast<u8>(field_1FE_highlite_alpha);
    field_158_animation.field_9_g = static_cast<u8>(field_1FE_highlite_alpha);
}

void MainMenuController::callback_4D06E0(MainMenuController* pMenu)
{
    pMenu->field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, TRUE, FALSE);
}

void MainMenuController::DrawMenuText_4D20D0(const MainMenuText* array, PrimHeader** ot, Alive::Font* font, s32* polyIndex, s8 op2)
{
    const bool bSpeak1 = strstr(array->field_8_text, kSpeak1) != 0;
    const bool bSpeak2 = strstr(array->field_8_text, kSpeak2) != 0;

    char_type textBuffer[32] = {};
#ifdef TETHYS_SATURN
    // SATURN (U1c MM23): the PC wrote its keyboard keys over the menu art's
    // button discs, "x" / "X" for confirm (every page that shows it takes
    // eUnPause_OrConfirm) and "esc" for back. The pad's own letters go there,
    // through the control codes the formatter resolves from the pad map
    // (kConfirm = A, kBack = B by default), so a remap moves them as well.
    // Centred like the PC's label (align 3). Not yet checked against the AE
    // French art on a capture (the AO disc measured a 2 px bias on its own).
    const char_type* pLabel = array->field_8_text;
    if (!strcmp(pLabel, "x") || !strcmp(pLabel, "X"))
    {
        pLabel = kConfirm;
    }
    else if (!strcmp(pLabel, "esc"))
    {
        pLabel = kBack;
    }
    String_FormatString_4969D0(pLabel, textBuffer, ALIVE_COUNTOF(textBuffer), array->field_14 == 0);
#else
    String_FormatString_4969D0(array->field_8_text, textBuffer, ALIVE_COUNTOF(textBuffer), array->field_14 == 0);
#endif

    if (op2)
    {
        char_type* plusSignIx = strchr(textBuffer, '+');
        if (plusSignIx)
        {
            strcpy(textBuffer, plusSignIx + 1);
        }
    }

    if (!array->field_14)
    {
        if (textBuffer[0])
        {
            if (bSpeak1 != bSpeak2)
            {
                strcat(textBuffer, "+");
            }
        }
    }

    FP fontScale;
#ifdef TETHYS_SATURN
    // SATURN (U3 T10): the scale is raw 16.16 already (MainMenu.hpp,
    // MainMenuTextScale); same values, no soft float.
    if (array->field_10_scale.raw == 0)
    {
        fontScale = FP_FromRaw(0xD70A); // FP_FromDouble(0.84f)
    }
    else
    {
        fontScale = FP_FromRaw(array->field_10_scale.raw);
    }
#else
    if (array->field_10_scale == 0.0f)
    {
        fontScale = FP_FromDouble(0.84f); // 0xD70A
    }
    else
    {
        fontScale = FP_FromDouble(array->field_10_scale);
    }
#endif

    const s32 array_field_x = array->field_0_x;
    const s32 array_field_y = array->field_4_y;

    s16 text_xpos = 0;
    if (array->field_C_align == 1)
    {
        text_xpos = static_cast<s16>(PsxToPCX(array_field_x));
    }
    else
    {
        s32 fontWidth = font->MeasureWidth_4336C0(textBuffer, fontScale);
        s32 halfFontWidth = fontWidth / -2;
        if (array->field_C_align == 2)
        {
            halfFontWidth = -fontWidth;
        }
        text_xpos = static_cast<s16>(strlen(textBuffer) + PsxToPCX(halfFontWidth + array_field_x));
    }

    const FP text_ypos = FP_FromInteger(-10) * fontScale; // -655360

    const u8 oldDrawInScreenSpace = sFontDrawScreenSpace_5CA4B4;
    sFontDrawScreenSpace_5CA4B4 = 1;

    *polyIndex = font->DrawString_4337D0(
        ot,
        textBuffer,
        text_xpos,
        static_cast<s16>(FP_GetExponent(text_ypos) + array_field_y + 1),
        TPageAbr::eBlend_0,
        1,
        0,
        Layer::eLayer_Above_FG1_39,
        0,
        255,
        0,
        *polyIndex,
        fontScale,
        640,
        0);

    sFontDrawScreenSpace_5CA4B4 = oldDrawInScreenSpace;
}

void MainMenu_ForceLink()
{
}

void MainMenuController::Unload_AbeSpeakResources()
{
    // If they are currently loading wait for them to finish
    if (!field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] || !field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2])
    {
        pResourceManager_5C1BB0->LoadingLoop_465590(FALSE);
    }

    // And then bin them off to make room for new resources
    ResourceManager::FreeResource_49C330(field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak]);
    ResourceManager::FreeResource_49C330(field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2]);

    field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2] = nullptr;
    field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] = nullptr;

    // Prevent animation since its now unloaded
    field_20_animation.field_4_flags.Clear(AnimFlags::eBit2_Animate);

    // Compact the heap
    ResourceManager::Reclaim_Memory_49C470(0);

    Game_ShowLoadingIcon_482D80();
}

void MainMenuController::Load_AbeSpeakResources()
{
#ifdef TETHYS_SATURN
    // SATURN (GameSpeak split): the speaker's phrase piece (slot eUnknown,
    // Tethys_MenuAnimRes) leaves with its page, before Abe's two heads come
    // back. The four speaker pages' unloads call this, and nothing else does.
    // The animation is on the idle piece by then: a page change waits for the
    // last phrase to end (ChangeScreenAndIntroLogic_4CF640).
    ResourceManager::FreeResource_49C330(field_F4_resources.field_0_resources[MenuResIds::eUnknown]);
    field_F4_resources.field_0_resources[MenuResIds::eUnknown] = nullptr;
#endif
    // Compact heap + load file to memory
    ResourceManager::Reclaim_Memory_49C470(0);
    ResourceManager::LoadResourceFile_49C170("ABESPEK2.BAN", nullptr);

    // Get the resource, if we don't have it compact heap again
    field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak2] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespek2ResID, TRUE, FALSE);
    ResourceManager::Reclaim_Memory_49C470(0);

    // And then try to load it
    if (!ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, FALSE, FALSE))
    {
        Game_ShowLoadingIcon_482D80();
        ResourceManager::LoadResourceFile_49C170("ABESPEAK.BAN", nullptr);
    }

    field_F4_resources.field_0_resources[MenuResIds::eAbeSpeak] = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Animation, AEResourceID::kAbespeakResID, TRUE, FALSE);
}
