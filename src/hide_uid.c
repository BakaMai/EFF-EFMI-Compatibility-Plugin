// ============================================================================
// EFF-EFMI-Compatibility-Plugin (hide_uid.c) v1.3.0
// https://github.com/BakaMai/EFF-EFMI-Compatibility-Plugin
// ============================================================================
// Coexistence bridge, live UID/Name hider & engine-level Force LOD0 locker for
// Arknights: Endfield running DX11 + EFMI (XXMI / 3DMigoto) + EFF:
//   1) Fixes EFF's [Ins] popup control panel crash (0xC0000005 in dcomp.dll
//      SetContent caused by 3DMigoto wrapping CreateSwapChainForComposition as
//      HackerSwapChain) by isolating eff.dll's dedicated UI thread via
//      3DMigoto's native per-thread hooking_quirk_protection fast-path.
//   2) Protects 3DMigoto's res_width / res_height from being overwritten by
//      EFF's 604x640 DirectComposition SwapChain, preventing in-game Mod GUI
//      menus from blowing up in scale.
//   3) Provides a 3-layer engine-level Force LOD0 locker (Off / Character & NPC
//      Only / Global All-Scene Ultra + distant BeyondCloth & facial morph keepalive)
//      to eliminate EFMI distant low-poly downgrades and LOD2 character vanishing.
//   4) Provides a 3-layer IL2CPP UID / Name hider with a unified single-page
//      pure Win32 + DWM + GDI [HOME] GUI control panel (zero DX11, zero SwapChain,
//      zero WndProc hook) hardened for marathon 24h+ sessions.
// ============================================================================

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "MinHook.h"
#include "applepie_mgr.h"
#include "ini_config.h"
#include "gui_panel.h"

// ============================================================================
// Globals & Non-Blocking Logging
// ============================================================================

static HMODULE          g_hSelfModule    = NULL;
static HANDLE           g_hLogFile       = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_logLock;
static CRITICAL_SECTION g_saveIniLock;
static int              g_logLockReady   = 0;
static int              g_saveLockReady  = 0;

HWND                    g_gameHwnd       = NULL;
static DWORD            g_mainThreadId   = 0;
volatile LONG           g_hookDisabled   = 0;

static wchar_t          g_iniPath[MAX_PATH] = {0};
static wchar_t          g_logPath[MAX_PATH] = {0};

static void Log(const char* fmt, ...) {
    if (g_hLogFile == INVALID_HANDLE_VALUE || !g_logLockReady) return;
    EnterCriticalSection(&g_logLock);

    SYSTEMTIME st;
    GetLocalTime(&st);
    char buf[2048];
    int prefix = snprintf(buf, sizeof(buf) - 4, "[%02d:%02d:%02d.%03d] ",
                          st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    if (prefix < 0) prefix = 0;

    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf + prefix, sizeof(buf) - (size_t)prefix - 4, fmt, args);
    va_end(args);
    if (len < 0) len = 0;

    size_t total = (size_t)prefix + (size_t)len;
    if (total > sizeof(buf) - 3) total = sizeof(buf) - 3;
    buf[total++] = '\r';
    buf[total++] = '\n';
    buf[total]   = '\0';

    // WriteFile goes straight to the OS kernel file cache (survives process crashes)
    // without issuing synchronous FlushFileBuffers hardware/minifilter stalls.
    DWORD written = 0;
    WriteFile(g_hLogFile, buf, (DWORD)total, &written, NULL);
    LeaveCriticalSection(&g_logLock);
}

static void InitModulePaths(HMODULE hMod) {
    wchar_t dllPath[MAX_PATH] = {0};
    if (!GetModuleFileNameW(hMod, dllPath, MAX_PATH)) {
        wcscpy(g_iniPath, L"plugin\\hide_uid.ini");
        wcscpy(g_logPath, L"plugin\\hide_uid_log.txt");
        return;
    }
    wchar_t* slash = wcsrchr(dllPath, L'\\');
    if (!slash) slash = wcsrchr(dllPath, L'/');
    if (slash) *(slash + 1) = L'\0';
    else dllPath[0] = L'\0';

    _snwprintf(g_iniPath, MAX_PATH - 1, L"%shide_uid.ini", dllPath);
    _snwprintf(g_logPath, MAX_PATH - 1, L"%shide_uid_log.txt", dllPath);
}

// ============================================================================
// Optional Applepie v1 Metadata Export (harmless, zero overhead)
// ============================================================================

static AP_PluginInfo g_pluginInfo = {
    APPLEPIE_PLUGIN_API_VERSION,
    "EFF-EFMI Compatibility, UID Hider & Force LOD0",
    "DX11 EFF/3DMigoto bridge + live UID/Card hider + 3-mode Force LOD0 control panel",
    "plugin\\hide_uid.ini",
    0
};

__declspec(dllexport) AP_PluginInfo* AP_GetPluginInfo(void) {
    return &g_pluginInfo;
}

// ============================================================================
// IL2CPP API Exports
// ============================================================================

#define IL2CPP_DECL(ret, name, ...) \
    typedef ret (*t_##name)(__VA_ARGS__); \
    static t_##name p_##name = NULL

IL2CPP_DECL(void*,       il2cpp_domain_get, void);
IL2CPP_DECL(void*,       il2cpp_thread_attach, void*);
IL2CPP_DECL(void,        il2cpp_thread_detach, void*);
IL2CPP_DECL(void**,      il2cpp_domain_get_assemblies, void*, size_t*);
IL2CPP_DECL(void*,       il2cpp_assembly_get_image, void*);
IL2CPP_DECL(void*,       il2cpp_class_from_name, void*, const char*, const char*);
IL2CPP_DECL(void*,       il2cpp_class_get_parent, void*);
IL2CPP_DECL(void*,       il2cpp_class_get_method_from_name, void*, const char*, int);
IL2CPP_DECL(uint32_t,    il2cpp_method_get_flags, void*, uint32_t*);
IL2CPP_DECL(void*,       il2cpp_class_get_field_from_name, void*, const char*);
IL2CPP_DECL(void*,       il2cpp_class_get_fields, void*, void**);
IL2CPP_DECL(const char*, il2cpp_field_get_name, void*);
IL2CPP_DECL(size_t,      il2cpp_field_get_offset, void*);
IL2CPP_DECL(void,        il2cpp_field_static_get_value, void*, void*);
IL2CPP_DECL(void*,       il2cpp_runtime_invoke, void*, void*, void**, void**);
IL2CPP_DECL(void*,       il2cpp_object_unbox, void*);
IL2CPP_DECL(void*,       il2cpp_string_new, const char*);
IL2CPP_DECL(uint32_t,    il2cpp_gchandle_new, void*, int);
IL2CPP_DECL(uint32_t,    il2cpp_gchandle_new_weakref, void*, int);
IL2CPP_DECL(void,        il2cpp_gchandle_free, uint32_t);
IL2CPP_DECL(void*,       il2cpp_gchandle_get_target, uint32_t);

#undef IL2CPP_DECL

static HMODULE g_hGameAssembly = NULL;

// Resolved IL2CPP MethodInfo* and offsets
static void*  g_methodGameObjectSetActive              = NULL;
static void*  g_methodGameObjectGetActiveSelf          = NULL;
static void*  g_methodGameObjectGetActiveInHierarchy   = NULL;
static void*  g_methodGameObjectGetTransform           = NULL;
static void*  g_methodGameObjectFind                   = NULL;
static void*  g_methodComponentGetGameObject           = NULL;
static void*  g_methodComponentGetTransform            = NULL;
static void*  g_methodObjectGetName                    = NULL;
static void*  g_methodTransformGetParent               = NULL;
static void*  g_methodTransformFind                    = NULL;
static void*  g_methodTMPSetText                       = NULL;
static void*  g_methodTMPSetMaxVisibleChars            = NULL;
static void*  g_methodSetAllDirty                      = NULL;
static void*  g_methodForceMeshUpdate2                 = NULL;
static void*  g_methodForceMeshUpdate0                 = NULL;
static void*  g_methodRebuild                          = NULL;
static void*  g_methodGraphicGetCanvasRenderer         = NULL;
static void*  g_methodCanvasRendererSetCull            = NULL;
static void*  g_methodGenerateTextMesh                 = NULL;
static void*  g_methodCanvasWillRender                 = NULL;
static void*  g_methodEventSystemUpdate                = NULL;
static void*  g_methodInternalApplicationQuit          = NULL;

static size_t g_offsetCachedPtr                        = 0x10;
static size_t g_offsetMaxVisibleCharacters             = (size_t)-1;
static size_t g_offsetHavePropertiesChanged            = (size_t)-1;

// Active config flags (shared with gui_panel.h via atomic InterlockedExchange)
volatile LONG g_uidHidden        = 1;
volatile LONG g_pingHidden       = 0;
volatile LONG g_menuUidHidden    = 1;
volatile LONG g_menuNameHidden   = 0;
volatile LONG g_cardUidHidden    = 1;
volatile LONG g_cardNameHidden   = 1;
volatile LONG g_fixEffPanel      = 1;
volatile LONG g_lodMode          = LOD_MODE_OFF;
volatile LONG g_keepFarClothFace = 1;

static volatile LONG g_configRevision     = 1;
static LONG          g_appliedRevision    = 0;
static volatile LONG g_lodRevision        = 1;
static LONG          g_appliedLodRevision = 0;
static int           g_lodHooksArmed      = 0;
static int           g_watermarkSynced    = 0;
static int           g_generateMeshHooked = 0;

// Native function pointers extracted from MethodInfo->methodPointer (offset 0)
typedef struct MethodInfoPrefix {
    void* methodPointer;
} MethodInfoPrefix;

typedef void  (*tTMPSetText)(void* self, void* value, void* methodInfo);
typedef void  (*tTMPVoidMethod)(void* self, void* methodInfo);
typedef void  (*tCanvasWillRender)(void* arg0, void* arg1);
typedef void  (*tIl2CppShutdown)(void);
typedef void  (*tAppQuit)(void* methodInfo);

static tTMPSetText       g_origSetText             = NULL;
static tTMPVoidMethod    g_origGenerateTextMesh    = NULL;
static tCanvasWillRender g_origCanvasWillRender    = NULL;
static tTMPVoidMethod    g_origEventSystemUpdate   = NULL;
static tIl2CppShutdown   g_origIl2CppShutdown      = NULL;
static tAppQuit          g_origAppQuit             = NULL;

// Pre-allocated pinned Il2CppString* constants (created once at init; zero runtime string GC!)
static void*             g_cachedEmptyStr          = NULL;
static uint32_t          g_emptyStrHandle          = 0;

static void*             g_strWatermarkUidFull     = NULL;
static uint32_t          g_strWatermarkUidFullH    = 0;
static void*             g_strWatermarkPingFull    = NULL;
static uint32_t          g_strWatermarkPingFullH   = 0;
static void*             g_strWatermarkParent      = NULL;
static uint32_t          g_strWatermarkParentH     = 0;
static void*             g_strChildText            = NULL;
static uint32_t          g_strChildTextH           = 0;
static void*             g_strChildPingCon         = NULL;
static uint32_t          g_strChildPingConH        = 0;

// Watermark SetActive weak GCHandles (strictly accessed on Unity main thread only)
static uint32_t          g_uidTextHandle           = 0;
static uint32_t          g_uidPingHandle           = 0;
static int               g_uidTouchedByUs          = 0;
static int               g_pingTouchedByUs         = 0;
static ULONGLONG         g_nextWatermarkProbeTick  = 0;
static ULONGLONG         g_nextWindowCheckTick     = 0;

// Per-stage TLS bitmask guards (separate bits so PumpMainThreadSync -> ForceMeshUpdate
// NEVER blocks hkGenerateTextMesh from applying m_maxVisibleCharacters!)
#define TLS_BIT_PUMP          0x1u
#define TLS_BIT_GENMESH       0x2u
#define TLS_BIT_SETTEXT       0x4u
#define TLS_BIT_LOD_INTERNAL  0x8u

static DWORD g_tlsReentrySlot = TLS_OUT_OF_INDEXES;

static uintptr_t GetThreadHookMask(void) {
    if (g_tlsReentrySlot == TLS_OUT_OF_INDEXES) return 0;
    return (uintptr_t)TlsGetValue(g_tlsReentrySlot);
}

static void SetThreadHookBit(uintptr_t bit, int active) {
    if (g_tlsReentrySlot == TLS_OUT_OF_INDEXES) return;
    uintptr_t cur = (uintptr_t)TlsGetValue(g_tlsReentrySlot);
    if (active) cur |= bit;
    else        cur &= ~bit;
    TlsSetValue(g_tlsReentrySlot, (LPVOID)cur);
}

static void OnPanelConfigChanged(void) {
    InterlockedIncrement(&g_configRevision);
    InterlockedIncrement(&g_lodRevision);
    if (g_saveLockReady) {
        EnterCriticalSection(&g_saveIniLock);
        HideUidConfig snap;
        SnapshotGuiPanelConfig(&snap);
        SaveHideUidConfig(g_iniPath, &snap);
        LeaveCriticalSection(&g_saveIniLock);

        char hkBuf[64];
        FormatHotkeyChord(&snap.toggle_key, hkBuf, sizeof(hkBuf));
        Log("[GUI] Config updated -> lod=%d cloth=%d uid=%d ping=%d menu_uid=%d menu_name=%d card_uid=%d card_name=%d key=%s lang=%s",
            snap.lod_mode, snap.keep_far_cloth_face,
            snap.hide_uid, snap.hide_ping, snap.hide_menu_uid, snap.hide_menu_name,
            snap.hide_card_uid, snap.hide_card_name, hkBuf, snap.language ? "en" : "zh");
    }
}

// ============================================================================
// GCHandle & Hardware-Protected Memory Helpers (SEH + VirtualQuery Page Guard)
// ============================================================================

static uint32_t NewWeakGcHandle(void* obj) {
    if (!obj || g_hookDisabled) return 0;
    if (p_il2cpp_gchandle_new_weakref) {
        return p_il2cpp_gchandle_new_weakref(obj, 0);
    }
    if (p_il2cpp_gchandle_new) {
        return p_il2cpp_gchandle_new(obj, 0);
    }
    return 0;
}

static uint32_t NewPinnedStaticStrHandle(const char* utf8, void** outStr) {
    if (outStr) *outStr = NULL;
    if (!utf8 || !p_il2cpp_string_new || !p_il2cpp_gchandle_new) return 0;
    void* s = p_il2cpp_string_new(utf8);
    if (!s) return 0;
    uint32_t h = p_il2cpp_gchandle_new(s, 0);
    if (outStr) *outStr = s;
    return h;
}

static void FreeGcHandleSafe(uint32_t* ioHandle) {
    if (ioHandle && *ioHandle) {
        uint32_t h = *ioHandle;
        *ioHandle = 0;
        if (!g_hookDisabled && p_il2cpp_gchandle_free) {
            p_il2cpp_gchandle_free(h);
        }
    }
}

static void* GetGcHandleTarget(uint32_t handle) {
    if (!handle || g_hookDisabled || !p_il2cpp_gchandle_get_target) return NULL;
    return p_il2cpp_gchandle_get_target(handle);
}

static int IsValidUserPtr(const void* p, size_t bytes) {
    uintptr_t addr = (uintptr_t)p;
    if (addr < 0x10000u) return 0;
    if (addr > 0x00007FFFFFFEFFFFull) return 0;
    if (bytes > (0x00007FFFFFFEFFFFull - addr) + 1u) return 0;
    return 1;
}

#if !(defined(_MSC_VER) && !defined(__clang__))
static int IsCommittedMemoryRange(const void* p, size_t bytes, int requireWrite) {
    if (!IsValidUserPtr(p, bytes)) return 0;
    if (bytes == 0) return 1;
    uintptr_t cur = (uintptr_t)p;
    uintptr_t end = cur + bytes;
    if (end < cur) return 0;

    const DWORD readMask  = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                            PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    const DWORD writeMask = PAGE_READWRITE | PAGE_WRITECOPY |
                            PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    const DWORD reqMask   = requireWrite ? writeMask : readMask;

    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery((LPCVOID)cur, &mbi, sizeof(mbi)) == 0) return 0;
        if (mbi.State != MEM_COMMIT) return 0;
        if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
        if ((mbi.Protect & reqMask) == 0) return 0;
        uintptr_t regionEnd = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        if (regionEnd <= cur) return 0;
        cur = regionEnd;
    }
    return 1;
}
#endif

static int SafeReadPtr(const void* addr, uintptr_t* outVal) {
    if (outVal) *outVal = 0;
    if (!IsValidUserPtr(addr, sizeof(uintptr_t))) return 0;
#if defined(_MSC_VER) && !defined(__clang__)
    __try {
        uintptr_t v = *(const uintptr_t*)addr;
        if (outVal) *outVal = v;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
#else
    if (!IsCommittedMemoryRange(addr, sizeof(uintptr_t), 0)) return 0;
    uintptr_t v = *(const uintptr_t*)addr;
    if (outVal) *outVal = v;
    return 1;
#endif
}

static int SafeReadInt32(const void* addr, int32_t* outVal) {
    if (outVal) *outVal = 0;
    if (!IsValidUserPtr(addr, sizeof(int32_t))) return 0;
#if defined(_MSC_VER) && !defined(__clang__)
    __try {
        int32_t v = *(const int32_t*)addr;
        if (outVal) *outVal = v;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
#else
    if (!IsCommittedMemoryRange(addr, sizeof(int32_t), 0)) return 0;
    int32_t v = *(const int32_t*)addr;
    if (outVal) *outVal = v;
    return 1;
#endif
}

static int SafeReadUInt8(const void* addr, uint8_t* outVal) {
    if (outVal) *outVal = 0;
    if (!IsValidUserPtr(addr, sizeof(uint8_t))) return 0;
#if defined(_MSC_VER) && !defined(__clang__)
    __try {
        uint8_t v = *(const uint8_t*)addr;
        if (outVal) *outVal = v;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
#else
    if (!IsCommittedMemoryRange(addr, sizeof(uint8_t), 0)) return 0;
    uint8_t v = *(const uint8_t*)addr;
    if (outVal) *outVal = v;
    return 1;
#endif
}

static int SafeWriteInt32(void* addr, int32_t val) {
    if (!IsValidUserPtr(addr, sizeof(int32_t))) return 0;
#if defined(_MSC_VER) && !defined(__clang__)
    __try {
        *(volatile LONG*)addr = (LONG)val;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
#else
    if (!IsCommittedMemoryRange(addr, sizeof(int32_t), 1)) return 0;
    *(volatile LONG*)addr = (LONG)val;
    return 1;
#endif
}

static int SafeWriteUInt8(void* addr, uint8_t val) {
    if (!IsValidUserPtr(addr, sizeof(uint8_t))) return 0;
#if defined(_MSC_VER) && !defined(__clang__)
    __try {
        *(volatile uint8_t*)addr = val;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
#else
    if (!IsCommittedMemoryRange(addr, sizeof(uint8_t), 1)) return 0;
    *(volatile uint8_t*)addr = val;
    return 1;
#endif
}

static int SafeCopyWideChars(const wchar_t* src, wchar_t* dst, size_t count) {
    size_t bytes = count * sizeof(wchar_t);
    if (!IsValidUserPtr(src, bytes)) return 0;
#if defined(_MSC_VER) && !defined(__clang__)
    __try {
        memcpy(dst, src, bytes);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
#else
    if (!IsCommittedMemoryRange(src, bytes, 0)) return 0;
    memcpy(dst, src, bytes);
    return 1;
#endif
}

static uintptr_t GetUnityCachedPtr(const void* unityObj) {
    if (!IsValidUserPtr(unityObj, g_offsetCachedPtr + sizeof(uintptr_t))) return 0;
    uintptr_t klass = 0;
    if (!SafeReadPtr(unityObj, &klass)) return 0;
    if (!IsValidUserPtr((const void*)klass, sizeof(void*))) return 0;
    uintptr_t cachedPtr = 0;
    if (!SafeReadPtr((const char*)unityObj + g_offsetCachedPtr, &cachedPtr)) return 0;
    if (!IsValidUserPtr((const void*)cachedPtr, sizeof(void*))) return 0;
    return cachedPtr;
}

static int IsUnityObjectAlive(const void* unityObj) {
    return GetUnityCachedPtr(unityObj) != 0;
}

static int ReadIL2CppString(const void* str, char* buf, int bufSz) {
    if (!str || !buf || bufSz <= 1) {
        if (buf && bufSz > 0) buf[0] = '\0';
        return -1;
    }
    int32_t len = 0;
    if (!SafeReadInt32((const char*)str + 16, &len)) {
        buf[0] = '\0';
        return -1;
    }
    if (len <= 0 || len > 512) {
        buf[0] = '\0';
        return -1;
    }
    wchar_t localChars[513];
    const wchar_t* chars = (const wchar_t*)((const char*)str + 20);
    if (!SafeCopyWideChars(chars, localChars, (size_t)len)) {
        buf[0] = '\0';
        return -1;
    }
    localChars[len] = L'\0';
    int n = WideCharToMultiByte(CP_UTF8, 0, localChars, len, buf, bufSz - 1, NULL, NULL);
    if (n <= 0) {
        buf[0] = '\0';
        return -1;
    }
    buf[n] = '\0';
    return n;
}

// SafeInvoke executes inside GameAssembly.dll's MSVC try/catch(Il2CppExceptionWrapper),
// guaranteeing managed exceptions NEVER unwind our C stack or wedge TLS flags!
static void* SafeInvoke(void* method, void* obj, void** params, int* outHadException) {
    if (outHadException) *outHadException = 0;
    if (!method || !p_il2cpp_runtime_invoke || g_hookDisabled) return NULL;
    void* exc = NULL;
    void* res = p_il2cpp_runtime_invoke(method, obj, params, &exc);
    if (exc) {
        if (outHadException) *outHadException = 1;
        return NULL;
    }
    return res;
}

static int SafeUnboxBool(void* boxedBool, int fallback) {
    if (!boxedBool || !p_il2cpp_object_unbox) return fallback;
    void* ptr = p_il2cpp_object_unbox(boxedBool);
    uint8_t b = 0;
    if (!SafeReadUInt8(ptr, &b)) return fallback;
    return b != 0;
}

// ============================================================================
// Component Classification & Lock-Free Main-Thread Seen-Table + Weak Cache
// ============================================================================
// IMPORTANT THREADING INVARIANT:
//   g_seenTable and g_compCache are ONLY read or modified on g_mainThreadId!
//   Every hook checks `GetCurrentThreadId() == g_mainThreadId` BEFORE entering,
//   eliminating all SRWLOCKs and preventing any lock-order inversion with
//   IL2CPP's Boehm GC Stop-The-World (SuspendThread).

typedef enum HideType {
    HT_NONE           = 0,
    HT_MENU_UID       = 1,
    HT_MENU_NAME      = 2,
    HT_CARD_UID       = 3,
    HT_CARD_NAME      = 4,
    HT_WATERMARK_UID  = 5,
    HT_WATERMARK_PING = 6
} HideType;

#define SEEN_EMPTY        0
#define SEEN_NON_TARGET  -1

typedef struct SeenEntry {
    uintptr_t compAddr;  // Integer key ONLY -- NEVER dereferenced!
    uintptr_t cachedPtr;
    int       tag;       // SEEN_EMPTY (0), SEEN_NON_TARGET (-1), or (int)HideType (1..6)
} SeenEntry;

#define SEEN_TABLE_CAP 4096
static SeenEntry g_seenTable[SEEN_TABLE_CAP];
static uint32_t  g_seenEvictCursor = 0;

typedef struct CachedComp {
    uintptr_t compKey;        // Last observed address key ONLY -- NEVER dereferenced directly!
    uintptr_t cachedPtr;
    HideType  type;
    uint32_t  gchandle;       // Weak GCHandle to TMP_Text (returns NULL once GC collects UI)
    uint32_t  origTextHandle; // Weak GCHandle to original Il2CppString*
    int       origMaxVisible;
} CachedComp;

#define COMP_CACHE_CAP 64
static CachedComp g_compCache[COMP_CACHE_CAP];

static int IsHideActive(HideType t) {
    switch (t) {
        case HT_MENU_UID:       return g_menuUidHidden != 0;
        case HT_MENU_NAME:      return g_menuNameHidden != 0;
        case HT_CARD_UID:       return g_cardUidHidden != 0;
        case HT_CARD_NAME:      return g_cardNameHidden != 0;
        case HT_WATERMARK_UID:  return g_uidHidden != 0;
        case HT_WATERMARK_PING: return g_pingHidden != 0;
        default:                return 0;
    }
}

static uint32_t HashCompPair(uintptr_t compAddr, uintptr_t cachedPtr) {
    uint64_t x = ((uint64_t)compAddr >> 4) ^ ((uint64_t)cachedPtr * 11400714819323198485ull);
    x ^= x >> 33;
    return (uint32_t)x;
}

static int LookupSeenComp(const void* comp, uintptr_t cachedPtr, HideType* outType) {
    uintptr_t compAddr = (uintptr_t)comp;
    uint32_t base = HashCompPair(compAddr, cachedPtr) & (SEEN_TABLE_CAP - 1);
    for (uint32_t probe = 0; probe < 4; probe++) {
        const SeenEntry* e = &g_seenTable[(base + probe) & (SEEN_TABLE_CAP - 1)];
        if (e->compAddr == compAddr && e->cachedPtr == cachedPtr && e->tag != SEEN_EMPTY) {
            if (e->tag > 0 && outType) {
                *outType = (HideType)e->tag;
            }
            return e->tag;
        }
    }
    return SEEN_EMPTY;
}

static void RecordSeenComp(uintptr_t compAddr, uintptr_t cachedPtr, int tag) {
    uint32_t base = HashCompPair(compAddr, cachedPtr) & (SEEN_TABLE_CAP - 1);
    uint32_t targetSlot = base;
    int foundSlot = 0;

    for (uint32_t probe = 0; probe < 4; probe++) {
        uint32_t idx = (base + probe) & (SEEN_TABLE_CAP - 1);
        if ((g_seenTable[idx].compAddr == compAddr && g_seenTable[idx].cachedPtr == cachedPtr) ||
            g_seenTable[idx].tag == SEEN_EMPTY) {
            targetSlot = idx;
            foundSlot = 1;
            break;
        }
    }

    if (!foundSlot) {
        // NEVER dereference historical compAddr pointers in g_seenTable (Boehm GC may
        // have unmapped their 4KB pages after hours of play!). Prefer overwriting any
        // non-target slot, or round-robin if all 4 slots hold target tags.
        int foundNonTarget = 0;
        for (uint32_t probe = 0; probe < 4; probe++) {
            uint32_t idx = (base + probe) & (SEEN_TABLE_CAP - 1);
            if (g_seenTable[idx].tag <= 0) {
                targetSlot = idx;
                foundNonTarget = 1;
                break;
            }
        }
        if (!foundNonTarget) {
            targetSlot = (base + (g_seenEvictCursor++ & 3u)) & (SEEN_TABLE_CAP - 1);
        }
    }

    if (tag == SEEN_EMPTY) {
        g_seenTable[targetSlot].compAddr  = 0;
        g_seenTable[targetSlot].cachedPtr = 0;
        g_seenTable[targetSlot].tag       = SEEN_EMPTY;
    } else {
        g_seenTable[targetSlot].compAddr  = compAddr;
        g_seenTable[targetSlot].cachedPtr = cachedPtr;
        g_seenTable[targetSlot].tag       = tag;
    }
}

static void ClearCachedCompEntry(int idx) {
    uintptr_t oldComp   = g_compCache[idx].compKey;
    uintptr_t oldCached = g_compCache[idx].cachedPtr;
    FreeGcHandleSafe(&g_compCache[idx].gchandle);
    FreeGcHandleSafe(&g_compCache[idx].origTextHandle);
    memset(&g_compCache[idx], 0, sizeof(CachedComp));
    if (oldComp && oldCached) {
        RecordSeenComp(oldComp, oldCached, SEEN_EMPTY);
    }
}

// Safely resolves a cached component via its Weak GCHandle without touching freed pages.
// Automatically purges the slot if the Unity object was destroyed or GC-collected.
static void* ResolveLiveCachedComp(int idx) {
    if (!g_compCache[idx].gchandle) return NULL;
    void* liveObj = GetGcHandleTarget(g_compCache[idx].gchandle);
    if (!liveObj || !IsUnityObjectAlive(liveObj)) {
        ClearCachedCompEntry(idx);
        return NULL;
    }
    g_compCache[idx].compKey = (uintptr_t)liveObj;
    return liveObj;
}

static int ReadCompMaxVisibleChars(const void* comp, int fallback) {
    if (!comp || g_offsetMaxVisibleCharacters == (size_t)-1) return fallback;
    int32_t v = 0;
    if (!SafeReadInt32((const char*)comp + g_offsetMaxVisibleCharacters, &v)) {
        return fallback;
    }
    return (v > 0) ? (int)v : fallback;
}

static void StoreCachedComp(void* comp, uintptr_t cachedPtr, HideType type, const char* debugName) {
    if (!comp || !cachedPtr || g_hookDisabled) return;

    int initialMaxVis = ReadCompMaxVisibleChars(comp, 99999);
    int freeIdx = -1;

    for (int i = 0; i < COMP_CACHE_CAP; i++) {
        void* existing = ResolveLiveCachedComp(i);
        if (existing) {
            if (existing == comp && g_compCache[i].cachedPtr == cachedPtr) {
                g_compCache[i].type = type;
                return;
            }
        } else if (freeIdx < 0) {
            freeIdx = i;
        }
    }

    if (freeIdx >= 0) {
        uint32_t h = NewWeakGcHandle(comp);
        if (h != 0) {
            g_compCache[freeIdx].compKey        = (uintptr_t)comp;
            g_compCache[freeIdx].cachedPtr      = cachedPtr;
            g_compCache[freeIdx].type           = type;
            g_compCache[freeIdx].gchandle       = h;
            g_compCache[freeIdx].origTextHandle = 0;
            g_compCache[freeIdx].origMaxVisible = initialMaxVis;

            // If a brand-new Watermark UID / Ping component just spawned (e.g. Login -> World),
            // wake up PumpMainThreadSync on the next frame to apply SetActive immediately!
            if (type == HT_WATERMARK_UID || type == HT_WATERMARK_PING) {
                g_watermarkSynced = 0;
                g_nextWatermarkProbeTick = 0;
            }

            Log("[HideUID] Tracked target TMP_Text: name='%s' type=%d comp=%p",
                debugName ? debugName : "?", (int)type, comp);
        }
    }
}

static void UpdateCachedOrigMaxVisible(const void* comp, uintptr_t cachedPtr, int maxVis) {
    if (maxVis <= 0) return;
    uintptr_t key = (uintptr_t)comp;
    for (int i = 0; i < COMP_CACHE_CAP; i++) {
        if (g_compCache[i].gchandle &&
            g_compCache[i].compKey == key &&
            g_compCache[i].cachedPtr == cachedPtr) {
            g_compCache[i].origMaxVisible = maxVis;
            break;
        }
    }
}

static int GetCachedOrigMaxVisible(const void* comp, uintptr_t cachedPtr) {
    uintptr_t key = (uintptr_t)comp;
    for (int i = 0; i < COMP_CACHE_CAP; i++) {
        if (g_compCache[i].gchandle &&
            g_compCache[i].compKey == key &&
            g_compCache[i].cachedPtr == cachedPtr &&
            g_compCache[i].origMaxVisible > 0) {
            return g_compCache[i].origMaxVisible;
        }
    }
    return 99999;
}

static void RecordOriginalCompText(void* comp, uintptr_t cachedPtr, void* strObj) {
    if (!comp || !strObj || strObj == g_cachedEmptyStr || g_hookDisabled) {
        return;
    }
    uintptr_t key = (uintptr_t)comp;
    for (int i = 0; i < COMP_CACHE_CAP; i++) {
        if (g_compCache[i].gchandle &&
            g_compCache[i].compKey == key &&
            g_compCache[i].cachedPtr == cachedPtr) {
            void* prev = GetGcHandleTarget(g_compCache[i].origTextHandle);
            if (prev != strObj) {
                FreeGcHandleSafe(&g_compCache[i].origTextHandle);
                g_compCache[i].origTextHandle = NewWeakGcHandle(strObj);
            }
            break;
        }
    }
}

enum IdentityAncestorFlag {
    IAF_PERSONAL_INFO = 1 << 0,
    IAF_WATCH_PANEL   = 1 << 1,
    IAF_TEXT_NODE     = 1 << 2,
    IAF_UID_PANEL     = 1 << 3,
    IAF_PING          = 1 << 4
};

static unsigned GetIdentityAncestorFlagsSafe(void* component) {
    if (!IsUnityObjectAlive(component) ||
        !g_methodComponentGetTransform || !g_methodTransformGetParent || !g_methodObjectGetName) {
        return 0;
    }

    unsigned flags = 0;
    void* cur = SafeInvoke(g_methodComponentGetTransform, component, NULL, NULL);
    for (int level = 0; IsUnityObjectAlive(cur) && level < 24; level++) {
        cur = SafeInvoke(g_methodTransformGetParent, cur, NULL, NULL);
        if (!IsUnityObjectAlive(cur)) break;

        void* nameStr = SafeInvoke(g_methodObjectGetName, cur, NULL, NULL);
        if (!nameStr) continue;
        char name[64];
        if (ReadIL2CppString(nameStr, name, sizeof(name)) <= 0) continue;

        if (strcmp(name, "PersonalInfoNode") == 0)
            flags |= IAF_PERSONAL_INFO;
        else if (strcmp(name, "WatchPanel") == 0)
            flags |= IAF_WATCH_PANEL;
        else if (strcmp(name, "TextNode") == 0)
            flags |= IAF_TEXT_NODE;
        else if (strcmp(name, "UIDPanelPanel") == 0)
            flags |= IAF_UID_PANEL;
        else if (strcmp(name, "PingCon") == 0)
            flags |= IAF_PING;
    }
    return flags;
}

static int IdentifyTargetComponent(void* component, HideType* outType, uintptr_t* outCachedPtr) {
    if (outType) *outType = HT_NONE;
    if (outCachedPtr) *outCachedPtr = 0;
    if (!component || g_hookDisabled) return 0;
    if (g_mainThreadId == 0 || GetCurrentThreadId() != g_mainThreadId) return 0;

    uintptr_t cachedPtr = GetUnityCachedPtr(component);
    if (cachedPtr == 0) return 0;
    if (outCachedPtr) *outCachedPtr = cachedPtr;

    int seen = LookupSeenComp(component, cachedPtr, outType);
    if (seen > 0) return 1;
    if (seen == SEEN_NON_TARGET) return 0;

    // Slow-path inspection runs ONCE per unique (comp, cachedPtr) on the Unity main thread
    // via SafeInvoke so managed exceptions are 100% caught inside GameAssembly.dll.
    if (!g_methodComponentGetGameObject || !g_methodObjectGetName) {
        return 0;
    }

    uintptr_t compAddr = (uintptr_t)component;
    void* go = SafeInvoke(g_methodComponentGetGameObject, component, NULL, NULL);
    if (!IsUnityObjectAlive(go)) {
        RecordSeenComp(compAddr, cachedPtr, SEEN_NON_TARGET);
        return 0;
    }

    void* nameStr = SafeInvoke(g_methodObjectGetName, go, NULL, NULL);
    char name[64];
    if (!nameStr || ReadIL2CppString(nameStr, name, sizeof(name)) <= 0) {
        RecordSeenComp(compAddr, cachedPtr, SEEN_NON_TARGET);
        return 0;
    }

    HideType matchedType = HT_MENU_UID;
    int matched = 0;

    if (strcmp(name, "ManagerNumber") == 0) {
        matchedType = HT_MENU_UID;
        matched = 1;
    } else if (strcmp(name, "ManagerName") == 0) {
        matchedType = HT_MENU_NAME;
        matched = 1;
    } else if (strcmp(name, "PlayerUidTxt") == 0) {
        matchedType = HT_CARD_UID;
        matched = 1;
    } else if (strcmp(name, "NameText") == 0 || strcmp(name, "NameTxt") == 0) {
        unsigned ancestors = GetIdentityAncestorFlagsSafe(component);
        if (ancestors & IAF_PERSONAL_INFO) {
            matchedType = HT_CARD_NAME;
            matched = 1;
        } else if (ancestors & IAF_WATCH_PANEL) {
            matchedType = HT_MENU_NAME;
            matched = 1;
        }
    } else if (strcmp(name, "Text") == 0 || strncmp(name, "Ping", 4) == 0 ||
               strcmp(name, "DelayText") == 0 || strcmp(name, "MsText") == 0) {
        unsigned ancestors = GetIdentityAncestorFlagsSafe(component);
        if ((ancestors & IAF_UID_PANEL) && (ancestors & IAF_PING)) {
            matchedType = HT_WATERMARK_PING;
            matched = 1;
        } else if (strcmp(name, "Text") == 0 &&
                   (ancestors & IAF_TEXT_NODE) && (ancestors & IAF_UID_PANEL) &&
                   !(ancestors & IAF_PING)) {
            matchedType = HT_WATERMARK_UID;
            matched = 1;
        }
    }

    if (matched) {
        RecordSeenComp(compAddr, cachedPtr, (int)matchedType);
        StoreCachedComp(component, cachedPtr, matchedType, name);
        if (outType) *outType = matchedType;
        return 1;
    }

    RecordSeenComp(compAddr, cachedPtr, SEEN_NON_TARGET);
    return 0;
}

// ============================================================================
// Layer 1 & Live State Sync: Main-Thread SetActive + Non-Destructive Mesh Sync
// ============================================================================

static int IsParentActiveInHierarchy(void* go) {
    if (!IsUnityObjectAlive(go)) return 0;
    if (!g_methodGameObjectGetTransform || !g_methodTransformGetParent ||
        !g_methodComponentGetGameObject || !g_methodGameObjectGetActiveInHierarchy) {
        return 1;
    }
    void* tr = SafeInvoke(g_methodGameObjectGetTransform, go, NULL, NULL);
    if (!IsUnityObjectAlive(tr)) return 0;
    void* parentTr = SafeInvoke(g_methodTransformGetParent, tr, NULL, NULL);
    if (!IsUnityObjectAlive(parentTr)) return 1;
    void* parentGo = SafeInvoke(g_methodComponentGetGameObject, parentTr, NULL, NULL);
    if (!IsUnityObjectAlive(parentGo)) return 0;
    int hadExc = 0;
    void* boxed = SafeInvoke(g_methodGameObjectGetActiveInHierarchy, parentGo, NULL, &hadExc);
    if (hadExc || !boxed) return 0;
    return SafeUnboxBool(boxed, 1);
}

static void* FindWatermarkTargetGo(void* sFull,
                                   void* sParent,
                                   void* sChild,
                                   HideType fallbackType) {
    // 1. Direct GameObject.Find(fullPath) when target is active (uses pre-pinned Il2CppString*)
    if (g_methodGameObjectFind && sFull) {
        void* args[1] = { sFull };
        void* go = SafeInvoke(g_methodGameObjectFind, NULL, args, NULL);
        if (IsUnityObjectAlive(go)) return go;
    }

    // 2. Parent GameObject.Find(parentPath) + Transform.Find(childName)
    //    Finds the child EVEN WHEN SetActive(false) made it inactive!
    if (g_methodGameObjectFind && g_methodGameObjectGetTransform &&
        g_methodTransformFind && g_methodComponentGetGameObject && sParent && sChild) {
        void* findArgs[1] = { sParent };
        void* parentGo = SafeInvoke(g_methodGameObjectFind, NULL, findArgs, NULL);
        if (IsUnityObjectAlive(parentGo)) {
            void* parentTr = SafeInvoke(g_methodGameObjectGetTransform, parentGo, NULL, NULL);
            if (IsUnityObjectAlive(parentTr)) {
                void* trArgs[1] = { sChild };
                void* childTr = SafeInvoke(g_methodTransformFind, parentTr, trArgs, NULL);
                if (IsUnityObjectAlive(childTr)) {
                    void* childGo = SafeInvoke(g_methodComponentGetGameObject, childTr, NULL, NULL);
                    if (IsUnityObjectAlive(childGo)) return childGo;
                }
            }
        }
    }

    // 3. Fallback via Weak-GCHandle tracked TMP_Text component in g_compCache
    if (g_methodComponentGetGameObject) {
        void* firstAliveGo = NULL;
        for (int i = 0; i < COMP_CACHE_CAP; i++) {
            if (!g_compCache[i].gchandle || g_compCache[i].type != fallbackType) continue;
            void* matchedComp = ResolveLiveCachedComp(i);
            if (!matchedComp) continue;

            if (fallbackType == HT_WATERMARK_UID) {
                void* go = SafeInvoke(g_methodComponentGetGameObject, matchedComp, NULL, NULL);
                if (IsUnityObjectAlive(go)) {
                    if (IsParentActiveInHierarchy(go)) return go;
                    if (!firstAliveGo) firstAliveGo = go;
                }
            } else if (fallbackType == HT_WATERMARK_PING &&
                       g_methodComponentGetTransform && g_methodTransformGetParent && g_methodObjectGetName) {
                void* cur = SafeInvoke(g_methodComponentGetTransform, matchedComp, NULL, NULL);
                for (int lvl = 0; IsUnityObjectAlive(cur) && lvl < 8; lvl++) {
                    void* nStr = SafeInvoke(g_methodObjectGetName, cur, NULL, NULL);
                    char nBuf[48];
                    if (nStr && ReadIL2CppString(nStr, nBuf, sizeof(nBuf)) > 0 &&
                        strcmp(nBuf, "PingCon") == 0) {
                        void* go = SafeInvoke(g_methodComponentGetGameObject, cur, NULL, NULL);
                        if (IsUnityObjectAlive(go)) {
                            if (IsParentActiveInHierarchy(go)) return go;
                            if (!firstAliveGo) firstAliveGo = go;
                        }
                        break;
                    }
                    cur = SafeInvoke(g_methodTransformGetParent, cur, NULL, NULL);
                }
            }
        }
        if (firstAliveGo) return firstAliveGo;
    }

    return NULL;
}

static int ApplyGoActiveIfNeeded(void* go, int wantVisible, const char* label) {
    if (!IsUnityObjectAlive(go) || !g_methodGameObjectSetActive) return 0;

    if (g_methodGameObjectGetActiveSelf) {
        int hadExc = 0;
        void* boxed = SafeInvoke(g_methodGameObjectGetActiveSelf, go, NULL, &hadExc);
        if (!hadExc && boxed) {
            int curActive = SafeUnboxBool(boxed, -1);
            if (curActive == (wantVisible ? 1 : 0)) {
                return 1;
            }
        }
    }

    uint8_t activeByte = wantVisible ? 1 : 0;
    void* args[1] = { &activeByte };
    int setExc = 0;
    SafeInvoke(g_methodGameObjectSetActive, go, args, &setExc);
    if (setExc) return 0;

    Log("[HideUID] SetActive(%s) applied to %s (%p)",
        wantVisible ? "true" : "false", label, go);
    return 1;
}

static int SetNodeActiveOnMainThread(uint32_t* ioHandle,
                                     void* sFull,
                                     void* sParent,
                                     void* sChild,
                                     HideType fallbackType,
                                     int wantVisible,
                                     const char* label) {
    if (g_hookDisabled || !g_methodGameObjectSetActive) return 0;

    void* go = GetGcHandleTarget(*ioHandle);

    // Discard stale handle if destroyed OR if its parent UIDPanelPanel was deactivated
    // (e.g. Login screen panel deactivated after entering the 3D game world)
    if (go && (!IsUnityObjectAlive(go) || !IsParentActiveInHierarchy(go))) {
        FreeGcHandleSafe(ioHandle);
        go = NULL;
    } else if (!go && *ioHandle) {
        FreeGcHandleSafe(ioHandle);
    }

    if (!go) {
        go = FindWatermarkTargetGo(sFull, sParent, sChild, fallbackType);
        if (!go) return 0;
        *ioHandle = NewWeakGcHandle(go);
    }

    return ApplyGoActiveIfNeeded(go, wantVisible, label);
}

static void RefreshSingleTMPComponent(void* comp, HideType type, int origMaxVisible, uint32_t origTextHandle) {
    if (!IsUnityObjectAlive(comp)) return;

    int hide = IsHideActive(type);
    int targetMaxVis = hide ? 0 : (origMaxVisible > 0 ? origMaxVisible : 99999);

    // 1. Hardware CanvasRenderer batch cull toggle (0-frame GPU visibility guarantee
    //    even if UIText skips SetMesh on 0-vertex mesh Info, without altering layout!)
    if (g_methodGraphicGetCanvasRenderer && g_methodCanvasRendererSetCull) {
        void* cr = SafeInvoke(g_methodGraphicGetCanvasRenderer, comp, NULL, NULL);
        if (IsUnityObjectAlive(cr)) {
            uint8_t cullVal = hide ? 1 : 0;
            void* cullArgs[1] = { &cullVal };
            SafeInvoke(g_methodCanvasRendererSetCull, cr, cullArgs, NULL);
        }
    }

    if (g_generateMeshHooked && g_offsetMaxVisibleCharacters != (size_t)-1) {
        // 2. Non-destructive live mesh update: m_text stays 100% intact!
        if (g_methodTMPSetMaxVisibleChars) {
            int32_t mvArg = (int32_t)targetMaxVis;
            void* args[1] = { &mvArg };
            SafeInvoke(g_methodTMPSetMaxVisibleChars, comp, args, NULL);
        } else {
            SafeWriteInt32((char*)comp + g_offsetMaxVisibleCharacters, (int32_t)targetMaxVis);
        }

        if (g_offsetHavePropertiesChanged != (size_t)-1) {
            SafeWriteUInt8((char*)comp + g_offsetHavePropertiesChanged, 1);
        }

        if (g_methodSetAllDirty) {
            SafeInvoke(g_methodSetAllDirty, comp, NULL, NULL);
        }

        if (g_methodForceMeshUpdate2) {
            uint8_t ignoreActive = 0;
            uint8_t forceReparse = 0;
            void* fmArgs[2] = { &ignoreActive, &forceReparse };
            SafeInvoke(g_methodForceMeshUpdate2, comp, fmArgs, NULL);
        } else if (g_methodForceMeshUpdate0) {
            SafeInvoke(g_methodForceMeshUpdate0, comp, NULL, NULL);
        } else if (g_methodRebuild) {
            int32_t preRenderStage = 3; // CanvasUpdate.PreRender
            void* rbArgs[1] = { &preRenderStage };
            SafeInvoke(g_methodRebuild, comp, rbArgs, NULL);
        }
    } else if (g_methodTMPSetText && g_cachedEmptyStr) {
        // Fallback only if GenerateTextMesh hook was unavailable
        if (hide) {
            void* args[1] = { g_cachedEmptyStr };
            SafeInvoke(g_methodTMPSetText, comp, args, NULL);
        } else {
            void* origStr = GetGcHandleTarget(origTextHandle);
            if (origStr) {
                void* args[1] = { origStr };
                SafeInvoke(g_methodTMPSetText, comp, args, NULL);
            }
        }
    }
}

static void RefreshCachedTextComponentsOnMainThread(void) {
    if (g_hookDisabled) return;

    int syncedCount = 0;
    for (int i = 0; i < COMP_CACHE_CAP; i++) {
        if (!g_compCache[i].gchandle) continue;
        void* comp = ResolveLiveCachedComp(i);
        if (!comp) continue;
        RefreshSingleTMPComponent(comp,
                                  g_compCache[i].type,
                                  g_compCache[i].origMaxVisible,
                                  g_compCache[i].origTextHandle);
        syncedCount++;
    }
    Log("[HideUID] Live-synced %d active TMP_Text components", syncedCount);
}

static void CheckWindowHealth(ULONGLONG now) {
    if (now >= g_nextWindowCheckTick) {
        g_nextWindowCheckTick = now + 250;
        if (g_gameHwnd && !IsWindow(g_gameHwnd)) {
            InterlockedExchange(&g_hookDisabled, 1);
        }
    }
}

// Pure-C zero-allocation health check on cached watermark handles.
// Avoids calling il2cpp_runtime_invoke (and boxing booleans on GC heap) every second!
static int AreSyncedWatermarkHandlesAlive(void) {
    if (g_uidHidden) {
        void* uidGo = GetGcHandleTarget(g_uidTextHandle);
        if (!uidGo || !IsUnityObjectAlive(uidGo)) return 0;
    }
    if (g_pingHidden) {
        void* pingGo = GetGcHandleTarget(g_uidPingHandle);
        if (!pingGo || !IsUnityObjectAlive(pingGo)) return 0;
    }
    return 1;
}

// ============================================================================
// 3-Layer Engine Force LOD0 Subsystem (Strictly Main-Thread Gated, Lock-Free)
// ============================================================================

#define HG_FORCE_LOD0_DISTANCE_BIAS 1.0e-7f
#define LOD_TRACK_RING_SIZE         256

typedef void    (*tLodVoidInstance)(void* self, const void* methodInfo);
typedef uint8_t (*tLodBoolInstance)(void* self, const void* methodInfo);
typedef void    (*tLodForceSetLod)(void* self, int32_t index, const void* methodInfo);
typedef void    (*tLodSyncSetting)(void* self, void* lodGroup, const void* methodInfo);
typedef void*   (*tLodStaticGetObj)(const void* methodInfo);
typedef float   (*tLodStaticGetFloat)(const void* methodInfo);
typedef void    (*tLodStaticSetFloat)(float val, const void* methodInfo);
typedef int32_t (*tLodStaticGetInt)(const void* methodInfo);
typedef void    (*tLodStaticSetInt)(int32_t val, const void* methodInfo);
typedef void    (*tLodSetArtTagBias)(int32_t artTag, float lodBias, const void* methodInfo);

typedef struct LodWeakRing {
    uint32_t handles[LOD_TRACK_RING_SIZE];
    size_t   cursor;
} LodWeakRing;

static LodWeakRing        g_lodRingModelComp         = {{0}, 0};
static LodWeakRing        g_lodRingViewPart          = {{0}, 0};
static LodWeakRing        g_lodRingNpcAvatar         = {{0}, 0};

static void*              g_miGetCurrentPipeline     = NULL;
static tLodStaticGetObj   g_fnGetCurrentPipeline     = NULL;
static void*              g_miEnableForceLOD0        = NULL;
static tLodVoidInstance   g_fnEnableForceLOD0        = NULL;
static void*              g_miDisableForceLOD0       = NULL;
static tLodVoidInstance   g_fnDisableForceLOD0       = NULL;
static void*              g_miSetArtTagLODBias       = NULL;
static tLodSetArtTagBias  g_fnSetArtTagLODBias       = NULL;
static void*              g_miSetParentLODBias       = NULL;
static tLodStaticSetFloat g_fnSetParentLODBias       = NULL;

static void*              g_miQualityGetLodBias      = NULL;
static tLodStaticGetFloat g_fnQualityGetLodBias      = NULL;
static void*              g_miQualitySetLodBias      = NULL;
static tLodStaticSetFloat g_fnQualitySetLodBias      = NULL;
static void*              g_miQualityGetMaxLod       = NULL;
static tLodStaticGetInt   g_fnQualityGetMaxLod       = NULL;
static void*              g_miQualitySetMaxLod       = NULL;
static tLodStaticSetInt   g_fnQualitySetMaxLod       = NULL;

static void*              g_miLodGroupForceLOD       = NULL;
static tLodForceSetLod    g_fnLodGroupForceLOD       = NULL;
static void*              g_miNpcLodGetIsCulled      = NULL;
static tLodBoolInstance   g_fnNpcLodGetIsCulled      = NULL;
static void*              g_miNpcLodGetIsLoaded      = NULL;
static tLodBoolInstance   g_fnNpcLodGetIsLoaded      = NULL;

static void*              g_miCheckGlobalSetting     = NULL;
static tLodBoolInstance   g_origCheckGlobalSetting   = NULL;
static void*              g_miRegisterArtTagBias     = NULL;
static tLodVoidInstance   g_origRegisterArtTagBias   = NULL;

static void*              g_miModelOnLoaded          = NULL;
static tLodVoidInstance   g_origModelOnLoaded        = NULL;
static void*              g_miModelForceSetLod       = NULL;
static tLodForceSetLod    g_origModelForceSetLod     = NULL;

static void*              g_miPartRecoverVis         = NULL;
static tLodVoidInstance   g_origPartRecoverVis       = NULL;
static void*              g_miPartForceSetLod        = NULL;
static tLodForceSetLod    g_origPartForceSetLod      = NULL;

static void*              g_miNpcSetUpLodCfg         = NULL;
static tLodVoidInstance   g_origNpcSetUpLodCfg       = NULL;
static void*              g_miNpcSyncLodSetting      = NULL;
static tLodSyncSetting    g_origNpcSyncLodSetting    = NULL;
static void*              g_miNpcForceSetLod         = NULL;
static tLodForceSetLod    g_origNpcForceSetLod       = NULL;
static void*              g_miCrowdCompForceSetLod   = NULL;
static tLodForceSetLod    g_origCrowdCompForceSetLod = NULL;
static void*              g_miCanUpdateCloth         = NULL;
static tLodBoolInstance   g_origCanUpdateCloth       = NULL;
static void*              g_miCanUpdateFace          = NULL;
static tLodBoolInstance   g_origCanUpdateFace        = NULL;

static int32_t            g_charArtTags[16]          = { 9, 10, 11, 12, 13, 14, 23, 30, 31 };
static size_t             g_charArtTagCount          = 9;
static int                g_savedQualityValid        = 0;
static float              g_savedQualityLodBias      = 1.0f;
static int32_t            g_savedQualityMaxLod       = 0;
static void*              g_lastSeenPipeline         = NULL;
static int                g_lodEverActivated         = 0;
static uint64_t           g_lockedModelCount         = 0;
static uint64_t           g_lockedNpcCount           = 0;

static int IsManagedObjectAlive(const void* obj) {
    if (!obj) return 0;
    uintptr_t klassPtr = 0;
    if (!SafeReadPtr(obj, &klassPtr) || !IsValidUserPtr((const void*)klassPtr, sizeof(void*))) {
        return 0;
    }
    return 1;
}

static void TrackLodObjectOnMainThread(LodWeakRing* ring, void* obj) {
    if (!obj || !p_il2cpp_gchandle_new_weakref || !p_il2cpp_gchandle_get_target) return;

    size_t emptySlot = (size_t)-1;
    for (size_t i = 0; i < LOD_TRACK_RING_SIZE; i++) {
        uint32_t h = ring->handles[i];
        if (!h) {
            if (emptySlot == (size_t)-1) emptySlot = i;
            continue;
        }
        void* target = GetGcHandleTarget(h);
        if (!target) {
            FreeGcHandleSafe(&ring->handles[i]);
            if (emptySlot == (size_t)-1) emptySlot = i;
        } else if (target == obj) {
            return;
        }
    }

    size_t slot = (emptySlot != (size_t)-1) ? emptySlot : (ring->cursor++ % LOD_TRACK_RING_SIZE);
    FreeGcHandleSafe(&ring->handles[slot]);
    ring->handles[slot] = NewWeakGcHandle(obj);
}

static void CallForceSetLodInternal(tLodForceSetLod fn, void* obj, int32_t index, const void* mi) {
    if (!fn || !IsManagedObjectAlive(obj)) return;
    SetThreadHookBit(TLS_BIT_LOD_INTERNAL, 1);
    fn(obj, index, mi);
    SetThreadHookBit(TLS_BIT_LOD_INTERNAL, 0);
}

static void ApplyLodPipelineBiasForMode(void* pipeline, int mode) {
    if (g_hookDisabled) return;

    if (!pipeline && g_fnGetCurrentPipeline) {
        pipeline = g_fnGetCurrentPipeline(g_miGetCurrentPipeline);
    }

    SetThreadHookBit(TLS_BIT_LOD_INTERNAL, 1);

    if (mode == LOD_MODE_ALL) {
        if (!g_savedQualityValid && g_fnQualityGetLodBias && g_fnQualityGetMaxLod) {
            g_savedQualityLodBias = g_fnQualityGetLodBias(g_miQualityGetLodBias);
            g_savedQualityMaxLod  = g_fnQualityGetMaxLod(g_miQualityGetMaxLod);
            g_savedQualityValid   = 1;
        }
        if (pipeline && g_fnEnableForceLOD0) {
            g_fnEnableForceLOD0(pipeline, g_miEnableForceLOD0);
        } else if (g_fnSetParentLODBias && g_fnSetArtTagLODBias) {
            g_fnSetParentLODBias(HG_FORCE_LOD0_DISTANCE_BIAS, g_miSetParentLODBias);
            for (int32_t t = 0; t < 35; t++) {
                g_fnSetArtTagLODBias(t, HG_FORCE_LOD0_DISTANCE_BIAS, g_miSetArtTagLODBias);
            }
        }
        if (g_fnQualitySetMaxLod)  g_fnQualitySetMaxLod(0, g_miQualitySetMaxLod);
        if (g_fnQualitySetLodBias) g_fnQualitySetLodBias(10000.0f, g_miQualitySetLodBias);
    } else if (mode == LOD_MODE_CHARACTER) {
        if (pipeline && g_origRegisterArtTagBias) {
            g_origRegisterArtTagBias(pipeline, g_miRegisterArtTagBias);
        } else if (pipeline && g_fnDisableForceLOD0) {
            g_fnDisableForceLOD0(pipeline, g_miDisableForceLOD0);
        }
        if (g_savedQualityValid) {
            if (g_fnQualitySetMaxLod)  g_fnQualitySetMaxLod(g_savedQualityMaxLod, g_miQualitySetMaxLod);
            if (g_fnQualitySetLodBias) g_fnQualitySetLodBias(g_savedQualityLodBias, g_miQualitySetLodBias);
        }
        if (g_fnSetArtTagLODBias) {
            for (size_t i = 0; i < g_charArtTagCount; i++) {
                g_fnSetArtTagLODBias(g_charArtTags[i], HG_FORCE_LOD0_DISTANCE_BIAS, g_miSetArtTagLODBias);
            }
        }
    } else {
        if (pipeline && g_origRegisterArtTagBias) {
            g_origRegisterArtTagBias(pipeline, g_miRegisterArtTagBias);
        } else if (pipeline && g_fnDisableForceLOD0) {
            g_fnDisableForceLOD0(pipeline, g_miDisableForceLOD0);
        }
        if (g_savedQualityValid) {
            if (g_fnQualitySetMaxLod)  g_fnQualitySetMaxLod(g_savedQualityMaxLod, g_miQualitySetMaxLod);
            if (g_fnQualitySetLodBias) g_fnQualitySetLodBias(g_savedQualityLodBias, g_miQualitySetLodBias);
        }
    }

    SetThreadHookBit(TLS_BIT_LOD_INTERNAL, 0);
}

static size_t RefreshLodRing(LodWeakRing* ring, tLodForceSetLod fn, const void* mi, int32_t targetLod) {
    if (!fn || !p_il2cpp_gchandle_get_target) return 0;
    size_t count = 0;
    for (size_t i = 0; i < LOD_TRACK_RING_SIZE; i++) {
        uint32_t h = ring->handles[i];
        if (!h) continue;
        void* obj = GetGcHandleTarget(h);
        if (!IsManagedObjectAlive(obj)) {
            FreeGcHandleSafe(&ring->handles[i]);
            continue;
        }
        CallForceSetLodInternal(fn, obj, targetLod, mi);
        count++;
    }
    return count;
}

static void SyncLodStateOnMainThread(void* pipelineHint) {
    if (g_hookDisabled || !g_lodHooksArmed) return;

    int mode = GetClampedLodMode();
    LONG targetRev = g_lodRevision;

    // Zero-touch fast path when LOD0 stays Off since startup
    if (mode == LOD_MODE_OFF && !g_lodEverActivated) {
        g_appliedLodRevision = targetRev;
        return;
    }

    void* pipe = pipelineHint;
    if (!pipe && g_fnGetCurrentPipeline) {
        pipe = g_fnGetCurrentPipeline(g_miGetCurrentPipeline);
    }

    int pipelineChanged = (mode != LOD_MODE_OFF && pipe != NULL && pipe != g_lastSeenPipeline);
    if (g_appliedLodRevision == targetRev && !pipelineChanged) {
        return;
    }

    g_appliedLodRevision = targetRev;
    if (pipe) g_lastSeenPipeline = pipe;
    if (mode != LOD_MODE_OFF) g_lodEverActivated = 1;

    ApplyLodPipelineBiasForMode(pipe, mode);

    int32_t targetLod = (mode != LOD_MODE_OFF) ? 0 : -1;
    size_t nModels = RefreshLodRing(&g_lodRingModelComp, g_origModelForceSetLod, g_miModelForceSetLod, targetLod);
    size_t nParts  = RefreshLodRing(&g_lodRingViewPart,  g_origPartForceSetLod,  g_miPartForceSetLod,  targetLod);
    size_t nNpcs   = RefreshLodRing(&g_lodRingNpcAvatar, g_origNpcForceSetLod,   g_miNpcForceSetLod,   targetLod);

    Log("[LOD0] Applied mode=%d (clothFace=%d, pipeline=%p) | Refreshed live: %zu models, %zu parts, %zu NPCs",
        mode, (int)g_keepFarClothFace, pipe, nModels, nParts, nNpcs);
}

static uint8_t hkCheckGlobalSetting(void* self, const void* methodInfo) {
    uint8_t ret = g_origCheckGlobalSetting ? g_origCheckGlobalSetting(self, methodInfo) : 1;
    if (!g_hookDisabled && g_mainThreadId != 0 && GetCurrentThreadId() == g_mainThreadId) {
        SyncLodStateOnMainThread(self);
    }
    return ret;
}

static void hkRegisterArtTagLODBias(void* self, const void* methodInfo) {
    if (g_origRegisterArtTagBias) {
        g_origRegisterArtTagBias(self, methodInfo);
    }
    if (g_hookDisabled || g_mainThreadId == 0 || GetCurrentThreadId() != g_mainThreadId) return;
    if (GetThreadHookMask() & TLS_BIT_LOD_INTERNAL) return;

    int mode = GetClampedLodMode();
    if (mode != LOD_MODE_OFF) {
        g_lodEverActivated = 1;
        ApplyLodPipelineBiasForMode(self, mode);
        Log("[LOD0] Re-applied mode=%d after game RegisterArtTagLODBias", mode);
    }
}

static void hkModelOnLoaded(void* self, const void* methodInfo) {
    if (g_origModelOnLoaded) g_origModelOnLoaded(self, methodInfo);
    if (g_hookDisabled || g_mainThreadId == 0 || GetCurrentThreadId() != g_mainThreadId || !self) return;

    TrackLodObjectOnMainThread(&g_lodRingModelComp, self);
    if (GetClampedLodMode() != LOD_MODE_OFF && g_origModelForceSetLod) {
        g_lodEverActivated = 1;
        CallForceSetLodInternal(g_origModelForceSetLod, self, 0, g_miModelForceSetLod);
        uint64_t c = ++g_lockedModelCount;
        if (c <= 5 || (c % 50) == 0) {
            Log("[LOD0] Locked BaseModelComponent %p -> LOD0 (total=%llu)", self, (unsigned long long)c);
        }
    }
}

static void hkModelForceSetLod(void* self, int32_t index, const void* methodInfo) {
    if (!g_hookDisabled && g_mainThreadId != 0 && GetCurrentThreadId() == g_mainThreadId && self) {
        TrackLodObjectOnMainThread(&g_lodRingModelComp, self);
        if (!(GetThreadHookMask() & TLS_BIT_LOD_INTERNAL) && GetClampedLodMode() != LOD_MODE_OFF) {
            index = 0;
        }
    }
    if (g_origModelForceSetLod) g_origModelForceSetLod(self, index, methodInfo);
}

static void hkPartRecoverVis(void* self, const void* methodInfo) {
    if (g_origPartRecoverVis) g_origPartRecoverVis(self, methodInfo);
    if (g_hookDisabled || g_mainThreadId == 0 || GetCurrentThreadId() != g_mainThreadId || !self) return;

    TrackLodObjectOnMainThread(&g_lodRingViewPart, self);
    if (GetClampedLodMode() != LOD_MODE_OFF && g_origPartForceSetLod) {
        g_lodEverActivated = 1;
        CallForceSetLodInternal(g_origPartForceSetLod, self, 0, g_miPartForceSetLod);
    }
}

static void hkPartForceSetLod(void* self, int32_t index, const void* methodInfo) {
    if (!g_hookDisabled && g_mainThreadId != 0 && GetCurrentThreadId() == g_mainThreadId && self) {
        TrackLodObjectOnMainThread(&g_lodRingViewPart, self);
        if (!(GetThreadHookMask() & TLS_BIT_LOD_INTERNAL) && GetClampedLodMode() != LOD_MODE_OFF) {
            index = 0;
        }
    }
    if (g_origPartForceSetLod) g_origPartForceSetLod(self, index, methodInfo);
}

static void hkNpcSetUpLodCfg(void* self, const void* methodInfo) {
    if (g_origNpcSetUpLodCfg) g_origNpcSetUpLodCfg(self, methodInfo);
    if (g_hookDisabled || g_mainThreadId == 0 || GetCurrentThreadId() != g_mainThreadId || !self) return;

    TrackLodObjectOnMainThread(&g_lodRingNpcAvatar, self);
    if (GetClampedLodMode() != LOD_MODE_OFF && g_origNpcForceSetLod) {
        g_lodEverActivated = 1;
        CallForceSetLodInternal(g_origNpcForceSetLod, self, 0, g_miNpcForceSetLod);
        uint64_t c = ++g_lockedNpcCount;
        if (c <= 5 || (c % 50) == 0) {
            Log("[LOD0] Locked NPCAvatar %p -> LOD0 (total=%llu)", self, (unsigned long long)c);
        }
    }
}

static void hkNpcSyncLodSetting(void* self, void* lodGroup, const void* methodInfo) {
    if (g_origNpcSyncLodSetting) g_origNpcSyncLodSetting(self, lodGroup, methodInfo);
    if (g_hookDisabled || g_mainThreadId == 0 || GetCurrentThreadId() != g_mainThreadId || !self) return;

    TrackLodObjectOnMainThread(&g_lodRingNpcAvatar, self);
    if (GetClampedLodMode() != LOD_MODE_OFF) {
        g_lodEverActivated = 1;
        if (lodGroup && g_fnLodGroupForceLOD && IsUnityObjectAlive(lodGroup)) {
            g_fnLodGroupForceLOD(lodGroup, 0, g_miLodGroupForceLOD);
        }
        if (g_origNpcForceSetLod) {
            CallForceSetLodInternal(g_origNpcForceSetLod, self, 0, g_miNpcForceSetLod);
        }
    }
}

static void hkNpcForceSetLod(void* self, int32_t index, const void* methodInfo) {
    if (!g_hookDisabled && g_mainThreadId != 0 && GetCurrentThreadId() == g_mainThreadId && self) {
        TrackLodObjectOnMainThread(&g_lodRingNpcAvatar, self);
        if (!(GetThreadHookMask() & TLS_BIT_LOD_INTERNAL) && GetClampedLodMode() != LOD_MODE_OFF) {
            index = 0;
        }
    }
    if (g_origNpcForceSetLod) g_origNpcForceSetLod(self, index, methodInfo);
}

static void hkCrowdCompForceSetLod(void* self, int32_t index, const void* methodInfo) {
    if (!g_hookDisabled && g_mainThreadId != 0 && GetCurrentThreadId() == g_mainThreadId && self) {
        if (!(GetThreadHookMask() & TLS_BIT_LOD_INTERNAL) && GetClampedLodMode() != LOD_MODE_OFF) {
            index = 0;
        }
    }
    if (g_origCrowdCompForceSetLod) g_origCrowdCompForceSetLod(self, index, methodInfo);
}

static uint8_t hkCanUpdateCloth(void* self, const void* methodInfo) {
    uint8_t ret = g_origCanUpdateCloth ? g_origCanUpdateCloth(self, methodInfo) : 0;
    if (!ret && !g_hookDisabled && g_mainThreadId != 0 && GetCurrentThreadId() == g_mainThreadId &&
        self && GetClampedLodMode() != LOD_MODE_OFF && g_keepFarClothFace) {
        if (g_fnNpcLodGetIsCulled && g_fnNpcLodGetIsLoaded) {
            if (!g_fnNpcLodGetIsCulled(self, g_miNpcLodGetIsCulled) &&
                g_fnNpcLodGetIsLoaded(self, g_miNpcLodGetIsLoaded)) {
                return 1;
            }
        }
    }
    return ret;
}

static uint8_t hkCanUpdateFace(void* self, const void* methodInfo) {
    uint8_t ret = g_origCanUpdateFace ? g_origCanUpdateFace(self, methodInfo) : 0;
    if (!ret && !g_hookDisabled && g_mainThreadId != 0 && GetCurrentThreadId() == g_mainThreadId &&
        self && GetClampedLodMode() != LOD_MODE_OFF && g_keepFarClothFace) {
        if (g_fnNpcLodGetIsCulled && g_fnNpcLodGetIsLoaded) {
            if (!g_fnNpcLodGetIsCulled(self, g_miNpcLodGetIsCulled) &&
                g_fnNpcLodGetIsLoaded(self, g_miNpcLodGetIsLoaded)) {
                return 1;
            }
        }
    }
    return ret;
}

static void ResolveCharacterArtTags(void* artTagsClass) {
    if (!artTagsClass || !p_il2cpp_class_get_fields ||
        !p_il2cpp_field_get_name || !p_il2cpp_field_static_get_value) {
        return;
    }

    static const char* kTargetTagNames[] = {
        "Character",
        "Actor",
        "Enemy",
        "NPC",
        "Weapon",
        "Animal",
        "Cloth",
        "SceneSkinAnimated",
        "ShadowProxy"
    };

    int32_t resolved[16];
    size_t count = 0;

    void* iter = NULL;
    void* field = NULL;
    while ((field = p_il2cpp_class_get_fields(artTagsClass, &iter)) != NULL) {
        const char* fn = p_il2cpp_field_get_name(field);
        if (!fn) continue;
        for (size_t i = 0; i < sizeof(kTargetTagNames) / sizeof(kTargetTagNames[0]); i++) {
            if (strcmp(fn, kTargetTagNames[i]) == 0 && count < 16) {
                int32_t val = -1;
                p_il2cpp_field_static_get_value(field, &val);
                if (val >= 0 && val < 128) {
                    resolved[count++] = val;
                }
                break;
            }
        }
    }

    if (count > 0) {
        memcpy(g_charArtTags, resolved, count * sizeof(int32_t));
        g_charArtTagCount = count;
    }
}

static int InstallLodMethodHook(const char* label, void* methodInfo, void* detour, void** outOrig) {
    if (!methodInfo) return 0;
    void* target = ((MethodInfoPrefix*)methodInfo)->methodPointer;
    if (!target) return 0;
    if (MH_CreateHook(target, detour, outOrig) != MH_OK) return 0;
    if (MH_EnableHook(target) != MH_OK) return 0;
    Log("[Hook] Armed %-44s @ %p", label, target);
    return 1;
}

static void PumpMainThreadSync(void) {
    if (g_hookDisabled) return;
    if (g_mainThreadId == 0 || GetCurrentThreadId() != g_mainThreadId) return;
    if (GetThreadHookMask() & TLS_BIT_PUMP) return;

    ULONGLONG now = GetTickCount64();
    CheckWindowHealth(now);
    if (g_hookDisabled) return;

    if (g_lodHooksArmed && g_lodRevision != g_appliedLodRevision) {
        SyncLodStateOnMainThread(NULL);
    }

    LONG curRev = g_configRevision;
    int configJustChanged = (curRev != g_appliedRevision);

    if (!configJustChanged) {
        if (now < g_nextWatermarkProbeTick) {
            return;
        }
        if (g_watermarkSynced) {
            // Steady-state fast path: 0 il2cpp_runtime_invoke calls, 0 GC allocations!
            if (AreSyncedWatermarkHandlesAlive()) {
                g_nextWatermarkProbeTick = now + 2000;
                return;
            }
            // Cached watermark GameObject was destroyed (e.g. scene transition) -> re-sync
            g_watermarkSynced = 0;
        }
    }

    SetThreadHookBit(TLS_BIT_PUMP, 1);

    g_appliedRevision = curRev;
    g_nextWatermarkProbeTick = now + 1500;

    // 1. Watermark UID node
    int uidOk = 1;
    if (g_uidHidden) {
        g_uidTouchedByUs = 1;
        uidOk = SetNodeActiveOnMainThread(
            &g_uidTextHandle,
            g_strWatermarkUidFull,
            g_strWatermarkParent,
            g_strChildText,
            HT_WATERMARK_UID,
            0, "Watermark UID");
    } else if (configJustChanged || g_uidTouchedByUs || g_uidTextHandle != 0) {
        uidOk = SetNodeActiveOnMainThread(
            &g_uidTextHandle,
            g_strWatermarkUidFull,
            g_strWatermarkParent,
            g_strChildText,
            HT_WATERMARK_UID,
            1, "Watermark UID");
        if (uidOk) {
            g_uidTouchedByUs = 0;
        }
    }

    // 2. Watermark Ping node (untouched unless user hides/unhides ping)
    int pingOk = 1;
    if (g_pingHidden) {
        g_pingTouchedByUs = 1;
        pingOk = SetNodeActiveOnMainThread(
            &g_uidPingHandle,
            g_strWatermarkPingFull,
            g_strWatermarkParent,
            g_strChildPingCon,
            HT_WATERMARK_PING,
            0, "Watermark Ping");
    } else if (g_pingTouchedByUs) {
        pingOk = SetNodeActiveOnMainThread(
            &g_uidPingHandle,
            g_strWatermarkPingFull,
            g_strWatermarkParent,
            g_strChildPingCon,
            HT_WATERMARK_PING,
            1, "Watermark Ping");
        if (pingOk) {
            g_pingTouchedByUs = 0;
        }
    }

    g_watermarkSynced = (uidOk && pingOk) ? 1 : 0;

    // 3. Immediately update any open Menu / Card / Watermark TMP_Text components
    if (configJustChanged) {
        RefreshCachedTextComponentsOnMainThread();
    }

    SetThreadHookBit(TLS_BIT_PUMP, 0);
}

// ============================================================================
// Shutdown & Frame Hooks (Strictly Gated to g_mainThreadId at Entry)
// ============================================================================

static void hkIl2CppShutdown(void) {
    if (InterlockedCompareExchange(&g_hookDisabled, 1, 0) == 0) {
        MH_DisableHook(MH_ALL_HOOKS);
    }
    if (g_origIl2CppShutdown) {
        g_origIl2CppShutdown();
    }
}

static void hkAppQuit(void* methodInfo) {
    if (InterlockedCompareExchange(&g_hookDisabled, 1, 0) == 0) {
        MH_DisableHook(MH_ALL_HOOKS);
    }
    if (g_origAppQuit) {
        g_origAppQuit(methodInfo);
    }
}

static void hkEventSystemUpdate(void* self, void* methodInfo) {
    if (!g_hookDisabled &&
        g_mainThreadId != 0 &&
        GetCurrentThreadId() == g_mainThreadId &&
        (g_configRevision != g_appliedRevision ||
         g_lodRevision != g_appliedLodRevision ||
         !g_watermarkSynced ||
         GetTickCount64() >= g_nextWatermarkProbeTick)) {
        PumpMainThreadSync();
    }
    if (g_origEventSystemUpdate) {
        g_origEventSystemUpdate(self, methodInfo);
    }
}

static void hkCanvasWillRender(void* arg0, void* arg1) {
    if (!g_hookDisabled &&
        g_mainThreadId != 0 &&
        GetCurrentThreadId() == g_mainThreadId &&
        (g_configRevision != g_appliedRevision ||
         g_lodRevision != g_appliedLodRevision ||
         !g_watermarkSynced ||
         GetTickCount64() >= g_nextWatermarkProbeTick)) {
        PumpMainThreadSync();
    }
    if (g_origCanvasWillRender) {
        g_origCanvasWillRender(arg0, arg1);
    }
}

// ============================================================================
// Layer 2 & Layer 3: TMP_Text::set_text & TextMeshProUGUI::GenerateTextMesh
// ============================================================================

static void hkTMPSetText(void* self, void* value, void* methodInfo) {
    if (!g_origSetText) return;
    // Fast lock-free passthrough for any background worker thread
    if (g_hookDisabled ||
        g_mainThreadId == 0 ||
        GetCurrentThreadId() != g_mainThreadId ||
        (GetThreadHookMask() & TLS_BIT_SETTEXT)) {
        g_origSetText(self, value, methodInfo);
        return;
    }

    PumpMainThreadSync();

    SetThreadHookBit(TLS_BIT_SETTEXT, 1);
    if (!g_hookDisabled) {
        HideType t = HT_NONE;
        uintptr_t cachedPtr = 0;
        if (IdentifyTargetComponent(self, &t, &cachedPtr) && t != HT_NONE) {
            RecordOriginalCompText(self, cachedPtr, value);
            // Only clobber string if GenerateTextMesh hook is absent; otherwise keep
            // m_text 100% intact so toggling OFF in GUI restores live text immediately!
            if (!g_generateMeshHooked && g_cachedEmptyStr && IsHideActive(t)) {
                value = g_cachedEmptyStr;
            }
        }
    }
    SetThreadHookBit(TLS_BIT_SETTEXT, 0);

    g_origSetText(self, value, methodInfo);
}

static void hkGenerateTextMesh(void* self, void* methodInfo) {
    if (!g_origGenerateTextMesh) return;
    // Fast lock-free passthrough for any background worker thread
    if (g_hookDisabled ||
        g_mainThreadId == 0 ||
        GetCurrentThreadId() != g_mainThreadId ||
        (GetThreadHookMask() & TLS_BIT_GENMESH)) {
        g_origGenerateTextMesh(self, methodInfo);
        return;
    }

    PumpMainThreadSync();

    HideType t = HT_NONE;
    uintptr_t cachedPtr = 0;
    int isTarget = (!g_hookDisabled && IdentifyTargetComponent(self, &t, &cachedPtr) && t != HT_NONE);
    if (!isTarget || g_offsetMaxVisibleCharacters == (size_t)-1) {
        SetThreadHookBit(TLS_BIT_GENMESH, 1);
        g_origGenerateTextMesh(self, methodInfo);
        SetThreadHookBit(TLS_BIT_GENMESH, 0);
        return;
    }

    // If game logic re-activated the Watermark UID / Ping GameObject (e.g. after a cutscene),
    // mask its mesh to 0 chars on THIS frame and schedule SetActive(false) for next frame!
    if ((t == HT_WATERMARK_UID && g_uidHidden) ||
        (t == HT_WATERMARK_PING && g_pingHidden)) {
        g_watermarkSynced = 0;
        g_nextWatermarkProbeTick = 0;
    }

    int32_t curVal = 0;
    if (!SafeReadInt32((const char*)self + g_offsetMaxVisibleCharacters, &curVal)) {
        SetThreadHookBit(TLS_BIT_GENMESH, 1);
        g_origGenerateTextMesh(self, methodInfo);
        SetThreadHookBit(TLS_BIT_GENMESH, 0);
        return;
    }

    if (curVal > 0) {
        UpdateCachedOrigMaxVisible(self, cachedPtr, (int)curVal);
    }

    if (IsHideActive(t)) {
        SafeWriteInt32((char*)self + g_offsetMaxVisibleCharacters, 0);
        SetThreadHookBit(TLS_BIT_GENMESH, 1);
        g_origGenerateTextMesh(self, methodInfo);
        SetThreadHookBit(TLS_BIT_GENMESH, 0);
    } else {
        if (curVal <= 0) {
            SafeWriteInt32((char*)self + g_offsetMaxVisibleCharacters,
                           (int32_t)GetCachedOrigMaxVisible(self, cachedPtr));
        }
        SetThreadHookBit(TLS_BIT_GENMESH, 1);
        g_origGenerateTextMesh(self, methodInfo);
        SetThreadHookBit(TLS_BIT_GENMESH, 0);
    }
}

// ============================================================================
// Unity Window & IL2CPP Metadata Initialization
// ============================================================================

typedef struct FindWndCtx {
    DWORD pid;
    HWND  hwnd;
} FindWndCtx;

static BOOL CALLBACK EnumUnityWndProc(HWND hwnd, LPARAM lParam) {
    FindWndCtx* ctx = (FindWndCtx*)lParam;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;

    wchar_t cls[64] = {0};
    if (GetClassNameW(hwnd, cls, 63) && wcscmp(cls, L"UnityWndClass") == 0) {
        ctx->hwnd = hwnd;
        return FALSE;
    }
    return TRUE;
}

static HWND FindOwnUnityWindow(void) {
    FindWndCtx ctx;
    ctx.pid  = GetCurrentProcessId();
    ctx.hwnd = NULL;
    EnumWindows(EnumUnityWndProc, (LPARAM)&ctx);
    return ctx.hwnd;
}

static void* FindClassInAssemblies(void** asms, size_t count,
                                   const char* ns, const char* name) {
    for (size_t i = 0; i < count; i++) {
        if (!asms[i]) continue;
        void* img = p_il2cpp_assembly_get_image(asms[i]);
        if (!img) continue;
        void* klass = p_il2cpp_class_from_name(img, ns, name);
        if (klass) return klass;
    }
    return NULL;
}

static void* FindMethodInHierarchy(void* klass, const char* name, int argsCount) {
    for (int depth = 0; klass && depth < 16; depth++) {
        void* m = p_il2cpp_class_get_method_from_name(klass, name, argsCount);
        if (m) return m;
        if (!p_il2cpp_class_get_parent) break;
        klass = p_il2cpp_class_get_parent(klass);
    }
    return NULL;
}

static size_t FindFieldOffsetInHierarchy(void* klass, const char* fieldName) {
    if (!p_il2cpp_class_get_field_from_name || !p_il2cpp_field_get_offset) {
        return (size_t)-1;
    }
    for (int depth = 0; klass && depth < 16; depth++) {
        void* f = p_il2cpp_class_get_field_from_name(klass, fieldName);
        if (f) return p_il2cpp_field_get_offset(f);
        if (!p_il2cpp_class_get_parent) break;
        klass = p_il2cpp_class_get_parent(klass);
    }
    return (size_t)-1;
}

static int ResolveIL2CppExports(void) {
    g_hGameAssembly = GetModuleHandleW(L"GameAssembly.dll");
    if (!g_hGameAssembly) return 0;

#define R(name) p_##name = (t_##name)(void*)(uintptr_t)GetProcAddress(g_hGameAssembly, #name)
    R(il2cpp_domain_get);
    R(il2cpp_thread_attach);
    R(il2cpp_thread_detach);
    R(il2cpp_domain_get_assemblies);
    R(il2cpp_assembly_get_image);
    R(il2cpp_class_from_name);
    R(il2cpp_class_get_parent);
    R(il2cpp_class_get_method_from_name);
    R(il2cpp_method_get_flags);
    R(il2cpp_class_get_field_from_name);
    R(il2cpp_class_get_fields);
    R(il2cpp_field_get_name);
    R(il2cpp_field_get_offset);
    R(il2cpp_field_static_get_value);
    R(il2cpp_runtime_invoke);
    R(il2cpp_object_unbox);
    R(il2cpp_string_new);
    R(il2cpp_gchandle_new);
    R(il2cpp_gchandle_new_weakref);
    R(il2cpp_gchandle_free);
    R(il2cpp_gchandle_get_target);
#undef R

    return p_il2cpp_domain_get && p_il2cpp_thread_attach &&
           p_il2cpp_domain_get_assemblies && p_il2cpp_assembly_get_image &&
           p_il2cpp_class_from_name && p_il2cpp_class_get_method_from_name &&
           p_il2cpp_runtime_invoke && p_il2cpp_string_new &&
           p_il2cpp_gchandle_new && p_il2cpp_gchandle_get_target;
}

// ============================================================================
// EFF Ins Control Panel + 3DMigoto (EFMI) Coexistence Fix
// ============================================================================

typedef HRESULT (WINAPI *tEffD3D11CreateDevice)(
    void*       pAdapter,
    int         DriverType,
    HMODULE     Software,
    UINT        Flags,
    const UINT* pFeatureLevels,
    UINT        FeatureLevels,
    UINT        SDKVersion,
    void**      ppDevice,
    UINT*       pFeatureLevel,
    void**      ppImmediateContext);

typedef HRESULT (WINAPI *tEffDCompositionCreateDevice)(
    void*       dxgiDevice,
    const void* iid,
    void**      dcompositionDevice);

static tEffD3D11CreateDevice        g_origEffD3D11CreateDevice        = NULL;
static tEffDCompositionCreateDevice g_origEffDCompositionCreateDevice = NULL;
static volatile LONG                g_effFixInstalled                 = 0;
static volatile LONG                g_effDCompLogged                  = 0;

static int GetModuleImageBounds(HMODULE hMod, uintptr_t* outStart, uintptr_t* outEnd) {
    if (!hMod || IsBadReadPtr(hMod, sizeof(IMAGE_DOS_HEADER))) return 0;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)hMod;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x1000) {
        return 0;
    }
    const IMAGE_NT_HEADERS64* nt = (const IMAGE_NT_HEADERS64*)((const uint8_t*)hMod + dos->e_lfanew);
    if (IsBadReadPtr(nt, sizeof(IMAGE_NT_HEADERS64))) return 0;
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt->OptionalHeader.SizeOfImage < 0x1000) {
        return 0;
    }
    *outStart = (uintptr_t)hMod;
    *outEnd   = (uintptr_t)hMod + (uintptr_t)nt->OptionalHeader.SizeOfImage;
    return 1;
}

static int PatchOrQueryModuleIAT(HMODULE hMod, const char* targetDll, const char* targetFunc,
                                 void* newFunc, void** outOrigFunc, int doPatch) {
    uintptr_t imgStart = 0, imgEnd = 0;
    if (!GetModuleImageBounds(hMod, &imgStart, &imgEnd)) return 0;

    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)hMod;
    const IMAGE_NT_HEADERS64* nt = (const IMAGE_NT_HEADERS64*)((const uint8_t*)hMod + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (impDir.VirtualAddress == 0 || impDir.Size < sizeof(IMAGE_IMPORT_DESCRIPTOR)) return 0;
    if (imgStart + impDir.VirtualAddress + sizeof(IMAGE_IMPORT_DESCRIPTOR) > imgEnd) return 0;

    const uint8_t* base = (const uint8_t*)hMod;
    const IMAGE_IMPORT_DESCRIPTOR* desc =
        (const IMAGE_IMPORT_DESCRIPTOR*)(base + impDir.VirtualAddress);

    for (; (uintptr_t)(desc + 1) <= imgEnd; desc++) {
        if (desc->Name == 0 || desc->FirstThunk == 0) break;
        if (desc->Name >= nt->OptionalHeader.SizeOfImage) continue;

        const char* dllName = (const char*)(base + desc->Name);
        if (_stricmp(dllName, targetDll) != 0) continue;
        if (desc->OriginalFirstThunk == 0 ||
            desc->OriginalFirstThunk >= nt->OptionalHeader.SizeOfImage ||
            desc->FirstThunk >= nt->OptionalHeader.SizeOfImage) {
            continue;
        }

        const IMAGE_THUNK_DATA64* origThunk =
            (const IMAGE_THUNK_DATA64*)(base + desc->OriginalFirstThunk);
        IMAGE_THUNK_DATA64* iatThunk =
            (IMAGE_THUNK_DATA64*)((uint8_t*)hMod + desc->FirstThunk);

        for (; (uintptr_t)(origThunk + 1) <= imgEnd && (uintptr_t)(iatThunk + 1) <= imgEnd;
             origThunk++, iatThunk++) {
            if (origThunk->u1.AddressOfData == 0) break;
            if (IMAGE_SNAP_BY_ORDINAL64(origThunk->u1.Ordinal)) continue;
            if (origThunk->u1.AddressOfData >= nt->OptionalHeader.SizeOfImage) continue;

            const IMAGE_IMPORT_BY_NAME* ibn =
                (const IMAGE_IMPORT_BY_NAME*)(base + origThunk->u1.AddressOfData);
            if (strcmp((const char*)ibn->Name, targetFunc) != 0) continue;

            if (!doPatch) return 1;

            void** slot = (void**)&iatThunk->u1.Function;
            if (*slot == newFunc) return 1;

            if (outOrigFunc && *outOrigFunc == NULL) {
                *outOrigFunc = *slot;
            }

            DWORD oldProt = 0;
            if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
                return 0;
            }
            InterlockedExchangePointer((PVOID volatile*)slot, newFunc);
            DWORD dummy = 0;
            VirtualProtect(slot, sizeof(void*), oldProt, &dummy);
            FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));
            return 1;
        }
    }
    return 0;
}

typedef struct MigotoTlsRef {
    uintptr_t varAddr;
    uintptr_t iatAddr;
} MigotoTlsRef;

static DWORD* ScanCodeForMigotoTlsIdx(const uint8_t* code, size_t maxBytes,
                                      uintptr_t imgStart, uintptr_t imgEnd) {
    if (!code || (uintptr_t)code < imgStart || (uintptr_t)code >= imgEnd) return NULL;
    if ((uintptr_t)code + maxBytes > imgEnd) {
        maxBytes = (size_t)(imgEnd - (uintptr_t)code);
    }
    if (maxBytes < 24 || IsBadReadPtr(code, maxBytes)) return NULL;

    MigotoTlsRef refs[12];
    int refCount = 0;

    for (size_t i = 0; i + 12 <= maxBytes && refCount < 12; i++) {
        if (code[i] == 0x8B && code[i + 1] == 0x0D) {
            int32_t disp = 0;
            memcpy(&disp, code + i + 2, sizeof(disp));
            uintptr_t varAddr = (uintptr_t)(code + i + 6) + (intptr_t)disp;
            if (varAddr < imgStart || varAddr + sizeof(DWORD) > imgEnd) continue;

            size_t limit = i + 16;
            if (limit + 6 > maxBytes) limit = maxBytes - 6;
            for (size_t j = i + 6; j <= limit; j++) {
                if (code[j] == 0xFF && code[j + 1] == 0x15) {
                    int32_t callDisp = 0;
                    memcpy(&callDisp, code + j + 2, sizeof(callDisp));
                    uintptr_t iatAddr = (uintptr_t)(code + j + 6) + (intptr_t)callDisp;
                    if (iatAddr >= imgStart && iatAddr + sizeof(void*) <= imgEnd) {
                        refs[refCount].varAddr = varAddr;
                        refs[refCount].iatAddr = iatAddr;
                        refCount++;
                    }
                    break;
                }
                if (code[j] == 0xE8) {
                    int32_t callRel = 0;
                    memcpy(&callRel, code + j + 1, sizeof(callRel));
                    refs[refCount].varAddr = varAddr;
                    refs[refCount].iatAddr = (uintptr_t)(code + j + 5) + (intptr_t)callRel;
                    refCount++;
                    break;
                }
                if ((code[j] == 0xFF && code[j + 1] >= 0xD0 && code[j + 1] <= 0xD7) ||
                    (code[j] == 0x41 && code[j + 1] == 0xFF && code[j + 2] >= 0xD0 && code[j + 2] <= 0xD7)) {
                    refs[refCount].varAddr = varAddr;
                    refs[refCount].iatAddr = (uintptr_t)(code + j);
                    refCount++;
                    break;
                }
            }
        }
    }

    for (int a = 0; a < refCount; a++) {
        for (int b = a + 1; b < refCount; b++) {
            if (refs[a].varAddr == refs[b].varAddr && refs[a].iatAddr != refs[b].iatAddr) {
                DWORD* pSlot = (DWORD*)refs[a].varAddr;
                if (!IsBadReadPtr(pSlot, sizeof(DWORD))) {
                    DWORD slotVal = *pSlot;
                    if (slotVal != TLS_OUT_OF_INDEXES && slotVal < 1088) {
                        return pSlot;
                    }
                }
            }
        }
    }
    return NULL;
}

static DWORD* ResolveMigotoTlsIdxPtr(HMODULE hMigoto) {
    uintptr_t imgStart = 0, imgEnd = 0;
    if (!GetModuleImageBounds(hMigoto, &imgStart, &imgEnd)) return NULL;

    const uint8_t* pCreateDev =
        (const uint8_t*)(uintptr_t)GetProcAddress(hMigoto, "D3D11CreateDevice");
    if (!pCreateDev) return NULL;

    DWORD* found = ScanCodeForMigotoTlsIdx(pCreateDev, 160, imgStart, imgEnd);
    if (found) return found;

    size_t scanLen = 64;
    if ((uintptr_t)pCreateDev + scanLen <= imgEnd && !IsBadReadPtr(pCreateDev, scanLen)) {
        for (size_t i = 0; i + 5 <= scanLen; i++) {
            if (pCreateDev[i] == 0xE8) {
                int32_t rel = 0;
                memcpy(&rel, pCreateDev + i + 1, sizeof(rel));
                uintptr_t target = (uintptr_t)(pCreateDev + i + 5) + (intptr_t)rel;
                if (target >= imgStart && target + 96 <= imgEnd) {
                    found = ScanCodeForMigotoTlsIdx((const uint8_t*)target, 128, imgStart, imgEnd);
                    if (found) return found;
                }
            }
        }
    }
    return NULL;
}

static int IsPathUnderDir(const wchar_t* path, const wchar_t* dir) {
    if (!path || !dir || !*dir) return 0;
    size_t dlen = wcslen(dir);
    while (dlen > 0 && (dir[dlen - 1] == L'\\' || dir[dlen - 1] == L'/')) {
        dlen--;
    }
    if (dlen == 0) return 0;
    if (_wcsnicmp(path, dir, dlen) != 0) return 0;
    return (path[dlen] == L'\\' || path[dlen] == L'/' || path[dlen] == L'\0');
}

static int Find3DMigotoModuleAndTlsSlot(HMODULE* outMigoto, DWORD* outTlsSlot) {
    *outMigoto  = NULL;
    *outTlsSlot = TLS_OUT_OF_INDEXES;

    wchar_t sysDir[MAX_PATH] = {0};
    wchar_t winDir[MAX_PATH] = {0};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    GetWindowsDirectoryW(winDir, MAX_PATH);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return 0;

    MODULEENTRY32W me;
    memset(&me, 0, sizeof(me));
    me.dwSize = sizeof(me);

    if (Module32FirstW(snap, &me)) {
        do {
            if (!me.hModule || me.hModule == g_hSelfModule) continue;
            if (IsPathUnderDir(me.szExePath, sysDir) || IsPathUnderDir(me.szExePath, winDir)) {
                continue;
            }
            if (!GetProcAddress(me.hModule, "D3D11CreateDevice") ||
                !GetProcAddress(me.hModule, "D3D11CreateDeviceAndSwapChain")) {
                continue;
            }
            DWORD* pTlsSlot = ResolveMigotoTlsIdxPtr(me.hModule);
            if (pTlsSlot) {
                *outMigoto  = me.hModule;
                *outTlsSlot = *pTlsSlot;
                CloseHandle(snap);
                return 1;
            }
        } while (Module32NextW(snap, &me));
    }

    CloseHandle(snap);
    return 0;
}

static HRESULT WINAPI hkEffD3D11CreateDevice(
    void*       pAdapter,
    int         DriverType,
    HMODULE     Software,
    UINT        Flags,
    const UINT* pFeatureLevels,
    UINT        FeatureLevels,
    UINT        SDKVersion,
    void**      ppDevice,
    UINT*       pFeatureLevel,
    void**      ppImmediateContext) {

    if (!g_origEffD3D11CreateDevice) return E_FAIL;

    HMODULE hMigoto = NULL;
    DWORD   migotoTlsSlot = TLS_OUT_OF_INDEXES;
    if (!Find3DMigotoModuleAndTlsSlot(&hMigoto, &migotoTlsSlot)) {
        Log("[EFF-FIX] D3D11CreateDevice passthrough on tid=%lu (no active 3DMigoto detected)",
            (unsigned long)GetCurrentThreadId());
        return g_origEffD3D11CreateDevice(
            pAdapter, DriverType, Software, Flags, pFeatureLevels,
            FeatureLevels, SDKVersion, ppDevice, pFeatureLevel, ppImmediateContext);
    }

    tEffD3D11CreateDevice pMigotoCreateDev =
        (tEffD3D11CreateDevice)(void*)(uintptr_t)GetProcAddress(hMigoto, "D3D11CreateDevice");

    uint8_t* migotoTls = (uint8_t*)TlsGetValue(migotoTlsSlot);
    if (!migotoTls && pMigotoCreateDev) {
        UINT invalidFL = 1;
        (void)pMigotoCreateDev(NULL, 0, NULL, 0, &invalidFL, 1, 7, NULL, NULL, NULL);
        migotoTls = (uint8_t*)TlsGetValue(migotoTlsSlot);
    }

    if (!migotoTls || IsBadWritePtr(migotoTls, 1)) {
        Log("[EFF-FIX] [WARN] Could not obtain writable 3DMigoto TLS struct (slot=%lu, ptr=%p)",
            (unsigned long)migotoTlsSlot, (void*)migotoTls);
        return g_origEffD3D11CreateDevice(
            pAdapter, DriverType, Software, Flags, pFeatureLevels,
            FeatureLevels, SDKVersion, ppDevice, pFeatureLevel, ppImmediateContext);
    }

    migotoTls[0] = 1;

    HRESULT hr = g_origEffD3D11CreateDevice(
        pAdapter, DriverType, Software, Flags, pFeatureLevels,
        FeatureLevels, SDKVersion, ppDevice, pFeatureLevel, ppImmediateContext);

    migotoTls = (uint8_t*)TlsGetValue(migotoTlsSlot);
    if (migotoTls && !IsBadWritePtr(migotoTls, 1)) {
        migotoTls[0] = SUCCEEDED(hr) ? 1 : 0;
    }

    Log("[EFF-FIX] Isolated EFF panel D3D11CreateDevice from 3DMigoto "
        "(tid=%lu, hr=0x%08lX, dev=%p, migoto=%p, tlsSlot=%lu)",
        (unsigned long)GetCurrentThreadId(),
        (unsigned long)hr,
        (ppDevice && *ppDevice) ? *ppDevice : NULL,
        (void*)hMigoto,
        (unsigned long)migotoTlsSlot);
    return hr;
}

static HRESULT WINAPI hkEffDCompositionCreateDevice(
    void*       dxgiDevice,
    const void* iid,
    void**      dcompositionDevice) {

    if (!g_origEffDCompositionCreateDevice) return E_FAIL;
    HRESULT hr = g_origEffDCompositionCreateDevice(dxgiDevice, iid, dcompositionDevice);

    if (InterlockedCompareExchange(&g_effDCompLogged, 1, 0) == 0) {
        Log("[EFF-FIX] EFF Ins panel DCompositionCreateDevice hr=0x%08lX (comp=%p) -- "
            "SwapChain unwrapped & 3DMigoto res_width/res_height intact!",
            (unsigned long)hr,
            (dcompositionDevice && *dcompositionDevice) ? *dcompositionDevice : NULL);
    }
    return hr;
}

static HMODULE FindEffPluginModule(void) {
    HMODULE hEff = GetModuleHandleW(L"eff.dll");
    if (hEff && hEff != g_hSelfModule) return hEff;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return NULL;

    MODULEENTRY32W me;
    memset(&me, 0, sizeof(me));
    me.dwSize = sizeof(me);

    HMODULE found = NULL;
    if (Module32FirstW(snap, &me)) {
        do {
            if (!me.hModule || me.hModule == g_hSelfModule) continue;
            if (!GetProcAddress(me.hModule, "AP_GetPluginInfo") ||
                !GetProcAddress(me.hModule, "AP_GetHotkeys")) {
                continue;
            }
            if (PatchOrQueryModuleIAT(me.hModule, "d3d11.dll", "D3D11CreateDevice", NULL, NULL, 0) &&
                PatchOrQueryModuleIAT(me.hModule, "dcomp.dll", "DCompositionCreateDevice", NULL, NULL, 0)) {
                found = me.hModule;
                break;
            }
        } while (Module32NextW(snap, &me));
    }

    CloseHandle(snap);
    return found;
}

static void TryInstallEffPanelFix(void) {
    if (!g_fixEffPanel || g_effFixInstalled) return;

    HMODULE hEff = FindEffPluginModule();
    if (!hEff) return;

    int okD3D = PatchOrQueryModuleIAT(
        hEff, "d3d11.dll", "D3D11CreateDevice",
        (void*)(uintptr_t)hkEffD3D11CreateDevice,
        (void**)&g_origEffD3D11CreateDevice, 1);

    int okDComp = PatchOrQueryModuleIAT(
        hEff, "dcomp.dll", "DCompositionCreateDevice",
        (void*)(uintptr_t)hkEffDCompositionCreateDevice,
        (void**)&g_origEffDCompositionCreateDevice, 1);

    if (okD3D) {
        InterlockedExchange(&g_effFixInstalled, 1);
        Log("[EFF-FIX] Installed IAT isolation on eff.dll (%p) | origD3D11=%p origDComp=%p (dcompPatched=%d)",
            (void*)hEff,
            (void*)(uintptr_t)g_origEffD3D11CreateDevice,
            (void*)(uintptr_t)g_origEffDCompositionCreateDevice,
            okDComp);
    }
}

static DWORD WINAPI InitThread(LPVOID unused) {
    (void)unused;

    InitializeCriticalSection(&g_logLock);
    InitializeCriticalSection(&g_saveIniLock);
    g_logLockReady  = 1;
    g_saveLockReady = 1;
    g_hLogFile = CreateFileW(g_logPath, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    Log("=== EFF-EFMI-Compatibility-Plugin v1.3.0 (DX11 Bridge + Hide UID + Force LOD0) ===");

    HideUidConfig cfg;
    int hadIni = LoadHideUidConfig(g_iniPath, &cfg);
    g_uidHidden        = cfg.hide_uid;
    g_pingHidden       = cfg.hide_ping;
    g_menuUidHidden    = cfg.hide_menu_uid;
    g_menuNameHidden   = cfg.hide_menu_name;
    g_cardUidHidden    = cfg.hide_card_uid;
    g_cardNameHidden   = cfg.hide_card_name;
    g_fixEffPanel      = cfg.fix_eff_panel;
    g_lodMode          = cfg.lod_mode;
    g_keepFarClothFace = cfg.keep_far_cloth_face;

    InitGuiPanelState(&cfg, OnPanelConfigChanged);

    char hkStr[64];
    FormatHotkeyChord(&cfg.toggle_key, hkStr, sizeof(hkStr));
    Log("[Config] %s | lod=%d cloth=%d uid=%d ping=%d menu_uid=%d menu_name=%d card_uid=%d card_name=%d fix_eff=%d key=%s lang=%s",
        hadIni ? "Loaded hide_uid.ini" : "Generated default hide_uid.ini",
        (int)g_lodMode, (int)g_keepFarClothFace,
        (int)g_uidHidden, (int)g_pingHidden,
        (int)g_menuUidHidden, (int)g_menuNameHidden,
        (int)g_cardUidHidden, (int)g_cardNameHidden,
        (int)g_fixEffPanel, hkStr, cfg.language ? "en" : "zh");

    // Launch independent pure-Win32/GDI control panel UI thread (zero D3D11/SwapChain)
    HANDLE hGuiThread = CreateThread(NULL, 0, GuiPanelThread, NULL, 0, NULL);
    if (hGuiThread) CloseHandle(hGuiThread);

    TryInstallEffPanelFix();

    DWORD resolvedMainTid = 0;
    for (int attempt = 1; attempt <= 240 && !g_hookDisabled; attempt++) {
        TryInstallEffPanelFix();
        HWND wnd = FindOwnUnityWindow();
        if (wnd && ResolveIL2CppExports()) {
            g_gameHwnd = wnd;
            resolvedMainTid = GetWindowThreadProcessId(wnd, NULL);
            Log("[IL2CPP] Visible UnityWndClass ready after %d attempts (hwnd=%p, mainTid=%lu, weakRefApi=%d)",
                attempt, (void*)g_gameHwnd, (unsigned long)resolvedMainTid,
                p_il2cpp_gchandle_new_weakref != NULL ? 1 : 0);
            break;
        }
        Sleep(500);
    }
    TryInstallEffPanelFix();

    if (!g_gameHwnd || !resolvedMainTid || !g_hGameAssembly || !p_il2cpp_domain_get) {
        Log("[ERROR] Timed out waiting for UnityWndClass / GameAssembly.dll");
        return 1;
    }

    // Allow Endfield's U8SDK / Gryphlink launch handshake to finish cleanly
    for (int s = 0; s < 25 && !g_hookDisabled; s++) {
        TryInstallEffPanelFix();
        Sleep(100);
    }
    if (g_hookDisabled || !IsWindow(g_gameHwnd)) {
        return 0;
    }

    void* domain = NULL;
    void* attachedThread = NULL;
    void** asms = NULL;
    size_t asmCount = 0;

    for (int i = 0; i < 100 && !g_hookDisabled; i++) {
        domain = p_il2cpp_domain_get();
        if (domain) {
            if (!attachedThread) {
                attachedThread = p_il2cpp_thread_attach(domain);
            }
            asms = p_il2cpp_domain_get_assemblies(domain, &asmCount);
            if (asms && asmCount > 0) break;
        }
        Sleep(100);
    }

    if (!asms || asmCount == 0) {
        Log("[ERROR] Failed to enumerate IL2CPP assemblies");
        if (attachedThread && p_il2cpp_thread_detach) p_il2cpp_thread_detach(attachedThread);
        return 1;
    }
    Log("[IL2CPP] Enumerated %u assemblies", (unsigned)asmCount);

    void* goClass = FindClassInAssemblies(asms, asmCount, "UnityEngine", "GameObject");
    if (goClass) {
        g_methodGameObjectSetActive            = FindMethodInHierarchy(goClass, "SetActive", 1);
        g_methodGameObjectGetActiveSelf        = FindMethodInHierarchy(goClass, "get_activeSelf", 0);
        g_methodGameObjectGetActiveInHierarchy = FindMethodInHierarchy(goClass, "get_activeInHierarchy", 0);
        g_methodGameObjectGetTransform         = FindMethodInHierarchy(goClass, "get_transform", 0);
        g_methodGameObjectFind                 = FindMethodInHierarchy(goClass, "Find", 1);
    }

    void* compClass = FindClassInAssemblies(asms, asmCount, "UnityEngine", "Component");
    if (compClass) {
        g_methodComponentGetGameObject = FindMethodInHierarchy(compClass, "get_gameObject", 0);
        g_methodComponentGetTransform  = FindMethodInHierarchy(compClass, "get_transform", 0);
    }

    void* objClass = FindClassInAssemblies(asms, asmCount, "UnityEngine", "Object");
    if (objClass) {
        g_methodObjectGetName = FindMethodInHierarchy(objClass, "get_name", 0);
        size_t cachedOff = FindFieldOffsetInHierarchy(objClass, "m_CachedPtr");
        if (cachedOff != (size_t)-1 && cachedOff >= sizeof(void*) && cachedOff <= 0x40) {
            g_offsetCachedPtr = cachedOff;
        }
    }

    void* trClass = FindClassInAssemblies(asms, asmCount, "UnityEngine", "Transform");
    if (trClass) {
        g_methodTransformGetParent = FindMethodInHierarchy(trClass, "get_parent", 0);
        g_methodTransformFind      = FindMethodInHierarchy(trClass, "Find", 1);
    }

    void* tmpClass     = FindClassInAssemblies(asms, asmCount, "TMPro", "TMP_Text");
    void* tmpUguiClass = FindClassInAssemblies(asms, asmCount, "TMPro", "TextMeshProUGUI");
    void* graphicClass = FindClassInAssemblies(asms, asmCount, "UnityEngine.UI", "Graphic");
    void* crClass      = FindClassInAssemblies(asms, asmCount, "UnityEngine", "CanvasRenderer");

    if (tmpClass) {
        g_methodTMPSetText            = FindMethodInHierarchy(tmpClass, "set_text", 1);
        g_methodTMPSetMaxVisibleChars = FindMethodInHierarchy(tmpClass, "set_maxVisibleCharacters", 1);
        g_offsetMaxVisibleCharacters  = FindFieldOffsetInHierarchy(tmpClass, "m_maxVisibleCharacters");
        g_offsetHavePropertiesChanged = FindFieldOffsetInHierarchy(tmpClass, "m_havePropertiesChanged");
    }

    void* meshSearchClass = tmpUguiClass ? tmpUguiClass : tmpClass;
    if (meshSearchClass) {
        g_methodSetAllDirty              = FindMethodInHierarchy(meshSearchClass, "SetAllDirty", 0);
        g_methodForceMeshUpdate2         = FindMethodInHierarchy(meshSearchClass, "ForceMeshUpdate", 2);
        g_methodForceMeshUpdate0         = FindMethodInHierarchy(meshSearchClass, "ForceMeshUpdate", 0);
        g_methodRebuild                  = FindMethodInHierarchy(meshSearchClass, "Rebuild", 1);
        g_methodGraphicGetCanvasRenderer = FindMethodInHierarchy(meshSearchClass, "get_canvasRenderer", 0);
    }
    if (!g_methodSetAllDirty && graphicClass) {
        g_methodSetAllDirty = FindMethodInHierarchy(graphicClass, "SetAllDirty", 0);
    }
    if (!g_methodGraphicGetCanvasRenderer && graphicClass) {
        g_methodGraphicGetCanvasRenderer = FindMethodInHierarchy(graphicClass, "get_canvasRenderer", 0);
    }
    if (crClass) {
        g_methodCanvasRendererSetCull = FindMethodInHierarchy(crClass, "set_cull", 1);
    }

    if (tmpUguiClass) {
        g_methodGenerateTextMesh = FindMethodInHierarchy(tmpUguiClass, "GenerateTextMesh", 0);
    }

    void* canvasClass = FindClassInAssemblies(asms, asmCount, "UnityEngine", "Canvas");
    if (canvasClass) {
        void* m = p_il2cpp_class_get_method_from_name(canvasClass, "SendWillRenderCanvases", 0);
        if (m) {
            uint32_t iflags = 0;
            if (!p_il2cpp_method_get_flags || (p_il2cpp_method_get_flags(m, &iflags) & 0x0010)) {
                g_methodCanvasWillRender = m;
            }
        }
    }

    void* esClass = FindClassInAssemblies(asms, asmCount, "UnityEngine.EventSystems", "EventSystem");
    if (esClass) {
        void* m = p_il2cpp_class_get_method_from_name(esClass, "Update", 0);
        if (m) {
            uint32_t iflags = 0;
            if (!p_il2cpp_method_get_flags || !(p_il2cpp_method_get_flags(m, &iflags) & 0x0010)) {
                g_methodEventSystemUpdate = m;
            }
        }
    }

    void* appClass = FindClassInAssemblies(asms, asmCount, "UnityEngine", "Application");
    if (appClass) {
        g_methodInternalApplicationQuit = p_il2cpp_class_get_method_from_name(appClass, "Internal_ApplicationQuit", 0);
    }

    // Resolve 3-Layer Force LOD0 Engine classes & methods in the same single pass
    void* lodGroupClass  = FindClassInAssemblies(asms, asmCount, "UnityEngine", "LODGroup");
    void* qualityClass   = FindClassInAssemblies(asms, asmCount, "UnityEngine", "QualitySettings");
    void* cullClass      = FindClassInAssemblies(asms, asmCount, "UnityEngine.HyperGryph", "HGCullingSystem");
    void* pipeClass      = FindClassInAssemblies(asms, asmCount, "HG.Rendering.Runtime", "HGRenderPipeline");
    void* artTagsClass   = FindClassInAssemblies(asms, asmCount, "HG.Rendering.Runtime", "ArtTags");
    void* modelCompClass = FindClassInAssemblies(asms, asmCount, "Beyond.Gameplay.View", "BaseModelComponent");
    void* viewPartClass  = FindClassInAssemblies(asms, asmCount, "Beyond.Gameplay.View", "BaseModelViewPart");
    void* npcAvatarClass = FindClassInAssemblies(asms, asmCount, "Beyond.NPC.Avatar", "NPCAvatar");
    void* crowdCompClass = FindClassInAssemblies(asms, asmCount, "Beyond.NPC", "NPCCrowdEntityComponent");
    void* crowdLodClass  = FindClassInAssemblies(asms, asmCount, "Beyond.NPC.Lod", "NPCCrowdLOD");

    ResolveCharacterArtTags(artTagsClass);

    if (lodGroupClass) {
        g_miLodGroupForceLOD = FindMethodInHierarchy(lodGroupClass, "ForceLOD", 1);
        if (g_miLodGroupForceLOD) {
            g_fnLodGroupForceLOD = (tLodForceSetLod)((MethodInfoPrefix*)g_miLodGroupForceLOD)->methodPointer;
        }
    }
    if (qualityClass) {
        g_miQualityGetLodBias = FindMethodInHierarchy(qualityClass, "get_lodBias", 0);
        g_miQualitySetLodBias = FindMethodInHierarchy(qualityClass, "set_lodBias", 1);
        g_miQualityGetMaxLod  = FindMethodInHierarchy(qualityClass, "get_maximumLODLevel", 0);
        g_miQualitySetMaxLod  = FindMethodInHierarchy(qualityClass, "set_maximumLODLevel", 1);
        if (g_miQualityGetLodBias) g_fnQualityGetLodBias = (tLodStaticGetFloat)((MethodInfoPrefix*)g_miQualityGetLodBias)->methodPointer;
        if (g_miQualitySetLodBias) g_fnQualitySetLodBias = (tLodStaticSetFloat)((MethodInfoPrefix*)g_miQualitySetLodBias)->methodPointer;
        if (g_miQualityGetMaxLod)  g_fnQualityGetMaxLod  = (tLodStaticGetInt)((MethodInfoPrefix*)g_miQualityGetMaxLod)->methodPointer;
        if (g_miQualitySetMaxLod)  g_fnQualitySetMaxLod  = (tLodStaticSetInt)((MethodInfoPrefix*)g_miQualitySetMaxLod)->methodPointer;
    }
    if (cullClass) {
        g_miSetArtTagLODBias = FindMethodInHierarchy(cullClass, "SetArtTagLODBias", 2);
        g_miSetParentLODBias = FindMethodInHierarchy(cullClass, "set_parentLODBias", 1);
        if (g_miSetArtTagLODBias) g_fnSetArtTagLODBias = (tLodSetArtTagBias)((MethodInfoPrefix*)g_miSetArtTagLODBias)->methodPointer;
        if (g_miSetParentLODBias) g_fnSetParentLODBias = (tLodStaticSetFloat)((MethodInfoPrefix*)g_miSetParentLODBias)->methodPointer;
    }
    if (pipeClass) {
        g_miGetCurrentPipeline = FindMethodInHierarchy(pipeClass, "get_currentPipeline", 0);
        g_miEnableForceLOD0    = FindMethodInHierarchy(pipeClass, "EnableForceLOD0", 0);
        g_miDisableForceLOD0   = FindMethodInHierarchy(pipeClass, "DisableForceLOD0", 0);
        g_miRegisterArtTagBias = FindMethodInHierarchy(pipeClass, "RegisterArtTagLODBias", 0);
        g_miCheckGlobalSetting = FindMethodInHierarchy(pipeClass, "CheckGloablSetting", 0);
        if (g_miGetCurrentPipeline) g_fnGetCurrentPipeline = (tLodStaticGetObj)((MethodInfoPrefix*)g_miGetCurrentPipeline)->methodPointer;
        if (g_miEnableForceLOD0)    g_fnEnableForceLOD0    = (tLodVoidInstance)((MethodInfoPrefix*)g_miEnableForceLOD0)->methodPointer;
        if (g_miDisableForceLOD0)   g_fnDisableForceLOD0   = (tLodVoidInstance)((MethodInfoPrefix*)g_miDisableForceLOD0)->methodPointer;
    }
    if (modelCompClass) {
        g_miModelOnLoaded    = FindMethodInHierarchy(modelCompClass, "OnModelLoaded", 0);
        g_miModelForceSetLod = FindMethodInHierarchy(modelCompClass, "ForceSetLod", 1);
    }
    if (viewPartClass) {
        g_miPartRecoverVis  = FindMethodInHierarchy(viewPartClass, "_RecoverRenderVisibility", 0);
        g_miPartForceSetLod = FindMethodInHierarchy(viewPartClass, "ForceSetLod", 1);
    }
    if (npcAvatarClass) {
        g_miNpcSetUpLodCfg    = FindMethodInHierarchy(npcAvatarClass, "SetUpLodConfig", 0);
        g_miNpcSyncLodSetting = FindMethodInHierarchy(npcAvatarClass, "SyncLodSetting", 1);
        g_miNpcForceSetLod    = FindMethodInHierarchy(npcAvatarClass, "ForceSetLod", 1);
    }
    if (crowdCompClass) {
        g_miCrowdCompForceSetLod = FindMethodInHierarchy(crowdCompClass, "ForceSetLod", 1);
    }
    if (crowdLodClass) {
        g_miNpcLodGetIsCulled = FindMethodInHierarchy(crowdLodClass, "get_isCulled", 0);
        g_miNpcLodGetIsLoaded = FindMethodInHierarchy(crowdLodClass, "get_isLoadedModel", 0);
        g_miCanUpdateCloth    = FindMethodInHierarchy(crowdLodClass, "CanUpdateBeyondCloth", 0);
        g_miCanUpdateFace     = FindMethodInHierarchy(crowdLodClass, "CanUpdateFace", 0);
        if (g_miNpcLodGetIsCulled) g_fnNpcLodGetIsCulled = (tLodBoolInstance)((MethodInfoPrefix*)g_miNpcLodGetIsCulled)->methodPointer;
        if (g_miNpcLodGetIsLoaded) g_fnNpcLodGetIsLoaded = (tLodBoolInstance)((MethodInfoPrefix*)g_miNpcLodGetIsLoaded)->methodPointer;
    }

    if (!g_methodTMPSetText || !g_methodComponentGetGameObject || !g_methodObjectGetName) {
        Log("[ERROR] Missing required methods (set_text=%p, get_gameObject=%p, get_name=%p)",
            g_methodTMPSetText, g_methodComponentGetGameObject, g_methodObjectGetName);
        if (attachedThread && p_il2cpp_thread_detach) p_il2cpp_thread_detach(attachedThread);
        return 1;
    }

    Log("[IL2CPP] Resolved helpers: m_CachedPtr=+0x%zx m_maxVis=+0x%zx m_propChanged=+0x%zx "
        "SetArtTagLODBias=%p EnableForceLOD0=%p ArtTags=%zu",
        g_offsetCachedPtr, g_offsetMaxVisibleCharacters, g_offsetHavePropertiesChanged,
        (void*)(uintptr_t)g_fnSetArtTagLODBias, (void*)(uintptr_t)g_fnEnableForceLOD0, g_charArtTagCount);

    // Pre-allocate all static constant strings once so runtime never calls il2cpp_string_new
    g_emptyStrHandle        = NewPinnedStaticStrHandle("", &g_cachedEmptyStr);
    g_strWatermarkUidFullH  = NewPinnedStaticStrHandle("UINode/UIRoot/UIDPanelPanel/Main/TextNode/Text", &g_strWatermarkUidFull);
    g_strWatermarkPingFullH = NewPinnedStaticStrHandle("UINode/UIRoot/UIDPanelPanel/Main/TextNode/PingCon", &g_strWatermarkPingFull);
    g_strWatermarkParentH   = NewPinnedStaticStrHandle("UINode/UIRoot/UIDPanelPanel/Main/TextNode", &g_strWatermarkParent);
    g_strChildTextH         = NewPinnedStaticStrHandle("Text", &g_strChildText);
    g_strChildPingConH      = NewPinnedStaticStrHandle("PingCon", &g_strChildPingCon);

    if (attachedThread && p_il2cpp_thread_detach) {
        p_il2cpp_thread_detach(attachedThread);
        attachedThread = NULL;
    }

    // Publish g_mainThreadId AFTER all IL2CPP metadata & static strings are ready,
    // right before arming MinHook trampolines.
    MemoryBarrier();
    g_mainThreadId = resolvedMainTid;
    MemoryBarrier();

    MH_STATUS mhInit = MH_Initialize();
    if (mhInit != MH_OK && mhInit != MH_ERROR_ALREADY_INITIALIZED) {
        Log("[ERROR] MH_Initialize failed: %d", (int)mhInit);
        return 1;
    }

    void* pShutdown = (void*)(uintptr_t)GetProcAddress(g_hGameAssembly, "il2cpp_shutdown");
    if (pShutdown && MH_CreateHook(pShutdown, (void*)(uintptr_t)hkIl2CppShutdown, (void**)&g_origIl2CppShutdown) == MH_OK) {
        MH_EnableHook(pShutdown);
    }
    if (g_methodInternalApplicationQuit) {
        void* pQuit = ((MethodInfoPrefix*)g_methodInternalApplicationQuit)->methodPointer;
        if (pQuit && MH_CreateHook(pQuit, (void*)(uintptr_t)hkAppQuit, (void**)&g_origAppQuit) == MH_OK) {
            MH_EnableHook(pQuit);
        }
    }

    void* setTextTarget = ((MethodInfoPrefix*)g_methodTMPSetText)->methodPointer;
    if (!setTextTarget ||
        MH_CreateHook(setTextTarget, (void*)(uintptr_t)hkTMPSetText, (void**)&g_origSetText) != MH_OK ||
        MH_EnableHook(setTextTarget) != MH_OK) {
        Log("[ERROR] Failed to hook TMP_Text.set_text (%p)", setTextTarget);
        return 1;
    }
    Log("[Hook] TMP_Text.set_text hooked at %p", setTextTarget);

    void* genTarget = NULL;
    if (g_methodGenerateTextMesh && g_offsetMaxVisibleCharacters != (size_t)-1) {
        genTarget = ((MethodInfoPrefix*)g_methodGenerateTextMesh)->methodPointer;
        if (genTarget && genTarget != setTextTarget) {
            if (MH_CreateHook(genTarget, (void*)(uintptr_t)hkGenerateTextMesh, (void**)&g_origGenerateTextMesh) == MH_OK &&
                MH_EnableHook(genTarget) == MH_OK) {
                g_generateMeshHooked = 1;
                Log("[Hook] TextMeshProUGUI.GenerateTextMesh hooked at %p (m_maxVisibleCharacters=+0x%zx)",
                    genTarget, g_offsetMaxVisibleCharacters);
            } else {
                Log("[WARN] Failed to hook GenerateTextMesh (%p)", genTarget);
            }
        }
    } else {
        Log("[WARN] GenerateTextMesh fallback skipped (method=%p, offset=0x%zx)",
            g_methodGenerateTextMesh, g_offsetMaxVisibleCharacters);
    }

    void* canvasTarget = NULL;
    if (g_methodCanvasWillRender) {
        canvasTarget = ((MethodInfoPrefix*)g_methodCanvasWillRender)->methodPointer;
        if (canvasTarget && canvasTarget != setTextTarget && canvasTarget != genTarget) {
            if (MH_CreateHook(canvasTarget, (void*)(uintptr_t)hkCanvasWillRender, (void**)&g_origCanvasWillRender) == MH_OK &&
                MH_EnableHook(canvasTarget) == MH_OK) {
                Log("[Hook] Canvas.SendWillRenderCanvases hooked at %p (instant 1-frame GUI sync)",
                    canvasTarget);
            }
        }
    }

    if (g_methodEventSystemUpdate) {
        void* esTarget = ((MethodInfoPrefix*)g_methodEventSystemUpdate)->methodPointer;
        if (esTarget && esTarget != setTextTarget && esTarget != genTarget && esTarget != canvasTarget) {
            if (MH_CreateHook(esTarget, (void*)(uintptr_t)hkEventSystemUpdate, (void**)&g_origEventSystemUpdate) == MH_OK &&
                MH_EnableHook(esTarget) == MH_OK) {
                Log("[Hook] EventSystem.Update hooked at %p (main-thread frame pump)",
                    esTarget);
            }
        }
    }

    // Arm 3-Layer Force LOD0 Hooks (unless legacy standalone EFMI-ForceLOD0.dll is loaded)
    if (GetModuleHandleW(L"EFMI-ForceLOD0.dll") != NULL) {
        Log("[WARN] Standalone EFMI-ForceLOD0.dll detected; skipping built-in LOD0 hooks! Please delete EFMI-ForceLOD0.dll.");
    } else {
        int lodArmed = 0;
        lodArmed += InstallLodMethodHook("HGRenderPipeline.CheckGloablSetting",    g_miCheckGlobalSetting,   (void*)(uintptr_t)hkCheckGlobalSetting,   (void**)&g_origCheckGlobalSetting);
        lodArmed += InstallLodMethodHook("HGRenderPipeline.RegisterArtTagLODBias", g_miRegisterArtTagBias,   (void*)(uintptr_t)hkRegisterArtTagLODBias,(void**)&g_origRegisterArtTagBias);
        lodArmed += InstallLodMethodHook("BaseModelComponent.OnModelLoaded",       g_miModelOnLoaded,        (void*)(uintptr_t)hkModelOnLoaded,        (void**)&g_origModelOnLoaded);
        lodArmed += InstallLodMethodHook("BaseModelComponent.ForceSetLod",         g_miModelForceSetLod,     (void*)(uintptr_t)hkModelForceSetLod,     (void**)&g_origModelForceSetLod);
        lodArmed += InstallLodMethodHook("BaseModelViewPart._RecoverRenderVis",    g_miPartRecoverVis,       (void*)(uintptr_t)hkPartRecoverVis,       (void**)&g_origPartRecoverVis);
        lodArmed += InstallLodMethodHook("BaseModelViewPart.ForceSetLod",          g_miPartForceSetLod,      (void*)(uintptr_t)hkPartForceSetLod,      (void**)&g_origPartForceSetLod);
        lodArmed += InstallLodMethodHook("NPCAvatar.SetUpLodConfig",               g_miNpcSetUpLodCfg,       (void*)(uintptr_t)hkNpcSetUpLodCfg,       (void**)&g_origNpcSetUpLodCfg);
        lodArmed += InstallLodMethodHook("NPCAvatar.SyncLodSetting",               g_miNpcSyncLodSetting,    (void*)(uintptr_t)hkNpcSyncLodSetting,    (void**)&g_origNpcSyncLodSetting);
        lodArmed += InstallLodMethodHook("NPCAvatar.ForceSetLod",                  g_miNpcForceSetLod,       (void*)(uintptr_t)hkNpcForceSetLod,       (void**)&g_origNpcForceSetLod);
        lodArmed += InstallLodMethodHook("NPCCrowdEntityComponent.ForceSetLod",    g_miCrowdCompForceSetLod, (void*)(uintptr_t)hkCrowdCompForceSetLod, (void**)&g_origCrowdCompForceSetLod);
        lodArmed += InstallLodMethodHook("NPCCrowdLOD.CanUpdateBeyondCloth",       g_miCanUpdateCloth,       (void*)(uintptr_t)hkCanUpdateCloth,       (void**)&g_origCanUpdateCloth);
        lodArmed += InstallLodMethodHook("NPCCrowdLOD.CanUpdateFace",              g_miCanUpdateFace,        (void*)(uintptr_t)hkCanUpdateFace,        (void**)&g_origCanUpdateFace);
        if (lodArmed > 0) {
            MemoryBarrier();
            g_lodHooksArmed = 1;
            Log("[LOD0] Armed %d Force-LOD0 hooks (initial lod_mode=%d, cloth_face=%d)",
                lodArmed, (int)g_lodMode, (int)g_keepFarClothFace);
        }
    }

    Log("[Ready] All active hooks & unified pure-Win32 GUI panel armed (v1.3.0).");
    return 0;
}

// ============================================================================
// DLL Entry Point
// ============================================================================

static int IsAllowedHostProcess(void) {
    wchar_t exePath[MAX_PATH] = {0};
    if (!GetModuleFileNameW(NULL, exePath, MAX_PATH)) return 0;
    const wchar_t* base = wcsrchr(exePath, L'\\');
    if (!base) base = wcsrchr(exePath, L'/');
    base = base ? (base + 1) : exePath;
    if (_wcsicmp(base, L"Endfield.exe") == 0) return 1;

    wchar_t selfTest[8] = {0};
    if (GetEnvironmentVariableW(L"HIDE_UID_SELFTEST", selfTest, 8) > 0 &&
        wcscmp(selfTest, L"1") == 0) {
        return 1;
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_hSelfModule = hModule;
        DisableThreadLibraryCalls(hModule);

        if (!IsAllowedHostProcess()) {
            return TRUE;
        }

        wchar_t mutexName[96] = {0};
        _snwprintf(mutexName, 95, L"Local\\Endfield_HideUID_InstanceGuard_%lu",
                   (unsigned long)GetCurrentProcessId());
        HANDLE hMutex = CreateMutexW(NULL, TRUE, mutexName);
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            if (hMutex) CloseHandle(hMutex);
            return TRUE;
        }

        InitModulePaths(hModule);
        g_tlsReentrySlot = TlsAlloc();

        HMODULE pinned = NULL;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           (LPCWSTR)(uintptr_t)DllMain, &pinned);

        HANDLE hThread = CreateThread(NULL, 0, InitThread, NULL, 0, NULL);
        if (hThread) CloseHandle(hThread);
    } else if (reason == DLL_PROCESS_DETACH) {
        InterlockedExchange(&g_hookDisabled, 1);
    }
    return TRUE;
}
