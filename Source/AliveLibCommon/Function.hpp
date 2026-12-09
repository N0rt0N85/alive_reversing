#pragma once

#include <type_traits>
#include "logger.hpp"
#include "../AliveLibCommon/FunctionFwd.hpp"

#ifdef _MSC_VER

    #if _WIN64
        #define NOT_IMPLEMENTED()                   \
            {                                       \
                static bool __done__ = false;       \
                if (!__done__)                      \
                {                                   \
                    __done__ = true;                \
                    LOG_WARNING("Not implemented"); \
                }                                   \
            }
    #else
        #define NOT_IMPLEMENTED()                                                                                                                                 \
            {                                                                                                                                                     \
                const static auto __kAddr__ = __FUNCTION__ "\0" __FUNCDNAME__;                                                                                    \
                __asm push eax __asm mov eax, __kAddr__ __asm pop eax __asm nop __asm nop __asm nop __asm nop __asm int 3 __asm nop __asm nop __asm nop __asm nop \
            }                                                                                                                                                     \
            static bool __done__ = false;                                                                                                                         \
            if (!__done__)                                                                                                                                        \
            {                                                                                                                                                     \
                __done__ = true;                                                                                                                                  \
                LOG_WARNING("Not implemented");                                                                                                                   \
            }
    #endif


    #if _WIN64
        #define STDLIB_FUNCTION()
    #else
        // Stdlib functions are marked as not implemented even though they are implemented. This is so that in the real game in the injection dll
        // we call the games stdlib function due to being marked as not implemented. Then in the standalone exe we have to run whatever impl we have which
        // is a forward call to the matching stdlib function. We use this instead of NOT_IMPLEMENTED() to highlite this odd corner case and so that we do not
        // get log spam about stdlib functions not being implemented.
        #define STDLIB_FUNCTION()                                                                                                                                     \
            {                                                                                                                                                         \
                const static auto __kAddr__ = __FUNCTION__ "\0" __FUNCDNAME__;                                                                                        \
                if (RunningAsInjectedDll())                                                                                                                           \
                {                                                                                                                                                     \
                    __asm push eax __asm mov eax, __kAddr__ __asm pop eax __asm nop __asm nop __asm nop __asm nop __asm int 3 __asm nop __asm nop __asm nop __asm nop \
                }                                                                                                                                                     \
            }
    #endif

    #if _WIN64
        #define AE_IMPLEMENTED()
    #else
        // Similar to STDLIB_FUNCTION but calls AE funcs
        #define AE_IMPLEMENTED()                                                                                                                                      \
            {                                                                                                                                                         \
                const static auto __kAddr__ = __FUNCTION__ "\0" __FUNCDNAME__;                                                                                        \
                if (RunningAsInjectedDll())                                                                                                                           \
                {                                                                                                                                                     \
                    __asm push eax __asm mov eax, __kAddr__ __asm pop eax __asm nop __asm nop __asm nop __asm nop __asm int 3 __asm nop __asm nop __asm nop __asm nop \
                }                                                                                                                                                     \
            }
    #endif

#else
    #define NOT_IMPLEMENTED()                   \
        {                                       \
            static bool __done__ = false;       \
            if (!__done__)                      \
            {                                   \
                __done__ = true;                \
                LOG_WARNING("Not implemented"); \
            }                                   \
        }
    #define STDLIB_FUNCTION()


    #define AE_IMPLEMENTED()               \
        {                                  \
            static bool __logged = false;  \
            if (!__logged)                 \
            {                              \
                __logged = true;           \
                LOG_INFO("Using AE code"); \
            }                              \
        }
#endif


#ifdef TETHYS_SATURN
// SATURN: no AliveVar registry (each one is a std::vector push_back running
// before main) and no RunningAsInjectedDll() ternary (dynamic init of ~700
// globals = crt0-order hazard on SH-2). Plain statically-initialized
// definitions; same declared types so extern declarations still match.
#define ALIVE_ARY(Redirect, Addr, TypeName, Size, VarName, ...) \
    TypeName LocalArray_##VarName[Size] = __VA_ARGS__;          \
    TypeName* VarName = &LocalArray_##VarName[0]

#define ALIVE_ARY_SIZEOF(VarName) sizeof(LocalArray_##VarName)

#define ALIVE_PTR(Redirect, Addr, TypeName, VarName, Value) \
    TypeName LocalPtr_##VarName = Value;                    \
    std::remove_pointer<TypeName>::type* VarName = LocalPtr_##VarName

#define ALIVE_VAR(Redirect, Addr, TypeName, VarName, Value) \
    TypeName LocalVar_##VarName = Value;                    \
    TypeName& VarName = LocalVar_##VarName
#else
#define ALIVE_ARY(Redirect, Addr, TypeName, Size, VarName, ...)                                                                             \
    TypeName LocalArray_##VarName[Size] = __VA_ARGS__;                                                                                      \
    AliveVar Var_##VarName(#VarName, Addr, sizeof(LocalArray_##VarName), std::is_pointer<TypeName>::value, std::is_const<TypeName>::value); \
    TypeName* VarName = (Redirect && RunningAsInjectedDll()) ? reinterpret_cast<TypeName*>(Addr) : &LocalArray_##VarName[0]

#define ALIVE_ARY_SIZEOF(VarName) sizeof(LocalArray_##VarName)

// Only use this for pointers to arrays until it can be changed to ALIVE_ARY (so this is only used when the array size is not yet known)
#define ALIVE_PTR(Redirect, Addr, TypeName, VarName, Value)                                                                               \
    TypeName LocalPtr_##VarName = Value;                                                                                                  \
    AliveVar Var_##VarName(#VarName, Addr, sizeof(LocalPtr_##VarName), std::is_pointer<TypeName>::value, std::is_const<TypeName>::value); \
    std::remove_pointer<TypeName>::type* VarName = (Redirect && RunningAsInjectedDll()) ? reinterpret_cast<TypeName>(Addr) : LocalPtr_##VarName

#define ALIVE_VAR(Redirect, Addr, TypeName, VarName, Value)                                                                               \
    TypeName LocalVar_##VarName = Value;                                                                                                  \
    AliveVar Var_##VarName(#VarName, Addr, sizeof(LocalVar_##VarName), std::is_pointer<TypeName>::value, std::is_const<TypeName>::value); \
    TypeName& VarName = (Redirect && RunningAsInjectedDll()) ? *reinterpret_cast<TypeName*>(Addr) : LocalVar_##VarName
#endif


void CheckVars();

#ifdef _MSC_VER
class ScopedDetour
{
public:
    template <class T, class Y>
    ScopedDetour(T src, Y dst)
    {
        mReal = reinterpret_cast<PVOID>(src);
        mDst = reinterpret_cast<PVOID>(dst);
        Construct();
    }

    ~ScopedDetour();

private:
    void Construct();

    static void DoDetour(bool attach, PVOID* ppPointer, PVOID detour);

    void* mReal;
    void* mDst;
};

#define SCOPED_REDIRECT(real, stub) ScopedDetour real##_scoped(real, stub)
#else
#define SCOPED_REDIRECT(real, stub)
#endif

extern bool gVTableHack;

void SetVTable(void* thisPtr, u32 vTable);

class DisableVTableHack
{
public:
    DisableVTableHack();

    ~DisableVTableHack();
};

#if defined(TETHYS_SATURN) && defined(TETHYS_GAME_AE)
// SATURN (503.ae.1): EXODDUS' BRAIN TABLES KEEP NO NAME. fnName is read only
// by LOG_INFO (Slog.cpp, the "Old brain =" line), which compiles to nothing on
// Saturn (logger.hpp), and by lines left commented out upstream; the tables
// themselves stay, SetBrain/BrainIs and the save code read mOurFn and
// mOriginal. The constructor takes the name and drops it, so the tables keep
// their upstream text, the literals are never emitted and each row loses its
// pointer. Measured on the objects (503.ae.1 against relive 5f1bbbf1b): 1,742 B
// of names (Slig 783, FlyingSlig 399, Paramite 206, Glukkon 120, CrawlingSlig
// 120, Scrab 114) and 82 rows x 4 B; Slog's and Fleech's tables were already
// dropped by the compiler. The names of the four zone classes were resident
// (merged strings stay out of the zone, tools/ae/ae_zone.py), so the HWRAM image
// gives back 1,958 B, and the zone its tables' 112 B.
// A line that still reads fnName fails to compile instead of reading nothing.
template <class T>
struct BrainFunctionData final
{
    constexpr BrainFunctionData(T ourFn = nullptr, u32 original = 0, const char_type* /*fnName*/ = nullptr)
        : mOurFn(ourFn), mOriginal(original)
    {
    }

    T mOurFn;
    u32 mOriginal;
};
#else
template <class T>
struct BrainFunctionData final
{
    T mOurFn;
    u32 mOriginal;
    const char_type* fnName;
};
#endif

#if _WIN32 || !_WIN64
template <class BrainFunctionType, class BrainTable>
inline const BrainFunctionData<BrainFunctionType>& GetOriginalFn(BrainFunctionType fn, const BrainTable& table)
{
    // If not running as standalone set the address to be
    // the address of the real function rather than the reimpl as the real
    // game code compares the function pointer addresses (see IsBrain(x)).
    for (const auto& addrPair : table)
    {
        if (addrPair.mOurFn == fn || memcmp(&addrPair.mOriginal, &fn, sizeof(u32)) == 0)
        {
            return addrPair;
        }
    }
    LOG_ERROR("Couldn't find brain in the brain table!");
    abort();
}
#endif

template <class BrainFunctionType, class BrainTable>
inline bool BrainIs(BrainFunctionType fn, BrainFunctionType& brainVar, const BrainTable& table)
{
#if _WIN32 || !_WIN64
    if (RunningAsInjectedDll())
    {
        const u32 actualAddressToUse = GetOriginalFn(fn, table).mOriginal;
        BrainFunctionType hack = nullptr;
        memcpy(&hack, &actualAddressToUse, sizeof(u32));
        return hack == brainVar;
    }
#endif
    return brainVar == fn;
}

template <class BrainFunctionType, class BrainTable>
void SetBrain(BrainFunctionType fn, BrainFunctionType& brainVar, const BrainTable& table)
{
#if _WIN32 || !_WIN64
    if (RunningAsInjectedDll())
    {
        const u32 actualAddressToUse = GetOriginalFn(fn, table).mOriginal;
        // Hack to overwrite the member function pointer bytes with arbitrary data
        memcpy(&brainVar, &actualAddressToUse, sizeof(u32));
        return;
    }
#endif
    brainVar = fn;
}
