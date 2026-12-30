// CCore_Shared.h - symbols that V2TechButton.cpp exposes to the other
// translation units of the DLL, and what those units export back.
#pragma once
#include <windows.h>
typedef void(__fastcall* tCoreEffectFactory)(void* self, void* edx, void* ctx, int keyId);

// --- defined in V2TechButton.cpp ---
extern DWORD g_base;                                  // game image base
void   Log(const char* fmt, ...);
bool   V2_MultiplePrimaryCulturesEnabled();
bool   V2_DebugLogEnabled();                          // DEBUG_LOG setting
bool   PatchSlot(DWORD rvaVtable, int slotIndex, void* replacement, void** outOriginal);
bool   StealToTrampoline(DWORD rva, unsigned steal, unsigned char* tramp, int trampSize,
                         const unsigned char* expect, void* hook, void** orig, const char* tag, bool quietFailure = false);
double ConsParseNumber(const char* s);
const char* V2_OwnDir();                              // folder z_CreatineCore\ (holds creatinecore.dll), no trailing "\\"

// --- defined in CCore_AssimilateBlock.cpp ---
bool InstallJoinWarScriptEffect();
bool CaptureJoinWarScriptEffect(void* self, void* edx, void* ctx, int keyId, tCoreEffectFactory originalFactory);
bool   InstallAssimilateBlock();
bool   InstallCreatePopEffect();
bool   CoreLocalizeKeyToGameString(const char* key, void* outputGameString);
bool   CoreLocalizeKeyToBuffer(const char* key, char* output, unsigned outputCapacity);
bool   CoreFormatLocalizationToBuffer(const char* key, const char* token1, const char* value1, const char* token2, const char* value2, char* output, unsigned outputCapacity);
bool   CoreLocalizeKeyWithTwoReplacementsToGameString(const char* key, const char* token1, const char* value1, const char* token2, const char* value2, void* outputGameString);
void*  CoreFindTooltipEventScope(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9, uintptr_t a10);
void   CoreFreeGameString(void* gameString);
bool   InstallEffectFactoryHook(bool quietFailure = false);       // shared router of the block-form script effects
bool   InstallExtendedUnitRecruitmentRules();

bool   InitializeUnitLookup();
bool   V2_IsExpectedInventionStackProbe();
bool   InstallUnitDeactivationFix();

// --- defined in CCore_ProvinceFlags.cpp ---
bool   InstallProvinceTriggerExtensions(bool enableProvinceFlags, bool enableCountryReligion, bool enableUnitEnabled);
bool   InstallNewPopModifiers();
bool   InstallMultiPrimaryCulture();
bool   CaptureAcceptedPrimaryPreview(void* self, void* edx, void* ctx, int keyId, tCoreEffectFactory originalFactory);
bool   CaptureMultiPrimaryCultureEffect(void* self, void* edx, void* ctx, int keyId,
                                        tCoreEffectFactory originalFactory);
bool   IsAdditionalPrimaryCulture(void* country, void* culture);
bool   IsPrimaryCultureForCountry(void* country, void* culture);
int    CountCountryPrimaryCultures(void* country);

// --- defined in CCore_DelayedEventFrom.cpp ---
bool   InstallDelayedEventFrom(bool applyFix);

// --- defined in CCore_IfElseOperators.cpp ---

bool   InstallIfElseOperators();
bool   CaptureIfElseOperator(void* self, void* edx, void* ctx, int keyId,
                                tCoreEffectFactory originalFactory);
void   IfElseOperatorBeforeFactory(void* self);

// --- defined in CCore_UnitScriptEffects.cpp ---
bool InstallUnitScriptEffects();
bool InstallInventionScriptEffects();
bool InstallSubstateScriptEffects();
bool CreateSubstateFromConsole(const char* actorTag, const char* targetTag);
bool InstallCreateSubstateConsoleCommand();
void __stdcall ProcessSubstateAfterCountryRecalculate(void* country);
void __stdcall ProcessSubstateAfterGreatPowerRebuild();
bool CaptureSubstateScriptEffect(void* self, void* edx, void* ctx, int keyId,
                                tCoreEffectFactory originalFactory);
bool SetCountryUnitEnabled(void* country, const char* unitName, bool enabled);
bool InstallUnitConsoleCommands();
unsigned char* __cdecl ActivateUnitConsoleCommand(unsigned char* result, const void* args);
unsigned char* __cdecl DeactivateUnitConsoleCommand(unsigned char* result, const void* args);
bool GetCountryUnitEnabled(void* country, const char* unitName, bool* enabled);
bool UnitScriptEffectMatchesInvention(void* invention, const char* unitName, bool activate);
bool ResolveUnitDefinitionByName(const char* unitName, void** unitDefinition);
bool CaptureUnitScriptEffect(void* self, void* edx, void* ctx, int keyId,
                                tCoreEffectFactory originalFactory);

// --- defined in CCore_PopMergeIdentity.cpp ---
bool   InstallMovePopBlock();
bool   InstallPopMergeIdentity();
bool   InstallMonthlyPopMergeReligionGuard();
int    InstallNaturalAssimilationFix();
bool   InstallQueuedPopReligionGuard();
bool   MovePopBlockEnabled();
void   CaptureMovePopBlock(void* effect, void* ctx, int keyId, int token);

// --- defined in CCore_ModLoader.cpp ---
// Loads "<modFolder>\v2dll_mod.dll" and "<modFolder>\ccore_mod.dll" if present (modFolder = running -mod= path).
void   LoadV2Mods(const char* modFolder);
// Loads every "<z_CreatineCore folder>\dll_Submods\*.dll" (creates the folder if missing).
void   LoadV2Submods();
// Names (no ".dll") of all plugin DLLs that are running (mod folders + dll_Submods), in load order; returns how many were copied.
int    V2_GetRunningPlugins(char names[][64], int maxCount);
// True when `addr` lies inside the image of a loaded plugin DLL (their __try-caught exceptions are not crashes).
bool   V2_AddrInPlugin(DWORD addr);

void ConfigureExtendedCountryPrimaryPopModifiers(bool enabled);
void ConfigureExtendedCountryAcceptedPopModifiers(bool enabled);
void ConfigureExtendedCountryColonialPopModifiers(bool enabled);
int GetTechPrimaryPopModifier(unsigned countryIndex, bool militancy);
int GetTechAcceptedPopModifier(unsigned countryIndex, bool militancy);
int GetTechColonialPopModifier(unsigned countryIndex, bool militancy);
bool InstallMultiPrimaryVoting();

bool ReadAssimilationDefine(const char*,const char*);
void ConfigureMultipleAssimilation(bool);
bool AssimilationOrderReady();
bool ReadAssimilationCultures(char*,void**,int,int&,int&);

bool IsOwnedPopMembershipRefresh();
