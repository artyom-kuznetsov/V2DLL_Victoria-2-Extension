// CCore_PatchBridge.cpp - patch.dll helpers that query the loader.
//
// patch.dll does not compile CCore_ModLoader.cpp: creatinecore.dll owns the
// plugin/submod list. These two symbols forward to its exports so the frontend
// submod label and the crash VEH keep seeing plugin images.
#include <windows.h>
#include <stdio.h>
#include "CCore_Shared.h"

#ifdef V2_PATCH_ONLY

static FARPROC CoreExport(const char* name)
{
    HMODULE core = GetModuleHandleA("creatinecore.dll");
    if (!core)
        return 0;
    FARPROC fn = GetProcAddress(core, name);
    if (!fn)
    {
        char decorated[96];
        _snprintf_s(decorated, sizeof(decorated), _TRUNCATE, "_%s", name);
        fn = GetProcAddress(core, decorated);
    }
    return fn;
}

int V2_GetRunningPlugins(char names[][64], int maxCount)
{
    typedef int (__cdecl* tFn)(char[][64], int);
    static tFn fn = 0;
    static bool resolved = false;
    if (!resolved)
    {
        resolved = true;
        fn = (tFn)CoreExport("CCore_GetRunningPlugins");
    }
    if (!fn)
        return 0;
    int n = 0;
    __try
    {
        n = fn(names, maxCount);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        n = 0;
    }
    return n;
}

bool V2_AddrInPlugin(DWORD addr)
{
    typedef int (__cdecl* tFn)(DWORD);
    static tFn fn = 0;
    static bool resolved = false;
    if (!resolved)
    {
        resolved = true;
        fn = (tFn)CoreExport("CCore_AddrInPlugin");
    }
    if (!fn)
        return false;
    int result = 0;
    __try
    {
        result = fn(addr);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        result = 0;
    }
    return result != 0;
}

#endif
