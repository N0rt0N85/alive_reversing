#include "stdafx_ao.h"
#include "Animation.hpp"
#include "Function.hpp"
#include "PsxDisplay.hpp"
#include "Primitives.hpp"
#include "Sys_common.hpp"
#include "ResourceManager.hpp"
#include "VRam.hpp"
#include "Game.hpp"
#include "Slig.hpp"
#include "Dove.hpp"
#include "Bullet.hpp"
#include "BulletShell.hpp"
#include "Dove.hpp"
#include "stdlib.hpp"
#include "Sfx.hpp"
#include "Events.hpp"
#include "Particle.hpp"
#include "Compression.hpp"
#include "Abe.hpp"
#include "Throwable.hpp"
#include "Collisions.hpp"
#include "Slog.hpp"
#include "Blood.hpp"
#include "Renderer/IRenderer.hpp"
#include "AnimResources.hpp"
// SATURN (bt1128): THE ANIMATE CENSUS. `a` (overlay row 12) is the largest
// steady-state phase in the port -- 10-11 ms of a ~30 ms tick -- and nothing
// has ever counted anything inside it. Defined in src/sys_saturn.cxx beside the
// kPhase[] argmax that differences them, so they describe THE VERY TICK `a`
// describes. Free-running monotone; never reset here.
extern "C" unsigned int Tethys_gAnWalk;
extern "C" unsigned int Tethys_gAnDecode;
// SATURN: bt1135 -- RAW ticks inside vDecode ALONE. bt1134 split AnimateAll
// into copy (cp) and everything-else and got 41-60 percent copy; the rest was
// assumed to be the walk plus decompression. The walk cannot be it -- this
// loop body is Size(), ItemAt, a flag test and a decrement, and forty of those
// are not 90,000 cycles. So bracket the decompressor and stop assuming:
// ar - cp - dc is then the walk, and it should read ~0. Two FRT reads per
// DECODE (d is 3-22 a tick), which is the cheap end of every bracket this port
// has ever carried.
extern "C" unsigned int Tethys_gDcRaw;
extern "C" unsigned char Tethys_gUpHalfHint; // 495.ao.1: src/renderer_saturn.cxx, read by Upload
// SATURN bt1138: the decompression-destination A/B -- see the type 4/5 case.
// 414.ao.1: the size is bound at runtime WITH the pointer (32 KiB with a cart,
// 16 KiB without one -- src/main.cxx) and reads 0 when there is no scratch.
extern "C" unsigned int Tethys_gDbufScratchBytes;
extern "C" unsigned char* Tethys_gDbufScratch;

// SATURN 427.ao.3 -- WHAT THE SHARED SCRATCH ALREADY HOLDS, ONE ENTRY DEEP.
//
// WHY THIS EXISTS. A Gibs object is EIGHT Animation instances that share ONE
// chunk: one head, two arms and five bodies, and the five bodies all read the
// SAME frame table. They sit consecutively in gObjList_animations_505564, so
// AnimateAll walks them back to back and decompresses the identical cel five
// times into the identical scratch, then uploads it to five different VRAM
// rects. Measured on the delivered packs: Abe blown up by a meat saw builds two
// Gibs objects, 6,688 B of decompression on the peak advance tick, of which
// only 2,256 B is distinct content. A Slig death is 2,544 B of which 1,464 B
// (58 %) is the same two cels decoded again.
//
// WHAT IT IS AND IS NOT. It memoises the DECOMPRESSION only. The upload still
// runs for every instance, because each has its own VRAM rect -- so the frame
// is pixel-identical and no slot, no rect and no timing changes. It is one
// entry because the repeats are CONSECUTIVE by construction (the parts are
// pushed in order at Gibs.cpp:122); a deeper memo would cost state to catch
// nothing.
//
// THE THREE WAYS THE SCRATCH CAN STOP HOLDING WHAT WE THINK, all closed here:
//   1. the chant glow composites INTO pDst between the decode and the upload
//      (387.ao.1, route 3), so the buffer is no longer the pristine decode --
//      the memo is dropped right after it runs;
//   2. the FMV driver borrows the same scratch (movie_cinepak.cxx), so that
//      hand-out drops it too, at its single site, the same discipline the .CAM
//      bulk block uses;
//   3. a frame too big for the scratch decodes into its OWN buffer instead
//      (the fb fallback), which leaves the scratch untouched -- so the memo
//      stays VALID there, and that is why the update below is conditional
//      rather than unconditional.
// The key is the source pointer PLUS the declared destination length. A heap
// compaction moves the block under us, which changes the pointer, which is a
// miss -- the safe direction. Nothing here can serve the wrong bytes: a miss
// costs exactly what today costs.
// 427.ao.5 -- THE ONE-ENTRY MEMO BECOMES A CEL CACHE, IN THE SAME BUFFER.
//
// WHAT 427.ao.3 COULD NOT DO. One entry only catches instances decoding the
// SAME cel on the SAME tick, which is the Gibs shape (eight parts sharing one
// chunk, walked back to back). It catches nothing when the instances are a few
// frames APART -- and that is the more common shape: New_Smoke_Particles spawns
// three SquibSmoke puffs a tick apart, OrbWhirlWind spawns sixteen chant orbs
// four ticks apart, a mine's echo Particle trails its blast by three frames.
// Every one of those decodes a cel a sibling decoded a moment ago.
//
// WHAT MAKES IT FREE. The shared scratch is 16,384 B without a cartridge and
// 32,768 with, and it held exactly ONE cel. Measured over the delivered packs,
// the WHOLE decoded loop of each repeating effect fits inside it:
//     chant orbs (OMMFLARE 312)   1,600 B over 8 cels
//     smoke      (SQBSMK 354)     7,048 B over 8 cels
//     gibs       (ABEBLOW 25)     1,952 B over 8 cels
//     blood      (BLOODROP 366)      72 B over 5 cels
// so an animation whose loop is cached decodes each cel ONCE and never again,
// however many instances it has and however they are staggered. The two cases
// that do NOT fit are the ones whose cels are huge: Explosion_Mine is 122,496 B
// over 30 cels and Swinging_Ball_Normal 277,376 B over 27, i.e. 7.5x and 16.9x
// the buffer. Those want a smaller SOURCE, not a bigger cache.
//
// THE LAYOUT, and it is chosen so a big decode does not flush the useful half.
// Cached entries are bump-allocated DOWNWARD from the top of the scratch and
// never cross the half-way mark; a cel too big to cache (over kTethysCelMax)
// decodes at offset 0 UPWARD, exactly as it always did. The two regions meet
// only when a single cel needs more than half the buffer -- 8 KiB without a
// cartridge -- and only then does anything get evicted. Everything in R1 except
// the ZBall is under that.
//
// WHAT CAN GO WRONG AND WHERE IT IS CLOSED. The key is the cel's source pointer
// plus its declared destination length, so:
//   * a heap COMPACTION moves the block: the pointer changes, every entry for
//     it misses, and a miss costs exactly what today costs. But the address it
//     vacated can be re-tenanted, so ResourceManager::Reclaim_Memory_455660
//     flushes the cache outright rather than relying on that.
//   * a resource is FREED and its address reused: FreeResource_Impl_4555B0
//     flushes for the same reason.
//   * the chant glow composites INTO the decoded cel (387.ao.1 route 3), so the
//     buffer no longer holds the pristine decode -- dropped right after it runs.
//   * the FMV driver borrows the whole scratch (movie_cinepak.cxx) -- dropped at
//     its single hand-out point.
//   * a frame too big for the scratch decodes into its OWN buffer (the fb
//     fallback), which leaves the scratch untouched, so entries stay valid.
// Only type 4/5 frames ever reach the scratch (bTethysScratch tests the
// compression type), so a type-0 cel -- which is uploaded straight from the
// block and never decoded -- can neither enter nor evict.
//
// THE UPLOAD IS UNCHANGED. Like the memo it replaces, this caches the
// DECOMPRESSION only; every instance still uploads to its own VRAM rect, so the
// frame is pixel-identical and no slot, rect or timing moves.
// 427.ao.7: 2048 -> 2816. The number is not rounder than the thing it has to
// admit: the largest PRE-SHRUNK Explosion_Mine cel is 2,720 B (214x49 * 7/10 ->
// 149x34 -> 80x34 at 8bpp, measured off the emitted chunk), and at 2,048 it was
// the one burst in the game whose cels could not enter the cache at all. Every
// other effect was already under the old cap and unaffected: rocks 600, sticks
// 252, meat 600, flares 1,720, smoke 1,408, gibs 576.
// 427.ao.8: 2816 -> 3520, to admit the 827/1000 blast cel (176x40 -> 88x40 at
// 8bpp = 3,520 B exactly). It also admits Abe's biggest type-5 cels (3,072 B,
// ABEBSIC.BAN 84x64), which used to decode below the floor and cost the cache
// nothing -- that is what the floor move below pays for.
static const unsigned int kTethysCelMax = 3520u;   // per-entry cap, bytes
static const unsigned int kTethysCelSlots = 24u;   // == kSlzMaxJobs, src/slave_lzss.cxx

// 445.ao.1 -- WHO OWES AN ENTRY ITS BYTES. The slave SH-2 now decodes cels one
// tick ahead into this cache (src/slave_lzss.cxx has the whole design), so an
// entry can exist before its bytes do:
//   >= 0              a job of the batch in flight. NEVER served: until
//                     Tethys_CelFence settles it, the bytes may not be there.
//   kTethysCelSlave   the slave wrote it and nothing has used it yet. The first
//                     hit counts in Tethys_gSlzHit -- a decode the master did not
//                     have to do, which is the only number that says it paid.
//   kTethysCelMine    everything else, i.e. the cache as it always was.
static const int kTethysCelMine = -1;
static const int kTethysCelSlave = -2;

struct TethysCelEntry
{
    const unsigned char* src;
    unsigned int len;
    unsigned int off;
    int job;
};
static TethysCelEntry sTethysCel[kTethysCelSlots];
static unsigned int sTethysCelN = 0;
static unsigned int sTethysCelLow = 0;              // 0 == not yet armed

// src/slave_lzss.cxx
extern "C" const unsigned char Tethys_kSlzOn;
extern "C" unsigned char Tethys_gSlzActive;
extern "C" unsigned char Tethys_gSlzDead;
extern "C" unsigned int Tethys_gSlzHit;
extern "C" void Tethys_SlzBegin();
extern "C" int Tethys_SlzAdd(const unsigned char* src, unsigned char* dst, unsigned int len);
extern "C" int Tethys_SlzRoom();
extern "C" void Tethys_SlzDrop(int job);
extern "C" void Tethys_SlzKick();
extern "C" void Tethys_SlzJoin();
extern "C" int Tethys_SlzJobDone(int job);
extern "C" void Tethys_CelFence();

// Every function below that READS or RESHAPES the cache calls this first. A batch
// in flight is closed before anything else touches the scratch, so no site has
// to know whether the slave is running -- including the ones (FreeResource, the
// compactor, the film's loan) that only reach the cache through
// Tethys_DbufScratchForget. Between AnimateAll and the flush, the one window the
// slave is meant to use, none of them runs.
#define TETHYS_CEL_QUIESCE()        \
    if (Tethys_gSlzActive)          \
    {                               \
        Tethys_CelFence();          \
    }

extern "C" unsigned int Tethys_gDbufMemoHits = 0;   // 'sv' on overlay row 3
// 427.ao.6: the blood resource block, published by Blood::ctor_4072B0. A cel
// decoded out of THIS block is composed into a cluster before it is uploaded
// (src/blood_scatter.cxx) and must therefore never be served from, or entered
// into, the cel cache: the composition is PER OBJECT, so handing object B the
// buffer object A just composed would give both the same layout, which is the
// whole point of moving the draw to runtime. Blood cels are 28 B, so excluding
// them costs the cache nothing it wanted.
extern "C" unsigned char* Tethys_gBloodBlock = nullptr;
extern "C" void Tethys_BloodScatter(unsigned char* pDst, int psxW, int psxH,
                                    int dstCap, unsigned int objSeed,
                                    unsigned int frameSeed);
extern "C" unsigned int Tethys_gDbufCelLive = 0;    // 'e'  on overlay row 28
extern "C" unsigned int Tethys_gDbufCelWraps = 0;   // 'ev' on overlay row 28

// 427.ao.8: AND FROM A QUARTER TO AN EIGHTH, 12,288 -> 14,336 B without a
// cartridge, because raising the per-entry cap to 3,520 pulls Abe's own 3,072 B
// cels into the cache and they have to fit BESIDE the blast, not instead of it.
// Measured for the 827/1000 blast: window of 2 cels 7,040 B, plus everything
// else allocated in the same tick (Abe up to 3,072, rock 600, smoke 720, flash
// 192, mudokon 1,360) = 12,984 B, so 1,352 B of slack against 14,336.
//   The floor is what a cel TOO BIG to cache may overwrite, and on a mine screen
// nothing decodes below it any more: the largest type-5 cel there is the blast's
// own 3,520 B, which is now cached rather than decoded low.
//
// 427.ao.7: THE SPLIT MOVED FROM A HALF TO A QUARTER, 8,192 -> 12,288 B of cache
// without a cartridge.
//
// WHY IT HAD TO. The mine's two animations run three frames apart forever
// (BaseBomb spawns its Particle at frame 3 and both advance one frame a tick),
// so for the second one's decode to become a hit the cache must hold gap+1
// consecutive cels. Measured on the pre-shrunk chunk: 2 cels 5,440 B, 3 cels
// 8,160, 4 cels 10,880 -- and the rest of the explosion (one rock cel 600, one
// flare 1,720, one smoke 1,408) adds 3,728 on top. Against the old 8,192 not
// even a one-frame gap fitted.
//
// WHAT IT COSTS, and it is a real cost stated plainly: a cel too big to cache
// decodes at offset 0 UPWARD, and anything it reaches is dropped
// (TethysCelEvictLow). Raising the ceiling from 8,192 to 12,288 means a decode
// between 4,096 and 8,192 B now evicts where it used to be free. That is
// bounded and local -- it drops only the entries actually overwritten, the
// biggest such cels belong to the ZBall screens where no explosion happens, and
// `ev` on row 28 is the instrument that says whether it hurts.
static inline unsigned int TethysCelFloor()
{
    return Tethys_gDbufScratchBytes / 8u;
}

extern "C" void Tethys_DbufScratchForget()
{
    TETHYS_CEL_QUIESCE(); // 445.ao.1: the slave may be writing into what this forgets
    sTethysCelN = 0;
    sTethysCelLow = Tethys_gDbufScratchBytes;
    Tethys_gDbufCelLive = 0;
}

// Index of this cel's entry, or -1. No side effects: the prefetch walk asks it
// too, and a cel it finds is not a decode anybody saved.
static long TethysCelLookup(const unsigned char* src, unsigned int len)
{
    for (unsigned int i = 0; i < sTethysCelN; i++)
    {
        if (sTethysCel[i].src == src && sTethysCel[i].len == len)
        {
            return static_cast<long>(i);
        }
    }
    return -1;
}

// Offset of this cel inside the scratch, or -1.
static long TethysCelFind(const unsigned char* src, unsigned int len)
{
    TETHYS_CEL_QUIESCE();
    const long i = TethysCelLookup(src, len);
    if (i < 0)
    {
        return -1;
    }
    if (sTethysCel[i].job == kTethysCelSlave)
    {
        sTethysCel[i].job = kTethysCelMine;
        Tethys_gSlzHit++;
    }
    return static_cast<long>(sTethysCel[i].off);
}

// Reserve room for a cel we are about to decode, or -1 if it cannot be cached.
static long TethysCelAlloc(const unsigned char* src, unsigned int len)
{
    TETHYS_CEL_QUIESCE();
    if (len == 0u || len > kTethysCelMax)
    {
        return -1;
    }
    const unsigned int need = (len + 3u) & ~3u;
    const unsigned int low = TethysCelFloor();
    if (Tethys_gDbufScratchBytes <= low || need > Tethys_gDbufScratchBytes - low)
    {
        return -1;
    }
    if (sTethysCelLow == 0u || sTethysCelLow > Tethys_gDbufScratchBytes)
    {
        sTethysCelLow = Tethys_gDbufScratchBytes;   // first use
    }
    // 427.ao.7 -- A RING, NOT A RESET, AND IT IS WHAT MAKES A STAGGERED INSTANCE
    // WORK AT ALL.
    //
    // The old policy dropped EVERY entry when the bump pointer ran out. That is
    // fine for an animation whose instances share a frame -- the twelve rocks of
    // a burst all decode the same cel in the same tick and hit before any wrap
    // can happen -- and it is exactly wrong for instances that DO NOT: the entry
    // a second instance is waiting for is by construction one of the oldest, so
    // the wrap threw away precisely what the hit depended on. With four or five
    // new entries a tick, a 12 KB region wraps every three or four ticks and a
    // three-tick-old cel was a coin toss.
    //
    // Now the pointer alone wraps, back to the top, and an allocation drops ONLY
    // the entries whose bytes it actually overwrites. That makes the cache hold
    // the most recent N cels for as long as they fit, which is the property a
    // staggered instance needs -- and the overlap test also means the bump
    // pointer no longer has to satisfy any invariant, so TethysCelEvictLow's
    // conservative re-derivation below can leave it anywhere without risk.
    if (sTethysCelLow < low + need)
    {
        sTethysCelLow = Tethys_gDbufScratchBytes;   // the POINTER wraps, not the table
        Tethys_gDbufCelWraps++;
    }
    const unsigned int celOff = sTethysCelLow - need;
    {
        unsigned int k = 0;
        for (unsigned int i = 0; i < sTethysCelN; i++)
        {
            const unsigned int a = sTethysCel[i].off;
            const unsigned int b = a + ((sTethysCel[i].len + 3u) & ~3u);
            if (b <= celOff || a >= celOff + need)
            {
                sTethysCel[k++] = sTethysCel[i];    // no overlap: it survives
            }
            else
            {
                // 445.ao.1: an entry of the batch being built (the prefetch walk
                // is the only caller that can meet one) loses its bytes to this
                // allocation, so its job must never run: the slave would write
                // into the cel that now owns them.
                Tethys_SlzDrop(sTethysCel[i].job);
            }
        }
        sTethysCelN = k;
    }
    if (sTethysCelN >= kTethysCelSlots)
    {
        // The table, not the bytes, is what ran out. Forget the OLDEST, which is
        // entry 0 because the array is kept in allocation order.
        Tethys_SlzDrop(sTethysCel[0].job); // 445.ao.1: same reason as above
        for (unsigned int i = 1; i < sTethysCelN; i++)
        {
            sTethysCel[i - 1] = sTethysCel[i];
        }
        sTethysCelN--;
    }
    sTethysCelLow = celOff;
    sTethysCel[sTethysCelN].src = src;
    sTethysCel[sTethysCelN].len = len;
    sTethysCel[sTethysCelN].off = sTethysCelLow;
    sTethysCel[sTethysCelN].job = kTethysCelMine; // the prefetch walk overwrites it
    sTethysCelN++;
    Tethys_gDbufCelLive = sTethysCelN;
    return static_cast<long>(sTethysCelLow);
}

// A cel too big to cache owns [0, len) of the scratch. Drop what it overwrites.
static void TethysCelEvictLow(unsigned int len)
{
    TETHYS_CEL_QUIESCE();
    if (len <= TethysCelFloor())
    {
        return;                                     // cannot reach any entry
    }
    unsigned int k = 0;
    for (unsigned int i = 0; i < sTethysCelN; i++)
    {
        if (sTethysCel[i].off >= len)
        {
            sTethysCel[k++] = sTethysCel[i];
        }
    }
    if (k != sTethysCelN)
    {
        sTethysCelN = k;
        Tethys_gDbufCelLive = k;
        // Re-derive the bump pointer from what survived: handing out space below
        // a survivor is fine, handing out space it occupies is not.
        unsigned int lowest = Tethys_gDbufScratchBytes;
        for (unsigned int i = 0; i < k; i++)
        {
            if (sTethysCel[i].off < lowest)
            {
                lowest = sTethysCel[i].off;
            }
        }
        sTethysCelLow = lowest;
    }
}

// 445.ao.1 -- CLOSE THE SLAVE'S BATCH AND SETTLE EVERY ENTRY IT OWED. Called by
// Tethys_PresentFrameOnce before the sprite flush (the planned end of the
// window), and by TETHYS_CEL_QUIESCE from anything that touches the cache while
// a batch is still open. Tethys_SlzJoin waits until the slave has LEFT the batch
// and purges this CPU's cache lines over every destination it wrote, so an
// entry it finished is as good as one decoded here. An entry it never reached is
// dropped: its bytes are whatever the scratch held before.
extern "C" void Tethys_CelFence()
{
    if (!Tethys_gSlzActive)
    {
        return;
    }
    Tethys_SlzJoin();
    unsigned int k = 0;
    for (unsigned int i = 0; i < sTethysCelN; i++)
    {
        TethysCelEntry e = sTethysCel[i];
        if (e.job >= 0)
        {
            if (!Tethys_SlzJobDone(e.job))
            {
                continue;
            }
            e.job = kTethysCelSlave;
        }
        sTethysCel[k++] = e;
    }
    sTethysCelN = k;
    Tethys_gDbufCelLive = k;
}
extern "C" unsigned int Tethys_gDbufRaw[2];
extern "C" unsigned int Tethys_gDbufBytes[2];
extern "C" unsigned int Tethys_gDbufFall;
extern "C" unsigned int Tethys_gAnimRebind; // ao242.17 'mv': FrameHeader rebinds after a heap compaction
// SATURN (ao262.10): the two silent object-killers, see Init_402D20.
extern "C" unsigned int Tethys_gVramFail;
extern "C" unsigned int Tethys_gPalFail;
extern "C" unsigned int Tethys_gInAnimate; // SATURN (ao242.6): the parent split
extern "C" unsigned int Tethys_RawTicks(void);
// SATURN (ao242.13) the probe gate -- see src/renderer_saturn.cxx.
extern "C" unsigned char Tethys_gProbeOn;
#define TETHYS_PT() (Tethys_gProbeOn ? Tethys_RawTicks() : 0u)
extern "C" unsigned int Tethys_gTear;
// ao262.18 TETHYS_PD -- AND THE ROOT CAUSE IS IN SRL, NOT IN THE GAUGE.
//
// The `d` probe printed T9999 -- the clamp -- on the busy hardware screens, and
// held it for twenty seconds: one AO type credited with >= 999.9 ms per tick,
// which is not a slow object, it is a poisoned accumulator. The mechanism is
// SRL::Timer::Capture (SaturnRingLib/saturnringlib/srl_timer.hpp:1084):
//
//     uint16_t frtValue = (FrchReg << 8) | FrclReg;   // <-- FRT read FIRST
//     __asm__ volatile("" : : : "memory");
//     return Tickstamp(Timer::overflowCounter, frtValue);   // counter read AFTER
//
// overflowCounter is incremented by FrtHandler, an INTERRUPT HANDLER (same file,
// :891). If the FRT wraps between those two reads, the low half is pre-wrap
// (0xFFFF-ish) and the high half is post-wrap: the timestamp lands 65,536 ticks
// -- 315 ms -- in the FUTURE. The next capture is normal, so `end - start`
// underflows u32 to ~4.29e9, and one such addition owns its accumulator for the
// rest of the screen. The FRT wraps every ~315 ms, so on a twenty-second visit
// there are ~60 windows, and this port makes hundreds of captures a tick.
//
// THIS IS NOT A `d` PROBE DEFECT. Every bracket in the port reads through
// Tethys_RawTicks and every one of them is exposed; `d` is simply where it
// landed on 2026-08-22. It is also why an unclamped gauge used to print a
// ten-digit field and blow the row width (bt1147).
//
// The fix is at the DELTA, not at the capture, and that is deliberate: reading
// the counter twice to close the race would double the cost of every bracket
// (K = 0.44 raw ticks = 56 SH-2 cycles per pair on hardware, ~470 pairs a tick
// on c8), which is the tax ao242.13 built the gate to remove. A backwards delta
// is never valid, and the tear is always exactly +/- 65,536 ticks, so ONE
// unsigned compare against half a wrap rejects both directions. 32,768 ticks is
// 157 ms; no frame-path bracket is within an order of magnitude of that.
//   A statement expression, so the operands are evaluated ONCE -- `e` is a live
// hardware read and a naive macro would call it twice and measure the wrong
// thing. Not a static inline: bt1136 measured those NOT being inlined at -Os.
//   E on row 21 counts the rejects. If T9999 ever comes back with E reading 000,
// this diagnosis is refuted and the next reading is the accumulator itself.
//   The reject path is a CALL, not an inline increment: it is cold by
// construction (a tear is a once-per-screen event at worst), and the address
// literal plus load-add-store it replaces was costing text at all fifteen sites
// against a HWRAM pre-flight floor with 0.2 KB of margin left.
#define TETHYS_PD(e, s) ({ const unsigned int tethys_pd_ = (unsigned int) ((e) - (s)); \
    (tethys_pd_ < 32768u) ? tethys_pd_ : Tethys_TearDrop(); })

// Fix pollution from windows.h
#undef min
#undef max

namespace AO {

EXPORT s16* CC Animation_OnFrame_Slig_46F610(void* pObj, s16* pData)
{
    auto pSlig = static_cast<Slig*>(pObj);
    if (pSlig->field_8_update_delay != 0)
    {
        return pData + 2;
    }

    BulletType bulletType = BulletType::ePossessedSlig_0;
    if (pSlig->field_10A_flags.Get(Flags_10A::e10A_Bit2_bPossesed))
    {
        pSlig->field_254_prevent_depossession |= 1u;
        bulletType = BulletType::ePossessedSlig_0;
    }
    else
    {
        bulletType = BulletType::eNormalBullet_1;
    }

    const FP xOff = pSlig->field_BC_sprite_scale * FP_FromInteger(pData[0]);
    const FP yOff = pSlig->field_BC_sprite_scale * FP_FromInteger(pData[1]);
    if (pSlig->field_10_anim.field_4_flags.Get(AnimFlags::eBit5_FlipX))
    {
        auto pBullet = ao_new<Bullet>();
        if (pBullet)
        {
            pBullet->ctor_409380(
                pSlig,
                bulletType,
                pSlig->field_A8_xpos,
                yOff + pSlig->field_AC_ypos,
                FP_FromInteger(-640),
                0,
                pSlig->field_BC_sprite_scale,
                0);
        }

        New_ShootingFire_Particle_419720(
            pSlig->field_A8_xpos - xOff,
            pSlig->field_AC_ypos + yOff,
            1,
            pSlig->field_BC_sprite_scale);

        auto pBulletShell = ao_new<BulletShell>();
        if (pBulletShell)
        {
            pBulletShell->ctor_462790(
                pSlig->field_A8_xpos,
                pSlig->field_AC_ypos + yOff,
                0,
                pSlig->field_BC_sprite_scale);
        }
    }
    else
    {
        auto pBullet = ao_new<Bullet>();
        if (pBullet)
        {
            pBullet->ctor_409380(
                pSlig,
                bulletType,
                pSlig->field_A8_xpos,
                yOff + pSlig->field_AC_ypos,
                FP_FromInteger(640),
                0,
                pSlig->field_BC_sprite_scale,
                0);
        }

        New_ShootingFire_Particle_419720(
            pSlig->field_A8_xpos + xOff,
            pSlig->field_AC_ypos + yOff,
            0,
            pSlig->field_BC_sprite_scale);

        auto pBulletShell = ao_new<BulletShell>();
        if (pBulletShell)
        {
            pBulletShell->ctor_462790(
                pSlig->field_A8_xpos,
                pSlig->field_AC_ypos + yOff,
                1,
                pSlig->field_BC_sprite_scale);
        }
    }

    if (pSlig->field_BC_sprite_scale == FP_FromDouble(0.5))
    {
        SFX_Play_43AD70(SoundEffect::SligShoot_6, 85);
    }
    else
    {
        SFX_Play_43AD70(SoundEffect::SligShoot_6, 0);
    }

    Event_Broadcast_417220(kEvent_2, pSlig);
    Event_Broadcast_417220(kEvent_14, pSlig);

    Dove::All_FlyAway_40F390();

    return pData + 2;
}

EXPORT s16* CC Animation_OnFrame_ZBallSmacker_41FB00(void* pObj, s16* pData);

EXPORT s16* CC Slog_OnFrame_471FD0(void* pObj, s16* pData)
{
    auto pSlog = static_cast<Slog*>(pObj);
    if (pSlog->field_10C_pTarget)
    {
        PSX_RECT targetRect = {};
        pSlog->field_10C_pTarget->VGetBoundingRect(&targetRect, 1);

        PSX_RECT slogRect = {};
        pSlog->VGetBoundingRect(&slogRect, 1);

        if (RectsOverlap(slogRect, targetRect))
        {
            if (pSlog->field_10C_pTarget->field_BC_sprite_scale == pSlog->field_BC_sprite_scale && !pSlog->field_110)
            {
                if (pSlog->field_10C_pTarget->VTakeDamage(pSlog))
                {
                    FP blood_xpos = {};
                    if (pSlog->field_10_anim.field_4_flags.Get(AnimFlags::eBit5_FlipX))
                    {
                        blood_xpos = pSlog->field_A8_xpos - (pSlog->field_BC_sprite_scale * FP_FromInteger(pData[0]));
                    }
                    else
                    {
                        blood_xpos = pSlog->field_A8_xpos + (pSlog->field_BC_sprite_scale * FP_FromInteger(pData[0]));
                    }

                    const FP blood_ypos = (pSlog->field_BC_sprite_scale * FP_FromInteger(pData[1])) + pSlog->field_AC_ypos;

                    auto pBlood = ao_new<Blood>();
                    if (pBlood)
                    {
                        pBlood->ctor_4072B0(
                            blood_xpos,
                            blood_ypos - FP_FromInteger(8),
                            (pSlog->field_B4_velx * FP_FromInteger(2)),
                            FP_FromInteger(0),
                            pSlog->field_BC_sprite_scale,
                            50);
                    }

                    pSlog->field_110 = 1;

                    SFX_Play_43AD70(SoundEffect::SlogBite_39, 0);
                }
            }
        }
    }

    return pData + 2;
}

const FP_Point kAbeVelTable_4C6608[6] = {
    {FP_FromInteger(3), FP_FromInteger(-14)},
    {FP_FromInteger(10), FP_FromInteger(-10)},
    {FP_FromInteger(15), FP_FromInteger(-8)},
    {FP_FromInteger(10), FP_FromInteger(3)},
    {FP_FromInteger(10), FP_FromInteger(-4)},
    {FP_FromInteger(4), FP_FromInteger(-3)}};

EXPORT s16* CC Abe_OnFrame_429E30(void* pObj, s16* pData)
{
    auto pAbe = static_cast<Abe*>(pObj);

    FP xVel = kAbeVelTable_4C6608[pAbe->field_19D_throw_direction].field_0_x * pAbe->field_BC_sprite_scale;
    const FP yVel = kAbeVelTable_4C6608[pAbe->field_19D_throw_direction].field_4_y * pAbe->field_BC_sprite_scale;

    FP directed_x = {};
    if (sActiveHero_507678->field_10_anim.field_4_flags.Get(AnimFlags::eBit5_FlipX))
    {
        xVel = -xVel;
        directed_x = -(pAbe->field_BC_sprite_scale * FP_FromInteger(pData[0]));
    }
    else
    {
        directed_x = (pAbe->field_BC_sprite_scale * FP_FromInteger(pData[0]));
    }

    FP data_y = FP_FromInteger(pData[1]);

    FP hitX = {};
    FP hitY = {};
    PathLine* pLine = nullptr;
    if (sCollisions_DArray_504C6C->RayCast_40C410(
            pAbe->field_A8_xpos,
            pAbe->field_AC_ypos + data_y,
            pAbe->field_A8_xpos + directed_x,
            pAbe->field_AC_ypos + data_y,
            &pLine,
            &hitX,
            &hitY,
            pAbe->field_BC_sprite_scale != FP_FromDouble(0.5) ? 6 : 0x60))
    {
        directed_x = hitX - pAbe->field_A8_xpos;
        xVel = -xVel;
    }

    if (sActiveHero_507678->field_198_pThrowable)
    {
        sActiveHero_507678->field_198_pThrowable->field_A8_xpos = directed_x + sActiveHero_507678->field_A8_xpos;
        BaseThrowable* pThrowable = sActiveHero_507678->field_198_pThrowable;
        pThrowable->field_AC_ypos = (pAbe->field_BC_sprite_scale * data_y) + sActiveHero_507678->field_AC_ypos;
        pThrowable->VThrow(xVel, yVel);
        pThrowable->field_BC_sprite_scale = pAbe->field_BC_sprite_scale;
        sActiveHero_507678->field_198_pThrowable = nullptr;
    }
    return pData + 2;
}

TFrameCallBackType kAbe_Anim_Frame_Fns_4CEBEC[] = {Abe_OnFrame_429E30};
TFrameCallBackType kSlig_Anim_Frame_Fns_4CEBF0[] = {Animation_OnFrame_Slig_46F610};
TFrameCallBackType kSlog_Anim_Frame_Fns_4CEBF4[] = {Slog_OnFrame_471FD0};
TFrameCallBackType kZBall_Anim_Frame_Fns_4CEBF8[] = {Animation_OnFrame_ZBallSmacker_41FB00};

void Animation::vDecode()
{
    VDecode_403550();
}

static IRenderer::BitDepth AnimFlagsToBitDepth(const BitField32<AnimFlags>& flags)
{
    if (flags.Get(AnimFlags::eBit14_Is16Bit))
    {
        return IRenderer::BitDepth::e16Bit;
    }
    else if (flags.Get(AnimFlags::eBit13_Is8Bit))
    {
        return IRenderer::BitDepth::e8Bit;
    }
    return IRenderer::BitDepth::e4Bit;
}

#ifdef TETHYS_SATURN
// SATURN (bt863): both last-screen crashes trace to a corrupt/stale resource
// block pointer (*field_20_ppBlock resolved to 0x1A57120F -- not cart/HWRAM/LWRAM).
// A garbage block feeds garbage into BOTH the animation callback dispatch
// (field_1C_fn_ptr_array[*data] -> wild function pointer -> the 0x0D773xxx jump)
// AND UploadTexture (garbage compression_type 188 -> the CMP fatal). VDecode's
// existing guard only rejected null, not garbage. Validate the block lands in a
// real region; if not, SKIP the frame (draw stale, never crash) and record the
// signature so the corruption SOURCE (which anim, is the address consistent) is
// visible without a death screen. This is a firewall, not the root fix.
extern "C" volatile s32 Tethys_gAnimBadBlock = 0; // count of skipped garbage-block decodes
static inline bool Tethys_BlockPtrSane(const u8* b)
{
    const u32 a = reinterpret_cast<u32>(b);
    // SATURN (512.ae.7): LWRAM first. Without a cartridge the resource heap is
    // LWRAM, so the common block paid all four tests to pass on the last one;
    // the tests are pure and ORed, so the order changes no answer. Profiled on
    // Exoddus (512.ae.6, Mednafen, 22 demos): 0.6 % of the play samples, out of
    // line (-Os), 1,625 of 1,764 of them from Animation::Get_FrameHeader_40B730.
    // Oddysee (512.ao.2 against 512.ao.3, 30 demos): 0.104 -> 0.088 ms a tick.
    return (a >= 0x00200000u && a < 0x00300000u)   // LWRAM
        || (a >= 0x06000000u && a < 0x06100000u)   // HWRAM
        || (a >= 0x02400000u && a < 0x02800000u)   // cart, cached
        || (a >= 0x22400000u && a < 0x22800000u);  // cart, uncached
}

// SATURN (bt955): the SAME corruption class also reaches the UPDATE/CULLING
// path, which the bt863 firewall above never covered -- it only guards
// VDecode_403550. Field death on hardware (SH-2 CPU address error, fr91475,
// ~51 min in): Is_In_Current_Camera_417CC0 -> VGetBoundingRect_418120 ->
// Get_FrameHeader_403A00, whose result is dereferenced with no test at all
// 23 call sites. Gauges for the twin firewall installed there:
//   n   = rejects
//   why = 1 no/insane block, 2 frame index out of range, 3 misaligned or
//         out-of-region frame header
//   ptr = the last rejected value (the SAME address every time names a single
//         stale owner; drifting addresses mean a wandering write)
extern "C" volatile s32 Tethys_gAnimBadFrame = 0;
extern "C" volatile s32 Tethys_gAnimBadWhy = 0;
extern "C" volatile u32 Tethys_gAnimBadPtr = 0;

// SATURN (387.ao.1): the chant glow (src/chant_glow.cxx). Declared here rather
// than in a header because this is the single call site in the engine, and the
// gate is a plain global so the compiler can keep it in a register across the
// switch without a call.
extern "C" volatile s32 Tethys_gChantGlowOn;
extern "C" void Tethys_ChantGlowComposite(void* pAnim, u8* pDst, s32 psxW, s32 psxH,
                                          s32 capBytes);

// 445.ao.1 -- THE PREFETCH WALK. The slave half, and why it runs one tick ahead,
// is in src/slave_lzss.cxx.
//
// WHICH ANIMATIONS. AnimateAll decodes an animation when its frame counter,
// decremented, reaches 0: the ones that stand at 1 now. Read AFTER this tick's
// AnimateAll, the counter names exactly who decodes on the next one -- unless
// the game changes the animation in between (a state change in VUpdate), and
// then the entry is simply never asked for.
//
// WHICH FRAME. VDecode_403550's frame step, mirrored without its side effects:
// forward or backward, back to the loop start or held on the last frame. Its
// frame callbacks are not mirrored; they run before the frame header is read
// and do not choose the cel.
//
// WHAT IS REFUSED, and every refusal means "the master decodes it next tick, as
// it always did": whatever the scratch path would not take (not type 4/5,
// longer than a cache entry, the blood block, the chant menu), whatever a
// Get_FrameHeader_403A00 firewall would reject -- every offset is bounded by the
// block's own size here -- and whatever is not an Animation. The list also holds
// AnimationUnknown, whose vDecode is empty and whose fields are not these; there
// is no RTTI, so the vtable pointer tells them apart.
extern "C" u32 Tethys_AnimBlockBytes(u8** ppRes); // ResourceManager.cpp
static const void* sTethysAnimVptr = nullptr;     // latched in VDecode_403550

static void TethysPrefetchOne(Animation* pAnim)
{
    u8** const ppBlock = pAnim->field_20_ppBlock;
    if (!ppBlock || !*ppBlock || !Tethys_BlockPtrSane(*ppBlock) || pAnim->field_84_vram_rect.w <= 0)
    {
        return;
    }
    const u8* const pBlock = *ppBlock;
    const u32 blockBytes = Tethys_AnimBlockBytes(ppBlock);
    const u32 tableOff = static_cast<u32>(pAnim->field_18_frame_table_offset);
    if (blockBytes < 12u || (tableOff & 3u) || tableOff > blockBytes - 12u)
    {
        return;
    }
    const AnimationHeader* const pHead = reinterpret_cast<const AnimationHeader*>(pBlock + tableOff);
    const s32 nFrames = pHead->field_2_num_frames;
    if (nFrames <= 0 || static_cast<u32>(nFrames) > (blockBytes - tableOff - 8u) / 4u)
    {
        return;
    }
    const BitField32<AnimFlags>& flags = pAnim->field_4_flags;
    if (nFrames == 1 && flags.Get(AnimFlags::eBit12_ForwardLoopCompleted))
    {
        return; // VDecode_403550 leaves before decoding anything
    }
    s32 frame = pAnim->field_92_current_frame;
    if (flags.Get(AnimFlags::eBit19_LoopBackwards))
    {
        frame = static_cast<s16>(frame - 1);
        if (frame < pHead->field_4_loop_start_frame)
        {
            frame = flags.Get(AnimFlags::eBit8_Loop) ? nFrames - 1 : frame + 1;
        }
    }
    else
    {
        frame = static_cast<s16>(frame + 1);
        if (frame >= nFrames)
        {
            frame = flags.Get(AnimFlags::eBit8_Loop) ? pHead->field_4_loop_start_frame : frame - 1;
        }
    }
    if (frame < 0 || frame >= nFrames)
    {
        return;
    }
    const u32 infoOff = pHead->mFrameOffsets[frame];
    if ((infoOff & 3u) || infoOff >= blockBytes || blockBytes - infoOff < sizeof(FrameInfoHeader))
    {
        return;
    }
    const u32 headOff = reinterpret_cast<const FrameInfoHeader*>(pBlock + infoOff)->field_0_frame_header_offset;
    if ((headOff & 3u) || headOff >= blockBytes || blockBytes - headOff < sizeof(FrameHeader))
    {
        return;
    }
    const FrameHeader* const pFrame = reinterpret_cast<const FrameHeader*>(pBlock + headOff);
    if (pFrame->field_7_compression_type != CompressionType::eType_4_RLE
        && pFrame->field_7_compression_type != CompressionType::eType_5_RLE)
    {
        return;
    }
    const u8* const pSrc = reinterpret_cast<const u8*>(&pFrame->field_8_width2);
    const u32 len = *reinterpret_cast<const u32*>(pSrc);
    if (len == 0u || len > kTethysCelMax || len > Tethys_gDbufScratchBytes)
    {
        return;
    }
    if (pBlock == Tethys_gBloodBlock       // composed per object, never cached
        || TethysCelLookup(pSrc, len) >= 0 // cached already, or asked for by this walk
        || !Tethys_SlzRoom())
    {
        return;
    }
    const long off = TethysCelAlloc(pSrc, len);
    if (off < 0)
    {
        return;
    }
    // TethysCelAlloc appends, so the new entry is the last one. Tethys_SlzRoom
    // says the add below succeeds; if it ever did not, the entry would be a cel
    // with no bytes behind it, so it is taken back rather than trusted.
    const int job = Tethys_SlzAdd(pSrc, Tethys_gDbufScratch + off, len);
    if (job < 0)
    {
        sTethysCelN--;
        Tethys_gDbufCelLive = sTethysCelN;
        return;
    }
    sTethysCel[sTethysCelN - 1].job = job;
}

// Game.cpp, right after AnimateAll.
extern "C" void Tethys_CelPrefetch()
{
    if (!Tethys_kSlzOn || Tethys_gSlzDead || Tethys_gDbufScratch == nullptr
        || Tethys_gChantGlowOn || sTethysAnimVptr == nullptr || !gObjList_animations_505564)
    {
        return;
    }
    TETHYS_CEL_QUIESCE(); // a batch with no present since: settle it before reusing the list
    Tethys_SlzBegin();
    for (s32 i = 0; i < gObjList_animations_505564->Size(); i++)
    {
        AnimationBase* const pBase = gObjList_animations_505564->ItemAt(i);
        if (!pBase)
        {
            break;
        }
        if (pBase->field_4_flags.Get(AnimFlags::eBit2_Animate)
            && pBase->field_E_frame_change_counter == 1
            && *reinterpret_cast<const void* const*>(pBase) == sTethysAnimVptr)
        {
            TethysPrefetchOne(static_cast<Animation*>(pBase));
        }
    }
    Tethys_SlzKick();
}
#endif

void Animation::UploadTexture(const FrameHeader* pFrameHeader, const PSX_RECT& vram_rect, s16 width_bpp_adjusted)
{
    IRenderer& renderer = *IRenderer::GetRenderer();
#ifdef TETHYS_SATURN
    // SATURN (495.ao.1): TELL THE RENDERER WHERE THIS CEL WILL BE DRAWN. A cel of
    // the far plane (sprite scale 0.5) is drawn from a texture halved in each
    // direction; the renderer writes it halved straight away when it knows, and
    // saves the full copy and the pass that halved it at draw time
    // (src/renderer_saturn.cxx, Upload). The scale is the OWNER's, read now: an
    // object that changes plane writes field_BC_sprite_scale in its VUpdate,
    // before this decode, while field_14_scale is only refreshed by its next
    // VRender. For an animation that is not its owner's field_10_anim (a mine's
    // light, a rope's segments), field_14_scale is the only scale there is and
    // nothing changes it after the constructor. The renderer reads the hint and
    // clears it in its Upload; when no Upload follows, the next one overwrites it.
    {
        FP tethysScale = field_14_scale;
        BaseGameObject* const pOwner = field_94_pGameObj;
        if (pOwner && pOwner->field_6_flags.Get(BaseGameObject::eIsBaseAnimatedWithPhysicsObj_Bit5))
        {
            BaseAnimatedWithPhysicsGameObject* const pPhys = static_cast<BaseAnimatedWithPhysicsGameObject*>(pOwner);
            if (this == &pPhys->field_10_anim)
            {
                tethysScale = pPhys->field_BC_sprite_scale;
            }
        }
        Tethys_gUpHalfHint = (tethysScale == FP_FromDouble(0.5)) ? 1 : 0;
    }
    // SATURN ROOT FIX (ao242.17) -- pFrameHeader IS A RAW DEREF OF A MOVABLE
    // BLOCK, AND EVERYTHING BELOW CAN MOVE IT.
    //
    // THE POINTER. vDecode builds it as
    //     &(*field_20_ppBlock)[pFrameInfoHeader->field_0_frame_header_offset]
    // (this file, in VDecode just above the call to us) -- a raw u8* into this
    // animation's own resource block, passed down here and then used both as
    // the compression-type discriminator AND as the DECOMPRESSION SOURCE
    // (&pFrameHeader->field_8_width2 in every arm of the switch).
    //
    // WHAT MOVES IT. Two allocation sites sit BETWEEN that deref and its use:
    // the bt870 buffer growth immediately below, and EnsureDecompressionBuffer
    // inside four of the five switch arms. Both call
    // Alloc_New_Resource_454F20, i.e. Alloc_New_Resource_Impl with
    // bReclaimOnFail = true, and on a first-fit miss that runs
    // Reclaim_Memory_455660(0) -- which, because sizeToReclaim == 0 is
    // rewritten to kResHeapSize (ResourceManager.cpp, top of the function),
    // COMPACTS THE WHOLE HEAP and memmoves every non-locked block. The
    // animation block is non-locked: Anim chunks are created with
    // Alloc_New_Resource_454F20 (locked = false), including the CAM-EMBEDDED
    // ones -- which is exactly what the R1P15C07/C08 background barrels are
    // (kBgAnimRecords maps them to "R1P15C07.CAM" +24764 and "R1P15C08.CAM"
    // +28752, not to any .BAN).
    //
    // So the sequence is: deref -> allocate -> heap compacts -> decompress from
    // a pointer that now names somebody else's bytes. bt828 already wrote this
    // hazard class down at the reclaim retry itself ("any live object that
    // cached a RAW deref (u8*) of a moved block is left with a DANGLING
    // non-null pointer"); this is that class, on the animation decode path.
    // The handle survives the move, so the repair is free: keep the OFFSET and
    // re-derive.
    //
    // WHY THIS IS SHAPED AS A HOIST RATHER THAN FIVE REBINDS. Doing the
    // allocating UP FRONT -- both sites, before the switch -- leaves exactly
    // ONE window to close instead of five, and the arms then find the buffer
    // already present so their own EnsureDecompressionBuffer cannot allocate
    // and cannot move anything. Behaviour is identical: every arm that calls it
    // would have called it immediately anyway, and type 0 (which needs no
    // buffer) is excluded by the same test the switch uses.
    //
    // WHEN IT FIRES, which is why the report is "it corrupts WHEN I pull the
    // lever / chant" rather than "it is always wrong": the first fit only
    // misses once the heap is fragmented, and those events are precisely what
    // fragments it -- each new object (the lift wheel and pulley starting to
    // animate, the BirdPortal's terminators and sparks) takes its own resource,
    // vram and palette allocations mid-screen. 'mv' on row 7 counts the
    // rebinds: mv00 for a whole screen means no block moved under a decode
    // there and this fix is not what changed anything.
    const u8* const fhBlock0 = field_20_ppBlock ? *field_20_ppBlock : nullptr;
    const u32 fhOff = fhBlock0
                          ? static_cast<u32>(reinterpret_cast<const u8*>(pFrameHeader) - fhBlock0)
                          : 0u;
    // 414.ao.1: THE SCRATCH DECISION, TAKEN FIRST AND TAKEN ONCE. A type 4/5
    // frame whose decoder write fits the shared scratch (main.cxx binds one
    // with AND without a cart) never touches a buffer of its own -- so it must
    // not ALLOCATE one either: no bt870 growth, no EnsureDecompressionBuffer,
    // nothing that can compact the heap under this decode. The write length is
    // the u32 the decoder honours (below); the READ is Upload's
    // SlotBytes(tw, ch), which the pack contract makes equal to it -- checked
    // offline over all 35,019 compressed frames on the disc, read > write on
    // none. Deciding on the frame's own length rather than on
    // field_28_dbuf_size lets an animation whose declared box is large still
    // use the scratch for every frame it actually has.
    bool bTethysScratch = false;
    {
        const CompressionType ct0 = pFrameHeader->field_7_compression_type;
        if (Tethys_gDbufScratch != nullptr
            && (ct0 == CompressionType::eType_4_RLE || ct0 == CompressionType::eType_5_RLE))
        {
            const u32 lzLen = *reinterpret_cast<const u32*>(&pFrameHeader->field_8_width2);
            bTethysScratch = (lzLen <= Tethys_gDbufScratchBytes);
        }
    }
    // SATURN ROOT FIX (bt870): Type 4/5 (LZSS) embeds its TRUE decompressed
    // length as the first u32 of the payload, and Decompress_Type_4_5 writes
    // exactly that many bytes -- IGNORING field_28_dbuf_size. For several frames
    // that dest_len EXCEEDS the buffer sized from the anim's maxW/maxH (offline
    // tools/check_anim_overrun.py: R1ROPES.BAN id=1000 the pull-cable +56 B,
    // FXFLARE +12, PORTAL +16 -- all cmp5). The write then overruns the
    // decompression buffer and stomps the adjacent heap block's Header
    // (0x0B0B0B0C) -> HI!=0 "walking as Abe" at screen 8, Abe's palette lost
    // first. PC's 5 MB heap absorbs the spill; Saturn's packed cart heap does
    // not. GROW the buffer to hold the full frame before decompressing (renders
    // correctly, no clip). Sanity-capped so a garbage dest_len can't OOM.
    // 414.ao.1: only for a frame the scratch does not take -- see above.
    if (!bTethysScratch)
    {
        const CompressionType ct = pFrameHeader->field_7_compression_type;
        if (ct == CompressionType::eType_4_RLE || ct == CompressionType::eType_5_RLE)
        {
            const u32 destLen = *reinterpret_cast<const u32*>(&pFrameHeader->field_8_width2);
            if (destLen > field_28_dbuf_size && destLen <= 0x40000u) // <=256K sanity cap
            {
                if (field_24_dbuf)
                {
                    ResourceManager::FreeResource_455550(field_24_dbuf);
                }
                field_28_dbuf_size = destLen;
                // SATURN (ao262.2): NON-FATAL. The `return` below is this
                // site's whole point -- skip the frame rather than overrun --
                // and it was unreachable, because Alloc_New_Resource_454F20
                // fatals on failure. destLen is up to 256 KB; it fits the 4 MB
                // cart heap and does not fit the 1 MB no-cart one, which is
                // exactly the shape of "fatal on death, only without a cart".
                field_24_dbuf = ResourceManager::Alloc_New_Resource_ImplEx(
                    ResourceManager::Resource_DecompressionBuffer, 0, destLen,
                    false, ResourceManager::BlockAllocMethod::eFirstMatching,
                    true /*reclaim*/, false /*never fatal -- see below*/);
                if (!field_24_dbuf)
                {
                    return; // cannot fit this frame -> skip it, never overrun
                }
            }
        }
    }
    // ao242.17: the SECOND allocating site, hoisted out of the switch arms so
    // the rebind below covers it too. Type 0 uploads straight from the block
    // and must not be made to allocate a buffer it never reads.
    if (!bTethysScratch // 414.ao.1: a scratch frame owns no buffer
        && pFrameHeader->field_7_compression_type != CompressionType::eType_0_NoCompression)
    {
        EnsureDecompressionBuffer(); // re-tested by arms 1-3; the 4/5 arm only TESTS field_24_dbuf
    }
    // ao242.17: THE ONE WINDOW, CLOSED. Nothing above this line derefs
    // pFrameHeader after an allocation; nothing below it allocates.
    if (fhBlock0 && field_20_ppBlock && *field_20_ppBlock != fhBlock0)
    {
        pFrameHeader = reinterpret_cast<const FrameHeader*>(*field_20_ppBlock + fhOff);
        Tethys_gAnimRebind++; // 'mv' -- a block really did move under a decode
    }
#endif
    switch (pFrameHeader->field_7_compression_type)
    {
        case CompressionType::eType_0_NoCompression:
            renderer.Upload(AnimFlagsToBitDepth(field_4_flags), vram_rect, reinterpret_cast<const u8*>(&pFrameHeader->field_8_width2));
            break;

        case CompressionType::eType_1_NotUsed:
            if (EnsureDecompressionBuffer())
            {
                // TODO: Refactor structure to get pixel data/remove casts
                Decompress_Type_1_403150(
                    (u8*) &pFrameHeader[1],
                    *field_24_dbuf,
                    *(u32*) &pFrameHeader->field_8_width2,
                    2 * pFrameHeader->field_5_height * width_bpp_adjusted);
                renderer.Upload(AnimFlagsToBitDepth(field_4_flags), vram_rect, *field_24_dbuf);
            }
            break;

        case CompressionType::eType_2_ThreeToFourBytes:
            if (EnsureDecompressionBuffer())
            {
                Decompress_Type_2_403390(
                    (u8*) &pFrameHeader[1],
                    *field_24_dbuf,
                    2 * pFrameHeader->field_5_height * width_bpp_adjusted);
                renderer.Upload(AnimFlagsToBitDepth(field_4_flags), vram_rect, *field_24_dbuf);
            }
            break;

        case CompressionType::eType_3_RLE_Blocks:
            if (EnsureDecompressionBuffer())
            {
                // TODO: Refactor structure to get pixel data/remove casts
                Decompress_Type_3_4031E0(
                    (u8*) &pFrameHeader[1],
                    *field_24_dbuf,
                    *(u32*) &pFrameHeader->field_8_width2,
                    2 * pFrameHeader->field_5_height * width_bpp_adjusted);
                renderer.Upload(AnimFlagsToBitDepth(field_4_flags), vram_rect, *field_24_dbuf);
            }
            break;

        case CompressionType::eType_4_RLE:
        case CompressionType::eType_5_RLE:
#ifdef TETHYS_SATURN
            // 414.ao.1: NOTHING IN THIS ARM ALLOCATES ANY MORE. The destination
            // was settled above the ao242.17 rebind: a scratch frame needs no
            // buffer, a fallback frame got its own there -- or was refused, and
            // is skipped here instead of being re-asked AFTER the rebind, where
            // a compaction would leave pFrameHeader naming someone else's bytes.
            if (bTethysScratch || field_24_dbuf)
#else
            if (EnsureDecompressionBuffer())
#endif
            {
#ifdef TETHYS_SATURN
                // SATURN (ao240.2) THE BUFFER LIVES IN LWRAM NOW, AND THE THREE-ARM
                // A/B THAT PUT IT THERE IS RETIRED WITH ITS ANSWER.
                //
                // WHAT THE ARMS MEASURED. Same decoder, same frame, the only thing
                // differing between arms was this destination pointer: arm A the
                // Resource_DecompressionBuffer (in cart mode, the cartridge --
                // A-bus), arm B an LWRAM scratch, arm C the SAME cart bytes through
                // the UNCACHED window (0x224xxxxx). Real hardware, ao240.1,
                // 2026-08-20, 154 samples whose three coverage counts agreed inside
                // 15 %:
                //     rB/rA = 0.881  (0.853 .. 0.910)   LWRAM ~12 % faster
                //     rC/rA = 1.800  (1.667 .. 1.851)   uncached ~80 % worse
                // The second number is the interesting one and it is now in
                // ../saturn-refs/knowledge/HW_MEMORY_AND_BUS.md: the SH-2 cache is
                // WRITE-THROUGH, so the decoder's stores leave on the bus in both
                // arms -- the entire 80 % is carried by its READS, i.e. the LZSS
                // back-references re-reading the destination it just wrote. So a
                // read-modify loop still wants a cached window even when every
                // write is external, and a "we are only writing, the cache cannot
                // help" argument is wrong. (That argument was mine, at bt1142.)
                //
                // WHY THE ARMS HAD TO EXIST AT ALL. On Ymir the same experiment
                // read rB/rA = 1.00 and rC/rA = 1.18, i.e. "the two placements are
                // equivalent". That is not a null result, it is an ABSENT
                // measurement -- Ymir models the cache partially and the A-bus not
                // at all -- and it was nearly published as a refutation.
                //
                // WHY THE COVERAGE CHECK WAS LOAD-BEARING, since the next A/B will
                // want it: decompression cost per byte varies 3.2x with content, so
                // unequal arms compare different work. Two designs died on it. A
                // per-VBLANK flip (bt1138) cancelled itself at ft020 and gave 4.6:1.
                // Frame PARITY (bt1140) still gave 2.25:1, because parity ALIASES
                // WITH ANIMATION PERIOD -- an anim whose frame lasts an even number
                // of ticks decodes on the same parity forever, which is a property
                // of the content that no per-frame counter can fix. Only a PER
                // DECODE counter splits every animation evenly.
                //
                // WHAT SHIPS. LWRAM unconditionally, whenever the frame fits the
                // scratch. The fallback is the old cart buffer and it is counted
                // (fb): the scratch is 32 KiB against a measured worst R1 frame of
                // 13,104 B, and Tethys_gDbufFall read 0 on every capture it ever
                // shipped in -- but a count that is asserted rather than measured
                // is how bt999 died, so it keeps its column.
                //   Sizing, so nobody expects the frame rate to move: on hardware
                // the LZSS is ~7 ms of a frame ((dc-cp)/kw = 0.494 against cp/kw =
                // 0.115, so it is 4.3x the copy), and 12 % of that is ~0.85 ms. It
                // is free -- LWRAM had 632 KB idle -- and it is not the fps story.
                // 414.ao.1: the choice was made above (bTethysScratch), and
                // dstCap is the capacity of the buffer pDst actually names.
                u8* pDst = Tethys_gDbufScratch;
                s32 dstCap = static_cast<s32>(Tethys_gDbufScratchBytes);
                if (!bTethysScratch)
                {
                    pDst = *field_24_dbuf;
                    dstCap = field_28_dbuf_size;
                    Tethys_gDbufFall++; // 'fb': this frame decoded into its own buffer
                }
                // 427.ao.3: the source of this cel, and how many bytes it makes.
                // Both are read straight out of the frame header, so they cost
                // nothing the decoder was not already going to load.
                const u8* const pTethysSrc = reinterpret_cast<const u8*>(&pFrameHeader->field_8_width2);
                const unsigned int tethysDestLen = *reinterpret_cast<const u32*>(pTethysSrc);
                // 427.ao.5: ask the cel cache before paying for a decode, and if
                // it misses, decode INTO the cache so the next instance of this
                // cel -- this tick or three ticks from now -- finds it. See the
                // cache above for the whole argument.
                bool bTethysCelHit = false;
                // 427.ao.6: a blood cel is composed per object after this decode,
                // so it can neither be served from the cache nor enter it.
                const bool bTethysBlood = (Tethys_gBloodBlock != nullptr
                                           && field_20_ppBlock != nullptr
                                           && *field_20_ppBlock == Tethys_gBloodBlock);
                if (bTethysScratch && !bTethysBlood)
                {
                    const long celOff = TethysCelFind(pTethysSrc, tethysDestLen);
                    if (celOff >= 0)
                    {
                        pDst = Tethys_gDbufScratch + celOff;
                        dstCap = static_cast<s32>(Tethys_gDbufScratchBytes - static_cast<u32>(celOff));
                        bTethysCelHit = true;
                        Tethys_gDbufMemoHits++;
                    }
                    else
                    {
                        const long newOff = TethysCelAlloc(pTethysSrc, tethysDestLen);
                        if (newOff >= 0)
                        {
                            pDst = Tethys_gDbufScratch + newOff;
                            dstCap = static_cast<s32>(Tethys_gDbufScratchBytes - static_cast<u32>(newOff));
                        }
                        else
                        {
                            // Too big to cache: decode at offset 0 as before, and
                            // drop whatever that overwrites (nothing, unless this
                            // cel needs more than half the buffer).
                            TethysCelEvictLow(tethysDestLen);
                        }
                    }
                }
                if (!bTethysCelHit)
                {
                    // ONE rate now, not three. Kept because the next hardware slot
                    // has to see that the move actually took: r should land near
                    // the old rB (~141) and nowhere near the old rA (~161).
                    const unsigned int t0 = TETHYS_PT();
                    Decompress_Type_4_5_461770(pTethysSrc, pDst);
                    // SATURN (ao242.6) THE PARENT SPLIT. vDecode is reached from
                    // AnimateAll AND from VUpdate (Set_Animation_Data_402A40,
                    // Init_402D20), so every tick charged to [0] was charged to
                    // the animate phase whether it happened there or not -- which
                    // is why the a-subtree could never sum. [1] takes the
                    // out-of-phase half; the array already had three slots and
                    // only [0] was ever written. Both raw AND bytes are split, so
                    // row 7's r stays a true rate over its own population.
                    const u32 kPar = Tethys_gInAnimate ? 0u : 1u;
                    Tethys_gDbufRaw[kPar] += TETHYS_PT() - t0; // ao262.18: unguarded
                    Tethys_gDbufBytes[kPar] += tethysDestLen;
                }
                // SATURN 427.ao.6 -- THE BLOOD CLUSTER, COMPOSED HERE.
                //
                // Same seam as the chant glow below and for the same reason: this
                // is the only point in the frame where the cel exists as writable
                // indices. The seed is the OWNING OBJECT mixed with the current
                // frame, which is what makes the layout differ between the three
                // Blood objects a meat-saw kill builds AND between ticks, instead
                // of being one arrangement baked into the disc.
                if (bTethysBlood)
                {
                    // TWO SEEDS, NOT ONE, and the split is what frees the
                    // anchor droplet: the object's address alone is constant for
                    // the object's whole life, so the compositor can draw a
                    // stable-but-not-cornered anchor from it, while the frame
                    // term keeps the other three moving every tick.
                    Tethys_BloodScatter(pDst,
                                        pFrameHeader->field_4_width,
                                        pFrameHeader->field_5_height,
                                        dstCap,
                                        static_cast<unsigned int>(
                                            reinterpret_cast<unsigned long>(field_94_pGameObj)),
                                        static_cast<unsigned int>(field_92_current_frame) * 2654435761u);
                }
                // SATURN (387.ao.1) ROUTE 3 -- THE CHANT GLOW, composited
                // into the cel between the decompression and the upload.
                //
                // This is the ONLY place in the frame where Abe's chant cel
                // exists as writable indices: after this line it is VDP1
                // character data and the orb, being a second sprite, can only
                // REPLACE it (one framebuffer word per pixel, no additive
                // sprite-over-sprite on this hardware at all).
                //
                // The guard is one load of a global and a branch. It is not
                // hoisted out of the arm because Tethys_gChantGlowOn is only
                // ever non-zero on the GameSpeak menu, so the 23 call sites of
                // the whole rest of the game take exactly that and stop. The
                // arm is the right one: all 24 cels of MenuAbeSpeak_Chant are
                // compression type 5, measured on the shipped pack -- and if
                // one ever were not, gl would read 0 while armed rather than
                // the glow quietly half-working.
                if (Tethys_gChantGlowOn)
                {
                    // 414.ao.1: dstCap, NOT field_28_dbuf_size. The scratch is
                    // chosen on the FRAME's length now, so a large declared box
                    // can sit on a smaller scratch -- the old "field_28 always
                    // fits inside it" invariant is gone, and the clamp inside
                    // Tethys_ChantGlowComposite must see the real capacity.
                    Tethys_ChantGlowComposite(this, pDst,
                                              pFrameHeader->field_4_width,
                                              pFrameHeader->field_5_height,
                                              dstCap);
                    // 427.ao.3: pDst is no longer the pristine decode, so the
                    // cache above must not claim it is. Only matters on the
                    // GameSpeak menu, which is the only place the glow is armed.
                    // 427.ao.5: this now drops every entry, not one -- cheap, and
                    // the menu is the one screen where that costs nothing.
                    if (bTethysScratch)
                    {
                        Tethys_DbufScratchForget();
                    }
                }
                renderer.Upload(AnimFlagsToBitDepth(field_4_flags), vram_rect, pDst);
#else
                // TODO: Refactor structure to get pixel data/remove casts
                Decompress_Type_4_5_461770(reinterpret_cast<const u8*>(&pFrameHeader->field_8_width2), *field_24_dbuf);
                renderer.Upload(AnimFlagsToBitDepth(field_4_flags), vram_rect, *field_24_dbuf);
#endif
            }
            break;

        default:
#ifdef TETHYS_SATURN
            // FIREWALL backstop (bt863): a block that passed the VDecode range
            // check but still yields a garbage compression_type (an in-region but
            // clobbered/mis-offset frame). SKIP the upload -- draw stale, never
            // crash. Counted with the out-of-range skips (Tethys_gAnimBadBlock).
            Tethys_gAnimBadBlock++;
            break;
#else
            LOG_ERROR("Unknown compression type " << static_cast<s32>(pFrameHeader->field_7_compression_type));
            ALIVE_FATAL("Unknown compression type");
            break;
#endif
    }
}

void Animation::VDecode_403550()
{
    if (!field_20_ppBlock || !*field_20_ppBlock)
    {
        return;
    }
#ifdef TETHYS_SATURN
    // FIREWALL (bt863): a garbage block pointer (use-after-free / clobbered handle)
    // would otherwise reach the callback dispatch (wild jump) and UploadTexture
    // (CMP fatal). Skip the decode and record it instead of crashing.
    if (!Tethys_BlockPtrSane(*field_20_ppBlock))
    {
        Tethys_gAnimBadBlock++; // firewall skip count (an/ap detail dropped bt867 to fund the overrun fix)
        return;
    }
    // 445.ao.1: the prefetch walk's type test. `this` is an Animation here by
    // construction -- AnimationUnknown's vDecode is empty and never comes here.
    if (!sTethysAnimVptr)
    {
        sTethysAnimVptr = *reinterpret_cast<const void* const*>(this);
    }
#endif

    AnimationHeader* pAnimationHeader = reinterpret_cast<AnimationHeader*>(&(*field_20_ppBlock)[field_18_frame_table_offset]);
    if (pAnimationHeader->field_2_num_frames == 1 && field_4_flags.Get(AnimFlags::eBit12_ForwardLoopCompleted))
    {
        return;
    }

    if (field_4_flags.Get(AnimFlags::eBit19_LoopBackwards))
    {
        // Loop backwards
        const s16 prevFrameNum = --field_92_current_frame;
        field_E_frame_change_counter = static_cast<s16>(field_10_frame_delay);

        if (prevFrameNum < pAnimationHeader->field_4_loop_start_frame)
        {
            if (field_4_flags.Get(AnimFlags::eBit8_Loop))
            {
                // Loop to last frame
                field_92_current_frame = pAnimationHeader->field_2_num_frames - 1;
            }
            else
            {
                // Stay on current frame
                field_E_frame_change_counter = 0;
                field_92_current_frame = prevFrameNum + 1;
            }
        }

        // Is first (last since running backwards) frame?
        if (field_92_current_frame == 0)
        {
            field_4_flags.Set(AnimFlags::eBit18_IsLastFrame);
        }
        else
        {
            field_4_flags.Clear(AnimFlags::eBit18_IsLastFrame);
        }
    }
    else
    {
        // Loop forwards
        const s16 nextFrameNum = ++field_92_current_frame;
        field_E_frame_change_counter = static_cast<s16>(field_10_frame_delay);

        // Animation reached end point
        if (nextFrameNum >= pAnimationHeader->field_2_num_frames)
        {
            if (field_4_flags.Get(AnimFlags::eBit8_Loop))
            {
                // Loop back to loop start frame
                field_92_current_frame = pAnimationHeader->field_4_loop_start_frame;
            }
            else
            {
                // Stay on current frame
                field_92_current_frame = nextFrameNum - 1;
                field_E_frame_change_counter = 0;
            }

            field_4_flags.Set(AnimFlags::eBit12_ForwardLoopCompleted);
        }

        // Is last frame ?
        if (field_92_current_frame == pAnimationHeader->field_2_num_frames - 1)
        {
            field_4_flags.Set(AnimFlags::eBit18_IsLastFrame);
        }
        else
        {
            field_4_flags.Clear(AnimFlags::eBit18_IsLastFrame);
        }
    }

    if (field_4_flags.Get(AnimFlags::eBit11_bToggle_Bit10))
    {
        field_4_flags.Toggle(AnimFlags::eBit10_alternating_flag);
    }

    const FrameInfoHeader* pFrameInfoHeader = Get_FrameHeader_403A00(-1); // -1 = use current frame
    if (pFrameInfoHeader->field_6_count > 0)
    {
        if (field_1C_fn_ptr_array)
        {
            FrameInfoHeader* pFrameHeaderCopy = this->Get_FrameHeader_403A00(-1);

            // This data can be an array of u32's + other data up to field_6_count
            // which appears AFTER the usual data.

            // TODO: Should be typed to s16* ??
            const u32* pCallBackData = reinterpret_cast<const u32*>(&pFrameHeaderCopy->field_8_data.points[3]);
            for (s32 i = 0; i < pFrameHeaderCopy->field_6_count; i++)
            {
                const auto pFnCallBack = field_1C_fn_ptr_array[*pCallBackData];
                if (!pFnCallBack)
                {
                    break;
                }
                pCallBackData++; // Skip the array index
                // Pass the data pointer into the call back which will then read and skip any extra data
                pCallBackData += *pFnCallBack(field_94_pGameObj, (s16*) pCallBackData);
            }
        }
    }

    const FrameHeader* pFrameHeader = reinterpret_cast<const FrameHeader*>(&(*field_20_ppBlock)[pFrameInfoHeader->field_0_frame_header_offset]);

    // No VRAM allocation
    if (field_84_vram_rect.w <= 0)
    {
        return;
    }

    s16 width_bpp_adjusted = 0;
    if (field_4_flags.Get(AnimFlags::eBit13_Is8Bit))
    {
        // 8 bit, divided by half
        width_bpp_adjusted = ((pFrameHeader->field_4_width + 3) / 2) & ~1;
    }
    else if (field_4_flags.Get(AnimFlags::eBit14_Is16Bit))
    {
        // 16 bit, only multiple of 2 rounding
        width_bpp_adjusted = (pFrameHeader->field_4_width + 1) & ~1;
    }
    else
    {
        // 4 bit divide by quarter
        width_bpp_adjusted = ((pFrameHeader->field_4_width + 7) / 4) & ~1;
    }

    PSX_RECT vram_rect = {
        field_84_vram_rect.x,
        field_84_vram_rect.y,
        width_bpp_adjusted,
        pFrameHeader->field_5_height,
    };

    // Clamp width
    if (vram_rect.w > field_84_vram_rect.w)
    {
        vram_rect.w = field_84_vram_rect.w;
    }

    // Clamp height
    if (pFrameHeader->field_5_height > field_84_vram_rect.h)
    {
        vram_rect.h = field_84_vram_rect.h;
    }

    UploadTexture(pFrameHeader, vram_rect, width_bpp_adjusted);
}

void Animation::vRender(s32 xpos, s32 ypos, PrimHeader** ppOt, s16 width, s16 height)
{
    VRender_403AE0(xpos, ypos, ppOt, width, height);
}

void Animation::VRender_403AE0(s32 xpos, s32 ypos, PrimHeader** ppOt, s16 width, s16 height)
{
    if (field_4_flags.Get(AnimFlags::eBit3_Render))
    {
        u8** ppBlock = field_20_ppBlock;
        if (ppBlock)
        {
            const u8* pBlock = *ppBlock;
            const FrameInfoHeader* pFrameInfoHeader = Get_FrameHeader_403A00(-1);
            const FrameHeader* pFrameHeader = (const FrameHeader*) &pBlock[pFrameInfoHeader->field_0_frame_header_offset];

            FP frame_width_fixed = {};
            FP frame_height_fixed = {};
            if (width)
            {
                frame_width_fixed = FP_FromInteger(width);
                frame_height_fixed = FP_FromInteger(height);
            }
            else
            {
                frame_width_fixed = FP_FromInteger(PCToPsxX(pFrameHeader->field_4_width, 20));
                frame_height_fixed = FP_FromInteger(pFrameHeader->field_5_height);
            }

            FP xOffSet_fixed = {};
            FP yOffset_fixed = {};
            if (field_4_flags.Get(AnimFlags::eBit20_use_xy_offset))
            {
                xOffSet_fixed = FP_FromInteger(0);
                yOffset_fixed = FP_FromInteger(0);
            }
            else
            {
                xOffSet_fixed = FP_FromInteger(pFrameInfoHeader->field_8_data.offsetAndRect.mOffset.x);
                yOffset_fixed = FP_FromInteger(pFrameInfoHeader->field_8_data.offsetAndRect.mOffset.y);
            }

            TPageMode textureMode = {};
            if (field_4_flags.Get(AnimFlags::eBit13_Is8Bit))
            {
                textureMode = TPageMode::e8Bit_1;
            }
            else if (field_4_flags.Get(AnimFlags::eBit14_Is16Bit))
            {
                textureMode = TPageMode::e16Bit_2;
            }
            else
            {
                textureMode = TPageMode::e4Bit_0;
            }

            s16 tPageY = 0;
            if (field_4_flags.Get(AnimFlags::eBit10_alternating_flag) || field_84_vram_rect.y >= 256)
            {
                tPageY = 256;
            }
            else
            {
                tPageY = 0;
            }

            Poly_FT4* pPoly = &field_2C_ot_data[gPsxDisplay_504C78.field_A_buffer_index];
            PolyFT4_Init(pPoly);
            Poly_Set_SemiTrans_498A40(&pPoly->mBase.header, field_4_flags.Get(AnimFlags::eBit15_bSemiTrans));
            Poly_Set_Blending_498A00(&pPoly->mBase.header, field_4_flags.Get(AnimFlags::eBit16_bBlending));

            SetRGB0(pPoly, field_8_r, field_9_g, field_A_b);
            SetTPage(pPoly, static_cast<s16>(PSX_getTPage_4965D0(textureMode, field_B_render_mode, field_84_vram_rect.x, tPageY)));
            SetClut(pPoly, static_cast<s16>(PSX_getClut_496840(field_8C_pal_vram_xy.field_0_x, field_8C_pal_vram_xy.field_2_y)));

            u8 u1 = field_84_vram_rect.x & 63;
            if (textureMode == TPageMode::e8Bit_1)
            {
                u1 *= 2;
            }
            else if (textureMode == TPageMode::e4Bit_0)
            {
                u1 *= 4;
            }
            else
            {
                // 16 bit
            }

            const u8 v0 = static_cast<u8>(field_84_vram_rect.y);
            const u8 u0 = pFrameHeader->field_4_width + u1 - 1;
            const u8 v1 = pFrameHeader->field_5_height + v0 - 1;

            if (field_14_scale != FP_FromInteger(1))
            {
                // Apply scale to x/y pos
                frame_height_fixed = (frame_height_fixed * field_14_scale);
                frame_width_fixed = (frame_width_fixed * field_14_scale);

                // Apply scale to x/y offset
                xOffSet_fixed = (xOffSet_fixed * field_14_scale);
                yOffset_fixed = (yOffset_fixed * field_14_scale) - FP_FromInteger(1);
            }

            s32 polyXPos;
            if (field_4_flags.Get(AnimFlags::eBit5_FlipX))
            {
                SetUV0(pPoly, u0, v0);
                SetUV1(pPoly, u1, v0);
                SetUV2(pPoly, u0, v1);
                SetUV3(pPoly, u1, v1);

                polyXPos = xpos - FP_GetExponent(xOffSet_fixed + frame_width_fixed + FP_FromDouble(0.499));
            }
            else
            {
                SetUV0(pPoly, u1, v0);
                SetUV1(pPoly, u0, v0);
                SetUV2(pPoly, u1, v1);
                SetUV3(pPoly, u0, v1);

                polyXPos = xpos + FP_GetExponent(xOffSet_fixed + FP_FromDouble(0.499));
            }

            const s16 polyYPos = static_cast<s16>(ypos + FP_GetExponent((yOffset_fixed + FP_FromDouble(0.499))));
            const s16 xConverted = static_cast<s16>(PsxToPCX(polyXPos));
            const s16 width_adjusted = FP_GetExponent(PsxToPCX(frame_width_fixed) - FP_FromDouble(0.501)) + xConverted;
            const s16 height_adjusted = FP_GetExponent(frame_height_fixed - FP_FromDouble(0.501)) + polyYPos;

            SetXY0(pPoly, xConverted, polyYPos);
            SetXY1(pPoly, width_adjusted, polyYPos);
            SetXY2(pPoly, xConverted, height_adjusted);
            SetXY3(pPoly, width_adjusted, height_adjusted);

            SetPrimExtraPointerHack(pPoly, nullptr);
            OrderingTable_Add_498A80(OtLayer(ppOt, field_C_layer), &pPoly->mBase.header);
        }
    }
}

void Animation::vCleanUp()
{
    VCleanUp_403F40();
}

void Animation::VCleanUp_403F40()
{
    if (field_4_flags.Get(AnimFlags::eBit17_bFreeResource))
    {
        ResourceManager::FreeResource_455550(field_20_ppBlock);
#ifdef TETHYS_SATURN
        // SATURN ROOT FIX (bt865): idempotency, mirroring the vram_rect.w=0 and
        // pal_depth=0 guards below (added when the dtor was changed to ALWAYS
        // vCleanUp). This free was left non-idempotent: on a persistent/pooled
        // Animation (eSurviveDeathReset objects like Abe, alive across screen
        // walks) a SECOND vCleanUp re-frees field_20_ppBlock. By then the heap
        // node may have been recycled to a NEW resource, so the stale handle
        // DECREMENTS THE NEW OCCUPANT -> premature free of a still-live block ->
        // the next alloc coalesces + overruns its neighbour's Header (observed:
        // heap corruption "walking as Abe", Mine_Flash stomp, sprites vanish).
        // Clear the ownership flag + null the handle so a repeat vCleanUp is a
        // no-op, exactly like the two frees that follow.
        field_4_flags.Clear(AnimFlags::eBit17_bFreeResource);
        field_20_ppBlock = nullptr;
#endif
    }

    gObjList_animations_505564->Remove_Item(this);


    // inlined Animation_Pal_Free ?
    if (field_84_vram_rect.w > 0)
    {
        Vram_free_450CE0({field_84_vram_rect.x, field_84_vram_rect.y}, {field_84_vram_rect.w, field_84_vram_rect.h});
        field_84_vram_rect.w = 0; // SATURN: idempotent -- a second vCleanUp must not double-free
    }

    if (field_90_pal_depth > 0)
    {
        IRenderer::GetRenderer()->PalFree(IRenderer::PalRecord{field_8C_pal_vram_xy.field_0_x, field_8C_pal_vram_xy.field_2_y, field_90_pal_depth});
        field_90_pal_depth = 0; // SATURN: idempotent -- the dtor may vCleanUp again
    }

    ResourceManager::FreeResource_455550(field_24_dbuf);
#ifdef TETHYS_SATURN
    // SATURN (bt958): finish bt865 on the TWIN handle. field_24_dbuf is the same
    // kind of thing as field_20_ppBlock -- a slot in the 375-node pool, not a
    // block address -- so after the free it is still non-null, still 4-aligned,
    // still in RAM, and EnsureDecompressionBuffer below tests ONLY `!field_24_dbuf`.
    // The stale slot therefore gets reused, and Decompress_Type_4_5 writes
    // field_28_dbuf_size bytes THROUGH it into whichever live resource now owns
    // that node. That stomp is invisible to Tethys_HeapCheck (it validates the
    // header stride, not payloads) and leaves exactly the field-death signature:
    // block base sane, frame table garbage.
    // NOTE: field_28_dbuf_size is deliberately NOT cleared. Keeping it lets a
    // later EnsureDecompressionBuffer allocate a correctly-sized fresh buffer
    // (including a bt870-grown size); zeroing it would ask for 0 bytes.
    field_24_dbuf = nullptr;
#endif
}

bool Animation::EnsureDecompressionBuffer()
{
    if (!field_24_dbuf)
    {
        // SATURN (ao262.2): NON-FATAL. This function's return value is a
        // bool that every one of the five switch arms tests -- and it could
        // never be false, because the allocator fataled first. Now a starved
        // heap drops the decode instead of the run.
        field_24_dbuf = ResourceManager::Alloc_New_Resource_ImplEx(
                    ResourceManager::Resource_DecompressionBuffer, 0, field_28_dbuf_size,
                    false, ResourceManager::BlockAllocMethod::eFirstMatching,
                    true /*reclaim*/, false /*never fatal -- see below*/);
    }
    return field_24_dbuf != nullptr;
}

// SATURN (bt1128): two numbers, both free.
//   gAnWalk   -- the loop's EXIT INDEX is the animation count, so it costs one
//                add PER CALL and nothing per iteration. The body is unchanged.
//                (bt1055's rule: never instrument a hot loop per iteration or
//                the instrument is what you measure.)
//   gAnDecode -- vDecode() calls THIS FUNCTION made. One meaning: the decodes
//                at Set_Animation_Data_402A40 and Init_402D20 run inside
//                VUpdate and belong to `u`; conflating them makes it unreadable.
// The one caller is Game.cpp, itself guarded by sNumCamSwappers_507668 <= 0, so
// per-call == per-tick EXCEPT during a camera swap, when neither advances and
// the tick reads n000. That is a reading, not a fault -- note it and move on.
void CC AnimationBase::AnimateAll_4034F0(DynamicArrayT<AnimationBase>* pAnimList)
{
    s32 i = 0;
    for (; i < pAnimList->Size(); i++)
    {
        auto pAnim = pAnimList->ItemAt(i);
        if (!pAnim)
        {
            break;
        }

        if (pAnim->field_4_flags.Get(AnimFlags::eBit2_Animate))
        {
            if (pAnim->field_E_frame_change_counter > 0)
            {
                pAnim->field_E_frame_change_counter--;
                if (pAnim->field_E_frame_change_counter == 0)
                {
                    Tethys_gAnDecode++; // SATURN: bt1128 census
                    {
                        const unsigned int tDc0 = TETHYS_PT(); // SATURN bt1135
                        pAnim->vDecode();
                        Tethys_gDcRaw += TETHYS_PT() - tDc0; // ao262.18: unguarded
                    }
                }
            }
        }
    }
    Tethys_gAnWalk += static_cast<unsigned int>(i); // SATURN: bt1128, exit index
}

#ifdef TETHYS_SATURN
// SATURN: bt982 -- COMPILED frame-table offset -> ACTUAL offset.
//
// The offline converter compacts Anim chunks: the Saturn frames are half-size
// after the 2x downscale, so leaving each one at its PSX offset wasted 38.7%
// of every payload (952,656 B measured over R1.LVL) -- dead weight the
// ResourceManager pays for twice, in the resident block AND in the contiguous
// staging allocation. That padding is what wedged the no-cart configuration on
// the R1P15 mine screen (hardware "LWRAM wedge" fatal, bt980). Compaction
// repacks the payload and slides the frame-table region down as one block;
// every other cross-reference is rewritten offline, but the table offsets
// baked into kAnimRecords/kBgAnimRecords are compiled into THIS binary, so
// they are translated here, at the only two doors into an animation.
//
// The payload carries its own fixup record at +8: 'TSAT', compiled table base,
// actual table base (all u32 BE = native SH-2 loads). No record -> no
// translation, so uncompacted chunks are untouched.
//
// IDEMPOTENT BY CONSTRUCTION, and it has to be: Abe.cpp:4523 and Elum.cpp:2104
// feed field_18_frame_table_offset -- an ALREADY translated value -- straight
// back into Set_Animation_Data_402A40. The converter only compacts when the
// whole new payload ends at or below the compiled table base, so a translated
// offset can never satisfy the `>= oldBase` test and passes through unchanged.
// Reference implementation + the guard: tools/converter/anim.py
// (fixup_table_offset / _compact_payload).
// SATURN (ao262.11): payload bytes of an Animation chunk (ResourceManager.cpp,
// where the Header layout lives), and the count of frame-table offsets refused
// for being outside their block. `fw` on the MN row -- cumulative since boot,
// like every other latch, because one rejection anywhere is the whole finding.
extern "C" u32 Tethys_AnimBlockBytes(u8** ppRes);
extern "C" u32 Tethys_gAnimOffRej = 0;

static s32 Tethys_FixupFrameTable(const u8* pBlock, s32 off)
{
    // A misaligned or null block is an SH-2 address error waiting to happen;
    // bail to the untranslated offset and let the bt955 firewall handle it.
    if (!pBlock || (reinterpret_cast<u32>(pBlock) & 3u) || off < 0)
    {
        return off;
    }
    const u32* pFixup = reinterpret_cast<const u32*>(pBlock + 8);
    if (pFixup[0] != 0x54534154u) // 'TSAT'
    {
        return off;
    }
    const u32 oldBase = pFixup[1];
    const u32 newBase = pFixup[2];
    if (static_cast<u32>(off) >= oldBase && oldBase >= newBase)
    {
        return off - static_cast<s32>(oldBase - newBase);
    }
    return off;
}

// SATURN (388.ao.1): the SAME translation, for code outside this file that
// needs to recognise an animation by its COMPILED frame-table offset.
//
// This exists because 387.ao.1 got it wrong. field_18_frame_table_offset is
// written by Set_Animation_Data_402A40 AFTER the fixup above, so it holds the
// TRANSLATED offset (ABESPK5's chant table: 88,552, not the compiled
// 2,115,472; the chant orb: 2,992, not 7,152) -- and src/chant_glow.cxx
// compared it against the compiled constant, which can never match. Every
// gauge on overlay row 6 read zero as a result.
//
// Exported rather than duplicated on purpose: a second copy of this arithmetic
// is precisely how the two sides drift apart again, and the caller must use
// the block's OWN fixup record because oldBase/newBase differ per record.
extern "C" s32 Tethys_TranslateFrameTable(u8** ppBlock, s32 compiledOff)
{
    if (!ppBlock || !*ppBlock)
    {
        return compiledOff;
    }
    return Tethys_FixupFrameTable(*ppBlock, compiledOff);
}
#endif

s16 Animation::Set_Animation_Data_402A40(s32 frameTableOffset, u8** pAnimRes)
{
    FrameTableOffsetExists(frameTableOffset, false);
    if (pAnimRes)
    {
        field_20_ppBlock = pAnimRes;
    }

    if (!field_20_ppBlock)
    {
        return 0;
    }

#ifdef TETHYS_SATURN
    frameTableOffset = Tethys_FixupFrameTable(*field_20_ppBlock, frameTableOffset);

    // SATURN (ao262.11) A FRAME TABLE THAT IS NOT IN THIS BLOCK.
    //
    // Read the two branches above together: a NULL pAnimRes does not mean "no
    // animation", it means "keep the block you already have" -- 181 callers use
    // it that way to move within one .BAN. So when a caller passes a resource
    // handle that came back null because the chunk is GONE, this function keeps
    // the PREVIOUS block and applies the NEW block's frame-table offset to it.
    // That is not a missing sprite; it is a read tens of KB past the end of a
    // heap chunk, whose result is then walked as a frame table. Silent, and it
    // lands somewhere different every run.
    //
    // THE ENGINE SHIPS THAT HAZARD ALREADY, which is why this stays after the
    // ao262.12 withdrawal of the change that first exposed it.
    // Abe::Free_Resources_422870 exists because Midi.cpp:1115 frees res[0]
    // when a VAB will not fit, and nothing reloads it -- Abe.cpp:1768/3272/3864
    // only take CONTROL back, so Abe keeps playing with res[0] null and every
    // motion in the 15-63 band asks for the block that is gone. That path is
    // rare on a roomy heap and NOT rare on this one: it fires exactly when
    // memory is short, which is when a wild read is least likely to land
    // somewhere harmless.
    //
    // The bound is the block's own size, so it cannot reject a legitimate
    // in-block offset, and Tethys_AnimBlockBytes returns 0 -- pass through
    // unchanged -- for any handle that is not a live Animation chunk. Refusing
    // costs the object one animation change: it keeps playing what it had.
    {
        const u32 blockBytes = Tethys_AnimBlockBytes(field_20_ppBlock);
        if (blockBytes != 0
            && static_cast<u32>(frameTableOffset) + sizeof(AnimationHeader) > blockBytes)
        {
            Tethys_gAnimOffRej++;
            return 0;
        }
    }
#endif
    field_18_frame_table_offset = frameTableOffset;

    AnimationHeader* pAnimationHeader = reinterpret_cast<AnimationHeader*>(&(*field_20_ppBlock)[field_18_frame_table_offset]);
    field_10_frame_delay = pAnimationHeader->field_0_fps;

    field_4_flags.Clear(AnimFlags::eBit12_ForwardLoopCompleted);
    field_4_flags.Clear(AnimFlags::eBit18_IsLastFrame);
    field_4_flags.Clear(AnimFlags::eBit19_LoopBackwards);
    field_4_flags.Clear(AnimFlags::eBit8_Loop);

    if (pAnimationHeader->field_6_flags & AnimationHeader::eLoopFlag)
    {
        field_4_flags.Set(AnimFlags::eBit8_Loop);
    }

    field_E_frame_change_counter = 1;
    field_92_current_frame = -1;

    vDecode();

    // Reset to start frame
    field_E_frame_change_counter = 1;
    field_92_current_frame = -1;

    return 1;
}

void Animation::SetFrame_402AC0(s16 newFrame)
{
    if (field_20_ppBlock)
    {
        if (newFrame == -1)
        {
            newFrame = 0;
        }

        AnimationHeader* pHead = reinterpret_cast<AnimationHeader*>(*field_20_ppBlock + field_18_frame_table_offset); // TODO: Make getting offset to animation header cleaner

        if (newFrame > pHead->field_2_num_frames)
        {
            newFrame = pHead->field_2_num_frames;
        }

        field_E_frame_change_counter = 1;
        field_92_current_frame = newFrame - 1;
    }
}

s16 Animation::Init_402D20(s32 frameTableOffset, DynamicArray* /*animList*/, BaseGameObject* pGameObj, u16 maxW, u16 maxH, u8** ppAnimData, u8 bAllocateVRam, s32 b_StartingAlternationState, s8 bEnable_flag10_alternating)
{
    FrameTableOffsetExists(frameTableOffset, false, maxW, maxH);
    field_4_flags.Raw().all = 0; // TODO extra - init to 0's first - this may be wrong if any bits are explicitly set before this is called

    field_18_frame_table_offset = frameTableOffset;
    field_20_ppBlock = ppAnimData;
    field_1C_fn_ptr_array = nullptr;
    field_24_dbuf = nullptr;

    if (!ppAnimData)
    {
        LOG_WARNING("Animation init failed because the resource wasn't loaded!");
        return 0;
    }

#ifdef TETHYS_SATURN
    // SATURN: bt982 -- see Tethys_FixupFrameTable above. Applied after the
    // null check because it needs the block, and re-stored because field_18
    // was written from the compiled value a few lines up.
    frameTableOffset = Tethys_FixupFrameTable(*ppAnimData, frameTableOffset);
    field_18_frame_table_offset = frameTableOffset;
#endif

    field_94_pGameObj = pGameObj;

    AnimationHeader* pHeader = reinterpret_cast<AnimationHeader*>(&(*ppAnimData)[frameTableOffset]);

    field_10_frame_delay = pHeader->field_0_fps;
    field_E_frame_change_counter = 1;
    field_92_current_frame = -1;
    field_B_render_mode = TPageAbr::eBlend_0;
    field_8_r = 0;
    field_9_g = 0;
    field_A_b = 0;
    field_14_scale = FP_FromInteger(1);

    FrameInfoHeader* pFrameInfoHeader = Get_FrameHeader_403A00(0);
    u8* pAnimData = *ppAnimData;

    const FrameHeader* pFrameHeader = reinterpret_cast<const FrameHeader*>(&(*field_20_ppBlock)[pFrameInfoHeader->field_0_frame_header_offset]);

    u8* pClut = &pAnimData[pFrameHeader->field_0_clut_offset];

    field_4_flags.Clear(AnimFlags::eBit1);
    field_4_flags.Clear(AnimFlags::eBit5_FlipX);
    field_4_flags.Clear(AnimFlags::eBit6_FlipY);
    field_4_flags.Clear(AnimFlags::eBit7_SwapXY);
    field_4_flags.Set(AnimFlags::eBit2_Animate);
    field_4_flags.Set(AnimFlags::eBit3_Render);

    field_4_flags.Set(AnimFlags::eBit8_Loop, pHeader->field_6_flags & AnimationHeader::eLoopFlag);

    field_4_flags.Set(AnimFlags::eBit10_alternating_flag, bEnable_flag10_alternating & 1);
    field_4_flags.Set(AnimFlags::eBit11_bToggle_Bit10, b_StartingAlternationState & 1);

    field_4_flags.Clear(AnimFlags::eBit14_Is16Bit);
    field_4_flags.Clear(AnimFlags::eBit13_Is8Bit);
    field_4_flags.Clear(AnimFlags::eBit15_bSemiTrans);

    field_4_flags.Set(AnimFlags::eBit16_bBlending);
    field_4_flags.Set(AnimFlags::eBit17_bFreeResource);

    if (bAllocateVRam)
    {
        field_84_vram_rect.w = 0;
    }

    field_90_pal_depth = 0;

    s32 vram_width = 0;
    s16 pal_depth = 0;
    if (pFrameHeader->field_6_colour_depth == 4)
    {
        vram_width = (maxW % 2) + (maxW / 2);
        pal_depth = 16;
    }
    else if (pFrameHeader->field_6_colour_depth == 8)
    {
        vram_width = maxW;

        if (*(u16*) pClut == 64) // CLUT entry count/len
        {
            pal_depth = 64;
        }
        else
        {
            pal_depth = 256;
        }

        field_4_flags.Set(AnimFlags::eBit13_Is8Bit);
    }
    else if (pFrameHeader->field_6_colour_depth == 16)
    {
        vram_width = maxW * 2;
        field_4_flags.Set(AnimFlags::eBit14_Is16Bit);
    }
    else
    {
        return 0;
    }

    s32 bVramAllocOK = 1;
    if (bAllocateVRam)
    {
        bVramAllocOK = vram_alloc_450B20(maxW, maxH, pFrameHeader->field_6_colour_depth, &field_84_vram_rect);
#ifdef TETHYS_SATURN
        // SATURN (ao262.10): THE FAILURE MODE NO GAUGE COULD SEE.
        //
        // A failed Init_402D20 does not merely lose a frame -- it returns 0, and
        // BaseAnimatedWithPhysicsGameObject.cpp:94-109 then sets eListAddFailed
        // and eDead WITHOUT ever pushing the object onto gObjList_drawables. The
        // object is reaped a tick later. That is the tester's "a Mudokon is
        // missing": no crash, no message, a character simply absent, and not one
        // of the four Mudokon factories checks the constructor's result.
        //
        // Of the ways Init can fail, the resource-heap one now bumps `rn` and
        // names itself on the SN row. THESE TWO DID NOT COUNT ANYTHING:
        // Vram_alloc_4956C0 returns 0 with no counter, and PalAlloc only counts
        // successes. So a VRAM or CLUT exhaustion removed characters completely
        // invisibly -- and it produces a symptom IDENTICAL to the heap case, so
        // reading SN alone would have convicted the wrong subsystem.
        // `vf`/`pf` on the AF row are the discriminator: SN names the heap,
        // these two name the VRAM side, and exactly one of the three should move.
        if (!bVramAllocOK)
        {
            Tethys_gVramFail++;
        }
#endif
    }

    bool bPalAllocOK = true;
    if (pal_depth > 0 && bVramAllocOK)
    {
        IRenderer::PalRecord rec;
        rec.depth = pal_depth;
        bPalAllocOK = IRenderer::GetRenderer()->PalAlloc(rec);
#ifdef TETHYS_SATURN
        if (!bPalAllocOK)
        {
            Tethys_gPalFail++; // ao262.10: see the note on the vram leg above
        }
#endif

        field_8C_pal_vram_xy.field_0_x = rec.x;
        field_8C_pal_vram_xy.field_2_y = rec.y;
        // SATURN: on a FAILED PalAlloc the renderer leaves rec at {0,0}; storing
        // a non-zero depth here would make a later vCleanUp PalFree a (0,0) rect
        // it never owned -> Pal_free_483390 does sPal_table_5C9164[0 - 240] ^=
        // ... (an out-of-bounds write that corrupts the AE palette-allocation
        // model -> wrong CRAM coords -> the on-screen colour/debug corruption).
        // Only record a palette home when the alloc actually succeeded.
        field_90_pal_depth = bPalAllocOK ? rec.depth : 0;

        if (bVramAllocOK && bPalAllocOK)
        {
            IRenderer::GetRenderer()->PalSetData(rec, pClut + 4); // +4 Skip len, load pal
        }
    }

#ifdef TETHYS_SATURN
    // SATURN (bt1044): GIVE BACK WHAT THIS CALL TOOK BEFORE BAILING OUT.
    //
    // Three of Init's failure exits below return 0 AFTER vram_alloc (and, on
    // two of them, PalAlloc) already succeeded, and they release neither. On
    // PSX that is a slow bleed nobody notices; here the VRAM model is the
    // scarce resource whose OCCUPANCY drives allocator cost superlinearly, so
    // a leaked rect is not just lost space, it makes every later placement
    // slower -- the exact quantity bt1041/bt1044 exist to cut.
    //
    // The caller cannot clean up for us. Gibs is the proven case: on a failed
    // part it does `field_5C4_parts_used_count = i` (Gibs.cpp:141/:161), so its
    // dtor frees parts [0, i) and part i -- the one that got a rect and then
    // failed -- is never touched again. Init took it, Init returns it.
    //
    // Ownership is tracked with locals, never by inspecting the fields: an
    // Animation may be re-Init'd, so a non-zero field_84_vram_rect.w can be a
    // PREVIOUS owner's rect and freeing that would hand the model a live
    // allocation. Only what THIS call allocated is released. Both clears mirror
    // vCleanUp's idempotency guards, so a later vCleanUp is a no-op.
    const bool bOwnsVram = (bAllocateVRam != 0) && (bVramAllocOK != 0);
    const bool bOwnsPal = (pal_depth > 0) && (bVramAllocOK != 0) && bPalAllocOK;
    auto tethysReleaseSpoils = [&]() {
        if (bOwnsVram && field_84_vram_rect.w > 0)
        {
            Vram_free_450CE0({field_84_vram_rect.x, field_84_vram_rect.y}, {field_84_vram_rect.w, field_84_vram_rect.h});
            field_84_vram_rect.w = 0;
        }
        if (bOwnsPal && field_90_pal_depth > 0)
        {
            IRenderer::GetRenderer()->PalFree(IRenderer::PalRecord{field_8C_pal_vram_xy.field_0_x, field_8C_pal_vram_xy.field_2_y, field_90_pal_depth});
            field_90_pal_depth = 0;
        }
    };
#endif

    const bool bOk = bVramAllocOK && bPalAllocOK;
    if (!bOk)
    {
        LOG_WARNING("Animation init failed because the vram or pal alloc failed!");
#ifdef TETHYS_SATURN
        tethysReleaseSpoils(); // SATURN (bt1044): PalAlloc failed AFTER vram_alloc took a rect
#endif
        return 0;
    }

    field_28_dbuf_size = maxH * (vram_width + 3);

    bool bAllocDbuf = pFrameHeader->field_7_compression_type != CompressionType::eType_0_NoCompression;
#ifdef TETHYS_SATURN
    // 414.ao.1: A TYPE 4/5 ANIMATION NO LONGER RESERVES A DECODE BUFFER HERE.
    // This ask is what took the Mudokon out of R1P15C05 once 413.ao.1 had
    // removed the fatal there: on the possessed-Slig route the no-cart heap
    // runs ~97 % full, the 11,040 B ask came back null, this function returned
    // 0 and BaseAnimatedWithPhysicsGameObject::Animation_Init_417FD0 marked the
    // Mudokon dead -- silently, since no Mudokon factory checks. With the
    // shared scratch bound (main.cxx, both configurations) every frame on the
    // disc decodes there and this buffer would never be written. A frame that
    // does not fit gets its own buffer lazily in UploadTexture, where a refusal
    // costs one undrawn frame instead of the object.
    if (Tethys_gDbufScratch != nullptr
        && (pFrameHeader->field_7_compression_type == CompressionType::eType_4_RLE
            || pFrameHeader->field_7_compression_type == CompressionType::eType_5_RLE))
    {
        bAllocDbuf = false;
    }
#endif
    if (bAllocDbuf)
    {
        const u32 id = ResourceManager::Get_Header_455620(field_20_ppBlock)->field_C_id;
        // SATURN (ao262.2): NON-FATAL. The recovery below -- release the vram
        // rect and palette this init already took, and report the failure to
        // the caller -- is complete and was unreachable for the same reason.
        field_24_dbuf = ResourceManager::Alloc_New_Resource_ImplEx(
                    ResourceManager::Resource_DecompressionBuffer, id, field_28_dbuf_size,
                    false, ResourceManager::BlockAllocMethod::eFirstMatching,
                    true /*reclaim*/, false /*never fatal -- see below*/);
        if (!field_24_dbuf)
        {
            LOG_WARNING("Animation init failed because it couldn't alloc a new resource!");
#ifdef TETHYS_SATURN
            tethysReleaseSpoils(); // SATURN (bt1044): rect AND palette both taken by now
#endif
            return 0;
        }
    }

    // NOTE: OG bug or odd compiler code gen? Why isn't it using the passed in list which appears to always be this anyway ??
    const auto result = gObjList_animations_505564->Push_Back(this);
    if (!result)
    {
        LOG_ERROR("gObjList_animations_505564->Push_Back(this) returned 0 but shouldn't");
#ifdef TETHYS_SATURN
        tethysReleaseSpoils(); // SATURN (bt1044): the decompression buffer is reaped by vCleanUp; the rect was not
#endif
        return 0;
    }

    // Get first frame decompressed/into VRAM
    vDecode();

    field_E_frame_change_counter = 1;
    field_92_current_frame = -1;

    return result;
}

s16 Animation::Get_Frame_Count_403540()
{
    AnimationHeader* pHead = reinterpret_cast<AnimationHeader*>(*field_20_ppBlock + field_18_frame_table_offset); // TODO: Make getting offset to animation header cleaner
    return pHead->field_2_num_frames;
}

ALIVE_VAR(1, 0x4BA090, FrameInfoHeader, sBlankFrameInfoHeader_4BA090, {});

#ifdef TETHYS_SATURN
// SATURN (bt955): ONE out-of-line reject path shared by the three firewall
// checks below. Inlining the counter triplet at each site cost ~60 B of .text
// and the HWRAM pre-flight gate has well under 1 KB of slack, so keep it
// noinline on purpose.
__attribute__((noinline)) static FrameInfoHeader* Tethys_AnimReject(s32 why, u32 detail)
{
    Tethys_gAnimBadFrame++;
    Tethys_gAnimBadWhy = why;
    Tethys_gAnimBadPtr = detail;
    return &sBlankFrameInfoHeader_4BA090;
}
#endif

FrameInfoHeader* Animation::Get_FrameHeader_403A00(s32 frame)
{
#ifdef TETHYS_SATURN
    // SATURN FIREWALL (bt955) -- the update/culling-path twin of the bt863
    // firewall in VDecode_403550. NOTE the return value: on Saturn every
    // failure yields the ZEROED sBlankFrameInfoHeader_4BA090, never nullptr.
    // None of the 23 callers test for null, and on Saturn *null does not fault
    // (it reads the boot ROM at 0x0000000C), so a null return just moves the
    // crash somewhere less diagnosable. A blank header instead degrades to a
    // zero-size bounding rect at the object's own position: the object culls
    // out for one frame and the console lives.
    if (!field_20_ppBlock || !*field_20_ppBlock || !Tethys_BlockPtrSane(*field_20_ppBlock))
    {
        return Tethys_AnimReject(1, field_20_ppBlock ? reinterpret_cast<u32>(*field_20_ppBlock) : 0u);
    }
#else
    if (!field_20_ppBlock)
    {
        return nullptr;
    }
#endif

    if (frame < -1 || frame == -1)
    {
        frame = field_92_current_frame != -1 ? field_92_current_frame : 0;
    }

    AnimationHeader* pHead = reinterpret_cast<AnimationHeader*>(*field_20_ppBlock + field_18_frame_table_offset); // TODO: Make getting offset to animation header cleaner

#ifdef TETHYS_SATURN
    // mFrameOffsets holds exactly field_2_num_frames entries; an out-of-range
    // index reads arbitrary anim bytes and yields a wild -- frequently odd --
    // frameOffset, which produces the identical crash signature to a stale
    // block. Reject it here so the two causes stay distinguishable (why=2).
    // bt958: validate pHead BEFORE reading through it. Check (1) validated the
    // block BASE, not the sum: field_18_frame_table_offset is unbounded here, so
    // a wild offset puts pHead anywhere and the num_frames read below would raise
    // the very address error this guard exists to prevent. (Bounding the offset
    // against the resource's own size needs the block Header -- that lands with
    // the gauge build, together with the ownership test that is the only thing
    // able to see a RECYCLED slot.)
    if ((reinterpret_cast<u32>(pHead) & 3)
        || !Tethys_BlockPtrSane(reinterpret_cast<const u8*>(pHead)))
    {
        return Tethys_AnimReject(5, reinterpret_cast<u32>(pHead));
    }

    if (frame < 0 || pHead->field_2_num_frames <= 0 || frame >= pHead->field_2_num_frames)
    {
        return Tethys_AnimReject(2, static_cast<u32>(frame));
    }
#endif

    u32 frameOffset = pHead->mFrameOffsets[frame];

    FrameInfoHeader* pFrame = reinterpret_cast<FrameInfoHeader*>(*field_20_ppBlock + frameOffset);

    // Never seen this get hit, perhaps some sort of PSX specific check as addresses have to be aligned there?
    // TODO: Remove it in the future when proven to be not required?
#if defined(_MSC_VER) && !defined(_WIN64)
    if (reinterpret_cast<u32>(pFrame) & 3)
    {
        FrameInfoHeader* Unknown = &sBlankFrameInfoHeader_4BA090;
        return Unknown;
    }
#endif

#ifdef TETHYS_SATURN
    // The guard above is the ORIGINAL PSX alignment check, and it is fenced off
    // to 32-bit MSVC. On SH-2 it is not cosmetic: a misaligned mov.w/mov.l is a
    // CPU address error, which IS the field death (the faulting instruction was
    // `mov.w @(8,r6)` reading points[1] off this pointer). Revive it, and reject
    // a header that lands outside every real region while we are here.
    if ((reinterpret_cast<u32>(pFrame) & 3)
        || !Tethys_BlockPtrSane(reinterpret_cast<const u8*>(pFrame)))
    {
        return Tethys_AnimReject(3, reinterpret_cast<u32>(pFrame));
    }
#endif

    return pFrame;
}

void Animation::LoadPal_403090(u8** pAnimData, s32 palOffset)
{
    if (pAnimData)
    {
        const u8* pPalDataOffset = &(*pAnimData)[palOffset];
        if (field_90_pal_depth != 16 && field_90_pal_depth != 64 && field_90_pal_depth != 256)
        {
            LOG_ERROR("Bad pal depth " << field_90_pal_depth);
            ALIVE_FATAL("Bad pal depth");
        }
        IRenderer::GetRenderer()->PalSetData(IRenderer::PalRecord{field_8C_pal_vram_xy.field_0_x, field_8C_pal_vram_xy.field_2_y, field_90_pal_depth}, pPalDataOffset + 4); // +4 skip len, load pal
    }
}


static void CC Poly_FT4_Get_Rect(PSX_RECT* pRect, const Poly_FT4* pPoly)
{
    if (PSX_Prim_Code_Without_Blending_Or_SemiTransparency(pPoly->mBase.header.rgb_code.code_or_pad) == PrimTypeCodes::ePolyFT4)
    {
        pRect->x = pPoly->mBase.vert.x;
        pRect->y = pPoly->mBase.vert.y;
        pRect->w = pPoly->mVerts[2].mVert.x;
        pRect->h = pPoly->mVerts[2].mVert.y;
    }
    else
    {
        pRect->h = 0;
        pRect->w = 0;
        pRect->y = 0;
        pRect->x = 0;
    }
}

EXPORT void Animation::Get_Frame_Rect_402B50(PSX_RECT* pRect)
{
    Poly_FT4* pPoly = &field_2C_ot_data[gPsxDisplay_504C78.field_A_buffer_index];
    if (!field_4_flags.Get(AnimFlags::eBit20_use_xy_offset))
    {
        Poly_FT4_Get_Rect(pRect, pPoly);
        return;
    }

    const auto min_x0_x1 = std::min(X0(pPoly), X1(pPoly));
    const auto min_x2_x3 = std::min(X2(pPoly), X3(pPoly));
    pRect->x = std::min(min_x0_x1, min_x2_x3);

    const auto max_x0_x1 = std::max(X0(pPoly), X1(pPoly));
    const auto max_x2_x3 = std::max(X2(pPoly), X3(pPoly));
    pRect->w = std::max(max_x0_x1, max_x2_x3);

    const auto min_y0_y1 = std::min(Y0(pPoly), Y1(pPoly));
    const auto min_y2_y3 = std::min(Y2(pPoly), Y3(pPoly));
    pRect->y = std::min(min_y0_y1, min_y2_y3);

    const auto max_y0_y1 = std::max(Y0(pPoly), Y1(pPoly));
    const auto max_y2_y3 = std::max(Y2(pPoly), Y3(pPoly));
    pRect->h = std::max(max_y0_y1, max_y2_y3);
}

EXPORT void Animation::Get_Frame_Width_Height_403E80(s16* pWidth, s16* pHeight)
{
    FrameInfoHeader* pFrameHeader = Get_FrameHeader_403A00(-1);
    if (field_4_flags.Get(AnimFlags::eBit22_DeadMode))
    {
        ALIVE_FATAL("Mode should never be used");
    }
    else
    {
        auto pHeader = reinterpret_cast<const FrameHeader*>(&(*field_20_ppBlock)[pFrameHeader->field_0_frame_header_offset]);
        *pWidth = pHeader->field_4_width;
        *pHeight = pHeader->field_5_height;
    }
}

EXPORT void Animation::Get_Frame_Offset_403EE0(s16* pBoundingX, s16* pBoundingY)
{
    FrameInfoHeader* pFrameHeader = Get_FrameHeader_403A00(-1);
    *pBoundingX = pFrameHeader->field_8_data.offsetAndRect.mOffset.x;
    *pBoundingY = pFrameHeader->field_8_data.offsetAndRect.mOffset.y;
}

void AnimationUnknown::vCleanUp()
{
    VCleanUp2_404280();
}

void AnimationUnknown::VRender2(s32 xpos, s32 ypos, PrimHeader** ppOt)
{
    VRender2_403FD0(xpos, ypos, ppOt);
}

void AnimationUnknown::vRender(s32 /*xpos*/, s32 /*ypos*/, PrimHeader** /*pOt*/, s16 /*width*/, s16 /*height*/)
{
    // Empty @ 402A20
}

void AnimationUnknown::vDecode()
{
    // Empty @ 402A10
}

void AnimationUnknown::VCleanUp2_404280()
{
    field_68_anim_ptr = nullptr;
}

void AnimationUnknown::VRender2_403FD0(s32 xpos, s32 ypos, PrimHeader** ppOt)
{
    Poly_FT4* pPoly = &field_10_polys[gPsxDisplay_504C78.field_A_buffer_index];
    if (field_4_flags.Get(AnimFlags::eBit3_Render))
    {
        // Copy from animation to local
        *pPoly = field_68_anim_ptr->field_2C_ot_data[gPsxDisplay_504C78.field_A_buffer_index];

        FrameInfoHeader* pFrameInfoHeader = field_68_anim_ptr->Get_FrameHeader_403A00(-1);

        FrameHeader* pFrameHeader = reinterpret_cast<FrameHeader*>(&(*field_68_anim_ptr->field_20_ppBlock)[pFrameInfoHeader->field_0_frame_header_offset]);

        s32 frameOffX = pFrameInfoHeader->field_8_data.offsetAndRect.mOffset.x;
        s32 frameOffY = pFrameInfoHeader->field_8_data.offsetAndRect.mOffset.y;
        s32 frameH = pFrameHeader->field_5_height;
        s32 frameW = pFrameHeader->field_4_width;

        if (field_6C_scale != FP_FromInteger(1))
        {
            frameH = FP_GetExponent(FP_FromInteger(frameH) * field_6C_scale);
            frameW = FP_GetExponent(FP_FromInteger(frameW) * field_6C_scale);
            frameOffX = FP_GetExponent(FP_FromInteger(frameOffX) * field_6C_scale);
            frameOffY = FP_GetExponent(FP_FromInteger(frameOffY) * field_6C_scale);
        }

        s32 polyX = 0;
        s32 polyY = 0;
        if (field_68_anim_ptr->field_4_flags.Get(AnimFlags::eBit7_SwapXY))
        {
            if (field_68_anim_ptr->field_4_flags.Get(AnimFlags::eBit6_FlipY))
            {
                if (field_68_anim_ptr->field_4_flags.Get(AnimFlags::eBit5_FlipX))
                {
                    polyX = xpos - frameOffY - frameH;
                }
                else
                {
                    polyX = frameOffY + xpos;
                }
                polyY = frameOffX + ypos;
            }
            else
            {
                if (field_68_anim_ptr->field_4_flags.Get(AnimFlags::eBit5_FlipX))
                {
                    polyX = xpos - frameOffY - frameH;
                }
                else
                {
                    polyX = frameOffY + xpos;
                }
                polyY = ypos - frameOffX - frameW;
            }
        }
        else if (field_68_anim_ptr->field_4_flags.Get(AnimFlags::eBit6_FlipY))
        {
            if (field_68_anim_ptr->field_4_flags.Get(AnimFlags::eBit5_FlipX))
            {
                polyX = xpos - frameOffX - frameW;
            }
            else
            {
                polyX = frameOffX + xpos;
            }
            polyY = ypos - frameOffY - frameH;
        }
        else
        {
            if (field_68_anim_ptr->field_4_flags.Get(AnimFlags::eBit5_FlipX))
            {
                polyX = xpos - frameOffX - frameW;
            }
            else
            {
                polyX = frameOffX + xpos;
            }
            polyY = frameOffY + ypos;
        }

        if (!field_4_flags.Get(AnimFlags::eBit16_bBlending))
        {
            SetRGB0(pPoly, field_8_r, field_9_g, field_A_b);
        }

        const s32 w = frameW + polyX - 1;
        const s32 h = frameH + polyY - 1;
        SetXY0(pPoly, static_cast<s16>(polyX), static_cast<s16>(polyY));
        SetXY1(pPoly, static_cast<s16>(w), static_cast<s16>(polyY));
        SetXY2(pPoly, static_cast<s16>(polyX), static_cast<s16>(h));
        SetXY3(pPoly, static_cast<s16>(w), static_cast<s16>(h));

        SetPrimExtraPointerHack(pPoly, nullptr);
#ifdef TETHYS_SATURN
        // SATURN (448.ao.7): no table = compute the poly, queue nothing. A burst
        // lists its items for the renderer instead (Tethys_PrimBurst).
        if (!ppOt)
        {
            return;
        }
#endif
        OrderingTable_Add_498A80(OtLayer(ppOt, field_C_layer), &pPoly->mBase.header);
    }
}

void AnimationUnknown::GetRenderedSize_404220(PSX_RECT* pRect)
{
    Poly_FT4_Get_Rect(pRect, &field_10_polys[gPsxDisplay_504C78.field_A_buffer_index]);
}

} // namespace AO
