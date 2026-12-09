#pragma once

// SATURN (478.ao.5): the strings this port wrote itself, by number.  They live
// in the language block (TethysLang.hpp) with the game's own text, and the
// platform layer reads them through Tethys_LangText() so that src/ needs none
// of the game's headers.  The order is tools/langblock.py's TEXT_IDS: a line
// added here is added there, and the block's size assert catches a mismatch.
enum TethysLangText
{
    kTethysLangText_Saved = 0,     // pause menu: the save went through
    kTethysLangText_SaveFailed,    // pause menu: it did not
    kTethysLangText_SlotFree,      // pause menu: an empty save slot
    kTethysLangText_MmPressButton, // remap page: "press a button"
    kTethysLangText_MmForFmt,      // remap page: "for %s", exactly one %s
    kTethysLangText_MmOrStart,     // remap page: "or Start to cancel"
    kTethysLangText_MmLoadError,   // load page: the save could not be read
    kTethysLangText_DevInternal,   // save page: the console's own memory
    kTethysLangText_DevCartridge,  // save page: a memory cartridge
    kTethysLangText_DevSerial,     // save page: the serial port device
    kTethysLangText_DevNone,       // save page: no device
    kTethysLangText_CdLine0,       // disc fault screen, three rows of 39 columns
    kTethysLangText_CdLine1,
    kTethysLangText_CdLine2,
    // 2026-12-09: the port's options of Oddysee (src/tethys_options.h) and their
    // notices, drawn by PauseMenu.cpp in the menu font.
    kTethysLangText_GameSaved,     // notice after START+Y, then the time played
    kTethysLangText_GameLoaded,    // notice after START+Z, then the time played
    kTethysLangText_MudCountFmt,   // "Mudokons: %d rescued, %d killed", exactly two %d, in that order
    kTethysLangText_MudCountShort, // the same without "Mudokons", beside the time played on the pause page
    kTethysLangText_OptTitle,      // the OPTIONS page's title, "- options -"
    kTethysLangText_OptHeat,       // its five rows, in kTethysOpt* order
    kTethysLangText_OptMosaic,
    kTethysLangText_OptMudCount,
    kTethysLangText_OptSubtitles,
    kTethysLangText_OptSaveNote,
    kTethysLangText_Yes,           // a row's value
    kTethysLangText_No,
    kTethysLangText_OptHint,       // the page's bottom line: confirm glyph "change", back glyph "back"
    kTethysLangText_Count
};

#ifdef __cplusplus
extern "C" {
#endif
// Never null for an id below kTethysLangText_Count.  Defined in TethysLang.cpp.
const char* Tethys_LangText(int id);
// The backup library's language code of this disc (sega_bup.h BUP_*).
int Tethys_LangBupLanguage(void);
#ifdef __cplusplus
}
#endif
