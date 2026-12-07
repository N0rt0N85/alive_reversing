#include "stdafx_ao.h"
#include "ResourceManager.hpp"
#include "Function.hpp"
#include "Particle.hpp"
#include "stdlib.hpp"
#include "PsxDisplay.hpp"
#include "Psx.hpp"
#include "PsxRender.hpp"
#include "ScreenManager.hpp"
#include "Game.hpp"
#include "LvlArchive.hpp"
#include "Map.hpp"
#include "Sys.hpp"
#include "GameAutoPlayer.hpp"

namespace AO {

ALIVE_VAR(1, 0x5009E0, DynamicArrayT<ResourceManager::ResourceManager_FileRecord>*, ObjList_5009E0, nullptr);

ALIVE_VAR(1, 0x9F0E48, u32, sManagedMemoryUsedSize_9F0E48, 0);
ALIVE_VAR(1, 0x9F0E4C, u32, sPeakedManagedMemUsage_9F0E4C, 0);

ALIVE_VAR(1, 0x5076A0, s16, bHideLoadingIcon_5076A0, 0);
ALIVE_VAR(1, 0x5076A4, s32, loading_ticks_5076A4, 0);
ALIVE_VAR(1, 0x9F0E38, s16, sResources_Pending_Loading_9F0E38, 0);
ALIVE_VAR(1, 0x9F0E50, s16, sAllocationFailed_9F0E50, 0);



ALIVE_VAR(1, 0x50EE2C, ResourceManager::ResourceHeapItem*, sFirstLinkedListItem_50EE2C, nullptr);
ALIVE_VAR(1, 0x50EE28, ResourceManager::ResourceHeapItem*, sSecondLinkedListItem_50EE28, nullptr);

#ifdef TETHYS_SATURN
// SATURN: the 5.12 MB static heap does not even link on Saturn (HWRAM = 1 MB).
// The shrunk heap lives in LWRAM; the platform layer (src/main.cxx) allocates
// it and binds it through Tethys_BindResourceHeap() before Init_454DA0 runs.
// Sizing: R1P15C01's REAL resident set measured at S4 is 817,980 B with the
// FG1 CHNK block still unallocated -- 819200 left 1.2 KB of margin and the
// FG1 ctor's unchecked Allocate_New_Locked_Resource returned null (wild
// writes through *nullptr). The VAG/entry sound tables moved out of LWRAM
// (main.cxx: VDP1 VRAM tail until the S9 SCSP move) to fund this growth.
// S5: +20 KB more, funded by the CLUT mirror's move to the same tail --
// the S4 construct peak (1,002,460) came within 1,060 B of the previous
// 1,003,520 cap and the LCDScreen FntP alloc died exactly there.
// NOT higher: the heap is ONE LWRAM TLSF malloc and TLSF's good-fit search
// rounds the request up by its size-class granularity (16 KB in the
// 512K..1M band) -- 1,036,288 rounded crosses into the 2^20 class, which
// no block in a 1 MB pool can satisfy ("LWRAM alloc: resource heap" boot
// fatal with 1,045,380 B reported free). 1,024,000 + 16,383 stays inside
// the top fl19 class and matches the pool's ~1,045 K block.
u32 kResHeapSize = 1024000; // SATURN: runtime now (cart mode raises it)
u8* sResourceHeap_50EE38 = nullptr;

void Tethys_BindResourceHeap(u8* pHeap)
{
    sResourceHeap_50EE38 = pHeap;
}

u32 Tethys_ResHeapSize()
{
    return kResHeapSize;
}

// SATURN cart mode (S8): when a RAM cartridge is present the whole resource
// heap relocates into it (main.cxx BindLowWorkRamBlocks) and grows past the
// LWRAM/TLSF good-fit ceiling of 1,036,288 (a raw cart pointer bypasses TLSF).
// MUST be called before Tethys_BindResourceHeap + Init_454DA0. Every internal
// reader of kResHeapSize (Init extent, the Move_Resources out-of-heap sentinel,
// Reclaim, the diagnostics) tracks the new value automatically -- the name is
// unchanged -- so a stale-small size (false "out of heap") cannot happen.
void Tethys_SetResHeapSize(u32 n)
{
    kResHeapSize = n;
}
#else
const u32 kResHeapSize = 5120000;
ALIVE_ARY(1, 0x50EE38, u8, kResHeapSize, sResourceHeap_50EE38, {}); // Huge 5.4 MB static resource buffer
#endif

const u32 kLinkedListArraySize = 375;
ALIVE_ARY(1, 0x50E270, ResourceManager::ResourceHeapItem, kLinkedListArraySize, sResourceLinkedList_50E270, {});

ALIVE_VAR(1, 0x50EE30, u8*, spResourceHeapStart_50EE30, nullptr);
ALIVE_VAR(1, 0x9F0E3C, u8*, spResourceHeapEnd_9F0E3C, nullptr);

// TODO: move to correct location
EXPORT void CC Odd_Sleep_48DD90(u32 /*dwMilliseconds*/)
{
    NOT_IMPLEMENTED();
}

ALIVE_VAR(1, 0x507714, s32, gFilesPending_507714, 0);
ALIVE_VAR(1, 0x50768C, s16, bLoadingAFile_50768C, 0);

#ifdef TETHYS_SATURN
// SATURN: LoadingFile state-0 allocation retry counter (wedge detector --
// see the fatal in VUpdate_41E900).
static u32 Tethys_gState0Retries = 0;
// SATURN 455.ao.1: state-2 reads that came back 0 for the file in hand. The CD
// seam recovers medium faults itself, so these are structural and never heal.
static u32 Tethys_gReadFails = 0;

// SATURN sticky resources (S7): the flip protocol frees the old camera's
// refs BEFORE the new camera queues its list, so shared heavyweights -- the
// walking-Slig set, ~380 K across SLIG.BND + SLIGZ.BND + 7 SLG*.BAN --
// are freed and re-read whole on EVERY flip between Slig screens. The
// re-read's whole-file staging (SLIG.BND alone = 82 sectors = 167,936 B
// contiguous ON TOP of the new camera's set) is what wedged C02->C03 with
// us=993,080/1,024,000. Files matched by Tethys_StickyName get ONE extra
// permanent ref on their requested (type,id) at first load: the chunks then
// survive camera teardown, the next queue's dedup finds them resident, and
// the file is never staged again. Scope: R1 is Slig-land, every P15 camera
// wants the set. Tethys_ReleaseStickyResources() drops the extra refs at
// LEVEL change (Map.cpp SATURN hook) so the next level does not inherit it.
struct TethysStickyEntry
{
    u32 type;
    u32 id;
};
// bt1052: HELD grows 20 -> 32, PENDING stays 20, and the asymmetry is the
// point. Both tables silently DROP past their cap, and a dropped entry is a
// file that quietly keeps being re-read -- the exact symptom this build
// exists to remove, made invisible. But they fill differently: Held
// ACCUMULATES for the whole level (base ~9 pairs plus whatever the seven
// prefixes match), while Pending is transient -- an entry lives there only
// between the request and On_Loaded, and only a handful are ever in flight.
// Widening both cost 320 B of .bss and the HWRAM pre-flight floor refused
// it; widening the one that actually accumulates costs 96 B and fits.
static TethysStickyEntry sTethysStickyPending[20] = {};
static s32 sTethysStickyPendingCount = 0;
static TethysStickyEntry sTethysStickyHeld[32] = {};
static s32 sTethysStickyHeldCount = 0;

// SATURN (bt1052) -- THE LIST GROWS, AND IT IS GATED ON MEMORY, NOT ON TASTE.
//
// Measured on hardware: a screen change reads ~200 KB, of which the .CAM is
// 92-154 KB and the REST is 104, 106, 108 KB across three different screens.
// That ~105 KB of non-.CAM traffic is near-constant, and at the measured drive
// rate it is about a second of EVERY screen change spent re-reading files the
// previous screen already had. Sticky is the primitive that stops it: one extra
// permanent ref, dropped at level change, no eviction policy to get wrong.
//
// WHY PREFIXES. The originals mixed strncmp and strcmp; one table of prefixes
// does both jobs ("SLIG" covers SLIG.BND and SLIGZ.BND, "ABEBSIC" covers
// ABEBSIC.BAN and ABEBSIC1.BAN) and costs less text than a chain of calls --
// which matters, the HWRAM pre-flight floor is what the retired vp knob paid for.
//
// WHY THE GATE IS ARITHMETIC. Sticky refs are permanent until the level changes,
// so the list is bounded by free heap. In cart mode the heap is 3.94 MB and the
// measured peak is 0.96 MB -- 3 MB spare, room to be generous. WITHOUT a cart
// the heap is 995,328 B and that same peak is 962,580: 97% FULL, ~33 KB of
// headroom. There is no 105 KB to find there, so the extended entries are simply
// not eligible. The cart IMPROVES this; it does not gate the game.
//
// bt1053 RETRACTS THE WIDE LIST. bt1052 added Abe's motion sets on the theory
// that they are requested by the CAMERA's resource list and so die with it. THE
// THEORY WAS WRONG, and checking it at source cost nothing next to the hardware
// slot it would have wasted: Abe::ctor_420770 (Abe.cpp:877-916) already calls
// GetLoadedResource_4554F0(..., addUseCount = 1, ...) on kAbebasic, kAbebsic1,
// kAbeedge, kAbeknbk and more, Abe carries eSurviveDeathReset_Bit9 and is built
// once per level, and a resident resource costs no CD read. Four of the five
// entries were therefore permanent no-ops -- 285,480 B of the 324,460 B the list
// could name was ALREADY pinned. ABETHROW could not match at all: it is
// requested through LoadResourceFile_4551E0/_455270, neither of which is one of
// the two sticky hook sites. Only ABEHOIST.BAN (38,980 B) was ever in play, and
// nobody established that it is freed per camera either.
//
// So the ~105 KB of per-flip non-.CAM traffic -- which is real, measured, and
// near-constant across three hardware screens -- IS STILL UNEXPLAINED, and the
// honest next step is a gauge that NAMES the biggest re-read file rather than a
// second guess at it. The A/B knob is gone too: it gated ACQUISITION only, so
// refs already held survived the toggle and the OFF photo would have read "the
// fix does nothing" whatever the truth was -- a false negative dressed as a
// measurement, which is the bt823/824 shape with a new variable.
//
// The base list stays: it was measured in S7 against a specific wedge and it
// does its job.
//
// bt1063 ADDS ABEHOIST, AND THIS TIME THE ENTRY COMES FROM A MEASUREMENT.
// bt1061's census, on hardware, two consecutive flips: ck50 with s153 and ck54
// with s153. Sector 153 resolves in cd/data/R1.LVL to ABEHOIST.BAN, 40,960 B --
// so ONE file is ~80% of all the non-.CAM traffic on both flips, and it is
// re-read every time because the hoist screens each request it and camera
// teardown frees it in between.
//   WHY THIS IS NOT bt1052 REPEATED. That list was 88% no-op because Abe::ctor
// already pinned what it named (Abe.cpp:877-916, addUseCount=1). ABEHOIST.BAN is
// NOT in that list -- Abe's own pins are BSIC/BSIC1/EDGE/KNFD/OMM/KNBK -- and the
// difference between the two cases is exactly that this one was measured by an
// instrument instead of reasoned from a plausible story. 40 KB held permanently
// against a heap at 28% of 2,719,744 B is not a memory question.
static const char_type* const kTethysStickyBase[] = {"SLG", "SLIG", "ABEHOIST"};

static bool Tethys_StickyMatch(const char_type* pFileName,
                               const char_type* const* pTable, s32 count)
{
    for (s32 i = 0; i < count; i++)
    {
        const char_type* a = pFileName;
        const char_type* b = pTable[i];
        while (*b && *a == *b) { a++; b++; }
        if (!*b) { return true; }
    }
    return false;
}

// SATURN (ao262.11): THE LIST'S OWN GATE, APPLIED TO ITS OWN LAST ENTRY.
//
// The block above states the rule and then bt1063 walked past it. The rule:
// "in cart mode the heap is 3.94 MB and the measured peak is 0.96 MB -- 3 MB
// spare... WITHOUT a cart the heap is 995,328 B and that same peak is 962,580:
// 97% FULL... There is no 105 KB to find there, so the extended entries are
// simply not eligible." ABEHOIST was then added to the BASE list, which is
// unconditional, on a measurement whose own justification names the cart heap:
// "40 KB held permanently against a heap at 28% of 2,719,744 B is not a memory
// question." At 28% it is not. At the 99.1% this build's tester photographed on
// the wedge it is 40,364 B -- 4.3% of the whole no-cart heap -- spent to save a
// CD read, which is the one trade a starving configuration must never make.
//
// So the entry stays where it was measured and is withdrawn where it was not.
// The cost is honest and bounded: the hoist screens re-read ABEHOIST.BAN on
// each visit without a cart, ~40 KB of CD, exactly as they did before bt1063.
// SLG/SLIG keep their unconditional pin -- that pair was measured in S7 against
// a specific wedge, on this heap, and the pressure ladder at state 0 already
// drops all sticky refs when staging cannot be served.
// SATURN (ao262.16, REFUTED AND REVERTED -- DO NOT RE-INVENT IT).
// The idea was to scope the pin to ONE flip: release it at the end of
// GoTo_Camera so the incoming screen must re-claim it or lose it. Two
// independent reasons it cannot work, both found after it shipped and
// measured nothing.
//   (1) IT RUNS AFTER THE POINT THAT DIES. The wedge is in LoadingFile's
// state 0, driven by the LoadingLoop at Map.cpp:2196 -- inside the flip,
// ~60 lines BEFORE the end of GoTo_Camera. On the flip that fatals, an
// end-of-flip release never executes. It also emptied sTethysStickyHeld on
// every SUCCESSFUL flip, which disarmed the pressure ladder at :800 that
// releases the same refs at the retry where it still matters.
//   (2) THE RE-CLAIM DOES NOT EXIST. Tethys_StickyRequest above returns
// early when the id is already in sTethysStickyHeld, so a screen that
// re-requests a still-pinned file takes NO new sticky ref. A blanket
// release therefore drops the pin for good: the mechanism is not bounded,
// it is DISABLED, back to the pre-S7 behaviour that wedged C02->C03.
// Implementing the intended semantics needs a per-flip `touched` mark set
// in Tethys_StickyRequest and a release that drops only UNtouched entries.
//   AND THE PIN WAS NEVER THE HOLDER ANYWAY. The R1P15C05 death screen
// shows id00412 SLGBASIC at ref 1 on a screen with no Slig TLV, and that
// ref is the Slig OBJECT's own: Slig::ctor_464D40 takes addUseCount=1
// (Slig.cpp:297), Init_46B890 does the same for every other Slig bank
// (:493-541), and Slig::VScreenChanged_465480 (:482-489) only marks eDead
// on a level change -- or a path change when the Slig is not the
// controlled character. A Slig therefore survives every camera flip inside
// its path and legitimately holds ~98 KB until the path ends. That is the
// same class as the persistent mines fixed in Mine.cpp, and unlike a mine
// a Slig has real state to keep, so it has no cheap answer.
static bool Tethys_StickyName(const char_type* pFileName)
{
    const s32 entries = (kResHeapSize >= 2000000u) ? 3 : 2;
    return Tethys_StickyMatch(pFileName, kTethysStickyBase, entries);
}

static bool Tethys_StickyIn(const TethysStickyEntry* pTable, s32 count, u32 type, u32 id)
{
    for (s32 i = 0; i < count; i++)
    {
        if (pTable[i].type == type && pTable[i].id == id)
        {
            return true;
        }
    }
    return false;
}

// Called at every LoadResource request carrying a file name (the only place
// names exist). Resident already -> take the permanent ref NOW; else mark
// pending for On_Loaded_446C10.
static void Tethys_StickyRequest(const char_type* pFileName, u32 type, u32 id)
{
    if (!Tethys_StickyName(pFileName)
        || Tethys_StickyIn(sTethysStickyHeld, sTethysStickyHeldCount, type, id))
    {
        return;
    }
    // SATURN (bt1053): CAPACITY FIRST, THEN THE REF. The ref used to be taken
    // inside the `if` and recorded only when the table had room, so a full table
    // meant a permanent ref that nothing was tracking and nothing would ever
    // release -- the block stayed pinned past level change. Never acquire what
    // you cannot record.
    if (sTethysStickyHeldCount >= 32)
    {
        return;
    }
    if (ResourceManager::GetLoadedResource_4554F0(type, id, 1, 0)) // the permanent ref
    {
        sTethysStickyHeld[sTethysStickyHeldCount].type = type;
        sTethysStickyHeld[sTethysStickyHeldCount].id = id;
        sTethysStickyHeldCount++;
        return;
    }
    if (!Tethys_StickyIn(sTethysStickyPending, sTethysStickyPendingCount, type, id)
        && sTethysStickyPendingCount < 20)
    {
        sTethysStickyPending[sTethysStickyPendingCount].type = type;
        sTethysStickyPending[sTethysStickyPendingCount].id = id;
        sTethysStickyPendingCount++;
    }
}

// Called from On_Loaded_446C10 once the chunk exists in the heap.
static void Tethys_StickyMaterialize(u32 type, u32 id)
{
    for (s32 i = 0; i < sTethysStickyPendingCount; i++)
    {
        if (sTethysStickyPending[i].type == type && sTethysStickyPending[i].id == id)
        {
            // SATURN (bt1053): capacity FIRST -- && short-circuits left to
            // right, so the old order took the permanent ref and then discarded
            // it untracked when the table was full, and the line below then
            // dropped the Pending entry so it was never retried. Same leak as
            // in Tethys_StickyRequest, same fix.
            if (sTethysStickyHeldCount < 32
                && ResourceManager::GetLoadedResource_4554F0(type, id, 1, 0)) // the permanent ref
            {
                sTethysStickyHeld[sTethysStickyHeldCount].type = type;
                sTethysStickyHeld[sTethysStickyHeldCount].id = id;
                sTethysStickyHeldCount++;
            }
            sTethysStickyPending[i] = sTethysStickyPending[--sTethysStickyPendingCount];
            return;
        }
    }
}

// SATURN 449.ao.2: 446.ao.12's KEPT RESOURCES ARE RETIRED. DO NOT BRING THEM
// BACK AS THEY WERE.
//   A released Anim/Palt/Font chunk of a BAN/BND/FNT file stayed in place,
// counted free, invisible to a peek (GetLoadedResource with addUseCount 0) and
// revived by any request taking a reference. That asymmetry is what broke. The
// engine reads a file again whenever a peek misses, or without asking at all,
// so a kept copy and a fresh one coexisted and the reference went to the first
// in address order. When that was the kept one, the fresh chunk stayed at ref
// 0 until the level ended: an orphan. Three paths did it:
//   * LoadResourcesFromList peeks before it reads: every BND list a factory
//     asks for (doors, lifts, bombs...) could orphan a copy on a revisit;
//   * the unconditional reloads: Abe's Elum mount and dismount (ABEBSIC.BAN,
//     188 KB, and four more files per cycle), ABESPEAK.BAN per GameSpeak
//     visit with a cart;
//   * the GameSpeak phrases without a cart: ABESPK0..9.BAN all hold Anim 130,
//     so the revived chunk also held the WRONG bytes. Abe vanished or turned
//     green, B stopped answering, then a Decompress_Type_1 fatal (448.ao.8
//     field report, 2026-10-14).
// Evicting kept copies when a file lands would not close it: a kept block
// revived while its file is still in flight leaves two live copies all the
// same. Romain, 2026-10-14: lose some ms rather than risk a crash. What the
// mechanism bought, 446.ao.12 against 446.ao.11 (docs/HW_RESULTS.md): -247 ms
// over the 7 A/B screen changes, 18 file reads instead of 28 and compaction
// 629 -> 184 ms over the 9. A cache here must name what it holds by FILE, not
// by (type, id), and the peek that decides to read must see it.

void Tethys_ForgetAbsentResources(); // SATURN bt990: defined below

// SATURN (397.ao.1): how many pins are held right now -- the runtime soft-fail
// valve in Alloc_New_Resource_ImplEx only spends them when there is something
// to spend. And the count of soft asks the release rescued (a gauge: a nonzero
// value is the tester's route reproduced, in numbers).
s32 Tethys_StickyHeldCount()
{
    return sTethysStickyHeldCount;
}
extern "C" volatile u32 Tethys_gStickyRescue = 0;

// Level change: drop every permanent ref (the freed chunks then reclaim
// normally) and forget everything. Wired in Map.cpp's level-change block.
void Tethys_ReleaseStickyResources()
{
    for (s32 i = 0; i < sTethysStickyHeldCount; i++)
    {
        u8** ppRes = ResourceManager::GetLoadedResource_4554F0(
            sTethysStickyHeld[i].type, sTethysStickyHeld[i].id, 0, 0);
        if (ppRes)
        {
            ResourceManager::FreeResource_455550(ppRes);
        }
    }
    sTethysStickyHeldCount = 0;
    sTethysStickyPendingCount = 0;
    // SATURN (bt1053): Tethys_ForgetAbsentResources() USED TO BE CALLED HERE AND
    // IT COULD KILL THE GAME. This function has TWO callers: Map.cpp's level
    // change, where forgetting the absent-name memo is right because the names
    // are per-LVL, and the wedge pressure release at :509 below, which fires
    // MID-FLIP from LoadingFile::VUpdate. The memo is filled at request time and
    // consumed by CheckResourceIsLoaded during Loader_446590(ConstructObject_0);
    // wiping it between those two points makes a genuinely-absent name (79 of
    // 195 AO names are not in R1.LVL -- DOGBLOW.BAN and friends) hit
    // ALIVE_FATAL("Res missing") instead of being skipped. The wedge RECOVERY
    // turned a survivable stall into a death screen. The call now sits with the
    // level change that actually needs it.
}

// SATURN 490.ao.1: THREE OF ABE'S PERMANENT BANKS ARE A LOAN THE HEAP CAN CALL
// IN. Written from a field photograph and the source; run in Mednafen on
// 2026-12-06, where it fired and was NOT ENOUGH alone (see the measure below
// and Tethys_TakeLockedHigh, 490.ao.2, which is the answer to the same fatal).
//
// Field report (console, no cartridge, 485.ao.1, 2026-12-06): Paramonia, the
// screen under the bell with Elum on it. Arriving no longer dies (485.ao.1);
// mounting Elum works; getting off him stops on
//   TETHYS FATAL: wz F1P01C03 182k 02013d     us763520/969928 fr206408 mx177316
// 02:01:3d is sector 136 of F1.LVL, ABEBSIC.BAN, 91 sectors: Abe's basic set,
// which Abe::LoadMountElumResources_42E690 frees for the ride and
// Abe::Motion_137_ElumUnmountBegin_42E2B0 reads again as ONE 186,368 B block
// while ANEDSMNT.BND (60,244 B, ids 113 and 224, both still to be played) is
// resident. The largest run was 177,316 B, and after the block three more
// files are due (ANEPRMNT, ABENOELM, ABEOMM, 30,720 B of staging): the screen
// is about 9 KB short in total and more than that in one piece. On foot with
// Elum beside him the same screen has about 40 KB free; the dismount peaks
// about 47 KB above that state (60 KB of ANEDSMNT less ELMALONE, not loaded
// yet). 485.ao.1's notes gave the 47 right and the 40 as 60.
//
// What is given back: ABEKNBK.BAN (33,596 B), ABEEDGE.BAN (28,376 B) and
// ABEKNFD.BAN (10,796 B), 72,768 B. Abe::ctor_420770 loads the three with no
// camera and takes ONE reference each that nothing ever returns (its dtor
// aside), and Abe reads them only through Abe::StateToAnimResource_4204F0,
// which looks them up by id on every use and keeps no handle between two
// uses. So a bank whose count is exactly that one reference is in nobody's
// hands, freeing it leaves no handle behind, and the next use can read the
// file again: Tethys_FaultInAbeBank, called by StateToAnimResource when its
// lookup misses, does what the constructor did (file, permanent reference)
// and then takes the use. The price is one CD read of 6 to 17 sectors the
// next time Abe is knocked back, knocked forward or leaves an edge, and only
// after a load the heap had already refused.
//
// The other holders, and why they are safe: a Mudokon takes counted
// references on the same three (Mudokon.cpp), and its factory asks the camera
// for them first (Factory.cpp), so on a screen with a Mudokon the count is
// above one and nothing is evicted. While a bank is out
// (sTethysAbeBankOut) a copy can still be resident through such a camera; it
// is then the CAMERA's, so the valve skips a bank already out (its one
// reference would be the camera's, with a handle in the camera's array) and
// Abe's destructor skips it too (Tethys_AbeBankIsOut).
//
// MEASURED (Mednafen, 490.ao.1, heap walked in save states, 2026-12-06; the
// route: level select to Paramonia, the bell, Elum mounted then dismounted on
// F1P01C03). This text used to say "not verified: that the three blocks sit
// in the same stretch as the 177 KB run". They do: Abe's banks are the first
// 340,256 B of the heap, and in 490.ao.1 the level's seven Path blocks and its
// 34 Seq blocks, all locked, sat right after them (first-fit at the level
// load), cutting the heap in two stretches the compactor never joins. The
// valve fired (three banks out) and the same fatal came:
//   wz F1P01C03 182k 02013d     us690800/969928 fr279128 mx179320
// 279 KB free, in runs of 179,320 (below the paths), 91,568 (above them, the
// hole ELMRIDE left) and 8,240, for a block of 186,384. The three small files
// of the same dismount (ANEPRMNT, ABENOELM, ABEOMM, 28,808 B) had been staged
// first, in the low stretch. So the cut itself goes (Tethys_TakeLockedHigh
// below), and the valve stays, because the same dismount needs it too.
// Measured on 490.ao.2, same route, same day (comment written after the
// build): ABEBSIC's 186,368 B block is accepted with no bank given, then the
// last file of the dismount (id 230, a 14,336 B block) finds 21,912 B free in
// two pieces of 9,356 and 12,556, is refused, and the valve gives the three
// banks at retry 20: `ev03`, Abe stands beside Elum. Abe shot afterwards: the
// knock-back bank is read again at that instant. A second mount and dismount
// pass with no retry.
struct TethysAbeBank final
{
    u32 id;
    const char_type* pFile;
};
static const TethysAbeBank kTethysAbeBanks[] = {
    {static_cast<u32>(AOResourceID::kAbeknbkAOResID), "ABEKNBK.BAN"},
    {static_cast<u32>(AOResourceID::kAbeedgeAOResID), "ABEEDGE.BAN"},
    {static_cast<u32>(AOResourceID::kAbeknfdAOResID), "ABEKNFD.BAN"},
};
static const u32 kTethysAbeBankCount = sizeof(kTethysAbeBanks) / sizeof(kTethysAbeBanks[0]);
static u8 sTethysAbeBankOut = 0;      // bit i: bank i handed back, its permanent reference not restored
static bool sTethysAbeOwnsBanks = false; // an Abe exists and took the permanent references
extern "C" volatile u32 Tethys_gAbeBankEvictions = 0; // banks handed back since boot: overlay row 28 `ev` (src/sys_saturn.cxx)

// Abe::ctor_420770 (true, after its loads) and Abe's destructor (false, before
// its frees). Either way no bank is out any more: the constructor has just
// taken the references, the destructor is about to drop what is left.
void Tethys_AbeBanksOwned(bool bOwned)
{
    sTethysAbeOwnsBanks = bOwned;
    if (bOwned)
    {
        sTethysAbeBankOut = 0;
    }
}

bool Tethys_AbeBankIsOut(u32 id)
{
    for (u32 i = 0; i < kTethysAbeBankCount; i++)
    {
        if (kTethysAbeBanks[i].id == id)
        {
            return (sTethysAbeBankOut & (1u << i)) != 0;
        }
    }
    return false;
}

// The valve. Returns how many banks went back to the heap. The caller compacts.
s32 Tethys_EvictIdleAbeBanks()
{
    if (!sTethysAbeOwnsBanks)
    {
        return 0;
    }
    s32 freed = 0;
    for (u32 i = 0; i < kTethysAbeBankCount; i++)
    {
        if (sTethysAbeBankOut & (1u << i))
        {
            continue; // already out: a resident copy is a camera's, not Abe's
        }
        u8** ppRes = ResourceManager::GetLoadedResource_4554F0(
            ResourceManager::Resource_Animation, kTethysAbeBanks[i].id, 0, 0);
        if (!ppRes || ResourceManager::Get_Header_455620(ppRes)->field_4_ref_count != 1)
        {
            continue; // in use (Abe mid-motion, a Mudokon, a camera): not idle
        }
        ResourceManager::FreeResource_455550(ppRes);
        sTethysAbeBankOut |= static_cast<u8>(1u << i);
        Tethys_gAbeBankEvictions++;
        freed++;
    }
    return freed;
}

// Abe::StateToAnimResource_4204F0, when its lookup by id missed. Null for any
// id that is not one of the three, and for a bank that is not out (the miss is
// then the original's own, left as it was). Otherwise the constructor's
// sequence, then the use the caller wanted.
u8** Tethys_FaultInAbeBank(u32 id)
{
    for (u32 i = 0; i < kTethysAbeBankCount; i++)
    {
        if (kTethysAbeBanks[i].id != id)
        {
            continue;
        }
        if (!(sTethysAbeBankOut & (1u << i)))
        {
            return nullptr;
        }
        ResourceManager::LoadResourceFile_455270(kTethysAbeBanks[i].pFile, nullptr);
        if (!ResourceManager::GetLoadedResource_4554F0(ResourceManager::Resource_Animation, id, 1, 0))
        {
            return nullptr; // the heap refused the file: still out, asked again at the next use
        }
        sTethysAbeBankOut &= static_cast<u8>(~(1u << i));
        return ResourceManager::GetLoadedResource_4554F0(ResourceManager::Resource_Animation, id, 1, 0);
    }
    return nullptr;
}

// SATURN 490.ao.2: A LEVEL'S LOCKED BLOCKS GO TO THE TOP OF THE HEAP.
//
// The paths (locked since 454.ao.1, Map::GetPathResourceBlockPtrs) and the
// music sequences (locked by the original, SND_Load_Seqs_Impl keeps a raw
// pointer to each) arrive through LoadResourceFile_455270, which stages
// first-fit: they landed on the first free bytes of the heap, which at a level
// load is right after whatever is resident, Abe's banks. Reclaim_Memory_455660
// never carries a block across a locked one, so from then on the heap was two
// stretches, and free memory on one side was of no use to a block that only
// fits on the other. Measured on 490.ao.1 (banner above): 279 KB free, 179 KB
// in the larger run, a 186 KB block refused, fatal.
//
// Every other locked block of the game asks eLastMatching and so sits at the
// top (fonts, FG1 tables, the VAB header). This gives the two exceptions the
// same address: one use is taken on the block the file left, a locked block of
// the same type, id and size is asked at the top, the payload is copied, the
// low block is freed. Nothing else can hold the low block yet: both callers
// are the first to ask for it after the file load, and the copy is refused if
// the count says otherwise (then the block is locked where it is, as before).
// Refused softly too when the top has no room or the block asked is not above
// the old one. Tethys_gLockedHigh / Tethys_gLockedLow count the two outcomes
// since boot (read in a save state; no overlay field).
//
// A locked block that lands under a loan of the heap top stays under it after
// the loan is gone (442.ao.2), so what matters is that no loan is held when
// this runs. Walked in Mednafen on 490.ao.2 (comment written after the build):
// Paramonia entered from the level select has one stretch of 881,524 B from
// the base to the VAB header (340,256 B on 490.ao.1), RuptureFarms entered by
// a new game one of 866,456 B once the intro film has returned its 131,088 B
// block, which it takes AFTER the level's blocks are up and so below them.
// 57 then 119 blocks moved, none left low, across menu, F1, menu, R1.
extern "C" {
volatile u32 Tethys_gLockedHigh = 0;
volatile u32 Tethys_gLockedLow = 0;
}

u8** Tethys_TakeLockedHigh(u32 type, u32 id)
{
    u8** ppOld = ResourceManager::GetLoadedResource_4554F0(type, id, 1, 0);
    if (!ppOld)
    {
        return nullptr;
    }
    ResourceManager::Header* pOld = ResourceManager::Get_Header_455620(ppOld);
    if (pOld->field_4_ref_count == 1 && pOld->field_6_flags == 0 && pOld->field_0_size > sizeof(ResourceManager::Header))
    {
        const u32 payload = pOld->field_0_size - sizeof(ResourceManager::Header);
        u8** ppNew = ResourceManager::Alloc_New_Resource_ImplEx(type, id, payload, true, ResourceManager::eLastMatching,
                                                                false /*no compaction*/, false /*never fatal*/);
        if (ppNew)
        {
            if (*ppNew > *ppOld)
            {
                memcpy(*ppNew, *ppOld, payload);
                ResourceManager::FreeResource_455550(ppOld);
                Tethys_gLockedHigh++;
                return ppNew;
            }
            ResourceManager::FreeResource_455550(ppNew);
        }
    }
    // Left where it is. Not counted when it was locked already: two entries of
    // the sequence table can name one block, and the second finds it moved.
    pOld = ResourceManager::Get_Header_455620(ppOld);
    if (!(pOld->field_6_flags & ResourceManager::ResourceHeaderFlags::eLocked))
    {
        pOld->field_6_flags |= ResourceManager::ResourceHeaderFlags::eLocked;
        Tethys_gLockedLow++;
    }
    return ppOld;
}

// SATURN 442.ao.1 -- THE MENU PINS: three main-menu pages kept in RAM WITHOUT a
// cart, so that coming back to them costs no CD at all.
//
// WHY. AO changes menu page at the top of its white flash, and the screen holds
// that white for the whole synchronous read of the next page's .CAM (31-57
// sectors = two commands, ~0.4-0.6 s at the console's 109.6 ms per command +
// 6.6 ms per sector). Without a cart nothing was ever kept, so every return to
// the main menu paid it again. The tester set the order: main menu, GameSpeak,
// then Load only if it fits for free.
//
// HOW, AND WHY IT IS FREE. One LOCKED block, last-fit at the heap top -- the
// movie borrow's own recipe below, which keeps it out of the compaction flow --
// sized to exactly the records it holds, and taken only when the heap would
// still have kTethysMenuPinMargin left beside it: room for the largest GameSpeak
// phrase file (ABESPK6, 120,832 B staged) plus the largest page's own chunks
// (S1P01C06's FG1, 100,632 B) with slack, so in normal menu use nothing ever
// has to ask for it back. When something does, it is handed back FIRST: before
// a movie borrows (Begin, the FMV page), when the menu streams its Loading page
// (442.ao.3: BEFORE anything that outlives the menu is allocated -- see
// Tethys_MenuPinsBeforeStream), at the level change that leaves the menu, and
// inside the allocator's last chance before a refusal or a RES NULL.
// The one moment it cannot go back is while a .CAM streams, because the stream
// may be reading from it or filling it -- so a stream that would find the heap
// short gives it back BEFORE it starts (kTethysCamStreamReserve).
//   The peak gauge (pk) never sees it: restored on release, as for the movie.
//   With a cart this never arms -- the path span already holds all fifteen
// menu pages (cam_cache.cxx).
extern "C" void Tethys_CamPinsInit(u8* block, const char_type* const* names,
                                   const u32* sectors, u32 count); // src/cam_cache.cxx
extern "C" volatile u32 Tethys_gCartHeapBytes;                     // src/main.cxx
static const char_type* const kTethysMenuPins[3] = {
    "S1P01C01.CAM",  // main menu: every other page returns here
    "S1P01C03.CAM",  // GameSpeak (gamepad: the only layout a Saturn has)
    "S1P01C06.CAM"}; // Load
static const u32 kTethysMenuPinMargin = 262144;    // phrase 120,832 + C06 FG1 100,632 + slack
static const u32 kTethysCamStreamReserve = 112640; // the largest page's own chunks + slack
static const u32 kTethysMenuPinResId = 0x4E49504D; // 'MPIN', readable in a heap top-8
static u8** sppTethysMenuPins = nullptr;
static u32 sTethysMenuPinBytes = 0;
static u32 sTethysMenuPinPeakSnap = 0;
static bool sTethysPinsBusy = false;

// Does p point into the pins' block? (Locked, so compaction never moves it.)
static bool Tethys_MenuPinsHold(const u8* p)
{
    return sppTethysMenuPins && p && p >= *sppTethysMenuPins
        && p < *sppTethysMenuPins + (sTethysMenuPinBytes - sizeof(ResourceManager::Header));
}

// Give the block back. Refused (false) when there is nothing to give or while a
// .CAM streams from or into it; true = the bytes are free again.
bool Tethys_MenuPinsRelease()
{
    if (!sppTethysMenuPins || sTethysPinsBusy)
    {
        return false;
    }
    Tethys_CamPinsInit(nullptr, nullptr, nullptr, 0);
    ResourceManager::FreeResource_455550(sppTethysMenuPins);
    sppTethysMenuPins = nullptr;
    // pk without the block: every peak taken while it was held included it.
    const u32 pk = sPeakedManagedMemUsage_9F0E4C - sTethysMenuPinBytes;
    sPeakedManagedMemUsage_9F0E4C = (pk > sTethysMenuPinPeakSnap) ? pk : sTethysMenuPinPeakSnap;
    sTethysMenuPinBytes = 0;
    return true;
}

// Called at the top of every .CAM stream, before the cache is consulted.
static void Tethys_MenuPinsBeforeStream(const char_type* pCamName)
{
    if (Tethys_gCartHeapBytes != 0)
    {
        return;
    }
    bool pinned = false;
    for (s32 i = 0; i < 3; i++)
    {
        if (strcmp(pCamName, kTethysMenuPins[i]) == 0)
        {
            pinned = true;
        }
    }
    if (!pinned)
    {
        // Any other page: the stream will not touch the pins, so the allocator
        // can still take them back mid-stream if its chunks need the room.
        //   442.ao.3: EXCEPT THE LOADING PAGE. It is the menu committing to
        // leave (Begin, level select and the attract demo at MainMenu.cpp:2259,
        // Load at :4639 -- its only two gateways), and what runs next makes
        // LOCKED last-fit blocks that outlive the menu: the PauseMenu's 16,816 B
        // font (Font.cpp:483, from NewGameStart :2666 or LoadSave_Update :4153)
        // and DemoPlayback's. Last-fit carved them directly UNDER the pins, so
        // Map.cpp:2050 freed the pins above a block compaction never moves: in
        // the 442.ao.2 field fatal 499,544 B were free, split 293,408 / 206,136,
        // and R1's 481,296 B VabBody was RES NULL. Released here, those blocks
        // land at the heap top exactly as they did before the pins existed.
        if (strcmp(pCamName, "S1P01C21.CAM") == 0)
        {
            Tethys_MenuPinsRelease();
        }
        return;
    }
    if (sppTethysMenuPins)
    {
        // This stream will read or fill a pin, and then nothing may take the
        // block back: if its own chunks might not fit beside it, release now.
        if (kResHeapSize - sManagedMemoryUsedSize_9F0E48 < kTethysCamStreamReserve)
        {
            Tethys_MenuPinsRelease();
        }
        return;
    }
    // Arm on a pinned page only: by then the menu's own set is loaded.
    // Strict priority: the first page that does not fit ends the list.
    const char_type* names[3];
    u32 sectors[3];
    u32 n = 0;
    u32 total = 0;
    const u32 freeBytes = kResHeapSize - sManagedMemoryUsedSize_9F0E48;
    for (s32 i = 0; i < 3; i++)
    {
        const LvlFileRecord* pRec = sLvlArchive_4FFD60.Find_File_Record_41BED0(kTethysMenuPins[i]);
        if (!pRec)
        {
            break;
        }
        const u32 bytes = static_cast<u32>(pRec->field_10_num_sectors) << 11;
        if (total + bytes + sizeof(ResourceManager::Header) + kTethysMenuPinMargin > freeBytes)
        {
            break;
        }
        names[n] = kTethysMenuPins[i];
        sectors[n] = static_cast<u32>(pRec->field_10_num_sectors);
        total += bytes;
        n++;
    }
    if (n == 0)
    {
        return;
    }
    sTethysMenuPinPeakSnap = sPeakedManagedMemUsage_9F0E4C;
    u8** ppBlock = ResourceManager::Alloc_New_Resource_ImplEx(
        ResourceManager::Resource_DecompressionBuffer, kTethysMenuPinResId,
        total, true, ResourceManager::eLastMatching,
        false /*bReclaimOnFail*/, false /*bFatalOnFail*/);
    if (!ppBlock)
    {
        sPeakedManagedMemUsage_9F0E4C = sTethysMenuPinPeakSnap;
        return; // fragmented right now: no pins, the menu reads as it always did
    }
    sppTethysMenuPins = ppBlock;
    sTethysMenuPinBytes = total + sizeof(ResourceManager::Header);
    Tethys_CamPinsInit(*ppBlock, names, sectors, n);
}

// SATURN (P7 Tier-2 no-cart): the movie-time heap borrow. A playing movie
// pauses the whole game (nothing else allocates), so the Cinepak buffers
// (~367 KB: ring 204,800 + decode 153,600 + work 8,656) borrow ONE locked
// block from this heap instead of requiring a RAM cart. Stage 1 is a plain
// last-fit allocation (eLastMatching parks it at heap top, away from the
// compaction flow; locked keeps any reclaim from moving it). Stage 2 -- only
// when nothing is mid-read -- is the shipped ao261.24 pressure recipe:
// sticky refs dropped + compaction, then ONE retry with bReclaimOnFail (its
// internal reclaim is the third pass). Fails soft (nullptr): the caller
// falls back to the Tier-1 slideshow. The peak gauge is snapshotted and
// restored on release so a 367 KB transient never contaminates pk, the
// project's budget instrument. Holds 1-2 of the 375 ResourceHeapItem nodes
// while borrowed. Type Resource_DecompressionBuffer: never swept by type
// (only Animation/Palt are, Map.cpp level change) and self-documenting in a
// death screen's heap top-8. Sticky re-pin after a stage-2 movie rides the
// next screen flip's request path (one extra CD read, the pre-S7 cost).
static u32 sTethysMovieBorrowPeakSnap;
static const u32 kTethysMovieResId = 0x49564F4D; // 'MOVI'

// SATURN 360.ao.2 -- DIAGNOSTIC LATCHES, and they exist because everything
// cheaper has already been spent.  The no-cart BEGIN borrow is refused in the
// field and TWO source-level explanations were built and then REFUTED by
// reading the code they claimed to describe:
//   * "the resident camera Bits fill the heap" -- on Saturn the Bits never
//     enter the heap at all, they stream to VDP2 (Map.cpp round-5 comment).
//   * "the 417,792 B VabBody is resident across the movie" -- it is freed the
//     instant its samples reach sound RAM (Midi.cpp: "Now the sound samples
//     are loaded we don't need the VB data anymore").
// What is left is unmeasurable from here: how full the heap actually is AT THE
// MOMENT BEGIN asks, and whether stage 2 even runs.  Every field capture we
// have is from fr1879+, deep in play; none is from the borrow itself.  So the
// three numbers that separate every remaining hypothesis get latched, and the
// row that shows them says which one it is:
//   u0 high, gate 0, u1 high -> supply: the recipe ran and the heap is genuinely
//                               full.  Only a smaller ASK can win.
//   u0 high, gate != 0       -> gating: the recipe never ran because a load was
//                               pending.  Retry later instead of shrinking.
//   u0 low, gate 0, u1 low   -> neither: the heap had room and the allocator
//                               still failed -> contiguity, so split the one
//                               block into its three independent buffers.
extern "C" u32 Tethys_gMbUsed0 = 0; // used BEFORE stage 1
extern "C" u32 Tethys_gMbGate = 0;  // bit0 resources pending, bit1 files pending
extern "C" u32 Tethys_gMbUsed1 = 0; // used AFTER the pressure recipe (0 = skipped)
// ask = what was actually requested.  It is a constant, and it is on the row
// for the same reason `cap` is on the RN row: it is the row's SELF-TEST.  If it
// does not read 293328 the image is not the one I think it is, and every other
// number on the line is being read against the wrong build.
extern "C" u32 Tethys_gMbAsk = 0;

EXPORT u8** CC Tethys_MovieBorrowHeap(u32 bytes)
{
    // 442.ao.1: the menu pins sit exactly where this block wants to go (the
    // heap top), and a movie from the menu (Begin, the FMV page) is the moment
    // they are not needed: hand them back before measuring anything.
    Tethys_MenuPinsRelease();
    sTethysMovieBorrowPeakSnap = sPeakedManagedMemUsage_9F0E4C;
    u8** ppBlock = nullptr;
    Tethys_gMbUsed0 = sManagedMemoryUsedSize_9F0E48;
    Tethys_gMbGate = 0;
    Tethys_gMbUsed1 = 0;
    Tethys_gMbAsk = bytes;
    // Cheap pre-check: don't even walk the list when the arithmetic says no
    // (16 = the block Header the allocator adds).
    if (kResHeapSize - sManagedMemoryUsedSize_9F0E48 >= bytes + 16)
    {
        ppBlock = ResourceManager::Alloc_New_Resource_ImplEx(
            ResourceManager::Resource_DecompressionBuffer, kTethysMovieResId,
            bytes, true, ResourceManager::eLastMatching,
            false /*bReclaimOnFail*/, false /*bFatalOnFail*/);
    }
    if (sResources_Pending_Loading_9F0E38 != 0)
    {
        Tethys_gMbGate |= 1u;
    }
    if (gFilesPending_507714 != 0)
    {
        Tethys_gMbGate |= 2u;
    }
    if (!ppBlock && Tethys_gMbGate == 0)
    {
        Tethys_ReleaseStickyResources();
        ResourceManager::Reclaim_Memory_455660(0);
        ResourceManager::Reclaim_Memory_455660(0);
        Tethys_gMbUsed1 = sManagedMemoryUsedSize_9F0E48;
        ppBlock = ResourceManager::Alloc_New_Resource_ImplEx(
            ResourceManager::Resource_DecompressionBuffer, kTethysMovieResId,
            bytes, true, ResourceManager::eLastMatching,
            true /*bReclaimOnFail*/, false /*bFatalOnFail*/);
    }
    if (!ppBlock)
    {
        sPeakedManagedMemUsage_9F0E4C = sTethysMovieBorrowPeakSnap;
    }
    return ppBlock;
}

EXPORT void CC Tethys_MovieReleaseHeap(u8** ppBlock)
{
    if (ppBlock)
    {
        ResourceManager::FreeResource_455550(ppBlock);
    }
    sPeakedManagedMemUsage_9F0E4C = sTethysMovieBorrowPeakSnap;
}

// SATURN 446.ao.12 -- THE SAVE LIBRARY'S TWO BUFFERS (16 + 8 KB), LENT FOR ONE
// SAVE OPERATION ON THE NO-CART PATH (src/save_saturn.cxx BupOpen). Since
// ao261.20 they held 24 KB of the HWRAM ao_new pool for the whole session,
// written against a ~136 KB pool that is 32.5 KB now: the 446.ao.11 save page
// read hw3424 and "ECHEC". The resource heap is LWRAM here, where the BIOS
// library may run (Powerslave keeps it in LWRAM). Locked and last-fit like the
// movie's block, but NO compaction: the game is paused, not torn down. The menu
// pins go back only if the plain ask fails. nullptr = no room: that one save or
// load fails and says so, and nothing is held.
static u32 sTethysBupPeakSnap = 0;
static const u32 kTethysBupResId = 0x45564153; // 'SAVE', readable in a heap top-8
EXPORT u8** CC Tethys_BupBorrowHeap(u32 bytes)
{
    sTethysBupPeakSnap = sPeakedManagedMemUsage_9F0E4C;
    u8** ppBlock = ResourceManager::Alloc_New_Resource_ImplEx(
        ResourceManager::Resource_DecompressionBuffer, kTethysBupResId,
        bytes, true, ResourceManager::eLastMatching,
        false /*bReclaimOnFail*/, false /*bFatalOnFail*/);
    if (!ppBlock && Tethys_MenuPinsRelease())
    {
        ppBlock = ResourceManager::Alloc_New_Resource_ImplEx(
            ResourceManager::Resource_DecompressionBuffer, kTethysBupResId,
            bytes, true, ResourceManager::eLastMatching, false, false);
    }
    if (!ppBlock)
    {
        sPeakedManagedMemUsage_9F0E4C = sTethysBupPeakSnap;
    }
    return ppBlock;
}

EXPORT void CC Tethys_BupReleaseHeap(u8** ppBlock)
{
    if (ppBlock)
    {
        ResourceManager::FreeResource_455550(ppBlock);
    }
    sPeakedManagedMemUsage_9F0E4C = sTethysBupPeakSnap; // a loan, never a tenant
}

// SATURN (bt990): NAMES THIS LEVEL'S LVL GENUINELY DOES NOT CONTAIN.
// R1.LVL ships 209 file records and DOGBLOW.BAN is not one of them -- there are
// no Slogs in RuptureFarms, so the PSX data never shipped the Slog gib
// animation in this level. LoadRockTypes_454370 still asks for it on every
// grenade path (ThrowableArray.cpp:49, unconditional -- no disable_resources
// bit on that route), and so do Factory_TimedMine / Factory_SecurityOrb / the
// mine and bomb factories whenever a TLV leaves its bit clear. The OG answers
// with a silent nullptr here and a LOG_ERROR in CheckResourceIsLoaded, and
// plays on; both were hardened into fatals on this port, which is what killed a
// field run at fr295670 with "CD miss DOGBLOW.BAN".
// This is a CLASS, not one file: of the 195 file names referenced by AliveLibAO,
// 79 are absent from R1.LVL -- ELMBLOW.BAN and DOGKNFD.BAN sit on the very same
// factory lines as DOGBLOW.BAN, and SLOG.BND / PARAMITE.BND / SCRAB.BND /
// ELMSTART.BND come through the list loader. Fixing one name would just have
// moved the fatal to the next screen.
// The hardening still earns its keep for every OTHER miss -- a name that IS in
// the index but never materializes is the .ctors bug that made
// LoadResourcesFromList("SLIG.BND") a silent no-op at S4. So tolerate exactly
// "not in the archive index", remember the (type,id) so the paired
// CheckResourceIsLoaded stays quiet for it, and keep the fatal otherwise.
// Visible, never silent: the count rides the AF row (rs) of the overlay, which
// survives a fatal screen.
static TethysStickyEntry sTethysAbsent[32] = {};
static s32 sTethysAbsentCount = 0;
static bool sTethysAbsentOverflow = false;
extern "C" volatile s32 Tethys_gAbsentRes = 0; // overlay gauge: absent-name skips
// SATURN: bt1126 -- the bt1121 fatal-downgrade gets its OWN counter. rs
// mixed it with the documented-normal archive-absent floor, so the one
// event that predicts a visibly missing sprite was unreadable inside a
// number whose own comment says a non-zero reading is expected.
extern "C" volatile s32 Tethys_gMissingRes = 0;
// SATURN 454.ao.1: the path lock and the TLV guard (Map.cpp), `pp` and `tg` on
// overlay row 12, counted since boot. pp = compactions that met a locked path
// block with room for it right below, i.e. would have moved it; tg = Loader
// walks stopped on a TLV offset outside the object block.
extern "C" volatile u32 Tethys_gPathPinned = 0;
extern "C" volatile u32 Tethys_gTlvGuard = 0;
// SATURN (ao262.2): allocations that returned null to a caller that can
// take it, instead of fataling. `rn` on the S4 row -- a rising rn is the
// no-cart heap running out, degraded but alive.
extern "C" volatile u32 Tethys_gResSoftNull = 0;
// SATURN (ao262.10): ...AND WHICH ONE. `rn` said how many allocations were
// refused, never which -- and the tester's "a Mudokon is missing" is exactly
// the question a count cannot answer. This is the same lesson the RES NULL
// report already paid for: a refusal that cannot name its resource cannot be
// acted on. Largest-first, because on a 99.7%-full heap the big refusal is the
// one that removed something from the screen.
extern "C" volatile u32 Tethys_gSoftType = 0;
extern "C" volatile u32 Tethys_gSoftId = 0;
extern "C" volatile u32 Tethys_gSoftSize = 0;
extern "C" void Tethys_ResNullReport(u32 n, u32 type, u32 id, u32 size,
                                     u32 used, u32 peak, u32 cap, u32 vf, u32 pf);
extern "C" volatile u32 Tethys_gLastMissType = 0; // bt1121: last CheckResourceIsLoaded miss
extern "C" volatile u32 Tethys_gLastMissId = 0;

static bool Tethys_ArchiveHas(const char_type* pFileName)
{
    return sLvlArchive_4FFD60.Find_File_Record_41BED0(pFileName) != nullptr;
}

// Name-only route (LoadResourceFile_4551E0): nothing to remember but the count.
static void Tethys_NoteAbsentFile()
{
    Tethys_gAbsentRes++;
}

static void Tethys_NoteAbsent(u32 type, u32 id)
{
    Tethys_gAbsentRes++;
    if (Tethys_StickyIn(sTethysAbsent, sTethysAbsentCount, type, id))
    {
        return;
    }
    if (sTethysAbsentCount < 32)
    {
        sTethysAbsent[sTethysAbsentCount].type = type;
        sTethysAbsent[sTethysAbsentCount].id = id;
        sTethysAbsentCount++;
    }
    else
    {
        // A level referencing more than 32 absent names is data reality, not a
        // fault; re-arming the fatal here would only move the crash. Go
        // permanently tolerant and let rs say so.
        sTethysAbsentOverflow = true;
    }
}

static bool Tethys_IsAbsent(u32 type, u32 id)
{
    return sTethysAbsentOverflow
        || Tethys_StickyIn(sTethysAbsent, sTethysAbsentCount, type, id);
}

void Tethys_ForgetAbsentResources()
{
    sTethysAbsentCount = 0;
    sTethysAbsentOverflow = false;
}

// SATURN (bt993): the screen name the wedge fatal reports.
// It CANNOT read sCameraBeingLoaded_507C98: Map.cpp:1628/1637 set that pointer,
// run the whole synchronous load pass, then null it again at Map.cpp:1640 --
// all before returning to the game loop, which is where LoadingFile::VUpdate
// spins and where the wedge is detected. So the pointer was ALWAYS null there
// and the forensic fatal always printed "LWRAM wedge ?" -- the instrument has
// been inert since S7 round 6, and the field photo it exists for could not say
// which camera overflowed. Latch the name at load time instead. 12 B of .bss;
// both camera-load entry points are in this file (the Saturn streaming path and
// the blocking one), so Map.cpp stays untouched.
static char_type sTethysLoadingCam[12] = {};

static void Tethys_NoteCamLoad(const char_type* pFileName)
{
    s32 i = 0;
    if (pFileName)
    {
        for (; pFileName[i] && i < 11; i++)
        {
            sTethysLoadingCam[i] = pFileName[i];
        }
    }
    sTethysLoadingCam[i] = 0;
}

// ==========================================================================
// SATURN (bt1061): THE GAUGE THAT NAMES THE 105 KB.
//
// THE OPEN QUESTION IT ANSWERS. bt1050 measured, on three hardware screens,
// lk - kc = 104, 106 and 108 KB: every screen change reads ~105 KB that is
// NOT the .CAM, near-constant regardless of which screen, into a resource
// heap that is 3.94 MB and 23% full. At the measured hardware rate that is
// ~1 s of every flip. I guessed once (Abe's motion banks) and the guess was
// refuted at source -- Abe::ctor already pins them (Abe.cpp:877-916). So this
// build ships an instrument instead of a second guess.
//
// WHY NAME + COUNT + TOTAL, and not just a total. The three shapes the 105 KB
// could have need different fixes and a single number cannot tell them apart:
//   one big file      -> top name IS the answer, and pinning it is the fix
//   a few medium ones -> top name + count locate them in two captures
//   a long tail       -> count is large and top is small; the fix is a
//                        resource-level cache, not a pin
// The total is here as a CROSS-CHECK, not decoration: it must land on lk - kc
// from the same flip. If it comes up short, the missing bytes are read by a
// path that is not one of the two record readers, and that discrepancy would
// itself be the finding.
//
// .CAM records are excluded so the number is directly comparable to lk - kc.
// Both record-level readers are instrumented (the async LoadResourceFile_4551E0
// and the blocking LoadResourceFile_455270) -- there is no third one; every
// other CD path in the build goes through one of them or through the .CAM
// streamer.
//
// IT REPORTS A START SECTOR, NOT A NAME, and that is a deliberate trade. A
// name is up to 12 columns on a 40-column row that already carries five live
// gauges, and it costs a %s instantiation of the variadic Debug::Print. The
// record's start sector identifies it just as uniquely in four digits, and
// the offline side of the lookup is free -- tools read cd/data/R1.LVL's
// directory directly. Photo-legible beats self-describing when the photo is
// the only channel.
// ==========================================================================
static u32 sFlipTopBytes = 0;
static u32 sFlipTopSector = 0;
static u32 sFlipRecBytes = 0;

// SATURN 448.ao.1: row 23 `RD` (446.ao.10) retired with its answer, written in
// docs/HW_RESULTS.md: 446.ao.11 cut the re-reads 514 -> 156 KB, 446.ao.12 the
// files read 28 -> 18 over the reference route. The re-read tracking went with it.

// bt1065: `lz` -- the SH-2 cost of bt1064's LZ4 decode, over the same T0 window
// as lc/lk/ck. Shipped because the number I quoted for it was an ESTIMATE and I
// said so: ~22-27 ms per screen change, derived from the real streams (55.7%
// literal bytes, 44.3% match bytes, 38.4 tokens per 1000 output bytes) and the
// hardware-measured LWRAM 2.1x bus tax, but never measured on target. The whole
// compression case rests on decode being small against the ~216 ms of CD it
// buys back, and "small" was the one term nobody had weighed.
//
// RAW TICKS, DIVIDED ONCE at the read. bt1021's lesson exactly: the decode runs
// ~12 times per screen at ~2 ms each, and a millisecond clock accumulating per
// call would round several of those to zero and report a comfortable lie.
//
// IT COSTS NO OVERLAY ARITY. Row 9 drops `s` (the top record's start sector) to
// make room -- that field found ABEHOIST.BAN, the fix landed in bt1063, and ck
// has read 10 ever since. ck is the one worth keeping: it is the number that
// MOVES if the resource dossier ever reopens, and `s` only says who, which is
// one line away whenever ck says there is a who. Arity is what Debug::Print
// bills for (628 B for two rows going 6->7/8 args), so a swap is free and an
// addition is not.
extern "C" u32 Tethys_RawTicks(); // src/sys_saturn.cxx, ~208 ticks/ms

static void Tethys_NoteFlipRecord(const char_type* pName, u32 bytes, u32 startSector)
{
    // Skip .CAM records so ck is directly comparable to lk minus the background.
    // Scanned to the terminator rather than length-indexed because the record
    // name field is NOT null-guaranteed at 12 chars (LvlArchive.hpp:9).
    s32 n = 0;
    while (pName && pName[n])
    {
        n++;
    }
    if (n >= 4 && pName[n - 4] == '.' && pName[n - 3] == 'C' && pName[n - 2] == 'A' && pName[n - 1] == 'M')
    {
        return;
    }
    sFlipRecBytes += bytes;
    if (bytes > sFlipTopBytes)
    {
        sFlipTopBytes = bytes;
        sFlipTopSector = startSector;
    }
}

// Reset at T0 (Tethys_OnScreenChange), like every other flip gauge. bt1045's
// lesson, paid for twice: a counter cleared AFTER the work it counts reports
// zero forever, and the reset must share its window's boundary exactly.
extern "C" void Tethys_FlipRecordReset()
{
    sFlipTopBytes = 0;
    sFlipTopSector = 0;
    sFlipRecBytes = 0;
}

extern "C" u32 Tethys_FlipTopSector()
{
    return sFlipTopSector;
}

extern "C" u32 Tethys_FlipRecKb()
{
    return sFlipRecBytes >> 10;
}


// Wedge diagnostics (S7 round 6): a staging block that cannot fit is now a
// GENUINE working-set overflow (post-round-5 the CAM no longer stages -- the
// remaining wedges are factory BNDs like EXPLODE.BND on Slig+Mudokon+explosion
// screens whose resident set exceeds the 1,024,000 B heap). Name the SCREEN
// (the latched .CAM above) on the forensic fatal so a field photo says
// exactly which camera overflowed -- the input to deciding critical-path
// (asset reduction) vs skippable. The stuck file's sector count is already on
// overlay row 5 (q/st/sz), so it is not re-formatted here (keeps .text down).
extern "C" void Tethys_WedgeCensus(void);

// SATURN (ao262.13): THE SIZE THE WEDGE COULD NOT PLACE.
//
// Tethys_WedgeFatal has never said HOW BIG the block was that would not fit,
// and its own comment explains why: "The stuck file's sector count is already
// on overlay row 5 (q/st/sz)". That row was re-purposed -- row 5 now carries
// the sprite gauges (W p/u/kb/cf/rf/fp/sn) and Tethys_LoadingProbe, which fed
// q/st/sz, is DECLARED IN sys_saturn.cxx AND NEVER CALLED. And even if it
// still printed there, the fatal's own Tethys_WedgeCensus overwrites rows 3-10
// before the message is drawn, so the row it pointed at could not survive the
// screen it was meant to explain.
//
// The consequence is that every wedge photo for months has shown WHAT is in
// the heap and never HOW MUCH was being asked for -- so no one could tell a
// 20 KB shortfall (fragmentation; compaction is the fix) from a 200 KB one
// (the working set genuinely exceeds the heap; only assets or the cart fix
// that). Those need opposite work, and the number that separates them is one
// multiply that was already on the stack.
static u32 sTethysWedgeBytes = 0;
// ao262.15: ...AND WHICH FILE. The size alone got us from "is this 20 KB or
// 200?" to a shortlist, and the shortlist is FIVE: reading the delivered
// cd/data/R1.LVL directory, exactly five records occupy 12 sectors --
// ABETHROW.BAN, HIVE.BND, MUDCHSL.BAN, MUDLOTUS.BND, SLGSLEEP.BAN. They call
// for different fixes (SLGSLEEP would mean the pressure ladder frees a set the
// CURRENT screen immediately re-requests, which is a bug; the Mudokon pair
// would mean nothing but weight), so one more field settles it.
//   The three BCD bytes of the CdlLOC, RAW. Decoding them on target would cost
// two divisions and a subtraction of sLvlArchive's base; six nibbles cost a
// shift and a table, and the conversion is free offline where the LVL
// directory already lives. A fatal path should carry evidence out, not compute.
static u8 sTethysWedgeLoc[3] = {0, 0, 0};

// 0 until a retry actually spins, so a non-zero reading is never ambient: it is
// the wedge, or the last one this session.
extern "C" u32 Tethys_WedgeBytes()
{
    return sTethysWedgeBytes;
}

// 455.ao.1: pTag "wz " = the staging block would not fit (state 0), "cd " = the
// record cannot be read (state 2). Same evidence line: screen, KiB, CdlLOC.
static void Tethys_WedgeFatal(const char_type* pTag)
{
    // ao261.24b: print the occupant list FIRST, while the heap is still intact
    // -- Tethys_Fatal cannot do it (bt815) and the overlay is no longer on to
    // do it by accident. See the block at Tethys_WedgeCensus in sys_saturn.cxx.
    Tethys_WedgeCensus();
    // ao262.14: THE COLUMN BUDGET FORGOT ITS OWN PREFIX. ao262.13 sized this
    // message against 40 columns and shipped "...R1P15C05.CA 2" -- Tethys_Fatal
    // draws "TETHYS FATAL: <msg>", fourteen columns this code never counted, so
    // the number it existed to deliver was cut to its first digit. Budget, from
    // the left: 14 prefix + 6 "wedge " + 12 name + 1 + 5 digits + 1 'k' = 39.
    // KILOBYTES, not bytes, and that is not a compromise: the question this
    // number settles is "tens of KB (fragmentation) or hundreds (the working
    // set)", and four digits answer it with two columns to spare where seven
    // did not fit at all.
    // ao262.15 budget, counted with the fourteen columns Tethys_Fatal prepends
    // (the miss that truncated ao262.13): 14 + 3 "wz " + 8 name + 1 + 5 digits
    // + 1 'k' + 1 + 6 nibbles = 39 of 40, worst case; 36 for real numbers. The
    // ".CAM" is dropped from the name -- every camera ends in it, so those four
    // columns were carrying no information while the CdlLOC needs six.
    static char_type msg[32];
    char_type* p = msg;
    for (const char_type* s = pTag; *s; s++)
    {
        *p++ = *s;
    }
    const char_type* nm = sTethysLoadingCam[0] ? sTethysLoadingCam : "?";
    for (const char_type* s = nm; *s && *s != '.' && p < &msg[11]; s++)
    {
        *p++ = *s;
    }
    // ao262.13: ...AND THE SIZE, ON THE FATAL LINE ITSELF. Written by hand
    // rather than given a Debug::Print field because Print bills for arity and
    // for each distinct argument signature -- two attempts at putting it on an
    // overlay row came in 400 and 560 B under the HWRAM floor, and this one
    // costs a loop the fatal path runs once. It also lands where it is actually
    // needed: the fatal's own census overwrites rows 3-10, so any row this
    // message pointed at would be erased by the screen it explains. That is
    // exactly how the ORIGINAL note went stale ("already on overlay row 5").
    {
        *p++ = ' ';
        char_type digits[8];
        s32 nd = 0;
        u32 v = sTethysWedgeBytes >> 10; // KiB -- see the budget note above
        do
        {
            digits[nd++] = static_cast<char_type>('0' + static_cast<s32>(v % 10u));
            v /= 10u;
        } while (v != 0u && nd < 5);
        while (nd > 0)
        {
            *p++ = digits[--nd];
        }
        *p++ = 'k';
    }
    {
        static const char_type kHex[] = "0123456789abcdef";
        *p++ = ' ';
        for (s32 b = 0; b < 3; b++)
        {
            *p++ = kHex[(sTethysWedgeLoc[b] >> 4) & 15];
            *p++ = kHex[sTethysWedgeLoc[b] & 15];
        }
    }
    *p = 0;
    ALIVE_FATAL(msg);
}
#endif

class LoadingFile final  : public BaseGameObject
{
public:
    EXPORT LoadingFile* ctor_41E8A0(s32 pos, s32 size, TLoaderFn pFn, void* fnArg, Camera* pArray)
    {
        ctor_487E10(0); // DON'T add to BGE list

        SetVTable(this, 0x4BB088);

        gFilesPending_507714++;

        field_6_flags.Set(Options::eSurviveDeathReset_Bit9);
        field_6_flags.Set(Options::eUpdateDuringCamSwap_Bit10);

        field_14_fn = pFn;
        field_18_fn_arg = fnArg;
        field_10_size = size;

        field_4_typeId = Types::eLoadingFile_39;
        field_1C_pCamera = pArray;

        PSX_Pos_To_CdLoc_49B340(pos, &field_2A_cdLoc);

        field_28_state = 0;

        gLoadingFiles->Push_Back(this);

        return this;
    }

    EXPORT BaseGameObject* dtor_41E870()
    {
        SetVTable(this, 0x4BB088);

        gLoadingFiles->Remove_Item(this);

        gFilesPending_507714--;

        if (field_28_state != 0)
        {
            if (field_28_state != 7)
            {
                bLoadingAFile_50768C = 0;
            }
        }
        return dtor_487DF0();
    }

    EXPORT void DestroyOnState0_41EA50()
    {
        if (field_28_state == 0)
        {
            field_6_flags.Set(BaseGameObject::eDead_Bit3);
        }
    }

    virtual void VUpdate() override
    {
        VUpdate_41E900();
    }

    EXPORT void VUpdate_41E900()
    {
        switch (field_28_state)
        {
            case 0:
                if (!bLoadingAFile_50768C)
                {
                    field_20_ppRes = ResourceManager::Allocate_New_Block_454FE0(field_10_size << 11, ResourceManager::eFirstMatching);
                    if (field_20_ppRes)
                    {
                        ResourceManager::Header* pHeader = ResourceManager::Get_Header_455620(field_20_ppRes);
                        field_24_readBuffer = pHeader;
                        pHeader->field_8_type = ResourceManager::Resource_Pend;
                        ResourceManager::Increment_Pending_Count_4557A0();
                        bLoadingAFile_50768C = 1;
                        field_28_state = 1;
#ifdef TETHYS_SATURN
                        Tethys_gState0Retries = 0;
                        Tethys_gReadFails = 0; // 455.ao.1: a new file, a new count
#endif
                    }
                    else
                    {
                        ResourceManager::Reclaim_Memory_455660(200000u);
#ifdef TETHYS_SATURN
                        sTethysWedgeBytes = static_cast<u32>(field_10_size) << 11;
                        sTethysWedgeLoc[0] = field_2A_cdLoc.field_0_minute;
                        sTethysWedgeLoc[1] = field_2A_cdLoc.field_1_second;
                        sTethysWedgeLoc[2] = field_2A_cdLoc.field_2_sector;
                        // SATURN: on the 1,024,000 B heap this retry loop is
                        // the S7 wedge mode -- the whole-file staging block
                        // (field_10_size << 11) cannot fit, Reclaim no-ops
                        // while resources are pending, LoadingLoop never
                        // yields to the destroy pass, and the screen freezes
                        // forever with no CD activity (first hit: SLIG.BND,
                        // 82 sectors, at the C02->C03 flip).
                        ++Tethys_gState0Retries;

                        // Sticky-until-pressure (S7 round 4): the sticky Slig
                        // set (~250-300 K permanent) plus Abe's resident banks
                        // leaves ~68 K free at flip time, and a flip must
                        // stage the WHOLE new .CAM contiguously (72-111 K in
                        // R1P15 -- field round 4 wedged on R1P15C10.CAM, 41
                        // sectors, us 955,696). When staging cannot be
                        // served: drop the sticky refs (chunks with no other
                        // holder free up; ones the new queue already re-
                        // requested survive via their camera ref) and force a
                        // full compaction with the pending guard masked --
                        // safe here because bLoadingAFile==0 gates this state,
                        // so no file owns a read buffer and every pending
                        // file is buffer-less at state 0; live chunks are
                        // handle-addressed (the PSX ran this same compactor
                        // under gameplay) and eLocked ones are skipped. Cost:
                        // the next Slig screen re-stages its set once, into
                        // the ~300 K that just opened. Three passes because
                        // one list walk does not fully compact.
                        // ao261.24: RETRY THE RELEASE, do not fire it once.
                        // bt1053 wrote this as `== 10`, so a heap that was still
                        // fragmenting -- or that freed something a few frames
                        // later -- got exactly ONE pressure release out of the
                        // 600 retries before the fatal. The no-cart main menu
                        // (new in ao261.21, and the configuration with the
                        // smallest heap by 1.5 MB) is the first caller to spend
                        // all 600. Six attempts instead of one, at 10/110/.../510.
                        // This is a MITIGATION and is labelled as one: if the
                        // menu's working set genuinely exceeds the no-cart heap,
                        // no amount of compaction changes that and the death
                        // screen's occupant list is what settles it.
                        if (Tethys_gState0Retries % 100 == 10)
                        {
                            Tethys_ReleaseStickyResources();
                            Tethys_MenuPinsRelease(); // 442.ao.1: a lender, so it pays first
                            const s16 savedPending = sResources_Pending_Loading_9F0E38;
                            sResources_Pending_Loading_9F0E38 = 0;
                            ResourceManager::Reclaim_Memory_455660(0);
                            ResourceManager::Reclaim_Memory_455660(0);
                            ResourceManager::Reclaim_Memory_455660(0);
                            sResources_Pending_Loading_9F0E38 = savedPending;
                        }

                        // SATURN 490.ao.1: ten retries after the rung above, if
                        // the block still has no home, Abe's three idle banks
                        // go back to the heap (Tethys_EvictIdleAbeBanks, with
                        // the field report behind it) and the same masked
                        // compaction runs again. After the sticky references,
                        // not with them: those cost a re-read at a later
                        // screen, these cost one in the middle of play.
                        if (Tethys_gState0Retries % 100 == 20 && Tethys_EvictIdleAbeBanks() > 0)
                        {
                            const s16 savedPending = sResources_Pending_Loading_9F0E38;
                            sResources_Pending_Loading_9F0E38 = 0;
                            ResourceManager::Reclaim_Memory_455660(0);
                            ResourceManager::Reclaim_Memory_455660(0);
                            ResourceManager::Reclaim_Memory_455660(0);
                            sResources_Pending_Loading_9F0E38 = savedPending;
                        }

                        // Still stuck after the pressure release: turn ~10 s
                        // of silent spin into the forensic death screen. The
                        // fatal names the screen + the stuck file's sectors
                        // (Tethys_WedgeFatal), and the heap top-8 names the
                        // occupants.
                        if (Tethys_gState0Retries > 600)
                        {
                            Tethys_WedgeFatal("wz ");
                        }
#endif
                    }
                }
                break;

            case 1:
                if (PSX_CD_File_Seek_49B670(2, &field_2A_cdLoc))
                {
                    field_28_state = 2;
                }
                break;

            case 2:
                if (PSX_CD_File_Read_49B8B0(field_10_size, field_24_readBuffer))
                {
                    field_28_state = 3;
                    const s32 ioRet = PSX_CD_FileIOWait_49B900(1);
                    if (ioRet <= 0)
                    {
                        field_28_state = ioRet != -1 ? 4 : 1;
                    }
                    break;
                }
#ifdef TETHYS_SATURN
                // SATURN 455.ao.1: this state used to retry the same read every
                // update for ever, without a word. A medium fault no longer comes
                // back from the CD seam (src/cd_saturn.cxx recovers it, with a
                // screen), so a 0 here is structural -- no open file after a slot
                // theft, a record past the archive's end -- and never heals. Seek
                // again first, as AE's state machine does: the cursor is one
                // global and another reader may have moved it. Eight times, then
                // name the record (screen, KiB, CdlLOC) instead of freezing.
                field_28_state = 1;
                if (++Tethys_gReadFails > 8)
                {
                    sTethysWedgeBytes = static_cast<u32>(field_10_size) << 11;
                    sTethysWedgeLoc[0] = field_2A_cdLoc.field_0_minute;
                    sTethysWedgeLoc[1] = field_2A_cdLoc.field_1_second;
                    sTethysWedgeLoc[2] = field_2A_cdLoc.field_2_sector;
                    Tethys_WedgeFatal("cd ");
                }
#endif
                break;

            case 3:
            {
                const s32 ioRet = PSX_CD_FileIOWait_49B900(1);
                if (ioRet <= 0)
                {
                    field_28_state = ioRet != -1 ? 4 : 1;
                }
                break;
            }

            case 4:
                ResourceManager::Move_Resources_To_DArray_455430(
                    field_20_ppRes,
                    &field_1C_pCamera->field_0_array,
                    static_cast<u32>(field_10_size) << 11); // SATURN: block bound
                field_28_state = 5;
                break;

            case 5:
                if (field_14_fn)
                {
                    field_14_fn(field_18_fn_arg);
                }
                field_28_state = 6;
                bLoadingAFile_50768C = 0;
                break;

            case 6:
                ResourceManager::Decrement_Pending_Count_4557B0();
                field_6_flags.Set(BaseGameObject::eDead_Bit3);
                field_28_state = 7;
                break;

            default:
                return;
        }
    }

    virtual void VScreenChanged() override
    {
        // Stay alive
    }


    virtual BaseGameObject* VDestructor(s32 flags) override
    {
        return Vdtor_41EBB0(flags);
    }

    EXPORT LoadingFile* Vdtor_41EBB0(s32 flags)
    {
        dtor_41E870();
        if (flags & 1)
        {
            ao_delete_free_447540(this);
        }
        return this;
    }

#ifdef TETHYS_SATURN
    friend void Tethys_LoadingProbe(s32* pCount, s32* pState, s32* pSizeSectors);
#endif

    s32 field_10_size;
    TLoaderFn field_14_fn;
    void* field_18_fn_arg;
    Camera* field_1C_pCamera;
    u8** field_20_ppRes;
    void* field_24_readBuffer;
    s16 field_28_state;
    CdlLOC field_2A_cdLoc;
    s16 field_2E_pad;
};
ALIVE_ASSERT_SIZEOF(LoadingFile, 0x30);

#ifdef TETHYS_SATURN
// SATURN: is this a plausible pointer for heap bookkeeping? The S5 wild-jump
// fatal (pc ffffe1fa) froze a death screen whose rows 7+ never printed: the
// heap walkers below chased a corrupted chain into their OWN nested CPU
// exception. Every deref in the forensics must be range-checked.
static bool Tethys_PtrSane(const void* p)
{
    const u32 a = reinterpret_cast<u32>(p);
    if (a & 3)
    {
        return false;
    }
    return (a >= 0x06000000u && a < 0x06100000u) // HWRAM
        || (a >= 0x00200000u && a < 0x00300000u) // LWRAM
        || (a >= 0x02400000u && a < 0x02800000u) // cart RAM cached window (up to 4MB, S8 cart mode)
        || (a >= 0x22400000u && a < 0x22800000u); // cart uncached window (bt910 TETHYS_CART_UNCACHED A/B)
}

// SATURN: continuous physical-heap integrity check (live overlay row):
// 0 = every header stride is sane up to the heap end, else the byte offset
// of the first corrupt header. Localizes WHEN corruption starts instead of
// only seeing its wild-jump aftermath.
s32 Tethys_HeapCheck()
{
    const u8* pBase = sResourceHeap_50EE38;
    if (!pBase)
    {
        return 0;
    }
    const u8* pCur = pBase;
    const u8* pEnd = pBase + kResHeapSize;
    u32 guard = 0;
    while (pCur + sizeof(ResourceManager::Header) <= pEnd && guard++ <= 4096u)
    {
        const ResourceManager::Header* pHdr = reinterpret_cast<const ResourceManager::Header*>(pCur);
        if (pHdr->field_0_size < sizeof(ResourceManager::Header) || (pHdr->field_0_size & 3)
            || pCur + pHdr->field_0_size > pEnd)
        {
            return static_cast<s32>(pCur - pBase) | 1; // never 0
        }
        pCur += pHdr->field_0_size;
    }
    return 0;
}

// SATURN (S7): physical heap usage by stride walk -- used bytes + live block
// count of non-Free headers. The no-leak gate CANNOT use
// sManagedMemoryUsedSize_9F0E48: Allocate_New_Block adds the ROUNDED REQUEST
// (:1086) but Split_block declines to split when the remainder < a Header
// (:954-978) and FreeResource later subtracts the block's LARGER real size
// (:1359) -- up to 15 B of drift per alloc/free cycle, accumulating every
// lap. The walk reads what is physically there. Returns 0 on success, -1 on
// a corrupt stride (same detection as Tethys_HeapCheck).
s32 Tethys_HeapUsage(u32* pUsedBytes, u32* pLiveBlocks)
{
    *pUsedBytes = 0;
    *pLiveBlocks = 0;
    const u8* pBase = sResourceHeap_50EE38;
    if (!pBase)
    {
        return 0;
    }
    const u8* pCur = pBase;
    const u8* pEnd = pBase + kResHeapSize;
    u32 guard = 0;
    while (pCur + sizeof(ResourceManager::Header) <= pEnd && guard++ <= 4096u)
    {
        const ResourceManager::Header* pHdr = reinterpret_cast<const ResourceManager::Header*>(pCur);
        if (pHdr->field_0_size < sizeof(ResourceManager::Header) || (pHdr->field_0_size & 3)
            || pCur + pHdr->field_0_size > pEnd)
        {
            return -1;
        }
        if (pHdr->field_8_type != ResourceManager::Resource_Free)
        {
            *pUsedBytes += pHdr->field_0_size;
            (*pLiveBlocks)++;
        }
        pCur += pHdr->field_0_size;
    }
    return 0;
}

// SATURN: 425.ao.1 -- THE NUMBER A WEDGE PHOTO HAS NEVER CARRIED.
//
// A staging block that will not fit has two possible causes, and they call for
// OPPOSITE work: the heap is genuinely FULL (only a smaller resident set or
// lighter assets help) or it is FRAGMENTED (compaction does).  Nothing on the
// death screen separated them.  `us` was printed without its denominator -- and
// the denominator is not the 1,024,000 this file's own comments still quote: on
// the no-cart target main.cxx re-derives it DOWNWARD to 920,904 (969,928 since
// 485.ao.1, SATURN), so reading a
// field photo against the literal overstates the free space by 103,096 B.  That
// one missing number is what turned "the heap is full" into "it must be
// fragmentation" when the tester's two R1P16C10 wedges came in.
//
// So the row now carries us, the real cap, the free total, and this: the largest
// CONTIGUOUS free run, coalescing adjacent Resource_Free blocks exactly as
// Allocate_New_Block does before it measures a candidate.  mx close to fr means
// full; mx far below fr means fragmented.  Same stride walk as
// Tethys_HeapUsage, and like it, it only ever runs on the fatal path with the
// heap still intact.
u32 Tethys_HeapLargestFree()
{
    const u8* pBase = sResourceHeap_50EE38;
    if (!pBase)
    {
        return 0;
    }
    const u8* pCur = pBase;
    const u8* pEnd = pBase + kResHeapSize;
    u32 best = 0;
    u32 run = 0;
    u32 guard = 0;
    while (pCur + sizeof(ResourceManager::Header) <= pEnd && guard++ <= 4096u)
    {
        const ResourceManager::Header* pHdr = reinterpret_cast<const ResourceManager::Header*>(pCur);
        if (pHdr->field_0_size < sizeof(ResourceManager::Header) || (pHdr->field_0_size & 3)
            || pCur + pHdr->field_0_size > pEnd)
        {
            return best; // corrupt stride: report what was measured, never lie
        }
        if (pHdr->field_8_type == ResourceManager::Resource_Free)
        {
            run += pHdr->field_0_size;
            if (run > best)
            {
                best = run;
            }
        }
        else
        {
            run = 0;
        }
        pCur += pHdr->field_0_size;
    }
    return best;
}

// SATURN: fatal-time heap accounting (src/sys_saturn.cxx death screen) --
// the idx-th biggest non-Free block of the resource heap, by selection scan
// over the used chain (~174 nodes; only runs on the frozen fatal screen).
void Tethys_HeapTop(s32 idx, u32* pType, u32* pId, u32* pSize, u32* pRef)
{
    *pType = 0;
    *pId = 0;
    *pSize = 0;
    *pRef = 0;
    u32 prevSize = 0xFFFFFFFFu;
    u32 prevId = 0xFFFFFFFFu;
    for (s32 rank = 0; rank <= idx; rank++)
    {
        u32 bestSize = 0;
        u32 bestType = 0;
        u32 bestId = 0;
        u32 bestRef = 0;
        u32 guard = 0;
        for (ResourceManager::ResourceHeapItem* pItem = sFirstLinkedListItem_50EE2C;
             pItem && guard <= 375u;
             pItem = pItem->field_4_pNext, guard++)
        {
            if (!Tethys_PtrSane(pItem) || !Tethys_PtrSane(pItem->field_0_ptr))
            {
                break; // corrupted chain: report what accumulated so far
            }
            ResourceManager::Header* pHdr = ResourceManager::Get_Header_455620(&pItem->field_0_ptr);
            if (pHdr->field_8_type == ResourceManager::Resource_Free)
            {
                continue;
            }
            // Strictly below the previous rank; ties broken by id so equal
            // sizes are enumerated once each.
            if (pHdr->field_0_size > prevSize
                || (pHdr->field_0_size == prevSize && pHdr->field_C_id >= prevId))
            {
                continue;
            }
            if (pHdr->field_0_size > bestSize)
            {
                bestSize = pHdr->field_0_size;
                bestType = pHdr->field_8_type;
                bestId = pHdr->field_C_id;
                // SATURN (ao262.11): the USE COUNT, because it is what decides
                // whether releasing one holder actually returns the bytes.
                // FreeResource_Impl_4555B0 only marks a block Resource_Free at
                // refcount zero, so a 188 KB chunk with three holders is
                // untouchable by any single owner -- and a purge aimed at it is
                // a no-op wearing a fix's clothes. It replaces the rank digit on
                // the census row rather than adding a field: the rows already
                // print in rank order, and Debug::Print bills for ARITY (bt1065
                // measured 628 B for two rows going 6->7/8 args).
                bestRef = pHdr->field_4_ref_count;
            }
        }
        prevSize = bestSize;
        prevId = bestId;
        *pType = bestType;
        *pId = bestId;
        *pSize = bestSize;
        *pRef = bestRef;
    }
}

// SATURN: is (type, id) resident? -> block size, or -1.
s32 Tethys_HeapFind(u32 type, u32 id)
{
    u32 guard = 0;
    for (ResourceManager::ResourceHeapItem* pItem = sFirstLinkedListItem_50EE2C;
         pItem && guard <= 375u;
         pItem = pItem->field_4_pNext, guard++)
    {
        if (!Tethys_PtrSane(pItem) || !Tethys_PtrSane(pItem->field_0_ptr))
        {
            return -3; // corrupted chain
        }
        ResourceManager::Header* pHdr = ResourceManager::Get_Header_455620(&pItem->field_0_ptr);
        if (pHdr->field_8_type == type && pHdr->field_C_id == id)
        {
            return static_cast<s32>(pHdr->field_0_size);
        }
    }
    return -1;
}

// SATURN: same question asked of the PHYSICAL heap (header-to-header by
// size stride, list ignored). List-find -1 but raw-scan hit = the linked
// list lost the block (Reclaim compactor suspect -- code the PC build
// never exercises: its 5.12 MB heap feels no pressure at boot).
s32 Tethys_HeapScanRaw(u32 type, u32 id)
{
    const u8* pCur = sResourceHeap_50EE38;
    const u8* pEnd = sResourceHeap_50EE38 + kResHeapSize;
    u32 guard = 0;
    while (pCur + sizeof(ResourceManager::Header) <= pEnd && guard++ <= 2048u)
    {
        const ResourceManager::Header* pHdr = reinterpret_cast<const ResourceManager::Header*>(pCur);
        if (pHdr->field_8_type == type && pHdr->field_C_id == id)
        {
            return static_cast<s32>(pHdr->field_0_size);
        }
        if (pHdr->field_0_size < sizeof(ResourceManager::Header) || (pHdr->field_0_size & 3))
        {
            return -2; // stride corrupt: physical chain unwalkable past here
        }
        pCur += pHdr->field_0_size;
    }
    return -1;
}

// SATURN: which resident block CONTAINS pointer p? Physical stride walk
// (same hazards as Tethys_HeapScanRaw). Returns the offset of p inside the
// block (header included) with the owner's type/id in the out params, or
// -1 (p outside the heap / stride corrupt before reaching it). Names the
// object whose data a rogue OT prim lives in.
s32 Tethys_HeapOwner(const void* p, u32* pType, u32* pId)
{
    *pType = 0;
    *pId = 0;
    const u8* pTarget = static_cast<const u8*>(p);
    const u8* pCur = sResourceHeap_50EE38;
    const u8* pEnd = sResourceHeap_50EE38 + kResHeapSize;
    if (pTarget < pCur || pTarget >= pEnd)
    {
        return -1;
    }
    u32 guard = 0;
    while (pCur + sizeof(ResourceManager::Header) <= pEnd && guard++ <= 2048u)
    {
        const ResourceManager::Header* pHdr = reinterpret_cast<const ResourceManager::Header*>(pCur);
        if (pHdr->field_0_size < sizeof(ResourceManager::Header) || (pHdr->field_0_size & 3))
        {
            return -1; // stride corrupt before reaching p
        }
        if (pTarget < pCur + pHdr->field_0_size)
        {
            *pType = pHdr->field_8_type;
            *pId = pHdr->field_C_id;
            return static_cast<s32>(pTarget - pCur);
        }
        pCur += pHdr->field_0_size;
    }
    return -1;
}

// SATURN: S4 soft-hang forensics for the platform overlay (src/sys_saturn.cxx)
// -- the LoadingFile class is TU-local, so its head state is exposed here.
void Tethys_LoadingProbe(s32* pCount, s32* pState, s32* pSizeSectors)
{
    *pCount = -1;
    *pState = -1;
    *pSizeSectors = -1;
    if (gLoadingFiles && Tethys_PtrSane(gLoadingFiles))
    {
        *pCount = gLoadingFiles->Size();
        for (s32 i = 0; i < gLoadingFiles->Size(); i++)
        {
            LoadingFile* pFile = static_cast<LoadingFile*>(gLoadingFiles->ItemAt(i));
            if (pFile && !Tethys_PtrSane(pFile))
            {
                *pState = -3; // corrupted list
                break;
            }
            if (pFile)
            {
                *pState = pFile->field_28_state;
                *pSizeSectors = pFile->field_10_size;
                break;
            }
        }
    }
}

// SATURN 448.ao.4: the reads still waiting their turn, for the CD seam's merge
// (src/cd_saturn.cxx, Tethys_CdMergeSpan): the file-relative first sector and
// the length of every LoadingFile in state 0, i.e. created by this screen's
// requests and not yet given a buffer. A screen queues all of its files before
// LoadingLoop reads the first one (LoadResourceFile_4551E0 builds the
// LoadingFile at the request), so the seam sees the whole list from the start.
extern "C" s32 Tethys_PendingReads(s32* pPos, s32* pSec, s32 max)
{
    s32 k = 0;
    if (!gLoadingFiles || !Tethys_PtrSane(gLoadingFiles))
    {
        return 0;
    }
    for (s32 i = 0; i < gLoadingFiles->Size() && k < max; i++)
    {
        LoadingFile* pFile = static_cast<LoadingFile*>(gLoadingFiles->ItemAt(i));
        if (!pFile)
        {
            break;
        }
        if (pFile->field_28_state != 0 || pFile->field_6_flags.Get(BaseGameObject::eDead_Bit3))
        {
            continue;
        }
        pPos[k] = PSX_CdLoc_To_Pos_49B3B0(&pFile->field_2A_cdLoc);
        pSec[k] = pFile->field_10_size;
        k++;
    }
    return k;
}
#endif

#ifdef TETHYS_SATURN
// SATURN 418.ao.2: draws the loading icon through the flip's blank and
// presents it (src/renderer_saturn.cxx) -- declared HERE, ahead of its one
// call site below.
extern "C" void Tethys_PresentLoadingIcon();
#endif

void CC Game_ShowLoadingIcon_445EB0()
{
    const AnimRecord& rec = AO::AnimRec(AnimId::Loading_Icon2);
    u8** ppRes = ResourceManager::GetLoadedResource_4554F0(ResourceManager::Resource_Animation, rec.mResourceId, 1, 0);
    if (ppRes)
    {
        auto pParticle = ao_new<Particle>();
        if (pParticle)
        {
            pParticle->ctor_478880(FP_FromInteger(0), FP_FromInteger(0), rec.mFrameTableOffset, rec.mMaxW, rec.mMaxH, ppRes);
        }

        pParticle->field_10_anim.field_4_flags.Clear(AnimFlags::eBit15_bSemiTrans);
        pParticle->field_10_anim.field_4_flags.Set(AnimFlags::eBit16_bBlending);

        pParticle->field_10_anim.field_C_layer = Layer::eLayer_0;

        PrimHeader* local_ot[42] = {};
        PSX_DRAWENV drawEnv = {};

        PSX_SetDefDrawEnv_495EF0(&drawEnv, 0, 0, 640, 240);
        PSX_PutDrawEnv_495DD0(&drawEnv);
        PSX_DrawSync_496750(0);
        PSX_ClearOTag_496760(local_ot, 42);

        pParticle->field_10_anim.vRender(320, 220, local_ot, 0, 0);

        PSX_DrawOTag_4969F0(local_ot);
        PSX_DrawSync_496750(0);

#ifdef TETHYS_SATURN
        // SATURN 418.ao.2: THE ICON WAS DRAWN, THEN ERASED, THEN NEVER SHOWN.
        // The PSX draws it once into EACH half of VRAM (y and y + 240) because
        // its two framebuffers live there, and relies on neither being redrawn
        // during the load.  On Saturn every DrawOTag starts a fresh sprite list,
        // so the second, off-screen copy wiped the first -- and even the first
        // would never have been PRESENTED: the flip holds the sprite layer blank
        // (sSpritesBlanked) and faded to black for the whole load, and
        // LoadingLoop's VSync(0) presents nothing.  So: one draw, and the
        // renderer presents it through the blank.  See Tethys_PresentLoadingIcon.
        Tethys_PresentLoadingIcon();
#else
        PSX_ClearOTag_496760(local_ot, 42);

        pParticle->field_10_anim.vRender(320, gPsxDisplay_504C78.field_2_height + 220, local_ot, 0, 0);

        PSX_DrawOTag_4969F0(local_ot);
        PSX_DrawSync_496750(0);
#endif

        PSX_DISPENV dispEnv = {};
        PSX_SetDefDispEnv_4959D0(&dispEnv, 0, 0, 640, 240);
        PSX_PutDispEnv_495CE0(&dispEnv);
        pParticle->field_6_flags.Set(BaseGameObject::eDead_Bit3);
        bHideLoadingIcon_5076A0 = TRUE;
    }
}


void CC ResourceManager::On_Loaded_446C10(ResourceManager_FileRecord* pLoaded)
{
    for (s32 i = 0; i < pLoaded->field_10_file_sections_dArray.Size(); i++)
    {
        ResourceManager_FilePartRecord* pFilePart = pLoaded->field_10_file_sections_dArray.ItemAt(i);
        if (!pFilePart)
        {
            break;
        }

        u8** ppRes = ResourceManager::GetLoadedResource_4554F0(
            pFilePart->field_0_type,
            pFilePart->field_4_res_id,
            1,
            0);

        if (ppRes)
        {
            pFilePart->field_8_pCamera->field_0_array.Push_Back(ppRes);
#ifdef TETHYS_SATURN
            Tethys_StickyMaterialize(pFilePart->field_0_type, pFilePart->field_4_res_id); // SATURN: see the sticky block
#endif
        }

        ao_delete_free_447540(pFilePart);
    }

    // pLoaded is done with now, remove it
    ObjList_5009E0->Remove_Item(pLoaded);

    if (pLoaded)
    {
        // And destruct/free it
        pLoaded->dtor_447510();
        ao_delete_free_447540(pLoaded);
    }
}

void CC ResourceManager::LoadResource_446C90(const char_type* pFileName, u32 type, u32 resourceId, LoadMode loadMode, s16 bDontLoad)
{
    if (bDontLoad)
    {
        return;
    }

#ifdef TETHYS_SATURN
    Tethys_StickyRequest(pFileName, type, resourceId); // SATURN: see the sticky block above LoadingFile
#endif

    u8** ppExistingRes = ResourceManager::GetLoadedResource_4554F0(type, resourceId, 1, 0);
    if (ppExistingRes)
    {
        sCameraBeingLoaded_507C98->field_0_array.Push_Back(ppExistingRes);
        return;
    }

#ifdef TETHYS_SATURN
    // SATURN (bt990): the name is not in this level's archive index -- OG-legal
    // (see the absent-name block). Remember the (type,id) so the factory's own
    // CheckResourceIsLoaded, which runs on the LoadMode::LoadTlvs pass a moment
    // later, does not fatal on the resource this request could never produce.
    if (!Tethys_ArchiveHas(pFileName))
    {
        Tethys_NoteAbsent(type, resourceId);
        return;
    }
#endif

    if (loadMode == LoadMode::LoadResourceFromList_1)
    {
        for (s32 i = 0; i < ObjList_5009E0->Size(); i++)
        {
            ResourceManager_FileRecord* pExistingFileRec = ObjList_5009E0->ItemAt(i);
            if (!pExistingFileRec)
            {
                break;
            }

            ResourcesToLoadList* pListToLoad = pExistingFileRec->field_4_pResourcesToLoadList;
            bool found = false;
            if (pListToLoad)
            {
                if (pListToLoad->field_0_count > 0)
                {
                    for (s32 j = 0; j < pListToLoad->field_0_count; j++)
                    {
                        if (type == pListToLoad->field_4_items[j].field_0_type && resourceId == pListToLoad->field_4_items[j].field_4_res_id)
                        {
                            found = true;
                            break;
                        }
                    }
                }
            }
            else if (type == pExistingFileRec->field_8_type && resourceId == pExistingFileRec->field_C_resourceId)
            {
                found = true;
            }

            if (found)
            {
                auto pFilePart = ao_new<ResourceManager_FilePartRecord>();
                pFilePart->field_8_pCamera = sCameraBeingLoaded_507C98;
                pFilePart->field_0_type = type;
                pFilePart->field_4_res_id = resourceId;
                pExistingFileRec->field_10_file_sections_dArray.Push_Back(pFilePart);
                return;
            }
        }

        auto pFileRec = ao_new<ResourceManager_FileRecord>();
        if (pFileRec)
        {
            pFileRec->field_10_file_sections_dArray.ctor_4043E0(10);
            pFileRec->field_0_fileName = pFileName;
            pFileRec->field_4_pResourcesToLoadList = nullptr;
            pFileRec->field_8_type = type;
            pFileRec->field_C_resourceId = resourceId;

            auto pFilePart = ao_new<ResourceManager_FilePartRecord>();
            pFilePart->field_0_type = type;
            pFilePart->field_4_res_id = resourceId;
            pFilePart->field_8_pCamera = sCameraBeingLoaded_507C98;

            pFileRec->field_10_file_sections_dArray.Push_Back(pFilePart);

            pFileRec->field_1C_pGameObjFileRec = ResourceManager::LoadResourceFile(
                pFileName,
                ResourceManager::On_Loaded_446C10,
                pFileRec);
            ObjList_5009E0->Push_Back(pFileRec);
        }
    }
    else if (loadMode == LoadMode::LoadResource_2)
    {
        ResourceManager::LoadResourceFile_455270(pFileName, nullptr);
        u8** ppRes = ResourceManager::GetLoadedResource_4554F0(type, resourceId, 1, 0);
        if (ppRes)
        {
            sCameraBeingLoaded_507C98->field_0_array.Push_Back(ppRes);
        }
    }
}

void CC ResourceManager::LoadResourcesFromList_446E80(const char_type* pFileName, ResourcesToLoadList* pTypeAndIdList, LoadMode loadMode, s16 bDontLoad)
{
    // Debug_Print_Stub_48DD70("Requesting tag res %s\n", pFileName);

    if (bDontLoad)
    {
        return;
    }

#ifdef TETHYS_SATURN
    // SATURN: sticky heavyweights come through THIS entry too -- SLIG.BND
    // (the 82-sector wedge file) is requested as a list (Factory.cpp:784,
    // kSligResources_4BD1CC), not via LoadResource_446C90.
    for (s32 i = 0; i < pTypeAndIdList->field_0_count; i++)
    {
        Tethys_StickyRequest(pFileName,
                             pTypeAndIdList->field_4_items[i].field_0_type,
                             pTypeAndIdList->field_4_items[i].field_4_res_id);
    }
#endif

    // Check if all resources are already loaded
    bool allResourcesLoaded = true;
    for (s32 i = 0; i < pTypeAndIdList->field_0_count; i++)
    {
        while (!ResourceManager::GetLoadedResource_4554F0(
            pTypeAndIdList->field_4_items[i].field_0_type,
            pTypeAndIdList->field_4_items[i].field_4_res_id,
            0,
            0))
        {
            // A resource we need is missing
            allResourcesLoaded = false;
            break;
        }
    }

    // All resources that we required are already loaded
    if (allResourcesLoaded)
    {
        for (s32 i = 0; i < pTypeAndIdList->field_0_count; i++)
        {
            sCameraBeingLoaded_507C98->field_0_array.Push_Back(GetLoadedResource_4554F0(
                pTypeAndIdList->field_4_items[i].field_0_type,
                pTypeAndIdList->field_4_items[i].field_4_res_id,
                1,
                0));
        }
        return;
    }

#ifdef TETHYS_SATURN
    // SATURN (bt990): whole BNDs are level-scoped too -- SLOG.BND, PARAMITE.BND,
    // SCRAB.BND, ELMSTART.BND and ABEWELM.BND are referenced by factories yet
    // absent from R1.LVL. Same contract as LoadResource_446C90: tolerate the
    // index miss and remember every id in the list so their paired
    // CheckResourceIsLoaded calls stay quiet. After the resident check above, so
    // a list that IS already loaded still takes its refs.
    if (!Tethys_ArchiveHas(pFileName))
    {
        for (s32 i = 0; i < pTypeAndIdList->field_0_count; i++)
        {
            Tethys_NoteAbsent(pTypeAndIdList->field_4_items[i].field_0_type,
                              pTypeAndIdList->field_4_items[i].field_4_res_id);
        }
        return;
    }
#endif

    if (loadMode == LoadMode::LoadResourceFromList_1)
    {
        for (s32 i = 0; i < ObjList_5009E0->Size(); i++)
        {
            ResourceManager_FileRecord* pFileRec = ObjList_5009E0->ItemAt(i);
            if (!pFileRec)
            {
                break;
            }

            if (!strcmp(pFileName, pFileRec->field_0_fileName))
            {
                if (pTypeAndIdList->field_0_count == 0)
                {
                    return;
                }

                for (s32 j = 0; j < pTypeAndIdList->field_0_count; j++)
                {
                    auto pPart = ao_new<ResourceManager_FilePartRecord>();
                    pPart->field_0_type = pTypeAndIdList->field_4_items[j].field_0_type;
                    pPart->field_4_res_id = pTypeAndIdList->field_4_items[j].field_4_res_id;
                    pPart->field_8_pCamera = sCameraBeingLoaded_507C98;
                    pFileRec->field_10_file_sections_dArray.Push_Back(pPart);
                }
                return;
            }
        }

        auto pNewFileRec = ao_new<ResourceManager_FileRecord>();
        if (pNewFileRec)
        {
            pNewFileRec->field_10_file_sections_dArray.ctor_4043E0(10);
        }

        pNewFileRec->field_0_fileName = pFileName;
        pNewFileRec->field_4_pResourcesToLoadList = pTypeAndIdList;
        pNewFileRec->field_8_type = 0;
        pNewFileRec->field_C_resourceId = 0;

        // Check if all resources are already loaded
        if ((pTypeAndIdList->field_0_count & ~0x80000000))
        {
            for (s32 j = 0; j < pTypeAndIdList->field_0_count; j++)
            {
                auto pNewFilePart = ao_new<ResourceManager_FilePartRecord>();
                pNewFilePart->field_0_type = pTypeAndIdList->field_4_items[j].field_0_type;
                pNewFilePart->field_4_res_id = pTypeAndIdList->field_4_items[j].field_4_res_id;
                pNewFilePart->field_8_pCamera = sCameraBeingLoaded_507C98;
                pNewFileRec->field_10_file_sections_dArray.Push_Back(pNewFilePart);
            }
        }

        pNewFileRec->field_1C_pGameObjFileRec = ResourceManager::LoadResourceFile(
            pFileName,
            ResourceManager::On_Loaded_446C10,
            pNewFileRec);
        ObjList_5009E0->Push_Back(pNewFileRec);
    }
    else if (loadMode == LoadMode::LoadResource_2)
    {
        ResourceManager::LoadResourceFile_455270(pFileName, nullptr);
        for (s32 j = 0; j < pTypeAndIdList->field_0_count; j++)
        {
            u8** ppLoadedRes = ResourceManager::GetLoadedResource_4554F0(
                pTypeAndIdList->field_4_items[j].field_0_type,
                pTypeAndIdList->field_4_items[j].field_4_res_id,
                1,
                0);

            if (ppLoadedRes)
            {
                sCameraBeingLoaded_507C98->field_0_array.Push_Back(ppLoadedRes);
            }
        }
    }
}

void CC ResourceManager::WaitForPendingResources_41EA60(BaseGameObject* pObj)
{
    for (s32 i = 0; i < gLoadingFiles->Size(); i++)
    {
        BaseGameObject* pObjIter = gLoadingFiles->ItemAt(i);
        if (!pObjIter)
        {
            break;
        }

        auto pLoadingFile = static_cast<LoadingFile*>(pObjIter);
        if (!pObj || pObj == pLoadingFile->field_18_fn_arg)
        {
            while (pLoadingFile->field_28_state != 0)
            {
                if (pLoadingFile->field_6_flags.Get(BaseGameObject::eDead_Bit3))
                {
                    break;
                }
                pLoadingFile->VUpdate();
            }
            pLoadingFile->field_6_flags.Set(BaseGameObject::eDead_Bit3);
        }
    }
}

EXPORT void CC ResourceManager::LoadingLoop_41EAD0(s16 bShowLoadingIcon)
{
    GetGameAutoPlayer().DisableRecorder();


    while (gFilesPending_507714 > 0)
    {
        SYS_EventsPump_44FF90();

        for (s32 i = 0; i < gLoadingFiles->Size(); i++)
        {
            BaseGameObject* pObjIter = gLoadingFiles->ItemAt(i);
            if (!pObjIter)
            {
                break;
            }

            if (!pObjIter->field_6_flags.Get(BaseGameObject::eDead_Bit3))
            {
                pObjIter->VUpdate();
            }

            if (pObjIter->field_6_flags.Get(BaseGameObject::eDead_Bit3))
            {
                i = gLoadingFiles->RemoveAt(i);
                pObjIter->VDestructor(1);
            }
        }

        Odd_Sleep_48DD90(16u);
        PSX_VSync_496620(0);

        loading_ticks_5076A4++;

        if (bShowLoadingIcon)
        {
            if (!bHideLoadingIcon_5076A0 && loading_ticks_5076A4 > 180)
            {
                Game_ShowLoadingIcon_445EB0();
            }
        }
    }

     GetGameAutoPlayer().EnableRecorder();
}

void CC ResourceManager::Free_Resources_For_Camera_447170(Camera* pCamera)
{
    for (s32 i = 0; i < ObjList_5009E0->Size(); i++)
    {
        ResourceManager_FileRecord* pObjIter = ObjList_5009E0->ItemAt(i);
        if (!pObjIter)
        {
            break;
        }

        if (pObjIter->field_1C_pGameObjFileRec->field_28_state == 0)
        {
            // Remove/free file parts that belong to the cameraa
            auto pFileSecsArray = &pObjIter->field_10_file_sections_dArray;
            for (s32 j = 0; j < pFileSecsArray->Size(); j++)
            {
                ResourceManager_FilePartRecord* pFilePartRecord = pFileSecsArray->ItemAt(j);
                if (!pFilePartRecord)
                {
                    break;
                }

                if (pFilePartRecord->field_8_pCamera == pCamera)
                {
                    j = pFileSecsArray->RemoveAt(j);

                    // Only delete the record we just removed
                    ao_delete_free_447540(pFilePartRecord);
                }
                else
                {
                    LOG_WARNING("OG bug fix 0x" << pFilePartRecord << " would have been deleted here!");
                }
            }

            // Free the containing record if its section array is now empty
            if (pObjIter->field_10_file_sections_dArray.Empty())
            {
                if (pObjIter->field_1C_pGameObjFileRec)
                {
                    pObjIter->field_1C_pGameObjFileRec->DestroyOnState0_41EA50();
                }

                i = ObjList_5009E0->RemoveAt(i);
                pObjIter->dtor_447510();
                ao_delete_free_447540(pObjIter);
            }
        }
    }
}

s32 CC ResourceManager::SEQ_HashName_454EA0(const char_type* seqFileName)
{
    // Clamp max len
    size_t seqFileNameLength = strlen(seqFileName) - 1;
    if (seqFileNameLength > 8)
    {
        seqFileNameLength = 8;
    }

    // Iterate each s8 to calculate hash
    u32 hashId = 0;
    for (size_t index = 0; index < seqFileNameLength; index++)
    {
        s8 letter = seqFileName[index];
        if (letter == '.')
        {
            break;
        }

        const u32 temp = 10 * hashId;
        if (letter < '0' || letter > '9')
        {
            if (letter >= 'a')
            {
                if (letter <= 'z')
                {
                    letter -= ' ';
                }
            }
            hashId = letter % 10 + temp;
        }
        else
        {
            hashId = index || letter != '0' ? temp + letter - '0' : temp + 9;
        }
    }
    return hashId;
}

void CC ResourceManager::Init_454DA0()
{
    for (s32 i = 1; i < kLinkedListArraySize - 1; i++)
    {
        sResourceLinkedList_50E270[i].field_0_ptr = nullptr;
        sResourceLinkedList_50E270[i].field_4_pNext = &sResourceLinkedList_50E270[i + 1];
    }

    sResourceLinkedList_50E270[kLinkedListArraySize - 1].field_4_pNext = nullptr;

    sResourceLinkedList_50E270[0].field_0_ptr = &sResourceHeap_50EE38[sizeof(Header)];
    sResourceLinkedList_50E270[0].field_4_pNext = nullptr;

    Header* pHeader = Get_Header_455620(&sResourceLinkedList_50E270[0].field_0_ptr);
    pHeader->field_0_size = kResHeapSize;
    pHeader->field_8_type = Resource_Free;

    sFirstLinkedListItem_50EE2C = &sResourceLinkedList_50E270[0];
    sSecondLinkedListItem_50EE28 = &sResourceLinkedList_50E270[1];

    spResourceHeapStart_50EE30 = &sResourceHeap_50EE38[0];
    spResourceHeapEnd_9F0E3C = &sResourceHeap_50EE38[kResHeapSize - 1];
}

ResourceManager::ResourceHeapItem* ResourceManager::Push_List_Item()
{
    auto old = sSecondLinkedListItem_50EE28;
#ifdef TETHYS_SATURN
    // SATURN: the kLinkedListArraySize (375) node pool is a HARD cap on live
    // blocks; exhaustion used to null-write in the callers (Split_block /
    // Move_Resources) -> the BIOS-vector crash class. A bigger cart heap can
    // hold more concurrent blocks, so name it: a diagnosable fatal, not a wild
    // crash. If this ever fires, grow the node array (into cart RAM, not the
    // tight HWRAM .bss pool).
    if (!old)
    {
        ALIVE_FATAL("resource node pool exhausted (375)");
    }
#endif
    sSecondLinkedListItem_50EE28 = old->field_4_pNext;
    return old;
}


void ResourceManager::Pop_List_Item(ResourceHeapItem* pListItem)
{
    pListItem->field_0_ptr = nullptr;
    pListItem->field_4_pNext = sSecondLinkedListItem_50EE28; // point to the current
    sSecondLinkedListItem_50EE28 = pListItem;                // set current to old
}

ResourceManager::ResourceHeapItem* ResourceManager::Split_block(ResourceManager::ResourceHeapItem* pItem, s32 size)
{
    Header* pToSplit = Get_Header_455620(&pItem->field_0_ptr);
    const u32 sizeForNewRes = pToSplit->field_0_size - size;
    if (sizeForNewRes >= sizeof(Header))
    {
        ResourceHeapItem* pNewListItem = ResourceManager::Push_List_Item();
        pNewListItem->field_4_pNext = pItem->field_4_pNext; // New item points to old
        pItem->field_4_pNext = pNewListItem;                // Old item points to new

        pNewListItem->field_0_ptr = pItem->field_0_ptr + size; // Point the split point

        // Init header of split item
        Header* pHeader = Get_Header_455620(&pNewListItem->field_0_ptr);
        pHeader->field_0_size = sizeForNewRes;
        pHeader->field_8_type = Resource_Free;
        pHeader->field_4_ref_count = 0;
        pHeader->field_C_id = 0;

        // Update old size
        pToSplit->field_0_size = size;
    }

    return pItem;
}

#ifdef TETHYS_SATURN
// SATURN round 5: CAM streaming. Renderer sinks (src/renderer_saturn.cxx):
// Begin latches VDP2 VRAM + CRAM bank on first call; Palette writes the CAM's
// 256 CRAM entries; Pixels CPU-copies a run of the 320x224 plane into VDP2
// (row-stride remap 320->512 inside); End stamps the flip timer.

extern "C" void Tethys_CamStreamBegin();
extern "C" void Tethys_CamStreamPalette(const u8* pal512);
extern "C" void Tethys_CamStreamPixels(u32 absOff, const u8* src, u32 len);
extern "C" void Tethys_CamStreamEnd();
// SATURN (bt872): wipe the foreground sprite layer and PRESENT it before the
// new background is DMA'd to VDP2, so the old screen's foreground disappears
// FIRST (user request, 3rd ask). Renderer-side; see Tethys_ClearForegroundAndPresent.
extern "C" void Tethys_ClearForegroundAndPresent();
// EXACTLY 2,048 B of HWRAM scratch (bt978 replaced the 71,680 B latch-only
// sCamPix with a small dedicated buffer; bt1019 shrank it from 2,560 by moving
// BOTH CAM-stream duties -- sector bounce and palette assembly -- into the
// LWRAM bulk block below). Its remaining user is the boot-time ACTORPAL.R1
// read (src/main.cxx), capped at one sector by cd_saturn.cxx. HARD CONTRACT
// unchanged in kind: never read/write past the end -- the renderer's live CAM
// palette staging (sCamClut) sits in the adjacent .bss.
extern "C" u8* Tethys_CamStreamScratch();
// SATURN (bt1019): the bulk CD bounce -- 32 KB of LWRAM plus a 512 B palette
// tail, returning the sector capacity through pSectors. See the long note at
// Tethys_CamStreamBulk (src/renderer_saturn.cxx) for why it is not .bss, why
// LWRAM is a legal CD destination here, and why it is fatal rather than
// falling back.
extern "C" u8* Tethys_CamStreamBulk(u32* pSectors);
// SATURN (bt1061): the raw .CAM cache in cart RAM (src/cam_cache.cxx). Find
// returns a complete record or null; Claim reserves a slot to mirror a CD read
// into; Commit publishes it only once the End! sentinel has been seen. Every
// one of them is a no-op returning null/nothing without a cartridge, so the
// no-cart path is byte-identical to bt1053.
extern "C" void Tethys_DbufScratchForget();  // 427.ao.5: AliveLibAO/Animation.cpp
extern "C" u8* Tethys_CamCacheFind(const char_type* name, u32 sectors);
extern "C" u8* Tethys_CamCacheClaim(const char_type* name, u32 sectors);
extern "C" void Tethys_CamCacheCommit(u8* claimed);
// SATURN 426.ao.4: the path span, keyed on the record's file-relative start
// sector rather than its name -- a span is a run of sectors, and the position
// is what the LvlFileRecord already carries.
extern "C" u8* Tethys_CamCachePathFind(s32 start, u32 sectors);
// 427.ao.7: the door slots, which the span had made unreachable. See cam_cache.cxx.
extern "C" void Tethys_CamCacheNoteServed(const char_type* name, u32 sectors, const u8* mem);
extern "C" void Tethys_CamCachePreserveServed();
// SATURN (bt1064): the .CAM LZ4 container. Decoder in src/lz4_saturn.cxx,
// staging carved off the bulk block in src/renderer_saturn.cxx.
extern "C" u32 Tethys_Lz4Decode(const u8* src, u32 srcLen, u8* dst, u32 dstCap);
extern "C" const u32 Tethys_kLz4Block;
extern "C" u8* Tethys_CamStreamZOut();
extern "C" u8* Tethys_CamStreamZIn();
// SATURN 446.ao.4: the whole record in ONE CD read into VDP2 B1, decoded while
// it lands (src/cd_saturn.cxx Tethys_CdStream*, src/renderer_saturn.cxx for the
// buffer).
extern "C" u8* Tethys_CamStreamVram(u32* pSectors);
extern "C" s32 Tethys_CdStreamStart(s32 numSectors, void* pDst);
extern "C" s32 Tethys_CdStreamPoll(u32* pBytes);
extern "C" void Tethys_CdStreamStop();
extern "C" u32 Tethys_RawTicks();
extern "C" u32 Tethys_gCamStreamed;
// SATURN 446.ao.7: row 20 `LF h w d r` (renderer_saturn.cxx): head mark, and raw
// ticks spent in the fills, the LZ4 decoder and the B1 read-back.
extern "C" void Tethys_FlipStreamMark();
extern "C" u32 Tethys_gFlipSplitRaw[3];
// SATURN 446.ao.8: the .CAM read the screen change starts at T0, adopted by the
// reader when the record matches (Tethys_PrefetchCamFile, CamSectorReader).
extern "C" s32 Tethys_CdStreamBusy();
extern "C" s32 Tethys_CamCacheHasSlab();
extern "C" u32 Tethys_gCamPrefetched;
static s32 sCamPrefetchPos = -1; // start sector of that read, -1 = none
static s32 sCamPrefetchSec = 0;
// SATURN 446.ao.9: the heap compaction's move, by longwords (stdlib_saturn.cxx).
extern "C" void Tethys_MoveDown(void* pDst, const void* pSrc, u32 n);

namespace {
// SATURN 446.ao.4: a CPU read of VDP2 VRAM costs ~2 us whatever its width
// ([HW, Mimas 2026-09-21], 2 MB/s during display), so the B1 stream buffer is
// only ever read as aligned longwords, split into bytes here (big-endian: b[0]
// is the lowest address).
static void CopyFromVram(u8* dst, const u8* src, u32 n)
{
    const u32* p = reinterpret_cast<const u32*>(reinterpret_cast<u32>(src) & ~3u);
    u32 k = reinterpret_cast<u32>(src) & 3u;
    while (n)
    {
        union
        {
            u32 w;
            u8 b[4];
        } t;
        t.w = *p++;
        for (; k < 4u && n; k++, n--)
        {
            *dst++ = t.b[k];
        }
        k = 0;
    }
}

// Forward, chunk-at-a-time reader over one CD file record. Re-seeks before
// every read (the seam cursor is a single global -- LvlArchive.cpp precedent)
// and treats only a FileIOWait of -1 as a hard error (the Saturn seam returns
// 0 for "done", never 1). A failed read leaves the cursor unmoved, so the
// bounded retry re-seeks (OpenArchive precedent).
//
// SATURN (bt1019): reads secCap sectors per round-trip instead of one. This
// reader used to cost one GFS_Seek + one blocking GFS_Fread PER SECTOR, so a
// 72-111 KB .CAM meant 40-55 drive round-trips per screen flip -- the bulk of
// the transition stall. With a 16-sector bounce it is 3-4. Note for whoever
// reads the gauges next: Tethys_gCdReads counts SEAM CALLS, so it drops by the
// same factor; that is the fix landing, not reads going missing.
struct CamSectorReader
{
    // ================= raw layer: sectors, from CD or from the cart cache ===
    u8*  bounce;    // CD destination, the LWRAM bulk block
    const u8* mem;  // bt1061 cache HIT: the whole record already in cart RAM
    u8*  mirror;    // bt1061 cache FILL: copy each CD read here on the way past
    s32  basePos;   // file-relative start sector of the record
    s32  numSec;    // sectors in the record
    s32  nextSec;   // next sector index to fetch
    s32  secCap;    // sectors the bounce holds = max sectors per round-trip
    const u8* rsec; // current raw buffer
    u32  rOff;      // bytes consumed within it
    u32  rLen;      // valid bytes in it

    // ============ output layer: what Read/Pixels consume ====================
    // In pass-through this IS the raw buffer, no copy. In container mode it is
    // the decoded block. EVERYTHING ABOVE THIS STRUCT IS UNCHANGED by
    // compression -- the chunk walk, the palette assembly, the VDP2 pixel route
    // and the FG1/Anim heap fabrication all just consume bytes, and that is the
    // whole reason the container wraps the RECORD rather than each chunk.
    const u8* sec;
    u32  bufOff;
    u32  bufLen;

    // ================= bt1064 container =====================================
    u8*  zOut;      // 8,192 B decoded block
    u8*  zIn;       // 8,240 B compressed block (LZ4 incompressible bound)
    u32  zRemain;   // uncompressed bytes still owed by the header
    bool z;

    // ================= 446.ao.4 one-read stream =============================
    u8*  vram;      // the B1 buffer the whole record is landing in, else null
    u32  vLanded;   // bytes of it already handed to the raw layer

    bool bad;

    void Init(u8* pBounce, s32 base, s32 count, s32 cap)
    {
        bounce = pBounce;
        mem = nullptr;
        mirror = nullptr;
        basePos = base;
        numSec = count;
        nextSec = 0;
        secCap = cap > 0 ? cap : 1;
        rsec = nullptr;
        rOff = 0;
        rLen = 0;
        sec = nullptr;
        bufOff = 0;
        bufLen = 0;
        zOut = nullptr;
        zIn = nullptr;
        zRemain = 0;
        z = false;
        vram = nullptr;
        vLanded = 0;
        bad = false;
    }

    // Pull the next raw buffer: the whole remainder on a cache hit (it is RAM,
    // so slicing it would buy nothing), else one CD round trip of up to secCap
    // sectors.
    // SATURN 446.ao.7: every raw fill timed for row 20 `w` (CD waits, or a hit).
    bool RawFill()
    {
        const u32 t0 = Tethys_RawTicks();
        const bool ok = RawFillInner();
        Tethys_gFlipSplitRaw[0] += Tethys_RawTicks() - t0;
        return ok;
    }

    bool RawFillInner()
    {
        // SATURN 446.ao.4: a record in flight hands out what has landed since.
        if (vram)
        {
            return StreamFill();
        }
        if (nextSec >= numSec)
        {
            bad = true;
            return false;
        }
        // bt1069: back to all-or-nothing. bt1068 bounded this with a memSec so a
        // half-finished PREFETCH could still be used -- correct while there was a
        // prefetch, dead weight now that hardware retired it. A cache entry is
        // complete or it does not exist.
        if (mem)
        {
            rsec = mem + (static_cast<u32>(nextSec) << 11);
            rOff = 0;
            rLen = static_cast<u32>(numSec - nextSec) << 11;
            nextSec = numSec;
            return true;
        }
        // SATURN 446.ao.4: ONE read for the whole record when it fits the B1
        // buffer. Not on a cart cache fill (mirror), which copies whole reads
        // into its slot: that one keeps the bounce.
        if (nextSec == 0 && !mirror && StreamStart())
        {
            return StreamFill();
        }
        s32 want = numSec - nextSec;
        if (want > secCap)
        {
            want = secCap;
        }
        for (s32 attempt = 0; attempt < 8; attempt++)
        {
            // SATURN (bt1019): de-escalate to a single sector after two failed
            // wide attempts. A wide read can fail STRUCTURALLY rather than
            // transiently -- the seam demands the full numSectors<<11 bytes, and
            // a record ending on the last, partial sector of the .LVL returns
            // fewer -- so retrying the same width eight times would spend eight
            // round-trips to fail anyway. One sector always fits inside the
            // record and restores the pre-bt1019 behaviour exactly.
            const s32 n = (attempt < 2) ? want : 1;
            CdlLOC loc;
            PSX_Pos_To_CdLoc_49B340(basePos + nextSec, &loc);
            if (PSX_CD_File_Seek_49B670(2, &loc)
                && PSX_CD_File_Read_49B8B0(n, bounce)
                && PSX_CD_FileIOWait_49B900(0) != -1)
            {
                // SATURN (bt1061): mirror into the cache slot BEFORE nextSec
                // advances, so the destination offset is this fill's own start
                // sector. Longwords: the bounce is 4-aligned and the slot base
                // is sector-aligned, so both ends are aligned by construction
                // here (unlike Read/Pixels, whose callers hand in arbitrary
                // offsets and which therefore test at runtime).
                if (mirror)
                {
                    const u32* pS = reinterpret_cast<const u32*>(bounce);
                    u32* pD = reinterpret_cast<u32*>(mirror + (static_cast<u32>(nextSec) << 11));
                    const u32 words = (static_cast<u32>(n) << 11) >> 2;
                    for (u32 k = 0; k < words; k++)
                    {
                        pD[k] = pS[k];
                    }
                }
                nextSec += n;
                rsec = bounce;
                rOff = 0;
                rLen = static_cast<u32>(n) << 11;
                return true;
            }
        }
        bad = true;
        return false;
    }

    // SATURN 446.ao.4 ================= the one-read stream ===================
    bool StreamStart()
    {
        u32 cap = 0;
        u8* v = Tethys_CamStreamVram(&cap);
        if (!v || static_cast<u32>(numSec) > cap)
        {
            return false;
        }
        // SATURN 446.ao.8: the screen change may have started this very read at
        // T0; adopt it while it is still in flight. Any other read in between
        // stopped it, and a different record is restarted here as before.
        const bool adopt = sCamPrefetchPos == basePos && sCamPrefetchSec == numSec
                           && Tethys_CdStreamBusy();
        sCamPrefetchPos = -1;
        if (adopt)
        {
            Tethys_gCamPrefetched++;
        }
        else
        {
            CdlLOC loc;
            PSX_Pos_To_CdLoc_49B340(basePos, &loc);
            if (!PSX_CD_File_Seek_49B670(2, &loc) || !Tethys_CdStreamStart(numSec, v))
            {
                return false; // nothing consumed yet: the bounce path takes over
            }
        }
        vram = v;
        vLanded = 0;
        nextSec = numSec;
        Tethys_gCamStreamed++;
        return true;
    }

    // Wait until a sector more than was handed out has landed (or the read has
    // ended), then expose it as the next raw window. A read that stops moving
    // for 5 s is torn, and the caller already names the file.
    bool StreamFill()
    {
        const u32 t0 = Tethys_RawTicks();
        for (;;)
        {
            u32 bytes = 0;
            const s32 st = Tethys_CdStreamPoll(&bytes);
            bytes &= ~3u;
            if (bytes >= vLanded + 2048u || (st == 0 && bytes > vLanded))
            {
                rsec = vram + vLanded;
                rOff = 0;
                rLen = bytes - vLanded;
                vLanded = bytes;
                return true;
            }
            // SATURN 477.ao.1: signed. Tethys_RawTicks can read 65,536 ticks
            // (315 ms) in the FUTURE: SRL::Timer::Capture reads the FRT before
            // its overflow counter (sys_saturn.cxx, the TETHYS_PD banner). A t0
            // taken in that window made the unsigned difference ~4.29e9 on the
            // first wait and tore a healthy read: 473.ao.1, "CAM stream: torn
            // L1P02C09", field-reported. Signed, such a t0 only delays the
            // verdict by 315 ms.
            if (st <= 0 || static_cast<s32>(Tethys_RawTicks() - t0) > static_cast<s32>(5u * 208000u))
            {
                Tethys_CdStreamStop();
                bad = true;
                return false;
            }
        }
    }

    // After the walk: let GFS report the read complete, else stop it, so no
    // read is left writing into B1.
    void StreamClose()
    {
        if (vram)
        {
            u32 bytes = 0;
            for (u32 k = 0; k < 64u && Tethys_CdStreamPoll(&bytes) > 0; k++)
            {
            }
            Tethys_CdStreamStop();
            vram = nullptr;
        }
    }

    // Copy n RAW bytes forward, spanning refills. Used only by the container
    // path (block lengths and compressed blocks); pass-through never calls it.
    void RawRead(u8* dst, u32 n)
    {
        while (n && !bad)
        {
            if (rOff >= rLen && !RawFill())
            {
                return;
            }
            u32 take = rLen - rOff;
            if (take > n)
            {
                take = n;
            }
            const u8* pSrc = &rsec[rOff];
            u32 i = 0;
            if (vram)
            {
                const u32 tR = Tethys_RawTicks(); // 446.ao.7: row 20 `r`
                CopyFromVram(dst, pSrc, take); // 446.ao.4: longword reads only
                Tethys_gFlipSplitRaw[2] += Tethys_RawTicks() - tR;
                i = take;
            }
            else if (((reinterpret_cast<u32>(dst) | reinterpret_cast<u32>(pSrc)) & 3u) == 0)
            {
                u32* pD = reinterpret_cast<u32*>(dst);
                const u32* pS = reinterpret_cast<const u32*>(pSrc);
                const u32 words = take >> 2;
                for (u32 k = 0; k < words; k++)
                {
                    pD[k] = pS[k];
                }
                i = words << 2;
            }
            for (; i < take; i++)
            {
                dst[i] = pSrc[i];
            }
            dst += take;
            rOff += take;
            n -= take;
        }
    }

    // SATURN (bt1064): decide the record's format ONCE, by PEEKING rather than
    // consuming -- a raw .CAM has no header to skip, and rewinding a CD cursor
    // mid-record is exactly the kind of state nobody would ever test. RawFill
    // hands back at least one whole sector, so the 8-byte container header is
    // always contiguous at the start of it. Both forms stay legal on disc,
    // which is what lets a half-converted cd/data still boot.
    bool Open()
    {
        if (!RawFill())
        {
            return false;
        }
        if (rLen >= 8u && rsec[0] == 'C' && rsec[1] == 'Z' && rsec[2] == '4' && rsec[3] == 1)
        {
            z = true;
            zRemain = (static_cast<u32>(rsec[4]) << 24) | (static_cast<u32>(rsec[5]) << 16)
                    | (static_cast<u32>(rsec[6]) << 8) | static_cast<u32>(rsec[7]);
            rOff = 8;
            zOut = Tethys_CamStreamZOut();
            zIn = Tethys_CamStreamZIn();
            return true;
        }
        // Raw record: hand the buffer we just peeked straight to the output
        // layer rather than dropping it, and mark the raw layer spent.
        sec = rsec;
        bufOff = 0;
        bufLen = rLen;
        rOff = rLen;
        return true;
    }

    bool Fill()
    {
        if (!z)
        {
            if (!RawFill())
            {
                return false;
            }
            sec = rsec;
            bufOff = 0;
            bufLen = rLen;
            rOff = rLen;
            return true;
        }
        if (zRemain == 0u)
        {
            bad = true; // the walk wants more than the header promised
            return false;
        }
        u8 hdr[2];
        RawRead(hdr, 2);
        if (bad)
        {
            return false;
        }
        const u32 clen = (static_cast<u32>(hdr[0]) << 8) | static_cast<u32>(hdr[1]);
        if (clen == 0u || clen > 8240u) // the converter's own u16 / worst-case bound
        {
            bad = true;
            return false;
        }
        RawRead(zIn, clen);
        if (bad)
        {
            return false;
        }
        const u32 want = (zRemain < Tethys_kLz4Block) ? zRemain : Tethys_kLz4Block;
        // SATURN: bt1126 -- lz retired WITH its bracket. Measured 49-92 ms
        // against ~216 ms of CD bought; the 8:1 trade holds and the question
        // is closed, so the two FRT reads per block go with the column.
        // SATURN 446.ao.7: a bracket again, for one diagnostic build (row 20 `d`).
        const u32 tD = Tethys_RawTicks();
        const u32 got = Tethys_Lz4Decode(zIn, clen, zOut, want);
        Tethys_gFlipSplitRaw[1] += Tethys_RawTicks() - tD;

        if (got != want) // short or long is corruption; malformed input returns 0
        {
            bad = true;
            return false;
        }
        zRemain -= got;
        sec = zOut;
        bufOff = 0;
        bufLen = got;
        return true;
    }

    // Copy n bytes forward into dst, spanning refills as needed.
    void Read(u8* dst, u32 n)
    {
        while (n && !bad)
        {
            if (bufOff >= bufLen && !Fill())
            {
                return;
            }
            u32 take = bufLen - bufOff;
            if (take > n)
            {
                take = n;
            }
            // SATURN (bt1051): hoist the source out of the struct and move
            // longwords. `sec` and `bufOff` are members, so the stock body
            // re-derives the address on every byte; this runs over every
            // non-pixel byte of every .CAM. Alignment is TESTED rather than
            // argued -- the byte tail below is the stock loop and takes over
            // whenever the test fails, so the change cannot be wrong, only
            // sometimes ineffective.
            const u8* pSrc = &sec[bufOff];
            u32 i = 0;
            if (((reinterpret_cast<u32>(dst) | reinterpret_cast<u32>(pSrc)) & 3u) == 0)
            {
                u32* pD = reinterpret_cast<u32*>(dst);
                const u32* pS = reinterpret_cast<const u32*>(pSrc);
                const u32 words = take >> 2;
                for (u32 k = 0; k < words; k++)
                {
                    pD[k] = pS[k];
                }
                i = words << 2;
            }
            for (; i < take; i++)
            {
                dst[i] = pSrc[i];
            }
            dst += take;
            bufOff += take;
            n -= take;
        }
    }

    // Route n bytes of the pixel plane to VDP2 with no intermediate copy;
    // absOff = the plane offset of the first byte produced by this call.
    void Pixels(u32 absOff, u32 n)
    {
        u32 produced = 0;
        while (n && !bad)
        {
            if (bufOff >= bufLen && !Fill())
            {
                return;
            }
            u32 take = bufLen - bufOff;
            if (take > n)
            {
                take = n;
            }
            Tethys_CamStreamPixels(absOff + produced, &sec[bufOff], take);
            bufOff += take;
            produced += take;
            n -= take;
        }
    }
};
} // namespace

// Fail loud naming the offending .CAM (project rule -- LoadResourceFile_4551E0
// hardened the sibling path the same way). [[noreturn]] via ALIVE_FATAL.
static void Tethys_CamStreamFatal(const char_type* pWhat, const char_type* pName)
{
    static char_type msg[40];
    char_type* p = msg;
    for (const char_type* s = pWhat; *s && p < &msg[31]; s++)
    {
        *p++ = *s;
    }
    for (const char_type* s = pName; *s && p < &msg[39]; s++)
    {
        *p++ = *s;
    }
    *p = 0;
    ALIVE_FATAL(msg);
}

#ifdef TETHYS_SATURN
// SATURN 426.ao.4 -- PRELOAD A WHOLE PATH'S BACKGROUNDS IN ONE CD COMMAND.
//
// Called from Map::GoTo_Camera the moment the path changes, BEFORE camera[0] is
// built, so the screen you arrive on is served from the span like every other
// one in the path.
//
// WHY ONE COMMAND COVERS A PATH: the .LVL is ordered by TYPE, so all the .CAM
// records sit together and a single path's are adjacent. Measured over the
// fourteen delivered packs: 73 of the 74 paths are STRICTLY contiguous, and the
// worst gap in the whole game is 17 sectors -- 112 ms of sectors nobody asked
// for, once, against the 109.6 ms EACH that every extra command costs. Reading
// the span blind is therefore cheaper than being clever about the holes.
//
// EVERY FAILURE IS A MISS, NEVER A FAULT: no cartridge, a path larger than the
// slab can lend, a record the archive does not have, a short or failed read --
// each leaves the span unpublished and the per-screen path below runs exactly
// as it did in 426.ao.3. There is deliberately NO RETRY here: the ordinary
// reader keeps its own eight-attempt ladder and will take the screen from CD.
extern "C" u8* Tethys_CamCachePathClaim(u32 sectors);
extern "C" void Tethys_CamCachePathCommit(s32 base, u32 sectors);

extern "C" void Tethys_CamPathPreload(const void* pCamNames, s32 count)
{
    if (!pCamNames || count <= 0)
    {
        return;
    }

    // The path's camera-name grid is the authoritative list of its screens --
    // the same array GoTo_Camera walks to find the current camera's index -- so
    // this asks the archive about exactly the records the path can reach.
    s32 lo = 0x7FFFFFFF;
    s32 hi = -1;
    const char_type* pN = static_cast<const char_type*>(pCamNames);
    for (s32 i = 0; i < count; i++, pN += sizeof(CameraName))
    {
        if (!pN[0])
        {
            continue; // empty grid cell; Create_Camera_445BE0 returns null too
        }
        char_type nm[16] = {};
        for (s32 k = 0; k < static_cast<s32>(sizeof(CameraName)); k++)
        {
            nm[k] = pN[k];
        }
        nm[8] = '.';
        nm[9] = 'C';
        nm[10] = 'A';
        nm[11] = 'M';
        const LvlFileRecord* pRec = sLvlArchive_4FFD60.Find_File_Record_41BED0(nm);
        if (!pRec)
        {
            continue;
        }
        const s32 end = pRec->field_C_start_sector + pRec->field_10_num_sectors;
        if (pRec->field_C_start_sector < lo)
        {
            lo = pRec->field_C_start_sector;
        }
        if (end > hi)
        {
            hi = end;
        }
    }
    if (hi < 0 || lo >= hi)
    {
        return;
    }

    // SATURN 427.ao.7: BEFORE the span is re-reserved, and it has to be before --
    // the record being saved is sitting inside the span this call is about to
    // hand over to the next path.
    Tethys_CamCachePreserveServed();

    const u32 span = static_cast<u32>(hi - lo);
    u8* pDst = Tethys_CamCachePathClaim(span);
    if (!pDst)
    {
        return; // no cart, or this path wants more than the slab can lend
    }

    CdlLOC loc = {};
    PSX_Pos_To_CdLoc_49B340(sLvlArchive_4FFD60.field_4_cd_pos + lo, &loc);
    if (PSX_CD_File_Seek_49B670(2, &loc)
        && PSX_CD_File_Read_49B8B0(static_cast<s32>(span), pDst)
        && PSX_CD_FileIOWait_49B900(0) != -1)
    {
        Tethys_CamCachePathCommit(lo, span);
    }
    else
    {
        Tethys_CamCachePathClaim(0); // unreserve: the slots come back
    }
}
#endif

// SATURN 446.ao.8 -- THE NEW SCREEN'S .CAM READ STARTS AT T0. Row 20 of 446.ao.7
// measured the one-read stream waiting 100-137 ms for its CD command (w) AFTER
// a head of 166-248 ms (h: the teardown, the heap compaction, GoTo_Camera) in
// which the drive sits idle (lc - w <= q1 on all nine flips of the capture).
// Map::ScreenChange_4444D0 now issues that same single command at T0, so its
// latency runs under the head; StreamStart adopts it when the record matches,
// and any other read in between stops it exactly as it stopped a stream before.
// Not the predictive prefetch retired at bt1069 (cam_cache.cxx): one command a
// flip, for the screen already chosen, never during play. B1 is the same buffer.
void CC ResourceManager::Tethys_PrefetchCamFile(const char_type* pName)
{
    sCamPrefetchPos = -1;
    if (Tethys_CamCacheHasSlab())
    {
        return; // a cart mirrors the miss through the bounce: no stream to start
    }
    LvlFileRecord* pRec = sLvlArchive_4FFD60.Find_File_Record_41BED0(pName);
    u32 cap = 0;
    u8* v = Tethys_CamStreamVram(&cap);
    if (!pRec || !v)
    {
        return;
    }
    const s32 numSec = static_cast<s32>(pRec->field_10_num_sectors);
    if (numSec <= 0 || static_cast<u32>(numSec) > cap)
    {
        return;
    }
    const s32 pos = sLvlArchive_4FFD60.field_4_cd_pos + pRec->field_C_start_sector;
    CdlLOC loc;
    PSX_Pos_To_CdLoc_49B340(pos, &loc);
    if (PSX_CD_File_Seek_49B670(2, &loc) && Tethys_CdStreamStart(numSec, v))
    {
        sCamPrefetchPos = pos;
        sCamPrefetchSec = numSec;
    }
}

void CC ResourceManager::Tethys_StreamCamFile(Camera* pCamera, bool bitsOnly, bool bRefillFg1)
{
    // SATURN 485.ao.1: the refill is a variant of the refresh, never of a full
    // stream (see the declaration).
    bRefillFg1 = bRefillFg1 && bitsOnly;
    Tethys_NoteCamLoad(pCamera->field_1E_fileName); // bt993: name the screen for the wedge fatal
    Tethys_FlipStreamMark(); // SATURN 446.ao.7: row 20 `h` ends here
    LvlFileRecord* pRec = sLvlArchive_4FFD60.Find_File_Record_41BED0(pCamera->field_1E_fileName);
    if (!pRec)
    {
        Tethys_CamStreamFatal("CAM stream: CD miss ", pCamera->field_1E_fileName);
    }
    // SATURN 442.ao.1: the menu pins arm on their first page, or go back to the
    // heap BEFORE a stream it could not otherwise serve. See the busy flag below.
    Tethys_MenuPinsBeforeStream(pCamera->field_1E_fileName);

    // SATURN (bt1049) counted this file's bytes here as `kc`; bt1051 RETIRES it
    // with the answer. On hardware, lk - kc read 104, 106 and 108 KB across
    // three screens while kc itself was 92, 92 and 154 -- so the non-.CAM
    // traffic is ~105 KB on EVERY flip, near-constant, into a resource heap
    // that is 3.94 MB and 23% full. That is ~1 s of every screen change spent
    // re-reading what memory we already have could simply keep.

    // SATURN (bt872): the foreground must vanish BEFORE the background swaps.
    // Present one blank-foreground frame now, while VDP2 still shows the OLD
    // background, so the old screen's sprites are gone the instant the new
    // Bits land (otherwise the frozen VDP1 buffer paints them over the new bg
    // for the whole synchronous stall). The sprite list was already emptied by
    // Tethys_OnScreenChange at the top of ScreenChange_4444D0; this commits it.
    // SATURN (bt1051): DELETED, and this one is the only change in the build
    // that can be seen rather than measured -- read the next paragraph before
    // restoring it.
    //   Tethys_ClearForegroundAndPresent() stood here. It costs a whole vblank
    // (16.7 ms) because it Synchronizes, and it was written in bt872 when
    // Tethys_OnScreenChange only EMPTIED the sprite list without presenting it.
    // bt947 then added a present at T0 itself, for the same symptom, and this
    // call became a second one: by the time it runs sFrameSpriteCount is 0 and
    // sSpritesBlanked is 1, so FlushSprites submits nothing and the vblank buys
    // an identical frame. Self-verifying if it is ever doubted -- Tethys_gFgClears
    // counts these and drops from 2 to 1 per flip.
    //   THE RISK IS VISUAL, NOT NUMERIC. The bug both presents exist to prevent
    // is the OLD screen's foreground lingering over the NEW background for the
    // whole synchronous load. If that ever comes back, this line is the first
    // suspect and restoring it is a one-line revert. It is deliberately in the
    // Ymir build BEFORE the hardware build so the flip can be watched once.

    // SATURN 418.ao.2: RESTORED -- bt1051's deletion above came back exactly
    // as its own note predicted.  Reported on the menu -> "Chargement" flip
    // (S1P01C01 -> S1P01C21): the main menu's FG1 ring stayed on screen for a
    // few frames OVER the new background.  That frame is the tell: Menu::
    // ToLoading had already switched the menu to Empty_Render, so the last
    // frame composed on C01 held the FG1 ring and nothing else -- and that ring
    // alone is what survived into C21.  The T0 present is not enough on its own:
    // VDP1 is double-buffered, a present DRAWS into the back buffer, and nothing
    // presents again during the synchronous CAM stream (LoadingLoop's VSync(0)
    // does not present), so the screen can still be showing the frame BEFORE
    // T0 when the new Bits land.  This second present is what puts the blank
    // buffer on screen first.  Cost: one vblank per flip -- the bt872..bt1050
    // behaviour, which is known-good.
    Tethys_ClearForegroundAndPresent();

    // Latch VDP2 first (Begin's one-time LoadBitmap + re-blank; bt978: its
    // DMA source is a fake HWRAM span, the scratch is a separate dedicated
    // buffer -- no ordering constraint between them remains).
    Tethys_CamStreamBegin();

    // SATURN (bt1019): one LWRAM block -- the sector bounce, then 512 B of
    // palette assembly immediately past it. The palette MUST NOT alias the
    // bounce (Read copies out of the bounce into it), which is what sitting
    // past the sector area guarantees; deriving its address from the sector
    // count means there is no second symbol to keep in sync with the renderer.
    u32 bulkSectors = 0;
    u8* bounce = Tethys_CamStreamBulk(&bulkSectors);
    u8* palBuf = bounce + (bulkSectors << 11);

    CamSectorReader rd;
    rd.Init(bounce, sLvlArchive_4FFD60.field_4_cd_pos + pRec->field_C_start_sector,
            pRec->field_10_num_sectors, static_cast<s32>(bulkSectors));

    // SATURN (bt1061): THE CACHE. A hit removes this screen's .CAM from the
    // flip entirely -- 92-154 KB of the 196-262 KB a flip reads, against a
    // screen change that is 72-74% CD [HW]. A miss runs the identical CD path
    // and mirrors it into a slot on the way past, so the SECOND visit is free.
    // Both calls are best-effort and return null without a cartridge, which is
    // the whole of the no-cart behaviour: byte-identical to bt1053.
    const u32 camSectors = static_cast<u32>(pRec->field_10_num_sectors);
    // SATURN 426.ao.4: THE PATH SPAN FIRST. It holds every screen of the path we
    // are in, read in ONE command at the path boundary, so inside a path this is
    // where every flip is served and the slots below never see a miss. What the
    // slots are for now is the doors already walked through, which is the one
    // case a span of the CURRENT path cannot cover by construction.
    rd.mem = Tethys_CamCachePathFind(pRec->field_C_start_sector, camSectors);
    if (rd.mem)
    {
        // SATURN 427.ao.7: remember WHICH screen the span just served and where
        // it sits inside it. At the next path boundary that record is the one we
        // are walking away from, and the one we come back to if we re-cross the
        // door -- so it is copied into a slot before the span is overwritten.
        Tethys_CamCacheNoteServed(pCamera->field_1E_fileName, camSectors, rd.mem);
    }
    else
    {
        rd.mem = Tethys_CamCacheFind(pCamera->field_1E_fileName, camSectors);
    }
    // Only a FULL walk may fill a slot. The bitsOnly path (bt817 respawn
    // background refresh) stops after the Bits chunk, so it would leave a
    // partial record behind -- and a partial slot committed as valid streams a
    // torn background forever after. It still READS from the cache: a hit is
    // just as valid there, it simply stops early.
    if (!rd.mem && !bitsOnly)
    {
        rd.mirror = Tethys_CamCacheClaim(pCamera->field_1E_fileName, camSectors);
    }
    // SATURN 442.ao.1: BUSY only when this stream reads from the menu pins or
    // fills one -- then nothing may hand their block back until the stream
    // ends. Any other page leaves the allocator free to take it back mid-stream.
    // SATURN 446.ao.8: served from RAM or mirrored through the bounce, the
    // record needs no stream: stop the one the screen change started.
    if ((rd.mem || rd.mirror) && sCamPrefetchPos >= 0)
    {
        Tethys_CdStreamStop();
        sCamPrefetchPos = -1;
    }
    sTethysPinsBusy = Tethys_MenuPinsHold(rd.mem) || Tethys_MenuPinsHold(rd.mirror);

    // SATURN (bt1064): decide raw-or-container before the walk. This MUST come
    // after mem/mirror are set -- it issues the record's first read, and that
    // read is the one a cache hit serves and a cache fill mirrors.
    //   The cache therefore stores the record EXACTLY AS IT SITS ON DISC, i.e.
    // compressed. That is the right way round: the slots hold more screens, and
    // a hit still pays the ~27 ms of decode rather than the ~700 ms of CD it
    // replaces.
    if (!rd.Open())
    {
        Tethys_CamStreamFatal("CAM stream: open ", pCamera->field_1E_fileName);
    }

    // Walk the BE chunk chain (Bits, [FG1], [Anim], End!) by header size. The
    // ONLY clean exit is the End! sentinel; a truncated read (rd.bad -- 8-retry
    // CD fault or short record) or a malformed size means a torn background and
    // possibly a half-written FG1 chunk, so it must fail loud with the file
    // name (project rule; matches LoadResourceFile_4551E0's "CD miss") rather
    // than commit a partial camera whose Create_FG1s would then walk garbage.
    bool sawEnd = false;
    for (;;)
    {
        Header hdr;
        rd.Read(reinterpret_cast<u8*>(&hdr), sizeof(Header));
        if (rd.bad)
        {
            break;
        }
        if (hdr.field_8_type == Resource_End)
        {
            sawEnd = true;
            break;
        }
        if (hdr.field_0_size < sizeof(Header) || (hdr.field_0_size & 3u))
        {
            Tethys_CamStreamFatal("CAM stream: bad chunk size ", pCamera->field_1E_fileName);
        }
        const u32 payloadLen = hdr.field_0_size - sizeof(Header);

        if (hdr.field_8_type == Resource_Bits)
        {
            // Payload = u16 w | u16 h | 256 x u16 CRAM | 320*240 8bpp indices.
            if (payloadLen < 4u + 512u) // underflow guard for pixLen below
            {
                Tethys_CamStreamFatal("CAM stream: short Bits ", pCamera->field_1E_fileName);
            }
            u8 wh[4];
            rd.Read(wh, 4);
            const u32 w = (static_cast<u32>(wh[0]) << 8) | wh[1];
            const u32 h = (static_cast<u32>(wh[2]) << 8) | wh[3];
            if (w != 320 || h != 240) // SATURN bt989: 320x240 native vertical
            {
                Tethys_CamStreamFatal("CAM stream: bad Bits hdr ", pCamera->field_1E_fileName);
            }
            rd.Read(palBuf, 512);
            Tethys_CamStreamPalette(palBuf);
            rd.Pixels(0, payloadLen - 4u - 512u); // 76,800 -> VDP2, never heaped
            if (bitsOnly && !bRefillFg1)
            {
                // SATURN (bt817): respawn background refresh. The Bits chunk is
                // ALWAYS first (converter order Bits,[FG1],[Anim],End!), so upload
                // it and STOP -- do not walk the FG1/Anim chunks (the reused
                // camera's field_0_array already holds them; re-pushing would
                // double-free in Camera::dtor). Leave field_30_flags untouched.
                if (rd.bad)
                {
                    Tethys_CamStreamFatal("CAM refresh: torn ", pCamera->field_1E_fileName);
                }
                Tethys_CamStreamEnd();
                sTethysPinsBusy = false; // 442.ao.1
                return;
            }
        }
        else
        {
            if (bitsOnly && !bRefillFg1)
            {
                // SATURN (bt817): invariant guard -- Bits must be the first chunk;
                // never heap-allocate on the refresh path (see bitsOnly above).
                Tethys_CamStreamFatal("CAM refresh: Bits not first ", pCamera->field_1E_fileName);
            }
            if (bRefillFg1 && hdr.field_8_type != Resource_FG1)
            {
                // SATURN 485.ao.1: the refill stops at the first chunk past the
                // FG1s (converter order Bits,[FG1],[Anim],End!). The camera
                // still owns its Anim chunks, so fabricating them again would
                // be the double free the bt817 note describes. This is a clean
                // end of the walk: the common exit below closes the CD read.
                sawEnd = true;
                break;
            }
            // Fabricate a heap chunk (FG1/Anim) exactly as Move_Resources
            // would: type/id from the on-disk header, ref_count 1, one push
            // into the camera array (Create_FG1s scans it by type; the dtor
            // frees each entry once -> balanced).
            //   SATURN 449.ao.3: the 4-try alloc loop that stood here was dead,
            // its first refusal was already the RES NULL fatal inside the
            // allocator, which now spends the sticky pins before refusing. An
            // FG1 chunk may still be refused, softly: its one consumer is
            // Map::Create_FG1s_4447D0, and a screen without its foreground
            // (actors drawn over its barrels and pillars until the next visit)
            // beats a dead run. Anim chunks stay fatal, factories fetch them by
            // id. A refused FG1 is read through palBuf, spent once Bits is
            // loaded, so the stream and the cache mirror stay aligned.
            const bool bFg1 = hdr.field_8_type == Resource_FG1;
            u8** ppRes = Alloc_New_Resource_ImplEx(hdr.field_8_type, hdr.field_C_id, payloadLen, false,
                                                   BlockAllocMethod::eFirstMatching, true, !bFg1);
            if (!ppRes)
            {
                for (u32 left = payloadLen; left && !rd.bad;)
                {
                    const u32 n = left < 512u ? left : 512u;
                    rd.Read(palBuf, n);
                    left -= n;
                }
            }
            else
            {
                rd.Read(*ppRes, payloadLen); // *ppRes = payload start (after Alloc's 16 B header)
                if (rd.bad)
                {
                    break; // truncated payload -- do NOT commit; fatal below
                }
                pCamera->field_0_array.Push_Back(ppRes);
                if (bFg1)
                {
                    // SATURN 485.ao.1: the array holds an FG1 source again
                    // (Map.cpp, Tethys_ReleaseFg1Sources sets the bit back).
                    pCamera->field_30_flags &= ~4;
                }
            }
        }

        if (rd.bad)
        {
            break; // truncated mid-Bits (palette/pixels) -- fatal below
        }
    }

    rd.StreamClose(); // SATURN 446.ao.4
    Tethys_CamStreamEnd();

    if (!sawEnd)
    {
        // SATURN (bt1061): a torn fill needs no explicit abandon -- the slot was
        // never published, so it stays invalid and is simply re-claimed later.
        Tethys_CamStreamFatal("CAM stream: torn ", pCamera->field_1E_fileName);
    }
    // SATURN (bt1061): publish only now -- past the End! sentinel, past the
    // torn check. Null when nothing was claimed (cache hit, no cart, oversized
    // record), and Commit ignores null, so this needs no guard of its own.
    Tethys_CamCacheCommit(rd.mirror);
    sTethysPinsBusy = false; // 442.ao.1: the pins may be lent back again
    pCamera->field_30_flags |= 1u; // camera resources ready (no field_C_ppBits: Bits live in VDP2)
}
#endif

LoadingFile* CC ResourceManager::LoadResourceFile_4551E0(const char_type* pFileName, TLoaderFn fnOnLoad, Camera* pCamera1, Camera* pCamera2)
{
    LvlFileRecord* pFileRec = sLvlArchive_4FFD60.Find_File_Record_41BED0(pFileName);
    if (!pFileRec)
    {
#ifdef TETHYS_SATURN
        // SATURN (bt990): RESTORED TO THE OG SILENT SKIP. This used to fatal
        // ("CD miss <name>") on the theory that every requested name must exist
        // on this path -- it does not. LoadRockTypes_454370 asks every grenade
        // path for DOGBLOW.BAN (ThrowableArray.cpp:49) and R1.LVL has no such
        // record, because RuptureFarms has no Slogs; the PSX data is simply
        // level-scoped and the engine is built to shrug. See the absent-name
        // block above: 79 of the 195 names AliveLibAO references are not in
        // R1.LVL. rs on the AF row counts the skips so this is never silent.
        Tethys_NoteAbsentFile();
#endif
        return nullptr;
    }

#ifdef TETHYS_SATURN
    // bt1061: counted HERE, at the request, not at the drain. The LoadingFile
    // this creates is read later inside LoadingLoop, but it is read on THIS
    // flip and by this flip's decision, which is what the census is about.
    Tethys_NoteFlipRecord(pFileName,
                          static_cast<u32>(pFileRec->field_10_num_sectors) << 11,
                          static_cast<u32>(pFileRec->field_C_start_sector));
#endif

    auto pLoadingFile = ao_new<LoadingFile>();
    if (pLoadingFile)
    {
        pLoadingFile->ctor_41E8A0(
            sLvlArchive_4FFD60.field_4_cd_pos + pFileRec->field_C_start_sector,
            pFileRec->field_10_num_sectors,
            fnOnLoad,
            pCamera1,
            pCamera2);
    }

    return pLoadingFile;
}

#ifdef TETHYS_SATURN
extern "C" [[noreturn]] void Tethys_Fatal(const char_type* msg); // SATURN bt814
#endif
u8** ResourceManager::Alloc_New_Resource_Impl(u32 type, u32 id, u32 size, bool locked, BlockAllocMethod allocType, bool bReclaimOnFail)
{
    // SATURN (ao262.3): original behaviour EXACTLY -- bReclaimOnFail used to
    // gate the fatal as well, so pass it through as both.
    return Alloc_New_Resource_ImplEx(type, id, size, locked, allocType, bReclaimOnFail, bReclaimOnFail);
}

u8** ResourceManager::Alloc_New_Resource_ImplEx(u32 type, u32 id, u32 size, bool locked, BlockAllocMethod allocType, bool bReclaimOnFail, bool bFatalOnFail)
{
    u8** ppNewRes = Allocate_New_Block_454FE0(size + sizeof(Header), allocType);
    if (!ppNewRes && bReclaimOnFail)
    {
        // SATURN (bt828): the reclaim retry runs Reclaim_Memory_455660, which
        // COMPACTS the heap -- it memmoves every non-locked USED block to a new
        // address and rewrites its handle. Handle-holders survive, but any live
        // object that cached a RAW deref (u8*) of a moved block is left with a
        // DANGLING non-null pointer -> a later write through it stomps live system
        // state (the 0x20000226 SGL-sync region) -> the next indirect dispatch
        // wild-jumps -> silent SH-2 reset (root of the death-on-mine crash: the
        // mine's 4.8 KB cosmetic falling-rocks 3DGibs alloc forced this on the
        // memory-walled R1P15 heap). RELIVE never hit this on PC's 5 MB heap.
        // Callers that pass bReclaimOnFail=false are cosmetic/best-effort: they
        // must tolerate a null (their own guard skips the effect) rather than pay
        // a heap compaction. Default true preserves original behaviour everywhere
        // else. See Allocate_New_Locked_Resource_BestEffort.
        // Failed, try to reclaim some memory and try again.
        Reclaim_Memory_455660(0);
        ppNewRes = Allocate_New_Block_454FE0(size + sizeof(Header), allocType);
    }
#ifdef TETHYS_SATURN
    // SATURN 442.ao.1: before ANY refusal -- the soft null below or the RES NULL
    // fatal -- the menu pins give their block back (they are a loan, never a
    // tenant), and the allocation gets one more try. Refused while a .CAM
    // streams from or into them; Tethys_MenuPinsBeforeStream covers that case
    // by releasing ahead of a stream the heap could not serve.
    if (!ppNewRes && bReclaimOnFail && Tethys_MenuPinsRelease())
    {
        Reclaim_Memory_455660(0);
        ppNewRes = Allocate_New_Block_454FE0(size + sizeof(Header), allocType);
    }
#endif

    if (ppNewRes)
    {
        Header* pHeader = Get_Header_455620(ppNewRes);
        pHeader->field_8_type = type;
        pHeader->field_C_id = id;
        pHeader->field_4_ref_count = 1;
        pHeader->field_6_flags = locked ? ResourceHeaderFlags::eLocked : 0;
    }
#ifdef TETHYS_SATURN
    else if (bReclaimOnFail)
    {
        // SATURN 449.ao.3: THE VALVE NOW RUNS BEFORE BOTH REFUSALS. It used to
        // serve the soft null alone, so a FATAL ask never spent the pins: the
        // field RES NULL on E1P04C01 (FG1 40102, 35,212 B, a Slog on Abe's heels)
        // died with the Slig banks of paths 1-3 still pinned, 165-243 KB in a
        // path with no Slig (pins only go at a level change).
        // SATURN (397.ao.1): BEFORE HANDING BACK THE NULL, SPEND THE STICKY REFS.
        //
        // Field report: reach the BoomMachine / zapline room AFTER possessing
        // the sleeping Slig and shooting the one in the elevator room, and
        // "nothing works" -- grenades do not explode, the zapline never shows.
        // Both are exactly this branch: the ZapLine's locked 4,032 B spline
        // block (ZapLine.cpp:130) and the Explosion's decompression buffer
        // (Animation.cpp:1491) are the two soft asks in the game, and both
        // die silently when the heap is full. What fills the heap is PATH
        // DEPENDENT by construction: every SLG*/SLIG* chunk a Slig ever
        // requested holds one extra permanent ref (sTethysStickyHeld) until
        // the LEVEL changes, and possessing a Slig requests the shot / knock-
        // back / sleep subsets the walk-past route never touches. The route
        // the tester took pins ~100 KB more than the direct one, on a no-cart
        // heap that already runs at 97 %.
        //   The screen-load path already has this valve (the state-0 pressure
        // ladder at :927 releases the pins and compacts every 100th retry);
        // the RUNTIME soft path had none, so a beam that was decoration on the
        // screen you loaded became a dead object on the one you played. The
        // pins are a CD-traffic optimisation and nothing else: dropping them
        // costs the next Slig screen one re-read, keeping them costs the
        // player the room. One release, two compactions, one retry -- and only
        // when there is something to release, so a heap that is simply full
        // takes the old null with no extra work.
        if (Tethys_StickyHeldCount() > 0)
        {
            Tethys_ReleaseStickyResources();
            Reclaim_Memory_455660(0);
            Reclaim_Memory_455660(0);
            ppNewRes = Allocate_New_Block_454FE0(size + sizeof(Header), allocType);
            if (ppNewRes)
            {
                Tethys_gStickyRescue++;
                Header* pHeader = Get_Header_455620(ppNewRes);
                pHeader->field_8_type = type;
                pHeader->field_C_id = id;
                pHeader->field_4_ref_count = 1;
                pHeader->field_6_flags = locked ? ResourceHeaderFlags::eLocked : 0;
                return ppNewRes;
            }
        }
        if (!bFatalOnFail)
        {
            // SATURN (ao262.2): the caller has a real recovery path -- it skips the
            // frame or fails its init -- so hand it the null it was written to
            // expect. Counted, never silent: `rn` on the S4 row.
            Tethys_gResSoftNull++;
            if (size > Tethys_gSoftSize) // ao262.10: keep the BIGGEST, not the last
            {
                Tethys_gSoftType = type;
                Tethys_gSoftId = id;
                Tethys_gSoftSize = size;
            }
            return ppNewRes;
        }
        // SATURN (bt814): the null-handle bug class. Upstream callers do NOT check
        // this handle for null (PC's 5.12 MB heap never fails); on SH-2 a returned
        // null is *deref'd -> BIOS reset-vector region -> detonates a frame later.
        // Fail LOUD instead of a silent null. Never fires in normal play. (bt828:
        // fourcc+hex detail dropped to save pool; the resource type shows as the
        // faulting call site's map address on the death screen.) best-effort
        // callers (bReclaimOnFail=false) intentionally tolerate null and skip this.
        // SATURN (ao262.2): NAME THE ALLOCATION BEFORE DYING. Tethys_Fatal
        // prints on row 1, and row 1 is where the live overlay puts S4 -- the
        // resource-heap occupancy row. So a RES NULL screen was erasing the one
        // measurement that explains a RES NULL. Report type/id/size and the
        // heap totals onto rows the fatal does not touch, FIRST. This reads
        // plain globals only: no heap walk, which is what bt815 forbade here.
        // ao262.10: n / vf / pf are 0 here -- on the fatal path nothing
        // survived to count. Same reporter, same two Print sites as the live
        // survived-refusal row: adding a second pair cost 500 B of HWRAM and
        // the 128 KB pre-flight floor refused the image.
        Tethys_ResNullReport(0u, type, id, size,
                             static_cast<u32>(sManagedMemoryUsedSize_9F0E48),
                             static_cast<u32>(sPeakedManagedMemUsage_9F0E4C),
                             kResHeapSize, 0u, 0u);
        Tethys_Fatal("RES NULL");
    }
#endif
    return ppNewRes;
}

u8** CC ResourceManager::Alloc_New_Resource_454F20(u32 type, u32 id, u32 size)
{
    return Alloc_New_Resource_Impl(type, id, size, false, BlockAllocMethod::eFirstMatching);
}

u8** CC ResourceManager::Allocate_New_Locked_Resource_454F80(u32 type, u32 id, u32 size)
{
    return Alloc_New_Resource_Impl(type, id, size, true, BlockAllocMethod::eLastMatching);
}


EXPORT u8** CC ResourceManager::Allocate_New_Block_454FE0(u32 sizeBytes, BlockAllocMethod allocMethod)
{
    ResourceHeapItem* pListItem = sFirstLinkedListItem_50EE2C;
    ResourceHeapItem* pHeapMem = nullptr;
    const u32 size = (sizeBytes + 3) & ~3u; // Rounding ??
    Header* pHeaderToUse = nullptr;
    while (pListItem)
    {
        // Is it a free block?
        Header* pResHeader = Get_Header_455620(&pListItem->field_0_ptr);
        if (pResHeader->field_8_type == Resource_Free)
        {
            // Keep going till we hit a block that isn't free
            for (ResourceHeapItem* i = pListItem->field_4_pNext; i; i = pListItem->field_4_pNext)
            {
                Header* pHeader = Get_Header_455620(&i->field_0_ptr);
                if (pHeader->field_8_type != Resource_Free)
                {
                    break;
                }

                // Combine up the free blocks
                pResHeader->field_0_size += pHeader->field_0_size;
                pListItem->field_4_pNext = i->field_4_pNext;
                Pop_List_Item(i);
            }

            // Size will be bigger now that we've freed at least 1 resource
            if (pResHeader->field_0_size >= size)
            {
                switch (allocMethod)
                {
                    case BlockAllocMethod::eFirstMatching:
                        // Use first matching item
                        sManagedMemoryUsedSize_9F0E48 += size;
                        if (sManagedMemoryUsedSize_9F0E48 >= sPeakedManagedMemUsage_9F0E4C)
                        {
                            sPeakedManagedMemUsage_9F0E4C = sManagedMemoryUsedSize_9F0E48;
                        }
                        return &Split_block(pListItem, size)->field_0_ptr;
                    case BlockAllocMethod::eNearestMatching:
                        // Find nearest matching item
                        if (pResHeader->field_0_size < pHeaderToUse->field_0_size)
                        {
                            pHeapMem = pListItem;
                            pHeaderToUse = pResHeader;
                        }
                        break;
                    case BlockAllocMethod::eLastMatching:
                        // Will always to set to the last most free item
                        pHeapMem = pListItem;
                        pHeaderToUse = pResHeader;
                        break;
                }
            }
        }

        pListItem = pListItem->field_4_pNext;
    }

    if (!pHeapMem)
    {
        // Allocation failure
        sAllocationFailed_9F0E50 = 1;
        return nullptr;
    }

    sManagedMemoryUsedSize_9F0E48 += size;
    if (sManagedMemoryUsedSize_9F0E48 >= sPeakedManagedMemUsage_9F0E4C)
    {
        sPeakedManagedMemUsage_9F0E4C = sManagedMemoryUsedSize_9F0E48;
    }

    switch (allocMethod)
    {
            // Note: eFirstMatching case not possible here as pHeapMem case would have early returned
        case BlockAllocMethod::eNearestMatching:
            return &ResourceManager::Split_block(pHeapMem, size)->field_0_ptr;

        case BlockAllocMethod::eLastMatching:
            if (pHeaderToUse->field_0_size - size >= sizeof(Header))
            {
                return &Split_block(pHeapMem, pHeaderToUse->field_0_size - size)->field_4_pNext->field_0_ptr;
            }
            else
            {
                // No need to split as the size must be exactly the size of a resource header
                return &pHeapMem->field_0_ptr;
            }
            break;

            // Should be impossible to get here
        default:
            return nullptr;
    }
}

s16 CC ResourceManager::LoadResourceFileWrapper(const char_type* filename, Camera* pCam)
{
    return LoadResourceFile_455270(filename, pCam, BlockAllocMethod::eFirstMatching);
}

EXPORT s16 CC ResourceManager::LoadResourceFile_455270(const char_type* filename, Camera* pCam, BlockAllocMethod allocMethod)
{
    // Note: None gPcOpenEnabled_508BF0 block not impl as never used

#ifdef TETHYS_SATURN
    if (pCam)
    {
        Tethys_NoteCamLoad(filename); // bt993: the blocking camera-load twin
    }
#endif

    ResourceManager::LoadingLoop_41EAD0(0);

    LvlFileRecord* pFileRec = sLvlArchive_4FFD60.Find_File_Record_41BED0(filename);
    if (!pFileRec)
    {
        return 0;
    }

    const s32 size = pFileRec->field_10_num_sectors << 11;
#ifdef TETHYS_SATURN
    // bt1061: the blocking twin
    Tethys_NoteFlipRecord(filename, static_cast<u32>(size),
                          static_cast<u32>(pFileRec->field_C_start_sector));
#endif
    u8** ppRes = ResourceManager::Allocate_New_Block_454FE0(size, allocMethod);
    if (!ppRes)
    {
        ResourceManager::Reclaim_Memory_455660(0);
        ppRes = ResourceManager::Allocate_New_Block_454FE0(size, allocMethod);
#ifdef TETHYS_SATURN
        // SATURN 490.ao.1: the blocking twin of the state-0 rung. This path
        // gives up in silence (the caller then finds no resource), so Abe's
        // idle banks are spent before it does. Reclaim is a no-op while files
        // are pending, and the LoadingLoop above has just drained them.
        if (!ppRes && Tethys_EvictIdleAbeBanks() > 0)
        {
            ResourceManager::Reclaim_Memory_455660(0);
            ResourceManager::Reclaim_Memory_455660(0);
            ppRes = ResourceManager::Allocate_New_Block_454FE0(size, allocMethod);
        }
#endif
        if (!ppRes)
        {
            return 0;
        }
    }

    // NOTE: Not sure why this is done twice, perhaps the above memory compact can invalidate the ptr?
    pFileRec = sLvlArchive_4FFD60.Find_File_Record_41BED0(filename);
    if (!pFileRec)
    {
        return 0;
    }

    if (!sLvlArchive_4FFD60.Read_File_41BE40(pFileRec, Get_Header_455620(ppRes)))
    {
        FreeResource_455550(ppRes);
        return 0;
    }

    ResourceManager::Move_Resources_To_DArray_455430(ppRes, &pCam->field_0_array,
                                                      static_cast<u32>(size)); // SATURN: block bound
    return 1;
}

s16 CC ResourceManager::Move_Resources_To_DArray_455430(u8** ppRes, DynamicArrayT<u8*>* pArray, u32 blockBytes)
{
    auto pItemToAdd = (ResourceHeapItem*) ppRes;
    Header* pHeader = Get_Header_455620(ppRes);
#ifdef TETHYS_SATURN
    // SATURN: end of the loaded file block. The chunk walk below strides by
    // field_0_size; if the on-disk chain lacks a clean terminator it over-runs
    // the block into ADJACENT heap. On LWRAM the adjacent bytes read as a size
    // >= the 1 MB heap and the guard below (>= kResHeapSize) stopped it. With
    // the heap relocated to the 4 MB cart, kResHeapSize is ~4 MB, so an adjacent
    // "size" in (1 MB, 4 MB] slips through and fabricates a resource pointing
    // into the zeroed cart tail -> the wild jump to 0x026d27c0. Bounding the
    // walk to the block makes the over-run detectable regardless of heap size.
    u8* const pBlockEnd = blockBytes
        ? reinterpret_cast<u8*>(Get_Header_455620(ppRes)) + blockBytes
        : nullptr;
#endif
    if (pHeader->field_8_type != Resource_End)
    {
        while (pHeader->field_8_type != Resource_Pend
               && pHeader->field_0_size
               && !(pHeader->field_0_size & 3))
        {
            if (pArray)
            {
                pArray->Push_Back((u8**) pItemToAdd);
                pHeader->field_4_ref_count++;
            }

            pHeader = (Header*) ((s8*) pHeader + pHeader->field_0_size);

            // Out of heap space
#ifdef TETHYS_SATURN
            // SATURN: positional bound first (the over-run past the block is the
            // real corruption signal), then the original size backstop.
            if ((pBlockEnd && reinterpret_cast<u8*>(pHeader) >= pBlockEnd)
                || pHeader->field_0_size >= kResHeapSize)
            {
                return 1;
            }
#else
            if (pHeader->field_0_size >= kResHeapSize)
            {
                return 1;
            }
#endif

            ResourceHeapItem* pNewListItem = Push_List_Item();
            pNewListItem->field_4_pNext = pItemToAdd->field_4_pNext;
            pItemToAdd->field_4_pNext = pNewListItem;
            pNewListItem->field_0_ptr = (u8*) &pHeader[1]; // point after header
            pItemToAdd = pNewListItem;

            // No more resources to add
            if (pHeader->field_8_type == Resource_End)
            {
                break;
            }
        }
    }

    if (pHeader)
    {
        pHeader->field_8_type = Resource_Free;
        if (pItemToAdd->field_4_pNext)
        {
            // Size of next item - location of current res
            // TODO 64bit warning
            pHeader->field_0_size = static_cast<u32>(pItemToAdd->field_4_pNext->field_0_ptr - (u8*) pHeader - sizeof(Header));
        }
        else
        {
            // Isn't a next item so use ptr to end of heap - location of current res
            // TODO: 64bit warning
            pHeader->field_0_size = static_cast<u32>(spResourceHeapEnd_9F0E3C - (u8*) pHeader);
        }

        sManagedMemoryUsedSize_9F0E48 -= pHeader->field_0_size;
    }

    return 1;
}

u8** CC ResourceManager::GetLoadedResource_4554F0(u32 type, u32 resourceId, s16 addUseCount, s16 bLock)
{
    // Iterate all list items
    ResourceHeapItem* pListIter = sFirstLinkedListItem_50EE2C;
    while (pListIter)
    {
        // Find something that matches the type and resource ID
        Header* pResHeader = Get_Header_455620(&pListIter->field_0_ptr);
        if (pResHeader->field_8_type == type && pResHeader->field_C_id == resourceId)
        {
            if (addUseCount)
            {
                pResHeader->field_4_ref_count++;
            }

            if (bLock)
            {
                pResHeader->field_6_flags |= ResourceHeaderFlags::eLocked;
            }

            return &pListIter->field_0_ptr;
        }

        pListIter = pListIter->field_4_pNext;
    }
    return nullptr;
}


void ResourceManager::CheckResourceIsLoaded(u32 type, AOResourceID resourceId)
{
    u8** ppRes = GetLoadedResource_4554F0(type, resourceId, FALSE, FALSE);
    if (!ppRes)
    {
        LOG_ERROR("Resource not loaded type " << type << " resource Id " << resourceId);
#ifdef TETHYS_SATURN
        // SATURN (bt990): the resource could never load -- its FILE is not in
        // this level's archive index (DOGBLOW.BAN in R1 and 78 more). The OG
        // stops at the LOG_ERROR above on exactly this case, so do the same;
        // rs on the AF row already counted the skip. Every other miss is still
        // a genuine fault and still fatal (it caught the S4 .ctors bug).
        if (Tethys_IsAbsent(type, static_cast<u32>(resourceId)))
        {
            return;
        }

        // SATURN (bt1121): AND NOW IT IS NEVER FATAL, ON AN AUDIT RATHER THAN ON
        // ONE MORE FIELD DEATH.
        //
        // bt1120 fixed Factory_Dove, which checked for DOVBASIC.BAN and had no
        // load branch at all.  The tester died on the very next screen, on the
        // same resource, from Factory_BirdPortal -- which loads PORTAL.BND and
        // SHRYPORT.BND and demands the dove on top.  So the pattern got audited
        // instead of patched again: all 115 factories in Factory.cpp were paired
        // up, construct-branch demands against load-branch fetches, and NINE
        // disagree.  Five of them -- BellHammer, SlingMud, MotionDetector,
        // ElectricWall, ChimeLock -- have NO load branch whatsoever, exactly like
        // Dove did.  That is not nine bugs, it is one design: in the OG these
        // resources arrive through the path's own resource list or a neighbour's
        // load, and CheckResourceIsLoaded is a DEBUG ASSERTION answered with a
        // log line and a shrug.  RELIVE says so itself -- Dove::ctor carries a
        // "hack loading dove resources" rescue for precisely this case.
        //
        // Hardening it into a fatal (bt990) was right when it was written: it
        // caught the S4 .ctors bug, where LoadResourcesFromList("SLIG.BND") was a
        // silent no-op.  That bug is long fixed, and the cost of the guard is now
        // a death screen wherever the OG plays on -- which, with fourteen levels
        // on the disc instead of one, is a wall the tester hits every few
        // screens.  A guard that fires on the engine's normal behaviour is not a
        // guard, it is a fault.
        //
        // NOT SILENT, THOUGH.  The count and the last offender ride the overlay
        // (rs on row 12), so a missing sprite still comes with the number that
        // explains it -- which is the whole property the fatal was protecting.
        Tethys_gAbsentRes++;
        Tethys_gMissingRes++; // SATURN: bt1126 -- the alarming class, on its own
        Tethys_gLastMissType = type;
        Tethys_gLastMissId = static_cast<u32>(resourceId);
        return;

        // The death screen is the only log -- name the culprit
        // (type fourcc, low byte first + decimal id) in the fatal message.
        static char_type msg[40];
        char_type* p = msg;
        for (const char_type* s = "Res missing "; *s; s++)
        {
            *p++ = *s;
        }
        for (s32 i = 0; i < 4; i++)
        {
            *p++ = static_cast<char_type>((type >> (8 * i)) & 0xFF);
        }
        *p++ = ' ';
        u32 id = static_cast<u32>(resourceId);
        char_type digits[10];
        s32 n = 0;
        do
        {
            digits[n++] = static_cast<char_type>('0' + (id % 10));
            id /= 10;
        } while (id);
        while (n)
        {
            *p++ = digits[--n];
        }
        *p = 0;
        ALIVE_FATAL(msg);
#else
        ALIVE_FATAL("Resource not loaded");
#endif
    }
}

void ResourceManager::CheckResourceIsLoaded(u32 type, std::initializer_list<AOResourceID>& resourceIds)
{
    for (const auto& resourceId : resourceIds)
    {
        CheckResourceIsLoaded(type, resourceId);
    }
}

s16 CC ResourceManager::FreeResource_455550(u8** handle)
{
    // Note: Checks for ptrs of 0xCDCDCDCD and 0xDDDDDDDD removed
    // because these can only come from the MSVCRT debug runtimes
    if (!handle)
    {
        return 1;
    }
    return FreeResource_Impl_4555B0(*handle);
}


s16 CC ResourceManager::FreeResource_Impl_4555B0(u8* handle)
{
    if (handle)
    {
        Header* pHeader = Get_Header_455620(&handle);
        if (pHeader->field_4_ref_count)
        {
            // Decrement ref count, if its not zero then we can't free it yet
            pHeader->field_4_ref_count--;
            if (pHeader->field_4_ref_count > 0)
            {
                return 0;
            }
#ifdef TETHYS_SATURN
            // SATURN 427.ao.5: the cel cache keys on the cel's ADDRESS inside a
            // resource block. A freed block's address can be handed to a
            // different resource, and a cel of that new tenant could land at the
            // same address with the same declared length -- which would be a
            // false hit serving the wrong pixels. See Animation.cpp's cache note.
            //
            // SATURN 429.ao.1: AND IT BELONGS HERE, NOT AT THE TOP OF THE
            // FUNCTION, which is why the cache was not paying. 427.ao.5 flushed
            // on EVERY call, before the ref count was even read -- so a
            // decrement from 35 to 34, which frees nothing and re-tenants no
            // address, threw the whole cache away. A mine explosion is a storm
            // of exactly that: ParticleBurst spawns 35 falling rocks off one
            // resource and every rock that dies called this. That is the gap
            // between the ~29 hits an explosion should produce and the 12 the
            // hardware capture reported.
            //   The invariant is unchanged and the proof is one line long: an
            // address can only be handed to another resource once the block
            // carrying it is marked Resource_Free, and that assignment is the
            // very next statement. Nothing between the old site and this one
            // can re-tenant anything. The compactor keeps its own flush in
            // Reclaim_Memory_455660, where blocks MOVE.
            Tethys_DbufScratchForget();
#endif
            pHeader->field_8_type = Resource_Free;
            pHeader->field_6_flags = 0;
            sManagedMemoryUsedSize_9F0E48 -= pHeader->field_0_size;
        }
    }
    return 1;
}

ResourceManager::Header* CC ResourceManager::Get_Header_455620(u8** ppRes)
{
    return reinterpret_cast<Header*>((*ppRes - sizeof(Header)));
}

#ifdef TETHYS_SATURN
// SATURN (ao262.11): payload bytes of a resource block, or 0 if the handle is
// not one. Exists so Animation.cpp can bound a frame-table offset against the
// block it is about to be applied to WITHOUT importing the Header layout --
// see the firewall in Set_Animation_Data_402A40 for why that is needed. The
// type check is the guard: a handle that is not a live Animation chunk reports
// 0 and the caller passes through unchanged, so nothing new can be refused.
extern "C" u32 Tethys_AnimBlockBytes(u8** ppRes)
{
    if (!ppRes || !*ppRes || (reinterpret_cast<u32>(*ppRes) & 3u))
    {
        return 0;
    }
    const ResourceManager::Header* pHdr = ResourceManager::Get_Header_455620(ppRes);
    if (pHdr->field_8_type != ResourceManager::Resource_Animation)
    {
        return 0;
    }
    // field_0_size counts the header too; the caller wants payload bytes.
    if (pHdr->field_0_size <= sizeof(ResourceManager::Header))
    {
        return 0;
    }
    return pHdr->field_0_size - sizeof(ResourceManager::Header);
}
#endif

void CC ResourceManager::Reclaim_Memory_455660(u32 sizeToReclaim)
{
    if (sResources_Pending_Loading_9F0E38 != 0)
    {
        return;
    }

#ifdef TETHYS_SATURN
    // SATURN 427.ao.5: this is the compactor -- it MOVES blocks, so every cel
    // address the cache holds may now belong to a different resource. A moved
    // block usually just makes the cache miss, which is harmless, but a block
    // sliding INTO a vacated address can reproduce an old cel's address with an
    // equal length. Flush and let the next decode refill. See Animation.cpp.
    Tethys_DbufScratchForget();
#endif

    // If we failed to allocate a block or no size was passed then attempt to reclaim the whole heap
    if (sAllocationFailed_9F0E50 || sizeToReclaim == 0)
    {
        sizeToReclaim = kResHeapSize;
        sAllocationFailed_9F0E50 = 0;
    }

    ResourceHeapItem* pListItem = sFirstLinkedListItem_50EE2C;
    ResourceHeapItem* pToUpdate = nullptr;

    while (pListItem)
    {
        Header* pCurrentHeader = Get_Header_455620(&pListItem->field_0_ptr);
        if (pCurrentHeader->field_8_type == Resource_Free)
        {
            ResourceHeapItem* pNext = pListItem->field_4_pNext;
            if (!pNext)
            {
                return;
            }

            Header* pNextHeader = Get_Header_455620(&pNext->field_0_ptr);
            if (pNextHeader->field_8_type == Resource_Free)
            {
                // Next block is also free, so we can merge them together
                ResourceHeapItem* pToRemove = pListItem->field_4_pNext;
                pCurrentHeader->field_0_size += pNextHeader->field_0_size;
                pListItem->field_4_pNext = pNext->field_4_pNext;
                Pop_List_Item(pToRemove);
            }
            else
            {
                u32 sizeToMove = 0;
                if (pNextHeader->field_6_flags & ResourceHeaderFlags::eOnlyAHeader)
                {
                    sizeToMove = sizeof(Header);
                }
                else
                {
                    sizeToMove = pNextHeader->field_0_size;
                }

                if (pNextHeader->field_6_flags & ResourceHeaderFlags::eLocked || sizeToMove > sizeToReclaim)
                {
#ifdef TETHYS_SATURN
                    // SATURN 454.ao.1: free space right below a path block that
                    // fits the move: without its lock (Map::GetPathResourceBlockPtrs)
                    // this compaction would have moved it under Loader's raw
                    // Path_TLV*. `pp` on row 12.
                    if (pNextHeader->field_8_type == Resource_Path && sizeToMove <= sizeToReclaim)
                    {
                        Tethys_gPathPinned++;
                    }
#endif
                    // Locked or trying to move more than requested, skip to next
                    pToUpdate = pListItem;
                    pListItem = pListItem->field_4_pNext;
                }
                else
                {
                    sizeToReclaim -= sizeToMove;
                    const u32 savedSize = pCurrentHeader->field_0_size;
                    u8* pDataStart = pNext->field_0_ptr - sizeof(Header);
                    if (sizeToMove > 0)
                    {
                        const size_t offset = (s8*) pCurrentHeader - (s8*) pNextHeader;
                        // SATURN 446.ao.9: was memmove, newlib's byte loop (row 20 `b`).
                        Tethys_MoveDown(pDataStart + offset, pDataStart, sizeToMove);
                    }

                    // Get resource header after the current one
                    Header* pNextResHeader = (Header*) ((s8*) pCurrentHeader + pCurrentHeader->field_0_size);
                    pNextResHeader->field_0_size = savedSize;
                    pNextResHeader->field_8_type = Resource_Free;

                    pNext->field_0_ptr = (u8*) &pCurrentHeader[1];     // Data starts after header
                    pListItem->field_0_ptr = (u8*) &pNextResHeader[1]; // Data starts after header
                    pListItem->field_4_pNext = pNext->field_4_pNext;
                    pNext->field_4_pNext = pListItem;

                    if (pToUpdate)
                    {
                        pToUpdate->field_4_pNext = pNext;
                    }
                    else
                    {
                        sFirstLinkedListItem_50EE2C = pNext;
                    }
                    pToUpdate = pNext;
                }
            }
        }
        else
        {
            // Not a free block, so move to the next item
            pToUpdate = pListItem;
            pListItem = pListItem->field_4_pNext;
        }
    }
}

void CC ResourceManager::Increment_Pending_Count_4557A0()
{
    sResources_Pending_Loading_9F0E38++;
}

void CC ResourceManager::Decrement_Pending_Count_4557B0()
{
    sResources_Pending_Loading_9F0E38--;
}

void CC ResourceManager::Set_Header_Flags_4557D0(u8** ppRes, s16 flags)
{
    Get_Header_455620(ppRes)->field_6_flags |= flags;
}


void CC ResourceManager::Clear_Header_Flags_4557F0(u8** ppRes, s16 flags)
{
    Get_Header_455620(ppRes)->field_6_flags &= ~flags;
}

s32 CC ResourceManager::Is_Resources_Pending_4557C0()
{
    return sResources_Pending_Loading_9F0E38 > 0 ? 1 : 0;
}

void CC ResourceManager::Free_Resource_Of_Type_455810(u32 type)
{
    ResourceHeapItem* pListItem = sFirstLinkedListItem_50EE2C;
    while (pListItem)
    {
        // Free it if the type matches and its not flagged as never free
        Header* pHeader = Get_Header_455620(&pListItem->field_0_ptr);
        if (pHeader->field_8_type == type && !(pHeader->field_6_flags & ResourceHeaderFlags::eNeverFree))
        {
            pHeader->field_8_type = Resource_Free;
            pHeader->field_6_flags = 0;
            pHeader->field_4_ref_count = 0;

            sManagedMemoryUsedSize_9F0E48 -= pHeader->field_0_size;
        }
        pListItem = pListItem->field_4_pNext;
    }
}

} // namespace AO
