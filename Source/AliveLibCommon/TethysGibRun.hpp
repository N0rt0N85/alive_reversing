#pragma once

// SATURN 505.ao.2 / 505.ae.2: A GIB'S PARTS DRAWN FROM ONE TEXTURE, ONE RUN PER
// GROUP. Both games' Gibs.cpp include this, after their own Gibs.hpp.
//
// What the PSX does. A Gibs object is a head (the object's own animation) and
// parts, each a full Animation: Oddysee 7 (parts 0-1 arms, 2-6 bodies), Exoddus
// 4 (0-1 arms, 2-3 bodies). The parts of one group play the same animation from
// the same tick (one constructor builds them, AnimateAll steps them alike), so
// they always show the same frame, each decoded into its own VRAM, each drawn
// as one textured quad at its own place and scale, queued in part order.
//
// What the Saturn does with this (Tethys_gGibShare at the constructor):
//   * the first part of each group, its OWNER (0 for the arms, 2 for the
//     bodies), animates and decodes as before; the others stop animating
//     (eBit2_Animate off) and so never decode or upload again;
//   * at each draw, every other part BORROWS its owner's texture for its own
//     VRender: the owner's frame (kept), VRAM rect, palette and flags (put
//     back after, the flags handed to the owner: Exoddus uploads a frame when
//     it is drawn, AE_ENGINE_DECISION.md 11.22, so a borrowed draw may upload
//     the OWNER's frame into the OWNER's rect and must leave the owner's
//     flags saying so). Same texels, same quad: only the texture's place in
//     VRAM changes;
//   * in each layer, the first part of a group drawn stays in the ordering
//     table (the run's lead); the others leave it and are listed on the lead
//     (Primitives_common.hpp, Tethys_GibLead), which the renderer draws as one
//     burst, in the order the table walked them (src/renderer_saturn.cxx,
//     DrawGibRun).
// One difference on screen, asked of Romain and agreed (2026-12-09, "ok pour
// tout"): a burst never halves its shared texture (sBurstNoDecimate), so a far
// part is drawn from the full texture scaled down, where the one-call-per-part
// path halved it at 0.75 or less. 507.ao.2 / 507.ae.2: a part alone of its
// group in its layer (its partners off screen or in the other layer) was still
// drawn by that path, halved, so a far part shrank to half size the frame its
// partner left; it is marked now (Tethys_GibLone) and drawn unhalved too
// (Romain, 2026-12-09, "ok pour dessiner aussi les morceaux seuls à leur
// taille"). The head, the object's own animation, keeps the halving.
//
// Tethys_gGibShare = 0 in a state taken before the explosion gives the old
// path exactly: no part stops animating, nothing is listed.
//
// HOW TO INCLUDE IT. In Gibs.cpp, after Gibs.hpp, in the scope where the
// game's AnimFlags resolves: global for Exoddus, inside namespace AO for
// Oddysee (TethysCelCache.hpp's rule). Primitives_common.hpp (Tethys_GibLead,
// Poly_FT4, PrimHeader) is in by then through Animation.hpp.

#ifdef TETHYS_SATURN

extern "C" u8 Tethys_gGibShare; // src/renderer_saturn.cxx, 1 by default

// The part whose texture a part draws from.
inline s32 Tethys_GibOwner(s32 part)
{
    return part < 2 ? 0 : 2;
}

// Constructor end: the parts that are not owners stop animating, when sharing.
template <typename TPart>
void Tethys_GibShareInit(TPart* pParts, s32 count)
{
    if (!Tethys_gGibShare || count < 2)
    {
        return;
    }
    for (s32 i = 0; i < count; i++)
    {
        if (i != Tethys_GibOwner(i) && Tethys_GibOwner(i) < count)
        {
            pParts[i].field_18_anim.field_4_flags.Clear(AnimFlags::eBit2_Animate);
        }
    }
}

// TRUE when this object's parts share (the constructor stopped part 1).
template <typename TPart>
bool Tethys_GibSharing(const TPart* pParts, s32 count)
{
    return count > 1 && !pParts[1].field_18_anim.field_4_flags.Get(AnimFlags::eBit2_Animate);
}

// One VRender of a part through its owner's texture. Construct it before the
// VRender, call Give after it; the destructor puts the part's own rect,
// palette and flags back. The frame is not put back: a part that does not
// animate shows its owner's frame, which Get_Frame_Rect after it reads too.
template <typename TAnim>
struct Tethys_GibBorrow final
{
    TAnim& mPart;
    PSX_RECT mRect;
    PSX_Point mPal;
    decltype(TAnim::field_4_flags) mFlags;

    Tethys_GibBorrow(TAnim& part, const TAnim& owner)
        : mPart(part)
        , mRect(part.field_84_vram_rect)
        , mPal(part.field_8C_pal_vram_xy)
        , mFlags(part.field_4_flags)
    {
        part.field_92_current_frame = owner.field_92_current_frame;
        part.field_84_vram_rect = owner.field_84_vram_rect;
        part.field_8C_pal_vram_xy = owner.field_8C_pal_vram_xy;
        part.field_4_flags = owner.field_4_flags;
    }

    void Give(TAnim& owner)
    {
        owner.field_4_flags = mPart.field_4_flags;
    }

    ~Tethys_GibBorrow()
    {
        mPart.field_84_vram_rect = mRect;
        mPart.field_8C_pal_vram_xy = mPal;
        mPart.field_4_flags = mFlags;
    }

    Tethys_GibBorrow(const Tethys_GibBorrow&) = delete;
    Tethys_GibBorrow& operator=(const Tethys_GibBorrow&) = delete;
};

// The runs of one VRender: a group (arms or bodies) in one layer. Add is
// called right after a sharing part's VRender queued its poly at the head of
// its layer's list: the first of its group in that layer leads, a later one
// leaves the table again and is listed on the lead (bit k = the part k places
// after it). Finish writes the leads, and marks a lead that listed nothing as
// a part alone.
struct Tethys_GibRuns final
{
    s8 mLead[4] = {-1, -1, -1, -1};
    s16 mLayer[4] = {};
    u8 mKind[4] = {};
    u8 mMask[4] = {};
    u8 mCount = 0;

    void Add(PrimHeader** ppBucket, s16 layer, s32 part, Poly_FT4* pPoly)
    {
        if (*ppBucket != &pPoly->mBase.header)
        {
            return; // the VRender queued nothing (no Render flag, no block): no lead, no item
        }
        const u8 kind = part < 2 ? 0u : 1u;
        for (u32 g = 0; g < mCount; g++)
        {
            if (mKind[g] == kind && mLayer[g] == layer)
            {
                const s32 k = part - mLead[g];
                if (k > 0 && k < 8)
                {
                    *ppBucket = pPoly->mBase.header.tag; // leaves the table: OrderingTable_Add prepends
                    mMask[g] = static_cast<u8>(mMask[g] | (1u << k));
                }
                return;
            }
        }
        if (mCount < 4)
        {
            mLead[mCount] = static_cast<s8>(part);
            mLayer[mCount] = layer;
            mKind[mCount] = kind;
            mMask[mCount] = 0;
            mCount++;
        }
    }

    template <typename TPart>
    void Finish(TPart* pParts, s32 buf)
    {
        static_assert(sizeof(TPart) % 4 == 0 && sizeof(TPart) / 4 < 256, "Tethys_GibLead packs the stride in a byte of words");
        for (u32 g = 0; g < mCount; g++)
        {
            if (mMask[g] != 0)
            {
                Tethys_GibLead(&pParts[mLead[g]].field_18_anim.field_2C_ot_data[buf], mMask[g], sizeof(TPart));
            }
            else
            {
                Tethys_GibLone(&pParts[mLead[g]].field_18_anim.field_2C_ot_data[buf]);
            }
        }
    }
};

#endif
