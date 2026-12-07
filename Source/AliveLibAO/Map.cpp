#include "stdafx_ao.h"
#include "Map.hpp"
#include "Function.hpp"
#include "stdlib.hpp"
#include "ResourceManager.hpp"
#include "ScreenManager.hpp"
#include "PathData.hpp"
#include "Psx.hpp"
#include "Game.hpp"
#include "Midi.hpp"
#include "BaseAliveGameObject.hpp"
#include "Door.hpp"
#include "Abe.hpp"
#include "PsxDisplay.hpp"
#include "FixedPoint.hpp"
#include "AmbientSound.hpp"
#include "FG1.hpp"
#include "Movie.hpp"
#include "BackgroundMusic.hpp"
#include "MusicController.hpp"
#include "CameraSwapper.hpp"
#include "Particle.hpp"
#include "LvlArchive.hpp"
#include "Collisions.hpp"
#include "Events.hpp"
#include "SwitchStates.hpp"
#include "Sfx.hpp"
#include "Elum.hpp"
#include "Sys.hpp"
#include "PlatformBase.hpp"

#ifdef TETHYS_SATURN
// SATURN: boot forensics for the platform overlay (src/sys_saturn.cxx) --
// which GoTo_Camera phase and which TLV factory were live at fatal time.
extern "C" volatile s32 Tethys_gBootPhase;
extern "C" volatile s32 Tethys_gLastTlvType;
extern "C" volatile u32 Tethys_gTlvGuard; // 454.ao.1, ResourceManager.cpp

// SATURN (bt1044): `lo` -- THE HALF OF A SCREEN CHANGE THAT NOTHING MEASURES.
// The flip bracket `l` opens at Tethys_OnScreenChange and CLOSES the moment the
// .CAM stream ends, which happens inside GoTo_Camera's FIRST Load_Path_Items.
// Everything after that -- the loading loop, object construction for the other
// four cameras, Loader_446590's full TLV pass and Create_FG1s -- is outside
// every gauge we own, and it is exactly where the survey puts the expensive
// work (each Animation::Init is a vram_alloc, FG1 is a batch of them, and the
// TLV pass dereferences resource blocks that live in the slow A-bus cart).
// So `l` has always been a LOWER BOUND on a screen change, quoted as if it were
// the whole thing. One number, latched per flip, ends that.
extern "C" u32 Tethys_RawTicks();           // ~208/ms; ms would round this to 0 (bt1021)
extern "C" bool Tethys_gSuppressCamPaint;   // renderer_saturn.cxx (359.ao.2)
extern "C" bool Tethys_gCamPaintHidden;     // renderer_saturn.cxx (420.ao.1)
// SATURN 420.ao.2: the wipe is latched in GoTo_Camera_445050, not at T0 -- see
// the seam's banner.  At Tethys_OnScreenChange this field still holds the
// PREVIOUS screen's effect for every ordinary screen walk, because
// Handle_PathTransition_444DD0 assigns it downstream of that hook (:591-618).
// SATURN 421.ao.3: volet retire -- garde en commentaire.  THIS pair really is a
// link error if it is split (definition removed, call surviving), unlike
// Tethys_OnScreenChange whose arity is unchecked across C linkage.  So this
// declaration and its call in GoTo_Camera_445050 move together, always.
// extern "C" void Tethys_SetFlipEffect(s32 effect); // renderer_saturn.cxx
extern "C" volatile u32 Tethys_gFlipPostMs; // renderer_saturn.cxx, next to l/lc
// SATURN 425.ao.10 -- OPENING `lo`, and the first thing it needs is a PARTITION.
//
// The CD half of a screen change is closed: 425.ao.7 took the commands from 8.5
// to 4.4 on hardware and the record cache is at its own ceiling. On those same
// captures lo runs 313-813 ms against lc 308-960, so the resource tail is no
// longer the small half of anything -- and NOBODY KNOWS WHAT IS IN IT. lo has
// been one number since bt1044 and its own banner lists five different jobs.
//
// So: five brackets, in the order they run, summing to lo by construction.
//   q0  Load_Path_Items(camera[0])  -- the screen we are moving TO, objects
//                                      constructed, and the .CAM re-drive
//   q1  LoadingLoop                 -- the resource drain; this is where the
//                                      record CD reads live, so q1 should be
//                                      the term that FELL between 425.ao.4 and
//                                      now, and the others should not have moved
//   q2  four more Load_Path_Items   -- cameras 3, 4, 1, 2, built eagerly
//   q3  Loader_446590               -- the full TLV pass, every type
//   q4  Create_FG1s                 -- the foreground rebuild
//
// Raw FRT ticks, divided once each at the close like every other flip gauge
// (bt1021: ms would round a 4 ms phase to 0). Ten FRT reads per flip, which is
// nothing, and they are COUNTS of time inside a bracket we already print -- so a
// term that does not add up names its own bug.
// SATURN 426.ao.2: FOUR, not five. The phase that timed the four NEIGHBOUR
// cameras is gone: field_34_camera_array[1..4] are nulled on this target by
// construction (see the heap-posture note at the nulling below), so
// Load_Path_Items returns on its own guard and the phase read 0 on all eight
// hardware captures. It could never have read anything else, which makes it a
// gauge of our own #ifdef rather than of AO. Its calls stay verbatim; only the
// bracket goes, and the four now fall inside the TLV phase that follows them.
extern "C" volatile u32 Tethys_gFlipQ[4];   // renderer_saturn.cxx
// bt1046: THE GAP THAT bt1044'S OWN BANNER DENIED. `l` is latched in FlipEnd,
// which fires from Tethys_CamStreamEnd inside Tethys_StreamCamFile -- called at
// line 1634 below as the FIRST act of Load_Path_Items. That function then runs
// the entire LoadResourceFromList_1 TLV pass at line 1644 before returning, and
// lo used to open only after the return. So "l + lo is the screen change end to
// end" was false and 2342 ms [Ymir] was a LOWER BOUND. lo's T0 is stamped in
// FlipEnd now (gFlipPostRaw0), at the instant l closes, which is what the
// sentence claimed. No local epoch here any more -- a local could only ever
// start after the gap.
extern "C" u32 Tethys_gFlipPostRaw0;
extern "C" u32 Tethys_gCdRawAccum;          // cd_saturn.cxx, zeroed at T0
extern "C" volatile u32 Tethys_gFlipCdMs;   // `lc`, latched over the WHOLE flip
// bt1047: and its split, same window. lc is 71% of a camera flip and 84% of a
// path transition [Ymir], so everything now hangs on whether that time is
// seeks, drive rate, or our own SH-2 copy under GFS_TMODE_CPU.
extern "C" u32 Tethys_gCdBytes;
extern "C" volatile u32 Tethys_gFlipKb;     // `lk`
extern "C" void Tethys_CamCacheReset();     // bt1061: src/cam_cache.cxx, level-scoped
extern "C" void Tethys_CamPathPreload(const void* pCamNames, s32 count); // 426.ao.4
extern "C" u32 Tethys_gCdReads;              // bt1069: `nr`, cd_saturn.cxx
extern "C" volatile u32 Tethys_gFlipReads;  // latched here beside lk
// bt1046: `la` is RETIRED WITH ITS VERDICT WRITTEN DOWN. Measured over the whole
// flip it read 14 ms with the row-skip OFF and 3 ms with it ON, against a 2342 ms
// screen change -- 0.6%. vram_alloc is not part of load time, the bt1041/bt1044
// skips are correct and irrelevant here, and the column pays for lh. The house
// rule: a gauge that has answered is deleted WITH its verdict in a comment, not
// left running (see the kp/ko/pw/pi retirements).
#endif

namespace AO {

class BaseGameObject;

void Map_ForceLink()
{ }

ALIVE_VAR(1, 0x507C98, Camera*, sCameraBeingLoaded_507C98, nullptr);

#ifdef TETHYS_SATURN
// SATURN (bt1071): the real save-blob length, measured by SaveBlyData_446900 and
// read by SaveGame::SaveToFile to truncate the on-device save.  Defined in
// SaveGame.cpp (extern "C" volatile u32 Tethys_gSaveBlobLen = 0).
extern "C" volatile u32 Tethys_gSaveBlobLen;
#endif

const OverlayRecords kOverlays = {
    {{"\\S1.OVL;1", 5205u},
     {"\\S1.LVL;1", 5207u},
     {"\\S1.MOV;1", 6228u},
     {"\\R1.OVL;1", 46992u},
     {"\\R1.LVL;1", 47042u},
     {"\\R1.MOV;1", 50938u},
     {"\\E1.OVL;1", 109292u},
     {"\\E1.LVL;1", 109358u},
     {"\\E3.OVL;1", 109292u},
     {"\\E4.OVL;1", 109292u},
     {"\\E1.MOV;1", 112254u},
     {"\\L1.OVL;1", 113848u},
     {"\\L1.LVL;1", 113913u},
     {"\\L2.OVL;1", 113848u},
     {"\\L1.MOV;1", 116902u},
     {"\\F1.OVL;1", 123206u},
     {"\\F1.LVL;1", 123267u},
     {"\\F1.MOV;1", 126488u},
     {"\\F2.OVL;1", 140523u},
     {"\\F2.LVL;1", 140605u},
     {"\\F3.OVL;1", 140523u},
     {"\\F2.MOV;1", 143702u},
     {"\\F4.OVL;1", 140523u},
     {"\\F4.LVL;1", 140523u},
     {"\\D1.OVL;1", 149982u},
     {"\\D1.LVL;1", 150044u},
     {"\\D3.OVL;1", 149982u},
     {"\\D5.OVL;1", 149982u},
     {"\\D6.OVL;1", 149982u},
     {"\\D1.MOV;1", 153189u},
     {"\\D2.OVL;1", 164493u},
     {"\\D2.LVL;1", 164554u},
     {"\\D4.OVL;1", 164493u},
     {"\\D2.MOV;1", 167451u},
     {"\\D7.OVL;1", 164493u},
     {"\\D7.LVL;1", 164493u},
     {"\\E2.OVL;1", 174640u},
     {"\\E2.LVL;1", 174685u},
     {"\\E2.MOV;1", 177186u},
     {"\\R2.OVL;1", 178780u},
     {"\\R2.LVL;1", 178850u},
     {"\\R3.OVL;1", 178780u},
     {"\\R4.OVL;1", 178780u},
     {"\\R5.OVL;1", 178780u},
     {"\\R7.OVL;1", 178780u},
     {"\\R8.OVL;1", 178780u},
     {"\\R9.OVL;1", 178780u},
     {"\\RA.OVL;1", 178780u},
     {"\\R2.MOV;1", 182667u},
     {"\\R6.OVL;1", 178780u},
     {"\\R6.LVL;1", 178780u},
     {"\\C1.OVL;1", 178780u},
     {"\\C1.LVL;1", 178850u},
     {"\\C1.MOV;1", 182667u}}};

ALIVE_VAR(1, 0x4C5AA8, OverlayRecords, sOverlayTable_4C5AA8, kOverlays);


struct OpenSeqHandleAO final
{
    const s8* field_0_mBsqName;
    s32 field_4_generated_res_id;
    s16 field_8_sound_block_idx;
    s16 field_9_volume;
    u8* field_C_ppSeq_Data;
    s16 field_A_id_seqOpenId;
    s16 field_12_pad;
};
ALIVE_ASSERT_SIZEOF(OpenSeqHandleAO, 0x14);

struct OpenSeqHandleAE final // Same as ::OpenSeqHandle
{
    const char_type* field_0_mBsqName;
    s32 field_4_generated_res_id; // A hash of the named which matches the resource Id
    s8 field_8_sound_block_idx;
    s8 field_9_volume;
    s16 field_A_id_seqOpenId;
    u8* field_C_ppSeq_Data;
};
ALIVE_ASSERT_SIZEOF(OpenSeqHandleAE, 0x10);

// WARNING: The AO and AE OpenSeqHandle are not memory layout compatible
// since we use the AE funcs for sound we must use the AE definition here
OpenSeqHandleAE g_SeqTable_4C9E70[165] = {
    {"D1AMB.SEQ", 0, 0, 100, -1, nullptr},
    {"D2AMB.SEQ", 0, 0, 100, -1, nullptr},
    {"E1AMB.SEQ", 0, 0, 60, -1, nullptr},
    {"E2AMB.SEQ", 0, 0, 60, -1, nullptr},
    {"E2AMB2.SEQ", 0, 0, 60, -1, nullptr},
    {"F1AMB.SEQ", 0, 0, 60, -1, nullptr},
    {"F2AMB.SEQ", 0, 0, 100, -1, nullptr},
    {"MLAMB.SEQ", 0, 0, 60, -1, nullptr},
    {"RFAMB.SEQ", 0, 0, 70, -1, nullptr},
    {"OPTAMB.SEQ", 0, 0, 100, -1, nullptr},
    {"GUN.SEQ", 0, 0, 40, -1, nullptr},
    {"OHM.SEQ", 0, 0, 80, -1, nullptr},
    {"MUDOHM.SEQ", 0, 0, 80, -1, nullptr},
    {"EBELL2.SEQ", 0, 0, 127, -1, nullptr},
    {"ABEMOUNT.SEQ", 0, 0, 85, -1, nullptr},
    {"ESCRATCH.SEQ", 0, 0, 45, -1, nullptr},
    {"SSCRATCH.SEQ", 0, 0, 55, -1, nullptr},
    {"PANTING.SEQ", 0, 0, 45, -1, nullptr},
    {"BATSQUEK.SEQ", 0, 0, 55, -1, nullptr},
    {"WHISTLE1.SEQ", 0, 0, 127, -1, nullptr},
    {"WHISTLE2.SEQ", 0, 0, 127, -1, nullptr},
    {"SLIGBOMB.SEQ", 0, 0, 127, -1, nullptr},
    {"SLIGBOM2.SEQ", 0, 0, 127, -1, nullptr},
    {"OOPS.SEQ", 0, 0, 40, -1, nullptr},
    {"PIGEONS.SEQ", 0, 0, 40, -1, nullptr},
    {"CHIPPER.SEQ", 0, 0, 90, -1, nullptr},
    {"PATROL.SEQ", 0, 0, 60, -1, nullptr},
    {"SLEEPING.SEQ", 0, 0, 60, -1, nullptr},
    {"ONCHAIN.SEQ", 0, 0, 60, -1, nullptr},
    {"SLOSLEEP.SEQ", 0, 0, 60, -1, nullptr},
    {"PARAPANT.SEQ", 0, 0, 35, -1, nullptr},
    {"GRINDER.SEQ", 0, 0, 35, -1, nullptr},
    {"BASICTRK.SEQ", 0, 0, 90, -1, nullptr},
    {"LE_LO_1.SEQ", 0, 0, 127, -1, nullptr},
    {"LE_LO_2.SEQ", 0, 0, 127, -1, nullptr},
    {"LE_LO_3.SEQ", 0, 0, 127, -1, nullptr},
    {"LE_LO_4.SEQ", 0, 0, 127, -1, nullptr},
    {"LE_SH_1.SEQ", 0, 0, 127, -1, nullptr},
    {"LE_SH_2.SEQ", 0, 0, 127, -1, nullptr},
    {"LE_SH_3.SEQ", 0, 0, 127, -1, nullptr},
    {"LE_SH_4.SEQ", 0, 0, 127, -1, nullptr},
    {"MYSTERY1.SEQ", 0, 0, 60, -1, nullptr},
    {"MYSTERY2.SEQ", 0, 0, 60, -1, nullptr},
    {"NEGATIV1.SEQ", 0, 0, 60, -1, nullptr},
    {"NEGATIV3.SEQ", 0, 0, 60, -1, nullptr},
    {"POSITIV1.SEQ", 0, 0, 60, -1, nullptr},
    {"POSITIV9.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_0_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_0_2.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_0_3.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_1_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_1_2.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_1_3.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_1_4.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_1_5.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_2_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_2_2.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_2_3.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_2_4.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_2_5.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_3_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_4_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_5_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D1_6_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D2_0_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D2_0_2.SEQ", 0, 0, 60, -1, nullptr},
    {"D2_1_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D2_1_2.SEQ", 0, 0, 60, -1, nullptr},
    {"D2_2_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D2_2_2.SEQ", 0, 0, 60, -1, nullptr},
    {"D2_4_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D2_5_1.SEQ", 0, 0, 60, -1, nullptr},
    {"D2_6_1.SEQ", 0, 0, 60, -1, nullptr},
    {"DE_2_1.SEQ", 0, 0, 90, -1, nullptr},
    {"DE_4_1.SEQ", 0, 0, 90, -1, nullptr},
    {"DE_5_1.SEQ", 0, 0, 90, -1, nullptr},
    {"E1_0_1.SEQ", 0, 0, 60, -1, nullptr},
    {"E1_0_2.SEQ", 0, 0, 60, -1, nullptr},
    {"E1_0_3.SEQ", 0, 0, 60, -1, nullptr},
    {"E1_0_4.SEQ", 0, 0, 60, -1, nullptr},
    {"E1_0_5.SEQ", 0, 0, 60, -1, nullptr},
    {"E1_1_1.SEQ", 0, 0, 60, -1, nullptr},
    {"E1_1_2.SEQ", 0, 0, 60, -1, nullptr},
    {"E1_1_3.SEQ", 0, 0, 60, -1, nullptr},
    {"E1_1_4.SEQ", 0, 0, 90, -1, nullptr},
    {"E1_1_5.SEQ", 0, 0, 90, -1, nullptr},
    {"E1_4_1.SEQ", 0, 0, 90, -1, nullptr},
    {"E1_5_1.SEQ", 0, 0, 90, -1, nullptr},
    {"E1_6_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_0_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_0_2.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_0_3.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_1_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_1_2.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_1_3.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_2_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_2_2.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_2_3.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_2_4.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_3_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_4_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_5_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F1_6_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F2_0_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F2_1_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F2_2_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F2_4_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F2_5_1.SEQ", 0, 0, 90, -1, nullptr},
    {"F2_6_1.SEQ", 0, 0, 90, -1, nullptr},
    {"FE_2_1.SEQ", 0, 0, 90, -1, nullptr},
    {"FE_4_1.SEQ", 0, 0, 90, -1, nullptr},
    {"FE_5_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_0_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_0_2.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_0_3.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_0_4.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_0_5.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_1_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_1_2.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_1_3.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_1_4.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_1_5.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_2_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_2_2.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_2_3.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_2_4.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_2_5.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_3_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_4_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_5_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ML_6_1.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_0_1.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_0_2.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_0_3.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_0_4.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_1_1.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_1_2.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_1_3.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_2_1.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_2_2.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_2_3.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_2_4.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_4_1.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_5_1.SEQ", 0, 0, 90, -1, nullptr},
    {"RF_6_1.SEQ", 0, 0, 90, -1, nullptr},
    {"RE_2_1.SEQ", 0, 0, 90, -1, nullptr},
    {"RE_4_1.SEQ", 0, 0, 90, -1, nullptr},
    {"RE_5_1.SEQ", 0, 0, 90, -1, nullptr},
    {"OPT_0_1.SEQ", 0, 0, 60, -1, nullptr},
    {"OPT_0_2.SEQ", 0, 0, 60, -1, nullptr},
    {"OPT_0_3.SEQ", 0, 0, 60, -1, nullptr},
    {"OPT_0_4.SEQ", 0, 0, 60, -1, nullptr},
    {"OPT_0_5.SEQ", 0, 0, 60, -1, nullptr},
    {"OPT_1_1.SEQ", 0, 0, 60, -1, nullptr},
    {"OPT_1_2.SEQ", 0, 0, 60, -1, nullptr},
    {"OPT_1_3.SEQ", 0, 0, 60, -1, nullptr},
    {"OPT_1_4.SEQ", 0, 0, 90, -1, nullptr},
    {"OPT_1_5.SEQ", 0, 0, 90, -1, nullptr},
    {"ALL_4_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ALL_5_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ALL_5_2.SEQ", 0, 0, 90, -1, nullptr},
    {"ALL_5_3.SEQ", 0, 0, 90, -1, nullptr},
    {"ALL_7_1.SEQ", 0, 0, 90, -1, nullptr},
    {"ALL_8_1.SEQ", 0, 0, 90, -1, nullptr},
    {nullptr, 0, 0, 0, 0, nullptr}};

EXPORT s32 CC MaxGridBlocks_41FA10(FP scale)
{
    if (scale == FP_FromDouble(0.5))
    {
        return 30; // (29+1) * 13 (grid block size) for 377/390
    }
    else if (scale == FP_FromInteger(1))
    {
        return 16; // (15+1) * 25 (grid block size) for 375/400
    }
    else
    {
        LOG_WARNING("Scale should be 0.5 or 1 but got " << FP_GetDouble(scale) << ". This usually occurs when you die with DDCheat on.");
        return 0;
    }
}


// Map Path_ChangeTLV::field_18_wipe to CameraSwapEffects
const CameraSwapEffects kPathChangeEffectToInternalScreenChangeEffect_4CDC78[10] = {
    CameraSwapEffects::ePlay1FMV_5,
    CameraSwapEffects::eRightToLeft_2,
    CameraSwapEffects::eLeftToRight_1,
    CameraSwapEffects::eBottomToTop_4,
    CameraSwapEffects::eTopToBottom_3,
    CameraSwapEffects::eBoxOut_8,
    CameraSwapEffects::eVerticalSplit_6,
    CameraSwapEffects::eHorizontalSplit_7,
    CameraSwapEffects::eUnknown_11,
    CameraSwapEffects::eInstantChange_0};

ALIVE_VAR(1, 0x507BA8, Map, gMap_507BA8, {});
ALIVE_VAR(1, 0x507C9C, s16, sMap_bDoPurpleLightEffect_507C9C, 0);
ALIVE_VAR(1, 0x507CA0, s32, gSndChannels_507CA0, 0);

void Map::ctor_static_443E10()
{
    gMap_507BA8.ctor();
    atexit(Map::dtor_static_443E60);
}


void Map::dtor_static_443E60()
{
    gMap_507BA8.Shutdown_443F90();
}

void Map::ctor()
{
    for (s32 i = 0; i < ALIVE_COUNTOF(field_34_camera_array); i++)
    {
        field_34_camera_array[i] = nullptr;
    }

    ClearPathResourceBlocks();
    field_D8 = 1;
    field_DC_free_all_anim_and_palts = 0;
    field_E0_save_data = nullptr;
}

void Map::Init_443EE0(LevelIds level, s16 path, s16 camera, CameraSwapEffects screenChangeEffect, s16 fmvBaseId, s16 forceChange)
{
    field_34_camera_array[0] = nullptr;
    field_34_camera_array[1] = nullptr;
    field_34_camera_array[2] = nullptr;
    field_34_camera_array[3] = nullptr;
    field_34_camera_array[4] = nullptr;

    field_28_cd_or_overlay_num = -1;

    field_4_current_camera = -1;
    field_2_current_path = -1;
    field_0_current_level = LevelIds::eNone;

    SetActiveCam_444660(level, path, camera, screenChangeEffect, fmvBaseId, forceChange);
    GoTo_Camera_445050();

    field_6_state = CamChangeStates::eInactive_0;
}

void Map::Shutdown_443F90()
{
    sLvlArchive_4FFD60.Free_41BEB0();
    stru_507C90.Free_41BEB0();

    FreePathResourceBlocks();

    // Free cameras
    for (s32 i = 0; i < ALIVE_COUNTOF(field_34_camera_array); i++)
    {
        if (field_34_camera_array[i])
        {
            field_34_camera_array[i]->dtor_444700();
            ao_delete_free_447540(field_34_camera_array[i]);
            field_34_camera_array[i] = nullptr;
        }
    }

    pScreenManager_4FF7C8 = nullptr;

    ResourceManager::Reclaim_Memory_455660(0);
    Reset();
}

void Map::Reset()
{
    for (s32 i = 0; i < ALIVE_COUNTOF(field_34_camera_array); i++)
    {
        field_34_camera_array[i] = nullptr;
    }

    ClearPathResourceBlocks();

    field_D8 = 1;
    field_DC_free_all_anim_and_palts = 0;
    field_E0_save_data = 0;
}

s16 Map::SetActiveCam_444660(LevelIds level, s16 path, s16 cam, CameraSwapEffects screenChangeEffect, s16 fmvBaseId, s16 forceChange)
{
    if (!forceChange && cam == field_4_current_camera && level == field_0_current_level && path == field_2_current_path)
    {
        return 0;
    }

    field_E_camera = cam;
    field_12_fmv_base_id = fmvBaseId;
    field_C_path = path;
    field_A_level = level;
    field_10_screenChangeEffect = screenChangeEffect;
    field_6_state = CamChangeStates::eInstantChange_2;


    if (screenChangeEffect == CameraSwapEffects::ePlay1FMV_5 || screenChangeEffect == CameraSwapEffects::eUnknown_11)
    {
        sMap_bDoPurpleLightEffect_507C9C = 1;
    }
    else
    {
        sMap_bDoPurpleLightEffect_507C9C = 0;
    }

    return 1;
}

s16 Map::GetOverlayId_4440B0()
{
    return Path_Get_Bly_Record_434650(field_A_level, field_C_path)->field_C_overlay_id;
}

void Map::Handle_PathTransition_444DD0()
{
    Path_Change* pTlv = nullptr;
    if (field_18_pAliveObj)
    {
        pTlv = static_cast<Path_Change*>(TLV_Get_At_446260(
            FP_GetExponent(field_18_pAliveObj->field_A8_xpos),
            FP_GetExponent(field_18_pAliveObj->field_AC_ypos),
            FP_GetExponent(field_18_pAliveObj->field_A8_xpos),
            FP_GetExponent(field_18_pAliveObj->field_AC_ypos),
            TlvTypes::PathTransition_1));
    }

    if (field_18_pAliveObj && pTlv)
    {
        field_A_level = pTlv->field_18_level;
        field_C_path = pTlv->field_1A_path;
        field_E_camera = pTlv->field_1C_camera;
        field_12_fmv_base_id = pTlv->field_1E_movie;

        field_10_screenChangeEffect = kPathChangeEffectToInternalScreenChangeEffect_4CDC78[pTlv->field_20_wipe];

        field_18_pAliveObj->field_B2_lvl_number = pTlv->field_18_level;
        field_18_pAliveObj->field_B0_path_number = pTlv->field_1A_path;

        // TODO: Probably OG bug, when changing camera/path the TLV pointer can become invalid
        // resulting in a corrupted next_path_scale value ?
        // Pointer points to the Path res which is invalid after ResourceManager::GetLoadedResource_4554F0(ResourceManager::Resource_Path, i, TRUE, FALSE);
        // is called. Happens even if calling real func below.
        const auto next_path_scale = pTlv->field_22_next_path_scale;

        GoTo_Camera_445050();

        switch (next_path_scale)
        {
            case Scale_short::eFull_0:
                sActiveHero_507678->field_BC_sprite_scale = FP_FromInteger(1);
                sActiveHero_507678->field_10_anim.field_C_layer = Layer::eLayer_AbeMenu_32;
                if (gElum_507680)
                {
                    gElum_507680->field_BC_sprite_scale = sActiveHero_507678->field_BC_sprite_scale;
                    gElum_507680->field_10_anim.field_C_layer = Layer::eLayer_ZapLinesElum_28;
                }
                break;

            case Scale_short::eHalf_1:
                sActiveHero_507678->field_BC_sprite_scale = FP_FromDouble(0.5);
                sActiveHero_507678->field_10_anim.field_C_layer = Layer::eLayer_AbeMenu_Half_13;
                if (gElum_507680)
                {
                    gElum_507680->field_BC_sprite_scale = sActiveHero_507678->field_BC_sprite_scale;
                    gElum_507680->field_10_anim.field_C_layer = Layer::eLayer_ZapLinesElum_Half_9;
                }
                break;

            default:
                LOG_ERROR("Invalid scale " << static_cast<s16>(pTlv->field_22_next_path_scale));
                break;
        }

        CameraPos remapped = CameraPos::eCamInvalid_m1;
        switch (field_14_direction)
        {
            case MapDirections::eMapLeft_0:
                remapped = CameraPos::eCamLeft_3;
                break;
            case MapDirections::eMapRight_1:
                remapped = CameraPos::eCamRight_4;
                break;
            case MapDirections::eMapTop_2:
                remapped = CameraPos::eCamTop_1;
                break;
            case MapDirections::eMapBottom_3:
                remapped = CameraPos::eCamBottom_2;
                break;
        }

        field_18_pAliveObj->VOnPathTransition(
            field_D4_pPathData->field_C_grid_width * field_20_camX_idx,
            field_D4_pPathData->field_E_grid_height * field_22_camY_idx,
            remapped);
    }
    else
    {
        switch (field_14_direction)
        {
            case Map::MapDirections::eMapLeft_0:
                field_20_camX_idx--;
                if (field_18_pAliveObj)
                {
                    field_18_pAliveObj->VSetXSpawn(
                        field_20_camX_idx * field_D4_pPathData->field_C_grid_width,
                        MaxGridBlocks_41FA10(field_18_pAliveObj->field_BC_sprite_scale) - 1);
                }
                field_10_screenChangeEffect = CameraSwapEffects::eRightToLeft_2;
                break;
            case MapDirections::eMapRight_1:
                field_20_camX_idx++;
                if (field_18_pAliveObj)
                {
                    field_18_pAliveObj->VSetXSpawn(field_20_camX_idx * field_D4_pPathData->field_C_grid_width,
                                                   1);
                }
                field_10_screenChangeEffect = CameraSwapEffects::eLeftToRight_1;
                break;
            case MapDirections::eMapTop_2:
                field_22_camY_idx--;
                if (field_18_pAliveObj)
                {
                    field_18_pAliveObj->VSetYSpawn(field_22_camY_idx * field_D4_pPathData->field_E_grid_height,
                                                   1);
                }
                field_10_screenChangeEffect = CameraSwapEffects::eBottomToTop_4;
                break;
            case MapDirections::eMapBottom_3:
                field_22_camY_idx++;
                if (field_18_pAliveObj)
                {
                    field_18_pAliveObj->VSetYSpawn(field_22_camY_idx * field_D4_pPathData->field_E_grid_height,
                                                   2);
                }
                field_10_screenChangeEffect = CameraSwapEffects::eTopToBottom_3;
                break;
            default:
                break;
        }

        const u32 pCamNameOffset = (sizeof(CameraName) * (field_20_camX_idx + field_22_camY_idx * field_24_max_cams_x));
        const u8* pPathRes = *GetPathResourceBlockPtr(field_2_current_path);
        auto pCameraName = reinterpret_cast<const CameraName*>(pPathRes + pCamNameOffset);

        // Convert the 2 digit camera number string to an integer
        field_E_camera = 1 * (pCameraName->name[7] - '0') + 10 * (pCameraName->name[6] - '0');

        GoTo_Camera_445050();
    }
}

void Map::RemoveObjectsWithPurpleLight_4440D0(s16 bMakeInvisible)
{
    auto pObjectsWithLightsArray = ao_new<DynamicArrayT<BaseAnimatedWithPhysicsGameObject>>();
    pObjectsWithLightsArray->ctor_4043E0(16);

    auto pPurpleLightArray = ao_new<DynamicArrayT<Particle>>();
    pPurpleLightArray->ctor_4043E0(16);

    bool bAddedALight = false;
    for (s32 i = 0; i < gBaseAliveGameObjects_4FC8A0->Size(); i++)
    {
        auto pObjIter = gBaseAliveGameObjects_4FC8A0->ItemAt(i);
        if (!pObjIter)
        {
            break;
        }

        if (pObjIter->field_6_flags.Get(BaseGameObject::eDrawable_Bit4)
            && pObjIter->field_10A_flags.Get(Flags_10A::e10A_Bit6)
            && pObjIter->field_10_anim.field_4_flags.Get(AnimFlags::eBit3_Render)
            && !pObjIter->field_6_flags.Get(BaseGameObject::eDead_Bit3)
            && pObjIter != sControlledCharacter_50767C)
        {
            bool bAdd = false;
            if (pObjIter->field_B2_lvl_number == field_0_current_level
                && pObjIter->field_B0_path_number == field_2_current_path)
            {
                PSX_RECT rect = {};
                rect.x = FP_GetExponent(pObjIter->field_A8_xpos);
                rect.w = FP_GetExponent(pObjIter->field_A8_xpos);
                rect.y = FP_GetExponent(pObjIter->field_AC_ypos);
                rect.h = FP_GetExponent(pObjIter->field_AC_ypos);
                bAdd = Rect_Location_Relative_To_Active_Camera_4448C0(&rect, 0) == CameraPos::eCamCurrent_0;
            }

            if (bAdd)
            {
                pObjectsWithLightsArray->Push_Back(pObjIter);

                PSX_RECT objRect = {};
                pObjIter->VGetBoundingRect(&objRect, 1);

                const FP k60Scaled = pObjIter->field_BC_sprite_scale * FP_FromInteger(60);
                auto pPurpleLight = New_DestroyOrCreateObject_Particle_419D00(
                    FP_FromInteger((objRect.x + objRect.w) / 2),
                    FP_FromInteger((objRect.y + objRect.h) / 2) + k60Scaled,
                    pObjIter->field_BC_sprite_scale);

                if (pPurpleLight)
                {
                    pPurpleLightArray->Push_Back(pPurpleLight);
                    bAddedALight = true;
                }
            }
        }
    }

    if (bAddedALight)
    {
        SFX_Play_43AE60(SoundEffect::PossessEffect_21, 40, 2400, 0);

        const auto kTotal = bMakeInvisible != 0 ? 12 : 4;
        for (s32 counter = 0; counter < kTotal; counter++)
        {
            if (bMakeInvisible && counter == 4)
            {
                // Make all the objects that have lights invisible now that the lights have been rendered for a few frames
                for (s32 i = 0; i < pObjectsWithLightsArray->Size(); i++)
                {
                    BaseAnimatedWithPhysicsGameObject* pObj = pObjectsWithLightsArray->ItemAt(i);
                    if (!pObj)
                    {
                        break;
                    }
                    pObj->field_10_anim.field_4_flags.Clear(AnimFlags::eBit3_Render);
                }
            }

            for (s32 i = 0; i < pPurpleLightArray->Size(); i++)
            {
                Particle* pLight = pPurpleLightArray->ItemAt(i);
                if (!pLight)
                {
                    break;
                }

                if (!pLight->field_6_flags.Get(BaseGameObject::eDead_Bit3))
                {
                    pLight->VUpdate();
                }
            }

            // TODO/HACK what is the point of the f64 loop? Why not do both in 1 iteration ??
            for (s32 i = 0; i < pPurpleLightArray->Size(); i++)
            {
                Particle* pLight = pPurpleLightArray->ItemAt(i);
                if (!pLight)
                {
                    break;
                }

                if (!pLight->field_6_flags.Get(BaseGameObject::eDead_Bit3))
                {
                    pLight->field_10_anim.vDecode();
                }
            }

            for (s32 i = 0; i < gObjList_drawables_504618->Size(); i++)
            {
                BaseGameObject* pDrawable = gObjList_drawables_504618->ItemAt(i);
                if (!pDrawable)
                {
                    break;
                }

                if (!pDrawable->field_6_flags.Get(BaseGameObject::eDead_Bit3))
                {
                    // TODO: Seems strange to check this flag, how did it get in the drawable list if its not a drawable ??
                    if (pDrawable->field_6_flags.Get(BaseGameObject::eDrawable_Bit4))
                    {
                        pDrawable->VRender(gPsxDisplay_504C78.field_C_drawEnv[gPsxDisplay_504C78.field_A_buffer_index].field_70_ot_buffer);
                    }
                }
            }

            PSX_DrawSync_496750(0);
            pScreenManager_4FF7C8->VRender(gPsxDisplay_504C78.field_C_drawEnv[gPsxDisplay_504C78.field_A_buffer_index].field_70_ot_buffer);
            SYS_EventsPump_44FF90();
            gPsxDisplay_504C78.PSX_Display_Render_OT_40DD20();
        }

        if (bMakeInvisible)
        {
            // Make all the objects that had lights visible again
            for (s32 i = 0; i < pObjectsWithLightsArray->Size(); i++)
            {
                BaseAnimatedWithPhysicsGameObject* pObj = pObjectsWithLightsArray->ItemAt(i);
                if (!pObj)
                {
                    break;
                }
                pObj->field_10_anim.field_4_flags.Set(AnimFlags::eBit3_Render);
            }
        }
    }

    pObjectsWithLightsArray->field_4_used_size = 0;
    pPurpleLightArray->field_4_used_size = 0;

    if (pObjectsWithLightsArray)
    {
        pObjectsWithLightsArray->dtor_404440();
        ao_delete_free_447540(pObjectsWithLightsArray);
    }

    if (pPurpleLightArray)
    {
        pPurpleLightArray->dtor_404440();
        ao_delete_free_447540(pPurpleLightArray);
    }
}

void Map::ScreenChange_Common()
{
    if (field_6_state == CamChangeStates::eSliceCam_1)
    {
        ResourceManager::Reclaim_Memory_455660(0);
        Handle_PathTransition_444DD0();
    }
    else if (field_6_state == CamChangeStates::eInstantChange_2)
    {
        ResourceManager::Reclaim_Memory_455660(0);
        GoTo_Camera_445050();
    }

    field_6_state = CamChangeStates::eInactive_0;
    SND_Stop_Channels_Mask_4774A0(gSndChannels_507CA0);
    gSndChannels_507CA0 = 0;
}

#ifdef TETHYS_SATURN
// SATURN: flip-commit notification for the backend (src/renderer_saturn.cxx):
// stops the per-frame sprite list from being re-presented (its VDP1
// textures, CRAM banks and LUTs are freed/recycled by the dtor storm inside
// ScreenChange while PSX_VSync keeps re-submitting the stale list through
// the synchronous CD stall) and stamps the flip-timer T0 (T1 = the flip's
// single Tethys_UploadCamBlob).
// 420.ao.1: the wipe effect travels with the notification, for the same reason
// the level does -- it is consumed several frames later, by which time
// field_10_screenChangeEffect belongs to the next screen.
extern "C" void Tethys_OnScreenChange(s32 inMenu, s32 effect);
extern "C" void Tethys_FlipMark(s32 k); // SATURN 446.ao.8: row 20 `a`/`b` marks
#endif

void Map::ScreenChange_4444D0()
{
    if (field_6_state == CamChangeStates::eInactive_0)
    {
        return;
    }

#ifdef TETHYS_SATURN
    // SATURN: a screen change is committed past this point (see the extern
    // above).
    // 310.ao.1: the level is passed IN rather than sampled by the seam --
    // the flip ramp it gates is consumed several frames later, by which
    // time field_0_current_level may already be the next one.
    // 486.ao.2: 2 when the change LEAVES the menu level (the Loading page to a
    // game screen, field_A_level being the level asked for), 1 for a menu page
    // to a menu page. The seam paints the first room under black for 2
    // (renderer_saturn.cxx, sFlipLeavesMenu); every other test there is != 0.
    Tethys_OnScreenChange(field_0_current_level == LevelIds::eMenu_0
                              ? (field_A_level == LevelIds::eMenu_0 ? 1 : 2)
                              : 0,
                          static_cast<s32>(field_10_screenChangeEffect));
    // SATURN 446.ao.8: start the new screen's .CAM read NOW, under the teardown
    // and the heap compaction below (measurement at
    // ResourceManager::Tethys_PrefetchCamFile). Inside the loaded level only (a
    // level change swaps the .LVL), never for a film, which owns the drive.
    // 446.ao.9: AND THE WALKING CHANGE. 446.ao.8 served eInstantChange_2 alone
    // and its capture adopted 1 read in 9 changes: walking off a screen edge is
    // eSliceCam_1, whose camera Handle_PathTransition_444DD0 only picks AFTER
    // the compaction. It is predicted here the same way it will be picked: the
    // PathTransition TLV under the hero, else the neighbouring cell in the
    // direction of travel. A wrong guess costs one stopped read: the reader
    // restarts any read that is not its record.
    if (field_0_current_level != LevelIds::eMenu_0)
    {
        char_type camName[20] = {};
        LevelIds lvl = field_A_level;
        CameraSwapEffects eff = field_10_screenChangeEffect;
        if (field_6_state == CamChangeStates::eInstantChange_2)
        {
            Path_Format_CameraName_4346B0(camName, field_A_level, field_C_path, field_E_camera);
        }
        else if (field_6_state == CamChangeStates::eSliceCam_1)
        {
            Path_Change* pTlv = nullptr;
            if (field_18_pAliveObj)
            {
                const s16 x = static_cast<s16>(FP_GetExponent(field_18_pAliveObj->field_A8_xpos));
                const s16 y = static_cast<s16>(FP_GetExponent(field_18_pAliveObj->field_AC_ypos));
                pTlv = static_cast<Path_Change*>(TLV_Get_At_446260(x, y, x, y, TlvTypes::PathTransition_1));
            }
            if (pTlv)
            {
                lvl = pTlv->field_18_level;
                eff = kPathChangeEffectToInternalScreenChangeEffect_4CDC78[pTlv->field_20_wipe];
                Path_Format_CameraName_4346B0(camName, pTlv->field_18_level, pTlv->field_1A_path, pTlv->field_1C_camera);
            }
            else
            {
                eff = CameraSwapEffects::eLeftToRight_1; // a slide, set by Handle_PathTransition
                s32 cx = field_20_camX_idx;
                s32 cy = field_22_camY_idx;
                switch (field_14_direction)
                {
                    case MapDirections::eMapLeft_0:
                        cx--;
                        break;
                    case MapDirections::eMapRight_1:
                        cx++;
                        break;
                    case MapDirections::eMapTop_2:
                        cy--;
                        break;
                    case MapDirections::eMapBottom_3:
                        cy++;
                        break;
                    default:
                        break;
                }
                if (cx >= 0 && cy >= 0 && cx < field_24_max_cams_x && cy < field_26_max_cams_y)
                {
                    const u8* pPathRes = *GetPathResourceBlockPtr(field_2_current_path);
                    const CameraName* pCam = reinterpret_cast<const CameraName*>(
                        pPathRes + sizeof(CameraName) * (cx + cy * field_24_max_cams_x));
                    memcpy(camName, pCam->name, sizeof(CameraName));
                }
            }
        }
        if (camName[0] && lvl == field_0_current_level
            && eff != CameraSwapEffects::ePlay1FMV_5 && eff != CameraSwapEffects::ePlay2FMVs_9
            && eff != CameraSwapEffects::ePlay3FMVs_10 && eff != CameraSwapEffects::eUnknown_11)
        {
            strcat(camName, ".CAM");
            ResourceManager::Tethys_PrefetchCamFile(camName);
        }
    }
#endif

    if (sMap_bDoPurpleLightEffect_507C9C && field_0_current_level != LevelIds::eBoardRoom_12)
    {
        RemoveObjectsWithPurpleLight_4440D0(1);
    }

    PSX_DrawSync_496750(0);

    for (s32 i = 0; i < 2; i++) // Not sure why this is done twice?
    {
        for (s32 j = 0; j < gBaseGameObject_list_9F2DF0->Size(); j++)
        {
            BaseGameObject* pItem = gBaseGameObject_list_9F2DF0->ItemAt(j);
            if (!pItem)
            {
                break;
            }

            pItem->VScreenChanged();
            if (pItem->field_6_flags.Get(BaseGameObject::eDead_Bit3))
            {
                if (pItem->field_C_refCount == 0)
                {
                    j = gBaseGameObject_list_9F2DF0->RemoveAt(j);
                    pItem->VDestructor(1);
                }
            }
        }
    }

    for (s32 i = 0; i < gBaseGameObject_list_9F2DF0->Size(); i++)
    {
        BaseGameObject* pItem = gBaseGameObject_list_9F2DF0->ItemAt(i);
        if (!pItem)
        {
            break;
        }

        if (pItem->field_6_flags.Get(BaseGameObject::eDead_Bit3))
        {
            if (pItem->field_C_refCount == 0)
            {
                i = gBaseGameObject_list_9F2DF0->RemoveAt(i);
                pItem->VDestructor(1);
            }
        }
    }

    if (sMap_bDoPurpleLightEffect_507C9C || field_A_level != field_0_current_level)
    {
        if (field_A_level != field_0_current_level)
        {
            SsUtAllKeyOff_49EDE0(0);
        }

        // TODO: Re-check this logic
        if (field_A_level != LevelIds::eMenu_0)
        {
            if ((field_A_level != LevelIds::eRemoved_11 && field_A_level != LevelIds::eRuptureFarmsReturn_13 && field_A_level != LevelIds::eForestChase_14 && field_A_level != LevelIds::eDesertEscape_15) || (field_A_level == LevelIds::eBoardRoom_12 && field_0_current_level == LevelIds::eBoardRoom_12))
            {
                gSndChannels_507CA0 = 0;
            }
        }
        else
        {
            gSndChannels_507CA0 = 0;
        }
    }

#ifdef TETHYS_SATURN
    Tethys_FlipMark(0); // SATURN 446.ao.8: row 20 `a` = T0 to here (the teardown)
#endif
    ScreenChange_Common();
}

s16 Map::GetOverlayId()
{
    return Path_Get_Bly_Record_434650(field_A_level, field_C_path)->field_C_overlay_id;
}

Path_TLV* Map::Get_First_TLV_For_Offsetted_Camera_4463B0(s16 cam_x_idx, s16 cam_y_idx)
{
    const auto camX = cam_x_idx + field_20_camX_idx;
    const auto camY = cam_y_idx + field_22_camY_idx;

    if (camX >= field_24_max_cams_x || camX < 0 || camY >= field_26_max_cams_y || camY < 0)
    {
        return nullptr;
    }

    u8* pPathData = *GetPathResourceBlockPtr(field_2_current_path);
    const s32* indexTable = reinterpret_cast<const s32*>(pPathData + field_D4_pPathData->field_18_object_index_table_offset);
    const s32 indexTableEntry = indexTable[(camX + (camY * field_24_max_cams_x))];
    if (indexTableEntry == -1 || indexTableEntry >= 0x100000)
    {
        return nullptr;
    }

    Path_TLV* pTlv = reinterpret_cast<Path_TLV*>(pPathData + indexTableEntry + field_D4_pPathData->field_14_object_offset);
    pTlv->RangeCheck();
    return pTlv;
}

void Map::SaveBlyData_446900(u8* pSaveBuffer)
{
    memcpy(pSaveBuffer, sSwitchStates_505568.mData, sizeof(sSwitchStates_505568.mData));

    u8* pAfterSwitchStates = pSaveBuffer + sizeof(sSwitchStates_505568.mData);
    for (s16 i = 1; i < Path_Get_Num_Paths(field_0_current_level); i++)
    {
        const PathBlyRec* pPathRec = Path_Get_Bly_Record_434650(field_0_current_level, i);
        if (pPathRec->field_0_blyName)
        {
            auto ppPathRes = GetPathResourceBlockPtr(i);
            const PathData* pPathData = pPathRec->field_4_pPathData;

            const s32 widthCount = (pPathData->field_8_bTop - pPathData->field_4_bLeft) / pPathData->field_C_grid_width;
            const s32 heightCount = (pPathData->field_A_bBottom - pPathData->field_6_bRight) / pPathData->field_E_grid_height;
            const s32 totalCameraCount = widthCount * heightCount;
            const s32* pIndexTable = reinterpret_cast<const s32*>(&(*ppPathRes)[pPathData->field_18_object_index_table_offset]);

            for (s32 j = 0; j < totalCameraCount; j++)
            {
                const s32 tlvOffset = pIndexTable[j];
                if (tlvOffset != -1 && tlvOffset < 0x100000)
                {
                    u8* ptr = &(*ppPathRes)[pPathData->field_14_object_offset + tlvOffset];
                    Path_TLV* pTlv = reinterpret_cast<Path_TLV*>(ptr);
                    pTlv->RangeCheck();

                    for (;;)
                    {
                        BitField8<TLV_Flags> flags = pTlv->field_0_flags;
                        if (flags.Get(eBit1_Created))
                        {
                            flags.Clear(eBit1_Created);
                            flags.Clear(eBit2_Destroyed);
                        }

                        // Save the flags
                        *pAfterSwitchStates = flags.Raw().all;
                        pAfterSwitchStates++;
                        *pAfterSwitchStates = pTlv->field_1_unknown;
                        pAfterSwitchStates++;

                        if (pTlv->field_0_flags.Get(eBit3_End_TLV_List))
                        {
                            break;
                        }

                        pTlv = Path_TLV::Next_446460(pTlv);
                        pTlv->RangeCheck();
                    }
                }
            }
        }
    }

#ifdef TETHYS_SATURN
    // SATURN (bt1071): publish the real blob length (256 switch-states + 2 bytes
    // per TLV) so the save path can truncate the struct instead of shipping all
    // 8,192 bytes.  The zeroing of the tail happens in SaveToMemory_459490
    // (which owns the SaveData and computes the hash right after this call);
    // this site only measures.  RestoreBlyData reads exactly these bytes back.
    Tethys_gSaveBlobLen = static_cast<u32>(pAfterSwitchStates - pSaveBuffer);
#endif
}

void Map::RestoreBlyData_446A90(const u8* pSaveData)
{
    memcpy(sSwitchStates_505568.mData, pSaveData, sizeof(sSwitchStates_505568.mData));
    const u8* pAfterSwitchStates = pSaveData + sizeof(sSwitchStates_505568.mData);

    for (s16 i = 1; i < Path_Get_Num_Paths(field_0_current_level); i++)
    {
        auto ppPathRes = GetPathResourceBlockPtr(i);
        if (ppPathRes)
        {
            const PathBlyRec* pPathRec = Path_Get_Bly_Record_434650(field_0_current_level, i);
            if (pPathRec->field_0_blyName)
            {
                const PathData* pPathData = pPathRec->field_4_pPathData;
                const s32* pIndexTable = reinterpret_cast<const s32*>(&(*ppPathRes)[pPathData->field_18_object_index_table_offset]);
                const s32 totalCameraCount = (pPathData->field_8_bTop - pPathData->field_4_bLeft) / pPathData->field_C_grid_width * ((pPathData->field_A_bBottom - pPathData->field_6_bRight) / pPathData->field_E_grid_height);

                for (s32 j = 0; j < totalCameraCount; j++)
                {
                    const s32 index_table_value = pIndexTable[j];
                    if (index_table_value != -1 && index_table_value < 0x100000)
                    {
                        auto pTlv = reinterpret_cast<Path_TLV*>(&(*ppPathRes)[pPathData->field_14_object_offset + index_table_value]);
                        for (;;)
                        {
                            pTlv->RangeCheck();
#ifdef TETHYS_SATURN
                            // SATURN (bt819): a SAME-SCREEN respawn keeps the
                            // screen's TLV objects RESIDENT (LoadFromMemory passes
                            // bKillObjects=0 and GoTo_Camera skips the free/reload
                            // on unchanged level/path). The saved flag byte has
                            // Created/Destroyed CLEARED (SaveBlyData_446900:918-923
                            // records live objects as "recreate on load"), so
                            // restoring it verbatim clears the RESIDENT TLV's Created
                            // bit -> Loader_446590 re-runs the factory -> a DUPLICATE
                            // object on top of the survivor. On R1P15C01 that doubles
                            // the object set (~29 -> 60 sprites) and slSynch overflows
                            // the SGL work area -> `jsr` into trashed data (0x060E7558)
                            // -> illegal-instruction exception storm (the death-on-
                            // mine crash). Preserve the resident Created/Destroyed
                            // bits: on a resident screen an ALIVE object stays SET so
                            // Loader dedups (no clone); a DESTROYED object is already
                            // CLEARED so it still re-creates (reset); on a freshly
                            // reloaded screen the bits were CLEARED anyway == no-op.
                            // SATURN 449.ao.3: ONLY Created is kept. bt819 kept
                            // Destroyed too, on the belief that a destroyed object's
                            // bits are already clear; they are not. destroyed=1 is
                            // AO's "do not recreate" mark (Mudokon.cpp:401-403 when a
                            // Mud leaves or is rescued, Slig.cpp:434-439,
                            // Mine.cpp:122-124), so every object gone since the
                            // checkpoint stayed gone after a death while the save
                            // said it was alive. Field report: the F1P02C01 lift
                            // Mudokon (the game's only one) never came back to lower
                            // the lift, a soft-lock; rescues made after a checkpoint
                            // were lost while the counters went back. Created alone
                            // still makes Loader skip a resident survivor (no clone).
                            const bool tethysWasCreated = pTlv->field_0_flags.Get(eBit1_Created);
                            pTlv->field_0_flags.Raw().all = *pAfterSwitchStates;
                            if (tethysWasCreated) pTlv->field_0_flags.Set(eBit1_Created);
#else
                            pTlv->field_0_flags.Raw().all = *pAfterSwitchStates;
#endif
                            pAfterSwitchStates++;

                            pTlv->field_1_unknown = *pAfterSwitchStates;
                            pAfterSwitchStates++;
                            if (pTlv->field_0_flags.Get(eBit3_End_TLV_List))
                            {
                                break;
                            }

                            pTlv = Path_TLV::Next_NoCheck(pTlv);
                            pTlv->RangeCheck();
                            if (pTlv->field_2_length == 0)
                            {
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
}

void Map::Start_Sounds_For_Objects_In_Camera_4466A0(CameraPos direction, s16 cam_x_idx, s16 cam_y_idx)
{
    u8* pPathData = *GetPathResourceBlockPtr(field_2_current_path);
    u32* pIndexTableStart = reinterpret_cast<u32*>(pPathData + field_D4_pPathData->field_18_object_index_table_offset);

    const s32 totalCams = field_26_max_cams_y * field_24_max_cams_x;

    const s32 cam_global_left = field_D4_pPathData->field_C_grid_width * cam_x_idx;
    const s32 cam_global_right = cam_global_left + field_D4_pPathData->field_C_grid_width;

    const s32 cam_y_grid_top = field_D4_pPathData->field_E_grid_height * cam_y_idx;
    const s32 cam_y_grid_bottom = cam_y_grid_top + field_D4_pPathData->field_E_grid_height;

    for (s32 camNum = 0; camNum < totalCams; camNum++)
    {
        const s32 index_table_value = pIndexTableStart[camNum];
        if (index_table_value != -1 && index_table_value < 0x100000)
        {
            // Get the first TLV at this index table entry
            Path_TLV* pTlv = reinterpret_cast<Path_TLV*>(&pPathData[index_table_value + field_D4_pPathData->field_14_object_offset]);
            pTlv->RangeCheck();

            // Enumerate the TLVs
            for (;;)
            {
                if (pTlv->field_10_top_left.field_0_x >= cam_global_left && pTlv->field_10_top_left.field_0_x <= cam_global_right)
                {
                    if (pTlv->field_10_top_left.field_2_y >= cam_y_grid_top && pTlv->field_10_top_left.field_2_y <= cam_y_grid_bottom && (!pTlv->field_0_flags.Get(eBit1_Created) && !pTlv->field_0_flags.Get(eBit2_Destroyed)))
                    {
                        Start_Sounds_for_TLV_476640(direction, pTlv);
                    }
                }

                if (pTlv->field_0_flags.Get(eBit3_End_TLV_List))
                {
                    break;
                }

                pTlv = Path_TLV::Next_NoCheck(pTlv);
                pTlv->RangeCheck();
            }
        }
    }
}

void Map::Start_Sounds_For_Objects_In_Near_Cameras_4467D0()
{
    SND_Reset_Ambiance_4765E0();

    if (Get_Camera_World_Rect_444C30(CameraPos::eCamLeft_3, nullptr))
    {
        Start_Sounds_For_Objects_In_Camera_4466A0(CameraPos::eCamLeft_3, field_20_camX_idx - 1, field_22_camY_idx);
    }

    if (Get_Camera_World_Rect_444C30(CameraPos::eCamRight_4, nullptr))
    {
        Start_Sounds_For_Objects_In_Camera_4466A0(CameraPos::eCamRight_4, field_20_camX_idx + 1, field_22_camY_idx);
    }

    if (Get_Camera_World_Rect_444C30(CameraPos::eCamTop_1, nullptr))
    {
        Start_Sounds_For_Objects_In_Camera_4466A0(CameraPos::eCamTop_1, field_20_camX_idx, field_22_camY_idx - 1);
    }

    if (Get_Camera_World_Rect_444C30(CameraPos::eCamBottom_2, nullptr))
    {
        Start_Sounds_For_Objects_In_Camera_4466A0(CameraPos::eCamBottom_2, field_20_camX_idx, field_22_camY_idx + 1);
    }
}

Camera* Map::GetCamera(CameraPos pos)
{
    return field_34_camera_array[static_cast<s32>(pos)];
}

#ifdef TETHYS_SATURN
// SATURN: neighbour Camera OBJECTS are never created on Saturn (GoTo_Camera
// nulls field_34_camera_array[1..4] to hold the S4 heap posture), so the
// GetCamera() null-tests below would refuse EVERY edge flip -- Abe could
// never leave a screen. Consult the Path's CameraName grid instead, with
// the exact border semantics of Create_Camera_445BE0 (bounds check + empty
// name = no camera there). Zero heap impact; the flip itself then loads the
// new cell synchronously inside GoTo_Camera as designed.
static bool Tethys_GridHasCamera(Map* pMap, s32 dx, s32 dy)
{
    const s32 xpos = pMap->field_20_camX_idx + dx;
    const s32 ypos = pMap->field_22_camY_idx + dy;
    if (xpos < 0 || ypos < 0 || xpos >= pMap->field_24_max_cams_x || ypos >= pMap->field_26_max_cams_y)
    {
        return false;
    }
    u8** ppPathRes = pMap->GetPathResourceBlockPtr(pMap->field_2_current_path);
    if (!ppPathRes || !*ppPathRes)
    {
        return false;
    }
    const CameraName* pCamName = reinterpret_cast<const CameraName*>(
        &(*ppPathRes)[sizeof(CameraName) * (xpos + pMap->field_24_max_cams_x * ypos)]);
    return pCamName->name[0] != 0;
}

#endif

s16 Map::SetActiveCameraDelayed_444CA0(MapDirections direction, BaseAliveGameObject* pObj, s16 swapEffect)
{
    Path_Change* pPathChangeTLV = nullptr;
    CameraSwapEffects convertedSwapEffect = CameraSwapEffects::eInstantChange_0;
    if (pObj)
    {
        pPathChangeTLV = static_cast<Path_Change*>(TLV_Get_At_446260(
            FP_GetExponent(pObj->field_A8_xpos),
            FP_GetExponent(pObj->field_AC_ypos),
            FP_GetExponent(pObj->field_A8_xpos),
            FP_GetExponent(pObj->field_AC_ypos),
            TlvTypes::PathTransition_1));
    }

    if (pObj && pPathChangeTLV)
    {
        field_A_level = pPathChangeTLV->field_18_level;
        field_C_path = pPathChangeTLV->field_1A_path;
        field_E_camera = pPathChangeTLV->field_1C_camera;
        if (swapEffect < 0)
        {
            // Map the TLV/editor value of screen change to the internal screen change
            convertedSwapEffect = kPathChangeEffectToInternalScreenChangeEffect_4CDC78[pPathChangeTLV->field_20_wipe];
        }
        else
        {
            // If not negative then its an actual swap effect
            convertedSwapEffect = static_cast<CameraSwapEffects>(swapEffect);
        }
    }
    else
    {
        switch (direction)
        {
#ifdef TETHYS_SATURN
            // SATURN: neighbour Camera objects don't exist -- test the grid
            // (see Tethys_GridHasCamera above). dx/dy per the CameraPos
            // convention at Start_Sounds_For_Objects_In_Near_Cameras_4467D0.
            case MapDirections::eMapLeft_0:
                if (!Tethys_GridHasCamera(this, -1, 0))
                {
                    return 0;
                }
                break;
            case MapDirections::eMapRight_1:
                if (!Tethys_GridHasCamera(this, 1, 0))
                {
                    return 0;
                }
                break;
            case MapDirections::eMapBottom_3:
                if (!Tethys_GridHasCamera(this, 0, 1))
                {
                    return 0;
                }
                break;
            case MapDirections::eMapTop_2:
                if (!Tethys_GridHasCamera(this, 0, -1))
                {
                    return 0;
                }
                break;
#else
            case MapDirections::eMapLeft_0:
                if (!GetCamera(CameraPos::eCamLeft_3))
                {
                    return 0;
                }
                break;
            case MapDirections::eMapRight_1:
                if (!GetCamera(CameraPos::eCamRight_4))
                {
                    return 0;
                }
                break;
            case MapDirections::eMapBottom_3:
                if (!GetCamera(CameraPos::eCamBottom_2))
                {
                    return 0;
                }
                break;
            case MapDirections::eMapTop_2:
                if (!GetCamera(CameraPos::eCamTop_1))
                {
                    return 0;
                }
                break;
#endif
        }

        field_C_path = field_2_current_path;
        field_A_level = field_0_current_level;
    }

    field_14_direction = direction;
    field_18_pAliveObj = pObj;
    field_1C_cameraSwapEffect = convertedSwapEffect;
    field_6_state = CamChangeStates::eSliceCam_1;
    sMap_bDoPurpleLightEffect_507C9C = 0;

    if (field_1C_cameraSwapEffect == CameraSwapEffects::ePlay1FMV_5 || field_1C_cameraSwapEffect == CameraSwapEffects::eUnknown_11)
    {
        sMap_bDoPurpleLightEffect_507C9C = 1;
    }

    return 1;
}

s16 Map::Is_Point_In_Current_Camera_4449C0(s32 level, s32 path, FP xpos, FP ypos, s16 width)
{
    if (static_cast<LevelIds>(level) != field_0_current_level || path != field_2_current_path) // TODO: Remove when 100%
    {
        return FALSE;
    }

    PSX_RECT rect = {};
    rect.x = FP_GetExponent(xpos);
    rect.w = FP_GetExponent(xpos);
    rect.y = FP_GetExponent(ypos);
    rect.h = FP_GetExponent(ypos);
    return Rect_Location_Relative_To_Active_Camera_4448C0(&rect, width) == CameraPos::eCamCurrent_0;
}

s16 Map::Get_Camera_World_Rect_444C30(CameraPos camIdx, PSX_RECT* pRect)
{
    if (camIdx < CameraPos::eCamCurrent_0 || camIdx > CameraPos::eCamRight_4)
    {
        return 0;
    }

    Camera* pCamera = field_34_camera_array[static_cast<s32>(camIdx)];
    s32 camX = 0;
    s32 camY = 0;
    if (pCamera)
    {
        camX = pCamera->field_14_cam_x;
        camY = pCamera->field_16_cam_y;
    }
#ifdef TETHYS_SATURN
    // SATURN 448.ao.3 -- THE NEIGHBOUR SCREENS ARE HEARD AGAIN. The four
    // neighbour Camera objects are never built on this target (memory, see
    // GoTo_Camera), so everything that asks where an object stands relative to
    // the screen came through here and got "nowhere" for anything off screen:
    // the ambience of a Slig, Slog, Paramite, Scrab or meat saw next door
    // (Start_Sounds_For_Objects_In_Near_Cameras), the sounds of everything that
    // walked off screen (GetDirection, then the silent default of
    // SFX_Play_43AED0), the chase music of a creature next door, the gibs of a
    // sleeping Slig blown up next door. The cell is tested on the grid, as
    // Create_Camera_445BE0 would have, and the rectangle below is built from
    // the cell indices, which are what a neighbour Camera's field_14/16 held.
    // One consumer keeps its old answer on purpose: ElectricWall's survival
    // across a screen change (ElectricWall.cpp).
    else if (camIdx != CameraPos::eCamCurrent_0)
    {
        static const s8 kDx[5] = {0, 0, 0, -1, 1}; // CameraPos: current, top, bottom, left, right
        static const s8 kDy[5] = {0, -1, 1, 0, 0};
        const s32 i = static_cast<s32>(camIdx);
        if (!Tethys_GridHasCamera(this, kDx[i], kDy[i]))
        {
            return 0;
        }
        camX = field_20_camX_idx + kDx[i];
        camY = field_22_camY_idx + kDy[i];
    }
#endif
    else
    {
        return 0;
    }

    if (!pRect)
    {
        return 1;
    }

    s16 cam_x_pos = field_D4_pPathData->field_C_grid_width * camX;
    cam_x_pos += 120;

    const s16 cam_y_pos = field_D4_pPathData->field_E_grid_height * camY;

    pRect->x = cam_x_pos;
    pRect->y = cam_y_pos + 120;
    pRect->w = cam_x_pos + 640;
    pRect->h = cam_y_pos + 360;
    return 1;
}

CameraPos Map::Rect_Location_Relative_To_Active_Camera_4448C0(PSX_RECT* pRect, s16 width)
{
    if (Event_Get_417250(kEventDeathReset_4))
    {
        return CameraPos::eCamNone_5;
    }

    FP xTweak = {};
    FP yTweak = {};
    if (width)
    {
        xTweak = FP_FromInteger(234);
        yTweak = FP_FromInteger(150);
    }
    else
    {
        xTweak = FP_FromInteger(184);
        yTweak = FP_FromInteger(120);
    }

    if (pRect->x > FP_GetExponent(field_2C_camera_offset.field_0_x + xTweak))
    {
        return CameraPos::eCamRight_4;
    }

    if (pRect->y > FP_GetExponent(field_2C_camera_offset.field_4_y + yTweak))
    {
        return CameraPos::eCamBottom_2;
    }

    if (pRect->w >= FP_GetExponent(field_2C_camera_offset.field_0_x - xTweak))
    {
        if (pRect->h < FP_GetExponent(field_2C_camera_offset.field_4_y - yTweak))
        {
            return CameraPos::eCamTop_1;
        }
        else
        {
            return CameraPos::eCamCurrent_0;
        }
    }

    return CameraPos::eCamLeft_3;
}

CameraPos Map::GetDirection_444A40(s32 level, s32 path, FP xpos, FP ypos)
{
    if (level != static_cast<s32>(field_0_current_level))
    {
        return CameraPos::eCamInvalid_m1;
    }

    if (path != field_2_current_path)
    {
        return CameraPos::eCamInvalid_m1;
    }

    PSX_RECT rect = {};
    rect.x = FP_GetExponent(xpos);
    rect.w = FP_GetExponent(xpos);
    rect.y = FP_GetExponent(ypos);
    rect.h = FP_GetExponent(ypos);

    CameraPos ret = Rect_Location_Relative_To_Active_Camera_4448C0(&rect, 0);

    PSX_RECT camWorldRect = {};
    if (!Get_Camera_World_Rect_444C30(ret, &camWorldRect))
    {
        return CameraPos::eCamInvalid_m1;
    }

    const FP x = FP_FromInteger(camWorldRect.x);
    const FP y = FP_FromInteger(camWorldRect.y);
    const FP w = FP_FromInteger(camWorldRect.w);
    const FP h = FP_FromInteger(camWorldRect.h);

    switch (ret)
    {
        case CameraPos::eCamCurrent_0:
            return ret;

        case CameraPos::eCamTop_1:
            if (ypos < y || xpos < x || xpos > w)
            {
                return CameraPos::eCamInvalid_m1;
            }
            return ypos > h ? CameraPos::eCamCurrent_0 : ret;

        case CameraPos::eCamBottom_2:
            if (ypos > h || xpos < x || xpos > w)
            {
                return CameraPos::eCamInvalid_m1;
            }
            return ypos < y ? CameraPos::eCamCurrent_0 : ret;

        case CameraPos::eCamLeft_3:
            if (xpos < x || ypos < y || ypos > h)
            {
                return CameraPos::eCamInvalid_m1;
            }
            return xpos > w ? CameraPos::eCamCurrent_0 : ret;

        case CameraPos::eCamRight_4:
            if (xpos > w || ypos < y || ypos > h)
            {
                return CameraPos::eCamInvalid_m1;
            }
            return xpos < x ? CameraPos::eCamCurrent_0 : ret;

        default:
            return CameraPos::eCamInvalid_m1;
    }
}

EXPORT Path_TLV* Map::TLV_Get_At_446260(s16 xpos, s16 ypos, s16 width, s16 height, TlvTypes typeToFind)
{
    s32 right = 0;
    s32 left = 0;
    if (xpos >= width)
    {
        right = width;
        left = xpos;
    }
    else
    {
        right = xpos;
        left = width;
    }

    s32 top = 0;
    s32 bottom = 0;
    if (ypos >= height)
    {
        top = height;
        bottom = ypos;
    }
    else
    {
        top = ypos;
        bottom = height;
    }

    const s32 grid_cell_y = top / field_D4_pPathData->field_E_grid_height;
    const s32 grid_cell_x = (right / field_D4_pPathData->field_C_grid_width);

    // Check within map bounds
    if (grid_cell_x >= field_24_max_cams_x)
    {
        return nullptr;
    }

    if (grid_cell_y >= field_26_max_cams_y)
    {
        return nullptr;
    }

    // Get the offset to where the TLV list starts for this camera cell
    const s32* indexTable = reinterpret_cast<const s32*>(*GetPathResourceBlockPtr(field_2_current_path) + field_D4_pPathData->field_18_object_index_table_offset);

    s32 indexTableEntry = indexTable[(grid_cell_x + (grid_cell_y * field_24_max_cams_x))];
    if (indexTableEntry == -1 || indexTableEntry >= 0x100000)
    {
        return nullptr;
    }

    Path_TLV* pTlvIter = reinterpret_cast<Path_TLV*>(*GetPathResourceBlockPtr(field_2_current_path) + indexTableEntry + field_D4_pPathData->field_14_object_offset);
    pTlvIter->RangeCheck();

    while (right > pTlvIter->field_14_bottom_right.field_0_x
           || left < pTlvIter->field_10_top_left.field_0_x
           || bottom < pTlvIter->field_10_top_left.field_2_y
           || top > pTlvIter->field_14_bottom_right.field_2_y
           || pTlvIter->field_4_type.mType != typeToFind)
    {
        if (pTlvIter->field_0_flags.Get(eBit3_End_TLV_List))
        {
            return nullptr;
        }

        pTlvIter = Path_TLV::Next_446460(pTlvIter);
        pTlvIter->RangeCheck();
    }
    return pTlvIter;
}

Path_TLV* Map::TLV_Get_At_446060(Path_TLV* pTlv, FP xpos, FP ypos, FP width, FP height)
{
    bool bContinue = true;

    const auto xpos_converted = FP_GetExponent(xpos);
    const auto ypos_converted = FP_GetExponent(ypos);
    auto width_converted = FP_GetExponent(width);
    auto height_converted = FP_GetExponent(height);

    if (xpos_converted < 0 || ypos_converted < 0)
    {
        bContinue = false;
    }

    if (width_converted < 0 || height_converted < 0)
    {
        width_converted = FP_GetExponent(xpos);
        height_converted = FP_GetExponent(ypos);
    }

    if (!pTlv)
    {
        const PathData* pPathData = field_D4_pPathData;

        const auto camX = xpos_converted / pPathData->field_C_grid_width;
        const auto camY = ypos_converted / pPathData->field_E_grid_height;

        if (camX >= field_24_max_cams_x || camY >= field_26_max_cams_y)
        {
            return nullptr;
        }

        if (camX < 0 || camY < 0)
        {
            return nullptr;
        }

        u8* ppPathRes = *GetPathResourceBlockPtr(field_2_current_path);
        const s32* pIndexTable = reinterpret_cast<const s32*>(ppPathRes + pPathData->field_18_object_index_table_offset);
        const s32 indexTableEntry = pIndexTable[camX + (field_24_max_cams_x * camY)];

        if (indexTableEntry == -1 || indexTableEntry >= 0x100000)
        {
            return nullptr;
        }

        pTlv = reinterpret_cast<Path_TLV*>(&ppPathRes[pPathData->field_14_object_offset + indexTableEntry]);
        pTlv->RangeCheck();

        if (!bContinue || (xpos_converted <= pTlv->field_14_bottom_right.field_0_x && width_converted >= pTlv->field_10_top_left.field_0_x && height_converted >= pTlv->field_10_top_left.field_2_y && ypos_converted <= pTlv->field_14_bottom_right.field_2_y))
        {
            return pTlv;
        }
    }

    if (pTlv->field_0_flags.Get(eBit3_End_TLV_List))
    {
        return nullptr;
    }

    while (1)
    {
        pTlv = Path_TLV::Next_446460(pTlv);
        pTlv->RangeCheck();

        if (!bContinue || (xpos_converted <= pTlv->field_14_bottom_right.field_0_x && width_converted >= pTlv->field_10_top_left.field_0_x && height_converted >= pTlv->field_10_top_left.field_2_y && ypos_converted <= pTlv->field_14_bottom_right.field_2_y))
        {
            break;
        }

        if (pTlv->field_0_flags.Get(eBit3_End_TLV_List))
        {
            return 0;
        }
    }
    return pTlv;
}

void Map::sub_447430(u16 pathNum)
{
    const auto pPathData = Path_Get_Bly_Record_434650(field_0_current_level, pathNum)->field_4_pPathData;
    const auto pPathRes = *GetPathResourceBlockPtr(pathNum);

    const auto counterInit = (pPathData->field_A_bBottom - pPathData->field_6_bRight)
                           / pPathData->field_E_grid_height
                           * ((pPathData->field_8_bTop - pPathData->field_4_bLeft) / pPathData->field_C_grid_width);

    if (counterInit > 0)
    {
        u32* pObjectTable = reinterpret_cast<u32*>(&pPathRes[pPathData->field_18_object_index_table_offset]);

        for (auto counter = 0; counter < counterInit; counter++)
        {
            if (pObjectTable[counter] != -1)
            {
                auto pTlv = reinterpret_cast<Path_TLV*>(&pPathRes[pPathData->field_14_object_offset + pObjectTable[counter]]);

                pTlv->RangeCheck();

                pTlv->field_0_flags.Clear(TLV_Flags::eBit1_Created);
                pTlv->field_0_flags.Clear(TLV_Flags::eBit2_Destroyed);
                while (!pTlv->field_0_flags.Get(TLV_Flags::eBit3_End_TLV_List))
                {
                    pTlv = Path_TLV::Next_NoCheck(pTlv);

                    pTlv->RangeCheck();
                    if (pTlv->field_2_length == 0)
                    {
                        break;
                    }

                    pTlv->field_0_flags.Clear(TLV_Flags::eBit1_Created);
                    pTlv->field_0_flags.Clear(TLV_Flags::eBit2_Destroyed);
                }
            }
        }
    }
}

Path_TLV* Map::TLV_First_Of_Type_In_Camera_4464A0(TlvTypes type, s32 camX)
{
    Path_TLV* pTlvIter = Get_First_TLV_For_Offsetted_Camera_4463B0(static_cast<s16>(camX), 0);
    if (!pTlvIter)
    {
        return nullptr;
    }

    while (pTlvIter->field_4_type.mType != type)
    {
        pTlvIter = Path_TLV::Next_446460(pTlvIter);
        if (!pTlvIter)
        {
            return nullptr;
        }
    }

    return pTlvIter;
}

#ifdef TETHYS_SATURN
// SATURN 446.ao.11: the camera GoTo_Camera already asked for (the block above
// its old-camera teardown); Load_Path_Items must not ask a second time.
static Camera* sTethysAskedEarly = nullptr;
#endif

void Map::Load_Path_Items_445DA0(Camera* pCamera, LoadMode loadMode)
{
    if (!pCamera)
    {
        return;
    }

    // Is camera resource loaded check
    if (!(pCamera->field_30_flags & 1))
    {
        if (loadMode == LoadMode::ConstructObject_0)
        {
#ifdef TETHYS_SATURN
            // SATURN round 5: sector-stream the .CAM instead of whole-file
            // staging it. Bits -> VDP2 (never heaped), FG1/Anim -> fabricated
            // heap chunks. Synchronous and complete on return (sets
            // field_30_flags|=1, leaves field_C_ppBits null -- the round-2/3
            // DecompressCameraToVRam guards no-op; the VDP2 bitmap holds the
            // image). Kills the 72-111 KB flip-time staging peak that wedged
            // the heap at C09->C10 (round 4).
            // SATURN 359.ao.2: an FMV swap must not flash the camera it is
            // about to cover.  field_10_screenChangeEffect is already set by
            // SetActiveCam_444660 when GoTo_Camera runs, and Init_48C830 makes
            // the same test to skip DecompressCameraToVRam upstream -- this is
            // the streaming path's half of that decision.  RestoreBackground
            // (movie_stub.cxx) repaints once the movie ends.
            {
                // 368.ao.3: back to the 359.ao.2 rule.  The pre-play that made
                // this conditional is gone, so the paint is once again strictly
                // BEFORE the film and must be suppressed for every FMV effect.
                // SATURN 420.ao.1: PAINT IT, HIDDEN, instead of throwing it away.
                // The film now has VDP2 banks of its own, so this camera can be
                // decoded into the (unviewed) background container while the film
                // plays, and revealed at its end by a register switch -- which is
                // what removes both the black screen and the second CD read of
                // the same .CAM.  The renderer falls back to the old discard on
                // its own if it could not claim those banks.
                const CameraSwapEffects eff = gMap_507BA8.field_10_screenChangeEffect;
                Tethys_gCamPaintHidden =
                    (eff == CameraSwapEffects::ePlay1FMV_5
                     || eff == CameraSwapEffects::ePlay2FMVs_9
                     || eff == CameraSwapEffects::ePlay3FMVs_10);
            }
            ResourceManager::Tethys_StreamCamFile(pCamera);
            Tethys_gCamPaintHidden = false;
#else
            // Async camera load
            ResourceManager::LoadResourceFile(
                pCamera->field_1E_fileName,
                Camera::On_Loaded_4447A0,
                pCamera,
                pCamera);
#endif
            sCameraBeingLoaded_507C98 = pCamera;
#ifdef TETHYS_SATURN
            if (sTethysAskedEarly == pCamera)
            {
                sTethysAskedEarly = nullptr; // 446.ao.11: asked before the old camera let go
            }
            else
#endif
            {
                Loader_446590(pCamera->field_14_cam_x, pCamera->field_16_cam_y, LoadMode::LoadResourceFromList_1, TlvTypes::None_m1); // none = load all
            }
        }
        else
        {
            // Blocking camera load
            ResourceManager::LoadResourceFile_455270(pCamera->field_1E_fileName, pCamera);
            pCamera->field_30_flags |= 1u;
            pCamera->field_C_ppBits = ResourceManager::GetLoadedResource_4554F0(ResourceManager::Resource_Bits, pCamera->field_10_resId, 1, 0);
            sCameraBeingLoaded_507C98 = pCamera;
            Loader_446590(pCamera->field_14_cam_x, pCamera->field_16_cam_y, LoadMode::LoadResource_2, TlvTypes::None_m1); // none = load all
        }
        sCameraBeingLoaded_507C98 = nullptr;
    }
}

Camera* Map::Create_Camera_445BE0(s16 xpos, s16 ypos, s32 /*a4*/)
{
    // Check min bound
    if (xpos < 0 || ypos < 0)
    {
        return nullptr;
    }

    // Check max bounds
    if (xpos >= field_24_max_cams_x || ypos >= field_26_max_cams_y)
    {
        return nullptr;
    }

    // Return existing camera if we already have one
    for (s32 i = 0; i < ALIVE_COUNTOF(field_48_stru_5); i++)
    {
        if (field_48_stru_5[i]
            && field_48_stru_5[i]->field_1A_level == field_0_current_level
            && field_48_stru_5[i]->field_18_path == field_2_current_path
            && field_48_stru_5[i]->field_14_cam_x == xpos
            && field_48_stru_5[i]->field_16_cam_y == ypos)
        {
            auto pTemp = field_48_stru_5[i];
            field_48_stru_5[i] = nullptr;
#ifdef TETHYS_SATURN
            // SATURN 478.ao.4: EVERY REUSE RE-DRIVES THE BACKGROUND, not only a
            // respawn's. Tethys_OnScreenChange blanks the sprites at T0 of ANY
            // screen change (renderer_saturn.cxx sSpritesBlanked), and only a
            // background landing (Tethys_CamStreamEnd) brings them back; the
            // bt817 block of GoTo_Camera_445050 re-streams a reused camera only
            // when this bit is set, and the original set it for Motion_61_Respawn
            // alone. START + Z onto the screen Abe stands on (Abe in
            // Motion_62_LoadedSaveSpawn) reused the camera without it: the
            // background and the music, the game running, Abe walking, and no
            // sprite ever again (Romain, 2026-11-04; reproduced in Mednafen on
            // 478.ao.3, R1P15C01). A HandStone's return to its own screen took the
            // same road. Only that block reads the bit, and a reuse is always a
            // reload of the current screen (this port keeps no neighbour cameras).
            pTemp->field_30_flags |= 2u;
#else
            if (sActiveHero_507678 && sActiveHero_507678->field_FC_current_motion == eAbeMotions::Motion_61_Respawn_42CD20)
            {
                pTemp->field_30_flags |= 2u;
            }
#endif
            return pTemp;
        }
    }

    // Get a pointer to the camera name from the Path resource
    const u8* pPathData = *GetPathResourceBlockPtr(field_2_current_path);
    auto pCamName = reinterpret_cast<const CameraName*>(&pPathData[(sizeof(CameraName) * (xpos + field_24_max_cams_x * ypos))]);

    // Empty/blank camera in the map array
    if (!pCamName->name[0])
    {
        return nullptr;
    }

    auto newCamera = ao_new<Camera>();
    newCamera->ctor_4446E0();

    // Copy in the camera name from the Path resource and append .CAM
    memset(newCamera->field_1E_fileName, 0, sizeof(newCamera->field_1E_fileName));
    strncpy(newCamera->field_1E_fileName, pCamName->name, ALIVE_COUNTOF(CameraName::name));
    strcat(newCamera->field_1E_fileName, ".CAM");

    newCamera->field_14_cam_x = xpos;
    newCamera->field_16_cam_y = ypos;

    newCamera->field_30_flags &= ~1u;

    newCamera->field_1A_level = field_0_current_level;
    newCamera->field_18_path = field_2_current_path;

    // Calculate hash/resource ID of the camera
    newCamera->field_10_resId = 1 * (pCamName->name[7] - '0') + 10 * (pCamName->name[6] - '0') + 100 * (pCamName->name[4] - '0') + 1000 * (pCamName->name[3] - '0');

    newCamera->field_1C = field_4_current_camera;

    return newCamera;
}

#ifdef TETHYS_SATURN
// SATURN 485.ao.1: THE FG1 SOURCE GOES BACK TO THE HEAP ONCE THE FOREGROUND IS
// BUILT. FG1::ctor_4539C0 copies every piece into VDP1 VRAM (vram_alloc +
// IRenderer::Upload, a synchronous CPU copy: src/renderer_saturn.cxx Upload)
// and keeps no pointer into the source; its only other reader is the next
// Create_FG1s_4447D0 on the SAME camera (a respawn, a quicksave or HandStone
// return to the screen Abe stands on), and that one is served by streaming the
// chunk again (GoTo_Camera_445050, the bt817 block). Until now the source sat
// in the resource heap for the whole stay on a screen: 42,676 B on F1P01C03,
// up to 106,884 B (D1P04C08), measured over every .CAM of cd/data.
//   Field report behind it: "wz F1P01C03 34k", the screen under the Paramonia
// bell with Elum on it (docs/HW_RESULTS.md, 485.ao.1). This does not help the
// arrival itself (the sources are still resident while LoadingLoop runs, the
// FG1 objects cannot be built earlier without changing the order of the VRAM
// allocations); it gives the bytes back for everything that loads DURING the
// stay: Elum's mount and dismount banks, a chant's ZapLine, a mine.
//   Bit 2 (value 4) of field_30_flags says the array holds no FG1 source any
// more. Set even when none was found, so a reuse also gives a chunk the heap
// refused at arrival a second chance.
static void Tethys_ReleaseFg1Sources(Camera* pCamera)
{
    if (!pCamera)
    {
        return;
    }
    for (s32 i = 0; i < pCamera->field_0_array.Size(); i++)
    {
        u8** ppRes = pCamera->field_0_array.ItemAt(i);
        if (!ppRes || !*ppRes)
        {
            continue;
        }
        if (ResourceManager::Get_Header_455620(ppRes)->field_8_type == ResourceManager::Resource_FG1)
        {
            // Same pair as Camera::dtor_444700: one free, one removal, so the
            // dtor finds nothing left to free twice.
            ResourceManager::FreeResource_455550(ppRes);
            i = pCamera->field_0_array.RemoveAt(i);
        }
    }
    pCamera->field_30_flags |= 4;
}
#endif

void Map::Create_FG1s_4447D0()
{
    pScreenManager_4FF7C8->UnsetDirtyBits_FG1_406EF0();

    Camera* pCamera = field_34_camera_array[0];
    for (s32 i = 0; i < pCamera->field_0_array.Size(); i++)
    {
        u8** ppRes = pCamera->field_0_array.ItemAt(i);
        if (!ppRes)
        {
            break;
        }

        if (*ppRes)
        {
            ResourceManager::Header* pHeader = ResourceManager::Get_Header_455620(ppRes);
            if (pHeader->field_8_type == ResourceManager::Resource_FG1)
            {
                FG1* pFG1 = ao_new<FG1>();
                pFG1->ctor_4539C0(ppRes);
            }
        }
    }
}

// OG only allows for 30 paths, given the editor allows for the full 99 we have to use a bigger array in a non ABI breaking way
// Note that currently there is only ever 1 Map object instance thus this global workaround is OK for now.
struct Map_PathsArrayExtended final
{
    u8** field_0_pPathRecs[99];
};
static Map_PathsArrayExtended sPathsArrayExtended = {};

void Map::FreePathResourceBlocks()
{
    for (s32 i = 0; i < Path_Get_Num_Paths(field_0_current_level); ++i)
    {
        if (sPathsArrayExtended.field_0_pPathRecs[i])
        {
            ResourceManager::FreeResource_455550(sPathsArrayExtended.field_0_pPathRecs[i]);
            sPathsArrayExtended.field_0_pPathRecs[i] = nullptr;
        }

        if (i < ALIVE_COUNTOF(field_5C_path_res_array.field_0_pPathRecs))
        {
            if (field_5C_path_res_array.field_0_pPathRecs[i])
            {
                field_5C_path_res_array.field_0_pPathRecs[i] = nullptr;
            }
        }
    }
}

#ifdef TETHYS_SATURN
u8** Tethys_TakeLockedHigh(u32 type, u32 id); // SATURN 490.ao.2: ResourceManager.cpp
#endif

void Map::GetPathResourceBlockPtrs()
{
    // Get pointer to each PATH
    for (s32 i = 1; i < Path_Get_Num_Paths(field_A_level); ++i)
    {
#ifdef TETHYS_SATURN
        // SATURN 454.ao.1: THE PATHS ARE LOCKED. Loader_446590 keeps a raw
        // Path_TLV* across every factory call, the collision lines keep raw
        // pointers into the same block (Collisions::ctor_40CF30), and so do the
        // TLV walkers of this file; a factory whose allocation compacts the heap
        // (Reclaim_Memory_455660 moves every unlocked block) leaves them on the
        // old address. Written after 453.ao.2 died on hardware at the menu's
        // first camera on an odd TLV address (Loader returning into
        // GoTo_Camera_445050). That death turned out to be the cartridge's: the
        // boot's backup read damaged its RAM (Tethys 454.ao.2 fixed it), no move
        // was involved. The hazard stays real wherever the heap compacts, so the
        // lock stays: `pp` (row 12, without a cartridge) counts the compactions
        // it refuses. A locked block is never moved and still goes with its
        // last ref (FreeResource_Impl_4555B0 clears the flag), so the level
        // change frees it as before.
        // SATURN 490.ao.2: and it is locked at the TOP of the heap, not where
        // the file load left it (first-fit, right after Abe's banks, where it
        // cut the heap in two: ResourceManager.cpp, Tethys_TakeLockedHigh).
        sPathsArrayExtended.field_0_pPathRecs[i] = Tethys_TakeLockedHigh(ResourceManager::Resource_Path, i);
#else
        sPathsArrayExtended.field_0_pPathRecs[i] = ResourceManager::GetLoadedResource_4554F0(ResourceManager::Resource_Path, i, TRUE, FALSE);
#endif

        if (i < ALIVE_COUNTOF(field_5C_path_res_array.field_0_pPathRecs))
        {
            field_5C_path_res_array.field_0_pPathRecs[i] = sPathsArrayExtended.field_0_pPathRecs[i];
        }
    }
}

u8** Map::GetPathResourceBlockPtr(u32 pathId)
{
    if (pathId < ALIVE_COUNTOF(field_5C_path_res_array.field_0_pPathRecs))
    {
        return field_5C_path_res_array.field_0_pPathRecs[pathId];
    }
    return sPathsArrayExtended.field_0_pPathRecs[pathId];
}

void Map::ClearPathResourceBlocks()
{
    for (s32 i = 0; i < ALIVE_COUNTOF(field_5C_path_res_array.field_0_pPathRecs); i++)
    {
        field_5C_path_res_array.field_0_pPathRecs[i] = nullptr;
    }

    for (s32 i = 0; i < ALIVE_COUNTOF(sPathsArrayExtended.field_0_pPathRecs); i++)
    {
         sPathsArrayExtended.field_0_pPathRecs[i] = nullptr;
    }
}

void Map::GoTo_Camera_445050()
{
#ifdef TETHYS_SATURN
    Tethys_gBootPhase = 1;
    Tethys_FlipMark(1); // SATURN 446.ao.8: row 20 `b` ends here (the heap compaction)
    sTethysAskedEarly = nullptr; // SATURN 446.ao.11: never carried across a change
    // SATURN 420.ao.2: the effect is FINAL here and not yet consumed -- both
    // dispatch paths (ScreenChange_Common and Handle_PathTransition) reach this
    // function, and FlipEnd, which arms the ramp that draws the wipe, runs
    // inside it.  See the extern's note at the top of this file.
    // SATURN 421.ao.3: volet retire -- garde en commentaire, avec son extern.
    // Tethys_SetFlipEffect(static_cast<s32>(field_10_screenChangeEffect));
#endif
    s16 bShowLoadingIcon = FALSE;

    //dword_507CA4 = 0; // never read

    if (field_0_current_level != LevelIds::eMenu_0 && field_0_current_level != LevelIds::eCredits_10 && field_0_current_level == LevelIds::eNone)
    {
        bShowLoadingIcon = TRUE;
    }

    if (field_10_screenChangeEffect == CameraSwapEffects::eUnknown_11)
    {
        CameraSwapper* pFmvRet = FMV_Camera_Change_4458D0(nullptr, this, field_0_current_level);
        for (s32 i = 0; i < gBaseGameObject_list_9F2DF0->Size(); i++)
        {
            SYS_EventsPump_44FF90();

            BaseGameObject* pBaseGameObj = gBaseGameObject_list_9F2DF0->ItemAt(i);
            if (!pBaseGameObj)
            {
                break;
            }

            if (pBaseGameObj->field_6_flags.Get(BaseGameObject::eDead_Bit3) && pBaseGameObj->field_C_refCount == 0)
            {
                i = gBaseGameObject_list_9F2DF0->RemoveAt(i);
                pBaseGameObj->VDestructor(1);
                if (pBaseGameObj == pFmvRet)
                {
                    // FMV trans done
                    break;
                }
            }
            else if (pBaseGameObj->field_6_flags.Get(BaseGameObject::eUpdatable_Bit2))
            {
                if (!pBaseGameObj->field_6_flags.Get(BaseGameObject::eDead_Bit3) && (!sNumCamSwappers_507668 || pBaseGameObj->field_6_flags.Get(BaseGameObject::eUpdateDuringCamSwap_Bit10)))
                {
                    if (pBaseGameObj->field_8_update_delay > 0)
                    {
                        pBaseGameObj->field_8_update_delay--;
                    }
                    else
                    {
                        pBaseGameObj->VUpdate();
                    }
                }
            }
        }
    }

    // SATURN 420.ao.1: test the DESTINATION level, not the current one.
    // field_0_current_level is still the level we are LEAVING here -- it is
    // only assigned from field_A_level ~110 lines below (:2045) -- so "New
    // game" (MainMenu.cpp:2627, eRuptureFarms_1 requested while the menu is
    // still current) failed this guard and the loading icon was never armed on
    // the one load the tester actually watches. Reading the destination also
    // makes "never before the main menu" STRUCTURAL: at boot Init_443EE0 aims
    // at eMenu_0, which now excludes itself, where before it passed the test
    // (eNone != eMenu_0) and drew nothing only because Game.cpp loads the icon
    // resource AFTER this runs -- an accident of initialisation order, not a
    // guard.
    // ...but ONLY the boot's arrival at the menu must stay silent, not every
    // arrival: quitting a level back to the main menu (PauseMenu.cpp:740,
    // MainMenu.cpp:4138) tears the level down and re-opens S1.LVL, it showed the
    // icon before this change, and it is a trajectory the tester takes often.
    // Boot and quit-to-menu share a DESTINATION and differ only in origin, so
    // the origin is what separates them: Init_443EE0 leaves field_0_current_level
    // at eNone (:418), and nothing else ever arrives at the menu from eNone.
    //   448.ao.7: and none when an attract demo leaves the menu, AO's own rule
    // (it never showed the icon leaving the menu): the icon is an object, and
    // one more object in the list moves the order the recording's actors are
    // updated in.
    if (field_A_level != LevelIds::eCredits_10
        && !(field_A_level == LevelIds::eMenu_0 && field_0_current_level == LevelIds::eNone)
        && !(gAttract_507698 && field_0_current_level == LevelIds::eMenu_0))
    {
        if (field_A_level != field_0_current_level || (field_C_path != field_2_current_path && field_10_screenChangeEffect == CameraSwapEffects::ePlay1FMV_5))
        {
            Game_ShowLoadingIcon_445EB0();
        }
    }

    if (field_A_level != field_0_current_level || field_C_path != field_2_current_path)
    {
        field_28_cd_or_overlay_num = GetOverlayId();
    }

#ifdef TETHYS_SATURN
    // SATURN 449.ao.4: THE STICKY PINS ALSO GO AT A PATH CHANGE (Romain:
    // "ok, relache"). They used to live until the level changed, so a path with
    // no Slig carried the last path's Slig banks: 165-243 KB on E1 path 4, where
    // a Slog on Abe's heels then left no room for C01's foreground (the RES NULL
    // of 2026-10-14). Only the extra refs drop: a live Slig keeps its own, and
    // what nothing else holds goes back to the heap. The price, accepted: the
    // first Slig screen of each path stages its set again, about 1 s of CD.
    // Same release as the valves (ResourceManager.cpp), safe mid-flip for their
    // reason; the absent-name memo stays, it is per-LVL (bt1053).
    if (field_A_level == field_0_current_level && field_C_path != field_2_current_path)
    {
        extern void Tethys_ReleaseStickyResources();
        Tethys_ReleaseStickyResources();
    }
#endif

    if (field_A_level != field_0_current_level)
    {
        ResourceManager::LoadingLoop_41EAD0(bShowLoadingIcon);

#ifdef TETHYS_SATURN
        // SATURN: drop the sticky-resource permanent refs (ResourceManager
        // .cpp SATURN block) -- the next level must not inherit ~380 K of
        // this level's Slig set.
        extern void Tethys_ReleaseStickyResources();
        Tethys_ReleaseStickyResources();
        // SATURN (bt1053): and forget the absent-name memo, which is per-LVL.
        // This used to happen inside the call above, which was right for THIS
        // caller and wrong for its other one -- the wedge pressure release runs
        // mid-flip and wiping the memo there turns a survivable stall into a
        // "Res missing" fatal. See the note at the end of that function.
        extern void Tethys_ForgetAbsentResources();
        Tethys_ForgetAbsentResources();
        // SATURN (bt1061): and drop the .CAM cache, which is level-scoped for
        // two independent reasons -- record names are only unique WITHIN an
        // archive, and the archive's base sector moves. Neither would produce a
        // clean failure: a stale hit streams the wrong screen's background.
        // (Declared at namespace scope up top: a linkage-specification is not
        // legal at block scope, unlike the plain externs above it.)
        Tethys_CamCacheReset();
        // SATURN 442.ao.1: and give the menu pins' block back to the heap --
        // leaving the menu is the moment they stop meaning anything, and the
        // next level needs every byte (ResourceManager.cpp, the pins block).
        extern bool Tethys_MenuPinsRelease();
        Tethys_MenuPinsRelease();
        // SATURN 449.ao.6: a game left for the menu takes its restart seed with
        // it. The latch held for the whole boot, so a second New Game kept the
        // first game's last checkpoint in gSaveBuffer_505668 until its own first
        // ContinuePoint: a death there went back to the old game, and a SAVE
        // (which ships that buffer now, as AO's does) wrote it. A load claims the
        // latch again in LoadFromFile, on the menu, before this level change.
        if (field_A_level == LevelIds::eMenu_0)
        {
            extern u32 Tethys_gSaveBufferSeeded;
            Tethys_gSaveBufferSeeded = 0;
        }
#endif

        // Free all cameras
        for (s32 i = 0; i < ALIVE_COUNTOF(field_34_camera_array); i++)
        {
            if (field_34_camera_array[i])
            {
                field_34_camera_array[i]->dtor_444700();
                ao_delete_free_447540(field_34_camera_array[i]);
                field_34_camera_array[i] = nullptr;
            }
        }

        if (field_0_current_level != LevelIds::eNone)
        {
            // Close LVL archives
            sLvlArchive_4FFD60.Free_41BEB0();
            stru_507C90.Free_41BEB0();

            FreePathResourceBlocks();

            SND_Reset_476BA0();
            ResourceManager::Reclaim_Memory_455660(0);
        }

        ResourceManager::LoadingLoop_41EAD0(bShowLoadingIcon);

        // Open Path BND
        auto tmp = sOverlayTable_4C5AA8.records[Path_Get_OverlayIdx(field_A_level)].field_4_pos;
#ifdef TETHYS_SATURN
        // SATURN 455.ao.1: the false used to be ignored, and the null or garbage
        // directory then crashed somewhere unnamed. The CD seam recovers medium
        // faults itself now (src/cd_saturn.cxx), so false means this level's
        // archive is not on the disc: say which (Exoddus's R3 does the same).
        if (!sLvlArchive_4FFD60.OpenArchive(CdLvlName(field_A_level), tmp))
        {
            char_type msg[32] = "LVL missing ";
            const char_type* pName = CdLvlName(field_A_level);
            for (s32 i = 12; pName && *pName && i < 31; i++)
            {
                msg[i] = *pName++;
            }
            ALIVE_FATAL(msg);
        }
#else
        sLvlArchive_4FFD60.OpenArchive(CdLvlName(field_A_level), tmp);
#endif

        ResourceManager::LoadResourceFile_455270(Path_Get_BndName(field_A_level), nullptr);

        GetPathResourceBlockPtrs();

#ifdef TETHYS_SATURN
        Tethys_gBootPhase = 2;
#endif
        SND_Load_VABS_477040(Path_Get_MusicInfo(field_A_level), Path_Get_Reverb(field_A_level));

        // Struct is using AE format so pass address of seq table in the exe to avoid a crash
        //SND_Load_Seqs_477AB0(reinterpret_cast<OpenSeqHandleAE*>(0x4C9E70), rPathRoot.field_C_bsq_file_name);

        SND_Load_Seqs_477AB0(g_SeqTable_4C9E70, Path_Get_BsqFileName(field_A_level));
#ifdef TETHYS_SATURN
        Tethys_gBootPhase = 3;
#endif
        auto pBackgroundMusic = ao_new<BackgroundMusic>();
        pBackgroundMusic->ctor_476370(Path_Get_BackGroundMusicId(field_A_level));

        // TODO: Re-add function
        for (s32 i = 0; i < 236; i++)
        {
            sSwitchStates_505568.mData[i] = 0;
        }

        if (field_DC_free_all_anim_and_palts)
        {
            ResourceManager::Free_Resource_Of_Type_455810(ResourceManager::Resource_Animation);
            ResourceManager::Free_Resource_Of_Type_455810(ResourceManager::Resource_Palt);
            field_DC_free_all_anim_and_palts = FALSE;
        }
    }

    if (!field_C_path)
    {
        field_C_path = 1;
    }


    const auto old_current_path = field_2_current_path;
    const auto old_current_level = field_0_current_level;

    field_DA_bMapChanged = field_C_path != old_current_path || field_A_level != field_0_current_level;

    field_4_current_camera = field_E_camera;
    field_2_current_path = field_C_path;
    field_0_current_level = field_A_level;

    const PathBlyRec* pPathRecord = Path_Get_Bly_Record_434650(field_A_level, field_C_path);
    field_D4_pPathData = pPathRecord->field_4_pPathData;
    field_24_max_cams_x = (field_D4_pPathData->field_8_bTop - field_D4_pPathData->field_4_bLeft) / field_D4_pPathData->field_C_grid_width;
    field_26_max_cams_y = (field_D4_pPathData->field_A_bBottom - field_D4_pPathData->field_6_bRight) / field_D4_pPathData->field_E_grid_height;

    char_type camNameBuffer[20] = {};
    Path_Format_CameraName_4346B0(camNameBuffer, field_A_level, field_C_path, field_E_camera);

    const auto totalCams = field_26_max_cams_y * field_24_max_cams_x;

    s32 camIdx = 0;
    if (totalCams > 0)
    {
        auto ppPathRes = GetPathResourceBlockPtr(field_C_path);
        auto pName = reinterpret_cast<CameraName*>(&(*ppPathRes)[0]);
        for (camIdx = 0; camIdx < totalCams; camIdx++)
        {
            if (!strncmp(pName->name, camNameBuffer, sizeof(CameraName)))
            {
                break;
            }
            pName++;
        }
    }

    const auto camX_idx = static_cast<s16>(camIdx % field_24_max_cams_x);
    const auto camY_idx = static_cast<s16>(camIdx / field_24_max_cams_x);

    field_20_camX_idx = camX_idx;
    field_22_camY_idx = camY_idx;

    field_2C_camera_offset.field_0_x = FP_FromInteger(camX_idx * field_D4_pPathData->field_C_grid_width + 440);
    field_2C_camera_offset.field_4_y = FP_FromInteger(camY_idx * field_D4_pPathData->field_E_grid_height + 240);

#ifdef TETHYS_SATURN
    // SATURN 426.ao.4: THE WHOLE PATH'S BACKGROUNDS, IN ONE CD COMMAND, HERE.
    // Here and not later, because this is the last point before camera[0] is
    // created below -- so the screen we are arriving on is served from the span
    // like every other screen of the path, instead of being the one that still
    // pays for itself.
    //   The gate is the map change AO already computes for itself: a flip
    // WITHIN a path must not re-read what the span already holds, and it does
    // not, because field_DA_bMapChanged is false for it. Best-effort in every
    // direction -- no cartridge, an oversized path or a failed read all leave
    // the per-screen reader exactly as it was (see ResourceManager.cpp).
    if (field_DA_bMapChanged && totalCams > 0)
    {
        Tethys_CamPathPreload(&(*GetPathResourceBlockPtr(field_C_path))[0], totalCams);
    }
#endif

    if (old_current_path != field_2_current_path || old_current_level != field_0_current_level)
    {
        if (sCollisions_DArray_504C6C)
        {
            // OG FIX: Remove any pointers to the line objects that we are about to delete
            for (s32 i = 0; i < gBaseGameObject_list_9F2DF0->Size(); i++)
            {
                BaseGameObject* pObjIter = gBaseGameObject_list_9F2DF0->ItemAt(i);
                if (!pObjIter)
                {
                    break;
                }

                if (pObjIter->field_4_typeId == Types::eScrab_77)
                {
                    auto pScrab = static_cast<BaseAliveGameObject*>(pObjIter);
                    if (pScrab->field_B0_path_number != field_2_current_path || pScrab->field_B2_lvl_number != field_0_current_level)
                    {
                        ALIVE_FATAL("Scrab(s) leaked!");
                    }
                }

                if (pObjIter->field_6_flags.Get(BaseGameObject::eIsBaseAliveGameObject_Bit6))
                {
                    auto pBaseAliveGameObj = static_cast<BaseAliveGameObject*>(pObjIter);
                    pBaseAliveGameObj->field_F4_pLine = nullptr;
                }
            }

            if (ObjListPlatforms_50766C->Size() > 0)
            {
                LOG_ERROR(ObjListPlatforms_50766C->Size() << " Platforms have been leaked!");
                ALIVE_FATAL("Platforms leaked!");
            }


            sCollisions_DArray_504C6C->dtor_40CFB0();
            ao_delete_free_447540(sCollisions_DArray_504C6C);
        }

        sCollisions_DArray_504C6C = ao_new<Collisions>();
        sCollisions_DArray_504C6C->ctor_40CF30(pPathRecord->field_8_pCollisionData, *GetPathResourceBlockPtr(field_2_current_path));
    }

    if (field_E0_save_data)
    {
        RestoreBlyData_446A90(field_E0_save_data);
        field_E0_save_data = nullptr;
    }

    // Copy camera array and blank out the source
    for (s32 i = 0; i < ALIVE_COUNTOF(field_34_camera_array); i++)
    {
        field_48_stru_5[i] = field_34_camera_array[i];
        field_34_camera_array[i] = nullptr;
    }

#ifdef TETHYS_SATURN
    Tethys_gBootPhase = 4;
#endif
    field_34_camera_array[0] = Create_Camera_445BE0(field_20_camX_idx, field_22_camY_idx, 1);
#ifdef TETHYS_SATURN
    // SATURN: neighbor cells are NOT precached until the P5 async CD layer.
    // Measured at S4: the 3-cell window + Abe's 13 resident banks demand
    // ~822 K against the 819 200 B heap (us 815 996 with ABEBSIC.BAN still
    // pending = state-0 allocation wedge). Screen flips load the new cell
    // synchronously inside GoTo_Camera (NO loading icon arms on flips --
    // bShowLoadingIcon is boot-only, see :1700 -- the screen freezes on the
    // last drawn frame; S7 measures that stall on overlay row 8). Null
    // neighbor slots are an already-supported state: Create_Camera_445BE0
    // returns nullptr for any cell without a camera name (e.g. (0,0) at
    // R1P15C01) and every consumer tolerates it (Load_Path_Items below is
    // called on these very returns). Edge-flip DETECTION consults the
    // CameraName grid instead of these objects (Tethys_GridHasCamera).
    field_34_camera_array[3] = nullptr;
    field_34_camera_array[4] = nullptr;
    field_34_camera_array[1] = nullptr;
    field_34_camera_array[2] = nullptr;
#else
    field_34_camera_array[3] = Create_Camera_445BE0(field_20_camX_idx - 1, field_22_camY_idx, 0);
    field_34_camera_array[4] = Create_Camera_445BE0(field_20_camX_idx + 1, field_22_camY_idx, 0);
    field_34_camera_array[1] = Create_Camera_445BE0(field_20_camX_idx, field_22_camY_idx - 1, 0);
    field_34_camera_array[2] = Create_Camera_445BE0(field_20_camX_idx, field_22_camY_idx + 1, 0);
#endif

    // Free resources for each camera
    for (s32 i = 0; i < ALIVE_COUNTOF(field_48_stru_5); i++)
    {
        if (field_48_stru_5[i])
        {
            ResourceManager::Free_Resources_For_Camera_447170(field_48_stru_5[i]);
        }
    }

    ResourceManager::LoadingLoop_41EAD0(bShowLoadingIcon);

#ifdef TETHYS_SATURN
    // SATURN 446.ao.11 -- ASK FOR WHAT THE NEW SCREEN NEEDS BEFORE THE OLD ONE
    // LETS GO (Romain's design, 2026-10-11). Row 23 of 446.ao.10 caught every
    // change re-reading 16-112 KB it had just freed: LCDFONT.FNT on 7 changes
    // of 9, ABEHOIST.BAN on 4, all 8 records of the return to c4. AO kept FIVE
    // cameras (this one and its four neighbours), so the camera Abe walked off
    // was reused as a neighbour and its references survived. This port builds
    // only the current one (memory), so the old camera is destroyed just below,
    // releasing everything it held, BEFORE Load_Path_Items asked for the new
    // screen's resources, which then came back from the record cache or the CD.
    // Asking first reads nothing: the request pass walks the path's TLVs, which
    // are in memory, and only QUEUES what is missing. A resource both screens
    // use gains the new camera's reference before the old camera drops its own,
    // so only what the new screen does not need is freed, and the queue holds
    // only what is really absent. The queued files still load in LoadingLoop
    // after the stream, i.e. after the frees, so the heap peak does not grow.
    // A respawn reuses its camera (flag 1 set): nothing to ask, as before.
    {
        Camera* pNew = field_34_camera_array[0];
        if (pNew && !(pNew->field_30_flags & 1))
        {
            sCameraBeingLoaded_507C98 = pNew;
            Loader_446590(pNew->field_14_cam_x, pNew->field_16_cam_y, LoadMode::LoadResourceFromList_1, TlvTypes::None_m1);
            sCameraBeingLoaded_507C98 = nullptr;
            sTethysAskedEarly = pNew;
        }
    }
#endif
    // Free each camera itself
    for (s32 i = 0; i < ALIVE_COUNTOF(field_48_stru_5); i++)
    {
        if (field_48_stru_5[i])
        {
            field_48_stru_5[i]->dtor_444700();
            ao_delete_free_447540(field_48_stru_5[i]);
            field_48_stru_5[i] = nullptr;
        }
    }

#ifdef TETHYS_SATURN
    Tethys_gBootPhase = 5;
    // bt1046's lh mark stood here and has ANSWERED: 280 ms of a 1443 ms camera
    // flip, with the .CAM stream 557 and the tail 606. The CPU is spread, there
    // is no head hotspot, and Reclaim_Memory -- which five of six source readers
    // nominated -- is bounded by that 280 because it is the whole phase. The
    // answer that mattered came from the column beside it: lc 1030 of 1443.
    // THE SCREEN CHANGE IS 71% CD, so lh's column goes to splitting lc.

    // SATURN 368.ao.3 -- THE FMV HOIST IS GONE, and it is the decode-address
    // change that made removing it possible rather than a retreat.
    //
    // 360.ao.4 moved the ePlay1FMV_5 movie to THIS point -- the emptiest the
    // heap ever is on a transition -- because the tail call runs with the whole
    // new path resident and the borrow did not fit: 780,748 used of 937,288, so
    // 156,540 free against a 293,344 B ask.  That was a real measurement and it
    // is still true.  What changed is the ASK.  With LIBCPK decoding straight
    // into the NBG1 bitmap (368.ao.2 b) the borrow is ring + work only:
    // 139,728 B against those same 156,540, with 16,812 to spare.  The film
    // fits WHERE THE ENGINE ALWAYS PUT IT, so the hoist buys nothing.
    //
    // And it cost plenty.  Twice, in the field, it froze the game coming out of
    // BEGIN -- once as a single monotonic sweep that could never reap the
    // swapper, and once more after a fix of mine that was supposed to reap it.
    // Two wrong diagnoses on the same twelve lines is the signal to stop
    // patching and delete: this branch was re-implementing, badly, a pump the
    // ordinary game loop already does correctly on every other transition.
    // The tail below now runs unconditionally again, exactly as upstream.
#endif
    Load_Path_Items_445DA0(field_34_camera_array[0], LoadMode::ConstructObject_0);
#ifdef TETHYS_SATURN
    // SATURN (bt817): same-screen death->respawn reuses the resident camera[0]
    // (Create_Camera_445BE0:1642-1646 keeps field_30_flags bit0 set AND ORs bit1
    // as the Motion_61_Respawn marker), so Load_Path_Items above skipped
    // Tethys_StreamCamFile and the VDP2 NBG1 background was never re-driven after
    // the death sequence -> fully black screen (bit1 is the OG "camera resident,
    // don't reload bg" hint -- correct on PSX where VRAM persists, a bug here
    // where our VDP2 upload is a separate stage gated on bit0). Re-drive the
    // background Bits ONLY (no field_0_array re-push -> no dtor double-free).
    // 478.ao.4: bit1 is now set on EVERY reuse of the current camera
    // (Create_Camera_445BE0: a respawn, a quicksave or HandStone return to the
    // same screen; it was the respawn alone, which left START + Z's sprites
    // blanked for good). Boot and screen flips still build a fresh camera (bit0
    // cleared, bit1 never set) and never enter here.
    // 485.ao.1: "Bits ONLY" holds for the Anim chunks. The FG1 sources of a
    // reused camera were handed back to the heap after its FG1 objects were
    // built (Tethys_ReleaseFg1Sources, bit value 4), and those objects died at
    // VScreenChanged, so the same stream fabricates the FG1 chunks again for
    // the Create_FG1s_4447D0 below. They follow Bits in the record, which is
    // read in one CD command either way.
    if (field_34_camera_array[0] && (field_34_camera_array[0]->field_30_flags & 2))
    {
        ResourceManager::Tethys_StreamCamFile(
            field_34_camera_array[0], true,
            (field_34_camera_array[0]->field_30_flags & 4) != 0);
        field_34_camera_array[0]->field_30_flags &= ~2; // consume the respawn marker
    }
#endif
    // bt1044's T0 stamp stood here and it was WRONG -- see the gap banner at the
    // top of this file. lo now starts in FlipEnd, so the LoadResourceFromList_1
    // TLV pass that runs inside the call above is inside lo instead of nowhere.
#ifdef TETHYS_SATURN
    // SATURN 426.ao.2: q0 IS STAMPED FROM lo'S OWN T0, and that is the whole fix.
    // 425.ao.10 opened it at the top of GoTo_Camera, which made it STRADDLE the
    // boundary: FlipEnd fires from Tethys_StreamCamFile INSIDE the call above, so
    // q0 held the .CAM stream (already reported as lf) plus the TLV pass. Eight
    // hardware captures priced the straddle exactly -- q1+q2+q3+q4 came to within
    // 12-42 ms of lo on every one, and q0 read 382-633. Measured from
    // gFlipPostRaw0 it is the 12-42 ms that genuinely belongs to lo, and the sum
    // of the four phases IS lo, to within the three re-stamps below.
    Tethys_gFlipQ[0] = (Tethys_RawTicks() - Tethys_gFlipPostRaw0) / 208u;
    u32 qT = Tethys_RawTicks();
#endif
    ResourceManager::LoadingLoop_41EAD0(bShowLoadingIcon);
#ifdef TETHYS_SATURN
    Tethys_gFlipQ[1] = (Tethys_RawTicks() - qT) / 208u;
    qT = Tethys_RawTicks();
    Tethys_gBootPhase = 6;
#endif
    Load_Path_Items_445DA0(field_34_camera_array[3], LoadMode::ConstructObject_0);
    Load_Path_Items_445DA0(field_34_camera_array[4], LoadMode::ConstructObject_0);
    Load_Path_Items_445DA0(field_34_camera_array[1], LoadMode::ConstructObject_0);
    Load_Path_Items_445DA0(field_34_camera_array[2], LoadMode::ConstructObject_0);

    if (!pScreenManager_4FF7C8)
    {
        pScreenManager_4FF7C8 = ao_new<ScreenManager>();
        pScreenManager_4FF7C8->ctor_406830(field_34_camera_array[0]->field_C_ppBits, &field_2C_camera_offset);
    }

#ifdef TETHYS_SATURN
    Tethys_gBootPhase = 7;
#endif
    Loader_446590(field_20_camX_idx, field_22_camY_idx, LoadMode::ConstructObject_0, TlvTypes::None_m1); // none = load all
#ifdef TETHYS_SATURN
    // 425.ao.10: q2 carries the ScreenManager construction above it as well, which
    // is a once-per-session allocation and never fires on an ordinary flip.
    // 426.ao.2: and the four null neighbour calls, which cost nothing.
    Tethys_gFlipQ[2] = (Tethys_RawTicks() - qT) / 208u;
    qT = Tethys_RawTicks();
    Tethys_gBootPhase = 8;
#endif

    if (old_current_path != field_2_current_path || old_current_level != field_0_current_level)
    {
        if (sActiveHero_507678 && field_2_current_path == sActiveHero_507678->field_B0_path_number)
        {
            sActiveHero_507678->VCheckCollisionLineStillValid(10);
        }

        if (gElum_507680 && sControlledCharacter_50767C != gElum_507680 && field_2_current_path == gElum_507680->field_B0_path_number)
        {
            gElum_507680->VCheckCollisionLineStillValid(10);
        }
    }

    Create_FG1s_4447D0();

#ifdef TETHYS_SATURN
    Tethys_ReleaseFg1Sources(field_34_camera_array[0]); // 485.ao.1, see its banner
    // 425.ao.10: q3 closes on the same statement lo does, so q0+q1+q2+q3 is lo to
    // within the three re-stamps -- a gap of more than a few ms between the sum
    // and lo is a phase running somewhere this partition does not look. 426.ao.2
    // made that invariant TRUE by anchoring q0 to lo's T0; before it, the sum was
    // short by the whole .CAM stream and the banner blamed the wrong phase.
    Tethys_gFlipQ[3] = (Tethys_RawTicks() - qT) / 208u;
    // SATURN (bt1044): T1 of `lo`. Closed after Create_FG1s and BEFORE the FMV /
    // eUnknown_11 branches below, which are rare, unrelated to the ordinary
    // screen change, and would make the number mean two different things
    // depending on the screen. One division per flip, like the others (bt1021).
    Tethys_gFlipPostMs = (Tethys_RawTicks() - Tethys_gFlipPostRaw0) / 208u;
    // bt1046: and lc closes HERE too, so it covers the whole flip's CD instead
    // of the .CAM half only. The tail's CD -- the resource TLV pass, LoadingLoop's
    // drain, four more cameras -- was entirely invisible, and it is the biggest
    // named term in lo. Free: the accumulator was already zeroed at T0.
    Tethys_gFlipCdMs = Tethys_gCdRawAccum / 208u;
    // SATURN: bt1126 -- ls retired with its answer (seek travel is free).
    Tethys_gFlipKb = Tethys_gCdBytes >> 10;
    Tethys_gFlipReads = Tethys_gCdReads; // bt1069: nr, same window as lk
    // bt1051: kc RETIRED, verdict in place -- lk minus kc read 104, 106 and
    // 108 KB across three hardware screens (kc itself 92, 92, 154), so the
    // non-.CAM traffic is ~105 KB on EVERY flip and near-constant. Its text
    // pays for this build's four CPU reductions under the pre-flight floor.
    // bt1045 latched `la` here and bt1046 RETIRES IT, verdict first: widened to
    // the whole flip it read 14 ms with the row-skip OFF and 3 ms ON, against a
    // 2342 ms screen change. 0.6%. vram_alloc is not load time.
#endif

    if (field_10_screenChangeEffect == CameraSwapEffects::ePlay1FMV_5)
    {
        FMV_Camera_Change_4458D0(field_34_camera_array[0]->field_C_ppBits, this, field_A_level);
    }

    if (field_10_screenChangeEffect == CameraSwapEffects::eUnknown_11)
    {
        pScreenManager_4FF7C8->DecompressCameraToVRam_407110(reinterpret_cast<u16**>(field_34_camera_array[0]->field_C_ppBits));
        pScreenManager_4FF7C8->InvalidateRect_406CC0(0, 0, 640, 240);
        pScreenManager_4FF7C8->MoveImage_406C40();
        pScreenManager_4FF7C8->field_36_flags = (pScreenManager_4FF7C8->field_36_flags & ~1) ^ 1;
    }

    if (field_10_screenChangeEffect != CameraSwapEffects::ePlay1FMV_5 && field_10_screenChangeEffect != CameraSwapEffects::eUnknown_11)
    {
        if (field_1E_door)
        {
            Path_Door* pTlvIter = static_cast<Path_Door*>(TLV_First_Of_Type_In_Camera_4464A0(TlvTypes::Door_6, 0));
            while (pTlvIter->field_20_door_number != sActiveHero_507678->field_196_door_id)
            {
                pTlvIter = static_cast<Path_Door*>(Path_TLV::TLV_Next_Of_Type_446500(pTlvIter, TlvTypes::Door_6));
            }

            const auto pCamPos = pScreenManager_4FF7C8->field_10_pCamPos;
            const auto xpos = pScreenManager_4FF7C8->field_14_xpos + ((pTlvIter->field_10_top_left.field_0_x + pTlvIter->field_14_bottom_right.field_0_x) / 2) - FP_GetExponent(pCamPos->field_0_x);
            const auto ypos = pScreenManager_4FF7C8->field_16_ypos + pTlvIter->field_10_top_left.field_2_y - FP_GetExponent(pCamPos->field_4_y);
            auto pCameraSwapperMem = ao_new<CameraSwapper>();
            pCameraSwapperMem->ctor_48C7A0(
                field_34_camera_array[0]->field_C_ppBits,
                field_10_screenChangeEffect,
                static_cast<s16>(xpos),
                static_cast<s16>(ypos));
        }
        else
        {
            auto pCameraSwapper = ao_new<CameraSwapper>();
            pCameraSwapper->ctor_48C7A0(field_34_camera_array[0]->field_C_ppBits, field_10_screenChangeEffect, 184, 120);
        }
    }
    bHideLoadingIcon_5076A0 = 0;
    loading_ticks_5076A4 = 0;
}

#ifdef TETHYS_SATURN
// SATURN 454.ao.1: a TLV offset Loader may dereference: 4-aligned (the walk reads
// field_8 as a long) and wholly inside the object block, which the converter
// fills exactly up to the index table (tools/converter/path.py walk_tlvs_be).
// All 14 levels of the FR disc hold to it, so this refuses only a walk gone
// wrong, counted (`tg`, row 12) instead of the address error of 453.ao.2.
static bool Tethys_TlvOffsetOk(const PathData* pPathData, s32 tlvOffset)
{
    return tlvOffset >= 0 && !(tlvOffset & 3)
        && pPathData->field_14_object_offset + tlvOffset + static_cast<s32>(sizeof(Path_TLV))
               <= pPathData->field_18_object_index_table_offset;
}
#endif

void Map::Loader_446590(s16 camX, s16 camY, LoadMode loadMode, TlvTypes typeToLoad)
{
    // Get a pointer to the array of index table offsets
    u8* pPathRes = *GetPathResourceBlockPtr(field_2_current_path);
    const s32* indexTable = reinterpret_cast<const s32*>(pPathRes + field_D4_pPathData->field_18_object_index_table_offset);

    // Calculate the index of the offset we want for the given camera at x/y
    s32 objectTableIdx = indexTable[camX + (camY * field_24_max_cams_x)];
    if (objectTableIdx == -1 || objectTableIdx >= 0x100000)
    {
        // -1 means there are no objects for the given camera
        return;
    }
#ifdef TETHYS_SATURN
    if (!Tethys_TlvOffsetOk(field_D4_pPathData, objectTableIdx))
    {
        Tethys_gTlvGuard++;
        return;
    }
#endif

    u8* ptr = pPathRes + objectTableIdx + field_D4_pPathData->field_14_object_offset;
    Path_TLV* pPathTLV = reinterpret_cast<Path_TLV*>(ptr);
    pPathTLV->RangeCheck();

    if (static_cast<s32>(pPathTLV->field_4_type.mType) <= 0x100000 && pPathTLV->field_2_length <= 0x2000u && pPathTLV->field_8 <= 0x1000000)
    {
        while (1)
        {
            if (typeToLoad == TlvTypes::None_m1 || typeToLoad == pPathTLV->field_4_type.mType)
            {
                if (loadMode != LoadMode::ConstructObject_0 || !(pPathTLV->field_0_flags.Get(TLV_Flags::eBit1_Created) || pPathTLV->field_0_flags.Get(TLV_Flags::eBit2_Destroyed)))
                {
                    TlvItemInfoUnion data;
                    data.parts.tlvOffset = static_cast<u16>(objectTableIdx);
                    data.parts.levelId = static_cast<u8>(field_0_current_level);
                    data.parts.pathId = static_cast<u8>(field_2_current_path);

#ifdef TETHYS_SATURN
                    Tethys_gLastTlvType = static_cast<s32>(pPathTLV->field_4_type.mType);
#endif
                    // Call the factory to construct the item
                    field_D4_pPathData->field_1C_object_funcs->object_funcs[static_cast<s16>(pPathTLV->field_4_type.mType)](pPathTLV, this, data, loadMode); // SATURN: field_1C is a pointer now

                    if (loadMode == LoadMode::ConstructObject_0)
                    {
                        pPathTLV->field_0_flags.Set(TLV_Flags::eBit1_Created);
                        pPathTLV->field_0_flags.Set(TLV_Flags::eBit2_Destroyed);
                    }
                }
            }

            // End of TLV list for current camera
            if (pPathTLV->field_0_flags.Get(TLV_Flags::eBit3_End_TLV_List))
            {
                break;
            }

            objectTableIdx += pPathTLV->field_2_length;
#ifdef TETHYS_SATURN
            if (!Tethys_TlvOffsetOk(field_D4_pPathData, objectTableIdx))
            {
                Tethys_gTlvGuard++;
                break;
            }
#endif
            pPathTLV = Path_TLV::Next_446460(pPathTLV);
            pPathTLV->RangeCheck();
        }
    }
}

EXPORT void Map::TLV_Reset_446870(u32 tlvOffset_levelId_PathId, s16 hiFlags, s8 bSetCreated, s8 bSetDestroyed)
{
    TlvItemInfoUnion data;
    data.all = tlvOffset_levelId_PathId;

    if (data.parts.levelId == static_cast<s32>(field_0_current_level))
    {
        const auto pBlyRec = Path_Get_Bly_Record_434650(static_cast<LevelIds>(data.parts.levelId), data.parts.pathId);

        Path_TLV* pTlv = reinterpret_cast<Path_TLV*>(*GetPathResourceBlockPtr(data.parts.pathId) + pBlyRec->field_4_pPathData->field_14_object_offset + data.parts.tlvOffset);

        if (bSetDestroyed & 1)
        {
            pTlv->field_0_flags.Set(TLV_Flags::eBit2_Destroyed);
        }
        else
        {
            pTlv->field_0_flags.Clear(TLV_Flags::eBit2_Destroyed);
        }

        if (bSetCreated & 1)
        {
            pTlv->field_0_flags.Set(TLV_Flags::eBit1_Created);
        }
        else
        {
            pTlv->field_0_flags.Clear(TLV_Flags::eBit1_Created);
        }

        if (hiFlags != -1)
        {
            // Seems to be a blob per TLV specific bits
            pTlv->field_1_unknown = static_cast<u8>(hiFlags);
        }
    }
}


CameraSwapper* CC Map::FMV_Camera_Change_4458D0(u8** ppBits, Map* pMap, LevelIds levelId)
{
    // This is required to make the movies work when abe completes scrabania and paramonia.
    // u16 41617 -> s16 -23919 -> u16 41617
    // TODO: should probably use the s32 type for every function parameter with a fmv base id
    u16 fmvBaseId = pMap->field_12_fmv_base_id;

    if (fmvBaseId > 10000u)
    {
        FmvInfo* pFmvRec1 = Path_Get_FMV_Record_434680(levelId, fmvBaseId / 10000);
        FmvInfo* pFmvRec2 = Path_Get_FMV_Record_434680(levelId, fmvBaseId / 100 % 100);
        FmvInfo* pFmvRec3 = Path_Get_FMV_Record_434680(levelId, fmvBaseId % 100);

        if (pFmvRec1->field_8_stop_music || pFmvRec2->field_8_stop_music || pFmvRec3->field_8_stop_music)
        {
            BackgroundMusic::Stop_476290();
            MusicController::EnableMusic_443900(0);
        }

        u32 pos1 = 0;
        u32 pos2 = 0;
        u32 pos3 = 0;
        Get_fmvs_sectors_44FEB0(
            pFmvRec1->field_0_pName,
            pFmvRec2->field_0_pName,
            pFmvRec3->field_0_pName,
            &pos1,
            &pos2,
            &pos3);

        auto pCameraSwapper = ao_new<CameraSwapper>();
        return pCameraSwapper->ctor_48C6B0(
            ppBits,
            pos1,
            pFmvRec1->field_4_id,
            pos2,
            pFmvRec2->field_4_id,
            pos3,
            pFmvRec3->field_4_id,

            static_cast<s8>(pFmvRec1->field_6),
            pFmvRec1->field_A,
            pFmvRec1->field_C_volume,

            pFmvRec2->field_6,
            pFmvRec2->field_A,
            pFmvRec2->field_C_volume,

            pFmvRec3->field_6,
            pFmvRec3->field_A,
            pFmvRec3->field_C_volume);
    }
    else if (fmvBaseId > 100u)
    {
        // Double FMV
        FmvInfo* pFmvRec1 = Path_Get_FMV_Record_434680(levelId, fmvBaseId / 100);
        FmvInfo* pFmvRec2 = Path_Get_FMV_Record_434680(levelId, fmvBaseId % 100);
        if (pFmvRec1->field_8_stop_music || pFmvRec2->field_8_stop_music)
        {
            BackgroundMusic::Stop_476290();
            MusicController::EnableMusic_443900(0);
        }

        u32 cdPos1 = 0;
        u32 cdPos2 = 0;
        Get_fmvs_sectors_44FEB0(pFmvRec1->field_0_pName, pFmvRec2->field_0_pName, 0, &cdPos1, &cdPos2, 0);

        auto pCameraSwapperMem = ao_new<CameraSwapper>();
        return pCameraSwapperMem->ctor_48C5E0(
            ppBits,
            cdPos1,
            pFmvRec1->field_4_id,
            cdPos2,
            pFmvRec2->field_4_id,

            static_cast<s8>(pFmvRec1->field_6),
            pFmvRec1->field_A,
            pFmvRec1->field_C_volume,

            pFmvRec2->field_6,
            pFmvRec2->field_A,
            pFmvRec2->field_C_volume);
    }
    else // < 100
    {
        // Single FMV
        FmvInfo* pFmvRecord = Path_Get_FMV_Record_434680(levelId, fmvBaseId);
        if (pFmvRecord->field_8_stop_music)
        {
            BackgroundMusic::Stop_476290();
            MusicController::EnableMusic_443900(0);
        }

        u32 cdPos = 0;
        Get_fmvs_sectors_44FEB0(pFmvRecord->field_0_pName, 0, 0, &cdPos, 0, 0);
        auto pCameraSwapperMem = ao_new<CameraSwapper>();
        return pCameraSwapperMem->ctor_48C540(
            ppBits,
            cdPos,
            pFmvRecord->field_4_id,
            static_cast<s8>(pFmvRecord->field_6),
            pFmvRecord->field_A,
            pFmvRecord->field_C_volume);
    }
}

void Map::GetCurrentCamCoords_444890(PSX_Point* pPoint)
{
    pPoint->field_0_x = field_D4_pPathData->field_C_grid_width * field_20_camX_idx;
    pPoint->field_2_y = field_D4_pPathData->field_E_grid_height * field_22_camY_idx;
}

void Map::Get_map_size_444870(PSX_Point* pPoint)
{
    pPoint->field_0_x = field_D4_pPathData->field_8_bTop;
    pPoint->field_2_y = field_D4_pPathData->field_A_bBottom;
}

Path_TLV* CCSTD Path_TLV::Next_446460(Path_TLV* pTlv)
{
    return Next(pTlv);
}

EXPORT Path_TLV* CCSTD Path_TLV::TLV_Next_Of_Type_446500(Path_TLV* pTlv, TlvTypes type)
{
    pTlv->RangeCheck();

    pTlv = Path_TLV::Next_446460(pTlv);
    pTlv->RangeCheck();
    if (!pTlv)
    {
        return nullptr;
    }

    while (pTlv->field_4_type.mType != type)
    {
        pTlv = Path_TLV::Next_446460(pTlv);
        pTlv->RangeCheck();
        if (!pTlv)
        {
            return nullptr;
        }
    }

    return pTlv;
}

} // namespace AO
