#pragma once

// SATURN (478.ao.5): THE LANGUAGE BLOCK.
//
// Everything in this engine that depends on the disc's language is in ONE
// object, gTethysLang: the two font atlases and their index rule, the LCD
// messages, the hint-fly words, the pause menu's tables, the level names, the
// remap page's action names, the main menu's two button tables, the strings
// this port wrote itself and the backup library's language code.
//
// Until now each of those was a table of its own, chosen by #if TETHYS_LANG_*
// in seven objects (LCDScreen, HintFly, Font, MainMenu, PauseMenu, save_saturn,
// sys_saturn), so a language was an ENGINE: the build linked three, and the
// converter kit carried three, two of them holding text lifted out of the
// game's executables.  With one block of fixed size and fixed layout the
// engines of the three languages differ by its bytes and by nothing else, so a
// language can be written into a linked engine by tools/langblock.py, from the
// user's own executable.  One engine serves every edition.
//
// WHAT THIS IS NOT.  It is not a pack read from the disc: that was bt992, it
// took 8,552 B of LWRAM (an 8,192 B read buffer and 90 pointers), which a
// console without a cartridge does not have, and bt997 withdrew it.  The block
// is part of the program image, where the tables it replaces already were, and
// costs LWRAM nothing.  What it costs is its slack: the string pool is sized
// for a language longer than the three measured (French fills 6,253 of its
// 7,680 bytes), which is about 1.5 KB more HWRAM than the French engine paid.
//
// NO CODE RUNS FOR IT.  The block is constant-initialized data; the tables of
// RELIVE that carried text are now names for its members (the #defines in the
// five .cpp files), and their English originals are compiled out on Saturn so
// nothing is paid twice.  It is not const because PauseMenu hands its tables
// around as PauseEntry*.
//
// THE LAYOUT IS A CONTRACT with tools/langblock.py, which writes the block as
// C++ for this build (build/generated/tethys_lang_<lang>.inc) and as bytes for
// the kit.  The .inc ends with a static_assert on every offset, so the two
// cannot drift apart without a compile error.  Every member is a multiple of
// four bytes: there is no padding for a compiler to choose.

#ifdef TETHYS_SATURN

#include "Font.hpp"
#include "PauseMenu.hpp"
#include "TethysLangText.h"

namespace AO {

// MainMenu.cpp's Menu_Element, which is private to that file: same three
// fields under the same names, so its tables can be read through this type.
struct TethysLangButton final
{
    s32 field_0_xpos;
    s32 field_4_ypos;
    s32 field_8_input_command;
};

enum : s32
{
    kTethysLangFont1Max = 176, // the Euro sheet has 169 entries, the US one 116
    kTethysLangFont2Max = 160, // 157 and 104
    kTethysLangPool = 7680,
};

struct TethysLangBlock final
{
    char_type magic[16];          // "TETHYS LANG AO02", how langblock.py finds the block (AO02: 2026-12-09)
    TethysLangBlock* self;        // its own address: turns the pointers below into offsets
    u32 size;                     // sizeof(TethysLangBlock)
    u32 poolUsed;
    char_type lang[4];            // "FR", "ES", "EN"
    s32 bupLanguage;              // sega_bup.h BUP_*
    s32 fontCtrlBias;             // Font.cpp Tethys_AtlasIndex: a control code c is entry c + bias
    s32 fontPrintableHi;          // and a printable one, up to this code, is entry c - 31
    s32 font1Count;
    s32 font2Count;
    Font_AtlasEntry font1[kTethysLangFont1Max]; // the menu sheet (Font chunk 1)
    Font_AtlasEntry font2[kTethysLangFont2Max]; // LCDFONT.FNT (Font chunk 2)
    const char_type* lcd[90];           // sLCDMessageTable_4C7420
    const char_type* hint[36];          // gHintFlyMessages_4C6A10
    const char_type* levelNames[20];    // gLevelNames_4CE1D4, also the save title
    const char_type* inputActions[8];   // inputActions_4D0070
    const char_type* text[kTethysLangText_Count];
    PauseMenu::PauseEntry pause[7];     // pauseEntries_4CDE50, each table with its null row (2026-12-09: + OPTIONS)
    PauseMenu::PauseEntry quit[3];      // quitEntries_4CDEA8
    PauseMenu::PauseEntry save[4];      // saveEntries_4CDED0
    PauseMenu::PauseEntry controls[17]; // controlsPageOne_4CDF00
    PauseMenu::PauseEntry gamespeak[21];// gamepadGameSpeak_4CDFD0
    TethysLangButton motions[11];          // sBtnArray_AbeMotionsMenuButtons_4D0418
    TethysLangButton gamespeakButtons[33]; // sBtnArray_AbeGamespeakMenuButtons_4D04A0
    char_type pool[kTethysLangPool];    // every string above, NUL-terminated
};

extern TethysLangBlock gTethysLang;

} // namespace AO

#endif // TETHYS_SATURN
