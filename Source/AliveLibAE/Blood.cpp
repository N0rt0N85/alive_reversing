#include "stdafx.h"
#include "Blood.hpp"
#include "Function.hpp"
#include "stdlib.hpp"
#include "ScreenManager.hpp"
#include "ResourceManager.hpp"
#include "Game.hpp"
#include "PsxDisplay.hpp"
#ifdef TETHYS_SATURN
#include "TethysObjectHooks.hpp"
extern "C" u32 Tethys_gInAnimate; // SATURN: src/sys_saturn.cxx, 1 while AnimateAll runs (Game.cpp)
#endif

BaseGameObject* Blood::VDestructor(s32 flags)
{
    return vDtor_40F5A0(flags);
}

void Blood::VUpdate()
{
    vUpdate_40F650();
}

void Blood::VRender(PrimHeader** ppOt)
{
    vRender_40F780(ppOt);
}

void Blood::VScreenChanged()
{
    vScreenChanged_40FAD0();
}

Blood* Blood::ctor_40F0B0(FP xpos, FP ypos, FP xOff, FP yOff, FP scale, s16 count)
{
    BaseAnimatedWithPhysicsGameObject_ctor_424930(0);

    SetVTable(this, 0x544200); // vTbl_Blood_544200

    field_CC_sprite_scale = scale;

    const AnimRecord& rec = AnimRec(AnimId::BloodDrop);
    u8** ppRes = Add_Resource_4DC130(ResourceManager::Resource_Animation, rec.mResourceId);
    Animation_Init_424E10(rec.mFrameTableOffset, rec.mMaxW, rec.mMaxH, ppRes, 1, 1);

    field_20_animation.field_4_flags.Set(AnimFlags::eBit25_bDecompressDone);
    field_20_animation.field_4_flags.Clear(AnimFlags::eBit15_bSemiTrans);
#ifdef TETHYS_SATURN
    // SATURN 497.ae.1, AO 427.ao.6's twin: FOUR DROPLETS PER SPRITE, SO A QUARTER
    // OF THE SPRITES. The cel is a box four droplets are placed in at each
    // upload (AliveLibAE Animation.cpp, UploadTexture; src/blood_scatter.cxx),
    // and vRender below submits one sprite in four. Nothing else is divided, as
    // in AO and for its reasons (AliveLibAO Blood.cpp): the buffer, the update
    // and the shed of ten a tick keep the game's count, so the spray lasts what
    // it lasted. A Drill, Fleech or Glukkon kill is three sprays of 50: 150
    // sprites asked, 96 drawn (the renderer's allowance, 54 droplets never
    // shown) out of the 128 a frame holds; now 39 sprites carry 156 droplets.
    field_20_animation.Tethys_MarkBlood();
#endif
    field_20_animation.field_8_r = 127;
    field_20_animation.field_9_g = 127;
    field_20_animation.field_A_b = 127;

    if (field_CC_sprite_scale == FP_FromInteger(1))
    {
        field_12C_render_layer = Layer::eLayer_Foreground_36;
    }
    else
    {
        field_12C_render_layer = Layer::eLayer_Foreground_Half_17;
    }

    field_126_total_count = count;
    field_122_to_render_count = count;

#ifdef TETHYS_SATURN
    // SATURN (U1d T2, AO 449.ao.4 twin): the `else` below (no buffer, the spray
    // dies) is the recovery; ask for a SOFT refusal so it can run under the
    // default fatal allocator policy (D-B4). Keep the compaction retry, except
    // while AnimateAll runs (review RV1): a Slog's bite spawns Blood from a frame
    // callback (Animation.cpp, Animation_OnFrame_Slog_4C3030), and
    // Invoke_CallBacks_40B7A0 walks raw pointers into the UNLOCKED animation
    // block that a compaction would move under it.
    field_F4_ppResBuf = Tethys_ResAllocSoft(ResourceManager::Resource_Blood, 0, count * sizeof(BloodParticle), true /*locked*/, Tethys_gInAnimate == 0 /*reclaim*/);
#else
    field_F4_ppResBuf = ResourceManager::Allocate_New_Locked_Resource_49BF40(ResourceManager::Resource_Blood, 0, count * sizeof(BloodParticle));
#endif
    if (field_F4_ppResBuf)
    {
        field_F8_pResBuf = reinterpret_cast<BloodParticle*>(*field_F4_ppResBuf);
        field_128_timer = 0;

        field_B8_xpos = xpos - FP_FromInteger(12);
        field_BC_ypos = ypos - FP_FromInteger(12);

        field_11E_xpos = FP_GetExponent(xpos - FP_FromInteger(12) - pScreenManager_5BB5F4->field_20_pCamPos->field_0_x);
        field_120_ypos = FP_GetExponent(ypos - FP_FromInteger(12) - pScreenManager_5BB5F4->field_20_pCamPos->field_4_y);

        if (field_20_animation.field_4_flags.Get(AnimFlags::eBit13_Is8Bit))
        {
            field_11C_texture_mode = TPageMode::e8Bit_1;
        }
        else if (field_20_animation.field_4_flags.Get(AnimFlags::eBit14_Is16Bit))
        {
            field_11C_texture_mode = TPageMode::e16Bit_2;
        }
        else
        {
            // 4 bit
            field_11C_texture_mode = TPageMode::e4Bit_0;
        }

        u8 u0 = field_20_animation.field_84_vram_rect.x & 63;
        if (field_11C_texture_mode == TPageMode::e8Bit_1)
        {
            u0 = 2 * u0;
        }
        else if (field_11C_texture_mode == TPageMode::e4Bit_0)
        {
            u0 = 4 * u0;
        }

        u8 v0 = field_20_animation.field_84_vram_rect.y & 0xFF;

        FrameHeader* pFrameHeader = reinterpret_cast<FrameHeader*>(&(*field_20_animation.field_20_ppBlock)[field_20_animation.Get_FrameHeader_40B730(-1)->field_0_frame_header_offset]);

        const s16 frameW = pFrameHeader->field_4_width;
        const s16 frameH = pFrameHeader->field_5_height;

        field_20_animation.field_4_flags.Set(AnimFlags::eBit16_bBlending);

        for (s32 i = 0; i < field_126_total_count; i++)
        {
            for (s32 j = 0; j < 2; j++)
            {
                BloodParticle* pParticle = &field_F8_pResBuf[i];
                Prim_Sprt* pSprt = &pParticle->field_10_prims[j];
                Sprt_Init_4F8910(pSprt);
                Poly_Set_SemiTrans_4F8A60(&pSprt->mBase.header, 1);

                if (field_20_animation.field_4_flags.Get(AnimFlags::eBit16_bBlending))
                {
                    Poly_Set_Blending_4F8A20(&pSprt->mBase.header, 1);
                }
                else
                {
                    Poly_Set_Blending_4F8A20(&pSprt->mBase.header, 0);
                    SetRGB0(pSprt, field_20_animation.field_8_r, field_20_animation.field_9_g, field_20_animation.field_A_b);
                }

                SetClut(pSprt,
                        static_cast<s16>(
                            PSX_getClut_4F6350(
                                field_20_animation.field_8C_pal_vram_xy.field_0_x,
                                field_20_animation.field_8C_pal_vram_xy.field_2_y)));

                SetUV0(pSprt, u0, v0);
                pSprt->field_14_w = frameW - 1;
                pSprt->field_16_h = frameH - 1;
            }
        }

        // Has its own random seed based on the frame counter.. no idea why
        field_124_rand_seed = static_cast<u8>(sGnFrame_5C1B84);
        for (s32 i = 0; i < field_122_to_render_count; i++)
        {
            field_F8_pResBuf[i].field_0_x = FP_FromInteger(field_11E_xpos);
            field_F8_pResBuf[i].field_4_y = FP_FromInteger(field_120_ypos);

            const FP randX = FP_FromInteger(sRandomBytes_546744[field_124_rand_seed++]) / FP_FromInteger(16);
            const FP adjustedX = FP_FromDouble(1.3) * (randX - FP_FromInteger(8));
            field_F8_pResBuf[i].field_8_offx = field_CC_sprite_scale * (xOff + adjustedX);

            const FP randY = FP_FromInteger(sRandomBytes_546744[field_124_rand_seed++]) / FP_FromInteger(16);
            const FP adjustedY = FP_FromDouble(1.3) * (randY - FP_FromInteger(8));
            field_F8_pResBuf[i].field_C_offy = field_CC_sprite_scale * (yOff + adjustedY);
        }
    }
    else
    {
        field_6_flags.Set(BaseGameObject::eDead_Bit3);
    }
    return this;
}

void Blood::dtor_40F5D0()
{
    SetVTable(this, 0x544200); // vTbl_Blood_544200
    if (field_F4_ppResBuf)
    {
        ResourceManager::FreeResource_49C330(field_F4_ppResBuf);
    }
    BaseAnimatedWithPhysicsGameObject_dtor_424AD0();
}

BaseGameObject* Blood::vDtor_40F5A0(s32 flags)
{
    dtor_40F5D0();
    if (flags & 1)
    {
        ae_delete_free_495540(this);
    }
    return this;
}

void Blood::vUpdate_40F650()
{
    if (field_128_timer > 0)
    {
        if (field_128_timer > 5)
        {
            field_122_to_render_count -= 10;
        }

        if (field_122_to_render_count <= 0)
        {
            field_6_flags.Set(BaseGameObject::eDead_Bit3);
            field_122_to_render_count = 0;
            return;
        }

        for (s32 i = 0; i < field_122_to_render_count; i++)
        {
            field_F8_pResBuf[i].field_C_offy += FP_FromDouble(1.8);

            field_F8_pResBuf[i].field_8_offx = field_F8_pResBuf[i].field_8_offx * FP_FromDouble(0.9);
            field_F8_pResBuf[i].field_C_offy = field_F8_pResBuf[i].field_C_offy * FP_FromDouble(0.9);

            field_F8_pResBuf[i].field_0_x += field_F8_pResBuf[i].field_8_offx;
            field_F8_pResBuf[i].field_4_y += field_F8_pResBuf[i].field_C_offy;
        }
    }

    field_128_timer++;
}

void Blood::vRender_40F780(PrimHeader** ppOt)
{
    if (gMap_5C3030.Is_Point_In_Current_Camera_4810D0(
            field_C2_lvl_number,
            field_C0_path_number,
            field_B8_xpos,
            field_BC_ypos,
            0))
    {
        PSX_Point xy = {32767, 32767};
        PSX_Point wh = {-32767, -32767};

#ifdef TETHYS_SATURN
        // 497.ae.1: one sprite for four droplets (the ctor's note). The box is
        // 32 wide and 3h - 1 tall where the droplet was 11 x 7 at most (its four
        // cels: 11x7, 11x6, 7x5, 3x3, read off the pack by the gauge), and it is
        // drawn from its top left corner: moved up and left by half the
        // difference, the four droplets fall around the place the single one
        // had, not below and right of it. The droplet's height is the box's
        // contract, (H + 1) / 3; its width is not in the header, so the widest
        // one stands for all (two Saturn pixels off at most on the smallest).
        // A frame that is not a box keeps its place.
        const s32 tethysGroups = (field_122_to_render_count + 3) / 4;
        s16 tethysDx = 0;
        s16 tethysDy = 0;
        if (tethysGroups > 0 && field_20_animation.field_20_ppBlock)
        {
            const FrameHeader* const pTethysFrame = reinterpret_cast<const FrameHeader*>(
                &(*field_20_animation.field_20_ppBlock)[field_20_animation.Get_FrameHeader_40B730(-1)->field_0_frame_header_offset]);
            if (pTethysFrame->field_4_width > 16)
            {
                tethysDx = static_cast<s16>((pTethysFrame->field_4_width - 11) / 2);
                tethysDy = static_cast<s16>((pTethysFrame->field_5_height - (pTethysFrame->field_5_height + 1) / 3) / 2);
            }
        }
        for (s32 i = 0; i < tethysGroups; i++)
#else
        for (s32 i = 0; i < field_122_to_render_count; i++)
#endif
        {
            BloodParticle* pParticle = &field_F8_pResBuf[i];
            Prim_Sprt* pSprt = &pParticle->field_10_prims[gPsxDisplay_5C1130.field_C_buffer_index];

            u8 u0 = field_20_animation.field_84_vram_rect.x & 63;
            if (field_11C_texture_mode == TPageMode::e8Bit_1)
            {
                u0 *= 2;
            }
            else if (field_11C_texture_mode == TPageMode::e4Bit_0)
            {
                u0 *= 4;
            }

            SetUV0(pSprt, u0, static_cast<u8>(field_20_animation.field_84_vram_rect.y));

            FrameHeader* pFrameHeader = reinterpret_cast<FrameHeader*>(
                &(*field_20_animation.field_20_ppBlock)[field_20_animation.Get_FrameHeader_40B730(-1)->field_0_frame_header_offset]);

            pSprt->field_14_w = pFrameHeader->field_4_width - 1;
            pSprt->field_16_h = pFrameHeader->field_5_height - 1;

#ifdef TETHYS_SATURN
            const s16 x0 = static_cast<s16>(PsxToPCX(FP_GetExponent(pParticle->field_0_x)) - tethysDx);
            const s16 y0 = static_cast<s16>(FP_GetExponent(pParticle->field_4_y) - tethysDy);
#else
            const s16 x0 = PsxToPCX(FP_GetExponent(pParticle->field_0_x));
            const s16 y0 = FP_GetExponent(pParticle->field_4_y);
#endif

            SetXY0(pSprt, x0, y0);

            if (!field_20_animation.field_4_flags.Get(AnimFlags::eBit16_bBlending))
            {
                SetRGB0(pSprt, field_20_animation.field_8_r, field_20_animation.field_9_g, field_20_animation.field_A_b);
            }

#ifdef TETHYS_SATURN
            pSprt->mBase.header.hackPtr = nullptr; // U1d T4: queued once, below
#else
            OrderingTable_Add_4F8AA0(OtLayer(ppOt, field_12C_render_layer), &pSprt->mBase.header);
#endif

            xy.field_0_x = std::min(x0, xy.field_0_x);
            xy.field_2_y = std::min(y0, xy.field_2_y);

            wh.field_0_x = std::max(x0, wh.field_0_x);
            wh.field_2_y = std::max(y0, wh.field_2_y);
        }

#ifdef TETHYS_SATURN
        // SATURN (U1d T4, AO 448.ao.8 twin): ONE RENDERER CALL FOR THE SPRAY. Every
        // droplet has the same cel, palette, size and colour, only its place
        // moves, and a Drill kill is three sprays of 50 (Drill.cpp:773-797): 150
        // full renderer calls a tick. The first droplet is the only one queued and
        // stands for all of them, in the order the table would have walked them
        // (src/renderer_saturn.cxx, DrawSprtBurst), before the tpage as they were.
        if (field_122_to_render_count > 0)
        {
            Prim_Sprt* pLead = &field_F8_pResBuf[0].field_10_prims[gPsxDisplay_5C1130.field_C_buffer_index];
            field_130_tethys_spray.mMagic = kTethysSprayMagic;
            field_130_tethys_spray.mpFirst = reinterpret_cast<const u8*>(pLead);
            field_130_tethys_spray.mCount = static_cast<u16>(tethysGroups); // 497.ae.1: one sprite in four
            field_130_tethys_spray.mStride = static_cast<u16>(sizeof(BloodParticle));
            pLead->mBase.header.hackPtr = &field_130_tethys_spray;
            OrderingTable_Add_4F8AA0(OtLayer(ppOt, field_12C_render_layer), &pLead->mBase.header);
        }
#endif

        const s32 tpage = PSX_getTPage_4F60E0(
            field_11C_texture_mode,
            TPageAbr::eBlend_0,
            field_20_animation.field_84_vram_rect.x,
            field_20_animation.field_84_vram_rect.y);

        Prim_SetTPage* pTPage = &field_FC_tPages[gPsxDisplay_5C1130.field_C_buffer_index];
        Init_SetTPage_4F5B60(pTPage, 0, 0, static_cast<s16>(tpage));
        OrderingTable_Add_4F8AA0(OtLayer(ppOt, field_12C_render_layer), &pTPage->mBase);

        pScreenManager_5BB5F4->InvalidateRect_40EC90(
            (xy.field_0_x - 12),
            (xy.field_2_y - 12),
            (wh.field_0_x + 12),
            (wh.field_2_y + 12),
            pScreenManager_5BB5F4->field_3A_idx);
    }
}

void Blood::vScreenChanged_40FAD0()
{
    field_6_flags.Set(BaseGameObject::eDead_Bit3);
}
