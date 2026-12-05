#pragma once

#include "BaseGameObject.hpp"
#include "../AliveLibCommon/FunctionFwd.hpp"
#include "Psx.hpp"
#include "AnimResources.hpp"
#include "Factory.hpp"

namespace AO {

class BaseAliveGameObject;
class Camera;
class LoadingFile;

EXPORT void CC Game_ShowLoadingIcon_445EB0();

// TODO Argument type is always Camera* ?
using TLoaderFn = void(CC*)(void*);

class ResourceManager final
{
public:
    enum ResourceType : u32
    {
        Resource_PBuf = 0x66754250,
        Resource_CHNK = 0x4B4E4843,
        Resource_DecompressionBuffer = 0x66754244,
        Resource_VLC = 0x20434C56,
        Resource_Animation = 0x6D696E41,
        Resource_VabHeader = 0x48424156,
        Resource_VabBody = 0x42424156,
        Resource_Font = 0x746E6F46,
        Resource_Path = 0x68746150,
        Resource_Palt = 0x746C6150,
        Resource_FG1 = 0x20314746,
        Resource_Bits = 0x73746942,
        Resource_Blood = 0x64756C42,
        Resource_Sprx = 0x78727053,
        Resource_FntP = 0x50746E46,
        Resource_3DGibs = 0x65444433,
        Resource_HintFly = 0x796C4648,
        Resource_Spline = 0x6e6c7053,
        Resource_Wave = 0x65766157,
        Resource_Free = 0x65657246,
        Resource_Pend = 0x646E6550,
        Resource_End = 0x21646E45,
        Resource_Plbk = 0x6B626C50,
        Resource_Play = 0x79616C50,
    };

    enum ResourceHeaderFlags : s16
    {
        eLocked = 0x1,
        eOnlyAHeader = 0x2,
        eNeverFree = 0x4
    };

    struct Header final
    {
        u32 field_0_size;
        s16 field_4_ref_count;
        s16 field_6_flags;
        u32 field_8_type;
        u32 field_C_id;
    };
    ALIVE_ASSERT_SIZEOF(Header, 0x10);

    struct ResourcesToLoadList_Entry final
    {
        u32 field_0_type;
        u32 field_4_res_id;
    };
    ALIVE_ASSERT_SIZEOF(ResourcesToLoadList_Entry, 0x8);

    // TODO: Replace/combine with CompileTimeResourceList when everything is decompiled
    struct ResourcesToLoadList final
    {
        s32 field_0_count;
        ResourcesToLoadList_Entry field_4_items[1];
    };
    ALIVE_ASSERT_SIZEOF(ResourcesToLoadList, 12);

    struct ResourceManager_FilePartRecord final
    {
        s32 field_0_type;
        s32 field_4_res_id;
        Camera* field_8_pCamera;
    };
    ALIVE_ASSERT_SIZEOF(ResourceManager_FilePartRecord, 0xc);

    class ResourceManager_FileRecord final
    {
    public:
        void dtor_447510()
        {
            field_10_file_sections_dArray.dtor_404440();
        }

        const char_type* field_0_fileName;
        ResourcesToLoadList* field_4_pResourcesToLoadList;
        u32 field_8_type;
        u32 field_C_resourceId;
        DynamicArrayT<ResourceManager_FilePartRecord> field_10_file_sections_dArray;
        LoadingFile* field_1C_pGameObjFileRec;
    };
    ALIVE_ASSERT_SIZEOF(ResourceManager_FileRecord, 0x20);

    struct ResourceHeapItem final
    {
        u8* field_0_ptr;
        ResourceHeapItem* field_4_pNext;
    };
    ALIVE_ASSERT_SIZEOF(ResourceHeapItem, 0x8);

    enum BlockAllocMethod : s32
    {
        eFirstMatching = 0,
        eNearestMatching = 1,
        eLastMatching = 2
    };

    static EXPORT s32 CC SEQ_HashName_454EA0(const char_type* seqFileName);

    EXPORT static void CC Init_454DA0();

    static ResourceHeapItem* Push_List_Item();

    static void Pop_List_Item(ResourceHeapItem* pListItem);

    static ResourceHeapItem* Split_block(ResourceHeapItem* pItem, s32 size);

    static EXPORT void CC On_Loaded_446C10(ResourceManager_FileRecord* pLoaded);

    // SATURN: blockBytes = byte-size of the loaded file block (sectors<<11), so
    // the chunk walk can be bounded POSITIONALLY to the block instead of by the
    // now-huge kResHeapSize (cart heap) -- see the guard in the .cpp. Default 0
    // preserves the original size-relative backstop for any other caller.
    static EXPORT s16 CC Move_Resources_To_DArray_455430(u8** ppRes, DynamicArrayT<u8*>* pArray, u32 blockBytes = 0);

    // SATURN (bt828): bReclaimOnFail=false -> best-effort (no Reclaim_Memory
    // compaction, no fatal); returns null if it doesn't fit existing free space.
    // SATURN (ao262.2): bFatalOnFail SPLIT OUT OF bReclaimOnFail, because those
    // are two different decisions and conflating them made a whole class of
    // recovery code unreachable. Several callers are written to survive a null
    // -- Animation's three decompression-buffer sites each skip the frame or
    // fail the init -- but they allocate through the fataling path, so their
    // guard can never run: on the 1 MB no-cart heap the game dies where it was
    // designed to drop a frame. (With the 4 MB cart the alloc fits, which is
    // exactly why this only ever showed up without one.) Passing
    // bReclaimOnFail=true, bFatalOnFail=false keeps the compaction retry -- it
    // is worth trying, the caller's fallback is visibly degraded -- and returns
    // null instead of killing the run. Only use it where the null path is
    // PROVEN safe: Blood.cpp derefs field_E8_pResBuf outside its own guard
    // (:179, :243), so it stays fatal rather than trading a fatal for a wild
    // deref.
    // SATURN (ao262.3): the EX form is a NEW declaration, not a changed one, and
    // that is deliberate. This Makefile does not track header dependencies, so
    // adding a parameter to Alloc_New_Resource_Impl silently left ~170 stale
    // objects calling the old 6-arg signature -- the link failed on
    // ParticleBurst::ctor. Adding an overload keeps every unrebuilt object
    // linkable; only the TUs that actually call the EX form get recompiled.
    static u8** Alloc_New_Resource_Impl(u32 type, u32 id, u32 size, bool locked, BlockAllocMethod allocType, bool bReclaimOnFail = true);
    static u8** Alloc_New_Resource_ImplEx(u32 type, u32 id, u32 size, bool locked, BlockAllocMethod allocType, bool bReclaimOnFail, bool bFatalOnFail);

    static EXPORT u8** CC Alloc_New_Resource_454F20(u32 type, u32 id, u32 size);

    static EXPORT u8** CC Allocate_New_Block_454FE0(u32 sizeBytes, BlockAllocMethod allocMethod);

    static EXPORT s16 CC FreeResource_Impl_4555B0(u8* handle);

    static EXPORT void CC Increment_Pending_Count_4557A0();

    static EXPORT void CC Decrement_Pending_Count_4557B0();

    static EXPORT s32 CC Is_Resources_Pending_4557C0();

    static EXPORT void CC WaitForPendingResources_41EA60(BaseGameObject* pObj);

    static EXPORT void CC Reclaim_Memory_455660(u32 sizeToReclaim);

    static EXPORT s16 CC FreeResource_455550(u8** ppRes);

    static EXPORT void CC LoadResource_446C90(const char_type* pFileName, u32 type, u32 resourceId, LoadMode loadMode, s16 bDontLoad = FALSE);


    static EXPORT u8** CC GetLoadedResource_4554F0(u32 type, u32 resourceId, s16 addUseCount, s16 bLock);

    static void CheckResourceIsLoaded(u32 type, AOResourceID resourceId);
    static void CheckResourceIsLoaded(u32 type, std::initializer_list<AOResourceID>& resourceIds);

    static EXPORT void CC LoadingLoop_41EAD0(s16 bShowLoadingIcon);

    static s16 CC LoadResourceFileWrapper(const char_type* filename, Camera* pCam);

    static EXPORT s16 CC LoadResourceFile_455270(const char_type* filename, Camera* pCam, BlockAllocMethod allocMethod = BlockAllocMethod::eFirstMatching);

    static EXPORT u8** CC Allocate_New_Locked_Resource_454F80(u32 type, u32 id, u32 size);

    static EXPORT void CC Set_Header_Flags_4557D0(u8** ppRes, s16 flags);

    static EXPORT void CC Clear_Header_Flags_4557F0(u8** ppRes, s16 flags);

    template <class T, class Y>
    static EXPORT LoadingFile* CC LoadResourceFile(const char_type* pFileName, T pOnLoadFn, Y* pOnLoadFnArgument, Y* pCamera2 = nullptr)
    {
        // TODO: Change the camera types to void*'s
        return LoadResourceFile_4551E0(pFileName, reinterpret_cast<TLoaderFn>(pOnLoadFn), reinterpret_cast<Camera*>(pOnLoadFnArgument), reinterpret_cast<Camera*>(pCamera2));
    }

    static EXPORT LoadingFile* CC LoadResourceFile_4551E0(const char_type* pFileName, TLoaderFn fnOnLoad, Camera* pCamera1, Camera* pCamera2);

    static EXPORT void CC Free_Resource_Of_Type_455810(u32 type);

    static EXPORT void CC Free_Resources_For_Camera_447170(Camera* pCamera);

    static EXPORT void CC LoadResourcesFromList_446E80(const char_type* pFileName, ResourcesToLoadList* pList, LoadMode loadMode, s16);

    static EXPORT Header* CC Get_Header_455620(u8** ppRes);

#ifdef TETHYS_SATURN
    // SATURN round 5: sector-stream a .CAM from CD -- Bits payload straight to
    // VDP2 (never heaped), FG1/Anim chunks fabricated on the heap. Replaces
    // the async LoadingFile route for camera backgrounds (Map::Load_Path_Items)
    // so the 72-111 KB whole-file staging never competes with the flip's
    // working set on the 1,024,000 B heap (round-4 wedge).
    //
    // SATURN (bt817): bitsOnly re-drives the VDP2 NBG1 background ONLY (palette +
    // pixels, no FG1/Anim heap chunks). Same-screen death->respawn reuses the
    // resident camera (Create_Camera_445BE0 keeps field_30_flags bit0 set), so
    // Load_Path_Items skips the normal stream and the background is never
    // re-uploaded -> black screen. Re-pushing FG1/Anim into the already-populated
    // field_0_array would double-free in Camera::dtor, hence Bits-only.
    //
    // SATURN 485.ao.1: bRefillFg1 (with bitsOnly) also fabricates the FG1 chunks
    // again and stops at the first chunk past them. Map::GoTo_Camera_445050
    // hands the FG1 sources back to the heap once the FG1 objects are built
    // (Tethys_ReleaseFg1Sources, Map.cpp), so a reused camera no longer holds
    // them and Create_FG1s_4447D0 needs them once more. Anim chunks are never
    // touched: the reused camera still owns them. Only that caller may ask for
    // it, and only for a camera whose field_30_flags carry bit 2 (value 4).
    static void CC Tethys_StreamCamFile(Camera* pCamera, bool bitsOnly = false, bool bRefillFg1 = false);
    static void CC Tethys_PrefetchCamFile(const char_type* pName); // SATURN 446.ao.8
#endif
};

ALIVE_VAR_EXTERN(s16, bHideLoadingIcon_5076A0);
ALIVE_VAR_EXTERN(s32, loading_ticks_5076A4);
ALIVE_VAR_EXTERN(s32, gFilesPending_507714);
ALIVE_VAR_EXTERN(s16, bLoadingAFile_50768C);
ALIVE_VAR_EXTERN(DynamicArrayT<ResourceManager::ResourceManager_FileRecord>*, ObjList_5009E0);

ALIVE_VAR_EXTERN(u32, sManagedMemoryUsedSize_9F0E48);
ALIVE_VAR_EXTERN(u32, sPeakedManagedMemUsage_9F0E4C);

} // namespace AO
