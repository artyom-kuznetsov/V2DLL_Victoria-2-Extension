#include "CCore_Shared.h"
#include <string.h>

// Victoria II 3.04 sites. Leave the vanilla weight arithmetic and
// accepted-culture branches in place.
static int __cdecl VoteCultureIsPrimary(void* country, void* culture)
{
    __try
    {
        if (!country || !culture) return 0;
        if (*(void**)((char*)country + 0xE64) == culture) return 1;
        return IsPrimaryCultureForCountry(country, culture) ? 1 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static void* g_voteWeightYes;
static void* g_voteWeightNo;
static void* g_voteWeightOriginal;
__declspec(align(16)) static unsigned char g_voteWeightCode[32];
static const unsigned char g_voteWeightSig[] = { 0x8B, 0x83, 0x64, 0x0E, 0x00, 0x00, 0x3B, 0x41, 0x6C, 0x74, 0x4E };
__declspec(naked) static void VoteWeightThunk()
{
    __asm {
        pushfd
        pushad
        push dword ptr [ecx+6Ch]
        push ebx
        mov ebp, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [ebp+4]
        push dword ptr [ebp]
        call VoteCultureIsPrimary
        add esp, 8
        fxrstor [esp]
        lea esp, [ebp+8]
        test eax, eax
        jz miss
        popad
        popfd
        jmp dword ptr [g_voteWeightYes]
    miss:
        popad
        popfd
        jmp dword ptr [g_voteWeightNo]
    }
}

static void* g_votePoliticsYes;
static void* g_votePoliticsNo;
static void* g_votePoliticsOriginal;
__declspec(align(16)) static unsigned char g_votePoliticsCode[32];
static const unsigned char g_votePoliticsSig[] = { 0x3B, 0x82, 0x64, 0x0E, 0x00, 0x00, 0x75, 0x13 };
__declspec(naked) static void VotePoliticsThunk()
{
    __asm {
        pushfd
        pushad
        push eax
        push edx
        mov ebp, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [ebp+4]
        push dword ptr [ebp]
        call VoteCultureIsPrimary
        add esp, 8
        fxrstor [esp]
        lea esp, [ebp+8]
        test eax, eax
        jz miss
        popad
        popfd
        jmp dword ptr [g_votePoliticsYes]
    miss:
        popad
        popfd
        jmp dword ptr [g_votePoliticsNo]
    }
}

static void* g_voteStateResidencyYes;
static void* g_voteStateResidencyNo;
static void* g_voteStateResidencyOriginal;
__declspec(align(16)) static unsigned char g_voteStateResidencyCode[32];
static const unsigned char g_voteStateResidencySig[] = { 0x39, 0xB2, 0x64, 0x0E, 0x00, 0x00, 0x74, 0x68 };
__declspec(naked) static void VoteStateResidencyThunk()
{
    __asm {
        pushfd
        pushad
        push esi
        push edx
        mov ebp, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [ebp+4]
        push dword ptr [ebp]
        call VoteCultureIsPrimary
        add esp, 8
        fxrstor [esp]
        lea esp, [ebp+8]
        test eax, eax
        jz miss
        popad
        popfd
        jmp dword ptr [g_voteStateResidencyYes]
    miss:
        popad
        popfd
        jmp dword ptr [g_voteStateResidencyNo]
    }
}

static void* g_voteStateLimitedYes;
static void* g_voteStateLimitedNo;
static void* g_voteStateLimitedOriginal;
__declspec(align(16)) static unsigned char g_voteStateLimitedCode[32];
static const unsigned char g_voteStateLimitedSig[] = { 0x3B, 0xB2, 0x64, 0x0E, 0x00, 0x00, 0x74, 0x1A };
__declspec(naked) static void VoteStateLimitedThunk()
{
    __asm {
        pushfd
        pushad
        push esi
        push edx
        mov ebp, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [ebp+4]
        push dword ptr [ebp]
        call VoteCultureIsPrimary
        add esp, 8
        fxrstor [esp]
        lea esp, [ebp+8]
        test eax, eax
        jz miss
        popad
        popfd
        jmp dword ptr [g_voteStateLimitedYes]
    miss:
        popad
        popfd
        jmp dword ptr [g_voteStateLimitedNo]
    }
}

bool InstallMultiPrimaryVoting()
{
    if (memcmp((void*)(g_base + 0x563DC8), g_voteWeightSig, sizeof(g_voteWeightSig)) != 0)
    {
        Log("MultiPrimaryVoting: signature mismatch at RVA %06X", 0x563DC8);
        return false;
    }
    if (memcmp((void*)(g_base + 0x120786), g_votePoliticsSig, sizeof(g_votePoliticsSig)) != 0)
    {
        Log("MultiPrimaryVoting: signature mismatch at RVA %06X", 0x120786);
        return false;
    }
    if (memcmp((void*)(g_base + 0x0D13DD), g_voteStateResidencySig, sizeof(g_voteStateResidencySig)) != 0)
    {
        Log("MultiPrimaryVoting: signature mismatch at RVA %06X", 0x0D13DD);
        return false;
    }
    if (memcmp((void*)(g_base + 0x0D142B), g_voteStateLimitedSig, sizeof(g_voteStateLimitedSig)) != 0)
    {
        Log("MultiPrimaryVoting: signature mismatch at RVA %06X", 0x0D142B);
        return false;
    }
    bool ok = true;
    g_voteWeightYes = (void*)(g_base + 0x563E21);
    g_voteWeightNo = (void*)(g_base + 0x563DD3);
    ok &= StealToTrampoline(0x563DC8, sizeof(g_voteWeightSig), g_voteWeightCode,
        sizeof(g_voteWeightCode), g_voteWeightSig, (void*)&VoteWeightThunk,
        &g_voteWeightOriginal, "MultiPrimaryVoting/Weight");
    g_votePoliticsYes = (void*)(g_base + 0x12078E);
    g_votePoliticsNo = (void*)(g_base + 0x1207A1);
    ok &= StealToTrampoline(0x120786, sizeof(g_votePoliticsSig), g_votePoliticsCode,
        sizeof(g_votePoliticsCode), g_votePoliticsSig, (void*)&VotePoliticsThunk,
        &g_votePoliticsOriginal, "MultiPrimaryVoting/Politics");
    g_voteStateResidencyYes = (void*)(g_base + 0x0D144D);
    g_voteStateResidencyNo = (void*)(g_base + 0x0D13E5);
    ok &= StealToTrampoline(0x0D13DD, sizeof(g_voteStateResidencySig), g_voteStateResidencyCode,
        sizeof(g_voteStateResidencyCode), g_voteStateResidencySig, (void*)&VoteStateResidencyThunk,
        &g_voteStateResidencyOriginal, "MultiPrimaryVoting/StateResidency");
    g_voteStateLimitedYes = (void*)(g_base + 0x0D144D);
    g_voteStateLimitedNo = (void*)(g_base + 0x0D1433);
    ok &= StealToTrampoline(0x0D142B, sizeof(g_voteStateLimitedSig), g_voteStateLimitedCode,
        sizeof(g_voteStateLimitedCode), g_voteStateLimitedSig, (void*)&VoteStateLimitedThunk,
        &g_voteStateLimitedOriginal, "MultiPrimaryVoting/StateLimited");
    Log("MultiPrimaryVoting: %s", ok ? "all 4 sites installed" : "one or more sites failed");
    return ok;
}
