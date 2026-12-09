#include "stdafx_ao.h"
#include "Abe.hpp"
#include "Collisions.hpp"
#include "Elum.hpp"
#include "Function.hpp"
#include "Game.hpp"
#include "Grenade.hpp"
#include "Input.hpp"
#include "SaveGame.hpp"
#include "MusicController.hpp"
#include "ResourceManager.hpp"
#ifdef TETHYS_SATURN
#include "CameraSwapper.hpp"  // SATURN 478.ao.3: sNumCamSwappers_507668, the quicksave's guard
#include "PauseMenu.hpp"      // SATURN 478.ao.3: pPauseMenu_5080E0, no quicksave while paused
#include "PlatformBase.hpp"   // SATURN 478.ao.3: off a lift before a quicksave load
#include "ThrowableArray.hpp" // SATURN 478.ao.3: the rocks in hand across a quicksave load
#endif

namespace AO {

#ifdef TETHYS_SATURN
extern u32 Tethys_gSaveBufferSeeded; // SATURN (302.ao.1): defined in Game.cpp
void Tethys_AbeCheckpointHere();     // SATURN 478.ao.3: Abe.cpp, START + Y
#endif

ALIVE_VAR_EXTERN(s32, sGasTimer_507700);
ALIVE_VAR_EXTERN(s16, sRescuedMudokons_5076C0);
ALIVE_VAR_EXTERN(s16, sKilledMudokons_5076BC);
ALIVE_VAR(1, 0x4CF2B0, Save_PSX_Header, sSaveHeader2_4CF2B0, {});
ALIVE_VAR(1, 0x4BC250, Save_PSX_Header, sSaveHeader1_4BC250, {});
ALIVE_VAR(1, 0x5076B4, u16, bUseAltSaveHeader_5076B4, 0);

ALIVE_VAR(1, 0x500C184, u32, dword_500C18, 0);
ALIVE_VAR(1, 0x500A18, SaveData, gSaveBuffer_500A18, {});

ALIVE_VAR(1, 0x505668, SaveData, gSaveBuffer_505668, {});

#ifdef TETHYS_SATURN
// SATURN (bt1071): the real blob length (256 switch-states + 2 bytes per TLV),
// measured by Map::SaveBlyData_446900.  The save writes only 176 + this many
// bytes (drop the PSX header, drop the tail), and the loader re-zeroes the tail
// before re-hashing -- so the hash over field_204..end stays deterministic.
extern "C" volatile u32 Tethys_gSaveBlobLen = 0;
// The BUP backend (src/save_saturn.cxx): write/read the single save slot.
// ao261.21: four slots (src/save_saturn.cxx).  Write picks the slot itself
// (first free, else oldest) and stores `title` on the device; read takes the
// slot index the load menu round-tripped through the filename.
// 478.ao.3: two parts, the checkpoint and the instant (save_saturn.cxx kVersion);
// renamed with the new arguments, so the old signature cannot link.
extern "C" s32 Tethys_SaveWriteParts(const u8* d0, s32 n0, const u8* d1, s32 n1, const char* title);
extern "C" s32 Tethys_SaveReadParts(s32 slot, u8* outLand, s32 maxLand, u8* outCheck, s32 maxCheck, s32* pCheck);
#endif

EXPORT void Kill_Objects_451720()
{
    ResourceManager::LoadingLoop_41EAD0(0);

    for (s32 i = 0; i < 2; i++)
    {
        for (s32 j = 0; j < gBaseGameObject_list_9F2DF0->Size(); j++)
        {
            BaseGameObject* pObj = gBaseGameObject_list_9F2DF0->ItemAt(j);
            if (!pObj)
            {
                break;
            }

            // OG BaseGameObject name = Task ?
            //Debug_Print_Stub_48DD70("pTask = 0x%lx\n", pObjIter);

            // Kill during a reset and there are no references
            if (!pObj->field_6_flags.Get(BaseGameObject::eSurviveDeathReset_Bit9) && pObj->field_C_refCount == 0)
            {
                // So die
                j = gBaseGameObject_list_9F2DF0->RemoveAt(j);
                pObj->VDestructor(1);
            }
        }
    }
}

void SaveGame::LoadFromMemory_459970(SaveData* pData, s32 bKillObjects)
{
    TRACE_ENTRYEXIT;

    // Never actually used
    //const s32 hash = Hash(pData);

    if (bKillObjects)
    {
        Kill_Objects_451720();
    }

    bUseAltSaveHeader_5076B4 = pData->field_2AC_bUseAltSaveHeader;

    sControlledCharacter_50767C = sActiveHero_507678;

    sActiveHero_507678->field_146_zone_number = pData->field_204_zone_number;
    sActiveHero_507678->field_148_clear_from_id = pData->field_206_clear_from_id;
    sActiveHero_507678->field_14A_clear_to_id = pData->field_208_clear_to_id;
    sActiveHero_507678->field_138_zone_top_left = pData->field_20A_zone_top_left;
    sActiveHero_507678->field_13C_zone_bottom_right = pData->field_20E_zone_bottom_right;
    sActiveHero_507678->field_144_saved_level = pData->field_212_saved_level;
    sActiveHero_507678->field_142_saved_path = pData->field_214_saved_path;
    sActiveHero_507678->field_140_saved_camera = pData->field_216_saved_camera;
    sActiveHero_507678->field_14C_saved_sprite_scale = pData->field_218_saved_sprite_scale;
    sActiveHero_507678->field_150_saved_ring_timer = pData->field_21C_saved_ring_timer;
    sActiveHero_507678->field_154_bSavedHaveShrykull = pData->field_220_bSavedHaveShrykull;
    sActiveHero_507678->field_168_ring_pulse_timer = pData->field_254_ring_pulse_timer;
    sActiveHero_507678->field_16C_bHaveShrykull = pData->field_258_bHaveShrykull;

    sRescuedMudokons_5076C0 = pData->field_2A0_rescued_mudokons;
    sKilledMudokons_5076BC = pData->field_2A2_killed_mudokons;

    gRestartRuptureFarmsSavedMuds_5076C8 = pData->field_2A4_restartRuptureFarmsSavedMudokons;
    gRestartRuptureFarmsKilledMuds_5076C4 = pData->field_2A6_restartRuptureFarmsKilledMudokons;

    sActiveHero_507678->field_100_health = FP_FromInteger(1);
    sActiveHero_507678->field_11C_regen_health_timer = gnFrameCount_507670;
    sActiveHero_507678->field_BC_sprite_scale = pData->field_230_ah_sprite_scale;
    sActiveHero_507678->field_118_timer = pData->field_24C_field_118;
    sActiveHero_507678->field_19C_throwable_count = static_cast<s8>(pData->field_250_throwable_count); // TODO: Type check when other save func done
    sActiveHero_507678->field_106_shot = 0;

    sActiveHero_507678->field_2A8_flags.Clear(Flags_2A8::e2A8_Bit6_bShrivel);
    sActiveHero_507678->field_2A8_flags.Set(Flags_2A8::e2A8_Bit12_bParamoniaDone, pData->field_252_paramonia_done & 1);
    sActiveHero_507678->field_2A8_flags.Set(Flags_2A8::e2A8_eBit13_bScrabaniaDone, pData->field_253_scrabania_done & 1);

    sActiveHero_507678->field_10_anim.field_4_flags.Set(AnimFlags::eBit5_FlipX, pData->field_23C_ah_flipX & 1);

    sActiveHero_507678->field_10_anim.field_4_flags.Clear(AnimFlags::eBit3_Render);

    gMap_507BA8.field_E0_save_data = pData->field_2B0_pSaveBuffer;

    if (sActiveHero_507678->field_168_ring_pulse_timer)
    {
        if (sActiveHero_507678->field_16C_bHaveShrykull)
        {
            if (!ResourceManager::GetLoadedResource_4554F0(ResourceManager::Resource_Animation, AOResourceID::kAbemorphAOResID, 0, 0))
            {
                ResourceManager::LoadResourceFile_4551E0("SHRYPORT.BND", nullptr, nullptr, nullptr);
                ResourceManager::LoadingLoop_41EAD0(0);
            }

            if (!ResourceManager::GetLoadedResource_4554F0(ResourceManager::Resource_Animation, AOResourceID::kSplineAOResID, 0, 0))
            {
                ResourceManager::LoadResourceFile_4551E0("SPLINE.BAN", nullptr, nullptr, nullptr);
                ResourceManager::LoadingLoop_41EAD0(0);
            }

            Abe::Get_Shrykull_Resources_42F480();
        }
    }

    if (pData->field_2A8_gasTimer)
    {
        sGasTimer_507700 = gnFrameCount_507670 - pData->field_2A8_gasTimer;
    }
    else
    {
        sGasTimer_507700 = 0;
    }

    sActiveHero_507678->field_2AC_pSaveData = pData;
    sActiveHero_507678->field_FC_current_motion = eAbeMotions::Motion_62_LoadedSaveSpawn_45ADD0;
    sActiveHero_507678->field_114_gnFrame = 0;

    MusicController::PlayMusic_443810(MusicController::MusicTypes::eType0, sActiveHero_507678, 0, 0);

    gMap_507BA8.SetActiveCam_444660(
        pData->field_234_current_level,
        pData->field_236_current_path,
        pData->field_238_current_camera,
        CameraSwapEffects::eInstantChange_0,
        0,
        1);
}

#ifdef TETHYS_SATURN
// SATURN (bt816): see SaveGame.hpp. Captures the live map (current level/path/
// camera) + Abe into gSaveBuffer_505668 so the death->respawn LoadFromMemory
// reloads THIS (resident) screen instead of the zeroed SetActiveCam(0,0,0).
//   SATURN 449.ao.6: AND THE SEED IS A CHECKPOINT ON THE SPOT. The pause
// menu's SAVE ships this buffer as AO's does (SaveToFile below), so a game
// saved before its first ContinuePoint ships the seed, and the seed carried
// Abe's restart fields as his ctor leaves them: saved path and camera -1, zone
// corner (0,0). LoadFromFile copies saved_* into current_*, and the next death
// would have asked for path -1. The seed now names its own screen and a zone
// corner from which Motion_61_Respawn drops Abe where he stood (top + 30 *
// scale), as a ContinuePoint taken on that spot would. The case is AO's own
// "no checkpoint yet" test (Motion_60: saved camera above 300, i.e. -1); a
// buffer written by a real checkpoint is never touched. 449.ao.7: LoadFromFile
// runs the same repair on every slot it reads.
static void Tethys_RestartAtSpot(SaveData& d)
{
    if (d.field_216_saved_camera >= 0 && d.field_216_saved_camera <= 300)
    {
        return; // a real checkpoint wrote it: AO's, untouched
    }
    d.field_212_saved_level = d.field_234_current_level;
    d.field_214_saved_path = static_cast<s16>(d.field_236_current_path);
    d.field_216_saved_camera = d.field_238_current_camera;
    d.field_218_saved_sprite_scale = d.field_230_ah_sprite_scale;
    d.field_20A_zone_top_left.field_0_x = static_cast<s16>(d.field_224_xpos);
    d.field_20A_zone_top_left.field_2_y = static_cast<s16>(FP_GetExponent(
        FP_FromInteger(static_cast<s32>(d.field_228_ypos)) - d.field_230_ah_sprite_scale * FP_FromInteger(30)));
    d.field_200_hashValue = SaveGame::Hash(&d);
}

void CC SaveGame::Tethys_SeedSaveBuffer()
{
    SaveToMemory_459490(&gSaveBuffer_505668);
    Tethys_RestartAtSpot(gSaveBuffer_505668);
}

// SATURN 449.ao.6: the seed's condition, moved here from Game_Loop (Game.cpp
// keeps its history) so the pause menu's SAVE page asks for it as well: a SAVE
// opened on a game's very first tick (START replayed from the load) would
// otherwise ship the LAST game's checkpoint, or a zeroed buffer after a boot.
void CC SaveGame::Tethys_SeedIfNeeded()
{
    if (!Tethys_gSaveBufferSeeded && sActiveHero_507678 && !gAttract_507698
        && gMap_507BA8.field_0_current_level != LevelIds::eMenu_0
        && sActiveHero_507678->field_FC_current_motion
               != eAbeMotions::Motion_62_LoadedSaveSpawn_45ADD0
        && sActiveHero_507678->field_FC_current_motion
               != eAbeMotions::Motion_61_Respawn_42CD20)
    {
        Tethys_gSaveBufferSeeded = 1;
        Tethys_SeedSaveBuffer();
    }
}

// SATURN 478.ao.3: THE INSTANT AND THE QUICKSAVE (Romain, 2026-11-04: "ajoute
// les changements de sauvegarde (quicksave et sauvegarde d'instant) a
// oddysee"), Exoddus's model (478.ae.2-3) in AO's terms. It reverses 449.ao.6
// ("la sauvegarde = le dernier point de controle"), at the owner's request.
// AO saves no object: a moment is Abe (place, items, Shrykull, Elum's state),
// the counters, the switches and the TLV flags (who is gone for good,
// Map::SaveBlyData_446900). Whoever is still alive comes back where the level
// placed him, as after any AO load.
//   A moment is taken only when it loads back as itself: Abe controlled (a
// possessed Slig's camera is not Abe's screen, 449.ao.3's "Abe apparait en
// dehors de l'ecran"; on Elum, the load does not put him back in the saddle),
// alive, standing on a floor (the load raycasts +-60 around the saved y,
// Motion_62_LoadedSaveSpawn), not on a lift (a lift comes back at its TLV, not
// where it carried him), in no death, respawn, well, handstone, shot, chant,
// door or Shrykull motion, and not during a screen change.
static bool Tethys_HeroSettled()
{
    Abe* const pHero = sActiveHero_507678;
    if (!pHero || gAttract_507698 || sControlledCharacter_50767C != pHero
        || gMap_507BA8.field_0_current_level == LevelIds::eMenu_0
        || gMap_507BA8.field_0_current_level == LevelIds::eCredits_10
        || sNumCamSwappers_507668 > 0
        || pHero->field_6_flags.Get(BaseGameObject::eDead_Bit3)
        || pHero->field_100_health <= FP_FromInteger(0)
        || pHero->field_10A_flags.Get(Flags_10A::e10A_Bit5_Electrocuted))
    {
        return false;
    }
    const s32 m = pHero->field_FC_current_motion;
    if ((m >= eAbeMotions::Motion_59_DeathDropFall_42CBE0 && m <= eAbeMotions::Motion_62_LoadedSaveSpawn_45ADD0)
        || (m >= eAbeMotions::Motion_74_JumpIntoWell_430EC0 && m <= eAbeMotions::Motion_86_FallLandDie_42EDD0)
        || m == eAbeMotions::Motion_88_HandstoneBegin_430590 || m == eAbeMotions::Motion_89_HandstoneEnd_430E80
        || m == eAbeMotions::Motion_147_ShotRolling_4295C0 || m == eAbeMotions::Motion_148_Shot_4296A0
        || m == eAbeMotions::Motion_150_Chant_42FD50 || m == eAbeMotions::Motion_151_ChantEnd_430530
        || m == eAbeMotions::Motion_156_DoorEnter_42D370 || m == eAbeMotions::Motion_157_DoorExit_42D780
        || m == eAbeMotions::Motion_162_ToShrykull_42F410 || m == eAbeMotions::Motion_163_ShrykullEnd_42F520
        || m == eAbeMotions::Motion_164_PoisonGasDeath_42A120)
    {
        return false;
    }
    return true;
}

bool SaveGame::Tethys_InstantOk()
{
    return Tethys_HeroSettled() && sActiveHero_507678->field_F4_pLine && !sActiveHero_507678->field_F8_pLiftPoint;
}

// 1 = START + Y, 2 = START + Z: one per press, served (or dropped by the guards)
// by the next Game_Loop.
static s32 sTethysQuikAsk = 0;

// SATURN 2026-12-09: "partie sauvee" / "chargee" and the time played, 2 s
// (PauseMenu.cpp), once the save or the load below has been made.
extern "C" void Tethys_NoteSave(s32 loaded);

// SATURN 478.ao.3: THE PC'S F5 / F6 OF EXODDUS, on the pad of both games: START
// + Y and START + Z (src/sys_saturn.cxx SaturnPadToAEInput), on the press. Only
// in a game, not paused (the pause runs its own loop, and would otherwise serve
// the press on the way out), not in an attract demo.
extern "C" void Tethys_QuikSaveAsk(s32 bLoad)
{
    if (!sActiveHero_507678 || gAttract_507698 || (pPauseMenu_5080E0 && pPauseMenu_5080E0->field_11C)
        || gMap_507BA8.field_0_current_level == LevelIds::eMenu_0)
    {
        return;
    }
    sTethysQuikAsk = bLoad ? 2 : 1;
}

// Game_Loop, after the objects' updates and the seed, where the debug boot
// spawn makes the same LoadFromMemory_459970 (Game.cpp).
//   START + Y: a ContinuePoint on the spot (Abe.cpp Tethys_AbeCheckpointHere):
// gSaveBuffer_505668 becomes this moment, so a death comes back HERE, as
// Exoddus's quiksave; the next ContinuePoint replaces it.
//   START + Z: back to gSaveBuffer_505668 at once, the last checkpoint or
// quicksave, through the load AO's menu makes (LoadFromMemory_459970 with the
// objects killed, then Motion_62_LoadedSaveSpawn), not a death.
void CC SaveGame::Tethys_QuikSaveServe()
{
    const s32 ask = sTethysQuikAsk;
    sTethysQuikAsk = 0;
    if (!ask || !Tethys_gSaveBufferSeeded)
    {
        return; // nothing asked, or no checkpoint of THIS game yet (the seed comes first)
    }
    if (ask == 1)
    {
        if (Tethys_InstantOk())
        {
            Tethys_AbeCheckpointHere();
            Tethys_NoteSave(0);
        }
        return;
    }
    if (!Tethys_HeroSettled())
    {
        return;
    }
    Abe* const pHero = sActiveHero_507678;
    // As Motion_61_Respawn_42CD20 does before its own LoadFromMemory_459970 (Abe.cpp):
    // off the lift, and the rocks in hand given back, since the load hands the
    // saved count to the throwable array (Motion_62_LoadedSaveSpawn adds it).
    if (pHero->field_F8_pLiftPoint && pHero->field_F8_pLiftPoint->field_6_flags.Get(BaseGameObject::eDrawable_Bit4))
    {
        pHero->field_F8_pLiftPoint->VRemove_451680(pHero);
        pHero->field_F8_pLiftPoint->field_C_refCount--;
        pHero->field_F8_pLiftPoint = nullptr;
    }
    if (pHero->field_19C_throwable_count != 0 && gpThrowableArray_50E26C)
    {
        gpThrowableArray_50E26C->Remove_4540D0(pHero->field_19C_throwable_count);
    }
    pHero->field_19C_throwable_count = 0;
    LoadFromMemory_459970(&gSaveBuffer_505668, 1);
    // An array that outlived the kill keeps the old path's rock type, and
    // Motion_62 loads the saved one only into a new array: load it here, as
    // Motion_61 does.
    if (pHero->field_19C_throwable_count && gpThrowableArray_50E26C)
    {
        LoadRockTypes_454370(gSaveBuffer_505668.field_234_current_level, gSaveBuffer_505668.field_236_current_path);
    }
    Tethys_NoteSave(1);
}
#endif

const s8 word_4BC670[6][8] = {
    {0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x00, 0x00},
    {0x01, 0x02, 0x03, 0x0A, 0x00, 0x00, 0x00, 0x00},
    {0x05, 0x07, 0x09, 0x0C, 0x0D, 0x00, 0x00, 0x00},
    {0x04, 0x08, 0x0B, 0x0E, 0x00, 0x00, 0x00, 0x00},
    {0x4F, 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56}};

// The text in the PSX save is in Shift JS encoding:
// https://github.com/python/pythontestdotnet/blob/master/www/unicode/SHIFTJIS.TXT

const u8 byte_4BC450[] = {
    0x82, 0x71, // R
    0x82, 0x95, // u
    0x82, 0x90, // p
    0x82, 0x94, // t
    0x82, 0x95, // u
    0x82, 0x92, // r
    0x82, 0x85, // e
    0x82, 0x65, // f
    0x82, 0x81, // a
    0x82, 0x92, // r
    0x82, 0x8D, // m
    0x82, 0x93, // s
    0x81, 0x40, // space
    0x81, 0x40, // space
    0x81, 0x40, // space
    0x81, 0x40, // space
    0x81, 0x40, // space
    0x00, 0x00,
    0x00, 0x00,
    0x00, 0x00};

const u8 byte_4BC478[] = {
    0x82, 0x71, 0x82, 0x95, 0x82, 0x90, 0x82, 0x94, 0x82, 0x95,
    0x82, 0x92, 0x82, 0x85, 0x82, 0x65, 0x82, 0x81, 0x82, 0x92,
    0x82, 0x8D, 0x82, 0x93, 0x81, 0x40, 0x82, 0x68, 0x82, 0x68,
    0x81, 0x40, 0x81, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC4A0[] = {
    0x82, 0x73, 0x82, 0x88, 0x82, 0x85, 0x81, 0x40, 0x82, 0x61,
    0x82, 0x8F, 0x82, 0x81, 0x82, 0x92, 0x82, 0x84, 0x82, 0x92,
    0x82, 0x8F, 0x82, 0x8F, 0x82, 0x8D, 0x81, 0x40, 0x81, 0x40,
    0x81, 0x40, 0x81, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC4C8[] = {
    0x82, 0x6F, 0x82, 0x81, 0x82, 0x92, 0x82, 0x81, 0x82, 0x8D,
    0x82, 0x8F, 0x82, 0x8E, 0x82, 0x89, 0x82, 0x81, 0x81, 0x40,
    0x81, 0x40, 0x81, 0x40, 0x81, 0x40, 0x81, 0x40, 0x81, 0x40,
    0x81, 0x40, 0x81, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC4F0[] = {
    0x82, 0x6F, 0x82, 0x81, 0x82, 0x92, 0x82, 0x81, 0x82, 0x8D,
    0x82, 0x8F, 0x82, 0x8E, 0x82, 0x89, 0x82, 0x81, 0x82, 0x8E,
    0x81, 0x40, 0x82, 0x73, 0x82, 0x85, 0x82, 0x8D, 0x82, 0x90,
    0x82, 0x8C, 0x82, 0x85, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC518[] = {
    0x82, 0x6F, 0x82, 0x81, 0x82, 0x92, 0x82, 0x81, 0x82, 0x8D,
    0x82, 0x8F, 0x82, 0x8E, 0x82, 0x89, 0x82, 0x81, 0x82, 0x8E,
    0x81, 0x40, 0x82, 0x6D, 0x82, 0x85, 0x82, 0x93, 0x82, 0x94,
    0x82, 0x93, 0x81, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC540[] = {
    0x82, 0x72, 0x82, 0x83, 0x82, 0x92, 0x82, 0x81, 0x82, 0x82,
    0x82, 0x81, 0x82, 0x8E, 0x82, 0x89, 0x82, 0x81, 0x81, 0x40,
    0x81, 0x40, 0x81, 0x40, 0x81, 0x40, 0x81, 0x40, 0x81, 0x40,
    0x81, 0x40, 0x81, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC568[] = {
    0x82, 0x72, 0x82, 0x83, 0x82, 0x92, 0x82, 0x81, 0x82, 0x82,
    0x82, 0x81, 0x82, 0x8E, 0x82, 0x89, 0x82, 0x81, 0x82, 0x8E,
    0x81, 0x40, 0x82, 0x73, 0x82, 0x85, 0x82, 0x8D, 0x82, 0x90,
    0x82, 0x8C, 0x82, 0x85, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC590[] = {
    0x82, 0x72, 0x82, 0x83, 0x82, 0x92, 0x82, 0x81, 0x82, 0x82,
    0x82, 0x81, 0x82, 0x8E, 0x82, 0x89, 0x82, 0x81, 0x82, 0x8E,
    0x81, 0x40, 0x82, 0x6D, 0x82, 0x85, 0x82, 0x93, 0x82, 0x94,
    0x82, 0x93, 0x81, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC5B8[] = {
    0x82, 0x72, 0x82, 0x94, 0x82, 0x8F, 0x82, 0x83, 0x82, 0x8B,
    0x82, 0x99, 0x82, 0x81, 0x82, 0x92, 0x82, 0x84, 0x81, 0x40,
    0x82, 0x64, 0x82, 0x93, 0x82, 0x83, 0x82, 0x81, 0x82, 0x90,
    0x82, 0x85, 0x81, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC5E0[] = {
    0x82, 0x72, 0x82, 0x94, 0x82, 0x8F, 0x82, 0x83, 0x82, 0x8B,
    0x82, 0x99, 0x82, 0x81, 0x82, 0x92, 0x82, 0x84, 0x81, 0x40,
    0x82, 0x64, 0x82, 0x93, 0x82, 0x83, 0x82, 0x81, 0x82, 0x90,
    0x82, 0x85, 0x81, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

const u8 byte_4BC608[] = {
    0x82, 0x72, 0x82, 0x94, 0x82, 0x8F, 0x82, 0x83, 0x82, 0x8B,
    0x82, 0x99, 0x82, 0x81, 0x82, 0x92, 0x82, 0x84, 0x81, 0x40,
    0x82, 0x71, 0x82, 0x85, 0x82, 0x94, 0x82, 0x95, 0x82, 0x92,
    0x82, 0x8E, 0x81, 0x40, 0x00, 0x00};

using byteArray = decltype(byte_4BC450);
const u8* encodedLevelNames_4BC62C[] = {
    nullptr,
    byte_4BC450,
    byte_4BC5B8,
    byte_4BC4C8,
    byte_4BC4F0,
    byte_4BC5E0,
    byte_4BC608,
    nullptr,
    byte_4BC540,
    byte_4BC568,
    nullptr,
    nullptr,
    byte_4BC4A0};

const char_type* rawLevelNames[] = {
    nullptr,
    "RuptureFarms     ",
    "Stockyard Escape ",
    "Paramonia        ",
    "Paramonian Temple",
    "Stockyard Escape ",
    "Stockyard Return ",
    nullptr,
    "Scrabania        ",
    "Scrabanian Temple",
    nullptr,
    nullptr,
    "The Boardroom    ",
    "Rupture Farms II ",
    "Paramonian Chase ",
    "Scrabania Chase  ",
};

s16 SaveGame::GetPathId(s16 pathToFind, s16* outFoundPathRow)
{
    s16 path_id = -1;
    for (s16 i = 0; i < 4; i++)
    {
        for (s32 j = 0; j < 8; j++)
        {
            const auto path = word_4BC670[i][j];
            if (!path)
            {
                break;
            }
            if (pathToFind == path)
            {
                if (outFoundPathRow)
                {
                    *outFoundPathRow = i;
                }
                return path_id;
            }
        }
    }
    return path_id;
}

void CC SaveGame::SaveToMemory_459490(SaveData* pSaveData)
{
    Save_PSX_Header* pHeaderToUse = nullptr;
    if (bUseAltSaveHeader_5076B4)
    {
        pHeaderToUse = &sSaveHeader1_4BC250;
    }
    else
    {
        pHeaderToUse = &sSaveHeader2_4CF2B0;
    }

    pSaveData->field_0_header = *pHeaderToUse;

    auto lvName = rawLevelNames[static_cast<s32>(gMap_507BA8.field_0_current_level)];
    if (lvName != nullptr)
    {
        memcpy(
            reinterpret_cast<s8*>(&pSaveData->field_0_header.field_0_frame_1_name[4]),
            lvName,
            18);
    }

    if (gMap_507BA8.field_0_current_level == LevelIds::eRuptureFarmsReturn_13)
    {
        s16 path_id = GetPathId(gMap_507BA8.field_2_current_path);

        if (path_id != -1)
        {
            // - (minus sign)
            pSaveData->field_0_header.field_0_frame_1_name[44] = 0x81u;
            pSaveData->field_0_header.field_0_frame_1_name[45] = 0x7C;

            // 0x8250 = 1
            pSaveData->field_0_header.field_0_frame_1_name[46] = 0x82u;
            pSaveData->field_0_header.field_0_frame_1_name[47] = static_cast<s8>(path_id + 0x50);
        }
    }
    pSaveData->field_234_current_level = gMap_507BA8.field_0_current_level;
    pSaveData->field_206_clear_from_id = sActiveHero_507678->field_148_clear_from_id;
    pSaveData->field_20A_zone_top_left = sActiveHero_507678->field_138_zone_top_left;
    pSaveData->field_20E_zone_bottom_right = sActiveHero_507678->field_13C_zone_bottom_right;
    pSaveData->field_204_zone_number = sActiveHero_507678->field_146_zone_number;
    pSaveData->field_212_saved_level = sActiveHero_507678->field_144_saved_level;
    pSaveData->field_208_clear_to_id = sActiveHero_507678->field_14A_clear_to_id;
    pSaveData->field_216_saved_camera = sActiveHero_507678->field_140_saved_camera;
    pSaveData->field_21C_saved_ring_timer = sActiveHero_507678->field_150_saved_ring_timer;
    pSaveData->field_214_saved_path = sActiveHero_507678->field_142_saved_path;
    pSaveData->field_254_ring_pulse_timer = sActiveHero_507678->field_168_ring_pulse_timer;
    pSaveData->field_218_saved_sprite_scale = sActiveHero_507678->field_14C_saved_sprite_scale;
    pSaveData->field_2A0_rescued_mudokons = sRescuedMudokons_5076C0;
    pSaveData->field_220_bSavedHaveShrykull = sActiveHero_507678->field_154_bSavedHaveShrykull;
    pSaveData->field_2A4_restartRuptureFarmsSavedMudokons = gRestartRuptureFarmsSavedMuds_5076C8;
    pSaveData->field_258_bHaveShrykull = sActiveHero_507678->field_16C_bHaveShrykull;
    pSaveData->field_236_current_path = gMap_507BA8.field_2_current_path;
    pSaveData->field_2A2_killed_mudokons = sKilledMudokons_5076BC;
    pSaveData->field_238_current_camera = gMap_507BA8.field_4_current_camera;
    pSaveData->field_2A6_restartRuptureFarmsKilledMudokons = gRestartRuptureFarmsKilledMuds_5076C4;
    pSaveData->field_240_last_anim_frame = sActiveHero_507678->field_10_anim.field_92_current_frame;
    pSaveData->field_23E_current_motion = sActiveHero_507678->field_FC_current_motion;
    pSaveData->field_224_xpos = FP_GetExponent(sActiveHero_507678->field_A8_xpos);
    pSaveData->field_228_ypos = FP_GetExponent(sActiveHero_507678->field_AC_ypos);
    if (sActiveHero_507678->field_F4_pLine)
    {
        pSaveData->field_23A_mode_mask = sActiveHero_507678->field_F4_pLine->field_8_type;
    }
    else
    {
        pSaveData->field_23A_mode_mask = 0;
    }
    pSaveData->field_22C_ah_health = sActiveHero_507678->field_100_health;
    pSaveData->field_23C_ah_flipX = sActiveHero_507678->field_10_anim.field_4_flags.Get(AnimFlags::eBit5_FlipX);
    pSaveData->field_230_ah_sprite_scale = sActiveHero_507678->field_BC_sprite_scale;
    pSaveData->field_244_stone_state = static_cast<s32>(sActiveHero_507678->field_110_state.raw);
    pSaveData->field_248_gnFrame = sActiveHero_507678->field_114_gnFrame;
    pSaveData->field_24C_field_118 = sActiveHero_507678->field_118_timer;
    pSaveData->field_250_throwable_count = sActiveHero_507678->field_19C_throwable_count;
    pSaveData->field_253_scrabania_done = sActiveHero_507678->field_2A8_flags.Get(Flags_2A8::e2A8_eBit13_bScrabaniaDone);
    pSaveData->field_264_bInfiniteGrenades = gInfiniteGrenades_5076EC ? -1 : 0;
    pSaveData->field_252_paramonia_done = sActiveHero_507678->field_2A8_flags.Get(Flags_2A8::e2A8_Bit12_bParamoniaDone);
    pSaveData->field_25A_bElumExists = gElum_507680 != nullptr;
    if (gElum_507680 != 0)
    {
        pSaveData->field_25C_bControllingElum = sControlledCharacter_50767C == gElum_507680;
        pSaveData->field_25E_bElumRespawnOnDead = gElum_507680->field_144_bRespawnOnDead;
        pSaveData->field_28C_elum_continue_rect = gElum_507680->field_138_continue_rect;
        pSaveData->field_294_continue_zone_number = gElum_507680->field_140_continue_zone_number;
        pSaveData->field_296_elum_zone_number = gElum_507680->field_142_zone_number;
        pSaveData->field_298_elum_continue_path = gElum_507680->field_148_continue_path;
        pSaveData->field_29A_continue_level = gElum_507680->field_14A_continue_level;
        pSaveData->field_29C_elum_sprite_scale = gElum_507680->field_150_continue_sprite_scale;
        pSaveData->field_260_elum_lvl_number = gElum_507680->field_B2_lvl_number;
        pSaveData->field_262_elum_path_number = gElum_507680->field_B0_path_number;
        pSaveData->field_268_elum_xpos = FP_GetExponent(gElum_507680->field_A8_xpos);
        pSaveData->field_26C_elum_ypos = FP_GetExponent(gElum_507680->field_AC_ypos);
        if (gElum_507680->field_F4_pLine)
        {
            pSaveData->field_270_elum_line_type = gElum_507680->field_F4_pLine->field_8_type;
        }
        else
        {
            pSaveData->field_270_elum_line_type = -1;
        }
        pSaveData->field_274_elum_current_motion = gElum_507680->field_FC_current_motion;
        pSaveData->field_272_elum_flipX = gElum_507680->field_10_anim.field_4_flags.Get(AnimFlags::eBit5_FlipX);
        pSaveData->field_278_brain_idx = gElum_507680->field_128_brain_idx;
        pSaveData->field_276_bDontFollowAbe = gElum_507680->field_122_bDontFollowAbe;
        pSaveData->field_27C_honey_xpos = gElum_507680->field_12C_honey_xpos;
        pSaveData->field_27A_elum_brain_state = gElum_507680->field_12A_brain_sub_state;
        pSaveData->field_284_unused = gElum_507680->field_130_unused;
        pSaveData->field_280_honey_ypos = gElum_507680->field_146_honey_ypos;
        pSaveData->field_288_elum_StrugglingWithBees = gElum_507680->field_170_flags.Get(Elum::Flags_170::eStrugglingWithBees_Bit1);
        pSaveData->field_289_elum_StungByBees = gElum_507680->field_170_flags.Get(Elum::Flags_170::eStungByBees_Bit2);
        pSaveData->field_28A_elum_Falling = gElum_507680->field_170_flags.Get(Elum::Flags_170::eFalling_Bit3);
        pSaveData->field_28B_elum_FoundHoney = gElum_507680->field_170_flags.Get(Elum::Flags_170::eFoundHoney_Bit4);
    }
    if (sGasTimer_507700)
    {
        pSaveData->field_2A8_gasTimer = (gnFrameCount_507670 - sGasTimer_507700 <= 1) ? 1 : gnFrameCount_507670 - sGasTimer_507700;
    }
    else
    {
        pSaveData->field_2A8_gasTimer = 0;
    }
    pSaveData->field_2AC_bUseAltSaveHeader = bUseAltSaveHeader_5076B4;
    pSaveData->field_2AE_controller_idx = Input().CurrentController() == InputObject::PadIndex::First ? 0 : 1;
    gMap_507BA8.SaveBlyData_446900(pSaveData->field_2B0_pSaveBuffer);

#ifdef TETHYS_SATURN
    // SATURN (bt1071): zero the struct tail so the hash (and the truncated save)
    // are deterministic. SaveBlyData wrote 256 + 2*TLVs blob bytes; the rest of
    // the struct up to sizeof(SaveData) is stale from the previous level. Zero
    // it here, right before the hash covers field_204..end -- the loader zeroes
    // the same span before re-hashing.
    {
        const u32 tailStart = static_cast<u32>(offsetof(SaveData, field_2B0_pSaveBuffer))
                              + Tethys_gSaveBlobLen;
        if (tailStart < sizeof(SaveData))
        {
            memset(reinterpret_cast<u8*>(pSaveData) + tailStart, 0, sizeof(SaveData) - tailStart);
        }
    }
#endif

    pSaveData->field_200_hashValue = Hash(pSaveData);
}

s32 SaveGame::Hash(SaveData* sData)
{
    auto table = reinterpret_cast<s32*>(&sData->field_204_zone_number);
    s32 counter = 0;
    for (s32 hashIter = 1919; hashIter > 0; hashIter--)
    {
        counter += *table;
        table++;
    }
    return counter;
}

s16 CC SaveGame::LoadFromFile_459D30(const char_type* name)
{
    char_type buffer[40] = {};

    strcpy(buffer, name);
    strcat(buffer, ".sav");

#ifdef TETHYS_SATURN
    // SATURN (bt1071): read the truncated save from backup RAM.  The on-device
    // bytes are [field_200 .. field_2B0 + blobLen) -- the PSX header and the
    // zeroed tail are not stored.  Reconstruct the full struct: zero it, copy
    // the device bytes into field_200.., so the hash over field_204..end sees
    // the same zeroed tail the save path wrote.
    //
    // ao261.21 THE NAME IS NO LONGER IGNORED -- IT CARRIES THE SLOT.  The load
    // menu lists what IO_EnumerateDirectory reported and hands the chosen entry
    // straight back here with ".sav" stripped (MainMenu.cpp:1852 -> :3471), so
    // the leading digit our enumerator prefixed ("2 RuptureFarms p15") is the
    // slot index and this is the one channel that can carry it.  Anything that
    // does not start with a digit is a save from before this format: fall back
    // to slot 0, which is where the old single-slot writer put it.
    //   478.ao.3: a slot of two parts puts the INSTANT here, in gSaveBuffer_500A18,
    // and its CHECKPOINT straight into gSaveBuffer_505668, the buffer a death
    // reloads (tethysCheck = its length). Both are CRC-checked before either is
    // written; the load menu is the only caller, with no game running.
    s32 tethysCheck = 0;
    {
        s32 slot = 0;
        if (name && name[0] >= '1' && name[0] <= '9')
        {
            slot = name[0] - '1';
        }
        u8* pDev = reinterpret_cast<u8*>(&gSaveBuffer_500A18);
        memset(&gSaveBuffer_500A18, 0, sizeof(SaveData));
        if (Tethys_SaveReadParts(slot, pDev + 0x200, sizeof(SaveData) - 0x200,
                                 reinterpret_cast<u8*>(&gSaveBuffer_505668) + 0x200, sizeof(SaveData) - 0x200,
                                 &tethysCheck)
            <= 0)
        {
            return 0;
        }
    }
    (void) buffer;
#else
    const auto file = fopen(buffer, "rb");
    if (!file)
    {
        return 0;
    }
    const auto readVar = fread(&gSaveBuffer_500A18, 1, sizeof(SaveData), file);
    fclose(file);
    if (readVar != sizeof(SaveData))
    {
        return 0;
    }
#endif

    auto hashVal = Hash(&gSaveBuffer_500A18);
    if (hashVal == gSaveBuffer_500A18.field_200_hashValue)
    {
#ifdef TETHYS_SATURN
        if (tethysCheck > 0)
        {
            // SATURN 478.ao.3: TWO PARTS. The checkpoint is already in
            // gSaveBuffer_505668 and stays there: a death after this load goes
            // back to it, as it would have without the save. Its restart point
            // (zone, saved level, path, camera, scale, ring) is copied into the
            // instant, so the fields LoadFromMemory hands Abe name the checkpoint
            // the death will reload, and nothing older.
            if (Hash(&gSaveBuffer_505668) != gSaveBuffer_505668.field_200_hashValue)
            {
                return 0;
            }
            Tethys_RestartAtSpot(gSaveBuffer_505668);
            memcpy(&gSaveBuffer_500A18.field_204_zone_number, &gSaveBuffer_505668.field_204_zone_number,
                   offsetof(SaveData, field_224_xpos) - offsetof(SaveData, field_204_zone_number));
            LoadFromMemory_459970(&gSaveBuffer_500A18, 1);
        }
        else
        {
            gSaveBuffer_505668 = gSaveBuffer_500A18;
            // SATURN 449.ao.7: the slots ao261.23 to 449.ao.5 wrote before their
            // game's first checkpoint (the live moment, after a level select
            // typically) carry saved path and camera -1, which the three stores
            // below copy into the restart screen: the next death asked for path -1.
            // The seed's repair, before LoadFromMemory hands the fields to Abe.
            Tethys_RestartAtSpot(gSaveBuffer_505668);
            LoadFromMemory_459970(&gSaveBuffer_505668, 1);
        }
#else
        gSaveBuffer_505668 = gSaveBuffer_500A18;
        LoadFromMemory_459970(&gSaveBuffer_505668, 1);
#endif
        gSaveBuffer_505668.field_238_current_camera = gSaveBuffer_505668.field_216_saved_camera;
        Input().SetCurrentController(InputObject::PadIndex::First);
        gSaveBuffer_505668.field_234_current_level = gSaveBuffer_505668.field_212_saved_level;
        gSaveBuffer_505668.field_236_current_path = gSaveBuffer_505668.field_214_saved_path;
#ifdef TETHYS_SATURN
        // SATURN (ao261.23): RE-HASH.  Those three stores land INSIDE the hashed
        // span (Hash covers field_204 to the end of the struct) while
        // field_200_hashValue was computed before them.  Harmless on PC, where
        // nothing writes this buffer back out; on Saturn the pause menu's SAVE
        // ships gSaveBuffer_505668 verbatim, so a load followed by a save would
        // write a slot whose stored hash no longer matches its contents -- a
        // slot that can never be loaded again.  One line, and it closes that
        // for good.  (Post-checkpoint the three stores are copies of equal
        // values and the hash would not move; it is the pre-checkpoint buffer,
        // which carries path/camera -1, where they differ.)
        gSaveBuffer_505668.field_200_hashValue = Hash(&gSaveBuffer_505668);
        // SATURN (302.ao.1): CLAIM THE BUFFER SO THE BOOT SEED CANNOT TAKE IT.
        // Game_Loop seeds gSaveBuffer_505668 once per boot on the first tick
        // where a real level is live, and on a cold boot that tick lands inside
        // Motion_62_LoadedSaveSpawn's one-tick window and overwrites what we
        // just read -- the reported "first load goes to the wrong place". Set
        // it ONLY here, in the success branch: on the failure branch a New Game
        // started after a failed load would run with a zeroed buffer and reopen
        // the bt816 null-path fatal on the first death.
        Tethys_gSaveBufferSeeded = 1;
#endif
        return 1;
    }
    else
    {
        return 0;
    }
}

Bool32 CC SaveGame::SaveToFile_45A110(const char_type* name)
{
    char_type buffer[40] = {};

    strcpy(buffer, name);
    strcat(buffer, ".sav");

#ifdef TETHYS_SATURN
    // SATURN (bt1071): write the truncated save.  Only [field_200 .. field_2B0
    // + blobLen) is real -- the PSX header is PSX-specific and the tail was
    // zeroed by SaveToMemory right before hashing.  176 + blobLen bytes against
    // 8192 (e.g. ~1850 in R1, ~3810 in the worst level).
    //
    // ao261.21: `name` becomes the slot's TITLE.  It is the auto-generated
    // "LevelName pNN" the pause menu built (PauseMenu.cpp:363-376) -- there is no
    // keyboard, so the player never types one -- and storing it on the device is
    // what lets the load list show four distinguishable entries instead of four
    // identical ones.  The backend picks the slot (first free, else oldest).
    (void) buffer;
    {
        // SATURN 449.ao.6: AO'S SAVE AGAIN -- THE LAST CHECKPOINT, VERBATIM
        // (Romain, 2026-10-15: "la sauvegarde ne devrait pas simplement
        // enregistrer le dernier point de controle passe ? ca simplifierait
        // tout"). It is what the original writes (the #else below ships
        // gSaveBuffer_505668, the PSX memory-card image): AO is a checkpoint
        // game and its save is the checkpoint.
        //   ao261.23 shipped the live moment instead, after "it didn't bring me
        // back to the right place": the title named the live path, the payload
        // the checkpoint's. Every fix since only mended what that divergence
        // broke: 449.ao.3 (a SAVE rewrote the restart screen and not its
        // coordinates, "Abe apparait parfois en dehors de l'ecran"; a possessed
        // Slig's camera), 449.ao.5 (a death after a load went to the slot's
        // checkpoint, not to the moment loaded). With the checkpoint saved, the
        // moment loaded IS the restart point and none of it is needed. The title
        // names the checkpoint now (PauseMenu.cpp), so label and payload agree,
        // which was ao261.23's whole point. The price is AO's: a SAVE keeps
        // nothing done since the last checkpoint.
        //   THE LENGTH COMES FROM THE BUFFER, not from Tethys_gSaveBlobLen, which
        // holds whatever the LAST SaveToMemory measured: nothing measures this
        // buffer at a load (0 after a cold boot), so 449.ao.3's possessed-Slig
        // branch could ship 176 bytes of a ~2 KB slot whose hash then failed, a
        // slot that never loads again. Every byte past the last non-zero one
        // reads back as zero (LoadFromFile clears the struct first), so the
        // struct and its hash come back identical.
        //   SATURN 478.ao.3: AND THE INSTANT BESIDE IT (Romain, 2026-11-04,
        // SaveGame::Tethys_InstantOk above). The checkpoint stays part 0, as
        // above; when this moment loads back as itself, SaveToMemory takes it
        // into gSaveBuffer_500A18 (the load's own staging buffer, idle in a game)
        // as part 1, where a load puts the player; the death buffer and Abe's
        // restart fields are not touched. The title names what a load does
        // (PauseMenu.cpp, the same test), so ao261.23's divergence cannot
        // return: the instant is stored exactly when the title names it.
        const u8* pDev = reinterpret_cast<const u8*>(&gSaveBuffer_505668) + 0x200;
        s32 len = static_cast<s32>(sizeof(SaveData)) - 0x200;
        while (len > 176 && pDev[len - 1] == 0)
        {
            len--;
        }
        const u8* pNow = nullptr;
        s32 nowLen = 0;
        if (Tethys_InstantOk())
        {
            SaveToMemory_459490(&gSaveBuffer_500A18);
            pNow = reinterpret_cast<const u8*>(&gSaveBuffer_500A18) + 0x200;
            nowLen = static_cast<s32>(sizeof(SaveData)) - 0x200;
            while (nowLen > 176 && pNow[nowLen - 1] == 0)
            {
                nowLen--;
            }
        }
        return Tethys_SaveWriteParts(pDev, len, pNow, nowLen, name) ? 1 : 0;
    }
#else
    const auto file = fopen(buffer, "wb");
    if (!file)
    {
        return 0;
    }
    const auto written = fwrite(&gSaveBuffer_505668, 1, sizeof(SaveData), file);
    fclose(file);

    return written == sizeof(SaveData) ? 1 : 0;
#endif
}

} // namespace AO
