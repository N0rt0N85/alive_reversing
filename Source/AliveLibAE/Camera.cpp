#include "stdafx.h"
#include "Camera.hpp"
#include "ResourceManager.hpp"

Camera::Camera()
{
}

void Camera::ctor_480DD0()
{
    field_0.ctor_40CA60(3);
#ifdef TETHYS_SATURN
    // SATURN 491.ae.1: EVERY FLAG STARTS AT ZERO. Upstream clears bit 0 only, on
    // memory nobody zeroed (ae_new places the object on a fresh malloc and
    // Camera::Camera() is empty), which was harmless while bit 0 was the only
    // bit ever read. Bit 3 (value 8) now says "the record of this camera
    // carries FG1 chunks" and bit 2 (value 4) "their sources went back to the
    // heap" (Map.cpp, Tethys_ReleaseFg1Sources): they must not start at
    // whatever the allocator left. Oddysee's ctor already writes 0
    // (AliveLibAO/ScreenManager.cpp, Camera::ctor_4446E0).
    field_30_flags = 0;
#else
    field_30_flags &= ~1u;
#endif
    field_C_pCamRes = nullptr;
}

void Camera::dtor_480E00()
{
    ResourceManager::FreeResource_49C330(field_C_pCamRes);

    DynamicArrayIter iter = {};
    iter.field_0_pDynamicArray = &field_0;
    iter.field_4_idx = 0;
    while (iter.field_4_idx < field_0.Size())
    {
        u8** pItem = field_0.ItemAt(iter.field_4_idx);
        iter.field_4_idx = iter.field_4_idx + 1;
        if (!pItem)
        {
            break;
        }
        ResourceManager::FreeResource_49C330(pItem);
        iter.Remove_At_Iter_40CCA0();
    }

    field_0.dtor_40CAD0();
}

void CC Camera::On_Loaded_480ED0(Camera* pCamera)
{
    pCamera->field_30_flags |= 1;
    pCamera->field_C_pCamRes = ResourceManager::GetLoadedResource_49C2A0(ResourceManager::Resource_Bits, pCamera->field_10_camera_resource_id, 1, 0);
}
