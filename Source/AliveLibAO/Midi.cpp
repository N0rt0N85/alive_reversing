#include "stdafx_ao.h"

#include "relive_config.h"

#include "Midi.hpp"
#include "Function.hpp"
#include "PathData.hpp"
#include "Abe.hpp"
#include "ResourceManager.hpp"
#include "LvlArchive.hpp"
#include "Psx.hpp" // SATURN 373.ao.1: sector reads for the streamed VAB reload
#include "BackgroundMusic.hpp"
#include "MusicController.hpp"
#include "AmbientSound.hpp"
#include "Sound.hpp"
#include "Sys_common.hpp"
#include "../AliveLibAE/Io.hpp"

#include "Sfx.hpp"
#include "../AliveLibAE/Sfx.hpp"

#include "../AliveLibAE/Sound/PsxSpuApi.hpp"
#include "../AliveLibAE/Sound/Midi.hpp"
#include "../AliveLibAE/Sound/Sound.hpp"
#include "../AliveLibAE/PathData.hpp"


namespace AO {

#ifdef TETHYS_SATURN
u8** Tethys_TakeLockedHigh(u32 type, u32 id); // SATURN 490.ao.2: ResourceManager.cpp
#endif

const s32 kSeqTableSizeAO = 164;

ALIVE_VAR(1, 0x9F12D8, SeqIds, sSeq_Ids_word_9F12D8, {});
ALIVE_VAR(1, 0x9F1DC4, u16, sSnd_ReloadAbeResources_9F1DC4, 0);
ALIVE_VAR(1, 0x9F1DBC, OpenSeqHandle*, sSeqDataTable_9F1DBC, nullptr);
ALIVE_VAR(1, 0x9F1DC0, s16, sSeqsPlaying_count_word_9F1DC0, 0);
ALIVE_VAR(1, 0x9F1DB8, SoundBlockInfo*, sLastLoadedSoundBlockInfo_9F1DB8, nullptr);
ALIVE_VAR(1, 0x4D0018, s16, sSFXPitchVariationEnabled_4D0018, true);
ALIVE_VAR(1, 0x4D0000, s16, sNeedToHashSeqNames_4D0000, 1);

// I think this is the burrrrrrrrrrrrrrrrrrrr loading sound
const SoundBlockInfo soundBlock = {"MONK.VH", "MONK.VB", -1, nullptr};
ALIVE_VAR(1, 0x4D0008, SoundBlockInfo, sMonkVh_Vb_4D0008, soundBlock);

class AOMidiVars final : public IMidiVars
{
public:
    virtual SeqIds& sSeq_Ids_word() override
    {
        return sSeq_Ids_word_9F12D8;
    }

    virtual u16& sSnd_ReloadAbeResources() override
    {
        return sSnd_ReloadAbeResources_9F1DC4;
    }

    virtual OpenSeqHandle*& sSeqDataTable() override
    {
        return sSeqDataTable_9F1DBC;
    }

    virtual s16& sSeqsPlaying_count_word() override
    {
        return sSeqsPlaying_count_word_9F1DC0;
    }

    virtual ::SoundBlockInfo*& sLastLoadedSoundBlockInfo() override
    {
        return reinterpret_cast<::SoundBlockInfo*&>(sLastLoadedSoundBlockInfo_9F1DB8);
    }

    virtual s16& sSFXPitchVariationEnabled() override
    {
        return sSFXPitchVariationEnabled_4D0018;
    }

    virtual s16& sNeedToHashSeqNames() override
    {
        return sNeedToHashSeqNames_4D0000;
    }

    virtual ::SoundBlockInfo& sMonkVh_Vb() override
    {
        return reinterpret_cast<::SoundBlockInfo&>(sMonkVh_Vb_4D0008);
    }

    virtual s32 MidiTableSize() override
    {
        return kSeqTableSizeAO;
    }

    virtual s16 FreeResource_Impl(u8* handle) override
    {
        return ResourceManager::FreeResource_Impl_4555B0(handle);
    }

    virtual u8** GetLoadedResource(u32 type, u32 resourceID, u16 addUseCount, u16 bLock) override
    {
#ifdef TETHYS_SATURN
        // SATURN 490.ao.2: the one caller that takes a use AND locks is
        // SND_Load_Seqs_Impl (AliveLibAE/Sound/Midi.cpp), once per sequence of
        // the level, right after the BSQ file was staged first-fit. The block
        // is locked at the top of the heap instead of mid-heap, where 34 of
        // them cut it in two (ResourceManager.cpp, Tethys_TakeLockedHigh).
        // SND_Free_All_Seqs finds it again by type and id, wherever it is.
        // 0x20716553 = 'Seq ', Resource_Seq of AliveLibAE/ResourceManager.hpp,
        // which is the enum SND_Load_Seqs_Impl passes; AO's own enum has no
        // name for it.
        if (bLock && addUseCount && type == 0x20716553u)
        {
            return Tethys_TakeLockedHigh(type, resourceID);
        }
#endif
        return ResourceManager::GetLoadedResource_4554F0(type, resourceID, addUseCount, bLock);
    }

    virtual s16 FreeResource(u8** handle) override
    {
        return ResourceManager::FreeResource_455550(handle);
    }

    virtual u8** Allocate_New_Locked_Resource(u32 type, u32 id, u32 size) override
    {
        return ResourceManager::Allocate_New_Locked_Resource_454F80(type, id, size);
    }

    virtual void LoadingLoop(s16 bShowLoadingIcon) override
    {
        ResourceManager::LoadingLoop_41EAD0(bShowLoadingIcon);
    }

    virtual void Reclaim_Memory(u32 size) override
    {
        ResourceManager::Reclaim_Memory_455660(size);
    }

    virtual u8** Alloc_New_Resource(u32 type, u32 id, u32 size) override
    {
        return ResourceManager::Alloc_New_Resource_454F20(type, id, size);
    }

    virtual s16 LoadResourceFile(const char_type* pFileName, ::Camera* pCamera) override
    {
        return ResourceManager::LoadResourceFileWrapper(pFileName, reinterpret_cast<Camera*>(pCamera));
    }
};

static AOMidiVars sAoMidiVars;

ALIVE_VAR(1, 0xA8918E, s16, sGlobalVolumeLevel_right_A8918E, 0);
ALIVE_VAR(1, 0xA8918C, s16, sGlobalVolumeLevel_left_A8918C, 0);
ALIVE_VAR(1, 0xABF8C0, VabUnknown, s512_byte_ABF8C0, {});
ALIVE_ARY(1, 0xA9289C, u8, kMaxVabs, sVagCounts_A9289C, {});
ALIVE_ARY(1, 0xA92898, u8, kMaxVabs, sProgCounts_A92898, {});
ALIVE_ARY(1, 0xABF8A0, VabHeader*, 4, spVabHeaders_ABF8A0, {});
#ifdef TETHYS_SATURN
// SATURN: ~180 KB of VAG/sound tables live in LWRAM; the platform layer
// (src/main.cxx) allocates them and binds them through Tethys_BindSoundTables()
// before Init_Sound_DynamicArrays_And_Others_41CD20 runs.
static ConvertedVagTable* gpConvertedVagTable_Saturn = nullptr;
static SoundEntryTable* gpSoundEntryTable16_Saturn = nullptr;

void Tethys_BindSoundTables(void* pVagTable, void* pSoundEntryTable)
{
    gpConvertedVagTable_Saturn = static_cast<ConvertedVagTable*>(pVagTable);
    gpSoundEntryTable16_Saturn = static_cast<SoundEntryTable*>(pSoundEntryTable);
}

void Tethys_SoundTablesSizes(u32* pVagTableSize, u32* pSoundEntryTableSize)
{
    *pVagTableSize = sizeof(ConvertedVagTable);
    *pSoundEntryTableSize = sizeof(SoundEntryTable);
}
#else
ALIVE_VAR(1, 0xA9B8A0, ConvertedVagTable, sConvertedVagTable_A9B8A0, {});
ALIVE_VAR(1, 0xA928A0, SoundEntryTable, sSoundEntryTable16_A928A0, {});
#endif
ALIVE_VAR(1, 0xAC07C0, MidiChannels, sMidi_Channels_AC07C0, {});
ALIVE_VAR(1, 0xABFB40, MidiSeqSongsTable, sMidiSeqSongs_ABFB40, {});
ALIVE_VAR(1, 0xA89198, s32, sMidi_Inited_dword_A89198, 0);
ALIVE_VAR(1, 0xA89194, u32, sMidiTime_A89194, 0);
ALIVE_VAR(1, 0xA89190, s8, sbDisableSeqs_A89190, 0);
ALIVE_VAR(1, 0x4E8FD8, u32, sLastTime_4E8FD8, 0xFFFFFFFF);
ALIVE_VAR(1, 0xA8919C, u8, sControllerValue_A8919C, 0);

EXPORT s32 CC MIDI_ParseMidiMessage_49DD30(s32 idx);
EXPORT void CC SsUtKeyOffV_49EE50(s16 idx);

class AOPsxSpuApiVars final : public IPsxSpuApiVars
{
public:
    virtual s16& sGlobalVolumeLevel_right() override
    {
        return sGlobalVolumeLevel_right_A8918E;
    }

    virtual s16& sGlobalVolumeLevel_left() override
    {
        return sGlobalVolumeLevel_left_A8918C;
    }

    virtual VabUnknown& s512_byte() override
    {
        return s512_byte_ABF8C0;
    }

    virtual u8* sVagCounts() override
    {
        return sVagCounts_A9289C;
    }

    virtual u8* sProgCounts() override
    {
        return sProgCounts_A92898;
    }

    virtual VabHeader** spVabHeaders() override
    {
        return spVabHeaders_ABF8A0;
    }

    virtual ConvertedVagTable& sConvertedVagTable() override
    {
#ifdef TETHYS_SATURN
        return *gpConvertedVagTable_Saturn; // SATURN: LWRAM, bound by Tethys_BindSoundTables
#else
        return sConvertedVagTable_A9B8A0;
#endif
    }

    virtual SoundEntryTable& sSoundEntryTable16() override
    {
#ifdef TETHYS_SATURN
        return *gpSoundEntryTable16_Saturn; // SATURN: LWRAM, bound by Tethys_BindSoundTables
#else
        return sSoundEntryTable16_A928A0;
#endif
    }

    virtual MidiChannels& sMidi_Channels() override
    {
        return sMidi_Channels_AC07C0;
    }

    virtual MIDI_SeqSong& sMidiSeqSongs(s32 idx) override
    {
        if (idx < 0 || idx >= 32)
        {
            ALIVE_FATAL("sMidiSeqSongs out of bounds");
        }
        return sMidiSeqSongs_ABFB40.table[idx];
    }

    virtual s32& sMidi_Inited_dword() override
    {
        return sMidi_Inited_dword_A89198;
    }

    virtual u32& sMidiTime() override
    {
        return sMidiTime_A89194;
    }

    virtual Bool32& sSoundDatIsNull() override
    {
        return mSoundDatIsNull;
    }

    virtual s8& sbDisableSeqs() override
    {
        return sbDisableSeqs_A89190;
    }

    virtual u32& sLastTime() override
    {
        return sLastTime_4E8FD8;
    }

    virtual u32& sMidi_WaitUntil() override
    {
        // Upstream says "always 0 in AO": not so, AO's effects reach AE's note-on,
        // which armed it. On Saturn nothing arms or waits on it any more
        // (PsxSpuApi.cpp, MIDI_PlayMidiNote_4FCB30, 2026-10-19).
        return mMidi_WaitUntil;
    }

    virtual IO_FileHandleType& sSoundDatFileHandle() override
    {
        // Should never be called
#if TETHYS_SATURN // SATURN: -fno-exceptions; unreachable stub aborts instead
        abort();
#else
        throw std::logic_error("The method or operation is not implemented.");
#endif
    }

    virtual u8& sControllerValue() override
    {
        return sControllerValue_A8919C;
    }

    virtual void MIDI_ParseMidiMessage(s32 idx) override
    {
        MIDI_ParseMidiMessage_49DD30(idx);
    }

    virtual void SsUtKeyOffV(s32 idx) override
    {
        SsUtKeyOffV_49EE50(static_cast<s16>(idx));
    }

private:
    Bool32 mSoundDatIsNull = FALSE; // Pretend we have sounds dat opened so AE funcs work
    u32 mMidi_WaitUntil = 0;
};

static AOPsxSpuApiVars sAoSpuVars;

EXPORT void CC SND_Reset_476BA0()
{
    SND_Reset_4C9FB0();
}

EXPORT void CC SsUtAllKeyOff_49EDE0(s32 mode)
{
    SsUtAllKeyOff_4FDFE0(mode);
}

EXPORT void CC SND_Stop_All_Seqs_4774D0()
{
    SND_Stop_All_Seqs_4CA850();
}

EXPORT void CC SsSeqCalledTbyT_49E9F0()
{
    SsSeqCalledTbyT_4FDC80();
}

EXPORT s32 CC SND_New_492790(SoundEntry* pSnd, s32 sampleLength, s32 sampleRate, s32 bitsPerSample, s32 isStereo)
{
    return SND_New_4EEFF0(pSnd, sampleLength, sampleRate, bitsPerSample, isStereo);
}

EXPORT s32 CC SND_Load_492F40(SoundEntry* pSnd, const void* pWaveData, s32 waveDataLen)
{
    return SND_Load_4EF680(pSnd, pWaveData, waveDataLen);
}

EXPORT s16 CC SsVabOpenHead_49CFB0(VabHeader* pVabHeader)
{
    return SsVabOpenHead_4FC620(pVabHeader);
}

EXPORT void CC SND_Stop_Channels_Mask_4774A0(s32 mask)
{
    SND_Stop_Channels_Mask_4CA810(mask);
}

EXPORT s16 CC SND_SEQ_PlaySeq_4775A0(SeqId idx, s32 repeatCount, s16 bDontStop)
{
    return SND_SEQ_PlaySeq_4CA960(static_cast<u16>(idx), static_cast<s16>(repeatCount), bDontStop);
}

EXPORT void CC SND_Seq_Stop_477A60(SeqId idx)
{
    SND_SEQ_Stop_4CAE60(static_cast<u16>(idx));
}
EXPORT s16 CC SND_SsIsEos_DeInlined_477930(SeqId idx)
{
    return static_cast<s16>(SND_SsIsEos_DeInlined_4CACD0(static_cast<u16>(idx)));
}

EXPORT s32 CC SND_PlayEx_493040(const SoundEntry* pSnd, s32 panLeft, s32 panRight, f32 freq, MIDI_Channel* pMidiStru, s32 playFlags, s32 priority)
{
    return SND_PlayEx_4EF740(pSnd, panLeft, panRight, freq, pMidiStru, playFlags, priority);
}

EXPORT s32 CC SND_Get_Buffer_Status_491D40(s32 idx)
{
    return SND_Get_Buffer_Status_4EE8F0(idx);
}

// TODO: Check correct one
EXPORT s32 CC SND_Buffer_Set_Frequency_493820(s32 idx, f32 freq)
{
    return SND_Buffer_Set_Frequency_4EFC00(idx, freq);
}

// TODO: Check is 2nd one
EXPORT s32 CC SND_Buffer_Set_Frequency_493790(s32 idx, f32 freq)
{
    return SND_Buffer_Set_Frequency_4EFC00(idx, freq);
}

EXPORT void CC SsSeqStop_49E6E0(s16 idx)
{
    SsSeqStop_4FD9C0(idx);
}

EXPORT void CC MIDI_SetTempo_49E8F0(s16 idx, s16 kZero, s16 tempo)
{
    MIDI_SetTempo_4FDB80(idx, kZero, tempo);
}

EXPORT s32 CC MIDI_Allocate_Channel_49D660(s32 not_used, s32 priority)
{
    return MIDI_Allocate_Channel_4FCA50(not_used, priority);
}

#ifdef TETHYS_SATURN
// SATURN (bt1112/bt1117): THE OWNING SEQUENCE OF A NOTE, WHICH AO NEVER RECORDED.
//
// Reported symptom: the secret-area jingle rang on for ~18 s and the Mudokon-
// rescue one for ~16 s, and the tester's own reading of it was right -- "the
// sound carries on until the ambience resumes, instead of stopping".
//
// MEASURED, so the numbers are not in doubt (scratchpad seqlen/seqsim/VH dump,
// run against the SHIPPED cd/data/R1.LVL and cross-checked on the untouched PC
// r1.lvl):
//   * POSITIV9.SEQ (SeqId 46, secret area) is 5502 ticks = 3005 ms of MIDI,
//     120 note-ons.  POSITIV1.SEQ (SeqId 45, rescue) is 920 ms, 12 note-ons.
//     THREE SECONDS IS THE CORRECT LENGTH of the secret-area jingle.  The
//     10.4 s figure quoted in the first version of this comment was wrong: 320
//     is rec2s_4CD5A8[5].field_2_duration, the MusicController's state budget
//     (MusicController.cpp:997), not the sequence's length.
//   * Every note-off in the game data is a NoteOn with velocity 0 -- 1716 of
//     them across R1's 41 sequences, and not one 0x80 event.  The parser's
//     NoteOff_80 case is dead code here.  Under AO's own matching key the data
//     is perfectly balanced: no orphan off, nothing left sounding at any
//     end-of-track.  The scored note-offs ARE reaching the voices.
//     [2026-10-19: NOT on the SH-2. The note byte they are matched against
//     was stored through BYTE1, which reads 0 on a big-endian CPU, so no
//     key-off ever matched; fixed at the store in
//     MIDI_PlayerPlayMidiNote_49D730. What follows stays true of the PC.]
//   * They just do not silence them.  49 of RFSNDFX.VH's live tones carry
//     release rate 30 (exponential mode on 48 of them), and PsxSpuApi.cpp:423
//     models that as pow(2, 30) * 0.045 ms clamped to 32767 -- a THIRTY-TWO
//     SECOND release, ramped quadratically (V - t^2*V/R^2), so the note is
//     still at 99.2 % of full volume three seconds after its key-off.  That is
//     the 18 s: the note is released on time and stays loud until something
//     reclaims the voice, which is "until the ambience comes back".
//
// This is faithful to the PSX, and the PSX has a second mechanism that we
// lost.  AO's SsUtKeyOffV_49EE50 is NOT AE's: a key-off on a channel that is
// ALREADY in release (state 4) hard-stops the sample instead of re-arming the
// ramp.  So the original silences a finished sequence in two beats -- the
// scored note-off arms the release, then the sequence's own end-of-track
// SsSeqStop_4FD9C0 comes through and stops it dead.
//
// SsSeqStop_4FD9C0 keys off only the channels whose field_1C_adsr.field_C >> 4
// equals the sequence's open id (PsxSpuApi.cpp:1307-1316).  That tag is
// written in exactly one place in the whole engine -- PsxSpuApi.cpp:1037,
// inside AE's parser, as 16 * seqSlot + midiChannel over the channel bitmask
// the note-on returns.  AO runs its OWN parser (MIDI_ParseMidiMessage_49DD30;
// the map file confirms both are linked and which one AO reaches) and factored
// its note-on into MIDI_PlayerPlayMidiNote_49D730, whose signature carries
// neither the sequence index nor the MIDI channel.  So AO cannot tag, and does
// not: field_C stays 0 and NO sequence stop has ever keyed off a single note.
//
// WHY THIS IS QUIET ON PC AND LOUD ON SATURN.  Our SCSP slots are keyed on
// with an instant-attack/instant-release hardware envelope because the
// engine's software ADSR drives TL instead (src/sound_saturn.cxx:33,317), and
// a sample carrying the loop flag repeats until something reclaims the voice.
// A 32 s software release therefore means 32 s of audible note.
//
// THE FIX is the one AE already ships, in the one place AO has the two facts:
// tag the channels the note-on actually took, at the NoteOn_90 site where both
// `idx` and data.Channel() are in scope.  Nothing else is needed -- the
// end-of-track handler ALREADY calls SsSeqStop_49E6E0(idx), and so does
// SND_Seq_Stop_477A60 when the MusicController switches tracks, which is the
// second half of the bug: until now a track change never silenced the track it
// replaced either.
//
// The bt1114 private-owner-table version is gone.  It only ever covered
// end-of-track, it cost a 24-byte table plus its own sweep loop, and it was
// written on the belief that 3 s was too short -- which the measurement above
// refutes.
#define TETHYS_SEQ_KEYOFF 1
#endif

// NOTE: Impl is not the same as AE
EXPORT s32 CC MIDI_PlayerPlayMidiNote_49D730(s32 vabId, s32 program, s32 note, s32 leftVolume, s32 rightVolume, s32 volume)
{
#ifdef TETHYS_SATURN
    // SATURN 450.ao.1: every table index below derives from these two arguments,
    // the deepest being table[0][program + (vabId << 7)], which reads the
    // per-VAB tables as one flat [kMaxVabs * 128] array.
    if (vabId < 0 || vabId >= kMaxVabs || program < 0 || program + (vabId << 7) >= (kMaxVabs << 7))
    {
        return 0;
    }
#endif
    auto vabId_ = vabId;
    auto leftVolume_ = leftVolume;
    auto v7 = ((program | (vabId << 8)) >> 8) & 0x1F;
    auto noteKeyNumber = (note >> 8) & 0x7F;
    //auto v9 = 0;
    auto v32 = rightVolume;
    auto usedChannelBits = 0;

    if (GetSpuApiVars()->sVagCounts()[v7])
    {
        for (s32 i = 0; i < 24; i++)
        {
            auto pAdsr = &GetSpuApiVars()->sMidi_Channels().channels[i].field_1C_adsr;
            if (!pAdsr->field_3_state
                || pAdsr->field_0_seq_idx != v7
                || pAdsr->field_1_program != ((program | (vabId << 8)) & 0x7F)
                || pAdsr->field_2_note_byte1 != noteKeyNumber)
            {
                // No match
            }
            else
            {
                SsUtKeyOffV_49EE50(static_cast<s16>(i));
                break;
            }
        }
    }

    auto bLeftVolLessThanZero = leftVolume < 0;
    if (!leftVolume)
    {
        if (!rightVolume)
        {
            return 0;
        }
        bLeftVolLessThanZero = 0;
    }

    if (bLeftVolLessThanZero || rightVolume < 0)
    {
        return 0;
    }

    auto volume_ = volume;
    if (!volume)
    {
        return 0;
    }

    if (!GetSpuApiVars()->sVagCounts()[vabId_])
    {
        return 0;
    }

    auto k16Counter = 16;
    auto pVagOff = &GetSpuApiVars()->sConvertedVagTable().table[0][program + (vabId_ << 7)][0];
    while (1)
    {
        if (!pVagOff->field_D_vol || pVagOff->field_8_min > noteKeyNumber || pVagOff->field_9_max < noteKeyNumber)
        {
        }
        else
        {
            auto vag_vol = pVagOff->field_D_vol;
            auto vag_num = pVagOff->field_10_vag;
            auto panLeft = vag_vol * (u16) GetSpuApiVars()->sGlobalVolumeLevel_left() * volume_ * leftVolume_ >> 21;
            auto panRight = vag_vol * (u16) GetSpuApiVars()->sGlobalVolumeLevel_right() * volume_ * v32 >> 21;
            auto bPanLeftLessThanZero = panLeft < 0;
            auto playFlags = ((u32) pVagOff->field_C >> 2) & 1;

            if (panLeft || panRight)
            {
                if (!panLeft)
                {
                    bPanLeftLessThanZero = 0;
                }

                if (!bPanLeftLessThanZero && panRight >= 0)
                {
                    if (((u32) pVagOff->field_C >> 2) & 1)
                    {
                        if (panLeft > 90)
                        {
                            panLeft = 90;
                        }
                        if (panRight > 90)
                        {
                            panRight = 90;
                        }
                    }
                    auto maxPan = panRight;
                    if (panLeft >= panRight)
                    {
                        maxPan = panLeft;
                    }

                    auto midiChannel = MIDI_Allocate_Channel_49D660(maxPan, pVagOff->field_E_priority);
                    auto midiChannel_ = midiChannel;
                    if (midiChannel >= 0)
                    {
                        auto pChannel = &GetSpuApiVars()->sMidi_Channels().channels[midiChannel];
                        auto bUnknown = playFlags
                                     && (pVagOff->field_0_adsr_attack
                                         || pVagOff->field_2_adsr_sustain_level
                                         || pVagOff->field_4_adsr_decay != 16
                                         || pVagOff->field_6_adsr_release >= 33u);
                        pChannel->field_C_vol = maxPan;
                        if (bUnknown)
                        {
                            auto v23 = pVagOff->field_0_adsr_attack;
                            pChannel->field_1C_adsr.field_3_state = 1;
                            auto v24 = v23 * (127 - volume);
                            auto v25 = pVagOff->field_4_adsr_decay;
                            pChannel->field_1C_adsr.field_4_attack = static_cast<u16>(v24 >> 6);
                            pChannel->field_1C_adsr.field_6_sustain = pVagOff->field_2_adsr_sustain_level;
                            v24 = pVagOff->field_6_adsr_release;
                            pChannel->field_1C_adsr.field_8_decay = v25;
                            pChannel->field_1C_adsr.field_A_release = (u16) v24;
                            if (pChannel->field_1C_adsr.field_4_attack)
                            {
                                panLeft = 2;
                                maxPan = 2;
                                v32 = 2;
                                leftVolume_ = 2;
                                panRight = 2;
                            }
                        }
                        else if (playFlags)
                        {
                            pChannel->field_1C_adsr.field_3_state = -1;
                        }
                        else
                        {
                            pChannel->field_1C_adsr.field_3_state = -2;
                        }
                        auto priority = pVagOff->field_E_priority;
                        pChannel->field_8_left_vol = maxPan;
                        auto priority_ = priority;
                        pChannel->field_4_priority = priority;
                        auto midi_time = GetSpuApiVars()->sMidiTime();
                        pChannel->field_18_rightVol = playFlags;
                        pChannel->field_14_time = midi_time;
                        pChannel->field_1C_adsr.field_0_seq_idx = (u8) vabId;
                        pChannel->field_1C_adsr.field_1_program = (u8) program;
                        auto v29 = pVagOff->field_A_shift_cen;
                        // SATURN (2026-10-19): by value, as noteKeyNumber above. BYTE1 is
                        // the byte at memory offset 1 (FunctionFwd.hpp): bits 8-15 on the
                        // little-endian PC, bits 16-23 on the SH-2, where note = key << 8
                        // leaves them 0. Every key-off then compared 0 with the key and
                        // matched nothing: a looped tone sang on until its sequence
                        // ended or its voice was stolen.
                        pChannel->field_1C_adsr.field_2_note_byte1 = static_cast<u8>((note >> 8) & 0x7F);
#ifdef TETHYS_SATURN
                        // SATURN: exponent was (note-v29)/256 semitones --
                        // x256 = note-v29 directly (AUDIO_VIDEO_PLAN §2.5,
                        // the note-on f64 pow on an FPU-less SH-2)
                        const f32 freq = Tethys_Pow12_Saturn(note - v29);
                        pChannel->field_10_freq = freq;
#else
                        auto freq = pow(1.059463094359, (f64)(note - v29) * 0.00390625);
                        pChannel->field_10_freq = (f32) freq;
#endif
                        SND_PlayEx_493040(
                            &GetSpuApiVars()->sSoundEntryTable16().table[vabId][vag_num],
                            panLeft,
                            panRight,
                            (f32) freq,
                            pChannel,
#ifdef TETHYS_SATURN
                            // SATURN (445.ao.3): bit 1 = the tone's reverb flag
                            playFlags | ((pVagOff->field_C & kTethysToneReverb) ? 2u : 0u),
#else
                            playFlags,
#endif
                            priority_);
                        volume_ = volume;
                        usedChannelBits |= 1 << midiChannel_;
                    }
                }
            }
            noteKeyNumber = (note >> 8) & 0x7F;
        }
        ++pVagOff;
        if (!--k16Counter)
        {
            return usedChannelBits;
        }
    }
    return 0;
}

EXPORT s32 CC MIDI_PlayerPlayMidiNote_49DAD0(s32 vabId, s32 program, s32 note, s32 leftVol, s32 rightVol, s32 volume)
{
    if (rightVol >= 64)
    {
        return MIDI_PlayerPlayMidiNote_49D730(vabId, program, note, leftVol * (127 - rightVol) / 64, leftVol, volume);
    }
    else
    {
        return MIDI_PlayerPlayMidiNote_49D730(vabId, program, note, leftVol, leftVol * rightVol / 64, volume);
    }
}


EXPORT s32 CC SND_Stop_Sample_At_Idx_493570(s32 idx)
{
    return SND_Stop_Sample_At_Idx_4EFA90(idx);
}

// NOTE!!! not the same as AE
EXPORT void CC SsUtKeyOffV_49EE50(s16 idx)
{
    const auto adsr_state = GetSpuApiVars()->sMidi_Channels().channels[idx].field_1C_adsr.field_3_state;
    auto pChannel = &GetSpuApiVars()->sMidi_Channels().channels[idx];
    if ((adsr_state <= 0 || adsr_state >= 4) && adsr_state != -1)
    {
        if (adsr_state == 4)
        {
            pChannel->field_1C_adsr.field_3_state = 0;
            SND_Stop_Sample_At_Idx_493570(pChannel->field_0_sound_buffer_field_4);
        }
    }
    else
    {
        pChannel->field_1C_adsr.field_3_state = 4;
        pChannel->field_C_vol = pChannel->field_8_left_vol;
        if (!pChannel->field_1C_adsr.field_A_release)
        {
            pChannel->field_1C_adsr.field_A_release = 125;
        }
        pChannel->field_14_time = GetSpuApiVars()->sMidiTime();
    }
}

enum MidiEvent
{
    NoteOff_80 = 0x80,
    NoteOn_90 = 0x90,
    Aftertouch_A0 = 0xA0,
    ControllerChange_B0 = 0xB0,
    ProgramChange_C0 = 0xC0,
    ChannelPressure_D0 = 0xD0,
    PitchBend_E0 = 0xE0,
    OtherCommands_F0 = 0xF0
};

EXPORT s32 CC MIDI_ParseMidiMessage_49DD30(s32 idx)
{
    MIDI_SeqSong* pCtx = &GetSpuApiVars()->sMidiSeqSongs(idx);
    u8** ppSeqData = &pCtx->field_0_seq_data;
    if (pCtx->field_4_time <= GetSpuApiVars()->sMidiTime())
    {
        while (1)
        {
            const u8 curMidiByte = MIDI_ReadByte_4FD6B0(pCtx);

            struct MidiData final
            {
                u8 status;
                u8 param1;
                u8 param2;

                [[nodiscard]] u8 EventType() const
                {
                    return status & 0xF0;
                }
                [[nodiscard]] u8 Channel() const
                {
                    return status & 0x0F;
                }
            };
            MidiData data = {};

            u8 statusByte = curMidiByte;
            if (curMidiByte < MidiEvent::OtherCommands_F0)
            {
                u8 param1 = 0;
                if (curMidiByte >= MidiEvent::NoteOff_80)
                {
                    param1 = MIDI_ReadByte_4FD6B0(pCtx);
                    pCtx->field_2A_running_status = curMidiByte;
                }
                else
                {
                    if (!pCtx->field_2A_running_status)
                    {
                        return 0;
                    }
                    param1 = curMidiByte;
                    statusByte = pCtx->field_2A_running_status;
                }

                data.status = statusByte;
                data.param1 = param1;
                if (data.EventType() != MidiEvent::ProgramChange_C0 && data.EventType() != MidiEvent::ChannelPressure_D0)
                {
                    data.param2 = MIDI_ReadByte_4FD6B0(pCtx);
                }

                switch (data.EventType())
                {
                    case MidiEvent::NoteOff_80:
                    {
                        // Cant see how the ADSR compare would ever be true, the logic makes no sense
                        const u8 program = pCtx->field_32_progVols[data.Channel()].field_0_program;
                        const s32 programShifted = ((s32) program >> 8);
                        const s32 vab_id = (pCtx->field_seq_idx << 8) | (programShifted & 0x1F);
#ifdef TETHYS_SATURN
                        // SATURN 450.ao.1: any seq slot but 0 makes this index 256 or more
                        // in a kMaxVabs-entry array. Dead code with AO's data (no 0x80
                        // event in any sequence, see TETHYS_SEQ_KEYOFF), bounded anyway.
                        if (vab_id < kMaxVabs && GetSpuApiVars()->sVagCounts()[vab_id])
#else
                        if (GetSpuApiVars()->sVagCounts()[vab_id])
#endif
                        {
                            for (s16 i = 0; i < 24; i++)
                            {
                                MIDI_ADSR_State* pAdsr = &GetSpuApiVars()->sMidi_Channels().channels[i].field_1C_adsr;
                                if (!pAdsr->field_3_state
                                    || pAdsr->field_0_seq_idx != (((pCtx->field_seq_idx << 8) | programShifted) & 0x1F)
                                    || pAdsr->field_1_program != (((pCtx->field_seq_idx << 8) | programShifted) & 0x7F)
                                    || pAdsr->field_2_note_byte1 != (data.param1 & 0x7F))
                                {
                                    // not a match
                                }
                                else
                                {
                                    SsUtKeyOffV_49EE50(i);
                                    break;
                                }
                            }
                        }
                        break;
                    }

                    case MidiEvent::NoteOn_90:
                    {
                        MIDI_ProgramVolume* pProgVol = &pCtx->field_32_progVols[data.Channel()];
                        auto r_vol = pProgVol->field_2_right_vol;
                        auto note = data.param1 << 8;
                        auto program = pProgVol->field_0_program;
                        auto l_vol = (s16)((u32)(pProgVol->field_1_left_vol * pCtx->field_C_volume) >> 7);

                        auto freq = data.param2;
#if defined(TETHYS_SATURN) && TETHYS_SEQ_KEYOFF
                        // SATURN (bt1117): this is the one site where both the
                        // sequence being parsed and its MIDI channel are in
                        // scope, which is exactly what AE's parser has at
                        // PsxSpuApi.cpp:1037 and AO's factored-out note-on lost.
                        // Record the owner over the channel bitmask the note-on
                        // returns, in AE's own encoding (16 * seqSlot + midi
                        // channel), so SsSeqStop_4FD9C0 can find them.  A
                        // velocity-0 note-on returns 0 and tags nothing, which
                        // is right: it is a note-OFF and takes no voice.
                        const s32 usedChannels =
                            MIDI_PlayerPlayMidiNote_49DAD0(pCtx->field_seq_idx, program, note, l_vol, r_vol, freq);
                        for (s32 ch = 0; ch < kNumChannels; ch++)
                        {
                            if (usedChannels & (1 << ch))
                            {
                                GetSpuApiVars()->sMidi_Channels().channels[ch].field_1C_adsr.field_C =
                                    static_cast<u16>(16 * idx + data.Channel());
                            }
                        }
#else
                        MIDI_PlayerPlayMidiNote_49DAD0(pCtx->field_seq_idx, program, note, l_vol, r_vol, freq); // Note: inlined
#endif
                        break;
                    }

                    case MidiEvent::ControllerChange_B0:
                        switch (data.param1 & 0x7F)
                        {
                            case 6u:
                            case 0x26u:
                                switch (GetSpuApiVars()->sControllerValue())
                                {
                                    case 20:                                         // set loop
                                        pCtx->field_24_loop_start = (u8*) ppSeqData; // ???
                                        pCtx->field_2C_loop_count = data.param2;
                                        break;

                                    case 30: // loop
                                        if (pCtx->field_24_loop_start)
                                        {
                                            if (pCtx->field_2C_loop_count > 0)
                                            {
                                                *ppSeqData = pCtx->field_24_loop_start;
                                                if (pCtx->field_2C_loop_count < 127)
                                                {
                                                    GetSpuApiVars()->sControllerValue() = 0;
                                                    pCtx->field_2C_loop_count--;
                                                }
                                            }
                                        }
                                        break;

                                    case 40:
                                    {
                                        auto pFn = pCtx->field_20_fn_ptr;
                                        if (pFn)
                                        {
                                            //((void(__cdecl*)(s32, _DWORD, _DWORD))pFn)(idx, 0, BYTE2(cmd));
                                            GetSpuApiVars()->sControllerValue() = 0;
                                        }
                                        break;
                                    }

                                    default:
                                        GetSpuApiVars()->sControllerValue() = 0;
                                        break;
                                }
                                break;

                            case 0x63u:
                                GetSpuApiVars()->sControllerValue() = data.param2; // BYTE2(midiEvent);
                                break;

                            default:
                                break;
                        }
                        break;

                    case MidiEvent::ProgramChange_C0:
                        pCtx->field_32_progVols[data.Channel()].field_0_program = data.param1;
                        break;

                    case MidiEvent::PitchBend_E0:
                    {
                        const s32 prog_num = pCtx->field_32_progVols[data.Channel()].field_0_program;

                        // Inlined MIDI_PitchBend
#ifdef TETHYS_SATURN
                        // SATURN: exponent was x/128 semitones (x256 = x*2);
                        // this pow ran ahead of a 24-channel loop (§2.5)
                        const f32 freq_conv = Tethys_Pow12_Saturn((s32) (s16) (((data.param1) - 0x4000) >> 4) * 2);
#else
                        const f32 freq_conv = (f32) pow(1.059463094359, (f64)(s16)(((data.param1) - 0x4000) >> 4) * 0.0078125);
#endif

                        for (s32 i = 0; i < 24; i++)
                        {
                            MIDI_Channel* pChannel = &GetSpuApiVars()->sMidi_Channels().channels[i];
                            if (pChannel->field_1C_adsr.field_1_program == prog_num)
                            {
                                const f32 freq_1 = freq_conv * pChannel->field_10_freq;
                                SND_Buffer_Set_Frequency_493790(i, freq_1);
                            }
                        }
                        break;
                    }

                    default:
                        break;
                }
            }
            else if (curMidiByte == MidiEvent::OtherCommands_F0 || curMidiByte == 0xF7)
            {
                const s32 lenToSkip = MIDI_Read_Var_Len_4FD0D0(pCtx);
                MIDI_SkipBytes_4FD6C0(pCtx, lenToSkip);
            }
            else if (curMidiByte == 0xFF) // Sysex len
            {
                u8 metaEvent = MIDI_ReadByte_4FD6B0(pCtx);
                if (metaEvent == 0x2F) // End of track
                {
                    if (pCtx->field_18_repeatCount)
                    {
                        pCtx->field_18_repeatCount--;

                        if (!pCtx->field_18_repeatCount)
                        {
                            SsSeqStop_49E6E0(static_cast<s16>(idx)); // Note: inlined
                            return 1;
                        }
                    }
                    // Reset to start
                    pCtx->field_0_seq_data = pCtx->field_1C_pSeqData;
                }
                else
                {
                    const s32 tempoChange = MIDI_Read_Var_Len_4FD0D0(pCtx);
                    if (tempoChange)
                    {
                        if (metaEvent == 0x51) // Tempo in microseconds per quarter note (24-bit value)
                        {
                            const s32 tempoByte3 = MIDI_ReadByte_4FD6B0(pCtx) << 16;
                            const s32 tempoByte2 = MIDI_ReadByte_4FD6B0(pCtx) << 8;
                            // TODO: Argument is truncated
                            const s32 fullTempo = tempoByte3 | tempoByte2 | MIDI_ReadByte_4FD6B0(pCtx);
                            MIDI_SetTempo_49E8F0(static_cast<s16>(idx), 0, static_cast<s16>(fullTempo));
                        }
                        else
                        {
                            MIDI_SkipBytes_4FD6C0(pCtx, tempoChange);
                        }
                    }
                }
            }

            const s32 timeStamp = MIDI_Read_Var_Len_4FD0D0(pCtx);
            if (timeStamp)
            {
                pCtx->field_4_time = timeStamp * pCtx->field_14_tempo / 1000 + pCtx->field_4_time;
                if (pCtx->field_4_time > GetSpuApiVars()->sMidiTime())
                {
                    return 1;
                }
            }
        } // Loop end
    }
    return 1;
}

EXPORT void CC SND_Shutdown_476EC0()
{
    SND_Shutdown_4CA280();
}

EXPORT void CC SND_SEQ_SetVol_477970(SeqId idx, s16 volLeft, s16 volRight)
{
    SND_SEQ_SetVol_4CAD20(static_cast<u16>(idx), volLeft, volRight);
}

static VabBodyRecord* IterateVBRecords(VabBodyRecord* ret, s32 i_3)
{
    for (s32 i = 0; i < i_3; i++)
    {
        ret = (VabBodyRecord*) ((s8*) ret
                                + ret->field_0_length_or_duration
                                + 8);
    }
    return ret;
}

// Loads vab body sample data to memory
EXPORT void CC SsVabTransBody_49D3E0(VabBodyRecord* pVabBody, s16 vabId)
{
#ifdef TETHYS_SATURN
    if (vabId < 0 || vabId >= kMaxVabs) // SATURN 450.ao.1: the per-VAB arrays hold kMaxVabs
#else
    if (vabId < 0)
#endif
    {
        return;
    }

    VabHeader* pVabHeader = GetSpuApiVars()->spVabHeaders()[vabId];
    const s32 vagCount = GetSpuApiVars()->sVagCounts()[vabId];

    for (s32 i = 0; i < vagCount; i++)
    {
        SoundEntry* pEntry = &GetSpuApiVars()->sSoundEntryTable16().table[vabId][i];

        if (!(i & 7))
        {
            SsSeqCalledTbyT_49E9F0();
        }

        memset(pEntry, 0, sizeof(SoundEntry));

        // SATURN: S9 -- the converted .VB is a uniform PCM8 bank (signed s8,
        // 1 byte/sample, tools/converter/vab.py) and each record's field_4
        // carries the playback BASE RATE +-(44100>>k) instead of being
        // unused (docs/AUDIO_VIDEO_PLAN.md §3.2 pinned contract).  sampleLen
        // is therefore = length in bytes (was PCM16 length/2).
        s32 sampleLen = -1;
        if (pVabHeader && i >= 0)
        {
            sampleLen = IterateVBRecords(pVabBody, i)->field_0_length_or_duration;
        }

        if (sampleLen > 0)
        {
            VabBodyRecord* v10 = nullptr;
            if (pVabHeader && i >= 0)
            {
                v10 = IterateVBRecords(pVabBody, i);
            }

            const u8 unused_field = v10->field_4_unused >= 0 ? 0 : 4;
            for (s32 prog = 0; prog < 128; prog++)
            {
                for (s32 tone = 0; tone < 16; tone++)
                {
                    auto pVag = &GetSpuApiVars()->sConvertedVagTable().table[vabId][prog][tone];
                    if (pVag->field_10_vag == i)
                    {
#ifdef TETHYS_SATURN
                        // SATURN (445.ao.3): keep the reverb bit SsVabOpenHead set.
                        pVag->field_C = static_cast<u8>((pVag->field_C & kTethysToneReverb) | unused_field);
#else
                        pVag->field_C = unused_field;
#endif

                        if (!(unused_field & 4) && !pVag->field_0_adsr_attack && pVag->field_6_adsr_release)
                        {
                            pVag->field_6_adsr_release = 0;
                        }
                    }
                }
            }

            // SATURN: S9 -- rate from the record (magnitude; the sign is the
            // loop flag captured above), depth 8-bit, and DIRECT-FEED the
            // resource memory to the backend upload instead of the original
            // malloc+memcpy round-trip (largest record 87,808 B -- a
            // transient that outgrows the TLSF pools at the memory-tightest
            // phase; the Saturn SND_Load writes sound RAM straight from the
            // source bytes).
            const s32 recRate = v10->field_4_unused >= 0 ? v10->field_4_unused : -v10->field_4_unused;
            if (!SND_New_492790(pEntry, sampleLen, recRate, 8u, 0))
            {
                if (sampleLen)
                {
                    SND_Load_492F40(pEntry, &v10->field_8_fileOffset, sampleLen);
                }
            }
        }
    }
}

#ifdef TETHYS_SATURN
// SATURN 449.ao.6: the streamed reader below serves the level load too.
static u8** CC Tethys_VbWindowAlloc(s32 firstAsk, s32* pWinBytes);
static bool CC Tethys_TransBody_Streamed(const LvlFileRecord* pRec, s16 vabId, u8* pWin, s32 winBytes);
extern "C" u32 Tethys_gSnd[10];
#endif

EXPORT s16 CC SND_VAB_Load_476CB0(SoundBlockInfo* pSoundBlockInfo, s16 vabId)
{
    // Fail if no file name
    if (!pSoundBlockInfo->field_0_vab_header_name)
    {
        return 0;
    }

    // Find the VH file record
    LvlFileRecord* pVabHeaderFile = sLvlArchive_4FFD60.Find_File_Record_41BED0(pSoundBlockInfo->field_0_vab_header_name);

    // SATURN: a missing VH (e.g. no MONK.VH in a level) derefs null here --
    // the S4 null-handle class (AUDIO_VIDEO_PLAN §3.3); fail soft like the
    // missing-VB path below.
    if (!pVabHeaderFile)
    {
        return 0;
    }

    s32 headerSize = pVabHeaderFile->field_10_num_sectors << 11;

#ifdef TETHYS_SATURN
    // SATURN 449.ao.6: Allocate_New_Locked_Resource_454F80 is fatal on refusal,
    // so the guard below could never run (the garde-inatteignable class). Same
    // block, same place (locked, last fit, compaction first), refused softly.
    u8** ppVabHeader = ResourceManager::Alloc_New_Resource_ImplEx(ResourceManager::Resource_VabHeader, vabId, headerSize,
                                                                  true, ResourceManager::BlockAllocMethod::eLastMatching,
                                                                  true /*reclaim*/, false /*never fatal*/);
#else
    u8** ppVabHeader = ResourceManager::Allocate_New_Locked_Resource_454F80(ResourceManager::Resource_VabHeader, vabId, headerSize);
#endif

    // SATURN: unchecked Allocate_New_Locked null = *null reads the BIOS
    // vector then Read_File writes ~2-4 KB through a wild pointer (same S4
    // class); the alloc can fail exactly at the memory-tightest load phase.
    if (!ppVabHeader)
    {
        return 0;
    }

    pSoundBlockInfo->field_C_pVabHeader = *ppVabHeader;
    sLvlArchive_4FFD60.Read_File_41BE40(pVabHeaderFile, *ppVabHeader);

    // Find the VB file record
    LvlFileRecord* pVabBodyFile = sLvlArchive_4FFD60.Find_File_Record_41BED0(pSoundBlockInfo->field_4_vab_body_name);
    if (!pVabBodyFile)
    {
        // For some reason its acceptable to assume we have a VH with no VB, but the VH must always exist, this happens for MONK.VB
        return 0;
    }

    s32 vabBodySize = pVabBodyFile->field_10_num_sectors << 11;

#ifdef TETHYS_SATURN
    // SATURN 449.ao.6: THE LEVEL'S BANK STREAMS LIKE THE MOVIE-EXIT RELOAD, AND
    // THE LAST FATAL OF A LEVEL LOAD GOES (Romain, 2026-10-15: what we keep must
    // give way when the room is needed). The bank used to arrive whole, in ONE
    // contiguous block (R1: 481,280 B in a 920 KB heap without a cart), through
    // Alloc_New_Resource_454F20, fatal on refusal -- so AO's own answer below
    // (free Abe's banks, compact, try again) could never run; the 442.ao.2 field
    // fatal was this block. SsVabTransBody only walks forward, so the window of
    // Tethys_TransBody_Streamed is enough (373.ao.1, proven at every movie exit
    // since). It asks for the whole bank first when the heap can hold it: one CD
    // read, as before. Otherwise 128, 64, 32 KB, a few reads more. With not even
    // 32 KB this bank, and the ones after it, play mute (AO's `return 0`, the
    // soft refusal counted on the rn row), instead of ending the run.
    //   The window comes BEFORE SsVabOpenHead, as the bank did: a refusal leaves
    // no open head without its samples.
    {
        s32 winBytes = 0;
        u8** ppWin = Tethys_VbWindowAlloc(vabBodySize > 32768 ? vabBodySize : 32768, &winBytes);
        if (!ppWin)
        {
            return 0;
        }
        pSoundBlockInfo->field_8_vab_id = SsVabOpenHead_49CFB0(reinterpret_cast<VabHeader*>(pSoundBlockInfo->field_C_pVabHeader));
        if (pSoundBlockInfo->field_8_vab_id < 0 || pSoundBlockInfo->field_8_vab_id >= kMaxVabs)
        {
            ResourceManager::FreeResource_455550(ppWin);
            return 0; // the VDP1-tail overrun guard below, same policy
        }
        if (Tethys_TransBody_Streamed(pVabBodyFile, static_cast<s16>(pSoundBlockInfo->field_8_vab_id), *ppWin, winBytes))
        {
            Tethys_gSnd[8]++;
        }
        else
        {
            Tethys_gSnd[9]++; // a short read: those samples are silent, the rest plays
        }
        ResourceManager::FreeResource_455550(ppWin);
        SsVabTransCompleted_4FE060(SS_WAIT_COMPLETED);
        return 1;
    }
#else
    // Load the VB file data
    u8** ppVabBody = ResourceManager::Alloc_New_Resource_454F20(ResourceManager::Resource_VabBody, vabId, vabBodySize);
    if (!ppVabBody)
    {
        // Maybe filed due to OOM cause its huge, free the abe resources and try again
        if (!GetMidiVars()->sSnd_ReloadAbeResources())
        {
            GetMidiVars()->sSnd_ReloadAbeResources() = TRUE;
            // SATURN: at boot the VABs load before any Abe exists -- the
            // original derefs null here (crash class documented in
            // tools/converter/vab.py); the Reclaim below still runs.
            if (sActiveHero_507678)
            {
                sActiveHero_507678->Free_Resources_422870();
            }
        }

        // Compact/reclaim any other memory we can too
        ResourceManager::Reclaim_Memory_455660(0);

        // If it fails again there is no recovery, in either case caller will restore abes resources
        ppVabBody = ResourceManager::Alloc_New_Resource_454F20(ResourceManager::Resource_VabBody, vabId, vabBodySize);
        if (!ppVabBody)
        {
            return 0;
        }
    }

    sLvlArchive_4FFD60.Read_File_41BE40(pVabBodyFile, *ppVabBody);
    pSoundBlockInfo->field_8_vab_id = SsVabOpenHead_49CFB0(reinterpret_cast<VabHeader*>(pSoundBlockInfo->field_C_pVabHeader));
    // SATURN: a VH-declared id outside kMaxVabs would make TransBody index
    // the fixed VAG/entry tables out of bounds -- on Saturn those live in
    // the VDP1 VRAM tail, and the overrun lands in the FRAMEBUFFER with no
    // crash (S9 review).  Real data uses id 0 only (all 15 banks, docs/
    // AUDIO_VIDEO_PLAN.md 3.1; SATURN 450.ao.1 sized kMaxVabs to it), so with
    // the AO-only tables any other id now stops one call earlier, in
    // SsVabOpenHead, and arrives here as -1.
    if (pSoundBlockInfo->field_8_vab_id < 0 || pSoundBlockInfo->field_8_vab_id >= kMaxVabs)
    {
        ResourceManager::FreeResource_455550(ppVabBody);
        return 0;
    }
    SsVabTransBody_49D3E0(reinterpret_cast<VabBodyRecord*>(*ppVabBody), static_cast<s16>(pSoundBlockInfo->field_8_vab_id));
    SsVabTransCompleted_4FE060(SS_WAIT_COMPLETED);

    // Now the sound samples are loaded we don't need the VB data anymore
    ResourceManager::FreeResource_455550(ppVabBody);
    return 1;
#endif
}

EXPORT void CC SND_Load_VABS_477040(SoundBlockInfo* pSoundBlockInfo, s32 reverb)
{
    SoundBlockInfo* pSoundBlockInfoIter = pSoundBlockInfo;
    GetMidiVars()->sSnd_ReloadAbeResources() = FALSE;
    if (GetMidiVars()->sLastLoadedSoundBlockInfo() != reinterpret_cast<::SoundBlockInfo*>(pSoundBlockInfo))
    {
        SsUtReverbOff_4FE350();
        SsUtSetReverbDepth_4FE380(0, 0);
        SpuClearReverbWorkArea_4FA690(4);

        if (GetMidiVars()->sMonkVh_Vb().field_8_vab_id < 0)
        {
            SND_VAB_Load_476CB0(reinterpret_cast<SoundBlockInfo*>(&GetMidiVars()->sMonkVh_Vb()), 32);
        }

        GetMidiVars()->sLastLoadedSoundBlockInfo() = reinterpret_cast<::SoundBlockInfo*>(pSoundBlockInfo);

        s16 vabId = 0;
        while (SND_VAB_Load_476CB0(pSoundBlockInfoIter, vabId))
        {
            ++vabId;
            ++pSoundBlockInfoIter;
        }

        if (GetMidiVars()->sSnd_ReloadAbeResources())
        {
            ResourceManager::Reclaim_Memory_455660(0);
            Abe::Load_Basic_Resources_4228A0();
        }

        SsUtSetReverbDepth_4FE380(reverb, reverb);
        SsUtReverbOn_4FE340();
    }
}

// SATURN: P7 exit-FMV bank re-upload (AUDIO_VIDEO_PLAN §6.3).  After a Tier-2
// Cinepak movie the SGL 68K driver owned sound RAM, so every sample of the
// resident banks must be re-uploaded through the re-initialized SCSP backend.
// A naive re-load fails three ways: SND_Load_VABS_477040 no-ops on unchanged
// block info (:1153); a direct SND_VAB_Load_476CB0 re-runs
// Allocate_New_Locked_Resource and leaks one locked VH per movie (the bt832
// orphan class -- Allocate_New_Locked never reuses); and SsVabTransBody ticks
// the sequencer every 8 records into a half-uploaded bank.  This entry reuses
// the still-RESIDENT locked VH (field_C_pVabHeader survives Reclaim_Memory)
// and must run with all SEQs closed and sbDisableSeqs still set -- the
// caller (src/movie_cinepak.cxx) owns that ordering.
// SATURN 373.ao.1 -- THE BANK NOW STREAMS, BECAUSE IT NEVER FITTED.
//
// 368.ao.5 turned the VabBody refusal soft and that cured the BEGIN freeze,
// but the field capture read it straight back: RN t=VABB id0 sz481280 against
// cap937288 / us780748, i.e. 481,280 B asked with 156,540 B free.  The bank
// was refused twice and the level played mute.  Making the refusal survivable
// was right; it was never the whole repair.
//
// The bank does not have to be resident to be uploaded.  SsVabTransBody walks
// the .VB strictly FORWARD -- record i is {s32 len, s32 rate, u8 pcm[len]} at
// the running offset -- and each payload goes straight to sound RAM.  So a
// single sliding sector window is enough, and the heap transient becomes the
// WINDOW (32 KB) instead of the bank (481 KB).  Two consequences worth
// naming: it is level-resident-safe by construction, and it is the same code
// on cart and no-cart.
//
// Everything here below the reader is SsVabTransBody_49D3E0 (:981) verbatim
// except the byte source.  Keep them in step.
struct TethysVbStream final
{
    const LvlFileRecord* pRec;
    u8* pWin;
    s32 winBytes;  // capacity, floored to a whole number of 2048 B sectors
    s32 winStart;  // file offset of pWin[0]; -1 = nothing read yet
    s32 winFill;   // valid bytes in pWin
    s32 fileBytes;
    bool bad;
};

static bool CC TethysVbFill(TethysVbStream& s, s32 pos)
{
    const s32 base = pos & ~2047;
    if (base < 0 || base >= s.fileBytes)
    {
        s.bad = true;
        return false;
    }
    s32 want = s.fileBytes - base;
    if (want > s.winBytes)
    {
        want = s.winBytes;
    }
    const s32 sectors = want >> 11;
    if (sectors <= 0)
    {
        s.bad = true;
        return false;
    }
    CdlLOC loc = {};
    PSX_Pos_To_CdLoc_49B340(s.pRec->field_C_start_sector + sLvlArchive_4FFD60.field_4_cd_pos + (base >> 11), &loc);
    PSX_CD_File_Seek_49B670(2, &loc);
    // The RESULT is checked, unlike Read_File_41BE40 (:172), which only tests
    // FileIOWait -- and FileIOWait on Saturn only asks whether a handle exists
    // (cd_saturn.cxx:519).  A short or failed read would otherwise upload the
    // previous window's bytes as if they were this one's.
    if (PSX_CD_File_Read_49B8B0(sectors, s.pWin) <= 0 || PSX_CD_FileIOWait_49B900(0) == -1)
    {
        s.bad = true;
        return false;
    }
    s.winStart = base;
    s.winFill = sectors << 11;
    return true;
}

// Bytes readable at `pos` without another CD read.  0 means the stream is done
// or broken -- callers must re-read s.winStart AFTER this, the window moves.
static s32 CC TethysVbAvail(TethysVbStream& s, s32 pos)
{
    if (s.bad || pos < 0 || pos >= s.fileBytes)
    {
        return 0;
    }
    if (s.winStart < 0 || pos < s.winStart || pos >= s.winStart + s.winFill)
    {
        if (!TethysVbFill(s, pos))
        {
            return 0;
        }
    }
    return s.winStart + s.winFill - pos;
}

// Byte-at-a-time on purpose: a record header can straddle the window edge, and
// the explicit BE assembly is what a raw s32 deref gives on SH-2 anyway (the
// converter writes s32be, tools/converter/vab.py).  Two per record, ~250
// records: the cost is noise against the CD reads.
static bool CC TethysVbReadS32(TethysVbStream& s, s32 pos, s32* pOut)
{
    u32 v = 0;
    for (s32 k = 0; k < 4; k++)
    {
        if (TethysVbAvail(s, pos + k) <= 0)
        {
            return false;
        }
        v = (v << 8) | s.pWin[pos + k - s.winStart];
    }
    *pOut = static_cast<s32>(v);
    return true;
}

extern "C" s32 Tethys_SND_LoadChunk(void* pEntry, const void* pWaveData, s32 byteOffset, s32 byteLen);
extern "C" u32 Tethys_gSnd[10];

static bool CC Tethys_TransBody_Streamed(const LvlFileRecord* pRec, s16 vabId, u8* pWin, s32 winBytes)
{
    if (vabId < 0 || vabId >= kMaxVabs || !pRec || !pWin || winBytes < 2048)
    {
        return false;
    }
    VabHeader* pVabHeader = GetSpuApiVars()->spVabHeaders()[vabId];
    if (!pVabHeader)
    {
        return false;
    }
    const s32 vagCount = GetSpuApiVars()->sVagCounts()[vabId];

    TethysVbStream st = {};
    st.pRec = pRec;
    st.pWin = pWin;
    st.winBytes = winBytes & ~2047;
    st.winStart = -1;
    st.fileBytes = pRec->field_10_num_sectors << 11;

    s32 pos = 0;
    for (s32 i = 0; i < vagCount; i++)
    {
        SoundEntry* pEntry = &GetSpuApiVars()->sSoundEntryTable16().table[vabId][i];

        if (!(i & 7))
        {
            SsSeqCalledTbyT_49E9F0();
        }

        memset(pEntry, 0, sizeof(SoundEntry));

        s32 sampleLen = 0;
        s32 recRateRaw = 0;
        if (!TethysVbReadS32(st, pos, &sampleLen) || !TethysVbReadS32(st, pos + 4, &recRateRaw))
        {
            return false;
        }
        // The converter pins every payload length to a multiple of 4 so the
        // next header stays 4-aligned (vab.py, "misalignment = SH-2 address
        // error").  A walk that leaves that contract is not our bank -- stop,
        // never upload a guessed length.
        if (sampleLen < 0 || (sampleLen & 3) || pos + 8 + sampleLen > st.fileBytes)
        {
            return false;
        }

        if (sampleLen > 0)
        {
            const u8 unused_field = recRateRaw >= 0 ? 0 : 4;
            for (s32 prog = 0; prog < 128; prog++)
            {
                for (s32 tone = 0; tone < 16; tone++)
                {
                    auto pVag = &GetSpuApiVars()->sConvertedVagTable().table[vabId][prog][tone];
                    if (pVag->field_10_vag == i)
                    {
#ifdef TETHYS_SATURN
                        // SATURN (445.ao.3): keep the reverb bit SsVabOpenHead set.
                        pVag->field_C = static_cast<u8>((pVag->field_C & kTethysToneReverb) | unused_field);
#else
                        pVag->field_C = unused_field;
#endif

                        if (!(unused_field & 4) && !pVag->field_0_adsr_attack && pVag->field_6_adsr_release)
                        {
                            pVag->field_6_adsr_release = 0;
                        }
                    }
                }
            }

            const s32 recRate = recRateRaw >= 0 ? recRateRaw : -recRateRaw;
            if (!SND_New_492790(pEntry, sampleLen, recRate, 8u, 0))
            {
                s32 done = 0;
                while (done < sampleLen)
                {
                    const s32 at = pos + 8 + done;
                    s32 n = TethysVbAvail(st, at);
                    if (n <= 0)
                    {
                        return false;
                    }
                    if (n > sampleLen - done)
                    {
                        n = sampleLen - done;
                    }
                    // AFTER TethysVbAvail: the call may have moved the window.
                    if (Tethys_SND_LoadChunk(pEntry, st.pWin + (at - st.winStart), done, n) != 0)
                    {
                        return false;
                    }
                    done += n;
                }
            }
        }

        pos += 8 + sampleLen;
    }
    return true;
}

static void CC Tethys_Reload_One_Vab(SoundBlockInfo* pInfo, u8* pWin, s32 winBytes)
{
    if (!pInfo || !pInfo->field_C_pVabHeader || !pInfo->field_4_vab_body_name
        || pInfo->field_8_vab_id < 0 || pInfo->field_8_vab_id >= kMaxVabs)
    {
        return; // never loaded (e.g. MONK on a level without it): nothing to restore
    }
    LvlFileRecord* pVabBodyFile = sLvlArchive_4FFD60.Find_File_Record_41BED0(pInfo->field_4_vab_body_name);
    if (!pVabBodyFile)
    {
        return; // the VH-without-VB class (:1096)
    }
    // Reuse the resident locked VH -- the whole point of this entry.  Its
    // internal SsVabClose/SND_Free sweep is inert on the fresh SndState and
    // its SsSeqCalledTbyT call is gated off by sbDisableSeqs.  It must run
    // BEFORE the transfer: it is what fills spVabHeaders/sVagCounts.
    pInfo->field_8_vab_id = SsVabOpenHead_49CFB0(reinterpret_cast<VabHeader*>(pInfo->field_C_pVabHeader));
    if (pInfo->field_8_vab_id < 0 || pInfo->field_8_vab_id >= kMaxVabs)
    {
        return; // :1136 VDP1-tail overrun guard, verbatim policy
    }
    if (Tethys_TransBody_Streamed(pVabBodyFile, static_cast<s16>(pInfo->field_8_vab_id), pWin, winBytes))
    {
        Tethys_gSnd[8]++;
    }
    else
    {
        // A partial bank is not a fatal: SND_Load_Chunk keys every entry to
        // what actually landed, so the missing samples are silent and the rest
        // plays.  Counted, never silent -- the `v` field on the CK row.
        Tethys_gSnd[9]++;
    }
    SsVabTransCompleted_4FE060(SS_WAIT_COMPLETED);
}

// SATURN: see Tethys_Reload_One_Vab above.  MONK first, then the level chain
// (the walk shape of SND_Free_All_VABS, AE/Sound/Midi.cpp:147-155).
// sLastLoadedSoundBlockInfo is deliberately left untouched so the
// SND_Load_VABS no-op gate keeps suppressing duplicate full loads.
// SATURN 420.ao.1: the resource heap's capacity, for the affordability test in
// the reload below.  Declared here rather than in a header because that is this
// symbol's established shape -- src/main.cxx:78 and src/sys_saturn.cxx:329 each
// forward-declare it the same way, and it is deliberately a runtime value (cart
// mode raises it, Tethys_SetResHeapSize).
u32 Tethys_ResHeapSize();

// SATURN 449.ao.6: the window ladder of the reload below, shared with the level
// load (SND_VAB_Load_476CB0). Rungs: firstAsk, then 128, 64 and 32 KB; every rung
// but the 32 KB floor is skipped by arithmetic when the heap cannot hold it (the
// reason is in the reload's comment). The reload asks 128 KB first, as it always
// has; the level load asks for its whole bank.
static u8** CC Tethys_VbWindowAlloc(s32 firstAsk, s32* pWinBytes)
{
    s32 winBytes = firstAsk;
    while (true)
    {
        const u32 cap = Tethys_ResHeapSize();
        const u32 used = sManagedMemoryUsedSize_9F0E48;
        const bool affordable =
            cap >= used && (cap - used) >= static_cast<u32>(winBytes) + 16u;
        u8** ppWin = nullptr;
        if (affordable || winBytes <= 32768)
        {
            ppWin = ResourceManager::Alloc_New_Resource_ImplEx(
                ResourceManager::Resource_VabBody, 127, winBytes,
                false, ResourceManager::BlockAllocMethod::eFirstMatching,
                /*bReclaimOnFail*/ true, /*bFatalOnFail*/ false);
        }
        if (ppWin || winBytes <= 32768)
        {
            *pWinBytes = winBytes;
            return ppWin;
        }
        winBytes = winBytes > 131072 ? 131072 : (winBytes > 65536 ? 65536 : 32768);
    }
}

EXPORT void CC Tethys_SND_VAB_Reload_Saturn()
{
    // ONE window for the whole chain.  32 KB = 16 sectors: ~15 CD reads for a
    // 481 KB bank, all forward, so the pickup never seeks backwards.  Id 127 is
    // deliberately outside kMaxVabs (4, or 1 since 450.ao.1 without
    // TETHYS_AE_TABLES) -- this is scratch, not a bank.
    // SATURN 420.ao.1: ASK BIG FIRST, DEGRADE TO THE OLD SIZE.
    // This project's CD cost is FIXED PER READ -- 109.6 ms of protocol plus
    // ~304 KiB/s of transfer, measured on hardware -- so the only lever on a
    // strictly-forward stream is the NUMBER of reads.  RFSNDFX.VB is 479,680 B:
    // 15 reads at 32 KB (~3.18 s), 4 at 128 KB (~1.98 s).  That is 1.2 s off
    // every movie exit for zero resident bytes, because the window is scratch
    // that is freed three lines below.
    // The moment is favourable, and that is read rather than hoped: movie_cinepak
    // .cxx returns the borrowed 139,728 B block BEFORE calling RestoreScspBackend,
    // so the heap has exactly that much room when this runs.  When it does not,
    // each failed ask costs one compaction (bReclaimOnFail) and we fall back --
    // 32 KB is the floor and the floor is today's shipped behaviour.
    // AN UNAFFORDABLE RUNG IS SKIPPED BY ARITHMETIC, NEVER BY A FAILED ALLOC --
    // and that is the whole safety of asking big.  Alloc_New_Resource_ImplEx
    // with bReclaimOnFail does not merely return null: it compacts, and if any
    // sticky resource is held it calls Tethys_ReleaseStickyResources and compacts
    // TWICE more (ResourceManager.cpp:2620-2640).  Those pins are worth ~100 KB
    // of CD re-reads on the following screen, so a failed 128 KB probe would
    // trade them away for a window we were never going to get -- on exactly the
    // tight screens where the movie borrow itself was refused (field captures put
    // the free space as low as 824 B).  The test mirrors, to the byte, the one
    // Tethys_MovieBorrowHeap makes before borrowing (ResourceManager.cpp:427).
    //
    // The 32 KB floor stays an UNCONDITIONAL attempt: it is the size this
    // function has always asked for, and its soft-null path is already the
    // shipped behaviour. (449.ao.6: the loop moved into Tethys_VbWindowAlloc.)
    s32 winBytes = 0;
    u8** ppWin = Tethys_VbWindowAlloc(131072, &winBytes);
    if (!ppWin)
    {
        return; // counted on the rn row; the level stays mute, as in 368.ao.5
    }

    Tethys_Reload_One_Vab(reinterpret_cast<SoundBlockInfo*>(&GetMidiVars()->sMonkVh_Vb()), *ppWin, winBytes);
    SoundBlockInfo* pIter = reinterpret_cast<SoundBlockInfo*>(GetMidiVars()->sLastLoadedSoundBlockInfo());
    while (pIter && pIter->field_0_vab_header_name)
    {
        Tethys_Reload_One_Vab(pIter, *ppWin, winBytes);
        pIter++;
    }

    ResourceManager::FreeResource_455550(ppWin);
}

EXPORT void CC SND_Load_Seqs_477AB0(OpenSeqHandleAE* pSeqTable, const char_type* bsqFileName)
{
    SND_Load_Seqs_Impl(
        reinterpret_cast<::OpenSeqHandle*>(pSeqTable),
        bsqFileName);
}

EXPORT s16 CC SND_SEQ_Play_477760(SeqId idx, s32 repeatCount, s16 volLeft, s16 volRight)
{
    const auto ret = SND_SEQ_PlaySeq_4CA960(static_cast<u16>(idx), static_cast<s16>(repeatCount), 1); // TODO ??

    OpenSeqHandle* pOpenSeq = &GetMidiVars()->sSeqDataTable()[static_cast<u16>(idx)];

    // Clamp vol
    s16 clampedVolLeft = volLeft;
    if (clampedVolLeft <= 10)
    {
        clampedVolLeft = 10;
    }
    else
    {
        if (clampedVolLeft >= 127)
        {
            clampedVolLeft = 127;
        }
    }

    s16 clampedVolRight = volRight;
    if (clampedVolRight <= 10)
    {
        clampedVolRight = 10;
    }
    else
    {
        if (clampedVolRight >= 127)
        {
            clampedVolRight = 127;
        }
    }

    // Can happen in the board room as there is no music
    if (pOpenSeq->field_A_id_seqOpenId != -1)
    {
        SsSeqSetVol_4FDAC0(pOpenSeq->field_A_id_seqOpenId, clampedVolLeft, clampedVolRight);
    }
    return ret;
}

static ::SfxDefinition ToAeSfxDef(const SfxDefinition* sfxDef)
{
    ::SfxDefinition aeDef = {};
    aeDef.field_0_block_idx = static_cast<s8>(sfxDef->field_0_block_idx);
    aeDef.field_1_program = static_cast<s8>(sfxDef->field_4_program);
    aeDef.field_2_note = static_cast<s8>(sfxDef->field_8_note);
    aeDef.field_3_default_volume = static_cast<s8>(sfxDef->field_C_default_volume);
    aeDef.field_4_pitch_min = sfxDef->field_E_pitch_min;
    aeDef.field_6_pitch_max = sfxDef->field_10_pitch_max;
    return aeDef;
}

EXPORT s32 CC SFX_SfxDefinition_Play_477330(const SfxDefinition* sfxDef, s16 volLeft, s16 volRight, s16 pitch_min, s16 pitch_max)
{
    const ::SfxDefinition aeDef = ToAeSfxDef(sfxDef);
    return SFX_SfxDefinition_Play_4CA700(&aeDef, volLeft, volRight, pitch_min, pitch_max);
}

EXPORT s32 CC SFX_SfxDefinition_Play_4770F0(const SfxDefinition* sfxDef, s32 vol, s32 pitch_min, s32 pitch_max)
{
    const ::SfxDefinition aeDef = ToAeSfxDef(sfxDef);
    return SFX_SfxDefinition_Play_4CA420(&aeDef, static_cast<s16>(vol), static_cast<s16>(pitch_min), static_cast<s16>(pitch_max));
}

EXPORT void CC SND_Init_Real_476E40()
{
}

EXPORT void CC SND_Init_476E40()
{
    SetSpuApiVars(&sAoSpuVars);
    SetMidiApiVars(&sAoMidiVars);

    GetSoundAPI().SND_Load = SND_Load_492F40;
    GetSoundAPI().SND_PlayEx = SND_PlayEx_493040;
    GetSoundAPI().SND_Get_Buffer_Status = SND_Get_Buffer_Status_491D40;
    GetSoundAPI().SND_Stop_Sample_At_Idx = SND_Stop_Sample_At_Idx_493570;
    GetSoundAPI().SND_Buffer_Set_Frequency2 = SND_Buffer_Set_Frequency_493820;

    // SND_Buffer_Set_Frequency1 SND_Buffer_Set_Frequency_493790

    SND_Init_4CA1F0();
    SND_Restart_SetCallBack(SND_Restart_476340);
    SND_StopAll_SetCallBack(SND_StopAll_4762D0);
}

EXPORT void CC SND_StopAll_4762D0()
{
    MusicController::EnableMusic_443900(0);

    if (sBackgroundMusic_seq_id_4CFFF8 >= 0)
    {
        SND_Seq_Stop_477A60(static_cast<SeqId>(sBackgroundMusic_seq_id_4CFFF8));
    }

    SND_Reset_Ambiance_4765E0();
    SND_Stop_All_Seqs_4774D0();

    for (s32 i = 0; i < gBaseGameObject_list_9F2DF0->Size(); i++)
    {
        BaseGameObject* pObj = gBaseGameObject_list_9F2DF0->ItemAt(i);
        if (!pObj)
        {
            break;
        }

        if (!pObj->field_6_flags.Get(BaseGameObject::eDead_Bit3))
        {
            pObj->VStopAudio();
        }
    }

    SsUtAllKeyOff_49EDE0(0);
}

} // namespace AO
