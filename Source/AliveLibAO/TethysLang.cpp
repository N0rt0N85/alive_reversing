#include "stdafx_ao.h"
#include "TethysLang.hpp"

// SATURN (478.ao.5): the one object of this engine that depends on the disc's
// language.  TethysLang.hpp says what it holds and why; this file only places
// it.  The initializer is generated (tools/langblock.py inc) and build.ps1
// deletes this object before each language pass, because its SOURCE does not
// change between two languages and make tracks files, not -D flags.

#ifdef TETHYS_SATURN

#include "Input.hpp"
#include <cstddef>

namespace AO {

// The generated tables hold these as numbers.
static_assert(sizeof(PauseMenu::PauseEntry) == 12, "langblock.py packs a PauseEntry in 12 bytes");
static_assert(sizeof(Font_AtlasEntry) == 4, "langblock.py packs an atlas entry in 4 bytes");
static_assert(sizeof(TethysLangButton) == 12, "langblock.py packs a button in 12 bytes");
static_assert(InputCommands::eRightGameSpeak == 0x1 && InputCommands::eSneak == 0x2
                  && InputCommands::eLeftGamespeak == 0x4 && InputCommands::eRun == 0x8
                  && InputCommands::eHop == 0x10 && InputCommands::eThrowItem == 0x20
                  && InputCommands::eCrouchOrRoll == 0x40 && InputCommands::eDoAction == 0x80
                  && InputCommands::eUnPause_OrConfirm == 0x200 && InputCommands::eBack == 0x800,
              "langblock.py CMD");
static_assert(kTethysLangText_Count == 27, "langblock.py TEXT_IDS"); // 2026-12-09: 14 + the options' 13

#define TL_P(n) (&gTethysLang.pool[n])

#if defined(TETHYS_LANG_EN)
#include "tethys_lang_en.inc"
#elif defined(TETHYS_LANG_ES)
#include "tethys_lang_es.inc"
#else
#include "tethys_lang_fr.inc"
#endif

#undef TL_P

} // namespace AO

extern "C" const char* Tethys_LangText(int id)
{
    return AO::gTethysLang.text[id];
}

extern "C" int Tethys_LangBupLanguage(void)
{
    return AO::gTethysLang.bupLanguage;
}

#endif // TETHYS_SATURN
