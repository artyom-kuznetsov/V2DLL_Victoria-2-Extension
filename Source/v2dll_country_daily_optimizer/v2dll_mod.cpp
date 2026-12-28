// Relation/country-pair prefetch, indexed AI target lookup, pop-chain/identity prefetch,
// optional timing, and opt-in empty-country skips for Victoria II 3.04.
// Enable prefetch with V2DLL_PREFETCH_RELATION_HOTSPOTS=1; enable timing with
// V2DLL_PROFILE_COUNTRY_DAILY=1 in the game process environment. Optionally
// avoid the plugin's speculative relation prefetch for countries with no
// provinces using V2DLL_PREFETCH_LIVING_COUNTRIES_ONLY=1.
// The skip settings are separate INI options and default off. With them off,
// every hooked native routine is called once and game-state behavior is preserved.
// block_puppets_from_great_powers defaults on and prevents a country with an
// overlord from being promoted to Great Power, matching the one-province rule.
// great_nations_count_override values above 8 also clamp the Great Power window
// loops to the eight vanilla GUI controls, so the extra powers do not crash the
// diplomacy/production windows.
//
// Puppet / vassal diplomacy ([Puppets], all default 1; every player must use the
// same values in multiplayer):
//   allow_justify_puppets      a CB can be justified against a vassal or a substate
//   allow_puppet_justify       a vassal/substate can justify a CB against any country
//   allow_puppet_add_wargoal   a vassal/substate can add a war goal against any country
//   allow_puppet_declare       a vassal/substate can declare war on any country
//   allow_declare_puppets      war can be declared on a vassal or a substate
//   no_puppet_war_autocancel   the daily tick no longer removes a vassal/substate war leader
//   allow_peace_with_puppets   peace can be negotiated with a vassal or a substate
//   allow_puppet_peace         a vassal/substate can negotiate peace with any country
//   allow_puppet_occupations   a vassal/substate keeps the provinces it occupies
//   allow_puppet_ai_diplomacy  an AI vassal/substate can pick non-overlord CB/war targets
//
// The peace keys patch CPeaceAction's vtable, which is the same object used by
// the player UI, CDiplomaticActionCommand_Validate and the AI (AI_ManagePeace
// and AI_EvaluatePeaceOffer both call DiplomaticAction_CanPerform), so the AI
// uses them too instead of being player-only.
//
// Host-only kick ([Multiplayer]): host_only_kick=1 hides the pre-start lobby
// button_kick control on every client (the host keeps it). The click path is
// the native button_kick handler, so the kick itself behaves exactly like
// resigning from the lobby. The native per-row button keeps the position from
// interface/ingamelobby.gui (205,2); the plugin no longer moves it. The same
// key also enables one kick button per row in the in-game Tab player list:
// interface/menubar.gui puts a `v2dll_kick` button in player_entry (above the
// player name, used with few players) and in short_player_entry (above the
// country flag, used with many players). The plugin walks the row list
// (gameObj+0x1618) and the session player list in parallel after every
// rebuild, registers one delegate per row and shows the button only on the
// host and never on its own row. A click repeats the native kick sequence:
// session vtable +0x40 (remove, which returns the client to the menu),
// CAddPlayer (FUN_0072BA30) and CStartAICommand 0x18D for the country tag.
// Set host_only_kick=0 to disable the feature.

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <ctype.h>
#include <time.h>
#include <string>
#include <vector>
#include <xmmintrin.h>
#include <emmintrin.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#include "V2ModAPI.h"
#include "lobby_checksum_safe.h"
#include "config.h"
#include "features/multiplayer/oos_test.h"
#include "features/multiplayer/oos_log.h"
#include "features/multiplayer/oos_notice.h"
#include "features/multiplayer/state_checksum.h"
#include "features/multiplayer/sync_check.h"
#include "features/multiplayer/world_rng.h"
#include "hooks/memory.h"
#include "log.h"
#include "lobby_password_ui.h"

extern "C" void __cdecl v2dll_AiTargetMembershipThunk();
extern "C" void __cdecl v2dll_KeepPuppetRelationThunk();
extern "C" void __cdecl v2dll_JustifyPuppetSphereThunk();
extern "C" void __cdecl v2dll_GreatPowerMainEligibilityThunk();
extern "C" void __cdecl v2dll_GreatPowerCandidateEligibilityThunk();
extern "C" void __cdecl v2dll_GreatPowerVacancyEligibilityThunk();
extern "C" void __cdecl v2dll_GreatPowerCountLimitThunk();
extern "C" void __cdecl v2dll_GreatPowerRowCountLimitThunk();
extern "C" void __cdecl v2dll_GreatPowerProductionCountLimitThunk();
extern "C" void __cdecl v2dll_GreatPowerFlagLoopEcxThunk();
extern "C" void __cdecl v2dll_GreatPowerFlagLoopEdxThunk();
extern "C" void __cdecl v2dll_GreatPowerCountEsiLimitThunk();
extern "C" void __cdecl v2dll_GreatPowerNonGpCountLimitThunk();
extern "C" void __cdecl v2dll_GreatPowerFactsLoopLimitThunk();
extern "C" void __cdecl v2dll_GreatPowerCountFloorThunk();
extern "C" void __cdecl v2dll_GreatPowerInvestLoopLimitThunk();
extern "C" uint32_t g_v2dllGreatNationsCountFloor;
extern "C" uint32_t g_v2dllGreatPowerDiplomacyDisplayLimit;
extern "C" uint32_t g_v2dllGreatPowerProductionDisplayLimit;
extern "C" uintptr_t g_v2dllAiTargetFallbackAsm;
extern "C" uintptr_t g_v2dllAiTargetFoundAsm;
extern "C" uintptr_t g_v2dllAiTargetSearchAsm;
extern "C" volatile LONG g_v2dllKeepPuppetsWhenGreatPowerAsm;
extern "C" uintptr_t g_v2dllKeepPuppetsResumeAsm;
extern "C" uintptr_t g_v2dllJustifyPuppetAllowAsm;
extern "C" uintptr_t g_v2dllJustifyPuppetLoopAsm;

// Defined outside the anonymous namespace, next to the rehost helpers (inside
// the extern "C" block).
extern "C" const char* ActiveModDirectory();

namespace {

constexpr uint32_t kCallRva = 0x285ED1;       // VA 0x00685ED1
constexpr uint32_t kFunctionRva = 0x1091A0;   // VA 0x005091A0
constexpr uint32_t kPrePassCallRva = 0x285C2C; // VA 0x00685C2C
constexpr uint32_t kPrePassRva = 0x108590;     // VA 0x00508590
constexpr uint32_t kCapacityCallRva = 0x87483; // VA 0x00487483
constexpr uint32_t kCapacityRva = 0x122CF0;    // VA 0x00522CF0
constexpr uint32_t kCountryPairCallRva = 0x10B6B9; // VA 0x0050B6B9
constexpr uint32_t kCountryPairRva = 0x12FCD0;      // VA 0x0052FCD0
constexpr uint32_t kMapSceneCallRva = 0x2596B1; // VA 0x006596B1
constexpr uint32_t kMapSceneRva = 0x599BB0;     // VA 0x00999BB0
constexpr uint32_t kMapRenderCallRva = 0x2562C7; // VA 0x006562C7
constexpr uint32_t kMapRenderRva = 0x2592F0;     // VA 0x006592F0
constexpr uint32_t kWorldGlobalRva = 0xE588E8;
constexpr uint32_t kCountryManagerGlobalRva = 0xE587E4;
constexpr uint32_t kDailyTickCallRva = 0x283AB1; // VA 0x00683AB1
constexpr uint32_t kEconomyMonthlyTickRva = 0x2859C0; // VA 0x006859C0
constexpr uint32_t kDestroyArmyRva = 0x28AA10; // VA 0x0068AA10, native unlink + destroy
constexpr uint32_t kAiFrameUpdateRva = 0x2874C0; // VA 0x006874C0
constexpr uint32_t kAiTargetScanRva = 0x44B0F0; // VA 0x0084B0F0
constexpr uint32_t kAiTargetMembershipRva = 0x44B2CB; // VA 0x0084B2CB
constexpr uint32_t kAiTargetMembershipFallbackRva = 0x44B2EE; // VA 0x0084B2EE
constexpr uint32_t kAiTargetMembershipFoundRva = 0x44B303; // VA 0x0084B303
constexpr uint32_t kAiTargetMembershipSearchRva = 0x44B2D1; // VA 0x0084B2D1
// CEU3Graphics::ShowBasicLoadText: __thiscall(this=ECX, text, bClearScreen,
// bChangePicture), RET 0x0C. It redraws the whole loading screen per call.
constexpr uint32_t kLoadScreenShowTextRva = 0x3E1210; // VA 0x007E1210
// File stream checksum used by "Creating checksum for all files" (FUN_009DA400
// -> this virtual method). It folds every file byte in a branchy scalar loop.
constexpr uint32_t kFileChecksumRva = 0x5939A0; // VA 0x009939A0
constexpr uint32_t kGreatPowerPuppetCheckRva = 0x13D6A6; // VA 0x0053D6A6
constexpr uint32_t kGreatPowerMainEligibilityRva = 0x28D640; // VA 0x0068D640
constexpr uint32_t kGreatPowerCandidateEligibilityRva = 0x28C6C3; // VA 0x0068C6C3
constexpr uint32_t kGreatPowerVacancyEligibilityRva = 0x28D845; // VA 0x0068D845
// The vanilla interface defines only country_gp0..7, sort_by_gp0..7 and
// sort_by_gpflag0..7. Mods can ship their own country_diplomacy.gui with 16
// controls; the display limits are selected at load time from the active mod's
// interface (16 only when the mod ships the marked 16-control file, 8
// otherwise). Values above each window's limit stay active in the simulation
// but are hidden in windows that lack controls.
constexpr uint32_t kGreatPowerBaseDisplayLimit = 8;
constexpr uint32_t kGreatPowerModDisplayLimit = 16;
constexpr int kMaxGreatNationsCount = 32;
constexpr uint32_t kGreatPowerCountLimitRvas[] = {
    0x223589, // VA 0x00623589, FUN_00622270, sort_by_gp%d / diplomacy_greatpower_info
    0x227360, // VA 0x00627360, FUN_00625A50, country_gp%d
    0x2F6D0F, // VA 0x006F6D0F, FUN_006F53A0, country_gp%d
    0x2F3239, // VA 0x006F3239, FUN_006EFDB0, invest_non_gp_extra_info grid (first loop)
    0x2F3443, // VA 0x006F3443, FUN_006EFDB0, sort_by_gp%d (second loop, crash site)
    0x221DFF, // VA 0x00621DFF, FUN_00621C10, diplomacy tab show/hide loop over GP info widgets
};
constexpr uint32_t kGreatPowerFlagLoopEcxRva = 0x2F3CA8; // VA 0x006F3CA8, FUN_006F3C70
constexpr uint32_t kGreatPowerFlagLoopEdxRva = 0x22503A; // VA 0x0062503A, FUN_00625000
// FUN_00627580 (the diplomacy_country_facts builder) keeps the scaled count in
// ECX, runs the native division and stores count/1000 in ESI. It does not use
// the generic count thunk, so patch only the seven-byte tail after the division
// and clamp ESI to the diplomacy_greatpower_info controls that exist.
constexpr uint32_t kGreatPowerCountEsiLimitRva = 0x229540; // VA 0x00629540, FUN_00627580
// The non-Great-Power branch of FUN_00627580 (0x00629DB2) iterates the
// great_powers vector and looks up nongp_country_opinion%d for each entry. Its
// bound is (end-begin)/4, so a ninth Great Power reaches index 8, receives a
// NULL widget and crashes at 0x00629E36. Clamp the stored bound to the active
// diplomacy display limit.
constexpr uint32_t kGreatPowerNonGpCountLimitRva = 0x229DD8; // VA 0x00629DD8, FUN_00627580
// FUN_0061CA40 (the diplomacy country facts updater) walks the great_powers
// vector and retrieves the per-GP child control by index string. Its loop-count
// store at 0x0061F7B1 is clamped here as well: with only eight controls the
// ninth lookup returns NULL and crashes at 0x0061F7FD. This closes the crash
// that remained after the constructor was limited to eight entries.
constexpr uint32_t kGreatPowerFactsLoopCountRva = 0x21F7B1; // VA 0x0061F7B1, FUN_0061CA40, MOV [EBP-0x84],EAX
// FUN_006F4A00 (production/investment view update) walks the full great_powers
// vector and looks up GP investment panel widgets by index string "0".."N".
// If only the production display limit controls exist (8 in base game, 16 in a
// marked mod), indices above the limit return NULL and crash at 0x006F50EF.
// Replace the three stores that save the vector pointer/loop index/count with a
// CALL that clamps the loop bound to the production display limit.
constexpr uint32_t kGreatPowerInvestLoopLimitRva = 0x2F502E; // VA 0x006F502E, FUN_006F4A00
// EconomyManager_RebuildEconomicLists (0x0068D250) is the only consumer of the
// scaled GREAT_NATIONS_COUNT that decides how many countries keep Great Power
// status: it divides the define by 1000 and stores the result at [esp+0x10].
// If the mod's defines.lua was not updated (or another mod overrides it), that
// value stays at 8 and the configured ninth power is demoted to a secondary
// power. Replace the four-byte store (plus the following three-byte
// MOV EAX,[EBX+4], which the five-byte CALL would otherwise split) with a CALL
// that raises the count to the configured floor. The thunk reproduces both
// instructions and returns onto the two trailing NOPs.
constexpr uint32_t kGreatPowerCountFloorRva = 0x28D287; // VA 0x0068D287, EconomyManager_RebuildEconomicLists
constexpr uint32_t kCountryOverlordOffset = 0x0CFC;
constexpr uint32_t kCountryProvinceCountOffset = 0x0E4C;
constexpr uint32_t kPopResetCallRva = 0x79C90; // VA 0x004B9C90
constexpr uint32_t kPopResetRva = 0x55EBF0; // VA 0x0095EBF0
constexpr uint32_t kEventScanGateRva = 0x4A7D33; // VA 0x008A7D33
constexpr uint32_t kCountryEventMultiplierRva = 0x4A7DF7; // VA 0x008A7DF7
constexpr uint32_t kProvinceEventMultiplierRva = 0x4A7FD8; // VA 0x008A7FD8
// Puppet / vassal diplomacy. Slots 29 (+0x74) and 30 (+0x78) of the generic
// CDiplomaticAction gate (DiplomaticAction_CanPerform, 0x00911760) are the
// "a vassal/substate actor may only act on its overlord" and "a vassal/substate
// recipient may only be acted on by its overlord" rules. The predicate in the
// slot returns true to enforce the rule; false skips it.
constexpr uint32_t kPuppetVtMakeCbRva = 0xA343D4;       // CMakeCBAction::vftable
constexpr uint32_t kPuppetVtAddWarGoalRva = 0xA34334;   // CAddWarGoalAction::vftable
constexpr uint32_t kPuppetVtDeclareWarRva = 0xA34294;   // CDeclareWarAction::vftable
constexpr uint32_t kPuppetVtPeaceRva = 0xA34474;        // CPeaceAction::vftable
constexpr uint32_t kPuppetPredicateTrueRva = 0x631490;  // 0x00A31490: mov al,1; ret
constexpr uint32_t kPuppetPredicateFalseRva = 0x18CFD0; // 0x0058CFD0: xor al,al; ret
constexpr uint32_t kJustifyPuppetVassalJumpRva = 0x5271A2;   // 75 DC, CMakeCBAction_CanPerform
constexpr uint32_t kJustifyPuppetSubstateJumpRva = 0x5271AB; // 75 D3, CMakeCBAction_CanPerform
// The sphere check starts at 0x00927163 (CMP EAX,EDX / JE allow / MOV EDI,[ESI+0x14]).
// 0x00927180 is NOT private to that check: several later rejection branches jump
// to it with different register state (ECX may be a CCountry, ESI may be null).
// Hook the start of the check, never the shared reject label.
constexpr uint32_t kJustifyPuppetSphereCheckRva = 0x527163;  // 3B C2 74 24 8B
constexpr uint32_t kJustifyPuppetSphereLoopRva = 0x527170;   // native sphere-member loop
constexpr uint32_t kJustifyPuppetSphereAllowRva = 0x52718B;  // continue after the sphere check
constexpr uint32_t kWarCanDeclarePuppetExitRva = 0x53AB18;   // 75 7D, War_CanDeclare
constexpr uint32_t kWarReasonSubstateRva = 0x53B074;         // 74 77, War_CannotDeclareReason
constexpr uint32_t kWarReasonVassalRva = 0x53B109;           // 74 77, War_CannotDeclareReason
// Occupation attribution: FUN_004B50A0 normally climbs from a vassal/substate
// besieger to its overlord before giving the province to the controller.
constexpr uint32_t kPuppetOccupationSiteRva = 0x0B50D4;     // 80 B8 F5 0C 00 00 00, CMP [EAX+0xCF5]
constexpr uint32_t kPuppetOccupationResumeRva = 0x0B515B;   // non-subject continuation
// AI diplomacy: a subject AI is redirected to its overlord for CB/war targets
// and gets a -1000 opinion cut-off against anyone else.
constexpr uint32_t kPuppetAiTargetJumpRva = 0x45E22D;       // 75 11, target is vassal -> overlord ascent
constexpr uint32_t kPuppetAiTargetExitRva = 0x45E236;       // 0F 84 AC 00 00 00, target not a subject
constexpr uint32_t kPuppetAiTargetNormalRva = 0x45E2E8;     // normal target scoring
constexpr uint32_t kPuppetAiOpinionExitRva = 0x43EF06;      // 0F 84 3A 02 00 00, other is the overlord
constexpr uint32_t kPuppetAiOpinionNormalRva = 0x43F146;    // normal opinion scoring
constexpr uint32_t kPuppetWarTickRemoveDefender1Rva = 0x2841A6; // CALL 0x00936070 (first defender)
constexpr uint32_t kPuppetWarTickRemoveDefender2Rva = 0x2841DF; // CALL 0x00936070 (first attacker)
constexpr uint32_t kWarRemoveDefenderRva = 0x536070; // War_RemoveDefender, stdcall 4 args
// cancel_wars_with_missing_countries: the daily war tick (FUN_006840F0) only
// cancels a war when one side is literally empty. A war created by an event
// against a tag with no owned provinces keeps a valid CCountry in the side
// vector, so the side is never empty and the war stays at 100% warscore
// forever. The call below runs before the native tick; it removes those dead
// participants with the same helpers Country_Annex uses, and the native tick
// then finds the empty side and cancels the war.
constexpr uint32_t kWarTickCallRva = 0x2859E9;   // VA 0x006859E9, CALL 0x006840F0
constexpr uint32_t kWarTickRva = 0x2840F0;       // VA 0x006840F0
constexpr uint32_t kWarRemoveAttackerRva = 0x5351C0; // VA 0x009351C0, stdcall 4 args
constexpr uint32_t kWarListOffset = 0x0B3C;      // world+0xB3C, linked list of CWar
constexpr uint32_t kWarAttackerBeginOffset = 0x2C;
constexpr uint32_t kWarAttackerEndOffset = 0x30;
constexpr uint32_t kWarDefenderBeginOffset = 0x3C;
constexpr uint32_t kWarDefenderEndOffset = 0x40;
constexpr uint32_t kWarParticipantEntrySize = 8; // {char tag[4]; u32 countryIndex}
// Non-zero blocks the native empty-side cancellation in FUN_006840F0; the
// release_vassal war path (FUN_004E7290) sets it to 1, so such a war never
// cancels even once a side is empty. The CWar constructor zeroes it.
constexpr uint32_t kWarAutoCancelBlockedOffset = 8;
// date trigger ([ScriptExtensions] date_trigger): TriggerBlock_AddChild
// (FUN_008B33E0) has no native date condition. The keyword "date" is registered
// with token 0x2A1 for bookmarks / ideologies / OOB history, and inside a
// trigger block that token falls into the "unknown trigger" default branch.
// The factory hook builds a has_country_flag trigger (token 0x40A) instead, so
// the parser stores the raw value text in the object's std::string, then swaps
// in a private vtable whose Evaluate compares the game day with the parsed date.
constexpr uint32_t kTriggerFactoryRva = 0x4B33E0;      // TriggerBlock_AddChild
constexpr uint32_t kFlagTriggerVtRva = 0xA307E8;       // has_country_flag vtable
constexpr uint32_t kFlagTriggerEvaluateRva = 0x4CCB90; // slot 6
constexpr uint32_t kFlagTriggerTooltipRva = 0x4CCBF0;  // slot 10
constexpr uint32_t kOperatorNewRva = 0x6AE9AF;         // FUN_00AAE9AF (cdecl size)
constexpr uint32_t kTriggerKeyTextOffset = 0x24;       // parser key text
constexpr uint32_t kFlagTriggerStringOffset = 0x1C;    // std::string value
constexpr uint32_t kFlagTriggerCacheOffset = 0x34;     // free 4 bytes: target game day
constexpr int kTokenDate = 0x2A1;
constexpr int kTokenHasCountryFlag = 0x40A;
constexpr uint32_t kWorldDateOffset = 0x0B0C;          // world date in hours
constexpr uint32_t kHoursPerDay = 24;
constexpr uint32_t kDaysPerYear = 365;
constexpr int32_t kYearBase = -5000;
// fire_on_time ([Events]): the monthly candidate rebuild (FUN_008A78D0)
// appends an event only when its trigger is already true at the month change,
// so an event whose trigger becomes true mid-month waits until the next month.
// Force time-gated events (date / year / month) into the candidate lists; the
// daily scan still evaluates the full trigger before firing, so this only
// changes when the event becomes eligible for the scan.
constexpr uint32_t kEventCountryGateRva = 0x4A79FA;  // JZ 0x008A7ABE
constexpr uint32_t kEventCountrySkipRva = 0x4A7ABE;  // loop increment
constexpr uint32_t kEventProvinceGateRva = 0x4A7BC3; // JZ 0x008A7C86
constexpr uint32_t kEventProvinceSkipRva = 0x4A7C86; // loop increment
constexpr uint32_t kEventTriggerOffset = 0x30;       // embedded CAndTrigger
constexpr uint32_t kVtAndTriggerRva = 0x9F9994;
constexpr uint32_t kVtOrTriggerRva = 0xA2FB70;
constexpr uint32_t kVtNotTriggerRva = 0xA2FBA8;
constexpr uint32_t kVtContextTriggerRva = 0xA2FBE0;
constexpr uint32_t kVtYearTriggerRva = 0xA2FC18;
constexpr uint32_t kVtMonthTriggerRva = 0xA2FC50;
// guard_missing_modifiers ([ScriptExtensions]): the native execute slots of the
// four modifier effects are already null-safe; only the tooltips dereference
// the missing modifier. Replace the tooltip slots with null-safe guards that
// show INVALID MODIFIERS. The two has_*_modifier triggers have the same
// problem in their tooltip.
constexpr uint32_t kOperatorDeleteRva = 0x6AE91B;       // FUN_00AAE91B (cdecl ptr)
constexpr uint32_t kEffectAddProvinceVtRva = 0xA2ABA8;
constexpr uint32_t kEffectAddCountryVtRva = 0xA2ABE0;
constexpr uint32_t kEffectRemoveProvinceVtRva = 0xA2AC18;
constexpr uint32_t kEffectRemoveCountryVtRva = 0xA2AC50;
constexpr uint32_t kEffectAddProvinceTooltipRva = 0x4814E0;
constexpr uint32_t kEffectAddCountryTooltipRva = 0x481B40;
constexpr uint32_t kEffectRemoveProvinceTooltipRva = 0x4822C0;
constexpr uint32_t kEffectRemoveCountryTooltipRva = 0x4826B0;
constexpr uint32_t kEffectTooltipSlot = 0x24;
constexpr uint32_t kEffectModifierAddOffset = 0x24;
constexpr uint32_t kEffectModifierRemoveOffset = 0x20;
constexpr uint32_t kTriggerHasCountryModifierVtRva = 0xA30858;
constexpr uint32_t kTriggerHasProvinceModifierVtRva = 0xA30890;
constexpr uint32_t kTriggerHasCountryModifierTooltipRva = 0x4CD930;
constexpr uint32_t kTriggerHasProvinceModifierTooltipRva = 0x4CE000;
constexpr uint32_t kTriggerTooltipSlot = 0x28;
constexpr uint32_t kTriggerModifierOffset = 0x1C;
// The engine discards the modifier name after resolving it: FUN_00881260 reads
// the name at ctx+0x22C and stores only the ID (self+0x24 add, self+0x20
// remove). Hooking the init slots lets the mod log the name and the effect that
// references it while the parse context is still alive. Add effects use slot
// +0x10 (FUN_00881260); remove effects use slot +0x1C (FUN_008820D0).
constexpr uint32_t kEffectInitSlot = 0x10;
constexpr uint32_t kEffectRemoveInitSlot = 0x1C;
constexpr uint32_t kEffectAddModifierInitRva = 0x481260;      // VA 0x00881260
constexpr uint32_t kEffectRemoveModifierInitRva = 0x4820D0;   // VA 0x008820D0
constexpr uint32_t kEffectContextModifierNameOffset = 0x22C;
// host_only_kick ([Multiplayer]). The pre-start lobby entry uses the
// secondary vtable at VA 0x00E0B3C4; slot +0x28 (VA 0x00E0B3EC) is the per-entry
// refresh FUN_00693D20 (RVA 0x293D20). It calls window->GetControl("button_kick")
// and Show() only when entry+0x28 is non-zero. Patching that slot lets us clear
// entry+0x28 on clients (host flag DAT_012589AC: 1=host, 2=client, 0=single).
// The control keeps the position from interface/ingamelobby.gui (205,2); the
// plugin no longer moves it at runtime.
constexpr uint32_t kMpSessionModeRva = 0xE589AC;          // DAT_012589AC
constexpr uint32_t kLobbyEntryUpdateSlotRva = 0xA0B3EC;  // vtable 0xE0B3C4 + 0x28
constexpr uint32_t kLobbyEntryUpdateRva = 0x293D20;      // FUN_00693D20
constexpr uint32_t kLobbyEntryWindowOffset = 0x04;       // entry+0x20
// Native FUN_00693D20 reads entry+0x28 and, when it is non-zero, calls
// GetControl("button_kick")->Hide(). Non-zero therefore means "hide the kick
// button" (usually the local player's own row), not "not the local player".
constexpr uint32_t kLobbyEntryHideKickOffset = 0x0C;     // entry+0x28
// stable_checksum ([Multiplayer]). InitializeHistoryDatabase (FUN_006377A0)
// adds the contents of map/cache/time to the lobby checksum. That file is
// rewritten whenever the map cache is regenerated, so two players with identical
// game files can still disagree after returning to the menu or rehosting. The
// call that contributes the file is CALL 0x009DA400 at VA 0x00638441; replacing
// it with `xor eax,eax; nop; nop; nop` leaves the following
// ADD [EDI+0x10],EAX adding zero. The map checksum written into the file is
// untouched; only the lobby comparison ignores it. Do not use a `ret` here: that
// would return from InitializeHistoryDatabase and skip the rest of the checksum.
constexpr uint32_t kLobbyChecksumTimeCallRva = 0x238441;  // VA 0x00638441
// FUN_009DA9A0 turns the numeric lobby checksum into the four letters that the
// lobby exchanges and compares. It starts with
//   MOV EDI,[EAX+0x10] / ADD EDI,[EAX+0xc]
// at VA 0x009DA9C9. Replacing those six bytes with `xor edi,edi; nop*4` makes
// the encoder emit AAAA for every player, so the exchanged string always
// matches while the real file checksum is still computed and stored.
constexpr uint32_t kLobbyChecksumStringRva = 0x5DA9C9;   // VA 0x009DA9C9
// auto_rehost ([Multiplayer]). Victoria 2 has no hotjoin: when a human player is
// lost, the game opens player_lost_window (FUN_0064EF50) and pauses. The window
// is created through the game-object vtable slot at VA 0x00E0A454 (base
// 0x00E0A34C + 0x108), so that slot is replaced by a thunk. The thunk runs the
// native window builder first (keeping the vanilla pause) and then adds a
// Rehost button to the dialog. Pressing it saves to `save games/r.v2`, raises
// the native "return to the multiplayer frontend" flag (0x1D22) a few frames
// later, and the per-frame hooks then drive the frontend: the host re-hosts and
// loads that save, the other players auto-join ~10 s later. Nothing is sent to
// the session by the plugin itself: the native teardown notifies the clients.
constexpr uint32_t kPlayerLostWindowSlotRva = 0xA0A454;  // vtable 0x00E0A34C + 0x108
constexpr uint32_t kPlayerLostWindowRva = 0x24EF50;      // FUN_0064EF50
// Kept for reference only: replaying the vanilla Quit handler from the Rehost
// button made the 0x18D "player lost" command constructor (FUN_009E80F0)
// crash, so the plugin no longer calls it.
constexpr uint32_t kPlayerLostQuitRva = 0x24A580;        // FUN_0064A580 (notify + close)
constexpr uint32_t kPlayerLostWindowObjectOffset = 0x0B54; // app -> window object
// The dialog keeps two lists: +0x90 holds the lost-player nodes copied from the
// network queue (id at +0x1C, next at +0x3C), and +0xA0 holds {tag,country}
// pairs that the native CONT_AI button turns into CStartAICommand events.
constexpr uint32_t kPlayerLostListOffset = 0x090;        // window -> lost-player node list
constexpr uint32_t kPlayerLostNodeIdOffset = 0x1C;       // node -> player id
constexpr uint32_t kPlayerLostNodeNextOffset = 0x3C;     // node -> next
constexpr uint32_t kPlayerLostAiListOffset = 0x0A0;      // window -> {tag,country} list
constexpr uint32_t kPlayerLostWindowControlOffset = 0x08; // window -> window control (dword 2)
// window->vtable[1] (FUN_006491D0) is the "set dialog mode" handler; mode 5
// drains the network lost queue, copies the players into +0x90, sends the
// native CAddPlayer for each one and finally shows the dialog.
constexpr uint32_t kPlayerLostModeRva = 0x2491D0;
constexpr uint32_t kPlayerLostMode = 5;
constexpr uint32_t kPlayerLostWindowVtableSlot = 0x108;
// The Rehost callback delegate is a static object, *not* window+0x70: the only
// free area of the dialog is +0x70 … +0x8C, while the shared callback vtable
// reads the delegate up to +0x28, which would overlap the lost-player list at
// +0x90 and the {tag,country} list at +0xA0 (see RegisterRehostButton).
constexpr uint32_t kSaveGameRva = 0x275A80;              // FUN_00675A80
constexpr uint32_t kReturnToMenuFlagOffset = 0x1D21;     // game object flag, byte
constexpr uint32_t kReturnToFrontendFlagOffset = 0x1D22; // game object flag, byte
// Vanilla fallback name. The real path is resolved at runtime by
// ResolveRehostSavePath(): the engine saves in "mod/<moddir>/save games/" while
// a mod is active (FUN_00675870 builds it from CSettings+0xA4) and in plain
// "save games/" otherwise, so a hard-coded path misses every modded save.
constexpr char kRehostSaveName[] = "r.v2";
// CSettings singleton (DAT_0125b5e0) holds the active mod directory at +0xA4 as
// a legacy engine std::string. FUN_0040B410 returns a copy of it and
// FUN_00675870 concatenates "mod/" + it + "/save games/".
constexpr uint32_t kSettingsGlobalRva = 0xE5B5E0;        // DAT_0125b5e0
constexpr uint32_t kSettingsModDirOffset = 0xA4;         // legacy string, mod dir
constexpr uint32_t kSettingsPlayerNameOffset = 0x108;    // legacy string, player name
// Full automatic rehost. The player-lost dialog is only the trigger: after the
// host saves, the plugin sets the game object's "return to the multiplayer
// frontend" flag and then drives the normal frontend controls:
//   frontend screen manager -> multiplayer menu (screen 4)
//   host:   FUN_00764B30 (prepare host dialog) + FUN_00767C30 (confirm host)
//   client: FUN_00766B80 (prepare join dialog) + FUN_00767140 (confirm join)
//   lobby (screen 3): select the r.v2 item, wait, then FUN_00772300 (Play).
// The same per-frame hooks are used on both sides; the stage machine decides
// whether the local player is the host (armed by the Rehost button) or a
// client (armed automatically after returning from a session).
constexpr uint32_t kAppGlobalRva = 0xE588E8;             // DAT_012588e8 (app pointer)
constexpr uint32_t kAppStateOffset = 0xE0;               // app -> current state
constexpr uint32_t kFrontendVtableRva = 0xA13DBC;        // VA 0x00E13DBC
constexpr uint32_t kFrontendUpdateSlotRva = 0xA13DC0;    // vtable + 4
constexpr uint32_t kFrontendUpdateRva = 0x354F90;        // FUN_00754F90
constexpr uint32_t kGameUpdateSlotRva = 0xA0A350;        // vtable 0xE0A34C + 4
constexpr uint32_t kGameUpdateRva = 0x254D80;            // FUN_00654D80
constexpr uint32_t kFrontendScreensOffset = 0x74C;
constexpr uint32_t kFrontendIndexOffset = 0x75C;
// The same eight screen pointers are also kept in the std::vector that the
// startup screen builder (FUN_007599E0 region) reserves at manager+0x6C4
// (start/end/capacity). Slot 3 is the lobby and slot 4 the multiplayer menu.
// This is a read-only fallback for diagnostics and for looking up a screen
// when manager+0x74C is momentarily null; FUN_007580E0 itself needs +0x74C.
constexpr uint32_t kFrontendScreenVectorOffset = 0x6C4;
constexpr uint32_t kFrontendActiveIndexOffset = 0x6D4;
constexpr int kFrontendScreenCount = 8;
constexpr uint32_t kGotoFrontendScreenRva = 0x3580E0;    // FUN_007580E0
constexpr uint32_t kMpHostPrepareRva = 0x364B30;         // FUN_00764B30 (dead in 3.05; kept as fallback)
constexpr uint32_t kMpHostConfirmRva = 0x367C30;         // FUN_00767C30 (dead in 3.05; kept as fallback)
// The real Host/Join button is CMetaserverInterface::vtable[0] (FUN_007A6910).
// The MP screen owns it at screen+0x14 (stored as interface+8, so the base
// object is that pointer minus 8) and FUN_007A6910 dispatches on the mode in
// the host/join dialog at +0x3A8, field +0x4C: 1 opens the host dialog, 4 is
// the dialog's OK (creates the 0x260 session, points netmgr+0x130 at it and
// builds the CEU3GameLauncher at +0x3C0).
constexpr uint32_t kMetaServerVtableRva = 0xA179C4;      // VA 0x00E179C4 CMetaserverInterface
constexpr uint32_t kMetaServerStartRva = 0x3A86E0;       // builds the 0x18D start command
constexpr uint32_t kMetaServerInterfaceOffset = 0x14;    // screen+0x14 -> metaserver+8
constexpr uint32_t kMetaServerDialogOffset = 0x3A8;
constexpr uint32_t kMetaServerDialogModeOffset = 0x4C;
constexpr uint32_t kMetaServerSessionOffset = 0x3A0;
constexpr uint32_t kMetaServerHostingFlagOffset = 0x3C4;
constexpr uint32_t kMetaServerControlOffset = 0x3B8;
constexpr uint32_t kSessionStartCommandOffset = 0x1B8;
constexpr int kMetaServerHostMode = 4;
constexpr uint32_t kMpJoinDialogRva = 0x366B80;          // FUN_00766B80
constexpr uint32_t kMpJoinConfirmRva = 0x367140;         // FUN_00767140
constexpr uint32_t kLobbySelectSaveRva = 0x372800;       // FUN_00772800
constexpr uint32_t kLobbyPlayRva = 0x372300;             // FUN_00772300
constexpr uint32_t kLobbySessionOffset = 0x5C0;
constexpr uint32_t kLobbyOwnerOffset = 0x04;             // CGameSetup -> CFrontEnd manager
constexpr uint32_t kLobbyActivateRva = 0x36A4B0;         // FUN_0076B4B0 (CGameSetup vtable +0x04)
constexpr uint32_t kNetMgrSessionOffset = 0x12C;         // CFrontEnd::SetSession writes here
constexpr uint32_t kNetMgrLobbySessionOffset = 0x130;    // the lobby reads this one
constexpr uint32_t kNetMgrSaveNameOffset = 0x134;        // legacy string (short name)
constexpr uint32_t kNetMgrSavePathOffset = 0x150;        // legacy string ("save games/r.v2")
constexpr uint32_t kStringAssignRva = 0x9350;            // basic_string::assign(const char*, size_t)
constexpr uint32_t kLobbyUiManagerOffset = 0x278;
constexpr uint32_t kLobbyGetWindowSlot = 0x6C;
constexpr uint32_t kLobbyGetListSlot = 0x7C;
constexpr uint32_t kListboxHeadSlot = 0x2C;
constexpr uint32_t kListNodeNextOffset = 0x08;
constexpr uint32_t kListItemControlOffset = 0x20;
constexpr uint32_t kListItemNameOffset = 0x28;
constexpr uint32_t kAddressBookRva = 0x74500;             // FUN_00475500 (lazy address book)
constexpr uint32_t kAddressBookAddressOffset = 0x6C;     // 16-byte host address/GUID
constexpr uint32_t kAddressBookLastEnteredOffset = 0x124; // legacy string, last typed address
constexpr uint32_t kAddressToStringRva = 0x5A9880;       // FUN_009A9880
constexpr uint32_t kMpFrontendScreen = 4;
constexpr uint32_t kLobbyScreen = 3;
// lan_scan ([Multiplayer]). The vanilla Scan button only asks the metaserver;
// this UDP beacon lets Radmin/Hamachi lobbies show up without a metaserver.
// The session list lives at CMultiplayerMenuView+0x374. FUN_007688F0 merges a
// list into it (ESI=destination, one stack argument, ret 4) and the refresh
// rebuilds the listbox items from it afterwards.
constexpr uint32_t kLanSessionConfigVtableRva = 0xA0A168;  // CSessionConfiguration
constexpr uint32_t kLanVersionVtableRva = 0xA0A14C;        // CVersion (inline at +0x70)
constexpr uint32_t kLanAppendRva = 0x368AA0;               // FUN_00768AA0 (append)
constexpr uint32_t kLanMergeRva = 0x3688F0;                // FUN_007688F0 (merge)
constexpr uint32_t kLanMergeCallRva = 0x36437D;            // CALL FUN_007688F0
constexpr uint32_t kLanScanBranchRva = 0x36434C;           // JE 0x7645FD (scan inactive)
constexpr uint32_t kLanNotActiveRva = 0x3645FD;            // scan-inactive branch target
constexpr uint32_t kLanSessionListOffset = 0x374;          // CMultiplayerMenuView session list
constexpr uint32_t kLanEntryAddressOffset = 0x40;          // CSessionConfiguration address
constexpr uint32_t kLanEntryPortOffset = 0x68;             // CSessionConfiguration port
constexpr uint32_t kLanEntryVisibleOffset = 0x24;          // visible "player game checksum"
constexpr uint32_t kLanEntryNameOffset = 0x08;             // internal "LobbySession"
constexpr uint32_t kLanEntryModOffset = 0x84;              // mod / version string
constexpr uint32_t kLanEntryKind = 0x18D;                  // CSessionConfiguration kind
constexpr uint32_t kLanGamePort = 0x666;                   // native join hard-codes 1638
constexpr uint32_t kGameChecksumStringOffset = 0xDC;       // game -> checksum legacy string
constexpr uint32_t kFrontendHostConfigOffset = 0xB4;       // manager -> host CSessionConfiguration
constexpr uint32_t kFrontendSessionNameOffset = 0x98;      // manager -> session name
// Password for hosted LAN sessions. The native host dialog contains the edit
// box and checkbox; keep those controls visible and cache the text before the
// lobby starts. Only its hash goes in the beacon.
constexpr uint32_t kCreateMetaGameWindowOffset = 0x3B8;    // meta -> CreateMetaGameWindow
constexpr uint32_t kJoinGamePasswordOffset = 0x3BC;        // meta -> JoinGamePassword
constexpr uint32_t kMpMenuListOffset = 0x368;              // view -> "games" listbox
constexpr uint32_t kMpMenuJoinHandlerOffset = 0x104;       // view+0x100 delegate -> handler
constexpr uint32_t kMpJoinHandlerRva = 0x3651F0;           // FUN_007651F0 (join selected row)
constexpr uint32_t kMetaJoinButtonHandlerRva = 0x3A8180;   // FUN_007A8180 (JoinGamePassword Join)
// Absolute PUSH operands at the preferred image base; resolve them at runtime for ASLR.
constexpr uint32_t kMpJoinHandlerOperandRva = 0x76D23E;
constexpr uint32_t kMpJoinConfirmOperandRva = 0x77BCEB;
constexpr uint32_t kLanEntryConfigOffset = 0x98;           // listbox item -> CSessionConfiguration
constexpr uint32_t kLanPasswordField = 8;                  // beacon token with the FNV-1a hash
constexpr uint32_t kFrontendClientArmWindowMs = 15000;
constexpr uint32_t kRehostFrontendSettleMs = 500;
constexpr uint32_t kRehostDialogSettleMs = 250;
// The native Host button (metaserver vtable[0], mode 4) creates the session and
// the launcher; the launcher's own launch (FUN_007A73B0) is what finally opens
// the lobby. If that chain does not switch screens, the plugin navigates itself
// after this delay instead of waiting for the global timeout.
constexpr uint32_t kRehostLobbyNavFallbackMs = 1500;
// The only instruction that raises the "multiplayer session ended" flag
// (0x6553BD, MOV BYTE PTR [EBX+0x1D22],1). It runs when the network layer
// receives the host's disconnect message, not when the local player quits.
constexpr uint32_t kMpSessionEndFlagRva = 0x2553BD;
// Return-to-menu cleanup. The engine builds CWorld once, from the startup path
// (FUN_0067D940 destroys the previous world and creates a new one) and never
// destroys it when the player goes back to the main menu: the world, its
// countries, provinces and pops stay in memory until shutdown (FUN_00633C60).
// The event manager singleton (DAT_01319B80) is only released by that same
// shutdown destructor or replaced when a save is loaded.
constexpr uint32_t kWorldResetRva = 0x27D940;            // FUN_0067D940: destroy + create CWorld
constexpr uint32_t kEventManagerPtrRva2 = 0xF19B80;      // DAT_01319B80
constexpr uint32_t kEventManagerDtorRva = 0x4A6680;      // FUN_008A6680: releases its vectors
constexpr uint32_t kGameFreeRva = 0x6AE91B;              // free()
// The game-object update raises the single-player "return to the main menu"
// flag 0x1D21 at VA 0x0065666F when the local country has no province. That
// check runs *before* the 0x1D22 test, so a rehost could land on the
// single-player main menu instead of the multiplayer frontend. While the host
// flow is armed this MOV is rewritten to store 0 and restored afterwards.
constexpr uint32_t kLandlessCountryMenuFlagRva = 0x25666F; // VA 0x0065666F
// Single-player main-menu state (the "Victoria 2" title screen, vtable
// 0x00E04CFC, FUN_005F8470 per-frame update). Hooking its update lets the
// plugin detect that the rehost landed there instead of the multiplayer
// frontend, restore its patches and stop cleanly instead of waiting forever.
constexpr uint32_t kMainMenuVtableRva = 0xA04CFC;      // VA 0x00E04CFC
constexpr uint32_t kMainMenuUpdateSlotRva = 0xA04D00;  // vtable + 4
constexpr uint32_t kMainMenuUpdateRva = 0x1F8470;      // FUN_005F8470
// host_only_kick in the in-game Tab panel (menubar / chat_window). The Tab
// player rows are built by FUN_0064F850 (__stdcall(gameObj)). That function
// registers the per-row `name` and `shield` callbacks and keeps the rows at
// gameObj+0x1618. Each row window is built from `player_entry` (few players)
// or `short_player_entry` (many players); both templates now declare a
// `v2dll_kick` button in menubar.gui. The plugin hooks the two FUN_0064F850
// call sites, walks the rows and the session player list
// (DAT_012588e8+0x18) in parallel, and registers one delegate per row. A click
// removes that player from the session and sends the vanilla CStartAICommand
// (event 0x18D) so the country is handed to the AI. The buttons are only
// visible on the host and never on the host's own row.
constexpr uint32_t kTabPlayerListRva = 0x24F850;         // FUN_0064F850
constexpr uint32_t kTabPlayerListCall1Rva = 0x255470;    // CALL FUN_0064F850
constexpr uint32_t kTabPlayerListCall2Rva = 0x257E31;    // CALL FUN_0064F850
constexpr uint32_t kUiManagerOffset = 0x1630;            // game object -> UI manager (menubar)
constexpr uint32_t kUiGetControlSlot = 0x6C;             // UI manager vtable: child window by name
constexpr uint32_t kWindowGetControlSlot = 0x34;         // window vtable: create-or-find child by name (not used on rows)
constexpr uint32_t kControlListenerOffset = 0x54;        // control -> callback listener (head at +4, tail +8, count +0xC)
constexpr uint32_t kControlListenerAddSlot = 0x04;       // listener vtable: add delegate
constexpr uint32_t kControlListenerHeadOffset = 0x04;    // listener -> first node
constexpr uint32_t kControlListenerNodeNextOffset = 0x08; // node -> next; node+0 is the delegate
constexpr uint32_t kControlShowSlot = 0x34;              // control vtable: Show() sets +0x4F = 1
constexpr uint32_t kControlHideSlot = 0x38;              // control vtable: Hide() sets +0x4F = 0
constexpr uint32_t kControlVisibleOffset = 0x4F;         // control -> visible byte (render gate)
constexpr uint32_t kCheckBoxGetCheckedSlot = 0x3C;       // checkbox vtable: GetChecked()
constexpr uint32_t kCheckBoxCheckedOffset = 0x6C;        // checkbox -> checked state
constexpr uintptr_t kGameImageSpan = 0x1200000;          // upper bound for pointer validation
constexpr uint32_t kTabEntryListOffset = 0x1618;         // game object -> row list
constexpr uint32_t kTabEntryListNextOffset = 0x08;       // row node -> next
constexpr uint32_t kPlayerListGlobalRva = 0xE588E8;      // DAT_012588e8
constexpr uint32_t kPlayerListOffset = 0x18;             // session -> player list head
// game+0xD10 is set once the world is loaded. It stays 0 in the lobby, where
// game+0xAEC (the per-country "human player" vector) has not been allocated.
constexpr uint32_t kGameWorldReadyOffset = 0xD10;
constexpr uint32_t kPlayerNextOffset = 0x3C;             // player -> next
constexpr uint32_t kPlayerNameSizeOffset = 0x10;         // player legacy string size
constexpr uint32_t kPlayerIdOffset = 0x1C;               // player -> session player id
constexpr uint32_t kPlayerTagOffset = 0x20;              // player -> country tag
constexpr uint32_t kPlayerCountryOffset = 0x24;          // player -> country index
constexpr uint32_t kAppIdlerOffset = 0xB24;              // app -> active CInGameIdler
constexpr uint32_t kLocalPlayerObjectOffset = 0x6C;      // local network object -> player id
constexpr uint32_t kGetLocalPlayerRva = 0x28B610;        // FUN_0068B610
constexpr uint32_t kNetworkSessionOffset = 0x38;         // network object -> session
constexpr uint32_t kNetworkClosingListOffset = 0xE8;     // network object -> closing-connection list
constexpr uint32_t kNetworkMarkPlayerRva = 0x5B1100;     // FUN_009B1100 (ESI=netobj, EDX=player id)
// Native lobby kick FUN_007746F0: (network object, player). The pre-start
// button_kick handler calls it directly, so this entry guard is the last line
// of defense when a client still reaches the click (host_only_kick).
constexpr uint32_t kNativeKickRva = 0x3746F0;            // VA 0x007746F0, RET 8
// FUN_009B0F50 (__stdcall, 2 args) is the native "this client disconnected /
// resigned" handler: it flags the connection node, sets network+0x64 and appends
// the player id to the lost queue at network+0x70. The player-lost dialog (mode
// 5) drains that queue and turns it into the host's lost-player list.
constexpr uint32_t kNetworkLostQueueOffset = 0x70;       // network object -> lost queue head
constexpr uint32_t kNetworkLostQueueTailOffset = 0x74;   // network object -> lost queue tail
constexpr uint32_t kNetworkLostQueueCountOffset = 0x78;  // network object -> lost queue count
constexpr uint32_t kNetworkLostNodeIdOffset = 0x00;      // lost node -> player id
constexpr uint32_t kNetworkLostNodeNextOffset = 0x08;    // lost node -> next
constexpr uint32_t kNetworkLostPlayerRva = 0x5B0F50;     // FUN_009B0F50 (netobj, player id)
constexpr uint32_t kSessionSendSlot = 0x18;              // session vtable: send event
constexpr uint32_t kSessionRemovePlayerSlot = 0x40;      // session vtable: remove/disconnect player
constexpr uint32_t kSessionConnectionIdSlot = 0x44;      // session vtable: player id -> connection id
constexpr uint32_t kGuiCallbackVtableRva = 0xA0A560;     // VA 0x00E0A560
// The player-lost dialog now sends the CAddPlayer itself (mode 5), so the old
// manual CAddPlayer/CStartAICommand builders are no longer used.
constexpr uint32_t kMaxRowKickTargets = 32;
constexpr uint32_t kRelationArrayOffset = 0x0BE8;
constexpr uint32_t kRelationCount = 683;
constexpr LONG kWindowSamples = 32;
constexpr char kProfileVariable[] = "V2DLL_PROFILE_COUNTRY_DAILY";
constexpr char kPrefetchVariable[] = "V2DLL_PREFETCH_RELATION_HOTSPOTS";
constexpr char kLivingOnlyVariable[] = "V2DLL_PREFETCH_LIVING_COUNTRIES_ONLY";
constexpr uint32_t kCountryIndexOffset = 0x20;
constexpr uint32_t kProvinceVectorBeginOffset = 0x09D8;
constexpr uint32_t kProvinceVectorEndOffset = 0x09DC;
// CCountry stores its 3-letter tag as bytes at +0x1C in memory order, e.g.
// "REB\0". The game itself compares those three bytes when it needs to treat
// the rebel tag specially (v2game.exe 0x00451BBF: cmp 'R', cmp 'E', cmp 'B').
constexpr uint32_t kCountryTagOffset = 0x1C;
constexpr uint32_t kRebelTagRaw = 0x00424552; // "REB\0" little-endian
constexpr uint32_t kMaxCountrySlots = 683;

using LogFn = void (__cdecl*)(const char*, ...);
using CountryDailyUpdateFn = void (__stdcall*)(uint32_t country, uint32_t context);
using CountryPrePassFn = void (__stdcall*)(uint32_t country);
using MarketCapacityFn = void (__stdcall*)(uint32_t country, uint32_t output);
using CountryPairUpdateFn = void (__stdcall*)(uint32_t country, uint32_t reset);
using EconomyMonthlyTickFn = void (__stdcall*)(uint32_t world);
using WarTickFn = void (__stdcall*)(uint32_t world);
using WarRemoveParticipantFn = void (__stdcall*)(void* war, uint32_t tag, uint32_t index,
                                                 uint32_t notify);
using DestroyArmyFn = void (__thiscall*)(void* world, void* army);
using MapRenderFn = void (__stdcall*)(uint32_t renderContext);
using AiFrameUpdateFn = void (__stdcall*)(void* queue);
using AiTargetScanFn = void (__fastcall*)(void* ai);
// TriggerBlock_AddChild: thiscall (block, parser, token), RET 8. The
// __fastcall form keeps the same stack layout (ECX=block, EDX=scratch,
// parser/token on the stack) so it can replace the native entry.
using TriggerFactoryFn = void (__fastcall*)(void* self, void* edx, void* ctx, int token);
using LobbyEntryUpdateFn = void (__fastcall*)(void* self);
using PlayerLostWindowFn = void (__fastcall*)(void* app);
using GuiCallbackFn = void (__fastcall*)(void* self);
using TabPlayerListFn = void (__stdcall*)(void* gameObject);
using UiGetControlFn = void* (__fastcall*)(void* uiManager, void* unusedEdx,
                                           const void* name);
using AddGuiListenerFn = void (__fastcall*)(void* listener, void* unusedEdx,
                                            void* delegate);
using OperatorNewFn = void* (__cdecl*)(size_t size);
using GetNetworkObjectFn = void* (__thiscall*)(void* self);
// CMetaserverInterface::vtable[0] (FUN_007A6910) dispatches on the mode stored
// in the host/join dialog; FUN_007A86E0 (mode-less) builds the 0x18D start
// command. Both take the interface in ECX and no stack arguments.
using HostButtonFn = void (__thiscall*)(void* self);
using StartCommandFn = void (__thiscall*)(void* self, void* argument);
using SendNetworkEventFn = void (__thiscall*)(void* session, void* event);
using GameUpdateFn = void (__fastcall*)(void* self, void* edx, int arg);
using FrontendUpdateFn = void (__fastcall*)(void* self, void* edx, int arg);
using GotoFrontendScreenFn = void (__cdecl*)(void* manager, int index);
using MpMenuActionFn = void (__thiscall*)(void* menu);
using LobbySelectSaveFn = void (__thiscall*)(void* lobby, void* control);
using LobbyPlayFn = void (__thiscall*)(void* lobby);
using ListboxHeadFn = void* (__fastcall*)(void* listbox, void* unusedEdx);
using AddressBookFn = void* (__cdecl*)();

CountryDailyUpdateFn g_original = nullptr;
CountryPrePassFn g_originalPrePass = nullptr;
MarketCapacityFn g_originalMarketCapacity = nullptr;
CountryPairUpdateFn g_originalCountryPairUpdate = nullptr;
EconomyMonthlyTickFn g_originalEconomyMonthlyTick = nullptr;
DestroyArmyFn g_destroyArmy = nullptr;
MapRenderFn g_originalMapRender = nullptr;
AiFrameUpdateFn g_originalAiFrameUpdate = nullptr;
AiTargetScanFn g_originalAiTargetScan = nullptr;
WarTickFn g_originalWarTick = nullptr;
WarRemoveParticipantFn g_removeWarAttacker = nullptr;
WarRemoveParticipantFn g_removeWarDefender = nullptr;
LogFn g_log = nullptr;
LARGE_INTEGER g_frequency = {};
uintptr_t g_worldGlobal = 0;
uintptr_t g_countryManagerGlobal = 0;
SRWLOCK g_statsLock = SRWLOCK_INIT;
LONG g_samples = 0;
uint64_t g_totalTicks = 0;
uint64_t g_minTicks = UINT64_MAX;
uint64_t g_maxTicks = 0;
uint64_t g_windowNumber = 0;
bool g_profileEnabled = false;
bool g_prefetchEnabled = false;
bool g_prefetchCountryRelationsFromIni = false;
bool g_optimizeAiTargetLookup = false;
bool g_livingOnlyPrefetch = false;
bool g_skipEmptyDailyUpdate = false;
bool g_skipEmptyPrePass = false;
bool g_disableMap3DSceneRender = false;
bool g_throttleLoadingScreen = true;
uint32_t g_loadingScreenThrottleMs = 50;
bool g_fastFileChecksum = true;
bool g_fastTextureCache = true;
bool g_fastFlagsCache = true;
bool g_fastFileIo = true;
bool g_fastStartup = true;
bool g_cleanupArmiesOfLandlessCountries = false;
bool g_disableLogging = false;
bool g_mpStateChecksum = true;
bool g_mpOosNotice = true;
bool g_mpFixRngResync = true;
bool g_mpEventSeedSync = true;
bool g_mpSyncWorldRng = true;
// Host-only world-RNG draw sites (AI). They get their own date-seeded stream so they do not move the
// shared, counted generator; the 2026-11-13 log showed the host drawing 325 in-command draws that the
// client did not, which is the remaining out-of-sync. Both RVAs (420D18) and the VAs the log prints
// (00820D18) are accepted, separated by spaces, commas or semicolons. "0"/"none" disables the split.
constexpr const char* kDefaultWorldRngPrivateSites =
    "00820D18 00821F32 008387C2 00838955 0083DE11 00846408 0085599E 008569CF 0085CFBF";
char g_mpWorldRngPrivateSites[512] = "00820D18 00821F32 008387C2 00838955 0083DE11 00846408 "
                                     "0085599E 008569CF 0085CFBF";
bool g_mpOosTestButton = true;
bool g_allowJustifyPuppets = true;
bool g_allowPuppetJustify = true;
bool g_allowPuppetAddWargoal = true;
bool g_allowPuppetDeclare = true;
bool g_allowDeclarePuppets = true;
bool g_noPuppetWarAutocancel = true;
bool g_allowPeaceWithPuppets = true;
bool g_allowPuppetPeace = true;
bool g_allowPuppetOccupations = true;
bool g_allowPuppetAiDiplomacy = true;
bool g_keepPuppetsWhenGreatPowers = false;
bool g_blockPuppetsFromGreatPowers = false;
bool g_localConfig = true;
bool g_cancelWarsWithMissingCountries = true;
volatile LONG g_missingWarParticipantsRemoved = 0;
volatile LONG g_missingWarLogBudget = 200;
bool g_dateTrigger = true;
bool g_fireOnTime = true;
bool g_guardMissingModifiers = true;
bool g_hostOnlyKick = false;
bool g_stableChecksum = true;
bool g_stableChecksumActive = false;
bool g_autoRehost = true;
bool g_cleanStateOnMenu = true;
// lan_scan: UDP discovery for Radmin/Hamachi lobbies without a metaserver.
bool g_lanScan = true;
uint32_t g_lanScanPort = 1639;
uint32_t g_lanScanIntervalMs = 2000;
uint32_t g_lanScanTimeoutMs = 6000;
volatile LONG g_menuCleanupArmed = 0;
volatile LONG g_menuCleanupDone = 0;
volatile LONG g_menuCleanupCount = 0;
PlayerLostWindowFn g_originalPlayerLostWindow = nullptr;
volatile LONG g_rehostRequested = 0;
volatile LONG g_rehostClientBlockedLogged = 0;
volatile LONG g_rehostButtonMissingLogged = 0;
// Set when the native Host button (metaserver vtable[0]) accepted the press, so
// the fallback dialog path is skipped.
volatile LONG g_rehostNativeHostPressed = 0;
// One-shot so a null session+0x1B8 does not spam the log every frame.
volatile LONG g_rehostPlayMissingLogged = 0;
// One-shot diagnostics for the lobby stage.
volatile LONG g_rehostLobbySessionLogged = 0;
volatile LONG g_rehostLobbyNavLogged = 0;
// Ctrl+Alt+R host shortcut: edge detection so one press is one rehost.
volatile LONG g_rehostHotkeyDown = 0;
DWORD g_rehostHotkeyLastTick = 0;
// Full automatic rehost state machine. The stage is written by the Rehost
// button handler (host) or by the frontend tick (client) and advanced once per
// frontend frame; every transition is logged.
enum RehostStage : LONG {
    kRehostIdle = 0,
    kRehostHostWaitFrontend,
    kRehostHostGoMpMenu,
    kRehostHostWaitMpMenu,
    kRehostHostWaitDialog,
    kRehostHostWaitLobby,
    kRehostHostWaitClients,
    kRehostClientDelay,
    kRehostClientGoMpMenu,
    kRehostClientWaitMpMenu,
    kRehostClientWaitDialog,
    kRehostClientWaitLobby,
    kRehostDone
};
volatile LONG g_rehostStage = kRehostIdle;
DWORD g_rehostStageTick = 0;
DWORD g_rehostStartTick = 0;
volatile LONG g_rehostWasInGame = 0;
volatile LONG g_rehostLastMode = 0;
volatile LONG g_rehostClientSessionEnded = 0;
DWORD g_rehostLastGameTick = 0;
void* g_rehostLastLoggedManager = nullptr;
int g_rehostLastLoggedScreen = -1;
GameUpdateFn g_originalGameUpdate = nullptr;
FrontendUpdateFn g_originalFrontendUpdate = nullptr;
GameUpdateFn g_originalMainMenuUpdate = nullptr;
uintptr_t g_gotoFrontendScreenTarget = 0;
uint32_t g_rehostHostLobbyWaitMs = 20000;
uint32_t g_rehostClientJoinDelayMs = 10000;
// Resolved rehost save path and name (see ResolveRehostSavePath). With a mod
// this is "mod/<moddir>/save games/r.v2", without one "save games/r.v2".
char g_rehostSavePath[MAX_PATH] = "save games/r.v2";
char g_rehostSaveName[MAX_PATH] = "r.v2";
// api->modFolder as passed to V2Mod_Init ("mod/<name>"). Used as a fallback when
// CSettings cannot be read yet.
char g_modFolderPath[MAX_PATH] = {};
// Optional direct-host list for lan_scan, created next to the selected plugin
// INI as v2dll_direct.ini. Hostnames there are queried by unicast so games
// reachable through a DDNS name show up without a broadcast.
char g_directIniPath[MAX_PATH] = {};
uint32_t g_rehostTimeoutMs = 120000;
uint32_t g_rehostSettleFrames = 45;
int g_rehostSettleCounter = 0;
volatile LONG g_rehostFrontendRequested = 0;
volatile LONG g_rehostFrontendRequests = 0;
DWORD g_rehostLastFrontendRequestTick = 0;
volatile LONG g_rehostLandlessPatchActive = 0;
volatile LONG g_rehostMainMenuLogged = 0;
bool g_kickFeatureEnabled = false;
LobbyEntryUpdateFn g_originalLobbyEntryUpdate = nullptr;
// In-game Tab-panel kick.
TabPlayerListFn g_originalTabPlayerList = nullptr;
// Callback delegate understood by the engine's GUI listener list:
// {vtable, self, handler}. The same shape is used by the player-lost window.
//
// The shared vtable (0x00E0A560) has eight slots and each one jumps to a
// *different* field of this object:
//   slot 0 (dtor)  -> vtable itself
//   slot 1 0x6DFFA0 -> +0x20      slot 2 0x737D00 -> +0x08  (click)
//   slot 3 0x724450 -> +0x14      slot 4 0x753430 -> +0x0C
//   slot 5 0x79E190 -> +0x10      slot 6 0x985FF0 -> +0x18
//   slot 7 0x94BD00 -> +0x28
// The engine dispatches the non-click events (update, mouse enter/leave, …)
// through those slots, and every one of them checks its field for null before
// jumping. A 12-byte delegate therefore made those slots read past the object:
// +0x0C was the next delegate's vtable (a .rdata pointer) and +0x20 the next
// delegate's click handler, which is exactly what crashed the game when Tab
// was opened. The padding below keeps every other slot a no-op.
struct GuiCallbackDelegate {
    void* vtable;
    void* self;
    void* handler;
    void* reserved0;   // +0x0C
    void* reserved1;   // +0x10
    void* reserved2;   // +0x14
    void* reserved3;   // +0x18
    void* reserved4;   // +0x1C
    void* reserved5;   // +0x20
    void* reserved6;   // +0x24
    void* reserved7;   // +0x28
    void* reserved8;   // +0x2C
};
// One target per visible player row. The delegate's `self` points at an entry
// of this array, so the click handler receives the player it belongs to.
struct RowKickTarget {
    void* gameObject;
    void* player;
    uint32_t playerId;
    uint32_t tag;
    uint32_t country;
};
RowKickTarget g_rowKickTargets[kMaxRowKickTargets] = {};
GuiCallbackDelegate g_rowKickDelegates[kMaxRowKickTargets] = {};
void* g_rowKickControls[kMaxRowKickTargets] = {};
uint32_t g_rowKickCount = 0;
volatile LONG g_rowKickInstalledLogged = 0;
volatile LONG g_rowKickMissingLogged = 0;
volatile LONG g_rowKickClientBlockedLogged = 0;
volatile LONG g_rowKickLocalSkippedLogged = 0;
volatile LONG g_rowKickWalkLogged = 0;
volatile LONG g_rowKickFaultLogged = 0;
volatile LONG g_rowKickClickFaultLogged = 0;
volatile LONG g_rowKickMappingLogs = 0;
uintptr_t g_kickMarkPlayerTarget = 0;
unsigned char* g_nativeKickTrampoline = nullptr;
unsigned char* g_loadScreenTrampoline = nullptr;
TriggerFactoryFn g_nextTriggerFactory = nullptr;
void** g_dateTriggerVtable = nullptr;
void* g_dateTriggerVtableBuf[17] = {};
uintptr_t g_gameImageBase = 0;
__declspec(align(16)) unsigned char g_dateFactoryTrampoline[32] = {};
volatile LONG g_dateTriggersCreated = 0;
volatile LONG g_dateTriggerParseFailures = 0;
uint32_t g_greatNationsCountOverride = 0;
bool g_prefetchPopResetChain = false;
bool g_prefetchPopCulture = false;
bool g_prefetchPopReligion = false;
struct AiTargetLookupCache {
    uint32_t owner;
    uint32_t ids[(kRelationCount + 31) / 32];
    bool valid;
    bool disabled;
};
// The AI scan runs synchronously per worker. A per-thread snapshot avoids
// locking and is cleared at each AI_TargetScan entry.
__declspec(thread) AiTargetLookupCache g_aiTargetLookupCache = {};
uint32_t g_aiThreadCore = 0;
uint32_t g_renderThreadCore = 0;
uint32_t g_eventScanIntervalDays = 2;
DWORD_PTR g_renderAffinityMask = 0;
DWORD_PTR g_aiAffinityMask = 0;
HANDLE g_skipLogFile = INVALID_HANDLE_VALUE;
SRWLOCK g_skipLogLock = SRWLOCK_INIT;
// hostjoin.log: a separate file for everything the host/join flow decides
// (rehost, auto-join, lobby transitions, player-lost handling). Keeping it
// apart from the daily simulation log makes it possible to compare a host and
// a client side by side without the country/pop noise.
HANDLE g_hostJoinLogFile = INVALID_HANDLE_VALUE;
SRWLOCK g_hostJoinLogLock = SRWLOCK_INIT;
bool g_hostJoinLogEnabled = true;
volatile LONG g_skippedDailyCount = 0;
volatile LONG g_skippedPrePassCount = 0;
volatile LONG g_mapSceneSuppressedFrames = 0;
volatile LONG g_armiesCleanedTotal = 0;
volatile LONG g_renderAffinityFailureLogged = 0;
volatile LONG g_aiAffinityFailureLogged = 0;
bool IsEnabled(const char* name) {
    char value[8] = {};
    return GetEnvironmentVariableA(name, value, sizeof(value)) != 0 && value[0] == '1';
}

void __cdecl DiscardPluginLog(const char*, ...) {
    // Used when disable_log=1 so hook status messages are also silenced.
}

// CCountry stores its province-pointer vector at +0x9D8..+0x9DC. This is only
// used to decide whether our optional speculative prefetch is worthwhile; it
// never suppresses or changes a native game call. On an implausible layout,
// fail open and allow prefetch so the option cannot change game behavior.
bool HasNoProvinceEntries(uint32_t country) {
    if (!country) return false;
    __try {
        uint32_t begin = 0, end = 0;
        const uintptr_t vector = static_cast<uintptr_t>(country) + kProvinceVectorBeginOffset;
        memcpy(&begin, reinterpret_cast<const void*>(vector), sizeof(begin));
        memcpy(&end, reinterpret_cast<const void*>(static_cast<uintptr_t>(country) +
                                                   kProvinceVectorEndOffset), sizeof(end));
        if (end < begin || ((end - begin) & 3u) != 0) return false;
        return end == begin;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The engine models rebels as a real CCountry (tag REB) with no provinces, so
// the raw "landless" test also matches it. Read the three tag bytes at +0x1C
// and compare them exactly like the game does at 0x00451BBF.
bool IsRebelTag(uint32_t tag) {
    return (tag & 0x00FFFFFFu) == kRebelTagRaw;
}

bool IsRebelCountry(uint32_t country) {
    if (!country) return false;
    __try {
        uint32_t tag = 0;
        memcpy(&tag, reinterpret_cast<const void*>(static_cast<uintptr_t>(country) + kCountryTagOffset),
               sizeof(tag));
        return IsRebelTag(tag);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Used by the opt-in skip options: a landless country is a real country with
// no owned provinces, but REB must keep running its daily logic so rebels do
// not freeze or disappear.
bool IsLandlessNonRebelCountry(uint32_t country) {
    return HasNoProvinceEntries(country) && !IsRebelCountry(country);
}

bool ShouldPrefetchCountry(uint32_t country) {
    return !g_livingOnlyPrefetch || !HasNoProvinceEntries(country);
}

void WriteSkipLogLine(const char* line) {
    if (g_skipLogFile == INVALID_HANDLE_VALUE || !line) return;
    AcquireSRWLockExclusive(&g_skipLogLock);
    DWORD written = 0;
    WriteFile(g_skipLogFile, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
    // These messages are emitted from the simulation thread. Forcing a disk
    // flush for every newly observed country can stall the tick on slow disks,
    // especially in mods with hundreds of registered tags. The OS still
    // buffers the log writes; keep the hot path asynchronous.
    ReleaseSRWLockExclusive(&g_skipLogLock);
}

// Writes one host/join line to its own log file (and forwards it to the shared
// plugin log so existing readers keep working). The dedicated file is opened by
// LoadTextOptions next to the plugin log as "hostjoin.log".
void __cdecl HostJoinLog(const char* format, ...) {
    if (!format) return;
    // Large enough for one sync_dump line with the full sync vector plus the daily world-RNG site
    // list; truncating either would hide the element or site that differs.
    char message[2048] = {};
    va_list args;
    va_start(args, format);
    _vsnprintf_s(message, sizeof(message), _TRUNCATE, format, args);
    va_end(args);
    if (g_hostJoinLogFile != INVALID_HANDLE_VALUE) {
        SYSTEMTIME now = {};
        GetLocalTime(&now);
        char line[2200] = {};
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "[%04u-%02u-%02u %02u:%02u:%02u.%03u] %s\r\n",
                    now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
                    now.wSecond, now.wMilliseconds, message);
        AcquireSRWLockExclusive(&g_hostJoinLogLock);
        DWORD written = 0;
        WriteFile(g_hostJoinLogFile, line, static_cast<DWORD>(strlen(line)),
                  &written, nullptr);
        ReleaseSRWLockExclusive(&g_hostJoinLogLock);
    }
    if (g_log) g_log("%s", message);
}

// Dedicated kick log. It goes to the plugin log file
// (v2dll_country_daily_optimizer.log, next to the INI) so a host can read the
// whole Tab-kick decision without digging through hostjoin.log, and it is also
// forwarded to the launcher log. Lines are prefixed with "kick:".
void __cdecl KickLog(const char* format, ...) {
    if (!format) return;
    char message[1024] = {};
    va_list args;
    va_start(args, format);
    _vsnprintf_s(message, sizeof(message), _TRUNCATE, format, args);
    va_end(args);
    if (g_skipLogFile != INVALID_HANDLE_VALUE) {
        SYSTEMTIME now = {};
        GetLocalTime(&now);
        char line[1200] = {};
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "[%04u-%02u-%02u %02u:%02u:%02u.%03u] kick: %s\r\n",
                    now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
                    now.wSecond, now.wMilliseconds, message);
        AcquireSRWLockExclusive(&g_skipLogLock);
        DWORD written = 0;
        WriteFile(g_skipLogFile, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
        ReleaseSRWLockExclusive(&g_skipLogLock);
    }
    if (g_log) g_log("kick: %s", message);
}

// Reads a small text file and checks whether it contains `needle`. `exists` is
// set when the file could be opened at all, so the caller can tell "missing"
// from "present but stale".
bool FileContainsText(const char* path, const char* needle, bool* exists) {
    if (exists) *exists = false;
    if (!path || !path[0] || !needle) return false;
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    if (exists) *exists = true;
    static char buffer[262144];
    DWORD read = 0;
    const BOOL ok = ReadFile(file, buffer, sizeof(buffer) - 1, &read, nullptr);
    CloseHandle(file);
    if (!ok) return false;
    buffer[read] = '\0';
    return strstr(buffer, needle) != nullptr;
}

// The in-game Tab kick button lives in interface/menubar.gui, which the plugin
// cannot install itself. Log which menubar.gui the engine will actually load
// (the mod folder overrides the game folder) and whether it carries the
// v2dll_kick control, so a missing button is a one-line diagnosis.
void LogKickGuiOverlayCheck(const char* modFolder) {
    char modPath[MAX_PATH] = {};
    char gamePath[MAX_PATH] = {};
    if (modFolder && modFolder[0]) {
        _snprintf_s(modPath, sizeof(modPath), _TRUNCATE,
                    "%s\\interface\\menubar.gui", modFolder);
    }
    char exePath[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, exePath, MAX_PATH) > 0) {
        char* separator = strrchr(exePath, '\\');
        if (separator) {
            *separator = '\0';
            _snprintf_s(gamePath, sizeof(gamePath), _TRUNCATE,
                        "%s\\interface\\menubar.gui", exePath);
        }
    }
    bool modExists = false;
    bool gameExists = false;
    const bool modHas = modPath[0] && FileContainsText(modPath, "v2dll_kick", &modExists);
    const bool gameHas = gamePath[0] && FileContainsText(gamePath, "v2dll_kick", &gameExists);
    KickLog("gui check: mod='%s' exists=%u has_v2dll_kick=%u | game='%s' exists=%u "
            "has_v2dll_kick=%u",
            modPath[0] ? modPath : "(none)", modExists ? 1u : 0u, modHas ? 1u : 0u,
            gamePath[0] ? gamePath : "(none)", gameExists ? 1u : 0u, gameHas ? 1u : 0u);
}

void LogSkippedCountry(const char* routine, uint32_t country, volatile LONG* total) {
    (void)country;
    const LONG count = InterlockedIncrement(total);

    // The per-country "SKIP ... has no provinces" lines are intentionally not
    // written: they are expected for landless tags and only flood the log. The
    // aggregate summary below is kept so a sudden jump is still visible.
    if ((count % 1000) == 0) {
        char line[192] = {};
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "SUMMARY %s skipped_calls=%ld\r\n", routine, static_cast<long>(count));
        WriteSkipLogLine(line);
        if (g_log) g_log("v2dll_country_daily_optimizer: %s", line);
    }
}

// Country manager: global pointer -> {slot_count, country_pointer_array}.
// Country army list head is +0x7B4; the native destructor removes the army
// from every game-owned list before freeing it. Run only after the daily tick.
void CleanupLandlessCountryArmies(uint32_t world) {
    if (!world || !g_countryManagerGlobal || !g_destroyArmy) return;
    __try {
        uint32_t manager = 0;
        memcpy(&manager, reinterpret_cast<const void*>(g_countryManagerGlobal), 4);
        if (!manager) return;
        uint32_t count = 0, countries = 0;
        memcpy(&count, reinterpret_cast<const void*>(static_cast<uintptr_t>(manager)), 4);
        memcpy(&countries, reinterpret_cast<const void*>(static_cast<uintptr_t>(manager) + 4), 4);
        if (!countries || count == 0 || count > kMaxCountrySlots) {
            if (g_log) g_log("Landless army cleanup: invalid country manager (count=%lu); skipped",
                             static_cast<unsigned long>(count));
            return;
        }

        LONG removedThisTick = 0;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t country = 0, provinceBegin = 0, provinceEnd = 0;
            memcpy(&country, reinterpret_cast<const void*>(static_cast<uintptr_t>(countries) + i * 4), 4);
            if (!country) continue;
            memcpy(&provinceBegin, reinterpret_cast<const void*>(static_cast<uintptr_t>(country) + kProvinceVectorBeginOffset), 4);
            memcpy(&provinceEnd, reinterpret_cast<const void*>(static_cast<uintptr_t>(country) + kProvinceVectorEndOffset), 4);
            if (provinceEnd < provinceBegin || ((provinceEnd - provinceBegin) & 3u) || provinceEnd != provinceBegin)
                continue;

            uint32_t tag = 0;
            memcpy(&tag, reinterpret_cast<const void*>(static_cast<uintptr_t>(country) + kCountryTagOffset), 4);
            // REB is a real CCountry with no provinces, so the landless test
            // matches it. The game keeps treating it as a country and rebels
            // need their brigades; skip it exactly like the native code does
            // at 0x00451BBF (cmp 'R', 'E', 'B').
            if (IsRebelTag(tag)) continue;
            LONG removed = 0;
            while (removed < 4096) {
                uint32_t node = 0;
                memcpy(&node, reinterpret_cast<const void*>(static_cast<uintptr_t>(country) + 0x7B4), 4);
                if (!node) break;
                uint32_t army = 0;
                memcpy(&army, reinterpret_cast<const void*>(static_cast<uintptr_t>(node)), 4);
                if (!army) break;
                g_destroyArmy(reinterpret_cast<void*>(static_cast<uintptr_t>(world)),
                              reinterpret_cast<void*>(static_cast<uintptr_t>(army)));
                ++removed;
            }
            if (removed) {
                removedThisTick += removed;
                const LONG total = InterlockedExchangeAdd(&g_armiesCleanedTotal, removed) + removed;
                char line[224] = {};
                _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "CLEAN landless_country slot=%lu tag_raw=0x%08lX armies=%ld total=%ld\r\n",
                    static_cast<unsigned long>(i), static_cast<unsigned long>(tag),
                    static_cast<long>(removed), static_cast<long>(total));
                WriteSkipLogLine(line);
                if (g_log) g_log("v2dll_country_daily_optimizer: %s", line);
            }
        }
        if (removedThisTick) {
            char line[128] = {};
            _snprintf_s(line, sizeof(line), _TRUNCATE,
                "SUMMARY landless_army_cleanup removed_this_tick=%ld\r\n",
                static_cast<long>(removedThisTick));
            WriteSkipLogLine(line);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (g_log) g_log("Landless army cleanup: guarded memory/native call fault; remaining scan aborted");
    }
}

void __stdcall EconomyMonthlyTickCleanupThunk(uint32_t world) {
    g_originalEconomyMonthlyTick(world);
    if (g_cleanupArmiesOfLandlessCountries) CleanupLandlessCountryArmies(world);
}

// A country with an empty owned-province vector is dead (annexed or never
// existed); CCountry keeps the object, so the war side vector still names it.
// Only registered, non-null slots are removed: War_RemoveAttacker/Defender
// dereference the country by index, so an invalid slot must be left alone.
bool IsMissingWarCountry(uint32_t index) {
    if (!g_countryManagerGlobal) return false;
    uint32_t manager = 0, count = 0, countries = 0;
    memcpy(&manager, reinterpret_cast<const void*>(g_countryManagerGlobal), sizeof(manager));
    if (!manager) return false;
    memcpy(&count, reinterpret_cast<const void*>(static_cast<uintptr_t>(manager)), sizeof(count));
    memcpy(&countries, reinterpret_cast<const void*>(static_cast<uintptr_t>(manager) + 4),
           sizeof(countries));
    if (!countries || count == 0 || count > kMaxCountrySlots || index >= count) return false;
    uint32_t country = 0;
    memcpy(&country, reinterpret_cast<const void*>(static_cast<uintptr_t>(countries) + index * 4),
           sizeof(country));
    if (!country) return false;
    return HasNoProvinceEntries(country);
}

uint32_t RemoveMissingWarParticipantsFromSide(uint32_t war, bool defenderSide) {
    const uint32_t beginOffset =
        defenderSide ? kWarDefenderBeginOffset : kWarAttackerBeginOffset;
    const uint32_t endOffset =
        defenderSide ? kWarDefenderEndOffset : kWarAttackerEndOffset;
    uint32_t begin = 0, end = 0;
    memcpy(&begin, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + beginOffset),
           sizeof(begin));
    memcpy(&end, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + endOffset),
           sizeof(end));
    if (!begin || end < begin || ((end - begin) % kWarParticipantEntrySize) != 0) return 0;
    const uint32_t count = (end - begin) / kWarParticipantEntrySize;
    if (count == 0 || count > 256) return 0;

    struct MissingEntry { uint32_t tag; uint32_t index; };
    MissingEntry missing[256];
    uint32_t missingCount = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uintptr_t entry = static_cast<uintptr_t>(begin) + i * kWarParticipantEntrySize;
        uint32_t tag = 0, index = 0;
        memcpy(&tag, reinterpret_cast<const void*>(entry), sizeof(tag));
        memcpy(&index, reinterpret_cast<const void*>(entry + 4), sizeof(index));
        if (!IsMissingWarCountry(index)) continue;
        missing[missingCount].tag = tag;
        missing[missingCount].index = index;
        ++missingCount;
    }

    for (uint32_t i = 0; i < missingCount; ++i) {
        void* warPointer = reinterpret_cast<void*>(static_cast<uintptr_t>(war));
        if (defenderSide) {
            g_removeWarDefender(warPointer, missing[i].tag, missing[i].index, 0);
        } else {
            g_removeWarAttacker(warPointer, missing[i].tag, missing[i].index, 0);
        }
        InterlockedIncrement(&g_missingWarParticipantsRemoved);
        if (InterlockedDecrement(&g_missingWarLogBudget) >= 0 && g_log) {
            g_log("cancel_wars_with_missing_countries: removed %s tag=%c%c%c index=%lu from war 0x%08X",
                  defenderSide ? "defender" : "attacker",
                  static_cast<char>(missing[i].tag & 0xFF),
                  static_cast<char>((missing[i].tag >> 8) & 0xFF),
                  static_cast<char>((missing[i].tag >> 16) & 0xFF),
                  static_cast<unsigned long>(missing[i].index),
                  static_cast<unsigned>(war));
        }
    }
    return missingCount;
}

// Runs before FUN_006840F0. If a side ends up empty after the removals, the
// native tick's empty-side branch performs the actual cancellation (it also
// clears the war goals and moves the war to the ended list).
void RemoveMissingWarParticipants(uint32_t world) {
    if (!world || !g_countryManagerGlobal || !g_removeWarAttacker || !g_removeWarDefender) return;
    uint32_t node = 0;
    memcpy(&node, reinterpret_cast<const void*>(static_cast<uintptr_t>(world) + kWarListOffset),
           sizeof(node));
    uint32_t visited = 0;
    while (node && visited++ < 4096) {
        uint32_t war = 0, next = 0;
        memcpy(&war, reinterpret_cast<const void*>(node), sizeof(war));
        memcpy(&next, reinterpret_cast<const void*>(static_cast<uintptr_t>(node) + 8),
               sizeof(next));
        if (war) {
            uint32_t attackerBegin = 0, attackerEnd = 0, defenderBegin = 0, defenderEnd = 0;
            memcpy(&attackerBegin, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + kWarAttackerBeginOffset), sizeof(attackerBegin));
            memcpy(&attackerEnd, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + kWarAttackerEndOffset), sizeof(attackerEnd));
            memcpy(&defenderBegin, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + kWarDefenderBeginOffset), sizeof(defenderBegin));
            memcpy(&defenderEnd, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + kWarDefenderEndOffset), sizeof(defenderEnd));
            // An already-empty side is left to the native branch this same tick.
            if (attackerBegin != attackerEnd && defenderBegin != defenderEnd) {
                const uint32_t removedAttackers =
                    RemoveMissingWarParticipantsFromSide(war, false);
                const uint32_t removedDefenders =
                    RemoveMissingWarParticipantsFromSide(war, true);
                if (removedAttackers != 0 || removedDefenders != 0) {
                    // The removals changed the side bounds, so re-read them.
                    uint32_t newAttackerBegin = 0, newAttackerEnd = 0;
                    uint32_t newDefenderBegin = 0, newDefenderEnd = 0;
                    memcpy(&newAttackerBegin, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + kWarAttackerBeginOffset), sizeof(newAttackerBegin));
                    memcpy(&newAttackerEnd, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + kWarAttackerEndOffset), sizeof(newAttackerEnd));
                    memcpy(&newDefenderBegin, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + kWarDefenderBeginOffset), sizeof(newDefenderBegin));
                    memcpy(&newDefenderEnd, reinterpret_cast<const void*>(static_cast<uintptr_t>(war) + kWarDefenderEndOffset), sizeof(newDefenderEnd));
                    if (newAttackerBegin == newAttackerEnd || newDefenderBegin == newDefenderEnd) {
                        // A release_vassal war sets this flag and would stay stuck
                        // even with an empty side; clear it so the native tick
                        // performs the cancellation this same day.
                        const unsigned char autoCancelBlocked = 0;
                        memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(war) + kWarAutoCancelBlockedOffset),
                               &autoCancelBlocked, sizeof(autoCancelBlocked));
                        if (g_log) {
                            g_log("cancel_wars_with_missing_countries: war 0x%08X emptied (removed %lu+%lu); auto-cancel flag cleared",
                                  static_cast<unsigned>(war),
                                  static_cast<unsigned long>(removedAttackers),
                                  static_cast<unsigned long>(removedDefenders));
                        }
                    }
                }
            }
        }
        node = next;
    }
}

void __stdcall WarTickCancelMissingCountriesThunk(uint32_t world) {
    if (g_cancelWarsWithMissingCountries) {
        __try {
            RemoveMissingWarParticipants(world);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            if (g_log) g_log("cancel_wars_with_missing_countries: guarded fault; native war tick continues");
        }
    }
    if (g_originalWarTick) g_originalWarTick(world);
}

// ---------------------------------------------------------------
// date trigger ([ScriptExtensions] date_trigger)
// ---------------------------------------------------------------
static bool ParseDateNumber(const char*& cursor, int* value) {
    if (!cursor || !value) return false;
    while (*cursor == ' ' || *cursor == '\t') ++cursor;
    if (*cursor < '0' || *cursor > '9') return false;
    int result = 0;
    while (*cursor >= '0' && *cursor <= '9') {
        result = result * 10 + (*cursor - '0');
        if (result > 100000) return false;
        ++cursor;
    }
    *value = result;
    return true;
}

// MM/DD/YYYY is the requested form (01/21/1837). YYYY.MM.DD, YYYY/MM/DD,
// YYYY-MM-DD and DD/MM/YYYY (when the first component is greater than 12) are
// accepted too. The game calendar has 365-day years and no leap years, so the
// day number is (year + 5000) * 365 + day-of-year - 1.
static bool ParseGameDate(const char* text, int32_t* outDay) {
    if (!text || !outDay) return false;
    const char* cursor = text;
    int first = 0, second = 0, third = 0;
    if (!ParseDateNumber(cursor, &first)) return false;
    if (*cursor != '/' && *cursor != '.' && *cursor != '-') return false;
    const char separator = *cursor++;
    if (!ParseDateNumber(cursor, &second)) return false;
    if (*cursor != separator) return false;
    ++cursor;
    if (!ParseDateNumber(cursor, &third)) return false;
    while (*cursor == ' ' || *cursor == '\t') ++cursor;
    if (*cursor != '\0') return false;

    int year = 0, month = 0, day = 0;
    if (first >= 1000) {          // YYYY.MM.DD / YYYY/MM/DD / YYYY-MM-DD
        year = first; month = second; day = third;
    } else if (first > 12) {      // DD/MM/YYYY
        day = first; month = second; year = third;
    } else {                      // MM/DD/YYYY (requested)
        month = first; day = second; year = third;
    }
    if (year < kYearBase || year > 20000) return false;
    if (month < 1 || month > 12) return false;
    static const int kMonthDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (day < 1 || day > kMonthDays[month - 1]) return false;
    int dayOfYear = day - 1;
    for (int i = 0; i < month - 1; ++i) dayOfYear += kMonthDays[i];
    *outDay = (year - kYearBase) * static_cast<int32_t>(kDaysPerYear) + dayOfYear;
    return true;
}

// std::string of the engine: 16-byte buffer / pointer, size at +0x10,
// capacity at +0x14 (the has_country_flag value string lives at object+0x1C).
static const char* EngineString(const void* stringObject) {
    if (!stringObject) return "";
    const unsigned char* bytes = static_cast<const unsigned char*>(stringObject);
    uint32_t capacity = 0;
    memcpy(&capacity, bytes + 0x14, sizeof(capacity));
    if (capacity >= 0x10) {
        const char* pointer = nullptr;
        memcpy(&pointer, bytes, sizeof(pointer));
        return pointer ? pointer : "";
    }
    return reinterpret_cast<const char*>(bytes);
}

static void ConstructEngineString(void* dest, const char* text) {
    if (!dest) return;
    unsigned char* bytes = static_cast<unsigned char*>(dest);
    const char* source = text ? text : "";
    const size_t length = strlen(source);
    if (length <= 15) {
        memcpy(bytes, source, length + 1);
        const uint32_t size = static_cast<uint32_t>(length);
        memcpy(bytes + 0x10, &size, sizeof(size));
        const uint32_t capacity = 15;
        memcpy(bytes + 0x14, &capacity, sizeof(capacity));
        return;
    }

    char* buffer = nullptr;
    if (g_gameImageBase) {
        typedef void* (__cdecl* OperatorNewFn)(unsigned);
        OperatorNewFn operatorNew =
            reinterpret_cast<OperatorNewFn>(g_gameImageBase + kOperatorNewRva);
        buffer = static_cast<char*>(operatorNew(static_cast<unsigned>(length + 1)));
    }
    if (!buffer) {
        bytes[0] = '\0';
        const uint32_t zero = 0;
        memcpy(bytes + 0x10, &zero, sizeof(zero));
        const uint32_t capacity = 15;
        memcpy(bytes + 0x14, &capacity, sizeof(capacity));
        return;
    }
    memcpy(buffer, source, length + 1);
    memcpy(bytes, &buffer, sizeof(buffer));
    const uint32_t size = static_cast<uint32_t>(length);
    memcpy(bytes + 0x10, &size, sizeof(size));
    const uint32_t capacity = static_cast<uint32_t>(length);
    memcpy(bytes + 0x14, &capacity, sizeof(capacity));
}

// Evaluate slot 6: thiscall (this, scope), RET 4. The cached target day is
// stored in the free four bytes at +0x34 when the trigger is created.
static BOOL __fastcall EvaluateDateTrigger(void* self, void* edx, void* ctx) {
    (void)edx;
    (void)ctx;
    BOOL result = FALSE;
    __try {
        int32_t targetDay = -1;
        memcpy(&targetDay, static_cast<const char*>(self) + kFlagTriggerCacheOffset,
               sizeof(targetDay));
        if (targetDay >= 0 && g_worldGlobal) {
            uint32_t world = 0;
            memcpy(&world, reinterpret_cast<const void*>(g_worldGlobal), sizeof(world));
            if (world) {
                uint32_t hours = 0;
                memcpy(&hours, reinterpret_cast<const void*>(
                                   static_cast<uintptr_t>(world) + kWorldDateOffset),
                       sizeof(hours));
                const int32_t currentDay = static_cast<int32_t>(hours / kHoursPerDay);
                result = (currentDay >= targetDay) ? TRUE : FALSE;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result = FALSE;
    }
    return result;
}

// Tooltip slot 10: thiscall (this, dest, arg1, negate, arg3), RET 0x10.
// Prints the script syntax, so a decision shows "date = 01/21/1837".
static void* __fastcall DateTriggerTooltip(void* self, void* edx, void* dest, void* arg1,
                                           int negate, int arg3) {
    (void)edx;
    (void)arg1;
    (void)arg3;
    __try {
        char text[192] = {};
        const char* value = EngineString(static_cast<const char*>(self) + kFlagTriggerStringOffset);
        _snprintf_s(text, sizeof(text), _TRUNCATE, "%s\xA7" "Ydate = %s\xA7" "W\n",
                    (negate & 0xFF) ? "NOT " : "", value);
        ConstructEngineString(dest, text);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ConstructEngineString(dest, "date\n");
    }
    return dest;
}

// Entry hook on TriggerBlock_AddChild. Every token except "date" goes to the
// next factory (the core's province-flags hook when FIX_PROVINCE_FLAGS=1, or
// the local trampoline). For "date" the native has_country_flag class is built
// so the parser stores the raw value text, then the object gets the private
// vtable and the cached target day.
static void __fastcall HookDateTriggerFactory(void* self, void* edx, void* ctx, int token) {
    if (!g_nextTriggerFactory) return;
    if (token != kTokenDate || !ctx ||
        _stricmp(static_cast<const char*>(ctx) + kTriggerKeyTextOffset, "date") != 0) {
        g_nextTriggerFactory(self, edx, ctx, token);
        return;
    }

    void** beginBefore = *reinterpret_cast<void***>(static_cast<char*>(self) + 0x8);
    void** endBefore = *reinterpret_cast<void***>(static_cast<char*>(self) + 0xC);
    const uintptr_t countBefore =
        (beginBefore && endBefore > beginBefore)
            ? static_cast<uintptr_t>(endBefore - beginBefore)
            : 0;
    g_nextTriggerFactory(self, edx, ctx, kTokenHasCountryFlag);
    __try {
        void** begin = *reinterpret_cast<void***>(static_cast<char*>(self) + 0x8);
        void** end = *reinterpret_cast<void***>(static_cast<char*>(self) + 0xC);
        if (!begin || !end || end <= begin ||
            static_cast<uintptr_t>(end - begin) != countBefore + 1) {
            if (g_log) g_log("date trigger: the trigger block did not accept the value");
            return;
        }
        void* object = end[-1];
        if (!object ||
            *reinterpret_cast<uint32_t*>(object) !=
                static_cast<uint32_t>(g_gameImageBase + kFlagTriggerVtRva)) {
            if (g_log) g_log("date trigger: unexpected trigger class after parsing (%p)", object);
            return;
        }
        const char* value =
            EngineString(static_cast<const char*>(object) + kFlagTriggerStringOffset);
        int32_t targetDay = -1;
        if (!ParseGameDate(value, &targetDay)) {
            if (InterlockedIncrement(&g_dateTriggerParseFailures) <= 20 && g_log) {
                g_log("date trigger: invalid date '%s' (use MM/DD/YYYY, e.g. 01/21/1837); "
                      "the condition is always false", value);
            }
        }
        memcpy(static_cast<char*>(object) + kFlagTriggerCacheOffset, &targetDay,
               sizeof(targetDay));
        *reinterpret_cast<void**>(object) = g_dateTriggerVtable;
        if (InterlockedIncrement(&g_dateTriggersCreated) <= 20 && g_log) {
            g_log("date trigger: created '%s' -> game day %ld", value,
                  static_cast<long>(targetDay));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (g_log) g_log("date trigger: exception while replacing the trigger class");
    }
}

bool InstallDateTrigger(uintptr_t imageBase) {
    if (!imageBase) return false;
    g_gameImageBase = imageBase;

    void** sourceVtable = reinterpret_cast<void**>(imageBase + kFlagTriggerVtRva);
    if (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(sourceVtable[6])) !=
            static_cast<uint32_t>(imageBase + kFlagTriggerEvaluateRva) ||
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(sourceVtable[10])) !=
            static_cast<uint32_t>(imageBase + kFlagTriggerTooltipRva)) {
        if (g_log) {
            g_log("date trigger: has_country_flag vtable mismatch (slot6=0x%08X slot10=0x%08X); "
                  "not installed",
                  static_cast<unsigned>(reinterpret_cast<uintptr_t>(sourceVtable[6])),
                  static_cast<unsigned>(reinterpret_cast<uintptr_t>(sourceVtable[10])));
        }
        return false;
    }

    g_dateTriggerVtableBuf[0] = sourceVtable[-1];
    for (int i = 0; i < 16; ++i) g_dateTriggerVtableBuf[1 + i] = sourceVtable[i];
    g_dateTriggerVtable = &g_dateTriggerVtableBuf[1];
    g_dateTriggerVtable[6] = (void*)&EvaluateDateTrigger;
    g_dateTriggerVtable[10] = (void*)&DateTriggerTooltip;

    unsigned char* entry = reinterpret_cast<unsigned char*>(imageBase + kTriggerFactoryRva);
    static const unsigned char nativePrologue[6] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8};

    if (entry[0] == 0xE9) {
        int32_t displacement = 0;
        memcpy(&displacement, entry + 1, sizeof(displacement));
        g_nextTriggerFactory =
            reinterpret_cast<TriggerFactoryFn>(entry + 5 + displacement);
    } else if (memcmp(entry, nativePrologue, sizeof(nativePrologue)) == 0) {
        DWORD oldTrampolineProtection = 0;
        if (!VirtualProtect(g_dateFactoryTrampoline, sizeof(g_dateFactoryTrampoline),
                            PAGE_EXECUTE_READWRITE, &oldTrampolineProtection)) {
            return false;
        }
        memcpy(g_dateFactoryTrampoline, entry, sizeof(nativePrologue));
        g_dateFactoryTrampoline[6] = 0xE9;
        const int32_t backDisplacement = static_cast<int32_t>(
            reinterpret_cast<uintptr_t>(entry) + sizeof(nativePrologue) -
            (reinterpret_cast<uintptr_t>(g_dateFactoryTrampoline) + 11));
        memcpy(g_dateFactoryTrampoline + 7, &backDisplacement, sizeof(backDisplacement));
        FlushInstructionCache(GetCurrentProcess(), g_dateFactoryTrampoline,
                              sizeof(g_dateFactoryTrampoline));
        g_nextTriggerFactory =
            reinterpret_cast<TriggerFactoryFn>(&g_dateFactoryTrampoline[0]);
    } else {
        if (g_log) {
            g_log("date trigger: unexpected trigger factory prologue "
                  "(%02X %02X %02X %02X); not installed",
                  entry[0], entry[1], entry[2], entry[3]);
        }
        return false;
    }

    if (g_nextTriggerFactory == reinterpret_cast<TriggerFactoryFn>(&HookDateTriggerFactory)) {
        return false;
    }

    DWORD oldProtection = 0;
    if (!VirtualProtect(entry, 6, PAGE_EXECUTE_READWRITE, &oldProtection)) return false;
    unsigned char jump[6] = {0xE9, 0, 0, 0, 0, 0x90};
    const int32_t displacement = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(&HookDateTriggerFactory) -
        (reinterpret_cast<uintptr_t>(entry) + 5));
    memcpy(jump + 1, &displacement, sizeof(displacement));
    memcpy(entry, jump, sizeof(jump));
    DWORD ignored = 0;
    const BOOL restored = VirtualProtect(entry, 6, oldProtection, &ignored);
    const BOOL flushed = FlushInstructionCache(GetCurrentProcess(), entry, 6);
    if (g_log && (!restored || !flushed)) {
        g_log("date trigger: factory hook installed with protection_restored=%u cache_flushed=%u",
              static_cast<unsigned>(restored), static_cast<unsigned>(flushed));
    }
    return true;
}

// fire_on_time: walk a trigger tree looking for a leaf that depends on the
// calendar (our date trigger, CYearTrigger or CMonthTrigger). The candidate
// rebuild only needs to know whether the event can become true without waiting
// for the next month change; the daily scan evaluates the full trigger again.
static bool EventTriggerHasTimeCondition(uint32_t trigger, int depth, int* budget) {
    if (!trigger || !budget || *budget <= 0 || depth > 64) return false;
    --*budget;
    uint32_t vtable = 0;
    memcpy(&vtable, reinterpret_cast<const void*>(static_cast<uintptr_t>(trigger)), sizeof(vtable));
    if (g_dateTriggerVtable &&
        vtable == static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_dateTriggerVtable))) {
        return true;
    }
    if (vtable == static_cast<uint32_t>(g_gameImageBase + kVtYearTriggerRva) ||
        vtable == static_cast<uint32_t>(g_gameImageBase + kVtMonthTriggerRva)) {
        return true;
    }
    if (vtable != static_cast<uint32_t>(g_gameImageBase + kVtAndTriggerRva) &&
        vtable != static_cast<uint32_t>(g_gameImageBase + kVtOrTriggerRva) &&
        vtable != static_cast<uint32_t>(g_gameImageBase + kVtNotTriggerRva) &&
        vtable != static_cast<uint32_t>(g_gameImageBase + kVtContextTriggerRva)) {
        return false;
    }
    uint32_t begin = 0, end = 0;
    memcpy(&begin, reinterpret_cast<const void*>(static_cast<uintptr_t>(trigger) + 0x8), sizeof(begin));
    memcpy(&end, reinterpret_cast<const void*>(static_cast<uintptr_t>(trigger) + 0xC), sizeof(end));
    if (!begin || end <= begin) return false;
    uint32_t count = (end - begin) / 4;
    if (count > 1024) count = 1024;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t child = 0;
        memcpy(&child, reinterpret_cast<const void*>(static_cast<uintptr_t>(begin) + i * 4), sizeof(child));
        if (EventTriggerHasTimeCondition(child, depth + 1, budget)) return true;
    }
    return false;
}

void __stdcall MapRenderAffinityThunk(uint32_t renderContext) {
    if (!g_renderAffinityMask || !g_originalMapRender) {
        if (g_originalMapRender) g_originalMapRender(renderContext);
        return;
    }

    const DWORD_PTR previousMask = SetThreadAffinityMask(GetCurrentThread(), g_renderAffinityMask);
    if (!previousMask) {
        if (InterlockedCompareExchange(&g_renderAffinityFailureLogged, 1, 0) == 0 && g_log)
            g_log("Map render affinity: SetThreadAffinityMask failed; continuing with Windows scheduling");
        g_originalMapRender(renderContext);
        return;
    }

    // Restore the game thread's previous affinity even if the native render
    // function raises a structured exception.
    __try {
        g_originalMapRender(renderContext);
    } __finally {
        if (!SetThreadAffinityMask(GetCurrentThread(), previousMask) &&
            InterlockedCompareExchange(&g_renderAffinityFailureLogged, 1, 0) == 0 && g_log) {
            g_log("Map render affinity: could not restore the game thread affinity mask");
        }
    }
}

void __stdcall AiFrameAffinityThunk(void* queue) {
    if (!g_originalAiFrameUpdate) return;
    if (!g_aiAffinityMask) {
        g_originalAiFrameUpdate(queue);
        return;
    }

    const DWORD incomingError = GetLastError();
    const DWORD_PTR previousMask = SetThreadAffinityMask(GetCurrentThread(), g_aiAffinityMask);
    if (!previousMask) {
        const DWORD affinityError = GetLastError();
        if (InterlockedCompareExchange(&g_aiAffinityFailureLogged, 1, 0) == 0 && g_log) {
            g_log("AI_FrameUpdate affinity failed (%lu); continuing with Windows scheduling",
                  static_cast<unsigned long>(affinityError));
        }
        SetLastError(incomingError);
        g_originalAiFrameUpdate(queue);
        return;
    }

    SetLastError(incomingError);
    __try {
        g_originalAiFrameUpdate(queue);
    } __finally {
        const DWORD nativeError = GetLastError();
        SetThreadAffinityMask(GetCurrentThread(), previousMask);
        SetLastError(nativeError);
    }
}

// GREAT_NATIONS_COUNT is supplied by common/defines.lua, but changing that
// script value does not resize every compiled/UI consumer. Values above eight
// are supported only together with InstallGreatPowerDisplayLimit, which clamps
// the window loops to the vanilla country_gp0..7/sort_by_gp0..7 controls.
// Apply it to the active mod's define file for the next launch; refuse malformed
// files and replace atomically.
bool ApplyGreatNationsCountOverride(const char* modFolder, uint32_t value,
                                    LogFn logFunction) {
    if (!modFolder || !modFolder[0] || value > static_cast<uint32_t>(kMaxGreatNationsCount)) {
        if (logFunction) logFunction("Great nations count override ignored: expected 0..%d and a valid mod folder",
                                     kMaxGreatNationsCount);
        return false;
    }

    char path[MAX_PATH] = {};
    char tempPath[MAX_PATH] = {};
    char backupPath[MAX_PATH] = {};
    if (_snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\common\\defines.lua", modFolder) < 0 ||
        _snprintf_s(tempPath, sizeof(tempPath), _TRUNCATE, "%s\\common\\defines.lua.v2dll.tmp", modFolder) < 0 ||
        _snprintf_s(backupPath, sizeof(backupPath), _TRUNCATE, "%s\\common\\defines.lua.v2dll.bak", modFolder) < 0) {
        if (logFunction) logFunction("Great nations count override skipped: defines.lua path too long");
        return false;
    }

    // Zero means the optimizer does not override GREAT_NATIONS_COUNT. If an earlier
    // run created our original-file backup, restore it so the mod returns to its own
    // pre-override settings instead of keeping a stale count in defines.lua.
    if (value == 0) {
        if (GetFileAttributesA(backupPath) == INVALID_FILE_ATTRIBUTES) return true;
        if (!CopyFileA(backupPath, tempPath, FALSE) ||
            !MoveFileExA(tempPath, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            const DWORD error = GetLastError();
            DeleteFileA(tempPath);
            if (logFunction) logFunction("Great nations count override restore failed (%lu)",
                                         static_cast<unsigned long>(error));
            return false;
        }
        if (logFunction) logFunction("Restored the mod's original common\\defines.lua; GREAT_NATIONS_COUNT override is off");
        return true;
    }

    HANDLE input = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (input == INVALID_HANDLE_VALUE) {
        if (logFunction) logFunction("Great nations count override skipped: cannot open active mod common\\defines.lua (%lu)",
                                     static_cast<unsigned long>(GetLastError()));
        return false;
    }
    LARGE_INTEGER length = {};
    if (!GetFileSizeEx(input, &length) || length.QuadPart <= 0 || length.QuadPart > 1024 * 1024) {
        CloseHandle(input);
        if (logFunction) logFunction("Great nations count override skipped: defines.lua has an invalid size");
        return false;
    }
    const size_t size = static_cast<size_t>(length.QuadPart);
    char* source = static_cast<char*>(HeapAlloc(GetProcessHeap(), 0, size + 1));
    char* output = static_cast<char*>(HeapAlloc(GetProcessHeap(), 0, size + 32));
    if (!source || !output) {
        if (source) HeapFree(GetProcessHeap(), 0, source);
        if (output) HeapFree(GetProcessHeap(), 0, output);
        CloseHandle(input);
        return false;
    }
    DWORD bytesRead = 0;
    const BOOL readOk = ReadFile(input, source, static_cast<DWORD>(size), &bytesRead, nullptr);
    CloseHandle(input);
    if (!readOk || bytesRead != size) {
        HeapFree(GetProcessHeap(), 0, source);
        HeapFree(GetProcessHeap(), 0, output);
        if (logFunction) logFunction("Great nations count override skipped: failed reading defines.lua");
        return false;
    }
    source[size] = '\0';

    const char key[] = "GREAT_NATIONS_COUNT";
    char* match = nullptr;
    unsigned matches = 0;
    for (char* p = source; (p = strstr(p, key)) != nullptr; ++p) {
        char* lineStart = p;
        while (lineStart > source && lineStart[-1] != '\n' && lineStart[-1] != '\r') --lineStart;
        bool statementStart = true;
        for (char* q = lineStart; q < p; ++q) {
            if (*q != ' ' && *q != '\t') { statementStart = false; break; }
        }
        if (statementStart) { match = p; ++matches; }
    }
    if (matches != 1) {
        HeapFree(GetProcessHeap(), 0, source);
        HeapFree(GetProcessHeap(), 0, output);
        if (logFunction) logFunction("Great nations count override skipped: expected one GREAT_NATIONS_COUNT assignment, found %u", matches);
        return false;
    }

    char* cursor = match + sizeof(key) - 1;
    while (*cursor == ' ' || *cursor == '\t') ++cursor;
    if (*cursor++ != '=') {
        HeapFree(GetProcessHeap(), 0, source);
        HeapFree(GetProcessHeap(), 0, output);
        if (logFunction) logFunction("Great nations count override skipped: malformed GREAT_NATIONS_COUNT assignment");
        return false;
    }
    while (*cursor == ' ' || *cursor == '\t') ++cursor;
    char* numberEnd = cursor;
    while (*numberEnd >= '0' && *numberEnd <= '9') ++numberEnd;
    if (numberEnd == cursor || (*numberEnd != ',' && *numberEnd != ' ' && *numberEnd != '\t' &&
                                *numberEnd != '\r' && *numberEnd != '\n' && *numberEnd != '-' &&
                                *numberEnd != '\0')) {
        HeapFree(GetProcessHeap(), 0, source);
        HeapFree(GetProcessHeap(), 0, output);
        if (logFunction) logFunction("Great nations count override skipped: value is not a plain integer");
        return false;
    }

    char replacement[16] = {};
    const int replacementLength = _snprintf_s(replacement, sizeof(replacement), _TRUNCATE, "%lu",
                                               static_cast<unsigned long>(value));
    if (replacementLength <= 0) {
        HeapFree(GetProcessHeap(), 0, source);
        HeapFree(GetProcessHeap(), 0, output);
        return false;
    }
    const size_t prefixLength = static_cast<size_t>(cursor - source);
    const size_t suffixLength = size - static_cast<size_t>(numberEnd - source);
    memcpy(output, source, prefixLength);
    memcpy(output + prefixLength, replacement, static_cast<size_t>(replacementLength));
    memcpy(output + prefixLength + replacementLength, numberEnd, suffixLength);
    const size_t outputSize = prefixLength + static_cast<size_t>(replacementLength) + suffixLength;
    HeapFree(GetProcessHeap(), 0, source);

    // Keep the initial file so the user can restore it manually if desired.
    if (!CopyFileA(path, backupPath, TRUE) && GetLastError() != ERROR_FILE_EXISTS) {
        HeapFree(GetProcessHeap(), 0, output);
        if (logFunction) logFunction("Great nations count override skipped: could not create defines.lua.v2dll.bak (%lu)",
                                     static_cast<unsigned long>(GetLastError()));
        return false;
    }

    HANDLE temp = CreateFileA(tempPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (temp == INVALID_HANDLE_VALUE) {
        HeapFree(GetProcessHeap(), 0, output);
        if (logFunction) logFunction("Great nations count override skipped: cannot create temporary defines file (%lu)",
                                     static_cast<unsigned long>(GetLastError()));
        return false;
    }
    DWORD bytesWritten = 0;
    const BOOL writeOk = WriteFile(temp, output, static_cast<DWORD>(outputSize), &bytesWritten, nullptr);
    FlushFileBuffers(temp);
    CloseHandle(temp);
    HeapFree(GetProcessHeap(), 0, output);
    if (!writeOk || bytesWritten != outputSize ||
        !MoveFileExA(tempPath, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD error = GetLastError();
        DeleteFileA(tempPath);
        if (logFunction) logFunction("Great nations count override failed to replace defines.lua (%lu)",
                                     static_cast<unsigned long>(error));
        return false;
    }
    if (logFunction) logFunction("Set GREAT_NATIONS_COUNT=%lu in active mod defines.lua; restart the game to apply it",
                                 static_cast<unsigned long>(value));
    return true;
}

// Reads every option from one ini file. Missing files are created with the
// built-in defaults and missing keys are appended, so the user can see every
// option. The caller decides which file is authoritative.
static void ReadTextOptionsFromIni(const char* iniPath, LogFn logFunction) {
    const DWORD attributes = GetFileAttributesA(iniPath);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        static const char defaults[] =
            "; Country Daily Optimizer options. Skipping empty countries can change simulation behavior.\r\n"
            "[CountryDailyOptimizer]\r\n"
            "; The active mod's own v2dll_country_daily_optimizer.ini always wins.\r\n"
            "; If the mod has none, local_config=1 creates/uses the local INI next to the\r\n"
            "; plugin DLL; local_config=0 creates it inside the mod folder instead.\r\n"
            "local_config=1\r\n"
            "skip_empty_country_daily_update=0\r\n"
            "skip_empty_country_prepass=0\r\n"
            "cleanup_armies_of_landless_countries=0\r\n"
            "render_thread_core=0\r\n"
            "ai_thread_core=0\r\n"
            "prefetch_country_relations=0\r\n"
            "optimize_ai_target_lookup=0\r\n"
            "great_nations_count_override=0\r\n"
            "keep_puppets_when_great_powers=0\r\n"
            "block_puppets_from_great_powers=1\r\n"
            "prefetch_pop_reset_chain=0\r\n"
            "prefetch_pop_culture=0\r\n"
            "prefetch_pop_religion=0\r\n"
            "event_scan_interval_days=2\r\n"
            "disable_log=0\r\n"
            "disable_map_3d_scene_render=0\r\n"
            "loading_screen_throttle=1\r\n"
            "loading_screen_throttle_ms=50\r\n"
            "fast_file_checksum=1\r\n"
            "fast_texture_cache=1\r\n"
            "fast_flags_cache=1\r\n"
            "fast_file_io=1\r\n"
            "fast_startup=1\r\n"
            "\r\n[Multiplayer]\r\n"
            "state_checksum=1\r\n"
            "oos_notice=1\r\n"
            "fix_rng_resync=1\r\n"
            "event_seed_sync=1\r\n"
            "sync_world_rng=1\r\n"
            "world_rng_private_sites=00820D18 00821F32 008387C2 00838955 0083DE11 00846408 0085599E 008569CF 0085CFBF\r\n"
            "oos_test_button=1\r\n"
            "host_only_kick=1\r\n"
            "stable_checksum=1\r\n"
            "auto_rehost=1\r\n"
            "clean_state_on_menu=1\r\n"
            "hostjoin_log=1\r\n"
            "rehost_flush_frames=45\r\n"
            "host_lobby_wait_ms=20000\r\n"
            "client_join_delay_ms=10000\r\n"
            "auto_rehost_timeout_ms=120000\r\n"
            "lan_scan=1\r\n"
            "lan_scan_port=1639\r\n"
            "lan_scan_interval_ms=2000\r\n"
            "lan_scan_timeout_ms=6000\r\n"
            "\r\n[Puppets]\r\n"
            "allow_justify_puppets=1\r\n"
            "allow_puppet_justify=1\r\n"
            "allow_puppet_add_wargoal=1\r\n"
            "allow_puppet_declare=1\r\n"
            "allow_declare_puppets=1\r\n"
            "no_puppet_war_autocancel=1\r\n"
            "allow_peace_with_puppets=1\r\n"
            "allow_puppet_peace=1\r\n"
            "allow_puppet_occupations=1\r\n"
            "allow_puppet_ai_diplomacy=1\r\n"
            "\r\n[Wars]\r\n"
            "cancel_wars_with_missing_countries=1\r\n"
            "\r\n[Events]\r\n"
            "fire_on_time=1\r\n"
            "\r\n[ScriptExtensions]\r\n"
            "date_trigger=1\r\n"
            "guard_missing_modifiers=1\r\n";
        HANDLE file = CreateFileA(iniPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, defaults, static_cast<DWORD>(sizeof(defaults) - 1), &written, nullptr);
            CloseHandle(file);
        }
    }

    const struct { const char* key; const char* value; } mpDefaults[] = {
        {"state_checksum", "1"}, {"oos_notice", "1"}, {"fix_rng_resync", "1"},
        {"event_seed_sync", "1"},
        {"sync_world_rng", "1"}, {"oos_test_button", "1"},
        {"host_only_kick", "1"},
        {"stable_checksum", "1"}, {"auto_rehost", "1"},
        {"clean_state_on_menu", "1"},
        {"hostjoin_log", "1"},
        {"rehost_flush_frames", "45"},
        {"host_lobby_wait_ms", "20000"}, {"client_join_delay_ms", "10000"},
        {"auto_rehost_timeout_ms", "120000"},
        {"lan_scan", "1"}, {"lan_scan_port", "1639"},
        {"lan_scan_interval_ms", "2000"}, {"lan_scan_timeout_ms", "6000"},
    };
    for (const auto& option : mpDefaults) {
        char value[16] = {};
        if (GetPrivateProfileStringA("Multiplayer", option.key, "__missing__", value,
                                     sizeof(value), iniPath) == 0 || strcmp(value, "__missing__") == 0) {
            WritePrivateProfileStringA("Multiplayer", option.key, option.value, iniPath);
        }
    }
    // The private-site list does not fit the 16-byte buffer above.
    {
        char value[512] = {};
        if (GetPrivateProfileStringA("Multiplayer", "world_rng_private_sites", "__missing__", value,
                                     sizeof(value), iniPath) == 0 || strcmp(value, "__missing__") == 0) {
            WritePrivateProfileStringA("Multiplayer", "world_rng_private_sites",
                                       kDefaultWorldRngPrivateSites, iniPath);
        }
    }

    const struct { const char* key; const char* value; } puppetDefaults[] = {
        {"allow_justify_puppets", "1"}, {"allow_puppet_justify", "1"},
        {"allow_puppet_add_wargoal", "1"}, {"allow_puppet_declare", "1"},
        {"allow_declare_puppets", "1"}, {"no_puppet_war_autocancel", "1"},
        {"allow_peace_with_puppets", "1"}, {"allow_puppet_peace", "1"},
        {"allow_puppet_occupations", "1"}, {"allow_puppet_ai_diplomacy", "1"},
    };
    for (const auto& option : puppetDefaults) {
        char value[16] = {};
        if (GetPrivateProfileStringA("Puppets", option.key, "__missing__", value,
                                     sizeof(value), iniPath) == 0 || strcmp(value, "__missing__") == 0) {
            WritePrivateProfileStringA("Puppets", option.key, option.value, iniPath);
        }
    }

    const struct { const char* key; const char* value; } warDefaults[] = {
        {"cancel_wars_with_missing_countries", "1"},
    };
    for (const auto& option : warDefaults) {
        char value[16] = {};
        if (GetPrivateProfileStringA("Wars", option.key, "__missing__", value,
                                     sizeof(value), iniPath) == 0 || strcmp(value, "__missing__") == 0) {
            WritePrivateProfileStringA("Wars", option.key, option.value, iniPath);
        }
    }

    const struct { const char* key; const char* value; } eventDefaults[] = {
        {"fire_on_time", "1"},
    };
    for (const auto& option : eventDefaults) {
        char value[16] = {};
        if (GetPrivateProfileStringA("Events", option.key, "__missing__", value,
                                     sizeof(value), iniPath) == 0 || strcmp(value, "__missing__") == 0) {
            WritePrivateProfileStringA("Events", option.key, option.value, iniPath);
        }
    }

    const struct { const char* key; const char* value; } scriptDefaults[] = {
        {"date_trigger", "1"}, {"guard_missing_modifiers", "1"},
    };
    for (const auto& option : scriptDefaults) {
        char value[16] = {};
        if (GetPrivateProfileStringA("ScriptExtensions", option.key, "__missing__", value,
                                     sizeof(value), iniPath) == 0 || strcmp(value, "__missing__") == 0) {
            WritePrivateProfileStringA("ScriptExtensions", option.key, option.value, iniPath);
        }
    }

    char optionValue[32] = {};
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "local_config",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "local_config", "1", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "disable_map_3d_scene_render",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "disable_map_3d_scene_render", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "loading_screen_throttle",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "loading_screen_throttle", "1", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "loading_screen_throttle_ms",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "loading_screen_throttle_ms", "50", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "fast_file_checksum",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "fast_file_checksum", "1", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "fast_texture_cache",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "fast_texture_cache", "1", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "fast_flags_cache",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "fast_flags_cache", "1", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "fast_file_io",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "fast_file_io", "1", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "fast_startup",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "fast_startup", "1", iniPath);
    }

    g_skipEmptyDailyUpdate = GetPrivateProfileIntA("CountryDailyOptimizer",
        "skip_empty_country_daily_update", 0, iniPath) == 1;
    g_skipEmptyPrePass = GetPrivateProfileIntA("CountryDailyOptimizer",
        "skip_empty_country_prepass", 0, iniPath) == 1;
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "cleanup_armies_of_landless_countries",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "cleanup_armies_of_landless_countries", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "render_thread_core",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "render_thread_core", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "ai_thread_core",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "ai_thread_core", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "prefetch_country_relations",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "prefetch_country_relations", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "optimize_ai_target_lookup",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "optimize_ai_target_lookup", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "great_nations_count_override",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "great_nations_count_override", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "keep_puppets_when_great_powers",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "keep_puppets_when_great_powers", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "block_puppets_from_great_powers",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "block_puppets_from_great_powers", "1", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "event_scan_interval_days",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "event_scan_interval_days", "2", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "prefetch_pop_reset_chain",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "prefetch_pop_reset_chain", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "prefetch_pop_culture",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "prefetch_pop_culture", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "prefetch_pop_religion",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "prefetch_pop_religion", "0", iniPath);
    }
    if (GetPrivateProfileStringA("CountryDailyOptimizer", "disable_log",
                                  "__missing__", optionValue, sizeof(optionValue), iniPath) == 0 ||
        strcmp(optionValue, "__missing__") == 0) {
        WritePrivateProfileStringA("CountryDailyOptimizer", "disable_log", "0", iniPath);
    }
    g_disableMap3DSceneRender = GetPrivateProfileIntA("CountryDailyOptimizer",
        "disable_map_3d_scene_render", 0, iniPath) == 1;
    g_throttleLoadingScreen = GetPrivateProfileIntA("CountryDailyOptimizer",
        "loading_screen_throttle", 1, iniPath) == 1;
    g_loadingScreenThrottleMs = static_cast<uint32_t>(GetPrivateProfileIntA(
        "CountryDailyOptimizer", "loading_screen_throttle_ms", 50, iniPath));
    if (g_loadingScreenThrottleMs < 1) g_loadingScreenThrottleMs = 1;
    if (g_loadingScreenThrottleMs > 1000) g_loadingScreenThrottleMs = 1000;
    g_fastFileChecksum = GetPrivateProfileIntA("CountryDailyOptimizer",
        "fast_file_checksum", 1, iniPath) == 1;
    g_fastTextureCache = GetPrivateProfileIntA("CountryDailyOptimizer",
        "fast_texture_cache", 1, iniPath) == 1;
    g_fastFlagsCache = GetPrivateProfileIntA("CountryDailyOptimizer",
        "fast_flags_cache", 1, iniPath) == 1;
    g_fastFileIo = GetPrivateProfileIntA("CountryDailyOptimizer",
        "fast_file_io", 1, iniPath) == 1;
    g_fastStartup = GetPrivateProfileIntA("CountryDailyOptimizer",
        "fast_startup", 1, iniPath) == 1;
    g_cleanupArmiesOfLandlessCountries = GetPrivateProfileIntA("CountryDailyOptimizer",
        "cleanup_armies_of_landless_countries", 0, iniPath) == 1;
    g_renderThreadCore = static_cast<uint32_t>(GetPrivateProfileIntA(
        "CountryDailyOptimizer", "render_thread_core", 0, iniPath));
    g_aiThreadCore = static_cast<uint32_t>(GetPrivateProfileIntA(
        "CountryDailyOptimizer", "ai_thread_core", 0, iniPath));
    if (g_aiThreadCore > sizeof(DWORD_PTR) * 8) g_aiThreadCore = 0;
    g_prefetchCountryRelationsFromIni = GetPrivateProfileIntA(
        "CountryDailyOptimizer", "prefetch_country_relations", 0, iniPath) == 1;
    g_optimizeAiTargetLookup = GetPrivateProfileIntA(
        "CountryDailyOptimizer", "optimize_ai_target_lookup", 0, iniPath) == 1;
    const int configuredGreatNationsCount = GetPrivateProfileIntA(
        "CountryDailyOptimizer", "great_nations_count_override", 0, iniPath);
    if (configuredGreatNationsCount > kMaxGreatNationsCount) {
        char maxValue[16] = {};
        _snprintf_s(maxValue, sizeof(maxValue), _TRUNCATE, "%d", kMaxGreatNationsCount);
        g_greatNationsCountOverride = static_cast<uint32_t>(kMaxGreatNationsCount);
        WritePrivateProfileStringA("CountryDailyOptimizer", "great_nations_count_override", maxValue, iniPath);
        if (logFunction) logFunction("Great nations count override %d is above the supported maximum: resetting the INI value to %d",
                                     configuredGreatNationsCount, kMaxGreatNationsCount);
    } else if (configuredGreatNationsCount < 0) {
        g_greatNationsCountOverride = 0;
        WritePrivateProfileStringA("CountryDailyOptimizer", "great_nations_count_override", "0", iniPath);
        if (logFunction) logFunction("Negative great nations count override ignored; reset to 0");
    } else {
        g_greatNationsCountOverride = static_cast<uint32_t>(configuredGreatNationsCount);
    }
    g_keepPuppetsWhenGreatPowers = GetPrivateProfileIntA(
        "CountryDailyOptimizer", "keep_puppets_when_great_powers", 0, iniPath) == 1;
    g_blockPuppetsFromGreatPowers = GetPrivateProfileIntA(
        "CountryDailyOptimizer", "block_puppets_from_great_powers", 1, iniPath) == 1;
    g_eventScanIntervalDays = static_cast<uint32_t>(GetPrivateProfileIntA(
        "CountryDailyOptimizer", "event_scan_interval_days", 2, iniPath));
    if (g_eventScanIntervalDays != 4) g_eventScanIntervalDays = 2;
    g_prefetchPopResetChain = GetPrivateProfileIntA(
        "CountryDailyOptimizer", "prefetch_pop_reset_chain", 0, iniPath) == 1;
    g_prefetchPopCulture = GetPrivateProfileIntA(
        "CountryDailyOptimizer", "prefetch_pop_culture", 0, iniPath) == 1;
    g_prefetchPopReligion = GetPrivateProfileIntA(
        "CountryDailyOptimizer", "prefetch_pop_religion", 0, iniPath) == 1;
    g_disableLogging = GetPrivateProfileIntA("CountryDailyOptimizer", "disable_log", 0, iniPath) == 1;
    g_mpStateChecksum = GetPrivateProfileIntA("Multiplayer", "state_checksum", 1, iniPath) == 1;
    g_mpOosNotice = GetPrivateProfileIntA("Multiplayer", "oos_notice", 1, iniPath) == 1;
    g_mpFixRngResync = GetPrivateProfileIntA("Multiplayer", "fix_rng_resync", 1, iniPath) == 1;
    g_mpEventSeedSync = GetPrivateProfileIntA("Multiplayer", "event_seed_sync", 1, iniPath) == 1;
    g_mpSyncWorldRng = GetPrivateProfileIntA("Multiplayer", "sync_world_rng", 1, iniPath) == 1;
    GetPrivateProfileStringA("Multiplayer", "world_rng_private_sites", kDefaultWorldRngPrivateSites,
                             g_mpWorldRngPrivateSites, sizeof(g_mpWorldRngPrivateSites), iniPath);
    g_mpOosTestButton = GetPrivateProfileIntA("Multiplayer", "oos_test_button", 1, iniPath) == 1;
    g_hostOnlyKick = GetPrivateProfileIntA("Multiplayer", "host_only_kick", 1, iniPath) == 1;
    g_stableChecksum = GetPrivateProfileIntA("Multiplayer", "stable_checksum", 1, iniPath) == 1;
    g_autoRehost = GetPrivateProfileIntA("Multiplayer", "auto_rehost", 1, iniPath) == 1;
    g_cleanStateOnMenu =
        GetPrivateProfileIntA("Multiplayer", "clean_state_on_menu", 1, iniPath) == 1;
    g_hostJoinLogEnabled =
        GetPrivateProfileIntA("Multiplayer", "hostjoin_log", 1, iniPath) == 1;
    g_rehostSettleFrames = static_cast<uint32_t>(GetPrivateProfileIntA(
        "Multiplayer", "rehost_flush_frames", 45, iniPath));
    if (g_rehostSettleFrames > 600) g_rehostSettleFrames = 600;
    g_rehostHostLobbyWaitMs = static_cast<uint32_t>(GetPrivateProfileIntA(
        "Multiplayer", "host_lobby_wait_ms", 20000, iniPath));
    g_rehostClientJoinDelayMs = static_cast<uint32_t>(GetPrivateProfileIntA(
        "Multiplayer", "client_join_delay_ms", 10000, iniPath));
    g_rehostTimeoutMs = static_cast<uint32_t>(GetPrivateProfileIntA(
        "Multiplayer", "auto_rehost_timeout_ms", 120000, iniPath));
    if (g_rehostHostLobbyWaitMs < 3000) g_rehostHostLobbyWaitMs = 3000;
    if (g_rehostHostLobbyWaitMs > 600000) g_rehostHostLobbyWaitMs = 600000;
    if (g_rehostClientJoinDelayMs < 1000) g_rehostClientJoinDelayMs = 1000;
    if (g_rehostClientJoinDelayMs > 300000) g_rehostClientJoinDelayMs = 300000;
    if (g_rehostTimeoutMs < 10000) g_rehostTimeoutMs = 10000;
    if (g_rehostTimeoutMs > 1800000) g_rehostTimeoutMs = 1800000;
    g_lanScan = GetPrivateProfileIntA("Multiplayer", "lan_scan", 1, iniPath) == 1;
    g_lanScanPort = static_cast<uint32_t>(GetPrivateProfileIntA(
        "Multiplayer", "lan_scan_port", 1639, iniPath));
    g_lanScanIntervalMs = static_cast<uint32_t>(GetPrivateProfileIntA(
        "Multiplayer", "lan_scan_interval_ms", 2000, iniPath));
    g_lanScanTimeoutMs = static_cast<uint32_t>(GetPrivateProfileIntA(
        "Multiplayer", "lan_scan_timeout_ms", 6000, iniPath));
    if (g_lanScanPort < 1024 || g_lanScanPort > 65535) g_lanScanPort = 1639;
    if (g_lanScanIntervalMs < 250) g_lanScanIntervalMs = 250;
    if (g_lanScanIntervalMs > 60000) g_lanScanIntervalMs = 60000;
    if (g_lanScanTimeoutMs < g_lanScanIntervalMs) g_lanScanTimeoutMs = g_lanScanIntervalMs;
    if (g_lanScanTimeoutMs > 300000) g_lanScanTimeoutMs = 300000;
    // The native pre-start button_kick keeps the position declared in
    // interface/ingamelobby.gui (205,2); the in-game per-row `v2dll_kick`
    // buttons are positioned in menubar.gui (player_entry / short_player_entry).
    // The old kick_button_x / kick_button_y keys no longer move any control and
    // are ignored.
    g_kickFeatureEnabled = g_hostOnlyKick;
    g_allowJustifyPuppets = GetPrivateProfileIntA("Puppets", "allow_justify_puppets", 1, iniPath) == 1;
    g_allowPuppetJustify = GetPrivateProfileIntA("Puppets", "allow_puppet_justify", 1, iniPath) == 1;
    g_allowPuppetAddWargoal = GetPrivateProfileIntA("Puppets", "allow_puppet_add_wargoal", 1, iniPath) == 1;
    g_allowPuppetDeclare = GetPrivateProfileIntA("Puppets", "allow_puppet_declare", 1, iniPath) == 1;
    g_allowDeclarePuppets = GetPrivateProfileIntA("Puppets", "allow_declare_puppets", 1, iniPath) == 1;
    g_noPuppetWarAutocancel = GetPrivateProfileIntA("Puppets", "no_puppet_war_autocancel", 1, iniPath) == 1;
    g_allowPeaceWithPuppets = GetPrivateProfileIntA("Puppets", "allow_peace_with_puppets", 1, iniPath) == 1;
    g_allowPuppetPeace = GetPrivateProfileIntA("Puppets", "allow_puppet_peace", 1, iniPath) == 1;
    g_allowPuppetOccupations = GetPrivateProfileIntA("Puppets", "allow_puppet_occupations", 1, iniPath) == 1;
    g_allowPuppetAiDiplomacy = GetPrivateProfileIntA("Puppets", "allow_puppet_ai_diplomacy", 1, iniPath) == 1;
    g_cancelWarsWithMissingCountries = GetPrivateProfileIntA(
        "Wars", "cancel_wars_with_missing_countries", 1, iniPath) == 1;
    g_dateTrigger = GetPrivateProfileIntA(
        "ScriptExtensions", "date_trigger", 1, iniPath) == 1;
    g_fireOnTime = GetPrivateProfileIntA("Events", "fire_on_time", 1, iniPath) == 1;
    g_guardMissingModifiers = GetPrivateProfileIntA(
        "ScriptExtensions", "guard_missing_modifiers", 1, iniPath) == 1;
}

// Directory that contains this plugin DLL. The plugin may be loaded from the
// running mod folder or from z_CreatineCore\dll_Submods, so ask Windows instead
// of assuming a fixed layout.
static bool GetPluginDirectory(char* out, size_t outSize) {
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    HMODULE module = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)&GetPluginDirectory, &module) ||
        !module) {
        return false;
    }
    char path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameA(module, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    char* separator = strrchr(path, '\\');
    if (!separator) separator = strrchr(path, '/');
    if (!separator) return false;
    *separator = '\0';
    return strncpy_s(out, outSize, path, _TRUNCATE) == 0;
}

static bool GetGameDirectory(char* out, size_t outSize) {
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    char path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    char* separator = strrchr(path, '\\');
    if (!separator) separator = strrchr(path, '/');
    if (!separator) return false;
    *separator = '\0';
    return strncpy_s(out, outSize, path, _TRUNCATE) == 0;
}

static bool EnsureDirectoryExists(const char* path) {
    if (!path || !path[0]) return false;
    const DWORD attributes = GetFileAttributesA(path);
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }
    return CreateDirectoryA(path, nullptr) != 0 ||
           GetLastError() == ERROR_ALREADY_EXISTS;
}

// The host password overlay. It is written to the game and active-mod interface
// folders at startup when missing, so a mod that replaces temp_frontend.gui
// cannot hide the field and the user does not have to copy the file by hand.
static const char kPasswordGui[] =
"guiTypes = {\r\n"
"\r\n"
"\twindowType = {\r\n"
"\t\tname = \"v2dll_password_window\"\r\n"
"\t\tbackGround = \"\"\r\n"
"\t\tposition = { x = 87 y = 56 }\r\n"
"\t\tsize = { x = 300 y = 54 }\r\n"
"\t\tmoveable = 0\r\n"
"\t\tdontRender = \"\"\r\n"
"\t\thorizontalBorder = \"\"\r\n"
"\t\tverticalBorder = \"\"\r\n"
"\t\tfullScreen = no\r\n"
"\t\tOrientation = \"CENTER\"\r\n"
"\r\n"
"\t\tinstantTextBoxType = {\r\n"
"\t\t\tname = \"v2dll_password_label\"\r\n"
"\t\t\tposition = { x = 0 y = 0 }\r\n"
"\t\t\ttextureFile = \"\"\r\n"
"\t\t\tfont = \"vic_18\"\r\n"
"\t\t\tborderSize = { x = 1 y = 1 }\r\n"
"\t\t\ttext = \"MS_PASSWORD\"\r\n"
"\t\t\tmaxWidth = 300\r\n"
"\t\t\tmaxHeight = 20\r\n"
"\t\t\tformat = left\r\n"
"\t\t}\r\n"
"\r\n"
"\t\teditBoxType = {\r\n"
"\t\t\tname = \"v2dll_password\"\r\n"
"\t\t\tposition = { x = 0 y = 22 }\r\n"
"\t\t\ttextureFile = \"gfx\\\\interface\\\\small_tiles_dialog.dds\"\r\n"
"\t\t\tfont = \"vic_18\"\r\n"
"\t\t\tborderSize = { x = 8 y = 4 }\r\n"
"\t\t\tsize = { x = 300 y = 32 }\r\n"
"\t\t\ttext = \"\"\r\n"
"\t\t\torientation = \"UPPER_LEFT\"\r\n"
"\t\t}\r\n"
"\t}\r\n"
"}\r\n";

// The active game mod is not api->modFolder in the CreatineCore loader: that
// value is the submod directory (z_CreatineCore\dll_Submods). The launcher
// passes one "-mod=mod/<file>.mod" per ticked mod (and "-mod <name>" when a
// combo box is used), and the values may contain spaces without quotes. Resolve
// every argument from the command line and read the .mod file's path line.
static void NormalizeModName(char* value) {
    if (!value) return;
    char* start = value;
    while (*start == ' ' || *start == '\t' || *start == '"') ++start;
    char* end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t' ||
                           end[-1] == '"' || end[-1] == '\r' ||
                           end[-1] == '\n')) {
        --end;
    }
    *end = '\0';
    if (_strnicmp(start, "mod/", 4) == 0 || _strnicmp(start, "mod\\", 4) == 0) {
        start += 4;
    }
    const size_t length = strlen(start);
    if (length > 4 && _stricmp(start + length - 4, ".mod") == 0) {
        start[length - 4] = '\0';
    }
    if (start != value) memmove(value, start, strlen(start) + 1);
}

struct ActiveModFolderInfo {
    char name[MAX_PATH];
    char folder[MAX_PATH];
    char userDir[MAX_PATH];
};

static void NormalizePathSlashes(char* path) {
    if (!path) return;
    for (char* p = path; *p; ++p) {
        if (*p == '/') *p = '\\';
    }
}

static bool PathExistsAsFile(const char* path) {
    if (!path || !path[0]) return false;
    const DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

static bool PathExistsAsDirectory(const char* path) {
    if (!path || !path[0]) return false;
    const DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// Read a string key = "..." line of a .mod file (for example path or
// user_dir). The key must start the line so replace_path lines do not match;
// quoted and unquoted values are accepted.
static bool ReadModStringValue(const char* modFilePath, const char* key,
                               char* out, size_t outSize) {
    if (!modFilePath || !key || !key[0] || !out || outSize == 0) return false;
    out[0] = '\0';
    FILE* f = nullptr;
    if (fopen_s(&f, modFilePath, "r") != 0 || !f) return false;
    const size_t keyLength = strlen(key);
    char line[1024];
    bool found = false;
    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (_strnicmp(p, key, keyLength) != 0) continue;
        char* q = p + keyLength;
        if (*q != ' ' && *q != '\t' && *q != '=') continue;
        while (*q == ' ' || *q == '\t') ++q;
        if (*q != '=') continue;
        ++q;
        while (*q == ' ' || *q == '\t') ++q;
        const bool quoted = (*q == '"');
        if (quoted) ++q;
        size_t length = 0;
        while (*q && *q != '\r' && *q != '\n' &&
               (quoted ? *q != '"' : (*q != ' ' && *q != '\t' && *q != '#'))) {
            if (length + 1 < outSize) out[length++] = *q;
            ++q;
        }
        out[length] = '\0';
        if (length > 0) {
            found = true;
            break;
        }
    }
    fclose(f);
    if (found) NormalizePathSlashes(out);
    return found;
}

static bool ReadModDeclaredPath(const char* modFilePath, char* out, size_t outSize) {
    return ReadModStringValue(modFilePath, "path", out, outSize);
}

static bool FindModFileCandidate(const char* modArg, const char* gameDir,
                                 char* outModFile, size_t outSize) {
    if (!outModFile || outSize == 0) return false;
    outModFile[0] = '\0';
    if (!modArg || !modArg[0]) return false;
    char candidate[MAX_PATH * 2] = {};
    if (PathExistsAsFile(modArg)) {
        strncpy_s(outModFile, outSize, modArg, _TRUNCATE);
        return true;
    }
    if (gameDir && gameDir[0]) {
        _snprintf_s(candidate, sizeof(candidate), _TRUNCATE, "%s\\%s",
                    gameDir, modArg);
        if (PathExistsAsFile(candidate)) {
            strncpy_s(outModFile, outSize, candidate, _TRUNCATE);
            return true;
        }
        const size_t length = strlen(modArg);
        const bool hasModExtension =
            length > 4 && _stricmp(modArg + length - 4, ".mod") == 0;
        const bool hasPrefix = _strnicmp(modArg, "mod\\", 4) == 0;
        if (!hasModExtension && !hasPrefix) {
            _snprintf_s(candidate, sizeof(candidate), _TRUNCATE, "%s\\mod\\%s.mod",
                        gameDir, modArg);
            if (PathExistsAsFile(candidate)) {
                strncpy_s(outModFile, outSize, candidate, _TRUNCATE);
                return true;
            }
            _snprintf_s(candidate, sizeof(candidate), _TRUNCATE, "%s\\mod\\%s",
                        gameDir, modArg);
            if (PathExistsAsFile(candidate)) {
                strncpy_s(outModFile, outSize, candidate, _TRUNCATE);
                return true;
            }
        }
    }
    return false;
}

// Extract one -mod argument value starting at valueStart. Unquoted -mod= values
// may contain spaces; they end at the .mod extension (or before the next
// option). The launcher's combo box uses "-mod <name>" (space, no '='), which
// runs to the next option/end. Returns the position after the consumed value.
static const char* ParseModArgValue(const char* valueStart, bool equalsForm,
                                    char* token, size_t tokenSize) {
    if (!token || tokenSize == 0) return valueStart;
    token[0] = '\0';
    const char* p = valueStart;
    if (!equalsForm) {
        while (*p == ' ' || *p == '\t') ++p;
    }
    if (*p == '"') {
        ++p;
        size_t length = 0;
        while (*p && *p != '"') {
            if (length + 1 < tokenSize) token[length++] = *p;
            ++p;
        }
        token[length] = '\0';
        if (*p == '"') ++p;
        return p;
    }
    const char* end = nullptr;
    if (equalsForm) {
        for (const char* scan = p; *scan; ++scan) {
            if (_strnicmp(scan, ".mod", 4) == 0) {
                const char after = scan[4];
                if (after == '\0' || after == ' ' || after == '\t' ||
                    after == '"' || after == '\r' || after == '\n') {
                    end = scan + 4;
                    break;
                }
            }
        }
    }
    if (!end) {
        end = p;
        while (*end) {
            if (end[0] == ' ' && end[1] == '-' && end[2] != '\0') break;
            ++end;
        }
        while (end > p && (end[-1] == ' ' || end[-1] == '\t' ||
                           end[-1] == '\r' || end[-1] == '\n')) {
            --end;
        }
    }
    size_t length = static_cast<size_t>(end - p);
    if (length + 1 > tokenSize) length = tokenSize - 1;
    memcpy(token, p, length);
    token[length] = '\0';
    return end;
}

static void AddActiveModCandidate(const char* token, bool equalsForm,
                                  const char* gameDir,
                                  ActiveModFolderInfo* mods, int maxMods,
                                  int* count) {
    (void)equalsForm;
    if (!token || !token[0] || !count || *count >= maxMods) return;
    char clean[MAX_PATH] = {};
    strncpy_s(clean, sizeof(clean), token, _TRUNCATE);
    char* start = clean;
    while (*start == ' ' || *start == '\t' || *start == '"') ++start;
    char* finish = start + strlen(start);
    while (finish > start && (finish[-1] == ' ' || finish[-1] == '\t' ||
                              finish[-1] == '"' || finish[-1] == '\r' ||
                              finish[-1] == '\n')) {
        --finish;
    }
    *finish = '\0';
    if (start != clean) memmove(clean, start, strlen(start) + 1);
    NormalizePathSlashes(clean);
    if (!clean[0]) return;

    char modFile[MAX_PATH * 2] = {};
    char declared[MAX_PATH] = {};
    char folder[MAX_PATH] = {};
    char userDir[MAX_PATH] = {};
    const bool foundModFile = FindModFileCandidate(clean, gameDir, modFile,
                                                   sizeof(modFile));
    if (foundModFile) {
        ReadModStringValue(modFile, "user_dir", userDir, sizeof(userDir));
    }
    if (foundModFile && ReadModDeclaredPath(modFile, declared, sizeof(declared)) &&
        declared[0]) {
        const bool absolute = (declared[0] == '\\' ||
                               (strlen(declared) >= 2 && declared[1] == ':'));
        if (absolute) {
            strncpy_s(folder, sizeof(folder), declared, _TRUNCATE);
        } else if (gameDir && gameDir[0]) {
            _snprintf_s(folder, sizeof(folder), _TRUNCATE, "%s\\%s",
                        gameDir, declared);
        } else {
            strncpy_s(folder, sizeof(folder), declared, _TRUNCATE);
        }
    }
    if (!folder[0]) {
        char baseName[MAX_PATH] = {};
        if (foundModFile && modFile[0]) {
            const char* leaf = strrchr(modFile, '\\');
            leaf = leaf ? leaf + 1 : modFile;
            strncpy_s(baseName, sizeof(baseName), leaf, _TRUNCATE);
        } else {
            strncpy_s(baseName, sizeof(baseName), clean, _TRUNCATE);
        }
        const size_t baseLength = strlen(baseName);
        if (baseLength > 4 && _stricmp(baseName + baseLength - 4, ".mod") == 0) {
            baseName[baseLength - 4] = '\0';
        }
        if (gameDir && gameDir[0]) {
            char modCandidate[MAX_PATH] = {};
            _snprintf_s(modCandidate, sizeof(modCandidate), _TRUNCATE, "%s\\mod\\%s",
                        gameDir, baseName);
            if (PathExistsAsDirectory(modCandidate) ||
                _strnicmp(clean, "mod\\", 4) != 0) {
                strncpy_s(folder, sizeof(folder), modCandidate, _TRUNCATE);
            } else {
                _snprintf_s(folder, sizeof(folder), _TRUNCATE, "%s\\%s",
                            gameDir, clean);
            }
        } else {
            strncpy_s(folder, sizeof(folder), baseName, _TRUNCATE);
        }
    }
    if (!folder[0]) return;

    char name[MAX_PATH] = {};
    if (gameDir && gameDir[0] &&
        _strnicmp(folder, gameDir, strlen(gameDir)) == 0 &&
        folder[strlen(gameDir)] == '\\') {
        const char* relative = folder + strlen(gameDir) + 1;
        if (_strnicmp(relative, "mod\\", 4) == 0) relative += 4;
        strncpy_s(name, sizeof(name), relative, _TRUNCATE);
    } else {
        const char* leaf = strrchr(folder, '\\');
        strncpy_s(name, sizeof(name), leaf ? leaf + 1 : folder, _TRUNCATE);
    }
    if (!name[0]) strncpy_s(name, sizeof(name), clean, _TRUNCATE);

    for (int i = 0; i < *count; ++i) {
        if (_stricmp(mods[i].folder, folder) == 0) return;
    }
    strncpy_s(mods[*count].folder, MAX_PATH, folder, _TRUNCATE);
    strncpy_s(mods[*count].name, MAX_PATH, name, _TRUNCATE);
    strncpy_s(mods[*count].userDir, MAX_PATH, userDir, _TRUNCATE);
    ++*count;
}

static int ResolveActiveMods(const char* gameDir, ActiveModFolderInfo* mods,
                             int maxMods) {
    if (!mods || maxMods <= 0) return 0;
    memset(mods, 0, sizeof(ActiveModFolderInfo) * static_cast<size_t>(maxMods));
    int count = 0;
    const char* commandLine = GetCommandLineA();
    const char* p = commandLine;
    while (p && *p && count < maxMods) {
        const char* hit = nullptr;
        bool equalsForm = false;
        for (const char* q = p; *q; ++q) {
            if (q[0] == '-' &&
                (q[1] == 'm' || q[1] == 'M') &&
                (q[2] == 'o' || q[2] == 'O') &&
                (q[3] == 'd' || q[3] == 'D')) {
                if (q[4] == '=') {
                    hit = q;
                    equalsForm = true;
                    break;
                }
                if (q[4] == ' ' || q[4] == '\t') {
                    hit = q;
                    equalsForm = false;
                    break;
                }
            }
        }
        if (!hit) break;
        char token[MAX_PATH] = {};
        const char* consumed = ParseModArgValue(hit + 5, equalsForm, token,
                                                sizeof(token));
        if (token[0]) {
            AddActiveModCandidate(token, equalsForm, gameDir, mods, maxMods, &count);
        }
        if (!consumed || consumed <= hit) consumed = hit + 5;
        p = consumed;
    }

    // CSettings holds the engine's own active mod string. It is usually
    // available only after startup, but use it as a fallback when the command
    // line carried no -mod argument.
    if (count == 0 && gameDir && gameDir[0]) {
        const char* stored = ActiveModDirectory();
        if (stored && stored[0]) {
            char name[MAX_PATH] = {};
            strncpy_s(name, sizeof(name), stored, _TRUNCATE);
            NormalizeModName(name);
            if (name[0]) {
                _snprintf_s(mods[count].folder, MAX_PATH, _TRUNCATE, "%s\\mod\\%s",
                            gameDir, name);
                strncpy_s(mods[count].name, MAX_PATH, name, _TRUNCATE);
                char modFile[MAX_PATH * 2] = {};
                if (FindModFileCandidate(name, gameDir, modFile, sizeof(modFile))) {
                    ReadModStringValue(modFile, "user_dir", mods[count].userDir,
                                       MAX_PATH);
                }
                ++count;
            }
        }
    }
    return count;
}

static int CollectActiveModFolders(ActiveModFolderInfo* mods, int maxMods) {
    char gameDir[MAX_PATH] = {};
    if (!GetGameDirectory(gameDir, sizeof(gameDir))) return 0;
    return ResolveActiveMods(gameDir, mods, maxMods);
}

static bool GetActiveModFolder(char* out, size_t outSize) {
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    ActiveModFolderInfo mods[16];
    const int count = CollectActiveModFolders(mods, 16);
    if (count > 0) {
        strncpy_s(out, outSize, mods[0].folder, _TRUNCATE);
        return out[0] != '\0';
    }
    char gameDir[MAX_PATH] = {};
    const char* stored = ActiveModDirectory();
    if (stored && stored[0] && GetGameDirectory(gameDir, sizeof(gameDir))) {
        char name[MAX_PATH] = {};
        strncpy_s(name, sizeof(name), stored, _TRUNCATE);
        NormalizeModName(name);
        if (name[0]) {
            _snprintf_s(out, outSize, _TRUNCATE, "%s\\mod\\%s", gameDir, name);
            return out[0] != '\0';
        }
    }
    return false;
}

static bool GetActiveModFolderAt(int index, char* out, size_t outSize) {
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    ActiveModFolderInfo mods[16];
    const int count = CollectActiveModFolders(mods, 16);
    if (index < 0 || index >= count) return false;
    strncpy_s(out, outSize, mods[index].folder, _TRUNCATE);
    return out[0] != '\0';
}

static int GetActiveModFolderCount() {
    ActiveModFolderInfo mods[16];
    return CollectActiveModFolders(mods, 16);
}

// First active mod folder that contains relativeFile (e.g. an INI or
// common\defines.lua). Command-line order is preserved.
static bool FindActiveModFolderWithFile(const char* relativeFile, char* out,
                                        size_t outSize) {
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    if (!relativeFile || !relativeFile[0]) return false;
    ActiveModFolderInfo mods[16];
    const int count = CollectActiveModFolders(mods, 16);
    for (int i = 0; i < count; ++i) {
        char candidate[MAX_PATH * 2] = {};
        if (_snprintf_s(candidate, sizeof(candidate), _TRUNCATE, "%s\\%s",
                        mods[i].folder, relativeFile) < 0) {
            continue;
        }
        if (PathExistsAsFile(candidate)) {
            strncpy_s(out, outSize, mods[i].folder, _TRUNCATE);
            return out[0] != '\0';
        }
    }
    return false;
}

static void GetActiveModName(char* out, size_t outSize) {
    if (!out || outSize == 0) return;
    out[0] = '\0';
    ActiveModFolderInfo mods[16];
    const int count = CollectActiveModFolders(mods, 16);
    if (count > 0) {
        strncpy_s(out, outSize, mods[0].name, _TRUNCATE);
        return;
    }
    const char* stored = ActiveModDirectory();
    if (stored && stored[0]) {
        strncpy_s(out, outSize, stored, _TRUNCATE);
        NormalizeModName(out);
    }
}

// Merge the two password controls into a naming_window instead of replacing the
// whole temp_frontend.gui. Replacing the file would erase the mod's
// layout/custom controls; inserting only v2dll_passlabel/v2dll_password keeps
// them and puts the field inside the native Host dialog.
static void EnsureTempFrontendPasswordAt(const char* path, LogFn logFunction) {
    if (!path || !path[0] ||
        GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
        return;
    }

    HANDLE input = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (input == INVALID_HANDLE_VALUE) return;
    const DWORD size = GetFileSize(input, nullptr);
    if (size == INVALID_FILE_SIZE || size == 0 || size > 4u * 1024u * 1024u) {
        CloseHandle(input);
        return;
    }
    std::string text(size, '\0');
    DWORD read = 0;
    const BOOL readOk = ReadFile(input, &text[0], size, &read, nullptr);
    CloseHandle(input);
    if (!readOk || read != size) return;
    text.resize(read);
    if (text.find("v2dll_password") != std::string::npos) return;

    const size_t naming = text.find("\"naming_window\"");
    if (naming == std::string::npos) return;
    const size_t hostButton = text.find("\"ok_host_button\"", naming);
    if (hostButton == std::string::npos) return;
    const size_t buttonBlock = text.rfind("guiButtonType", hostButton);
    if (buttonBlock == std::string::npos || buttonBlock < naming) return;

    static const char kControls[] =
        "\r\n"
        "\t\tinstantTextBoxType = {\r\n"
        "\t\t\tname = \"v2dll_passlabel\"\r\n"
        "\t\t\tposition = { x=70 y=136 }\r\n"
        "\t\t\ttextureFile = \"\"\r\n"
        "\t\t\tfont = \"vic_18\"\r\n"
        "\t\t\ttext = \"MS_PASSWORD\"\r\n"
        "\t\t\tmaxWidth = 300\r\n"
        "\t\t\tmaxHeight = 20\r\n"
        "\t\t\tformat = left\r\n"
        "\t\t}\r\n"
        "\r\n"
        "\t\teditBoxType = {\r\n"
        "\t\t\tname = \"v2dll_password\"\r\n"
        "\t\t\tposition = { x=70 y=158 }\r\n"
        "\t\t\ttextureFile = \"gfx\\\\interface\\\\small_tiles_dialog.dds\"\r\n"
        "\t\t\tfont = \"vic_18\"\r\n"
        "\t\t\tborderSize = { x=8 y=4 }\r\n"
        "\t\t\tsize = { x=300 y=32 }\r\n"
        "\t\t\ttext = \"\"\r\n"
        "\t\t\torientation = \"UPPER_LEFT\"\r\n"
        "\t\t}\r\n";
    text.insert(buttonBlock, kControls);

    char backup[MAX_PATH] = {};
    _snprintf_s(backup, sizeof(backup), _TRUNCATE, "%s.v2dll.bak", path);
    CopyFileA(path, backup, FALSE);
    HANDLE output = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output == INVALID_HANDLE_VALUE) {
        if (logFunction) {
            logFunction("temp_frontend.gui: cannot write '%s' (error %lu); the "
                        "password overlay/Windows prompt is used instead",
                        path, static_cast<unsigned long>(GetLastError()));
        }
        return;
    }
    DWORD written = 0;
    const BOOL writeOk = WriteFile(output, text.data(),
                                   static_cast<DWORD>(text.size()), &written,
                                   nullptr);
    CloseHandle(output);
    if (writeOk && written == static_cast<DWORD>(text.size()) && logFunction) {
        logFunction("temp_frontend.gui: password controls merged into '%s' "
                    "(backup '%s')", path, backup);
    }
}

static void EnsureTempFrontendPassword(LogFn logFunction) {
    char gameDirectory[MAX_PATH] = {};
    if (!GetGameDirectory(gameDirectory, sizeof(gameDirectory))) return;
    if (logFunction) {
        logFunction("password-ui-v4: automatic temp_frontend.gui replacement active");
    }
    char basePath[MAX_PATH] = {};
    if (_snprintf_s(basePath, sizeof(basePath), _TRUNCATE,
                    "%s\\interface\\temp_frontend.gui", gameDirectory) < 0) {
        return;
    }
    // Make sure the game copy has the host password controls first; it is the
    // source used to replace a mod copy that lacks them.
    EnsureTempFrontendPasswordAt(basePath, logFunction);
    bool baseExists = false;
    if (!FileContainsText(basePath, "v2dll_password", &baseExists) || !baseExists) {
        return;
    }

    char modRoot[MAX_PATH] = {};
    if (_snprintf_s(modRoot, sizeof(modRoot), _TRUNCATE, "%s\\mod",
                    gameDirectory) < 0) {
        return;
    }
    char pattern[MAX_PATH] = {};
    if (_snprintf_s(pattern, sizeof(pattern), _TRUNCATE, "%s\\*", modRoot) < 0) {
        return;
    }
    WIN32_FIND_DATAA data = {};
    HANDLE find = FindFirstFileA(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (strcmp(data.cFileName, ".") == 0 ||
            strcmp(data.cFileName, "..") == 0) {
            continue;
        }
        char modPath[MAX_PATH] = {};
        if (_snprintf_s(modPath, sizeof(modPath), _TRUNCATE,
                        "%s\\%s\\interface\\temp_frontend.gui",
                        modRoot, data.cFileName) < 0) {
            continue;
        }
        bool modExists = false;
        if (FileContainsText(modPath, "v2dll_password", &modExists) ||
            !modExists) {
            // Missing, or the mod already has its own password controls.
            continue;
        }
        char backup[MAX_PATH] = {};
        _snprintf_s(backup, sizeof(backup), _TRUNCATE, "%s.v2dll.bak", modPath);
        CopyFileA(modPath, backup, FALSE);
        if (!CopyFileA(basePath, modPath, FALSE)) {
            if (logFunction) {
                logFunction("temp_frontend.gui: could not replace mod copy '%s' "
                            "with the game copy '%s' (error %lu)", modPath,
                            basePath, static_cast<unsigned long>(GetLastError()));
            }
            continue;
        }
        if (logFunction) {
            logFunction("temp_frontend.gui: replaced mod copy '%s' with the game "
                        "copy '%s' (backup '%s')", modPath, basePath, backup);
        }
    } while (FindNextFileA(find, &data));
    FindClose(find);
}

static void EnsurePasswordGuiFile(LogFn logFunction) {
    char gameDirectory[MAX_PATH] = {};
    if (!GetGameDirectory(gameDirectory, sizeof(gameDirectory))) return;
    auto ensureAt = [&](const char* interfaceDirectory) {
        if (!interfaceDirectory || !interfaceDirectory[0]) return;
        char path[MAX_PATH] = {};
        if (_snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\password.gui",
                        interfaceDirectory) < 0) {
            return;
        }
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) return;
        if (!EnsureDirectoryExists(interfaceDirectory)) return;
        HANDLE file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                  CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        DWORD written = 0;
        WriteFile(file, kPasswordGui, static_cast<DWORD>(sizeof(kPasswordGui) - 1),
                  &written, nullptr);
        CloseHandle(file);
        if (logFunction) {
            logFunction("password.gui: created '%s' (host password overlay)", path);
        }
    };
    char directory[MAX_PATH] = {};
    if (_snprintf_s(directory, sizeof(directory), _TRUNCATE, "%s\\interface",
                    gameDirectory) >= 0) {
        ensureAt(directory);
    }
    ActiveModFolderInfo mods[16];
    const int modCount = CollectActiveModFolders(mods, 16);
    for (int i = 0; i < modCount; ++i) {
        if (_snprintf_s(directory, sizeof(directory), _TRUNCATE,
                        "%s\\interface", mods[i].folder) >= 0) {
            ensureAt(directory);
        }
    }
    if (modCount == 0) {
        char activeMod[MAX_PATH] = {};
        GetActiveModName(activeMod, sizeof(activeMod));
        if (activeMod[0] &&
            _snprintf_s(directory, sizeof(directory), _TRUNCATE,
                        "%s\\mod\\%s\\interface", gameDirectory, activeMod) >= 0) {
            ensureAt(directory);
        }
    }
}

// Both logs live in <game>\z_CreatineCore\Logs, whatever folder the plugin DLL
// was loaded from. The old per-mod/per-exe locations made a host and a client
// compare files that were not in the same place.
static bool ResolveLogDirectory(char* out, size_t outSize, LogFn logFunction) {
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    char gameDirectory[MAX_PATH] = {};
    char ccoreDirectory[MAX_PATH] = {};
    if (GetGameDirectory(gameDirectory, sizeof(gameDirectory)) &&
        _snprintf_s(ccoreDirectory, sizeof(ccoreDirectory), _TRUNCATE,
                    "%s\\z_CreatineCore", gameDirectory) >= 0) {
        EnsureDirectoryExists(ccoreDirectory);
        if (_snprintf_s(out, outSize, _TRUNCATE, "%s\\Logs", ccoreDirectory) >= 0 &&
            EnsureDirectoryExists(out)) {
            return true;
        }
        if (logFunction) {
            logFunction("Country optimizer: cannot create log folder '%s\\Logs' (error %lu)",
                        ccoreDirectory, static_cast<unsigned long>(GetLastError()));
        }
    }
    // Last resort: a Logs folder next to the DLL, so logging never silently dies.
    char pluginDirectory[MAX_PATH] = {};
    if (GetPluginDirectory(pluginDirectory, sizeof(pluginDirectory)) &&
        _snprintf_s(out, outSize, _TRUNCATE, "%s\\Logs", pluginDirectory) >= 0 &&
        EnsureDirectoryExists(out)) {
        if (logFunction) {
            logFunction("Country optimizer: using fallback log folder '%s'", out);
        }
        return true;
    }
    // Do not disable the whole plugin just because the preferred folder could
    // not be created; the game folder is always writable in practice.
    if (gameDirectory[0] &&
        _snprintf_s(out, outSize, _TRUNCATE, "%s", gameDirectory) >= 0) {
        if (logFunction) {
            logFunction("Country optimizer: using game folder for logs '%s'", out);
        }
        return true;
    }
    return false;
}

static bool GuiFileContainsToken(const char* modFolder, const char* fileName, const char* token) {
    if (!modFolder || !modFolder[0] || !fileName || !fileName[0] || !token || !token[0]) {
        return false;
    }
    char path[MAX_PATH] = {};
    if (_snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\interface\\%s", modFolder, fileName) < 0) {
        return false;
    }
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    const DWORD size = GetFileSize(file, nullptr);
    if (size == INVALID_FILE_SIZE || size == 0 || size > 4u * 1024u * 1024u) {
        CloseHandle(file);
        return false;
    }
    char* buffer = static_cast<char*>(HeapAlloc(GetProcessHeap(), 0, static_cast<SIZE_T>(size) + 1));
    if (!buffer) {
        CloseHandle(file);
        return false;
    }
    DWORD read = 0;
    const BOOL readOk = ReadFile(file, buffer, size, &read, nullptr);
    CloseHandle(file);
    bool found = false;
    if (readOk && read == size) {
        buffer[read] = '\0';
        found = strstr(buffer, token) != nullptr;
    }
    HeapFree(GetProcessHeap(), 0, buffer);
    return found;
}

// The IGoR_puir interface ships a marked country_diplomacy.gui with 16 Great
// Power controls. Other mods and the base game keep the eight-control layout
// and the plugin clamps every window loop to eight there, which is crash-free.
// The marker keeps this opt-in bound to the exact modified interface file.
static void DetectGreatPowerDisplayLimits(const char* modFolder, LogFn logFunction) {
    g_v2dllGreatPowerDiplomacyDisplayLimit = kGreatPowerBaseDisplayLimit;
    g_v2dllGreatPowerProductionDisplayLimit = kGreatPowerBaseDisplayLimit;
    const int modCount = GetActiveModFolderCount();
    const int passes = modCount > 0 ? modCount + 1 : 1;
    for (int pass = 0; pass < passes; ++pass) {
        char folder[MAX_PATH] = {};
        if (pass == 0) {
            if (!modFolder || !modFolder[0]) continue;
            strncpy_s(folder, sizeof(folder), modFolder, _TRUNCATE);
        } else if (!GetActiveModFolderAt(pass - 1, folder, sizeof(folder))) {
            continue;
        }
        const bool markedDiplomacy = GuiFileContainsToken(
            folder, "country_diplomacy.gui", "v2dll_great_powers_16");
        if (markedDiplomacy &&
            GuiFileContainsToken(folder, "country_diplomacy.gui", "sort_by_gp15") &&
            GuiFileContainsToken(folder, "country_diplomacy.gui", "sort_by_gpflag15")) {
            g_v2dllGreatPowerDiplomacyDisplayLimit = kGreatPowerModDisplayLimit;
        }
        const bool markedProduction = GuiFileContainsToken(
            folder, "country_production.gui", "v2dll_great_powers_16");
        if (markedProduction &&
            GuiFileContainsToken(folder, "country_production.gui", "country_gp15") &&
            GuiFileContainsToken(folder, "country_production.gui", "sort_by_gp15") &&
            GuiFileContainsToken(folder, "country_production.gui", "sort_by_gpflag15")) {
            g_v2dllGreatPowerProductionDisplayLimit = kGreatPowerModDisplayLimit;
        }
    }
    if (logFunction) {
        logFunction("Great Power display limit: diplomacy=%u production=%u (base=%u, mod=%u)",
                    static_cast<unsigned>(g_v2dllGreatPowerDiplomacyDisplayLimit),
                    static_cast<unsigned>(g_v2dllGreatPowerProductionDisplayLimit),
                    static_cast<unsigned>(kGreatPowerBaseDisplayLimit),
                    static_cast<unsigned>(kGreatPowerModDisplayLimit));
    }
}

static bool LoadTextOptions(const char* modFolder, LogFn logFunction) {
    // The CreatineCore loader passes the submod directory
    // (z_CreatineCore\dll_Submods) as api->modFolder, not the active game mod.
    // Resolve the real active mod (CSettings, then -mod= on the command line) so
    // the mod's own v2dll_country_daily_optimizer.ini is read.
    (void)modFolder;
    char modIniPath[MAX_PATH] = {};
    char localIniPath[MAX_PATH] = {};
    char iniPath[MAX_PATH] = {};
    char logDirectory[MAX_PATH] = {};
    char logPath[MAX_PATH] = {};
    char hostJoinPath[MAX_PATH] = {};

    char gameDirectory[MAX_PATH] = {};
    char activeModFolder[MAX_PATH] = {};
    char modIniFolder[MAX_PATH] = {};
    if (GetGameDirectory(gameDirectory, sizeof(gameDirectory))) {
        GetActiveModFolder(activeModFolder, sizeof(activeModFolder));
        // Prefer the ini shipped by any active mod (main mod or submod); when no
        // active mod ships one, local_config decides where the fallback lives
        // (next to the plugin DLL for 1, in the primary active mod for 0).
        if (!FindActiveModFolderWithFile("v2dll_country_daily_optimizer.ini",
                                         modIniFolder, sizeof(modIniFolder))) {
            strncpy_s(modIniFolder, sizeof(modIniFolder), activeModFolder, _TRUNCATE);
        }
    }
    char modDefinesFolder[MAX_PATH] = {};
    if (FindActiveModFolderWithFile("common\\defines.lua", modDefinesFolder,
                                    sizeof(modDefinesFolder))) {
        // Found the active mod whose defines.lua the engine loads.
    } else {
        strncpy_s(modDefinesFolder, sizeof(modDefinesFolder), modIniFolder, _TRUNCATE);
    }
    const bool hasModFolder = modIniFolder[0] != '\0';
    if (hasModFolder &&
        _snprintf_s(modIniPath, sizeof(modIniPath), _TRUNCATE,
                    "%s\\v2dll_country_daily_optimizer.ini",
                    modIniFolder) < 0) {
        if (logFunction) logFunction("Country optimizer options unavailable: mod folder path is too long");
        return false;
    }

    const DWORD modIniAttributes = hasModFolder ? GetFileAttributesA(modIniPath)
                                                : INVALID_FILE_ATTRIBUTES;
    const bool hasModIni = hasModFolder && modIniAttributes != INVALID_FILE_ATTRIBUTES &&
                           (modIniAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0;

    char pluginDirectory[MAX_PATH] = {};
    if (!GetPluginDirectory(pluginDirectory, sizeof(pluginDirectory))) {
        pluginDirectory[0] = '\0';
    }
    if (_snprintf_s(localIniPath, sizeof(localIniPath), _TRUNCATE,
                    "%s\\v2dll_country_daily_optimizer.ini",
                    pluginDirectory[0] ? pluginDirectory : ".") < 0) {
        if (logFunction) logFunction("Country optimizer options unavailable: local config path is too long");
        return false;
    }

    // The INI shipped by the active mod always wins. local_config only decides
    // where the fallback INI is used/created when the mod has none:
    //   1 (default) -> next to the plugin DLL (local configuration)
    //   0           -> inside the active mod folder
    // Read it from the mod INI when it exists, otherwise from the local INI, so
    // local_config=0 actually makes the plugin create/use the mod's own INI.
    g_localConfig = hasModIni
        ? GetPrivateProfileIntA("CountryDailyOptimizer", "local_config", 1, modIniPath) == 1
        : GetPrivateProfileIntA("CountryDailyOptimizer", "local_config", 1, localIniPath) == 1;

    const char* selectedIni = nullptr;
    if (hasModIni) {
        selectedIni = modIniPath;
    } else if (g_localConfig || !hasModFolder || !pluginDirectory[0]) {
        selectedIni = localIniPath;
    } else {
        selectedIni = modIniPath;
    }
    if (_snprintf_s(iniPath, sizeof(iniPath), _TRUNCATE, "%s", selectedIni) < 0) {
        if (logFunction) logFunction("Country optimizer options unavailable: config path is too long");
        return false;
    }

    // Direct-host list: same folder as the selected plugin INI.
    g_directIniPath[0] = '\0';
    {
        char iniFolder[MAX_PATH] = {};
        if (strncpy_s(iniFolder, sizeof(iniFolder), iniPath, _TRUNCATE) == 0) {
            char* separator = strrchr(iniFolder, '\\');
            if (!separator) separator = strrchr(iniFolder, '/');
            if (separator) {
                *separator = '\0';
                _snprintf_s(g_directIniPath, sizeof(g_directIniPath), _TRUNCATE,
                            "%s\\v2dll_direct.ini", iniFolder);
            }
        }
    }

    if (!ResolveLogDirectory(logDirectory, sizeof(logDirectory), logFunction) ||
        _snprintf_s(logPath, sizeof(logPath), _TRUNCATE,
                    "%s\\v2dll_country_daily_optimizer.log", logDirectory) < 0 ||
        _snprintf_s(hostJoinPath, sizeof(hostJoinPath), _TRUNCATE,
                    "%s\\hostjoin.log", logDirectory) < 0) {
        if (logFunction) logFunction("Country optimizer options unavailable: cannot resolve the log folder");
        return false;
    }

    ReadTextOptionsFromIni(iniPath, logFunction);
    g_v2dllGreatNationsCountFloor = g_greatNationsCountOverride;
    DetectGreatPowerDisplayLimits(activeModFolder[0] ? activeModFolder : nullptr, logFunction);
    if (logFunction) {
        logFunction("Country optimizer config: mod_ini='%s' exists=%u local_config=%u "
                    "selected='%s' logs='%s'",
                    hasModFolder ? modIniPath : "(no active mod)",
                    hasModIni ? 1u : 0u, g_localConfig ? 1u : 0u, iniPath, logDirectory);
    }
    if (g_disableLogging) {
        logFunction = nullptr;
        g_log = nullptr;
    } else {
        g_skipLogFile = CreateFileA(logPath, FILE_APPEND_DATA,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
        // Dedicated host/join log: same folder as the plugin log, own file, so a
        // host and a client can be compared without the daily simulation noise.
        if (g_hostJoinLogEnabled) {
            g_hostJoinLogFile = CreateFileA(
                hostJoinPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (g_hostJoinLogFile != INVALID_HANDLE_VALUE) {
                static const char banner[] =
                    "\r\n--- hostjoin session: host/join, rehost and lobby decisions ---\r\n";
                DWORD written = 0;
                WriteFile(g_hostJoinLogFile, banner,
                          static_cast<DWORD>(sizeof(banner) - 1), &written, nullptr);
            }
            if (logFunction) logFunction("hostjoin log: %s", hostJoinPath);
        }
    }
    ApplyGreatNationsCountOverride(modDefinesFolder[0] ? modDefinesFolder : nullptr,
                                   g_greatNationsCountOverride, logFunction);
    if (logFunction) {
        logFunction("Country optimizer options: skip_empty_country_daily_update=%u skip_empty_country_prepass=%u cleanup_armies_of_landless_countries=%u render_thread_core=%lu ai_thread_core=%lu prefetch_country_relations=%u optimize_ai_target_lookup=%u great_nations_count_override=%lu keep_puppets_when_great_powers=%u block_puppets_from_great_powers=%u prefetch_pop_reset_chain=%u prefetch_pop_culture=%u prefetch_pop_religion=%u event_scan_interval_days=%lu disable_map_3d_scene_render=%u loading_screen_throttle=%u loading_screen_throttle_ms=%lu fast_file_checksum=%u fast_texture_cache=%u fast_flags_cache=%u fast_file_io=%u fast_startup=%u cancel_wars_with_missing_countries=%u date_trigger=%u fire_on_time=%u guard_missing_modifiers=%u host_only_kick=%u stable_checksum=%u auto_rehost=%u clean_state_on_menu=%u rehost_flush_frames=%lu host_lobby_wait_ms=%lu client_join_delay_ms=%lu auto_rehost_timeout_ms=%lu; config=%s log=%s",
                    static_cast<unsigned>(g_skipEmptyDailyUpdate),
                    static_cast<unsigned>(g_skipEmptyPrePass),
                    static_cast<unsigned>(g_cleanupArmiesOfLandlessCountries),
                    static_cast<unsigned long>(g_renderThreadCore),
                    static_cast<unsigned long>(g_aiThreadCore),
                    static_cast<unsigned>(g_prefetchCountryRelationsFromIni),
                    static_cast<unsigned>(g_optimizeAiTargetLookup),
                    static_cast<unsigned long>(g_greatNationsCountOverride),
                    static_cast<unsigned>(g_keepPuppetsWhenGreatPowers),
                    static_cast<unsigned>(g_blockPuppetsFromGreatPowers),
                    static_cast<unsigned>(g_prefetchPopResetChain),
                    static_cast<unsigned>(g_prefetchPopCulture),
                    static_cast<unsigned>(g_prefetchPopReligion),
                    static_cast<unsigned long>(g_eventScanIntervalDays),
                    static_cast<unsigned>(g_disableMap3DSceneRender),
                    static_cast<unsigned>(g_throttleLoadingScreen),
                    static_cast<unsigned long>(g_loadingScreenThrottleMs),
                    static_cast<unsigned>(g_fastFileChecksum),
                    static_cast<unsigned>(g_fastTextureCache),
                    static_cast<unsigned>(g_fastFlagsCache),
                    static_cast<unsigned>(g_fastFileIo),
                    static_cast<unsigned>(g_fastStartup),
                    static_cast<unsigned>(g_cancelWarsWithMissingCountries),
                    static_cast<unsigned>(g_dateTrigger),
                    static_cast<unsigned>(g_fireOnTime),
                    static_cast<unsigned>(g_guardMissingModifiers),
                    static_cast<unsigned>(g_hostOnlyKick),
                    static_cast<unsigned>(g_stableChecksum),
                    static_cast<unsigned>(g_autoRehost),
                    static_cast<unsigned>(g_cleanStateOnMenu),
                    static_cast<unsigned long>(g_rehostSettleFrames),
                    static_cast<unsigned long>(g_rehostHostLobbyWaitMs),
                    static_cast<unsigned long>(g_rehostClientJoinDelayMs),
                    static_cast<unsigned long>(g_rehostTimeoutMs),
                    iniPath, logPath);
    }
    if (g_skipLogFile != INVALID_HANDLE_VALUE && (g_skipEmptyDailyUpdate || g_skipEmptyPrePass)) {
        WriteSkipLogLine("\r\n--- Country optimizer session: empty-country skipping enabled; simulation behavior may change ---\r\n");
    }
    return true;
}

// FUN_0095EBF0 resets per-pop accumulators inside FUN_004B9C60's linked-pop
// walk. The reset-chain, culture, and religion cache hints are independently
// controlled; none changes game data or traversal order.
void __cdecl PrefetchNextPopResetData(uint32_t pop) {
    if (!pop) return;
    __try {
        uint32_t next = 0;
        memcpy(&next, reinterpret_cast<const void*>(static_cast<uintptr_t>(pop) + 0x27C), 4);
        if (!next) return;
        const char* object = reinterpret_cast<const char*>(static_cast<uintptr_t>(next));
        if (g_prefetchPopResetChain) {
            _mm_prefetch(object, _MM_HINT_T0);
            _mm_prefetch(object + 0x140, _MM_HINT_T0);
            _mm_prefetch(object + 0x1C0, _MM_HINT_T0);
            _mm_prefetch(object + 0x200, _MM_HINT_T0);
        }
        if (g_prefetchPopCulture) {
            uint32_t culture = 0;
            memcpy(&culture, object + 0x6C, 4);
            _mm_prefetch(object + 0x6C, _MM_HINT_T0);
            if (culture) _mm_prefetch(reinterpret_cast<const char*>(static_cast<uintptr_t>(culture)), _MM_HINT_T0);
        }
        if (g_prefetchPopReligion) {
            uint32_t religion = 0;
            memcpy(&religion, object + 0x70, 4);
            _mm_prefetch(object + 0x70, _MM_HINT_T0);
            if (religion) _mm_prefetch(reinterpret_cast<const char*>(static_cast<uintptr_t>(religion)), _MM_HINT_T0);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Continue the native loop if the speculative read faults.
    }
}

// AI_TargetScan repeatedly asks whether each candidate ID appears in the
// owner's +0x4A4 linked list. Snapshot that read-only list once per invocation
// into a 683-bit set; unsafe snapshots fall back to the native search.
int AiTargetMembershipLookup(uint32_t owner, uint32_t targetIndex) {
    AiTargetLookupCache& cache = g_aiTargetLookupCache;
    if (!owner || targetIndex >= kRelationCount || cache.disabled) return -1;
    if (cache.valid && cache.owner == owner) {
        return (cache.ids[targetIndex >> 5] & (1u << (targetIndex & 31))) != 0 ? 1 : 0;
    }

    uint32_t ids[(kRelationCount + 31) / 32] = {};
    __try {
        uint32_t node = 0;
        memcpy(&node, reinterpret_cast<const void*>(static_cast<uintptr_t>(owner) + 0x4A4), 4);
        uint32_t visited = 0;
        while (node) {
            // A corrupt/cyclic list falls back to the original native scan.
            if (visited++ >= 4096) {
                cache.disabled = true;
                return -1;
            }
            uint32_t item = 0, next = 0, id = 0;
            memcpy(&item, reinterpret_cast<const void*>(static_cast<uintptr_t>(node)), 4);
            memcpy(&next, reinterpret_cast<const void*>(static_cast<uintptr_t>(node) + 8), 4);
            if (!item) {
                cache.disabled = true;
                return -1;
            }
            memcpy(&id, reinterpret_cast<const void*>(static_cast<uintptr_t>(item) + 0x0C), 4);
            if (id < kRelationCount) ids[id >> 5] |= 1u << (id & 31);
            node = next;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        cache.disabled = true;
        return -1;
    }

    cache.owner = owner;
    memcpy(cache.ids, ids, sizeof(ids));
    cache.valid = true;
    return (cache.ids[targetIndex >> 5] & (1u << (targetIndex & 31))) != 0 ? 1 : 0;
}

void __fastcall AiTargetScanLookupThunk(void* ai) {
    if (!g_originalAiTargetScan) return;
    g_aiTargetLookupCache.owner = 0;
    g_aiTargetLookupCache.valid = false;
    g_aiTargetLookupCache.disabled = false;
    g_originalAiTargetScan(ai);
}

void PrefetchCountryRelations(uint32_t country) {
    if (!country) return;
    __try {
        const uintptr_t slots = static_cast<uintptr_t>(country) + kRelationArrayOffset;
        for (uint32_t i = 0; i < kRelationCount; ++i) {
            uint32_t relation = 0;
            memcpy(&relation, reinterpret_cast<const void*>(slots + i * sizeof(uint32_t)),
                   sizeof(relation));
            if (!relation) continue;
            const char* object = reinterpret_cast<const char*>(static_cast<uintptr_t>(relation));
            _mm_prefetch(object + 0x20, _MM_HINT_T0); // fields +0x20..+0x50
            _mm_prefetch(object + 0x50, _MM_HINT_T0);
            _mm_prefetch(object + 0x70, _MM_HINT_T0); // Country_Recalculate
            _mm_prefetch(object + 0xA8, _MM_HINT_T0); // CountryRelation_DailyPurge
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // A failed speculative read must never prevent the native function.
    }
}

// Country_PrePass reads relation fields +0x2C and +0x30. Avoid warming the
// other relation lines used by Country_Recalculate and DailyPurge here; those
// routines run under the separate Country_DailyUpdate hook below.
void PrefetchCountryPrePassRelations(uint32_t country) {
    if (!country) return;
    __try {
        const uintptr_t slots = static_cast<uintptr_t>(country) + kRelationArrayOffset;
        for (uint32_t i = 0; i < kRelationCount; ++i) {
            uint32_t relation = 0;
            memcpy(&relation, reinterpret_cast<const void*>(slots + i * sizeof(uint32_t)),
                   sizeof(relation));
            if (!relation) continue;
            const char* object = reinterpret_cast<const char*>(static_cast<uintptr_t>(relation));
            _mm_prefetch(object + 0x2C, _MM_HINT_T0);
            _mm_prefetch(object + 0x30, _MM_HINT_T0);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Keep the native calculation authoritative if speculative reads fail.
    }
}

void PrefetchMarketCapacityRelations(uint32_t country) {
    if (!country || !g_worldGlobal) return;
    __try {
        uint32_t world = 0;
        memcpy(&world, reinterpret_cast<const void*>(g_worldGlobal), sizeof(world));
        if (!world) return;

        uint32_t begin = 0, end = 0;
        memcpy(&begin, reinterpret_cast<const void*>(static_cast<uintptr_t>(world) + 0x0ADC), sizeof(begin));
        memcpy(&end, reinterpret_cast<const void*>(static_cast<uintptr_t>(world) + 0x0AE0), sizeof(end));
        if (end < begin || ((end - begin) & 3u)) return;
        const uint32_t count = (end - begin) / sizeof(uint32_t);
        if (count > kRelationCount) return;

        const uintptr_t relations = static_cast<uintptr_t>(country) + kRelationArrayOffset;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t other = 0, tag = 0, relation = 0;
            memcpy(&other, reinterpret_cast<const void*>(static_cast<uintptr_t>(begin) + i * 4), 4);
            if (!other) continue;
            memcpy(&tag, reinterpret_cast<const void*>(static_cast<uintptr_t>(other) + 0x20), 4);
            if (tag >= kRelationCount) continue;
            memcpy(&relation, reinterpret_cast<const void*>(relations + tag * 4), 4);
            if (relation) {
                _mm_prefetch(reinterpret_cast<const char*>(static_cast<uintptr_t>(relation) + 0x34),
                             _MM_HINT_T0);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // The market's native calculation still runs if the speculative walk fails.
    }
}

// FUN_0052FCD0 reads otherCountry+0x1580[selfIndex] while walking the living
// country vector. Prime those exact 8-byte entries without copying their values.
void PrefetchCountryPairEntries(uint32_t country) {
    if (!country || !g_worldGlobal) return;
    __try {
        uint32_t selfIndex = 0, world = 0;
        memcpy(&selfIndex, reinterpret_cast<const void*>(static_cast<uintptr_t>(country) + 0x20), 4);
        if (selfIndex >= kRelationCount) return;
        memcpy(&world, reinterpret_cast<const void*>(g_worldGlobal), 4);
        if (!world) return;

        uint32_t begin = 0, end = 0;
        memcpy(&begin, reinterpret_cast<const void*>(static_cast<uintptr_t>(world) + 0x0ADC), 4);
        memcpy(&end, reinterpret_cast<const void*>(static_cast<uintptr_t>(world) + 0x0AE0), 4);
        if (end < begin || ((end - begin) & 3u)) return;
        const uint32_t count = (end - begin) / sizeof(uint32_t);
        if (count > kRelationCount) return;

        for (uint32_t i = 0; i < count; ++i) {
            uint32_t other = 0, pairArray = 0;
            memcpy(&other, reinterpret_cast<const void*>(static_cast<uintptr_t>(begin) + i * 4), 4);
            if (!other) continue;
            uint32_t otherIndex = 0;
            memcpy(&otherIndex, reinterpret_cast<const void*>(static_cast<uintptr_t>(other) + 0x20), 4);
            if (otherIndex == selfIndex) continue;
            memcpy(&pairArray, reinterpret_cast<const void*>(static_cast<uintptr_t>(other) + 0x1580), 4);
            if (pairArray) {
                const uintptr_t entry = static_cast<uintptr_t>(pairArray) +
                                        static_cast<uintptr_t>(selfIndex) * 8;
                _mm_prefetch(reinterpret_cast<const char*>(entry), _MM_HINT_T0);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Do not let a speculative prefetch walk block the native calculation.
    }
}

void __stdcall CountryPrePassPrefetchThunk(uint32_t country) {
    if (g_skipEmptyPrePass && IsLandlessNonRebelCountry(country)) {
        LogSkippedCountry("Country_PrePass", country, &g_skippedPrePassCount);
        return;
    }
    if (g_prefetchEnabled && ShouldPrefetchCountry(country)) PrefetchCountryPrePassRelations(country);
    g_originalPrePass(country);
}

void __stdcall MarketCapacityPrefetchThunk(uint32_t country, uint32_t output) {
    if (g_prefetchEnabled) PrefetchMarketCapacityRelations(country);
    g_originalMarketCapacity(country, output);
}

void __stdcall CountryPairPrefetchThunk(uint32_t country, uint32_t reset) {
    if (g_prefetchEnabled) PrefetchCountryPairEntries(country);
    g_originalCountryPairUpdate(country, reset);
}

uint64_t ToMicroseconds(uint64_t ticks) {
    return static_cast<uint64_t>(
        (static_cast<double>(ticks) * 1000000.0) /
        static_cast<double>(g_frequency.QuadPart));
}

void __stdcall CountryDailyUpdateProfileThunk(uint32_t country, uint32_t context) {
    if (g_skipEmptyDailyUpdate && IsLandlessNonRebelCountry(country)) {
        LogSkippedCountry("Country_DailyUpdate", country, &g_skippedDailyCount);
        return;
    }
    if (!g_profileEnabled) {
        if (g_prefetchEnabled && ShouldPrefetchCountry(country)) PrefetchCountryRelations(country);
        g_original(country, context);
        return;
    }

    LARGE_INTEGER before = {};
    LARGE_INTEGER after = {};

    DWORD savedError = GetLastError();
    const BOOL haveStart = QueryPerformanceCounter(&before);
    SetLastError(savedError);

    if (g_prefetchEnabled && ShouldPrefetchCountry(country)) PrefetchCountryRelations(country);
    g_original(country, context);

    // Preserve the game's last-error value around profiler-only Win32 calls.
    savedError = GetLastError();
    const BOOL haveEnd = QueryPerformanceCounter(&after);
    SetLastError(savedError);

    if (!haveStart || !haveEnd || after.QuadPart < before.QuadPart) return;

    const uint64_t elapsed = static_cast<uint64_t>(after.QuadPart - before.QuadPart);
    uint64_t reportTotal = 0;
    uint64_t reportMin = 0;
    uint64_t reportMax = 0;
    uint64_t reportWindow = 0;
    bool report = false;

    AcquireSRWLockExclusive(&g_statsLock);
    ++g_samples;
    g_totalTicks += elapsed;
    if (elapsed < g_minTicks) g_minTicks = elapsed;
    if (elapsed > g_maxTicks) g_maxTicks = elapsed;
    if (g_samples >= kWindowSamples) {
        report = true;
        reportTotal = g_totalTicks;
        reportMin = g_minTicks;
        reportMax = g_maxTicks;
        reportWindow = ++g_windowNumber;
        g_samples = 0;
        g_totalTicks = 0;
        g_minTicks = UINT64_MAX;
        g_maxTicks = 0;
    }
    ReleaseSRWLockExclusive(&g_statsLock);

    if (report && g_log) {
        const DWORD errorBeforeLog = GetLastError();
        g_log("Country_DailyUpdate%s window=%llu samples=%u avg_us=%llu min_us=%llu max_us=%llu",
              g_prefetchEnabled ? "+relation-prefetch" : " profile",
              static_cast<unsigned long long>(reportWindow),
              static_cast<unsigned>(kWindowSamples),
              static_cast<unsigned long long>(ToMicroseconds(reportTotal) / kWindowSamples),
              static_cast<unsigned long long>(ToMicroseconds(reportMin)),
              static_cast<unsigned long long>(ToMicroseconds(reportMax)));
        SetLastError(errorBeforeLog);
    }
}

bool PatchCall(uintptr_t imageBase, uint32_t callRva, uint32_t expectedTargetRva,
               const unsigned char expected[5], uintptr_t replacement, uintptr_t* original) {
    if (!imageBase || !replacement || !original) return false;
    auto* call = reinterpret_cast<unsigned char*>(imageBase + callRva);
    if (memcmp(call, expected, 5) != 0) return false;

    int32_t displacement = 0;
    memcpy(&displacement, call + 1, sizeof(displacement));
    const int64_t resolvedRva = static_cast<int64_t>(callRva) + 5 + displacement;
    if (resolvedRva != expectedTargetRva) return false;

    const int64_t newDisplacement64 = static_cast<int64_t>(replacement) -
                                      static_cast<int64_t>(reinterpret_cast<uintptr_t>(call + 5));
    if (newDisplacement64 < INT32_MIN || newDisplacement64 > INT32_MAX) return false;
    const int32_t newDisplacement = static_cast<int32_t>(newDisplacement64);

    DWORD oldProtection = 0;
    if (!VirtualProtect(call + 1, sizeof(newDisplacement), PAGE_EXECUTE_READWRITE, &oldProtection)) {
        return false;
    }
    if (memcmp(call, expected, 5) != 0) {
        DWORD ignored = 0;
        VirtualProtect(call + 1, sizeof(newDisplacement), oldProtection, &ignored);
        return false;
    }

    memcpy(call + 1, &newDisplacement, sizeof(newDisplacement));
    DWORD ignored = 0;
    const BOOL protectionRestored = VirtualProtect(call + 1, sizeof(newDisplacement),
                                                   oldProtection, &ignored);
    const BOOL cacheFlushed = FlushInstructionCache(GetCurrentProcess(), call, 5);
    *original = imageBase + expectedTargetRva;
    if (g_log && (!protectionRestored || !cacheFlushed)) {
        g_log("CALL hook RVA 0x%06X installed with protection_restored=%u cache_flushed=%u",
              callRva, static_cast<unsigned>(protectionRestored),
              static_cast<unsigned>(cacheFlushed));
    }
    return true;
}

// ---------------------------------------------------------------
// puppet / vassal diplomacy (independent [Puppets] switches)
// ---------------------------------------------------------------
// Guarded byte patch: replaces `size` bytes at `rva` only when they still
// match `expected`, so a different game build leaves the native code intact.
bool PatchBytes(uintptr_t imageBase, uint32_t rva, const unsigned char* expected,
                const unsigned char* replacement, size_t size, const char* tag) {
    if (!imageBase || !expected || !replacement || size == 0) return false;
    auto* site = reinterpret_cast<unsigned char*>(imageBase + rva);
    if (memcmp(site, expected, size) != 0) {
        if (g_log) g_log("%s: guarded bytes differ at RVA 0x%06X; native behavior retained", tag, rva);
        return false;
    }
    DWORD oldProtection = 0;
    if (!VirtualProtect(site, size, PAGE_EXECUTE_READWRITE, &oldProtection)) return false;
    if (memcmp(site, expected, size) != 0) {
        DWORD ignored = 0;
        VirtualProtect(site, size, oldProtection, &ignored);
        return false;
    }
    memcpy(site, replacement, size);
    DWORD ignored = 0;
    const BOOL restored = VirtualProtect(site, size, oldProtection, &ignored);
    const BOOL flushed = FlushInstructionCache(GetCurrentProcess(), site, size);
    if (g_log && (!restored || !flushed)) {
        g_log("%s: patch at RVA 0x%06X installed with protection_restored=%u cache_flushed=%u",
              tag, rva, static_cast<unsigned>(restored), static_cast<unsigned>(flushed));
    }
    return true;
}

// Replaces one dword of a vtable when it still points at `expectedRva`.
bool PatchVtableDword(uintptr_t imageBase, uint32_t slotRva, uint32_t expectedRva,
                      uint32_t replacementRva, const char* tag) {
    if (!imageBase) return false;
    auto* slot = reinterpret_cast<uint32_t*>(imageBase + slotRva);
    const uint32_t expected = static_cast<uint32_t>(imageBase + expectedRva);
    if (*slot != expected) {
        if (g_log) g_log("%s: vtable slot 0x%06X holds 0x%08X, expected 0x%08X; native behavior retained",
                         tag, slotRva, *slot, expected);
        return false;
    }
    DWORD oldProtection = 0;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_EXECUTE_READWRITE, &oldProtection)) return false;
    if (*slot != expected) {
        DWORD ignored = 0;
        VirtualProtect(slot, sizeof(*slot), oldProtection, &ignored);
        return false;
    }
    *slot = static_cast<uint32_t>(imageBase + replacementRva);
    DWORD ignored = 0;
    const BOOL restored = VirtualProtect(slot, sizeof(*slot), oldProtection, &ignored);
    const BOOL flushed = FlushInstructionCache(GetCurrentProcess(), slot, sizeof(*slot));
    if (g_log && (!restored || !flushed)) {
        g_log("%s: vtable patch at RVA 0x%06X installed with protection_restored=%u cache_flushed=%u",
              tag, slotRva, static_cast<unsigned>(restored), static_cast<unsigned>(flushed));
    }
    return true;
}

// Replaces one dword of a vtable with a pointer that lives outside the game
// image (our DLL thunk). PatchVtableDword only accepts image-relative targets.
bool PatchVtableAbsolute(uintptr_t imageBase, uint32_t slotRva, uintptr_t expectedVa,
                         uintptr_t replacementVa, const char* tag) {
    if (!imageBase || !replacementVa) return false;
    auto* slot = reinterpret_cast<uint32_t*>(imageBase + slotRva);
    const uint32_t expected = static_cast<uint32_t>(expectedVa);
    if (*slot != expected) {
        if (g_log) g_log("%s: vtable slot 0x%06X holds 0x%08X, expected 0x%08X; native behavior retained",
                         tag, slotRva, *slot, expected);
        return false;
    }
    DWORD oldProtection = 0;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_EXECUTE_READWRITE, &oldProtection)) return false;
    if (*slot != expected) {
        DWORD ignored = 0;
        VirtualProtect(slot, sizeof(*slot), oldProtection, &ignored);
        return false;
    }
    *slot = static_cast<uint32_t>(replacementVa);
    DWORD ignored = 0;
    const BOOL restored = VirtualProtect(slot, sizeof(*slot), oldProtection, &ignored);
    const BOOL flushed = FlushInstructionCache(GetCurrentProcess(), slot, sizeof(*slot));
    if (g_log && (!restored || !flushed)) {
        g_log("%s: vtable patch at RVA 0x%06X installed with protection_restored=%u cache_flushed=%u",
              tag, slotRva, static_cast<unsigned>(restored), static_cast<unsigned>(flushed));
    }
    return true;
}

// ALLOW_JUSTIFY_PUPPETS: CMakeCBAction_CanPerform (0x00927130) returns false for
// a vassal (+0xCF5) or a substate (+0xCF4) recipient through two short jumps.
// The same function also rejects a recipient that belongs to the actor's sphere.
// That check runs before the vassal test, so a puppet in the actor's own sphere
// would still be rejected. The thunk below keeps the sphere rejection for
// ordinary countries and lets a vassal/substate through. It hooks the start of
// the sphere check (0x00927163), not the shared reject label at 0x00927180,
// because that label is also reached from later checks with different registers.
bool InstallAllowJustifyPuppets(uintptr_t imageBase) {
    static const unsigned char nop2[2] = {0x90, 0x90};
    static const unsigned char vassalJump[2] = {0x75, 0xDC};   // 0x009271A2
    static const unsigned char substateJump[2] = {0x75, 0xD3}; // 0x009271AB
    const bool vassal = PatchBytes(imageBase, kJustifyPuppetVassalJumpRva,
                                   vassalJump, nop2, sizeof(nop2), "allow_justify_puppets");
    const bool substate = PatchBytes(imageBase, kJustifyPuppetSubstateJumpRva,
                                     substateJump, nop2, sizeof(nop2), "allow_justify_puppets");
    if (!vassal || !substate) {
        // The sphere bypass only makes sense together with the two subject
        // jumps: without them the allow path still returns false at 0x009271A2
        // or 0x009271AB. Keep the whole key atomic.
        return false;
    }

    // 3B C2          cmp eax,edx
    // 74 24          je  0x0092718B   (empty sphere: allow)
    // 8B 7E 14       mov edi,[esi+0x14]
    static const unsigned char sphereCheck[5] = {0x3B, 0xC2, 0x74, 0x24, 0x8B};
    unsigned char sphereJump[5] = {0xE9, 0x00, 0x00, 0x00, 0x00};
    const int64_t sphereDelta64 =
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(&v2dll_JustifyPuppetSphereThunk)) -
        static_cast<int64_t>(imageBase + kJustifyPuppetSphereCheckRva + sizeof(sphereJump));
    if (sphereDelta64 < INT32_MIN || sphereDelta64 > INT32_MAX) {
        if (g_log) g_log("allow_justify_puppets: sphere bypass not installed (jump out of range); a subject inside the actor's sphere stays native");
        return true;
    }
    const int32_t sphereDelta = static_cast<int32_t>(sphereDelta64);
    memcpy(sphereJump + 1, &sphereDelta, sizeof(sphereDelta));
    g_v2dllJustifyPuppetAllowAsm = imageBase + kJustifyPuppetSphereAllowRva;
    g_v2dllJustifyPuppetLoopAsm = imageBase + kJustifyPuppetSphereLoopRva;
    if (!PatchBytes(imageBase, kJustifyPuppetSphereCheckRva, sphereCheck,
                    sphereJump, sizeof(sphereJump), "allow_justify_puppets")) {
        if (g_log) g_log("allow_justify_puppets: sphere bypass not installed; a subject inside the actor's sphere stays native");
    }
    // The two NOPs are the core of the key; the sphere bypass is an extra for
    // subjects that also belong to the actor's sphere.
    return true;
}

// ALLOW_PUPPET_JUSTIFY: a vassal/substate actor may justify a CB against anyone.
bool InstallAllowPuppetJustify(uintptr_t imageBase) {
    return PatchVtableDword(imageBase, kPuppetVtMakeCbRva + 0x74,
                            kPuppetPredicateTrueRva, kPuppetPredicateFalseRva,
                            "allow_puppet_justify");
}

// ALLOW_PUPPET_ADD_WARGOAL: a vassal/substate may add a war goal against anyone.
bool InstallAllowPuppetAddWargoal(uintptr_t imageBase) {
    return PatchVtableDword(imageBase, kPuppetVtAddWarGoalRva + 0x74,
                            kPuppetPredicateTrueRva, kPuppetPredicateFalseRva,
                            "allow_puppet_add_wargoal");
}

// ALLOW_PUPPET_DECLARE: a vassal/substate may declare war on anyone.
bool InstallAllowPuppetDeclare(uintptr_t imageBase) {
    return PatchVtableDword(imageBase, kPuppetVtDeclareWarRva + 0x74,
                            kPuppetPredicateTrueRva, kPuppetPredicateFalseRva,
                            "allow_puppet_declare");
}

// ALLOW_DECLARE_PUPPETS: war can be declared on a vassal/substate.
bool InstallAllowDeclarePuppets(uintptr_t imageBase) {
    static const unsigned char nop2[2] = {0x90, 0x90};
    static const unsigned char jneTarget[2] = {0x75, 0x7D}; // 0x0093AB18 -> return false
    static const unsigned char jeReason[2] = {0x74, 0x77};  // skip when the target is not a subject
    static const unsigned char jmpReason[2] = {0xEB, 0x77}; // always skip the subject reason
    const bool slot = PatchVtableDword(imageBase, kPuppetVtDeclareWarRva + 0x78,
                                       kPuppetPredicateTrueRva, kPuppetPredicateFalseRva,
                                       "allow_declare_puppets");
    const bool can = PatchBytes(imageBase, kWarCanDeclarePuppetExitRva,
                                jneTarget, nop2, sizeof(nop2), "allow_declare_puppets");
    const bool substateReason = PatchBytes(imageBase, kWarReasonSubstateRva,
                                           jeReason, jmpReason, sizeof(jmpReason), "allow_declare_puppets");
    const bool vassalReason = PatchBytes(imageBase, kWarReasonVassalRva,
                                         jeReason, jmpReason, sizeof(jmpReason), "allow_declare_puppets");
    return slot && can && substateReason && vassalReason;
}

// ALLOW_PEACE_WITH_PUPPETS: peace can be offered to a vassal/substate recipient.
// Slot 30 (+0x78) of CPeaceAction's vtable is the "a vassal/substate recipient
// may only be acted on by its overlord" rule in DiplomaticAction_CanPerform.
bool InstallAllowPeaceWithPuppets(uintptr_t imageBase) {
    return PatchVtableDword(imageBase, kPuppetVtPeaceRva + 0x78,
                            kPuppetPredicateTrueRva, kPuppetPredicateFalseRva,
                            "allow_peace_with_puppets");
}

// ALLOW_PUPPET_PEACE: a vassal/substate can offer peace to any country.
// Slot 29 (+0x74) of CPeaceAction's vtable is the matching actor rule.
bool InstallAllowPuppetPeace(uintptr_t imageBase) {
    return PatchVtableDword(imageBase, kPuppetVtPeaceRva + 0x74,
                            kPuppetPredicateTrueRva, kPuppetPredicateFalseRva,
                            "allow_puppet_peace");
}

// ALLOW_PUPPET_OCCUPATIONS: when a vassal/substate wins a siege, FUN_004B50A0
// climbs to its overlord and hands the occupied province to the overlord. The
// first test in that function only distinguishes subjects from ordinary
// countries, so jumping straight to the non-subject continuation keeps the
// province with the country that actually occupies it. Ordinary countries
// already take that continuation, so their behavior does not change.
bool InstallAllowPuppetOccupations(uintptr_t imageBase) {
    static const unsigned char expected[7] = {0x80, 0xB8, 0xF5, 0x0C, 0x00, 0x00, 0x00};
    unsigned char replacement[7] = {0xE9, 0x00, 0x00, 0x00, 0x00, 0x90, 0x90};
    const int64_t delta64 =
        static_cast<int64_t>(kPuppetOccupationResumeRva) -
        static_cast<int64_t>(kPuppetOccupationSiteRva + 5);
    if constexpr (delta64 < INT32_MIN || delta64 > INT32_MAX) return false;
    const int32_t delta = static_cast<int32_t>(delta64);
    memcpy(replacement + 1, &delta, sizeof(delta));
    return PatchBytes(imageBase, kPuppetOccupationSiteRva, expected,
                      replacement, sizeof(replacement), "allow_puppet_occupations");
}

// ALLOW_PUPPET_AI_DIPLOMACY: the AI uses the same native rules as a human, so a
// subject AI is normally steered away from non-overlord targets in two places.
// AI_ScoreDiplomaticTargets (0x0085E0E0) ascends from a subject target to its
// overlord; skipping the ascent lets a subject AI consider the real target.
// AI_GetOpinionScore (0x0083EC10) cuts a subject's opinion of a non-overlord to
// -1000; forcing the normal continuation removes that cut. Both sites are only
// reached when the actor or the target is a subject, so other countries are
// untouched.
bool InstallAllowPuppetAiDiplomacy(uintptr_t imageBase) {
    static const unsigned char nop2[2] = {0x90, 0x90};
    static const unsigned char targetJump[2] = {0x75, 0x11};                    // 0x0085E22D
    static const unsigned char targetExit[6] = {0x0F, 0x84, 0xAC, 0x00, 0x00, 0x00}; // 0x0085E236
    static const unsigned char opinionExit[6] = {0x0F, 0x84, 0x3A, 0x02, 0x00, 0x00}; // 0x0083EF06

    // Vassal target: fall through to the forced exit instead of ascending.
    const bool targetSubject = PatchBytes(imageBase, kPuppetAiTargetJumpRva,
                                          targetJump, nop2, sizeof(nop2),
                                          "allow_puppet_ai_diplomacy");

    // Subject target (vassal or substate): always take the normal branch.
    unsigned char targetJmp[6] = {0xE9, 0x00, 0x00, 0x00, 0x00, 0x90};
    const int64_t targetDelta64 =
        static_cast<int64_t>(kPuppetAiTargetNormalRva) -
        static_cast<int64_t>(kPuppetAiTargetExitRva + 5);
    if constexpr (targetDelta64 < INT32_MIN || targetDelta64 > INT32_MAX) return false;
    const int32_t targetDelta = static_cast<int32_t>(targetDelta64);
    memcpy(targetJmp + 1, &targetDelta, sizeof(targetDelta));
    const bool targetNormal = PatchBytes(imageBase, kPuppetAiTargetExitRva,
                                         targetExit, targetJmp, sizeof(targetJmp),
                                         "allow_puppet_ai_diplomacy");

    // Subject actor: skip the -1000 cut against a non-overlord.
    unsigned char opinionJmp[6] = {0xE9, 0x00, 0x00, 0x00, 0x00, 0x90};
    const int64_t opinionDelta64 =
        static_cast<int64_t>(kPuppetAiOpinionNormalRva) -
        static_cast<int64_t>(kPuppetAiOpinionExitRva + 5);
    if constexpr (opinionDelta64 < INT32_MIN || opinionDelta64 > INT32_MAX) return false;
    const int32_t opinionDelta = static_cast<int32_t>(opinionDelta64);
    memcpy(opinionJmp + 1, &opinionDelta, sizeof(opinionDelta));
    const bool opinion = PatchBytes(imageBase, kPuppetAiOpinionExitRva,
                                    opinionExit, opinionJmp, sizeof(opinionJmp),
                                    "allow_puppet_ai_diplomacy");

    return targetSubject && targetNormal && opinion;
}

// NO_PUPPET_WAR_AUTOCANCEL: the daily tick (FUN_006840F0) calls War_RemoveDefender
// for the first defender and the first attacker when it is a vassal/substate.
// The original is stdcall with four dwords (RET 0x10); this stub only returns.
__declspec(naked) void PuppetKeepWarLeader() {
    __asm ret 0x10
}

bool InstallNoPuppetWarAutocancel(uintptr_t imageBase) {
    static const unsigned char firstCall[5] = {0xE8, 0xC5, 0x1E, 0x2B, 0x00};  // 0x002841A6
    static const unsigned char secondCall[5] = {0xE8, 0x8C, 0x1E, 0x2B, 0x00}; // 0x002841DF
    uintptr_t originalFirst = 0;
    uintptr_t originalSecond = 0;
    const bool first = PatchCall(imageBase, kPuppetWarTickRemoveDefender1Rva, kWarRemoveDefenderRva,
                                 firstCall, reinterpret_cast<uintptr_t>(&PuppetKeepWarLeader),
                                 &originalFirst);
    const bool second = PatchCall(imageBase, kPuppetWarTickRemoveDefender2Rva, kWarRemoveDefenderRva,
                                  secondCall, reinterpret_cast<uintptr_t>(&PuppetKeepWarLeader),
                                  &originalSecond);
    return first && second;
}

bool InstallPuppets(uintptr_t imageBase) {
    bool installed = false;
    if (g_allowJustifyPuppets) {
        if (InstallAllowJustifyPuppets(imageBase)) {
            installed = true;
            if (g_log) g_log("allow_justify_puppets: active (a CB can be justified against a vassal/substate)");
        } else if (g_log) {
            g_log("allow_justify_puppets: rejected by guarded-byte check; native behavior retained");
        }
    }
    if (g_allowPuppetJustify) {
        if (InstallAllowPuppetJustify(imageBase)) {
            installed = true;
            if (g_log) g_log("allow_puppet_justify: active (a vassal/substate can justify a CB against any country)");
        } else if (g_log) {
            g_log("allow_puppet_justify: rejected by guarded-vtable check; native behavior retained");
        }
    }
    if (g_allowPuppetAddWargoal) {
        if (InstallAllowPuppetAddWargoal(imageBase)) {
            installed = true;
            if (g_log) g_log("allow_puppet_add_wargoal: active (a vassal/substate can add a war goal against any country)");
        } else if (g_log) {
            g_log("allow_puppet_add_wargoal: rejected by guarded-vtable check; native behavior retained");
        }
    }
    if (g_allowPuppetDeclare) {
        if (InstallAllowPuppetDeclare(imageBase)) {
            installed = true;
            if (g_log) g_log("allow_puppet_declare: active (a vassal/substate can declare war on any country)");
        } else if (g_log) {
            g_log("allow_puppet_declare: rejected by guarded-vtable check; native behavior retained");
        }
    }
    if (g_allowDeclarePuppets) {
        if (InstallAllowDeclarePuppets(imageBase)) {
            installed = true;
            if (g_log) g_log("allow_declare_puppets: active (war can be declared on a vassal/substate)");
        } else if (g_log) {
            g_log("allow_declare_puppets: rejected by guarded-byte/vtable check; native behavior retained");
        }
    }
    if (g_noPuppetWarAutocancel) {
        if (InstallNoPuppetWarAutocancel(imageBase)) {
            installed = true;
            if (g_log) g_log("no_puppet_war_autocancel: active (the daily tick keeps a vassal/substate war leader)");
        } else if (g_log) {
            g_log("no_puppet_war_autocancel: rejected by guarded CALL check; native behavior retained");
        }
    }
    if (g_allowPeaceWithPuppets) {
        if (InstallAllowPeaceWithPuppets(imageBase)) {
            installed = true;
            if (g_log) g_log("allow_peace_with_puppets: active (peace can be negotiated with a vassal/substate)");
        } else if (g_log) {
            g_log("allow_peace_with_puppets: rejected by guarded-vtable check; native behavior retained");
        }
    }
    if (g_allowPuppetPeace) {
        if (InstallAllowPuppetPeace(imageBase)) {
            installed = true;
            if (g_log) g_log("allow_puppet_peace: active (a vassal/substate can negotiate peace with any country)");
        } else if (g_log) {
            g_log("allow_puppet_peace: rejected by guarded-vtable check; native behavior retained");
        }
    }
    if (g_allowPuppetOccupations) {
        if (InstallAllowPuppetOccupations(imageBase)) {
            installed = true;
            if (g_log) g_log("allow_puppet_occupations: active (a vassal/substate keeps the provinces it occupies)");
        } else if (g_log) {
            g_log("allow_puppet_occupations: rejected by guarded-byte check; native behavior retained");
        }
    }
    if (g_allowPuppetAiDiplomacy) {
        if (InstallAllowPuppetAiDiplomacy(imageBase)) {
            installed = true;
            if (g_log) g_log("allow_puppet_ai_diplomacy: active (a subject AI can pick non-overlord CB/war targets)");
        } else if (g_log) {
            g_log("allow_puppet_ai_diplomacy: rejected by guarded-byte check; native behavior retained");
        }
    }
    return installed;
}

bool InstallKeepPuppetsWhenGreatPowers(uintptr_t imageBase) {
    // FUN_0053D680 sets the GP flag, then at VA 0x0053D6A6 reads country+0xCFC
    // (its overlord). A nonzero value enters the native satellite-removal path.
    static const unsigned char expected[6] = {0x8B,0x83,0xFC,0x0C,0x00,0x00};
    if (!imageBase) return false;
    auto* site = reinterpret_cast<unsigned char*>(imageBase + kGreatPowerPuppetCheckRva);
    if (memcmp(site, expected, sizeof(expected)) != 0) return false;
    const int64_t displacement64 = static_cast<int64_t>(reinterpret_cast<uintptr_t>(&v2dll_KeepPuppetRelationThunk)) -
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(site + 5));
    if (displacement64 < INT32_MIN || displacement64 > INT32_MAX) return false;
    const int32_t displacement = static_cast<int32_t>(displacement64);
    DWORD oldProtection = 0;
    if (!VirtualProtect(site, sizeof(expected), PAGE_EXECUTE_READWRITE, &oldProtection)) return false;
    if (memcmp(site, expected, sizeof(expected)) != 0) {
        DWORD ignored = 0;
        VirtualProtect(site, sizeof(expected), oldProtection, &ignored);
        return false;
    }
    g_v2dllKeepPuppetsResumeAsm = reinterpret_cast<uintptr_t>(site + sizeof(expected));
    InterlockedExchange(&g_v2dllKeepPuppetsWhenGreatPowerAsm, 1);
    site[0] = 0xE9;
    memcpy(site + 1, &displacement, sizeof(displacement));
    site[5] = 0x90;
    DWORD ignored = 0;
    const BOOL restored = VirtualProtect(site, sizeof(expected), oldProtection, &ignored);
    const BOOL flushed = FlushInstructionCache(GetCurrentProcess(), site, sizeof(expected));
    if (g_log && (!restored || !flushed))
        g_log("Puppet/Great Power hook installed; protection_restored=%u cache_flushed=%u",
              static_cast<unsigned>(restored), static_cast<unsigned>(flushed));
    return true;
}

bool InstallBlockPuppetsFromGreatPowers(uintptr_t imageBase) {
    // Three native sites compare country+0xE4C (province/state count) with 1
    // before a country can be promoted to Great Power. Replace each CMP with a
    // CALL to a thunk that also requires country+0xCFC (overlord) to be zero,
    // so a subject is treated exactly like a one-province country. The load-time
    // promotion path is intentionally not patched: the next economic-list
    // rebuild demotes a subject already marked as Great Power, which is how the
    // native one-province rule handles a save that already contains such a GP.
    static const unsigned char mainExpected[6] = {0x39,0x8F,0x4C,0x0E,0x00,0x00};
    static const unsigned char candidateExpected[6] = {0x39,0xBE,0x4C,0x0E,0x00,0x00};
    static const unsigned char vacancyExpected[7] = {0x83,0xB8,0x4C,0x0E,0x00,0x00,0x01};
    struct PatchSite {
        uint32_t rva;
        const unsigned char* expected;
        size_t size;
        uintptr_t thunk;
        int32_t displacement;
    };
    PatchSite sites[3] = {
        {kGreatPowerMainEligibilityRva, mainExpected, sizeof(mainExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerMainEligibilityThunk), 0},
        {kGreatPowerCandidateEligibilityRva, candidateExpected, sizeof(candidateExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerCandidateEligibilityThunk), 0},
        {kGreatPowerVacancyEligibilityRva, vacancyExpected, sizeof(vacancyExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerVacancyEligibilityThunk), 0},
    };
    if (!imageBase) return false;

    for (size_t i = 0; i < 3; ++i) {
        auto* site = reinterpret_cast<unsigned char*>(imageBase + sites[i].rva);
        if (memcmp(site, sites[i].expected, sites[i].size) != 0) return false;
        const int64_t displacement64 = static_cast<int64_t>(sites[i].thunk) -
            static_cast<int64_t>(reinterpret_cast<uintptr_t>(site + 5));
        if (displacement64 < INT32_MIN || displacement64 > INT32_MAX) return false;
        sites[i].displacement = static_cast<int32_t>(displacement64);
    }

    const uintptr_t first = imageBase + kGreatPowerCandidateEligibilityRva;
    const uintptr_t last = imageBase + kGreatPowerVacancyEligibilityRva + sizeof(vacancyExpected);
    DWORD oldProtection = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(first), last - first, PAGE_EXECUTE_READWRITE,
                        &oldProtection)) {
        return false;
    }

    // Revalidate after changing protection, following the guarded-patch style.
    for (size_t i = 0; i < 3; ++i) {
        auto* site = reinterpret_cast<unsigned char*>(imageBase + sites[i].rva);
        if (memcmp(site, sites[i].expected, sites[i].size) != 0) {
            DWORD ignored = 0;
            VirtualProtect(reinterpret_cast<void*>(first), last - first, oldProtection, &ignored);
            return false;
        }
    }

    for (size_t i = 0; i < 3; ++i) {
        auto* site = reinterpret_cast<unsigned char*>(imageBase + sites[i].rva);
        site[0] = 0xE8;
        memcpy(site + 1, &sites[i].displacement, sizeof(sites[i].displacement));
        for (size_t j = 5; j < sites[i].size; ++j) site[j] = 0x90;
    }

    DWORD ignored = 0;
    const BOOL restored = VirtualProtect(reinterpret_cast<void*>(first), last - first,
                                         oldProtection, &ignored);
    BOOL flushed = TRUE;
    for (size_t i = 0; i < 3; ++i) {
        auto* site = reinterpret_cast<unsigned char*>(imageBase + sites[i].rva);
        if (!FlushInstructionCache(GetCurrentProcess(), site, sites[i].size)) flushed = FALSE;
    }
    if (g_log && (!restored || !flushed)) {
        g_log("Great Power puppet exclusion installed; protection_restored=%u cache_flushed=%u",
              static_cast<unsigned>(restored), static_cast<unsigned>(flushed));
    }
    return true;
}

bool InstallGreatPowerDisplayLimit(uintptr_t imageBase) {
    // Window builders divide the scaled GREAT_NATIONS_COUNT by 1000 and then
    // loop that many times, looking up country_gp%d, sort_by_gp%d,
    // diplomacy_greatpower_info%d or instantiating invest_non_gp_extra_info
    // cells. Six replace the 17-byte signed-division sequence with a CALL that
    // returns the count clamped to the active window limit; FUN_00627580 keeps
    // the native division and only its seven-byte ESI tail is redirected. Two
    // further builders loop over the Great Power vector and look up
    // sort_by_gpflag%d; their bound is clamped at the prologue instead.
    // FUN_00627580's non-Great-Power branch and FUN_0061CA40's facts update also
    // loop over the vector; both stored bounds are clamped so a power above the
    // available controls never reaches a NULL widget. Great Powers above the
    // display limit remain active in the simulation and in the backend
    // great_powers_list, but are not shown in the affected windows.
    static const unsigned char countExpected[17] = {
        0xB8,0xD3,0x4D,0x62,0x10,0xF7,0xE9,0xC1,0xFA,0x06,0x8B,0xC2,0xC1,0xE8,0x1F,0x03,0xC2
    };
    static const unsigned char countEsiExpected[7] = {0x8B,0xF2,0xC1,0xEE,0x1F,0x03,0xF2};
    static const unsigned char nonGpCountExpected[7] = {0x89,0x84,0x24,0x80,0x00,0x00,0x00};
    static const unsigned char factsLoopCountExpected[6] = {0x89,0x85,0x7C,0xFF,0xFF,0xFF};
    static const unsigned char investLoopCountExpected[9] = {0x89,0x55,0xF0,0x89,0x45,0xE4,0x89,0x4D,0xEC};
    static const unsigned char loopEcxExpected[5] = {0x56,0x33,0xDB,0x33,0xF6};
    static const unsigned char loopEdxExpected[5] = {0xC1,0xFA,0x02,0x33,0xDB};
    struct PatchSite {
        uint32_t rva;
        const unsigned char* expected;
        size_t size;
        uintptr_t thunk;
        int32_t displacement;
        DWORD oldProtection;
        bool allowPrepatched;
        bool alreadyPatched;
    };
    PatchSite sites[12] = {
        {kGreatPowerCountLimitRvas[0], countExpected, sizeof(countExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerCountLimitThunk), 0, 0, false, false},
        {kGreatPowerCountLimitRvas[1], countExpected, sizeof(countExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerRowCountLimitThunk), 0, 0, false, false},
        {kGreatPowerCountLimitRvas[2], countExpected, sizeof(countExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerProductionCountLimitThunk), 0, 0, false, false},
        {kGreatPowerCountLimitRvas[3], countExpected, sizeof(countExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerProductionCountLimitThunk), 0, 0, false, false},
        {kGreatPowerCountLimitRvas[4], countExpected, sizeof(countExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerProductionCountLimitThunk), 0, 0, false, false},
        {kGreatPowerCountLimitRvas[5], countExpected, sizeof(countExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerCountLimitThunk), 0, 0, false, false},
        {kGreatPowerCountEsiLimitRva, countEsiExpected, sizeof(countEsiExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerCountEsiLimitThunk), 0, 0, false, false},
        {kGreatPowerFlagLoopEcxRva, loopEcxExpected, sizeof(loopEcxExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerFlagLoopEcxThunk), 0, 0, false, false},
        {kGreatPowerFlagLoopEdxRva, loopEdxExpected, sizeof(loopEdxExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerFlagLoopEdxThunk), 0, 0, false, false},
        {kGreatPowerNonGpCountLimitRva, nonGpCountExpected, sizeof(nonGpCountExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerNonGpCountLimitThunk), 0, 0, true, false},
        {kGreatPowerFactsLoopCountRva, factsLoopCountExpected, sizeof(factsLoopCountExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerFactsLoopLimitThunk), 0, 0, false, false},
        {kGreatPowerInvestLoopLimitRva, investLoopCountExpected, sizeof(investLoopCountExpected),
         reinterpret_cast<uintptr_t>(&v2dll_GreatPowerInvestLoopLimitThunk), 0, 0, false, false},
    };
    if (!imageBase) return false;

    // v2game.exe may already carry the offline pre-patch for the non-GP opinion
    // list: E8 <rel32> 90 90 pointing at an in-image clamp thunk. Detect that
    // exact shape so recompiled DLLs can run against both a clean and a
    // pre-patched executable without overwriting the call.
    auto isPrepatchedSite = [](const unsigned char* address, size_t size) -> bool {
        if (size < 7 || address[0] != 0xE8 || address[5] != 0x90 || address[6] != 0x90) {
            return false;
        }
        int32_t relative = 0;
        memcpy(&relative, address + 1, sizeof(relative));
        auto* target = reinterpret_cast<const unsigned char*>(
            reinterpret_cast<uintptr_t>(address) + 5 + static_cast<intptr_t>(relative));
        MEMORY_BASIC_INFORMATION info = {};
        if (!VirtualQuery(target, &info, sizeof(info))) return false;
        if (info.State != MEM_COMMIT) return false;
        const DWORD baseProtect = info.Protect & 0xFF;
        constexpr DWORD kReadableExecutable = PAGE_EXECUTE_READ |
            PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        if ((baseProtect & kReadableExecutable) == 0) return false;
        static const unsigned char prepatchedThunk[18] = {
            0x83,0xF8,0x08,0x7E,0x05,0xB8,0x08,0x00,0x00,0x00,
            0x89,0x84,0x24,0x84,0x00,0x00,0x00,0xC3
        };
        return memcmp(target, prepatchedThunk, sizeof(prepatchedThunk)) == 0;
    };

    for (auto& site : sites) {
        auto* address = reinterpret_cast<unsigned char*>(imageBase + site.rva);
        if (memcmp(address, site.expected, site.size) == 0) {
            const int64_t displacement64 = static_cast<int64_t>(site.thunk) -
                static_cast<int64_t>(reinterpret_cast<uintptr_t>(address + 5));
            if (displacement64 < INT32_MIN || displacement64 > INT32_MAX) return false;
            site.displacement = static_cast<int32_t>(displacement64);
            continue;
        }
        if (site.allowPrepatched && isPrepatchedSite(address, site.size)) {
            site.alreadyPatched = true;
            if (g_log) {
                g_log("Great Power display limit: site RVA 0x%06X is already pre-patched in the executable; leaving it untouched",
                      site.rva);
            }
            continue;
        }
        if (g_log) {
            g_log("Great Power display limit: byte pattern mismatch at RVA 0x%06X (image base 0x%08X)",
                  site.rva, static_cast<unsigned>(imageBase));
        }
        return false;
    }

    for (auto& site : sites) {
        if (site.alreadyPatched) continue;
        auto* address = reinterpret_cast<void*>(imageBase + site.rva);
        if (!VirtualProtect(address, site.size, PAGE_EXECUTE_READWRITE, &site.oldProtection)) {
            for (auto& restore : sites) {
                if (restore.alreadyPatched || !restore.oldProtection) continue;
                DWORD ignored = 0;
                VirtualProtect(reinterpret_cast<void*>(imageBase + restore.rva),
                               restore.size, restore.oldProtection, &ignored);
            }
            return false;
        }
    }

    // Revalidate after changing protection, following the guarded-patch style.
    for (auto& site : sites) {
        if (site.alreadyPatched) continue;
        auto* address = reinterpret_cast<unsigned char*>(imageBase + site.rva);
        if (memcmp(address, site.expected, site.size) != 0) {
            if (g_log) {
                g_log("Great Power display limit: byte pattern changed at RVA 0x%06X after protection change; no bytes written",
                      site.rva);
            }
            for (auto& restore : sites) {
                if (restore.alreadyPatched || !restore.oldProtection) continue;
                DWORD ignored = 0;
                VirtualProtect(reinterpret_cast<void*>(imageBase + restore.rva),
                               restore.size, restore.oldProtection, &ignored);
            }
            return false;
        }
    }

    for (auto& site : sites) {
        if (site.alreadyPatched) continue;
        auto* address = reinterpret_cast<unsigned char*>(imageBase + site.rva);
        address[0] = 0xE8;
        memcpy(address + 1, &site.displacement, sizeof(site.displacement));
        for (size_t j = 5; j < site.size; ++j) address[j] = 0x90;
    }

    bool restored = true;
    for (auto& site : sites) {
        if (site.alreadyPatched) continue;
        DWORD ignored = 0;
        restored = VirtualProtect(reinterpret_cast<void*>(imageBase + site.rva),
                                  site.size, site.oldProtection, &ignored) && restored;
    }
    bool flushed = true;
    for (auto& site : sites) {
        if (site.alreadyPatched) continue;
        auto* address = reinterpret_cast<unsigned char*>(imageBase + site.rva);
        if (!FlushInstructionCache(GetCurrentProcess(), address, site.size)) flushed = false;
    }
    if (g_log && (!restored || !flushed)) {
        g_log("Great Power display limit installed; protection_restored=%u cache_flushed=%u",
              static_cast<unsigned>(restored), static_cast<unsigned>(flushed));
    }
    return true;
}

bool InstallGreatPowerCountFloor(uintptr_t imageBase) {
    // The native rebuild reads the scaled GREAT_NATIONS_COUNT, divides it by
    // 1000 and stores the result as the number of Great Powers to retain. When
    // the mod defines.lua could not be updated, that number stays at 8 and the
    // configured ninth power is demoted. Replace the four-byte store and the
    // three-byte MOV EAX,[EBX+4] that follows it with a CALL that raises the
    // count to the configured floor. The thunk reproduces both instructions and
    // returns to the two NOPs that pad the seven-byte patch.
    static const unsigned char expected[7] = {0x89,0x44,0x24,0x10,0x8B,0x43,0x04};
    if (!imageBase) return false;
    auto* site = reinterpret_cast<unsigned char*>(imageBase + kGreatPowerCountFloorRva);
    if (memcmp(site, expected, sizeof(expected)) != 0) return false;

    g_v2dllGreatNationsCountFloor = g_greatNationsCountOverride;
    const int64_t displacement64 =
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(&v2dll_GreatPowerCountFloorThunk)) -
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(site + 5));
    if (displacement64 < INT32_MIN || displacement64 > INT32_MAX) return false;
    const int32_t displacement = static_cast<int32_t>(displacement64);

    DWORD oldProtection = 0;
    if (!VirtualProtect(site, sizeof(expected), PAGE_EXECUTE_READWRITE, &oldProtection)) {
        return false;
    }
    if (memcmp(site, expected, sizeof(expected)) != 0) {
        DWORD ignored = 0;
        VirtualProtect(site, sizeof(expected), oldProtection, &ignored);
        return false;
    }

    site[0] = 0xE8;
    memcpy(site + 1, &displacement, sizeof(displacement));
    site[5] = 0x90;
    site[6] = 0x90;
    DWORD ignored = 0;
    const BOOL restored = VirtualProtect(site, sizeof(expected), oldProtection, &ignored);
    const BOOL flushed = FlushInstructionCache(GetCurrentProcess(), site, sizeof(expected));
    if (g_log && (!restored || !flushed)) {
        g_log("Great Power count floor installed; protection_restored=%u cache_flushed=%u",
              static_cast<unsigned>(restored), static_cast<unsigned>(flushed));
    }
    return true;
}

bool InstallAiFrameAffinityHook(uintptr_t imageBase) {
    static const unsigned char expected[6] = {0x55,0x8B,0xEC,0x83,0xEC,0x18};
    constexpr SIZE_T kCopiedBytes = sizeof(expected);
    auto* entry = reinterpret_cast<unsigned char*>(imageBase + kAiFrameUpdateRva);
    if (!imageBase || memcmp(entry, expected, kCopiedBytes) != 0) return false;

    auto* trampoline = static_cast<unsigned char*>(VirtualAlloc(
        nullptr, kCopiedBytes + 5, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!trampoline) return false;
    memcpy(trampoline, expected, kCopiedBytes);
    trampoline[kCopiedBytes] = 0xE9;
    const int64_t returnDisplacement = static_cast<int64_t>(reinterpret_cast<uintptr_t>(entry + kCopiedBytes)) -
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(trampoline + kCopiedBytes + 5));
    if (returnDisplacement < INT32_MIN || returnDisplacement > INT32_MAX) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    const int32_t returnRel32 = static_cast<int32_t>(returnDisplacement);
    memcpy(trampoline + kCopiedBytes + 1, &returnRel32, sizeof(returnRel32));
    DWORD trampolineProtection = 0;
    if (!VirtualProtect(trampoline, kCopiedBytes + 5, PAGE_EXECUTE_READ, &trampolineProtection)) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), trampoline, kCopiedBytes + 5);

    const int64_t hookDisplacement = static_cast<int64_t>(reinterpret_cast<uintptr_t>(&AiFrameAffinityThunk)) -
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(entry + 5));
    if (hookDisplacement < INT32_MIN || hookDisplacement > INT32_MAX) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    const int32_t hookRel32 = static_cast<int32_t>(hookDisplacement);

    DWORD oldProtection = 0;
    if (!VirtualProtect(entry, kCopiedBytes, PAGE_EXECUTE_READWRITE, &oldProtection)) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    if (memcmp(entry, expected, kCopiedBytes) != 0) {
        DWORD ignored = 0;
        VirtualProtect(entry, kCopiedBytes, oldProtection, &ignored);
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    entry[0] = 0xE9;
    memcpy(entry + 1, &hookRel32, sizeof(hookRel32));
    entry[5] = 0x90;
    DWORD ignored = 0;
    const BOOL protectionRestored = VirtualProtect(entry, kCopiedBytes, oldProtection, &ignored);
    const BOOL cacheFlushed = FlushInstructionCache(GetCurrentProcess(), entry, kCopiedBytes);
    g_originalAiFrameUpdate = reinterpret_cast<AiFrameUpdateFn>(trampoline);
    if (g_log && (!protectionRestored || !cacheFlushed)) {
        g_log("AI_FrameUpdate affinity hook installed with protection_restored=%u cache_flushed=%u",
              static_cast<unsigned>(protectionRestored), static_cast<unsigned>(cacheFlushed));
    }
    return true;
}

bool InstallAiTargetLookupOptimization(uintptr_t imageBase) {
    // Guard both patch sites. The target's linked-list walk is replaced with
    // a per-call bitset lookup; all other candidate logic remains native.
    static const unsigned char entryExpected[6] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8};
    static const unsigned char lookupExpected[6] = {0x8B,0x83,0xA4,0x04,0x00,0x00};
    constexpr SIZE_T kEntryBytes = sizeof(entryExpected);
    constexpr SIZE_T kLookupBytes = sizeof(lookupExpected);
    if (!imageBase) return false;
    auto* entry = reinterpret_cast<unsigned char*>(imageBase + kAiTargetScanRva);
    auto* lookup = reinterpret_cast<unsigned char*>(imageBase + kAiTargetMembershipRva);
    if ((reinterpret_cast<uintptr_t>(entry) & ~uintptr_t(0xFFF)) !=
        (reinterpret_cast<uintptr_t>(lookup) & ~uintptr_t(0xFFF)) ||
        memcmp(entry, entryExpected, kEntryBytes) != 0 ||
        memcmp(lookup, lookupExpected, kLookupBytes) != 0) return false;

    auto* trampoline = static_cast<unsigned char*>(VirtualAlloc(
        nullptr, kEntryBytes + 5, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!trampoline) return false;
    memcpy(trampoline, entryExpected, kEntryBytes);
    trampoline[kEntryBytes] = 0xE9;
    const int64_t returnDisplacement = static_cast<int64_t>(reinterpret_cast<uintptr_t>(entry + kEntryBytes)) -
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(trampoline + kEntryBytes + 5));
    if (returnDisplacement < INT32_MIN || returnDisplacement > INT32_MAX) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    const int32_t returnRel32 = static_cast<int32_t>(returnDisplacement);
    memcpy(trampoline + kEntryBytes + 1, &returnRel32, sizeof(returnRel32));
    DWORD trampolineProtection = 0;
    if (!VirtualProtect(trampoline, kEntryBytes + 5, PAGE_EXECUTE_READ, &trampolineProtection)) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), trampoline, kEntryBytes + 5);

    const int64_t entryHookDisplacement = static_cast<int64_t>(reinterpret_cast<uintptr_t>(&AiTargetScanLookupThunk)) -
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(entry + 5));
    const int64_t lookupHookDisplacement = static_cast<int64_t>(reinterpret_cast<uintptr_t>(&v2dll_AiTargetMembershipThunk)) -
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(lookup + 5));
    if (entryHookDisplacement < INT32_MIN || entryHookDisplacement > INT32_MAX ||
        lookupHookDisplacement < INT32_MIN || lookupHookDisplacement > INT32_MAX) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    const int32_t entryHookRel32 = static_cast<int32_t>(entryHookDisplacement);
    const int32_t lookupHookRel32 = static_cast<int32_t>(lookupHookDisplacement);

    const SIZE_T protectedLength = static_cast<SIZE_T>(
        reinterpret_cast<uintptr_t>(lookup + kLookupBytes) - reinterpret_cast<uintptr_t>(entry));
    DWORD oldProtection = 0;
    if (!VirtualProtect(entry, protectedLength, PAGE_EXECUTE_READWRITE, &oldProtection)) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    if (memcmp(entry, entryExpected, kEntryBytes) != 0 ||
        memcmp(lookup, lookupExpected, kLookupBytes) != 0) {
        DWORD ignored = 0;
        VirtualProtect(entry, protectedLength, oldProtection, &ignored);
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }

    g_v2dllAiTargetFallbackAsm = imageBase + kAiTargetMembershipFallbackRva;
    g_v2dllAiTargetFoundAsm = imageBase + kAiTargetMembershipFoundRva;
    g_v2dllAiTargetSearchAsm = imageBase + kAiTargetMembershipSearchRva;
    g_originalAiTargetScan = reinterpret_cast<AiTargetScanFn>(trampoline);
    entry[0] = 0xE9;
    memcpy(entry + 1, &entryHookRel32, sizeof(entryHookRel32));
    entry[5] = 0x90;
    lookup[0] = 0xE9;
    memcpy(lookup + 1, &lookupHookRel32, sizeof(lookupHookRel32));
    lookup[5] = 0x90;
    const BOOL cacheFlushed = FlushInstructionCache(GetCurrentProcess(), entry, protectedLength);
    DWORD ignored = 0;
    const BOOL protectionRestored = VirtualProtect(entry, protectedLength, oldProtection, &ignored);
    if (g_log && (!protectionRestored || !cacheFlushed)) {
        g_log("AI_TargetScan lookup optimization installed with protection_restored=%u cache_flushed=%u",
              static_cast<unsigned>(protectionRestored), static_cast<unsigned>(cacheFlushed));
    }
    return true;
}

bool InstallFourDayEventScan(uintptr_t imageBase) {
    struct CodePatch {
        uint32_t rva;
        const unsigned char* expected;
        const unsigned char* replacement;
        SIZE_T length;
        DWORD oldProtection;
    };
    static const unsigned char gateExpected[21] = {
        0x25,0x01,0x00,0x00,0x80,0x79,0x05,0x48,0x83,0xC8,0xFE,
        0x40,0x83,0xF8,0x01,0x0F,0x85,0xFA,0x01,0x00,0x00
    };
    // day%4==2 enters the province branch; day%4==1 enters country branch;
    // the other two residues leave the scanner without traversing candidates.
    static const unsigned char gateFourDay[21] = {
        0x83,0xE0,0x03,0x83,0xF8,0x02,0x0F,0x84,0x03,0x02,0x00,
        0x00,0x83,0xF8,0x01,0x0F,0x85,0xC0,0x03,0x00,0x00
    };
    static const unsigned char countryModeExpected[2] = {0x6A,0x01};
    static const unsigned char countryModeFourDay[2] = {0x6A,0x02};
    static const unsigned char provinceModeExpected[2] = {0x6A,0x02};
    static const unsigned char provinceModeFourDay[2] = {0x6A,0x04};
    CodePatch patches[] = {
        {kEventScanGateRva, gateExpected, gateFourDay, sizeof(gateExpected), 0},
        {kCountryEventMultiplierRva, countryModeExpected, countryModeFourDay, sizeof(countryModeExpected), 0},
        {kProvinceEventMultiplierRva, provinceModeExpected, provinceModeFourDay, sizeof(provinceModeExpected), 0}
    };

    if (!imageBase) return false;
    for (auto& patch : patches) {
        auto* address = reinterpret_cast<unsigned char*>(imageBase + patch.rva);
        if (memcmp(address, patch.expected, patch.length) != 0) return false;
    }
    size_t protectedCount = 0;
    for (auto& patch : patches) {
        auto* address = reinterpret_cast<void*>(imageBase + patch.rva);
        if (!VirtualProtect(address, patch.length, PAGE_EXECUTE_READWRITE, &patch.oldProtection)) {
            for (size_t i = 0; i < protectedCount; ++i) {
                DWORD ignored = 0;
                VirtualProtect(reinterpret_cast<void*>(imageBase + patches[i].rva),
                               patches[i].length, patches[i].oldProtection, &ignored);
            }
            return false;
        }
        ++protectedCount;
    }
    for (auto& patch : patches) {
        auto* address = reinterpret_cast<unsigned char*>(imageBase + patch.rva);
        memcpy(address, patch.replacement, patch.length);
        FlushInstructionCache(GetCurrentProcess(), address, patch.length);
    }
    bool restored = true;
    for (auto& patch : patches) {
        DWORD ignored = 0;
        restored = VirtualProtect(reinterpret_cast<void*>(imageBase + patch.rva),
                                  patch.length, patch.oldProtection, &ignored) && restored;
    }
    if (!restored && g_log) {
        g_log("Four-day event scan patched, but executable page protection could not be fully restored");
    }
    return true;
}

} // namespace

extern "C" {
volatile LONG g_v2dllSkipMapSceneAsm = 0;
volatile LONG g_v2dllKeepPuppetsWhenGreatPowerAsm = 0;
uint32_t g_v2dllGreatNationsCountFloor = 0;
uint32_t g_v2dllGreatPowerDiplomacyDisplayLimit = 8;
uint32_t g_v2dllGreatPowerProductionDisplayLimit = 8;
uintptr_t g_v2dllKeepPuppetsResumeAsm = 0;
uintptr_t g_v2dllJustifyPuppetAllowAsm = 0;
uintptr_t g_v2dllJustifyPuppetLoopAsm = 0;
uintptr_t g_v2dllMapSceneOriginalAsm = 0;
uintptr_t g_v2dllPopResetOriginalAsm = 0;
uintptr_t g_v2dllAiTargetFallbackAsm = 0;
uintptr_t g_v2dllAiTargetFoundAsm = 0;
uintptr_t g_v2dllAiTargetSearchAsm = 0;
void (__cdecl* g_v2dllPopResetPrefetchHelperAsm)(uint32_t) = &PrefetchNextPopResetData;
uintptr_t g_v2dllEventCountrySkipAsm = 0;
uintptr_t g_v2dllEventProvinceSkipAsm = 0;
uintptr_t g_v2dllModifierDeleteAsm = 0;
uintptr_t g_v2dllAddProvinceTooltipOriginal = 0;
uintptr_t g_v2dllAddCountryTooltipOriginal = 0;
uintptr_t g_v2dllRemoveProvinceTooltipOriginal = 0;
uintptr_t g_v2dllRemoveCountryTooltipOriginal = 0;
uintptr_t g_v2dllCountryModifierTriggerTooltipOriginal = 0;
uintptr_t g_v2dllProvinceModifierTriggerTooltipOriginal = 0;
volatile LONG g_v2dllInvalidModifierTooltips = 0;
using EffectAddInitFn = void(__thiscall*)(void*, void*, int);
// Remove-effect init (FUN_008820D0) takes a 0x104-byte parameter block by
// value and returns with RET 0x104. The modifier name is the C string at
// block+4, copied from context+0x22C.
struct ModifierInitContext {
    unsigned char bytes[0x104];
};
using EffectRemoveInitFn = void(__thiscall*)(void*, ModifierInitContext);
EffectAddInitFn g_v2dllAddModifierInitOriginal = nullptr;
EffectRemoveInitFn g_v2dllRemoveModifierInitOriginal = nullptr;

// fire_on_time gate helper: called with the event in EDI and the native trigger
// result in AL. Return 1 to append the event to the monthly candidate list (the
// daily scan evaluates the trigger again), 0 to keep the native skip.
int __cdecl v2dll_EventCandidateShouldAppend(uint32_t event, uint32_t triggerTrue) {
    if (triggerTrue) return 1;
    if (!g_fireOnTime || !event) return 0;
    int budget = 4096;
    bool found = false;
    __try {
        found = EventTriggerHasTimeCondition(event + kEventTriggerOffset, 0, &budget);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        found = false;
    }
    return found ? 1 : 0;
}

// guard_missing_modifiers tooltip helper: build the visible replacement text.
void __cdecl v2dll_WriteInvalidModifiers(void* out) {
    ConstructEngineString(out, "INVALID MODIFIERS");
    const LONG count = InterlockedIncrement(&g_v2dllInvalidModifierTooltips);
    if (count <= 20 && g_log) {
        g_log("guard_missing_modifiers: a modifier set that does not exist was referenced; "
              "showing INVALID MODIFIERS and ignoring it");
    }
}

// guard_missing_modifiers parse-time diagnostics: copy the modifier name from
// the script context into a bounded buffer before logging it, so a corrupt or
// non-terminated name cannot walk off the page inside the logger.
bool CopyModifierNameForLog(char* out, size_t outSize, const char* in) {
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    if (!in) return false;
    __try {
        size_t i = 0;
        for (; i + 1 < outSize && in[i]; ++i) {
            const char c = in[i];
            out[i] = (c == '\r' || c == '\n' || c == '\t') ? ' ' : c;
        }
        out[i] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = '\0';
        return false;
    }
}

void LogMissingModifierName(const char* location, const char* name) {
    if (!g_log) return;
    char safeName[128] = {};
    if (!CopyModifierNameForLog(safeName, sizeof(safeName), name) || safeName[0] == '\0') {
        _snprintf_s(safeName, sizeof(safeName), _TRUNCATE, "(unreadable name at %p)",
                    static_cast<const void*>(name));
    }
    g_log("guard_missing_modifiers: MISSING MODIFIER '%s' in %s; the effect/trigger is ignored",
          safeName, location ? location : "(unknown)");
}

// Add-effect init slot (+0x10 = FUN_00881260). The native method is
// __thiscall(self, ctx, kind) and returns with RET 8. The slot is replaced by
// a naked thunk that forwards the original arguments to a C++ helper; the
// helper runs the native init first, then reads the resolved ID and logs the
// name when it is zero.
void __cdecl v2dll_AddModifierInitAndLog(void* self, void* ctx, int kind,
                                         const char* location) {
    if (!g_v2dllAddModifierInitOriginal) return;
    g_v2dllAddModifierInitOriginal(self, ctx, kind);
    if (!self || !ctx) return;
    if (kind != 0x1A && kind != 0x6C) return;

    const uint32_t offset = (kind == 0x6C) ? kEffectModifierRemoveOffset : kEffectModifierAddOffset;
    uint32_t modifierId = 0;
    __try {
        memcpy(&modifierId, static_cast<const char*>(self) + offset, sizeof(modifierId));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (modifierId == 0) {
        LogMissingModifierName(location,
                               static_cast<const char*>(ctx) + kEffectContextModifierNameOffset);
    }
}

const char kAddProvinceModifierName[] = "add_province_modifier";
const char kAddCountryModifierName[] = "add_country_modifier";
const char kRemoveProvinceModifierName[] = "remove_province_modifier";
const char kRemoveCountryModifierName[] = "remove_country_modifier";

__declspec(naked) void __cdecl v2dll_AddProvinceModifierInitThunk() {
    __asm {
        mov eax, dword ptr [esp + 4]
        mov edx, dword ptr [esp + 8]
        push offset kAddProvinceModifierName
        push edx
        push eax
        push ecx
        call v2dll_AddModifierInitAndLog
        add esp, 16
        ret 8
    }
}

__declspec(naked) void __cdecl v2dll_AddCountryModifierInitThunk() {
    __asm {
        mov eax, dword ptr [esp + 4]
        mov edx, dword ptr [esp + 8]
        push offset kAddCountryModifierName
        push edx
        push eax
        push ecx
        call v2dll_AddModifierInitAndLog
        add esp, 16
        ret 8
    }
}

// Remove-effect init slot (+0x1C = FUN_008820D0). The native method takes a
// 0x104-byte parameter block by value (name at block+4) and returns with
// RET 0x104. The thunk passes a pointer to the caller's block; the helper
// copies it into the native call and then logs the missing name.
void __cdecl v2dll_RemoveModifierInitAndLog(void* self, const ModifierInitContext* ctx,
                                            const char* location) {
    if (!g_v2dllRemoveModifierInitOriginal || !ctx) return;
    g_v2dllRemoveModifierInitOriginal(self, *ctx);
    if (!self) return;

    uint32_t modifierId = 0;
    __try {
        memcpy(&modifierId, static_cast<const char*>(self) + kEffectModifierRemoveOffset,
               sizeof(modifierId));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (modifierId == 0) {
        LogMissingModifierName(location, reinterpret_cast<const char*>(ctx->bytes) + 4);
    }
}

__declspec(naked) void __cdecl v2dll_RemoveProvinceModifierInitThunk() {
    __asm {
        lea eax, [esp + 4]
        push offset kRemoveProvinceModifierName
        push eax
        push ecx
        call v2dll_RemoveModifierInitAndLog
        add esp, 12
        ret 104h
    }
}

__declspec(naked) void __cdecl v2dll_RemoveCountryModifierInitThunk() {
    __asm {
        lea eax, [esp + 4]
        push offset kRemoveCountryModifierName
        push eax
        push ecx
        call v2dll_RemoveModifierInitAndLog
        add esp, 12
        ret 104h
    }
}

__declspec(naked) void __cdecl v2dll_KeepPuppetRelationThunk() {
    // Preserve the native country+0xCFC read except when an overlord exists
    // and this opt-in is active. Returning EAX=0 makes the following native
    // TEST/JZ skip only the satellite-removal branch; GP promotion continues.
    __asm {
        mov eax, dword ptr [ebx + 0CFCh]
        cmp dword ptr [g_v2dllKeepPuppetsWhenGreatPowerAsm], 0
        je keep_puppet_resume
        test eax, eax
        jz keep_puppet_resume
        xor eax, eax
    keep_puppet_resume:
        jmp dword ptr [g_v2dllKeepPuppetsResumeAsm]
    }
}

__declspec(naked) void __cdecl v2dll_JustifyPuppetSphereThunk() {
    // Entry is the native sphere check at 0x00927163:
    //   EAX = sphere list begin, EDX = sphere list end
    //   ECX = country array base, ESI = CMakeCBAction, [ESI+0x14] = target index
    // Let a vassal/substate through. For every other country run the native
    // loop at 0x00927170 and let it decide (including its own rejection).
    // The shared reject label 0x00927180 must not be hooked: later branches
    // reach it with ECX holding a CCountry and, at 0x009271FA, with ESI = 0.
    __asm {
        cmp eax, edx
        je justify_puppet_sphere_allow
        push eax
        mov eax, dword ptr [esi + 14h]
        mov eax, dword ptr [ecx + eax*4]
        test eax, eax
        je justify_puppet_sphere_native
        cmp byte ptr [eax + 0CF5h], 0
        jne justify_puppet_sphere_allow_pop
        cmp byte ptr [eax + 0CF4h], 0
        jne justify_puppet_sphere_allow_pop
    justify_puppet_sphere_native:
        pop eax
        mov edi, dword ptr [esi + 14h]
        jmp dword ptr [g_v2dllJustifyPuppetLoopAsm]
    justify_puppet_sphere_allow_pop:
        pop eax
    justify_puppet_sphere_allow:
        jmp dword ptr [g_v2dllJustifyPuppetAllowAsm]
    }
}

// The three Great Power eligibility thunks replace native CMP instructions.
// They return flags for the existing JLE/JG: EAX=1 means eligible, EAX=0 means
// ineligible. EAX (and ECX for the vacancy site) are preserved so the native
// code that follows still sees its original registers.
__declspec(naked) void __cdecl v2dll_GreatPowerMainEligibilityThunk() {
    // VA 0x0068D640: country in EDI, native CMP country+0xE4C, ECX (=1).
    __asm {
        push eax
        cmp dword ptr [edi + 0CFCh], 0
        jne gp_main_ineligible
        cmp dword ptr [edi + 0E4Ch], 1
        jle gp_main_ineligible
        mov eax, 1
        jmp gp_main_set_flags
    gp_main_ineligible:
        xor eax, eax
    gp_main_set_flags:
        cmp eax, 0
        pop eax
        ret
    }
}

__declspec(naked) void __cdecl v2dll_GreatPowerCandidateEligibilityThunk() {
    // VA 0x0068C6C3: country in ESI, native CMP country+0xE4C, EDI (=1).
    __asm {
        push eax
        cmp dword ptr [esi + 0CFCh], 0
        jne gp_candidate_ineligible
        cmp dword ptr [esi + 0E4Ch], 1
        jle gp_candidate_ineligible
        mov eax, 1
        jmp gp_candidate_set_flags
    gp_candidate_ineligible:
        xor eax, eax
    gp_candidate_set_flags:
        cmp eax, 0
        pop eax
        ret
    }
}

__declspec(naked) void __cdecl v2dll_GreatPowerVacancyEligibilityThunk() {
    // VA 0x0068D845: country in EAX, native CMP country+0xE4C, 1.
    __asm {
        push ecx
        push eax
        mov ecx, eax
        cmp dword ptr [ecx + 0CFCh], 0
        jne gp_vacancy_ineligible
        cmp dword ptr [ecx + 0E4Ch], 1
        jle gp_vacancy_ineligible
        mov eax, 1
        jmp gp_vacancy_set_flags
    gp_vacancy_ineligible:
        xor eax, eax
    gp_vacancy_set_flags:
        cmp eax, 0
        pop eax
        pop ecx
        ret
    }
}

// The window builders enter with the scaled GREAT_NATIONS_COUNT in ECX and
// expect the native signed-division sequence to leave EAX=EDX=count/1000.
// Return max(native count, configured override) clamped to the diplomacy
// display limit in EAX, while preserving ECX and the native EDX quotient. The
// floor matters when defines.lua still says 8 but great_nations_count_override
// raised the simulation's Great Power count: the constructor must create the
// 16 controls the facts updater and the tab show/hide loop will look up.
__declspec(naked) void __cdecl v2dll_GreatPowerCountLimitThunk() {
    __asm {
        push ecx
        mov eax, ecx
        cdq
        mov ecx, 1000
        idiv ecx
        mov ecx, eax
        mov edx, dword ptr [g_v2dllGreatNationsCountFloor]
        cmp eax, edx
        jge gp_count_floor_applied
        mov eax, edx
    gp_count_floor_applied:
        cmp eax, dword ptr [g_v2dllGreatPowerDiplomacyDisplayLimit]
        jle gp_count_limit_done
        mov eax, dword ptr [g_v2dllGreatPowerDiplomacyDisplayLimit]
    gp_count_limit_done:
        mov edx, ecx
        pop ecx
        ret
    }
}

// The diplomacy country-row builders (FUN_00625A50 and FUN_00621C10) still have
// only eight country_gp controls in the base and mod interface. Keep this path
// at eight regardless of the Great Power panel limit.
__declspec(naked) void __cdecl v2dll_GreatPowerRowCountLimitThunk() {
    __asm {
        push ecx
        mov eax, ecx
        cdq
        mov ecx, 1000
        idiv ecx
        mov ecx, eax
        cmp eax, 8
        jle gp_row_count_limit_done
        mov eax, 8
    gp_row_count_limit_done:
        mov edx, ecx
        pop ecx
        ret
    }
}

// Production window builders use the production display limit (8 unless a mod
// explicitly ships a marked 16-control country_production.gui).
__declspec(naked) void __cdecl v2dll_GreatPowerProductionCountLimitThunk() {
    __asm {
        push ecx
        mov eax, ecx
        cdq
        mov ecx, 1000
        idiv ecx
        mov ecx, eax
        mov edx, dword ptr [g_v2dllGreatNationsCountFloor]
        cmp eax, edx
        jge gp_production_floor_applied
        mov eax, edx
    gp_production_floor_applied:
        cmp eax, dword ptr [g_v2dllGreatPowerProductionDisplayLimit]
        jle gp_production_count_limit_done
        mov eax, dword ptr [g_v2dllGreatPowerProductionDisplayLimit]
    gp_production_count_limit_done:
        mov edx, ecx
        pop ecx
        ret
    }
}

// FUN_00627580 runs the native division first and leaves count/1000 in EDX. This
// thunk replaces only the seven-byte ESI tail (MOV ESI,EDX; SHR ESI,31; ADD
// ESI,EDX), reproducing it and then clamping ESI to the eight controls that
// exist. Only ESI is touched; the following instruction overwrites the flags.
__declspec(naked) void __cdecl v2dll_GreatPowerCountEsiLimitThunk() {
    __asm {
        mov esi, edx
        shr esi, 31
        add esi, edx
        cmp esi, dword ptr [g_v2dllGreatPowerDiplomacyDisplayLimit]
        jle gp_count_esi_limit_done
        mov esi, dword ptr [g_v2dllGreatPowerDiplomacyDisplayLimit]
    gp_count_esi_limit_done:
        ret
    }
}

// FUN_00627580 non-Great-Power branch: the seven-byte store of the vector size
// to [esp+80h] is replaced by a CALL. The CALL pushes the return address, so the
// original slot is [esp+84h] inside this thunk. Clamp EAX (and therefore the
// stored bound) to the eight nongp_country_opinion controls that exist.
__declspec(naked) void __cdecl v2dll_GreatPowerNonGpCountLimitThunk() {
    __asm {
        cmp eax, dword ptr [g_v2dllGreatPowerDiplomacyDisplayLimit]
        jle gp_nongp_count_limit_done
        mov eax, dword ptr [g_v2dllGreatPowerDiplomacyDisplayLimit]
    gp_nongp_count_limit_done:
        mov dword ptr [esp + 84h], eax
        ret
    }
}

// FUN_0061CA40 (diplomacy_country_facts updater) walks the great_powers vector
// and retrieves the per-GP child control by index string. Replace the store of
// the loop bound (MOV [EBP-0x84],EAX) with a CALL that clamps EAX to the active
// diplomacy display limit. EBP is the function frame, so the original local is
// still [EBP-0x84]; ECX is preserved for the loop body.
__declspec(naked) void __cdecl v2dll_GreatPowerFactsLoopLimitThunk() {
    __asm {
        push ecx
        mov ecx, dword ptr [g_v2dllGreatPowerDiplomacyDisplayLimit]
        cmp eax, ecx
        jle gp_facts_loop_limit_done
        mov eax, ecx
    gp_facts_loop_limit_done:
        pop ecx
        mov dword ptr [ebp - 84h], eax
        ret
    }
}

// EconomyManager_RebuildEconomicLists stores count/1000 at [esp+10h] and then
// loads the Great Power vector end from [EBX+4]. The seven-byte patch replaces
// both instructions, so this thunk reproduces the store at [esp+14h] (the CALL
// pushed a return address) and the MOV from [EBX+4], then returns onto the two
// NOPs that precede the native CMP ESI,EAX. Raise the count to the configured
// floor but never lower a larger native value.
__declspec(naked) void __cdecl v2dll_GreatPowerCountFloorThunk() {
    __asm {
        cmp eax, dword ptr [g_v2dllGreatNationsCountFloor]
        jae gp_count_floor_done
        mov eax, dword ptr [g_v2dllGreatNationsCountFloor]
    gp_count_floor_done:
        mov dword ptr [esp + 14h], eax
        mov eax, dword ptr [ebx + 4]
        ret
    }
}

// FUN_006F4A00 production/investment view: clamp the great_powers loop bound
// to the production display limit. The replaced 9 bytes are:
//   mov [ebp-0x10], edx ; save vector pointer
//   mov [ebp-0x1c], eax ; loop index = 0
//   mov [ebp-0x14], ecx ; loop bound = vector size
// This thunk reproduces all three stores and clamps ECX to the limit.
__declspec(naked) void __cdecl v2dll_GreatPowerInvestLoopLimitThunk() {
    __asm {
        mov dword ptr [ebp - 10h], edx
        mov dword ptr [ebp - 1ch], eax
        cmp ecx, dword ptr [g_v2dllGreatPowerProductionDisplayLimit]
        jle gp_invest_loop_limit_done
        mov ecx, dword ptr [g_v2dllGreatPowerProductionDisplayLimit]
    gp_invest_loop_limit_done:
        mov dword ptr [ebp - 14h], ecx
        ret
    }
}

// FUN_006F3C70 prologue: PUSH ESI; XOR EBX,EBX; XOR ESI,ESI, then use ECX as
// the sort_by_gpflag loop bound. Keep the original three instructions and clamp
// ECX to eight before the bound is stored.
//
// The native PUSH ESI is a real prologue save that the function later pops, so
// the thunk cannot simply push ESI and RET: the RET would pop ESI instead of
// the call return address. Reuse EDX (dead at this site until it is reloaded
// from [EBP+8] later) to hold the return address while the saved ESI is placed
// in the call's return-address slot:
//   pop edx            ; edx = return address, esp = S
//   push esi           ; esp = S-4, [S-4] = original ESI (prologue save)
//   xor ebx, ebx
//   xor esi, esi
//   clamp ecx
//   push edx           ; esp = S-8, [S-8] = return address
//   ret                ; esp = S-4, [S-4] = saved ESI, return to caller
__declspec(naked) void __cdecl v2dll_GreatPowerFlagLoopEcxThunk() {
    __asm {
        pop edx
        push esi
        xor ebx, ebx
        xor esi, esi
        cmp ecx, dword ptr [g_v2dllGreatPowerProductionDisplayLimit]
        jle gp_flag_ecx_limit_done
        mov ecx, dword ptr [g_v2dllGreatPowerProductionDisplayLimit]
    gp_flag_ecx_limit_done:
        push edx
        ret
    }
}

// FUN_00625000 prologue: SAR EDX,2; XOR EBX,EBX, then use EDX as the
// sort_by_gpflag loop bound. Keep the original instructions and clamp EDX.
__declspec(naked) void __cdecl v2dll_GreatPowerFlagLoopEdxThunk() {
    __asm {
        sar edx, 2
        xor ebx, ebx
        cmp edx, dword ptr [g_v2dllGreatPowerDiplomacyDisplayLimit]
        jle gp_flag_edx_limit_done
        mov edx, dword ptr [g_v2dllGreatPowerDiplomacyDisplayLimit]
    gp_flag_edx_limit_done:
        ret
    }
}

int __cdecl v2dll_AiTargetMembershipLookup(uint32_t owner, uint32_t targetIndex) {
    return AiTargetMembershipLookup(owner, targetIndex);
}

__declspec(naked) void __cdecl v2dll_AiTargetMembershipThunk() {
    // At 0x84B2CB: EBX is the owner country, EDI the candidate index, ECX its tag.
    // Return 1 (present), 0 (absent), or -1 (unsafe snapshot; use vanilla search).
    __asm {
        mov dword ptr [esp + 28h], ecx
        pushfd
        pushad
        push edi
        push ebx
        call v2dll_AiTargetMembershipLookup
        add esp, 8
        mov dword ptr [esp + 1Ch], eax
        popad
        popfd
        cmp eax, -1
        je membership_fallback_search
        test eax, eax
        jnz membership_found
        jmp dword ptr [g_v2dllAiTargetFallbackAsm]
    membership_fallback_search:
        mov eax, dword ptr [ebx + 4A4h]
        jmp dword ptr [g_v2dllAiTargetSearchAsm]
    membership_found:
        mov edx, edi
        jmp dword ptr [g_v2dllAiTargetFoundAsm]
    }
}

__declspec(naked) void __cdecl v2dll_PopResetPrefetchThunk() {
    // The native routine receives the pop pointer in EAX and returns it there.
    // Preserve all registers/flags around the optional hint, then tail-call it.
    __asm {
        pushfd
        pushad
        push eax
        call dword ptr [g_v2dllPopResetPrefetchHelperAsm]
        add esp, 4
        popad
        popfd
        jmp dword ptr [g_v2dllPopResetOriginalAsm]
    }
}

void __cdecl v2dll_LogSuppressedMapScene() {
    const LONG count = InterlockedIncrement(&g_mapSceneSuppressedFrames);
    if (count == 1 || (count % 5000) == 0) {
        char line[192] = {};
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "SKIP Render_MapFrame scene batch pass; suppressed_frames=%ld\r\n",
                    static_cast<long>(count));
        WriteSkipLogLine(line);
        if (g_log) g_log("v2dll_country_daily_optimizer: %s", line);
    }
}

__declspec(naked) void __cdecl v2dll_MapSceneCallThunk() {
    // This native call carries its renderer context in volatile registers.
    // Preserve flags/registers exactly and tail-jump to the original when on.
    __asm {
        pushfd
        cmp dword ptr [g_v2dllSkipMapSceneAsm], 0
        jne skip_map_scene
        popfd
        jmp dword ptr [g_v2dllMapSceneOriginalAsm]
    skip_map_scene:
        pushad
        call v2dll_LogSuppressedMapScene
        popad
        popfd
        ret
    }
}

// fire_on_time candidate-gate thunks. Entry is the replaced JZ in
// FUN_008A78D0: EDI = event, AL = trigger result. Returning with `ret` lands on
// the NOP and then on the native append path; the skip label is the loop
// increment. Every register and flag is preserved around the helper.
__declspec(naked) void __cdecl v2dll_EventCountryCandidateThunk() {
    __asm {
        pushfd
        pushad
        movzx eax, al
        push eax
        push edi
        call v2dll_EventCandidateShouldAppend
        add esp, 8
        mov dword ptr [esp + 1Ch], eax
        popad
        popfd
        test eax, eax
        jz event_country_candidate_skip
        ret
    event_country_candidate_skip:
        add esp, 4
        jmp dword ptr [g_v2dllEventCountrySkipAsm]
    }
}

__declspec(naked) void __cdecl v2dll_EventProvinceCandidateThunk() {
    __asm {
        pushfd
        pushad
        movzx eax, al
        push eax
        push edi
        call v2dll_EventCandidateShouldAppend
        add esp, 8
        mov dword ptr [esp + 1Ch], eax
        popad
        popfd
        test eax, eax
        jz event_province_candidate_skip
        ret
    event_province_candidate_skip:
        add esp, 4
        jmp dword ptr [g_v2dllEventProvinceSkipAsm]
    }
}

// guard_missing_modifiers effect tooltips. The native tooltip dereferences the
// modifier to print its name; when the set does not exist the pointer is null.
// The guard writes INVALID MODIFIERS, frees the by-value std::string argument
// exactly as the native "nothing to say" path does, and returns the out string.
// The native execute slots are already null-safe, so they are left untouched.
__declspec(naked) void __cdecl v2dll_AddProvinceModifierTooltipGuard() {
    __asm {
        cmp dword ptr [ecx + 24h], 0
        jne add_province_modifier_tooltip_pass
        pushfd
        pushad
        push dword ptr [esp + 28h]
        call v2dll_WriteInvalidModifiers
        add esp, 4
        popad
        popfd
        cmp dword ptr [esp + 20h], 16
        jb add_province_modifier_tooltip_done
        push dword ptr [esp + 0Ch]
        call dword ptr [g_v2dllModifierDeleteAsm]
        add esp, 4
    add_province_modifier_tooltip_done:
        mov eax, dword ptr [esp + 4]
        ret 28h
    add_province_modifier_tooltip_pass:
        jmp dword ptr [g_v2dllAddProvinceTooltipOriginal]
    }
}

__declspec(naked) void __cdecl v2dll_AddCountryModifierTooltipGuard() {
    __asm {
        cmp dword ptr [ecx + 24h], 0
        jne add_country_modifier_tooltip_pass
        pushfd
        pushad
        push dword ptr [esp + 28h]
        call v2dll_WriteInvalidModifiers
        add esp, 4
        popad
        popfd
        cmp dword ptr [esp + 20h], 16
        jb add_country_modifier_tooltip_done
        push dword ptr [esp + 0Ch]
        call dword ptr [g_v2dllModifierDeleteAsm]
        add esp, 4
    add_country_modifier_tooltip_done:
        mov eax, dword ptr [esp + 4]
        ret 28h
    add_country_modifier_tooltip_pass:
        jmp dword ptr [g_v2dllAddCountryTooltipOriginal]
    }
}

__declspec(naked) void __cdecl v2dll_RemoveProvinceModifierTooltipGuard() {
    __asm {
        cmp dword ptr [ecx + 20h], 0
        jne remove_province_modifier_tooltip_pass
        pushfd
        pushad
        push dword ptr [esp + 28h]
        call v2dll_WriteInvalidModifiers
        add esp, 4
        popad
        popfd
        cmp dword ptr [esp + 20h], 16
        jb remove_province_modifier_tooltip_done
        push dword ptr [esp + 0Ch]
        call dword ptr [g_v2dllModifierDeleteAsm]
        add esp, 4
    remove_province_modifier_tooltip_done:
        mov eax, dword ptr [esp + 4]
        ret 28h
    remove_province_modifier_tooltip_pass:
        jmp dword ptr [g_v2dllRemoveProvinceTooltipOriginal]
    }
}

__declspec(naked) void __cdecl v2dll_RemoveCountryModifierTooltipGuard() {
    __asm {
        cmp dword ptr [ecx + 20h], 0
        jne remove_country_modifier_tooltip_pass
        pushfd
        pushad
        push dword ptr [esp + 28h]
        call v2dll_WriteInvalidModifiers
        add esp, 4
        popad
        popfd
        cmp dword ptr [esp + 20h], 16
        jb remove_country_modifier_tooltip_done
        push dword ptr [esp + 0Ch]
        call dword ptr [g_v2dllModifierDeleteAsm]
        add esp, 4
    remove_country_modifier_tooltip_done:
        mov eax, dword ptr [esp + 4]
        ret 28h
    remove_country_modifier_tooltip_pass:
        jmp dword ptr [g_v2dllRemoveCountryTooltipOriginal]
    }
}

// The two trigger tooltips have no by-value string; they just return the out
// string with RET 0x10.
__declspec(naked) void __cdecl v2dll_CountryModifierTriggerTooltipGuard() {
    __asm {
        cmp dword ptr [ecx + 1Ch], 0
        jne country_modifier_trigger_tooltip_pass
        pushfd
        pushad
        push dword ptr [esp + 28h]
        call v2dll_WriteInvalidModifiers
        add esp, 4
        popad
        popfd
        mov eax, dword ptr [esp + 4]
        ret 10h
    country_modifier_trigger_tooltip_pass:
        jmp dword ptr [g_v2dllCountryModifierTriggerTooltipOriginal]
    }
}

__declspec(naked) void __cdecl v2dll_ProvinceModifierTriggerTooltipGuard() {
    __asm {
        cmp dword ptr [ecx + 1Ch], 0
        jne province_modifier_trigger_tooltip_pass
        pushfd
        pushad
        push dword ptr [esp + 28h]
        call v2dll_WriteInvalidModifiers
        add esp, 4
        popad
        popfd
        mov eax, dword ptr [esp + 4]
        ret 10h
    province_modifier_trigger_tooltip_pass:
        jmp dword ptr [g_v2dllProvinceModifierTriggerTooltipOriginal]
    }
}

bool InstallEventFireOnTime(uintptr_t imageBase) {
    if (!imageBase) return false;
    static const unsigned char countryExpected[6] = {0x0F, 0x84, 0xBE, 0x00, 0x00, 0x00};
    static const unsigned char provinceExpected[6] = {0x0F, 0x84, 0xBD, 0x00, 0x00, 0x00};
    g_v2dllEventCountrySkipAsm = imageBase + kEventCountrySkipRva;
    g_v2dllEventProvinceSkipAsm = imageBase + kEventProvinceSkipRva;

    const int64_t countryDelta =
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(&v2dll_EventCountryCandidateThunk)) -
        static_cast<int64_t>(imageBase + kEventCountryGateRva + 5);
    const int64_t provinceDelta =
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(&v2dll_EventProvinceCandidateThunk)) -
        static_cast<int64_t>(imageBase + kEventProvinceGateRva + 5);
    if (countryDelta < INT32_MIN || countryDelta > INT32_MAX ||
        provinceDelta < INT32_MIN || provinceDelta > INT32_MAX) {
        if (g_log) {
            g_log("fire_on_time: candidate gate jump out of range; native monthly candidate rebuild retained");
        }
        return false;
    }

    unsigned char countryReplacement[6] = {0xE8, 0, 0, 0, 0, 0x90};
    unsigned char provinceReplacement[6] = {0xE8, 0, 0, 0, 0, 0x90};
    const int32_t country32 = static_cast<int32_t>(countryDelta);
    const int32_t province32 = static_cast<int32_t>(provinceDelta);
    memcpy(countryReplacement + 1, &country32, sizeof(country32));
    memcpy(provinceReplacement + 1, &province32, sizeof(province32));

    const bool country = PatchBytes(imageBase, kEventCountryGateRva, countryExpected,
                                    countryReplacement, sizeof(countryReplacement), "fire_on_time");
    const bool province = PatchBytes(imageBase, kEventProvinceGateRva, provinceExpected,
                                     provinceReplacement, sizeof(provinceReplacement), "fire_on_time");
    if (country != province && g_log) {
        g_log("fire_on_time: partial install (country=%u province=%u); the native gate stays on the failed side",
              static_cast<unsigned>(country), static_cast<unsigned>(province));
    }
    return country || province;
}

bool InstallMissingModifierGuard(uintptr_t imageBase) {
    if (!imageBase) return false;
    g_gameImageBase = imageBase;
    g_v2dllModifierDeleteAsm = imageBase + kOperatorDeleteRva;
    g_v2dllAddProvinceTooltipOriginal = imageBase + kEffectAddProvinceTooltipRva;
    g_v2dllAddCountryTooltipOriginal = imageBase + kEffectAddCountryTooltipRva;
    g_v2dllRemoveProvinceTooltipOriginal = imageBase + kEffectRemoveProvinceTooltipRva;
    g_v2dllRemoveCountryTooltipOriginal = imageBase + kEffectRemoveCountryTooltipRva;
    g_v2dllCountryModifierTriggerTooltipOriginal = imageBase + kTriggerHasCountryModifierTooltipRva;
    g_v2dllProvinceModifierTriggerTooltipOriginal = imageBase + kTriggerHasProvinceModifierTooltipRva;
    g_v2dllAddModifierInitOriginal =
        reinterpret_cast<EffectAddInitFn>(imageBase + kEffectAddModifierInitRva);
    g_v2dllRemoveModifierInitOriginal =
        reinterpret_cast<EffectRemoveInitFn>(imageBase + kEffectRemoveModifierInitRva);

    // Parse-time diagnostics: log the missing modifier name while the script
    // context still holds it (the engine only keeps the resolved ID).
    const bool addProvinceInit = PatchVtableAbsolute(
        imageBase, kEffectAddProvinceVtRva + kEffectInitSlot,
        imageBase + kEffectAddModifierInitRva,
        reinterpret_cast<uintptr_t>(&v2dll_AddProvinceModifierInitThunk),
        "add_province_modifier_init");
    const bool addCountryInit = PatchVtableAbsolute(
        imageBase, kEffectAddCountryVtRva + kEffectInitSlot,
        imageBase + kEffectAddModifierInitRva,
        reinterpret_cast<uintptr_t>(&v2dll_AddCountryModifierInitThunk),
        "add_country_modifier_init");
    const bool removeProvinceInit = PatchVtableAbsolute(
        imageBase, kEffectRemoveProvinceVtRva + kEffectRemoveInitSlot,
        imageBase + kEffectRemoveModifierInitRva,
        reinterpret_cast<uintptr_t>(&v2dll_RemoveProvinceModifierInitThunk),
        "remove_province_modifier_init");
    const bool removeCountryInit = PatchVtableAbsolute(
        imageBase, kEffectRemoveCountryVtRva + kEffectRemoveInitSlot,
        imageBase + kEffectRemoveModifierInitRva,
        reinterpret_cast<uintptr_t>(&v2dll_RemoveCountryModifierInitThunk),
        "remove_country_modifier_init");

    const bool addProvince = PatchVtableAbsolute(
        imageBase, kEffectAddProvinceVtRva + kEffectTooltipSlot, g_v2dllAddProvinceTooltipOriginal,
        reinterpret_cast<uintptr_t>(&v2dll_AddProvinceModifierTooltipGuard), "add_province_modifier");
    const bool addCountry = PatchVtableAbsolute(
        imageBase, kEffectAddCountryVtRva + kEffectTooltipSlot, g_v2dllAddCountryTooltipOriginal,
        reinterpret_cast<uintptr_t>(&v2dll_AddCountryModifierTooltipGuard), "add_country_modifier");
    const bool removeProvince = PatchVtableAbsolute(
        imageBase, kEffectRemoveProvinceVtRva + kEffectTooltipSlot, g_v2dllRemoveProvinceTooltipOriginal,
        reinterpret_cast<uintptr_t>(&v2dll_RemoveProvinceModifierTooltipGuard), "remove_province_modifier");
    const bool removeCountry = PatchVtableAbsolute(
        imageBase, kEffectRemoveCountryVtRva + kEffectTooltipSlot, g_v2dllRemoveCountryTooltipOriginal,
        reinterpret_cast<uintptr_t>(&v2dll_RemoveCountryModifierTooltipGuard), "remove_country_modifier");
    const bool hasCountry = PatchVtableAbsolute(
        imageBase, kTriggerHasCountryModifierVtRva + kTriggerTooltipSlot,
        g_v2dllCountryModifierTriggerTooltipOriginal,
        reinterpret_cast<uintptr_t>(&v2dll_CountryModifierTriggerTooltipGuard), "has_country_modifier");
    const bool hasProvince = PatchVtableAbsolute(
        imageBase, kTriggerHasProvinceModifierVtRva + kTriggerTooltipSlot,
        g_v2dllProvinceModifierTriggerTooltipOriginal,
        reinterpret_cast<uintptr_t>(&v2dll_ProvinceModifierTriggerTooltipGuard), "has_province_modifier");
    if (g_log) {
        g_log("guard_missing_modifiers: slots add_province=%u add_country=%u remove_province=%u "
              "remove_country=%u has_country=%u has_province=%u; parse_hooks "
              "add_province=%u add_country=%u remove_province=%u remove_country=%u",
              static_cast<unsigned>(addProvince), static_cast<unsigned>(addCountry),
              static_cast<unsigned>(removeProvince), static_cast<unsigned>(removeCountry),
              static_cast<unsigned>(hasCountry), static_cast<unsigned>(hasProvince),
              static_cast<unsigned>(addProvinceInit), static_cast<unsigned>(addCountryInit),
              static_cast<unsigned>(removeProvinceInit), static_cast<unsigned>(removeCountryInit));
    }
    return addProvince || addCountry || removeProvince || removeCountry || hasCountry || hasProvince;
}

// stable_checksum: make the map/cache/time contribution to the lobby checksum a
// no-op and force the four-letter checksum string that the lobby exchanges to
// AAAA. The first patch zeroes EAX so the following ADD [EDI+0x10],EAX keeps
// the rest of InitializeHistoryDatabase intact. The second patch replaces the
// encoder's MOV EDI,[EAX+0x10] / ADD EDI,[EAX+0xc] with XOR EDI,EDI + NOPs, so
// the real file checksum is still computed and logged but every player sends
// the same string.
bool InstallStableLobbyChecksum(uintptr_t imageBase) {
    if (!imageBase) return false;
    static const unsigned char timeExpected[5] = {0xE8, 0xBA, 0x1F, 0x3A, 0x00};
    static const unsigned char timeReplacement[5] = {0x31, 0xC0, 0x90, 0x90, 0x90};
    static const unsigned char stringExpected[6] = {0x8B, 0x78, 0x10, 0x03, 0x78, 0x0C};
    static const unsigned char stringReplacement[6] = {0x31, 0xFF, 0x90, 0x90, 0x90, 0x90};
    if (memcmp(reinterpret_cast<const void*>(imageBase + kLobbyChecksumTimeCallRva),
               timeExpected, sizeof(timeExpected)) != 0 ||
        memcmp(reinterpret_cast<const void*>(imageBase + kLobbyChecksumStringRva),
               stringExpected, sizeof(stringExpected)) != 0) {
        if (g_log) {
            g_log("stable_checksum: one or both guarded sites differ; both patches "
                  "left inactive");
        }
        return false;
    }
    const bool timeIgnored = PatchBytes(imageBase, kLobbyChecksumTimeCallRva,
                                        timeExpected, timeReplacement,
                                        sizeof(timeExpected), "stable_checksum");
    bool stringStable = false;
    if (timeIgnored) {
        stringStable = PatchBytes(imageBase, kLobbyChecksumStringRva,
                                  stringExpected, stringReplacement,
                                  sizeof(stringExpected), "stable_checksum_string");
    }
    if (timeIgnored && !stringStable) {
        PatchBytes(imageBase, kLobbyChecksumTimeCallRva, timeReplacement,
                   timeExpected, sizeof(timeReplacement), "stable_checksum_rollback");
    }
    if (g_log) {
        g_log("stable_checksum: map/cache/time patch=%u checksum-string patch=%u; "
              "the lobby shows AAAA while the real file checksum is still computed",
              static_cast<unsigned>(timeIgnored), static_cast<unsigned>(stringStable));
    }
    return timeIgnored && stringStable;
}

// host_only_kick: legacy engine std::string (24 bytes, short-string optimised).
struct LegacyEngineString {
    char buffer[16];
    uint32_t size;
    uint32_t capacity;
};

void InitLegacyEngineString(LegacyEngineString* value, const char* text) {
    value->size = 0;
    value->capacity = 15;
    value->buffer[0] = '\0';
    if (!text) return;
    size_t length = strlen(text);
    if (length > 15) length = 15;
    memcpy(value->buffer, text, length);
    value->buffer[length] = '\0';
    value->size = static_cast<uint32_t>(length);
}

using GetControlByNameFn = void* (__fastcall*)(void* window, void* unusedEdx,
                                                const LegacyEngineString* name);
// CEU3Button / CEU3CheckBox: slot +0x34 is Show() and +0x38 is Hide(). Both set
// the base CControl visible byte at +0x4F (the render gate at 0x9A3CCC reads
// it), so the flag is the authority and the virtual calls keep the rest of the
// control state consistent.
using ShowHideControlFn = void (__fastcall*)(void* control);

// auto_rehost: FUN_00675A80 is __thiscall(path, app): ECX is the legacy engine
// std::string with the save path and the app/game object is the stack argument.
using SaveGameFn = void (__thiscall*)(LegacyEngineString* path, void* app);
using PlayerLostQuitFn = void (__fastcall*)(void* window);
using AddressToStringFn = LegacyEngineString* (__thiscall*)(
    LegacyEngineString* dest, uint32_t a, uint32_t b, uint32_t c, uint32_t d);

// Defined below, next to the rehost entry point; polled from the game update
// hook (Ctrl+Alt+R).
void RehostPollHotkey();

// Defined next to the rehost helpers; a control is heap allocated, so only its
// vtable lives inside the image and the object itself needs a commit check.
bool RehostReadableBytes(const void* address, SIZE_T bytes);

// True when `value` lies inside the game image. GUI control objects are heap
// allocated, so this is used for their vtables and for function pointers.
bool LooksLikeGameAddress(uintptr_t value) {
    return g_gameImageBase != 0 && value >= g_gameImageBase &&
           value < g_gameImageBase + kGameImageSpan;
}

bool LooksLikeGamePointer(const void* pointer) {
    return LooksLikeGameAddress(reinterpret_cast<uintptr_t>(pointer));
}

// True when `value` lies inside the executable .text section. Virtual calls must
// be validated with this, not with LooksLikeGameAddress: the latter also accepts
// .rdata/.data, so a garbage slot that happens to hold a table entry inside the
// image (for example RVA 0xAE7EE6, which is a relocation table) used to pass the
// check and crash with `eip` pointing into .rdata.
constexpr uint32_t kTextStartRva = 0x1000;               // VA 0x00401000
constexpr uint32_t kTextEndRva = 0x889200;               // VA 0x00C89200

bool LooksLikeCodeAddress(uintptr_t value) {
    if (g_gameImageBase == 0) return false;
    const uintptr_t rva = value - g_gameImageBase;
    return value >= g_gameImageBase && rva >= kTextStartRva && rva < kTextEndRva;
}

// Look a child control up by name. Window/control objects (chat_window, player
// rows, player_lost_window) expose children through vtable+0x34; vtable+0x40 is
// the edit-box getter and only finds things like lobby_chat_edit. The menubar
// UI manager uses vtable+0x6C for child windows. All are called with the legacy
// string on the stack.
//
// The getters are type-specific on CFixedWindow (player_entry and
// short_player_entry): +0x38 button (guiButtonType), +0x3c text, +0x40 edit,
// +0x44 icon, +0x48 checkbox. Native code fetches "minishield_strikeout" with
// +0x44 and "shield" with +0x48 (FUN_0064F850), which is why +0x48 never found
// the v2dll_kick guiButtonType. +0x34 is the create-or-find variant: it walks
// the control managers and faults while a row is still being built, so it must
// not be used from the row hook.
void* FindNamedControl(void* owner, uint32_t getControlSlot, const char* name) {
    if (!owner || !name) return nullptr;
    void** vtable = *reinterpret_cast<void***>(owner);
    if (!vtable || !LooksLikeGamePointer(vtable)) return nullptr;
    const GetControlByNameFn getControl = reinterpret_cast<GetControlByNameFn>(
        vtable[getControlSlot / sizeof(void*)]);
    if (!getControl ||
        !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getControl))) {
        return nullptr;
    }
    LegacyEngineString controlName;
    InitLegacyEngineString(&controlName, name);
    // Borrow the full immutable name during this synchronous lookup; never free it.
    const size_t length = strlen(name);
    if (length >= 16 && length <= UINT32_MAX) {
        memcpy(controlName.buffer, &name, sizeof(name));
        controlName.size = static_cast<uint32_t>(length);
        controlName.capacity = controlName.size;
    }
    __try {
        return getControl(owner, nullptr, &controlName);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// True when `control` looks like a live GUI control: readable, with a vtable
// inside the game image whose first slot is code. It rejects the garbage EAX a
// void getter (Show/Hide) leaves behind, so a wrong vtable slot cannot make the
// row walk register a callback on a bogus pointer.
bool LooksLikeGuiControl(const void* control) {
    if (!control || !RehostReadableBytes(control, 0x58)) return false;
    void** vtable = *reinterpret_cast<void***>(const_cast<void*>(control));
    if (!vtable || !LooksLikeGamePointer(vtable)) return false;
    return LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(vtable[0]));
}

// player_entry / short_player_entry are CFixedWindow objects, so the button is
// fetched with +0x38. The other type getters are tried as a fallback in case
// the layout of another row template differs, and +0x34 (the generic
// create-or-find used by the native lobby code) is the last resort: it faults
// while a row is still half-built, but FindNamedControl guards the call. Returns
// the first control that validates and reports the slot that found it.
void* FindRowControl(void* owner, const char* name, uint32_t* usedSlot) {
    static const uint32_t kRowControlSlots[] = {0x38, 0x40, 0x48, 0x44, 0x3c, 0x34};
    if (usedSlot) *usedSlot = 0;
    if (!owner || !name) return nullptr;
    for (size_t i = 0; i < sizeof(kRowControlSlots) / sizeof(kRowControlSlots[0]); ++i) {
        void* control = FindNamedControl(owner, kRowControlSlots[i], name);
        if (control && LooksLikeGuiControl(control)) {
            if (usedSlot) *usedSlot = kRowControlSlots[i];
            return control;
        }
    }
    return nullptr;
}

// Show() or hide a GUI control. CEU3Button (vtable 0x00E08BEC) and CEU3CheckBox
// (vtable 0x00E08B24) implement +0x34 as Show (`+0x4F = 1`) and +0x38 as Hide
// (`+0x4F = 0`). The visible byte at +0x4F is what the render gate (0x9A3CCC)
// reads, so it is always written. The virtual is only called for those two exact
// vtables: any other control (or a half-built one) would run an unrelated slot
// and, in the worst case, jump into .rdata.
constexpr uint32_t kButtonVtableRva = 0xA08BEC;   // VA 0x00E08BEC CEU3Button
constexpr uint32_t kCheckBoxVtableRva = 0xA08B24; // VA 0x00E08B24 CEU3CheckBox

void SetControlVisibleInternal(void* control, bool visible, bool notifyParent) {
    if (!control || !RehostReadableBytes(control, kControlVisibleOffset + 4)) return;
    void** vtable = *reinterpret_cast<void***>(control);
    if (!vtable || !LooksLikeGamePointer(vtable)) return;
    const uintptr_t vtableValue = reinterpret_cast<uintptr_t>(vtable);
    const bool knownButton = notifyParent &&
        (vtableValue == g_gameImageBase + kButtonVtableRva ||
         vtableValue == g_gameImageBase + kCheckBoxVtableRva);
    const uint32_t slot = visible ? kControlShowSlot : kControlHideSlot;
    const ShowHideControlFn change = knownButton
        ? reinterpret_cast<ShowHideControlFn>(vtable[slot / sizeof(void*)])
        : nullptr;
    __try {
        if (change && LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(change))) {
            change(control);
        }
        *reinterpret_cast<unsigned char*>(
            static_cast<char*>(control) + kControlVisibleOffset) = visible ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // A half-built row control: leave it alone, the next rebuild retries.
    }
}

bool SetCheckBoxCheckedInternal(void* control, bool checked) {
    if (!control || !g_gameImageBase ||
        !RehostReadableBytes(control, kCheckBoxCheckedOffset + sizeof(uint32_t))) {
        return false;
    }
    void** vtable = *reinterpret_cast<void***>(control);
    if (!vtable ||
        reinterpret_cast<uintptr_t>(vtable) != g_gameImageBase + kCheckBoxVtableRva) {
        return false;
    }
    using GetCheckedFn = bool (__thiscall*)(void*);
    const GetCheckedFn getChecked = reinterpret_cast<GetCheckedFn>(
        vtable[kCheckBoxGetCheckedSlot / sizeof(void*)]);
    if (!getChecked || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getChecked))) {
        return false;
    }
    __try {
        const bool current = getChecked(control);
        if (current != checked) {
            // The native GetChecked virtual reads this state field.
            *reinterpret_cast<unsigned char*>(
                static_cast<char*>(control) + kCheckBoxCheckedOffset) = checked ? 1 : 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

// notifyParent = false writes only the visible byte. The row kick buttons use
// it because they are toggled from inside the engine's own row rebuild
// (FUN_0064F850 hook): Show()/Hide() notify the parent window
// (`[control+0xA0]->vtable[0x34]`), which re-enters the layout code while the
// row list is being walked. The render gate (0x9A3CCC) reads +0x4F directly, so
// the byte alone is enough to draw or hide the button.
void SetControlVisible(void* control, bool visible) {
    SetControlVisibleInternal(control, visible, true);
}

// True when `delegate` is already in the control's listener list. The listener
// at control+0x54 is {vtable, head, tail, count} and each node is
// {delegate, prev, next}. Re-adding the same delegate would call the handler
// twice, which would send the kick event twice.
bool ControlHasListener(void* control, const void* delegate) {
    if (!control || !delegate || !RehostReadableBytes(control, kControlListenerOffset + 0x10)) {
        return false;
    }
    void* listener = static_cast<char*>(control) + kControlListenerOffset;
    __try {
        void* node = *reinterpret_cast<void**>(
            static_cast<char*>(listener) + kControlListenerHeadOffset);
        int guard = 0;
        while (node && guard++ < 64) {
            if (!RehostReadableBytes(node, 0x10)) return false;
            if (*reinterpret_cast<void**>(node) == delegate) return true;
            node = *reinterpret_cast<void**>(
                static_cast<char*>(node) + kControlListenerNodeNextOffset);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return false;
}

void RegisterGuiCallback(void* control, GuiCallbackDelegate* delegate) {
    if (!control || !delegate || !RehostReadableBytes(control, kControlListenerOffset + 0x10)) {
        return;
    }
    // The listener is an object embedded at control+0x54: its vtable pointer is
    // stored there and the engine passes control+0x54 itself in ECX. The native
    // registration (FUN_00648CC0 / FUN_0064F850) does
    // `lea 0x54(%control),%ecx; mov (%ecx),%eax; mov 4(%eax),%eax; push delegate`.
    void* listener = static_cast<char*>(control) + kControlListenerOffset;
    void** listenerVtable = *reinterpret_cast<void***>(listener);
    if (!listenerVtable || !LooksLikeGamePointer(listenerVtable)) return;
    const AddGuiListenerFn addListener = reinterpret_cast<AddGuiListenerFn>(
        listenerVtable[kControlListenerAddSlot / sizeof(void*)]);
    if (!addListener ||
        !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(addListener))) {
        return;
    }
    __try {
        addListener(listener, nullptr, delegate);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Same as SetControlVisible: a row that is still being built is skipped.
    }
}

// FUN_007580E0 takes the frontend screen manager in EAX and the target screen
// index in EDI, with no stack arguments. This thunk lets C++ call it without
// guessing the compiler's register allocation.
extern "C" __declspec(naked) void v2dll_GotoFrontendScreenThunk() {
    __asm {
        push edi
        mov eax, [esp + 8]   // manager (first __cdecl argument; +4 is the return address)
        mov edi, [esp + 12]  // target screen index
        call dword ptr [g_gotoFrontendScreenTarget]
        pop edi
        ret
    }
}

// Microsoft SEH guards: a fault inside a native frontend handler must never take
// the whole game down while the rehost automation drives the menus. Every helper
// below only uses POD locals, which __try requires; the function pointers are
// resolved before the guarded block so the __try bodies stay trivial.
bool RehostCallGotoScreen(void* manager, int index) {
    typedef void (__cdecl* GotoFn)(void*, int);
    GotoFn fn = reinterpret_cast<GotoFn>(&v2dll_GotoFrontendScreenThunk);
    __try {
        fn(manager, index);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

// Calls one of the __thiscall MP-menu handlers (host prepare/confirm, join
// prepare/confirm) that take the screen object in ECX.
bool RehostCallMenuAction(uintptr_t target, void* menu) {
    typedef void (__thiscall* ActionFn)(void*);
    ActionFn fn = reinterpret_cast<ActionFn>(target);
    __try {
        fn(menu);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

bool RehostCallLobbyPlay(uintptr_t target, void* lobby) {
    typedef void (__thiscall* PlayFn)(void*);
    PlayFn fn = reinterpret_cast<PlayFn>(target);
    __try {
        fn(lobby);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

const char* RehostStageName(RehostStage stage) {
    switch (stage) {
    case kRehostIdle: return "idle";
    case kRehostHostWaitFrontend: return "host:wait-frontend";
    case kRehostHostGoMpMenu: return "host:go-mp-menu";
    case kRehostHostWaitMpMenu: return "host:wait-mp-menu";
    case kRehostHostWaitDialog: return "host:wait-dialog";
    case kRehostHostWaitLobby: return "host:wait-lobby";
    case kRehostHostWaitClients: return "host:wait-clients";
    case kRehostClientDelay: return "client:delay";
    case kRehostClientGoMpMenu: return "client:go-mp-menu";
    case kRehostClientWaitMpMenu: return "client:wait-mp-menu";
    case kRehostClientWaitDialog: return "client:wait-dialog";
    case kRehostClientWaitLobby: return "client:wait-lobby";
    case kRehostDone: return "done";
    }
    return "?";
}

void RehostSetStage(RehostStage stage, const char* detail) {
    InterlockedExchange(&g_rehostStage, static_cast<LONG>(stage));
    g_rehostStageTick = GetTickCount();
    if (g_log) {
        HostJoinLog("rehost: stage=%s%s%s", RehostStageName(stage),
              (detail && *detail) ? " " : "", detail ? detail : "");
    }
}

// While the host leaves the session, the game-object update must not raise the
// single-player main-menu flag (0x1D21): its landless-country check runs before
// the 0x1D22 test, so raising it makes the rehost land on the title screen
// instead of the multiplayer frontend. The instruction is rewritten for the
// duration of the host flow and restored when the frontend appears or the flow
// gives up.
bool RehostSetLandlessMenuPatch(bool enable) {
    if (!g_gameImageBase) return false;
    static const unsigned char original[7] = {
        0xC6, 0x83, 0x21, 0x1D, 0x00, 0x00, 0x01};
    static const unsigned char neutralized[7] = {
        0xC6, 0x83, 0x21, 0x1D, 0x00, 0x00, 0x00};
    const LONG active = InterlockedCompareExchange(&g_rehostLandlessPatchActive, 0, 0);
    if (enable) {
        if (active) return true;
        if (!PatchBytes(g_gameImageBase, kLandlessCountryMenuFlagRva, original,
                        neutralized, sizeof(neutralized), "rehost_frontend_flag")) {
            if (g_log) {
                HostJoinLog("rehost: could not neutralise the 0x1D21 landless-country "
                      "check at RVA 0x%06X; the host may land on the single-player "
                      "menu", kLandlessCountryMenuFlagRva);
            }
            return false;
        }
        InterlockedExchange(&g_rehostLandlessPatchActive, 1);
        if (g_log) {
            HostJoinLog("rehost: neutralised the 0x1D21 landless-country check at RVA 0x%06X",
                  kLandlessCountryMenuFlagRva);
        }
        return true;
    }
    if (!active) return true;
    if (!PatchBytes(g_gameImageBase, kLandlessCountryMenuFlagRva, neutralized,
                    original, sizeof(original), "rehost_frontend_flag_restore")) {
        if (g_log) {
            HostJoinLog("rehost: could not restore the 0x1D21 landless-country check at "
                  "RVA 0x%06X", kLandlessCountryMenuFlagRva);
        }
        return false;
    }
    InterlockedExchange(&g_rehostLandlessPatchActive, 0);
    if (g_log) {
        HostJoinLog("rehost: restored the 0x1D21 landless-country check");
    }
    return true;
}

// Every terminal transition goes through here so the temporary 0x1D21 patch is
// always undone, even when the flow gives up or times out.
void RehostFinish(const char* detail) {
    RehostSetLandlessMenuPatch(false);
    RehostSetStage(kRehostDone, detail);
}

void* RehostAppObject() {
    if (!g_gameImageBase) return nullptr;
    return *reinterpret_cast<void**>(g_gameImageBase + kAppGlobalRva);
}

void* RehostCurrentState() {
    void* app = RehostAppObject();
    if (!app) return nullptr;
    return *reinterpret_cast<void**>(static_cast<char*>(app) + kAppStateOffset);
}

bool RehostIsFrontendManager(void* state) {
    if (!state || !g_gameImageBase) return false;
    void** vtable = *reinterpret_cast<void***>(state);
    return vtable == reinterpret_cast<void**>(g_gameImageBase + kFrontendVtableRva);
}

// VirtualQuery-based readability check used before touching native objects.
bool RehostReadableBytes(const void* address, SIZE_T bytes) {
    if (!address || !bytes) return false;
    MEMORY_BASIC_INFORMATION info = {};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT || (info.Protect & PAGE_GUARD) ||
        (info.Protect & PAGE_NOACCESS)) {
        return false;
    }
    const uintptr_t start = reinterpret_cast<uintptr_t>(address);
    const uintptr_t end =
        reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
    return end >= start && (end - start) >= bytes;
}

// A screen object pointer is only usable when the object and its vtable can be
// read and the vtable lives inside the game image (screen objects are heap
// allocated, their vtables are in .rdata). This is what stops a bad +0x74C
// rebuild from crashing inside FUN_007580E0.
bool RehostScreenUsable(void* screen) {
    if (!screen || !g_gameImageBase) return false;
    if (!RehostReadableBytes(screen, 0x10)) return false;
    void** vtable = *reinterpret_cast<void***>(screen);
    if (!vtable) return false;
    const uintptr_t vt = reinterpret_cast<uintptr_t>(vtable);
    return vt >= g_gameImageBase && vt < g_gameImageBase + 0x2000000;
}

// The array of eight screen pointers that FUN_007580E0 reads from
// manager+0x74C (begin +0x74C, end +0x750, capacity +0x754: a std::vector that
// the frontend builder fills through operator=). It is only accepted when the
// whole array is readable and every entry looks like a screen object.
// The std::vector at +0x6C4 holds the same eight pointers but it is the
// builder's own vector: pointing +0x74C at its buffer would make FUN_00757140
// delete the screens twice, so it is never written.
void** RehostScreens(void* manager) {
    if (!manager) return nullptr;
    void** screens = *reinterpret_cast<void***>(
        static_cast<char*>(manager) + kFrontendScreensOffset);
    if (!RehostReadableBytes(screens, kFrontendScreenCount * sizeof(void*))) {
        return nullptr;
    }
    return screens;
}

// Same eight pointers, but read from the builder vector. Read-only fallback for
// looking up a screen object when the native array is not usable yet.
void** RehostScreensFallback(void* manager) {
    if (!manager) return nullptr;
    void** begin = *reinterpret_cast<void***>(
        static_cast<char*>(manager) + kFrontendScreenVectorOffset);
    void** end = *reinterpret_cast<void***>(
        static_cast<char*>(manager) + kFrontendScreenVectorOffset + sizeof(void*));
    if (!begin || !end || end <= begin) return nullptr;
    const size_t bytes = static_cast<size_t>(
        reinterpret_cast<uintptr_t>(end) - reinterpret_cast<uintptr_t>(begin));
    if (bytes < kFrontendScreenCount * sizeof(void*) || bytes > 0x200) return nullptr;
    if (!RehostReadableBytes(begin, bytes)) return nullptr;
    return begin;
}

// Minimal "the frontend manager is real" gate used before the first screen
// transition: only the native array and the current screen must be readable.
bool RehostScreensReady(void* manager) {
    void** screens = RehostScreens(manager);
    if (!screens) return false;
    const int index = *reinterpret_cast<int*>(
        static_cast<char*>(manager) + kFrontendIndexOffset);
    if (index < 0 || index >= kFrontendScreenCount) return false;
    return RehostScreenUsable(screens[index]);
}

// "Frontend ready" gate: the native array must exist and the main-menu (0) and
// multiplayer-menu (4) entries must be real screen objects. Individual nulls in
// other slots are tolerated because FUN_007580E0 only touches the current and
// the target screen, both of which RehostGotoScreen validates on its own.
bool RehostScreensUsable(void* manager) {
    void** screens = RehostScreens(manager);
    if (!screens) return false;
    if (!RehostScreenUsable(screens[0])) return false;
    if (!RehostScreenUsable(screens[kMpFrontendScreen])) return false;
    for (int i = 0; i < kFrontendScreenCount; ++i) {
        if (screens[i] && !RehostScreenUsable(screens[i])) return false;
    }
    return true;
}

int RehostScreenIndex(void* manager) {
    if (!manager) return -1;
    return *reinterpret_cast<int*>(static_cast<char*>(manager) + kFrontendIndexOffset);
}

void* RehostGetScreen(void* manager, int index) {
    if (index < 0 || index >= kFrontendScreenCount) return nullptr;
    void** screens = RehostScreens(manager);
    if (screens && RehostScreenUsable(screens[index])) return screens[index];
    // Read-only fallback: the builder vector holds the same pointers. This is
    // only used for diagnostics/lookups, never to drive FUN_007580E0.
    void** fallback = RehostScreensFallback(manager);
    if (fallback) {
        void* candidate = fallback[index];
        if (candidate) return candidate;
    }
    return nullptr;
}

bool RehostGotoScreen(void* manager, int index) {
    if (!manager || !g_gotoFrontendScreenTarget) return false;
    if (index < 0 || index >= kFrontendScreenCount) return false;
    void** screens = RehostScreens(manager);
    if (!screens) {
        if (g_log) {
            HostJoinLog("rehost: manager 0x%08X has no screen array at +0x74C yet; "
                  "cannot switch to screen %d",
                  static_cast<unsigned>(reinterpret_cast<uintptr_t>(manager)), index);
        }
        return false;
    }
    if (!RehostScreenUsable(screens[index])) {
        if (g_log) {
            HostJoinLog("rehost: screen %d pointer 0x%08X is not usable; not switching",
                  index,
                  static_cast<unsigned>(reinterpret_cast<uintptr_t>(screens[index])));
        }
        return false;
    }
    const int current = RehostScreenIndex(manager);
    if (current < 0 || current >= kFrontendScreenCount ||
        !RehostScreenUsable(screens[current])) {
        if (g_log) {
            HostJoinLog("rehost: current screen index %d is not usable; forcing 0 before "
                  "switching to screen %d",
                  current, index);
        }
        *reinterpret_cast<int*>(static_cast<char*>(manager) + kFrontendIndexOffset) = 0;
        if (!RehostScreenUsable(screens[0])) {
            if (g_log) {
                HostJoinLog("rehost: screen 0 is not usable either; giving up on the "
                      "screen transition");
            }
            return false;
        }
    }
    if (!RehostCallGotoScreen(manager, index)) {
        if (g_log) {
            HostJoinLog("rehost: native screen transition to %d faulted; aborting", index);
        }
        return false;
    }
    return true;
}

// CMetaserverInterface (the object that owns the Host/Join button, the 0x260
// session and the CEU3GameLauncher) is stored as `interface+8` at screen+0x14
// by the frontend builder (FUN_0075A5xx: `mov 0x6C4(manager) -> screens[0];
// mov metaserver+8 -> [screens[0]+0x14]`). Walk the screen array and accept the
// first object whose vtable is exactly CMetaserverInterface, so a stale or
// unrelated pointer can never be used.
void* RehostMetaServer(void* manager) {
    if (!manager || !g_gameImageBase) return nullptr;
    void** screens = RehostScreens(manager);
    if (!screens) screens = RehostScreensFallback(manager);
    if (!screens) return nullptr;
    const uintptr_t expectedVtable = g_gameImageBase + kMetaServerVtableRva;
    for (int i = 0; i < kFrontendScreenCount; ++i) {
        void* screen = screens[i];
        if (!screen || !RehostReadableBytes(screen, kMetaServerInterfaceOffset + 8)) {
            continue;
        }
        void* iface = *reinterpret_cast<void**>(
            static_cast<char*>(screen) + kMetaServerInterfaceOffset);
        if (!iface) continue;
        void* candidate = static_cast<char*>(iface) - 8;
        if (!RehostReadableBytes(candidate, kMetaServerHostingFlagOffset + 8)) continue;
        void** vtable = *reinterpret_cast<void***>(candidate);
        if (reinterpret_cast<uintptr_t>(vtable) != expectedVtable) continue;
        return candidate;
    }
    return nullptr;
}

// Press the real Host button: force the dialog mode to 4 and call
// CMetaserverInterface::vtable[0] (FUN_007A6910) with the interface in ECX,
// exactly like the dialog's OK does. That creates the 0x260 session, sets
// netmgr+0x130 and builds the launcher, so the lobby is populated by the engine
// itself instead of by the plugin's manual session bridge.
bool RehostCallMetaServerHost(void* manager) {
    void* meta = RehostMetaServer(manager);
    if (!meta) {
        if (g_log) {
            HostJoinLog("rehost: CMetaserverInterface not found; falling back to the old "
                        "host-confirm path");
        }
        return false;
    }
    void* dialog = *reinterpret_cast<void**>(
        static_cast<char*>(meta) + kMetaServerDialogOffset);
    if (!dialog ||
        !RehostReadableBytes(static_cast<char*>(dialog) + kMetaServerDialogModeOffset,
                             sizeof(int))) {
        if (g_log) {
            HostJoinLog("rehost: metaserver=0x%08X but its host dialog (+0x%X) is null; "
                        "the MP menu is not ready",
                        static_cast<unsigned>(reinterpret_cast<uintptr_t>(meta)),
                        kMetaServerDialogOffset);
        }
        return false;
    }
    void** vtable = *reinterpret_cast<void***>(meta);
    if (!vtable) return false;
    const HostButtonFn host = reinterpret_cast<HostButtonFn>(vtable[0]);
    if (!host || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(host))) {
        if (g_log) {
            HostJoinLog("rehost: metaserver vtable[0] is not code; host button not pressed");
        }
        return false;
    }
    const int oldMode = *reinterpret_cast<int*>(
        static_cast<char*>(dialog) + kMetaServerDialogModeOffset);
    *reinterpret_cast<int*>(
        static_cast<char*>(dialog) + kMetaServerDialogModeOffset) = kMetaServerHostMode;
    bool called = false;
    __try {
        host(meta);
        called = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        called = false;
    }
    *reinterpret_cast<int*>(
        static_cast<char*>(dialog) + kMetaServerDialogModeOffset) = oldMode;
    if (g_log) {
        HostJoinLog("rehost: pressed the native Host button (metaserver=0x%08X "
                    "dialog=0x%08X mode %d->%d) ok=%u",
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(meta)),
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(dialog)),
                    oldMode, kMetaServerHostMode, called ? 1u : 0u);
    }
    return called;
}

// The host's 0x18D start command (session+0x1B8) is what FUN_00772300 (Play)
// dereferences. FUN_007A86E0 builds it when the interface is not already marked
// as hosting (+0x3C4 == 0), so clear that byte for the call, restore it and
// verify that +0x1B8 became non-null. Everything is guarded: a half-built
// dialog must never take the host down.
bool RehostBuildSessionStartCommand(void* manager, void* session) {
    if (!manager || !session || !g_gameImageBase) return false;
    void* meta = RehostMetaServer(manager);
    if (!meta) return false;
    if (!RehostReadableBytes(static_cast<char*>(meta) + kMetaServerSessionOffset,
                             sizeof(void*))) {
        return false;
    }
    if (*reinterpret_cast<void**>(
            static_cast<char*>(meta) + kMetaServerSessionOffset) != session) {
        if (g_log) {
            HostJoinLog("rehost: metaserver session (+0x%X) is not the lobby session; "
                        "start command not built", kMetaServerSessionOffset);
        }
        return false;
    }
    void* control = *reinterpret_cast<void**>(
        static_cast<char*>(meta) + kMetaServerControlOffset);
    void* sessionOwner = *reinterpret_cast<void**>(
        static_cast<char*>(session) + 0x38);
    if (!control || !sessionOwner ||
        !RehostReadableBytes(control, 8) ||
        !RehostReadableBytes(sessionOwner, 8)) {
        if (g_log) {
            HostJoinLog("rehost: metaserver start needs its dialog control (+0x%X) and "
                        "the session owner (+0x38); both must be live",
                        kMetaServerControlOffset);
        }
        return false;
    }
    const StartCommandFn build = reinterpret_cast<StartCommandFn>(
        g_gameImageBase + kMetaServerStartRva);
    if (!LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(build))) return false;
    unsigned char* hosting = reinterpret_cast<unsigned char*>(
        static_cast<char*>(meta) + kMetaServerHostingFlagOffset);
    const unsigned char oldHosting = *hosting;
    *hosting = 0;
    bool called = false;
    __try {
        build(meta, meta);
        called = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        called = false;
    }
    *hosting = oldHosting;
    void* command = nullptr;
    if (RehostReadableBytes(static_cast<char*>(session) + kSessionStartCommandOffset,
                            sizeof(void*))) {
        command = *reinterpret_cast<void**>(
            static_cast<char*>(session) + kSessionStartCommandOffset);
    }
    if (g_log) {
        HostJoinLog("rehost: native start-command builder ok=%u session+0x%X=0x%08X",
                    called ? 1u : 0u, kSessionStartCommandOffset,
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(command)));
    }
    return command != nullptr;
}

// The lobby screen is CGameSetup; +0x04 is its owner (the CFrontEnd manager),
// set by the constructor. The manager's vtable+0x100 is the netmgr getter
// (FUN_007549F0 -> [manager+0x1E8]).
void* RehostNetMgr(void* lobby) {
    if (!lobby || !g_gameImageBase || !RehostReadableBytes(lobby, 8)) return nullptr;
    void* manager = *reinterpret_cast<void**>(
        static_cast<char*>(lobby) + kLobbyOwnerOffset);
    if (!manager || !RehostReadableBytes(manager, 4)) return nullptr;
    void** vtable = *reinterpret_cast<void***>(manager);
    if (!vtable || !LooksLikeGamePointer(vtable)) return nullptr;
    const GetNetworkObjectFn getNetMgr = reinterpret_cast<GetNetworkObjectFn>(
        vtable[0x100 / sizeof(void*)]);
    if (!getNetMgr ||
        !LooksLikeGameAddress(reinterpret_cast<uintptr_t>(getNetMgr))) {
        return nullptr;
    }
    void* netmgr = nullptr;
    __try {
        netmgr = getNetMgr(manager);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    if (!netmgr || !RehostReadableBytes(netmgr, 0x170)) return nullptr;
    return netmgr;
}

// Replace a legacy engine string through the engine's own assignment so a heap
// buffer from a previous host is freed instead of leaked.
void RehostSetString(void* object, uint32_t offset, const char* text) {
    if (!object || !text || !g_gameImageBase) return;
    if (!RehostReadableBytes(static_cast<char*>(object) + offset,
                             sizeof(LegacyEngineString))) {
        return;
    }
    using StringAssignFn = void* (__thiscall*)(LegacyEngineString* dest,
                                               const char* src, size_t length);
    const StringAssignFn assign = reinterpret_cast<StringAssignFn>(
        g_gameImageBase + kStringAssignRva);
    if (!LooksLikeGameAddress(reinterpret_cast<uintptr_t>(assign))) return;
    __try {
        assign(reinterpret_cast<LegacyEngineString*>(
                   static_cast<char*>(object) + offset),
               text, strlen(text));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

const char* RehostLegacyStringText(const LegacyEngineString* value) {
    if (!value) return "";
    if (value->capacity > 15) {
        const char* heap = *reinterpret_cast<const char* const*>(value->buffer);
        return heap ? heap : "";
    }
    return value->buffer;
}

// Diagnostic: the direct-join dialog defaults to the address stored in the
// address book at +0x6C. If that is empty after the session ended, the client
// cannot reconnect automatically, so log it clearly.
void RehostLogJoinAddress() {
    if (!g_gameImageBase || !g_log) return;
    const AddressBookFn getBook =
        reinterpret_cast<AddressBookFn>(g_gameImageBase + kAddressBookRva);
    void* book = getBook ? getBook() : nullptr;
    if (!book) return;
    const uint32_t* address = reinterpret_cast<const uint32_t*>(
        static_cast<const char*>(book) + kAddressBookAddressOffset);
    LegacyEngineString text;
    InitLegacyEngineString(&text, "");
    const AddressToStringFn toString = reinterpret_cast<AddressToStringFn>(
        g_gameImageBase + kAddressToStringRva);
    if (toString) toString(&text, address[0], address[1], address[2], address[3]);
    const char* lastEntered = RehostLegacyStringText(
        reinterpret_cast<const LegacyEngineString*>(
            static_cast<const char*>(book) + kAddressBookLastEnteredOffset));
    HostJoinLog("rehost: auto-join address='%s' last_entered='%s'",
          RehostLegacyStringText(&text), lastEntered);
}

bool RehostNameMatchesSave(const char* text) {
    if (!text || !*text) return false;
    const char* base = text;
    for (const char* p = text; *p; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    return _stricmp(base, "r.v2") == 0 || _stricmp(base, "r") == 0;
}

// The lobby save list is the `save_games_list` listbox inside the
// `save_games` window of the CGameSetup screen (interface/lobby.gui). Its item
// node is {item, prev, next, flag}; the 0x88-byte item keeps the control at
// +0x20 and the name legacy string at +0x28.
void* RehostFindSaveControl(void* lobby, bool* matchedExact) {
    if (matchedExact) *matchedExact = false;
    if (!lobby || !g_gameImageBase) return nullptr;
    void* ui = *reinterpret_cast<void**>(static_cast<char*>(lobby) + kLobbyUiManagerOffset);
    if (!ui) return nullptr;
    void* window = FindNamedControl(ui, kLobbyGetWindowSlot, "save_games");
    void* listbox = window
        ? FindNamedControl(window, kLobbyGetListSlot, "save_games_list")
        : nullptr;
    if (!listbox) {
        // Older .gui layouts only expose the player list; fall back so a missing
        // save list does not abort the rehost.
        window = FindNamedControl(ui, kLobbyGetWindowSlot, "multiplayer");
        listbox = window
            ? FindNamedControl(window, kLobbyGetListSlot, "multiplayer_list")
            : nullptr;
    }
    if (!listbox) return nullptr;
    void** vtable = *reinterpret_cast<void***>(listbox);
    if (!vtable || !LooksLikeGamePointer(vtable)) return nullptr;
    const ListboxHeadFn headFn = reinterpret_cast<ListboxHeadFn>(
        vtable[kListboxHeadSlot / sizeof(void*)]);
    if (!headFn) return nullptr;
    void* head = nullptr;
    __try {
        head = headFn(listbox, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    if (!head || !RehostReadableBytes(head, sizeof(void*))) return nullptr;
    void* node = *reinterpret_cast<void**>(head);
    void* firstControl = nullptr;
    int guard = 0;
    while (node && guard++ < 512) {
        if (!RehostReadableBytes(node, 0x10)) break;
        void* item = *reinterpret_cast<void**>(node);
        if (item && RehostReadableBytes(item, kListItemNameOffset + sizeof(LegacyEngineString))) {
            void* control = *reinterpret_cast<void**>(
                static_cast<char*>(item) + kListItemControlOffset);
            const char* text = RehostLegacyStringText(
                reinterpret_cast<const LegacyEngineString*>(
                    static_cast<char*>(item) + kListItemNameOffset));
            if (control && !firstControl) firstControl = control;
            if (control && RehostNameMatchesSave(text)) {
                if (matchedExact) *matchedExact = true;
                return control;
            }
        }
        node = *reinterpret_cast<void**>(static_cast<char*>(node) + kListNodeNextOffset);
    }
    return firstControl;
}

// The save is not taken from the listbox at play time: FUN_00772300 reads the
// path from netmgr+0x150 and the name from netmgr+0x134. Those fields are
// normally filled by the MP frontend's Host button (CMetaserverInterface), so
// the rehost writes them itself. The list item is still selected for the UI and
// logged, but a missing list is not fatal.
bool RehostSelectSave(void* lobby) {
    if (!g_gameImageBase) return false;
    bool exact = false;
    void* control = RehostFindSaveControl(lobby, &exact);
    if (control) {
        if (g_log) {
            HostJoinLog("rehost: lobby save list has the %s item (control 0x%08X)",
                  exact ? "r.v2" : "first available",
                  static_cast<unsigned>(reinterpret_cast<uintptr_t>(control)));
        }
    } else if (g_log) {
        HostJoinLog("rehost: lobby save list not found; the path is written to "
                    "netmgr+0x150 directly");
    }
    // The selected-item text the lobby displays.
    RehostSetString(lobby, 0x5D4, "r.v2");
    return true;
}

bool RehostFileExists(const char* path) {
    const DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// The active mod directory as CSettings stores it ("Performance +", not
// "mod/Performance +"). Empty when no mod is active. FUN_0040B410 returns a copy
// of exactly this string.
const char* ActiveModDirectory() {
    if (!g_gameImageBase) return nullptr;
    void* settings = *reinterpret_cast<void**>(g_gameImageBase + kSettingsGlobalRva);
    if (!settings ||
        !RehostReadableBytes(settings,
                             kSettingsModDirOffset + sizeof(LegacyEngineString))) {
        return nullptr;
    }
    const LegacyEngineString* stored = reinterpret_cast<const LegacyEngineString*>(
        static_cast<const char*>(settings) + kSettingsModDirOffset);
    const char* text = nullptr;
    __try {
        text = RehostLegacyStringText(stored);
        if (text && !RehostReadableBytes(text, 1)) text = nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        text = nullptr;
    }
    return (text && text[0]) ? text : nullptr;
}

// Build the path the engine itself uses for saves. FUN_00675870 (save) and
// FillSaveList (0x76C0A0) both produce "mod/<moddir>/save games/" while a mod is
// active and "save games/" otherwise, so the rehost must follow the same rule or
// it writes the save where the game never looks for it.
void ResolveRehostSavePath() {
    char folder[MAX_PATH] = {};
    const char* modDir = ActiveModDirectory();
    if (modDir && modDir[0]) {
        _snprintf_s(folder, sizeof(folder), _TRUNCATE, "mod/%s/save games", modDir);
    } else if (g_modFolderPath[0]) {
        size_t length = strlen(g_modFolderPath);
        while (length > 0 &&
               (g_modFolderPath[length - 1] == '\\' || g_modFolderPath[length - 1] == '/')) {
            --length;
        }
        _snprintf_s(folder, sizeof(folder), _TRUNCATE, "%.*s/save games",
                    static_cast<int>(length), g_modFolderPath);
    } else {
        _snprintf_s(folder, sizeof(folder), _TRUNCATE, "save games");
    }
    _snprintf_s(g_rehostSavePath, sizeof(g_rehostSavePath), _TRUNCATE,
                "%s/%s", folder, kRehostSaveName);
    _snprintf_s(g_rehostSaveName, sizeof(g_rehostSaveName), _TRUNCATE,
                "%s", kRehostSaveName);
}

// Copy the newest *.v2 in `directory` to the rehost path. `r.v2` itself is
// ignored so a stale seed from a previous run does not win.
bool RehostSeedFromDirectory(const char* directory) {
    if (!directory || !directory[0]) return false;
    char pattern[MAX_PATH] = {};
    _snprintf_s(pattern, sizeof(pattern), _TRUNCATE, "%s\\*.v2", directory);
    WIN32_FIND_DATAA data = {};
    HANDLE find = FindFirstFileA(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return false;
    char newest[MAX_PATH] = {};
    uint64_t newestTime = 0;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (_stricmp(data.cFileName, kRehostSaveName) == 0) continue;
        const uint64_t stamp =
            (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
            data.ftLastWriteTime.dwLowDateTime;
        if (stamp >= newestTime) {
            newestTime = stamp;
            _snprintf_s(newest, sizeof(newest), _TRUNCATE, "%s\\%s",
                        directory, data.cFileName);
        }
    } while (FindNextFileA(find, &data));
    FindClose(find);
    if (!newest[0]) return false;
    if (!CopyFileA(newest, g_rehostSavePath, TRUE)) return false;
    if (g_log) {
        HostJoinLog("auto_rehost: copied '%s' to '%s' so the startup save scan lists it",
              newest, g_rehostSavePath);
    }
    return true;
}

// V2Mod_Init runs before the startup save scan, so seed the rehost save with the
// newest existing save to make sure the lobby list contains a selectable item;
// the host overwrites the file when it presses Rehost. The mod's own save folder
// is searched first because that is where the engine keeps its saves.
void PrepareRehostSaveCopy() {
    if (!g_autoRehost) return;
    ResolveRehostSavePath();
    char saveDir[MAX_PATH] = {};
    _snprintf_s(saveDir, sizeof(saveDir), _TRUNCATE, "%s", g_rehostSavePath);
    char* slash = strrchr(saveDir, '/');
    if (!slash) slash = strrchr(saveDir, '\\');
    if (slash) *slash = '\0';
    if (saveDir[0]) CreateDirectoryA(saveDir, nullptr);
    if (RehostFileExists(g_rehostSavePath)) {
        if (g_log) {
            HostJoinLog("auto_rehost: '%s' already exists; the host overwrites it on Rehost",
                  g_rehostSavePath);
        }
        return;
    }
    const char* modDir = ActiveModDirectory();
    if (g_log) {
        HostJoinLog("auto_rehost: active mod='%s' api modFolder='%s' save path='%s'",
              modDir ? modDir : "", g_modFolderPath, g_rehostSavePath);
    }
    if (RehostSeedFromDirectory(saveDir)) return;
    if (_stricmp(saveDir, "save games") != 0 &&
        RehostSeedFromDirectory("save games")) {
        return;
    }
    char exePath[MAX_PATH] = {};
    char exeSaveDir[MAX_PATH] = {};
    char exeModPattern[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, exePath, MAX_PATH)) {
        char* exeSlash = strrchr(exePath, '\\');
        if (!exeSlash) exeSlash = strrchr(exePath, '/');
        if (exeSlash) {
            *exeSlash = '\0';
            _snprintf_s(exeSaveDir, sizeof(exeSaveDir), _TRUNCATE,
                        "%s\\save games", exePath);
            _snprintf_s(exeModPattern, sizeof(exeModPattern), _TRUNCATE,
                        "%s\\mod\\*", exePath);
            if (RehostSeedFromDirectory(exeSaveDir)) return;
        }
    }
    // Last resort: every installed mod's save folder. The launcher may be
    // started from a different working directory than the exe, so both roots are
    // scanned.
    const char* modRoots[2] = { "mod\\*", exeModPattern };
    for (int r = 0; r < 2; ++r) {
        if (!modRoots[r] || !modRoots[r][0]) continue;
        WIN32_FIND_DATAA data = {};
        HANDLE find = FindFirstFileA(modRoots[r], &data);
        if (find == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (data.cFileName[0] == '.') continue;
            char folder[MAX_PATH] = {};
            const char* prefix = (r == 0) ? "mod" : "";
            if (prefix[0]) {
                _snprintf_s(folder, sizeof(folder), _TRUNCATE, "%s\\%s\\save games",
                            prefix, data.cFileName);
            } else {
                char* exeSlash = strrchr(exeModPattern, '\\');
                if (exeSlash) *exeSlash = '\0';
                _snprintf_s(folder, sizeof(folder), _TRUNCATE, "%s\\%s\\save games",
                            exeModPattern, data.cFileName);
            }
            if (RehostSeedFromDirectory(folder)) {
                FindClose(find);
                return;
            }
        } while (FindNextFileA(find, &data));
        FindClose(find);
    }
    if (g_log) {
        HostJoinLog("auto_rehost: no .v2 save found to seed '%s'; save once before rehosting",
              g_rehostSavePath);
    }
}

// The lobby activation (FUN_0076B4B0) copies netmgr+0x130 into lobby+0x5C0 and
// does not check it for null. Pressing the real Host button (mode 4) sets
// netmgr+0x130 to the 0x260 session, so the lobby is populated by the engine.
// Only when that field is still null does the plugin copy the session from
// netmgr+0x12C, and the save path is always written before the activation so
// the host and the clients agree on the file.
bool RehostPrepareLobbySession(void* lobby) {
    if (!lobby || !g_gameImageBase) return false;
    if (!RehostReadableBytes(lobby, kLobbySessionOffset + sizeof(void*))) return false;
    void* netmgr = RehostNetMgr(lobby);
    void* lobbySession = *reinterpret_cast<void**>(
        static_cast<char*>(lobby) + kLobbySessionOffset);
    void* netSession = nullptr;
    void* netLobbySession = nullptr;
    if (netmgr) {
        netSession = *reinterpret_cast<void**>(
            static_cast<char*>(netmgr) + kNetMgrSessionOffset);
        netLobbySession = *reinterpret_cast<void**>(
            static_cast<char*>(netmgr) + kNetMgrLobbySessionOffset);
    }
    static volatile LONG loggedMissing = 0;
    if (!lobbySession && g_log && InterlockedIncrement(&loggedMissing) == 1) {
        HostJoinLog("rehost: lobby=0x%08X lobby+0x5C0=0x%08X netmgr=0x%08X "
                    "netmgr+0x12C=0x%08X netmgr+0x130=0x%08X",
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(lobby)),
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(lobbySession)),
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(netmgr)),
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(netSession)),
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(netLobbySession)));
    }
    if (!netmgr) return lobbySession != nullptr;
    if (!netLobbySession && netSession) {
        *reinterpret_cast<void**>(
            static_cast<char*>(netmgr) + kNetMgrLobbySessionOffset) = netSession;
        netLobbySession = netSession;
        if (g_log) {
            HostJoinLog("rehost: netmgr+0x130 was null; copied netmgr+0x12C=0x%08X",
                        static_cast<unsigned>(reinterpret_cast<uintptr_t>(netSession)));
        }
    }
    ResolveRehostSavePath();
    RehostSetString(netmgr, kNetMgrSavePathOffset, g_rehostSavePath);
    RehostSetString(netmgr, kNetMgrSaveNameOffset, g_rehostSaveName);
    if (lobbySession) return true;
    if (!netLobbySession) {
        if (g_log) {
            HostJoinLog("rehost: netmgr+0x130 is still null; the lobby cannot start");
        }
        return false;
    }
    using LobbyActivateFn = void (__fastcall*)(void* lobby, void* unusedEdx);
    const LobbyActivateFn activate = reinterpret_cast<LobbyActivateFn>(
        g_gameImageBase + kLobbyActivateRva);
    __try {
        activate(lobby, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (g_log) HostJoinLog("rehost: lobby activation faulted; using the session directly");
    }
    lobbySession = *reinterpret_cast<void**>(
        static_cast<char*>(lobby) + kLobbySessionOffset);
    if (!lobbySession) {
        // +0x130 is the 0x260 session the host flow created; +0x12C is the
        // CFrontEnd::SetSession object and does not own +0x1B8/+0x38, so it is
        // never used as the lobby session.
        *reinterpret_cast<void**>(
            static_cast<char*>(lobby) + kLobbySessionOffset) = netLobbySession;
        lobbySession = netLobbySession;
        if (g_log) {
            HostJoinLog("rehost: forced lobby+0x5C0 = netmgr+0x130=0x%08X",
                        static_cast<unsigned>(reinterpret_cast<uintptr_t>(netLobbySession)));
        }
    }
    return lobbySession != nullptr;
}

// Called once per frontend frame (after the native update). The host is armed
// by the Rehost button; a client is armed automatically when it returns from a
// session in which it was a client and the host has just left.
void RehostTickFrontend(void* manager) {
    if (!manager || !g_gameImageBase) return;
    // The hooks also carry clean_state_on_menu; the rehost flow stays off unless
    // auto_rehost is enabled.
    if (!g_autoRehost) return;
    const DWORD now = GetTickCount();
    const RehostStage stage =
        static_cast<RehostStage>(InterlockedCompareExchange(&g_rehostStage, 0, 0));
    if (stage == kRehostIdle) {
        // Only the vanilla network session-end path sets 0x1D22 on the game
        // object (0x6553BD). A player quitting to the menu does not, so this
        // flag distinguishes "the host left" from "I left on purpose".
        if (InterlockedCompareExchange(&g_rehostClientSessionEnded, 1, 1) == 1 &&
            InterlockedCompareExchange(&g_rehostLastMode, 2, 2) == 2 &&
            (now - g_rehostLastGameTick) <= kFrontendClientArmWindowMs) {
            InterlockedExchange(&g_rehostClientSessionEnded, 0);
            InterlockedExchange(&g_rehostWasInGame, 0);
            InterlockedExchange(&g_rehostFrontendRequested, 0);
            InterlockedExchange(&g_rehostFrontendRequests, 0);
            InterlockedExchange(&g_rehostMainMenuLogged, 0);
            g_rehostSettleCounter = 0;
            g_rehostStartTick = now;
            g_rehostLastLoggedManager = nullptr;
            g_rehostLastLoggedScreen = -1;
            RehostSetStage(kRehostClientDelay,
                           "host left; waiting before auto-join");
            if (g_log) {
                HostJoinLog("rehost: client detected the host left; auto-join in %u ms",
                      g_rehostClientJoinDelayMs);
            }
            RehostLogJoinAddress();
        }
        return;
    }
    if (stage == kRehostDone) return;
    if (g_rehostStartTick && (now - g_rehostStartTick) > g_rehostTimeoutMs) {
        if (g_log) {
            HostJoinLog("rehost: timeout after %u ms in stage %s; giving up",
                  g_rehostTimeoutMs, RehostStageName(stage));
        }
        RehostFinish("timeout");
        return;
    }
    if (!RehostIsFrontendManager(manager)) return;
    // The multiplayer frontend is active, so the game-object update will not run
    // again in this session: the temporary 0x1D21 patch is no longer needed.
    RehostSetLandlessMenuPatch(false);
    void** screens = RehostScreens(manager);
    const int index = RehostScreenIndex(manager);
    if (g_log && (manager != g_rehostLastLoggedManager || index != g_rehostLastLoggedScreen)) {
        void** rawScreens = *reinterpret_cast<void***>(
            static_cast<char*>(manager) + kFrontendScreensOffset);
        void** vectorBase = *reinterpret_cast<void***>(
            static_cast<char*>(manager) + kFrontendScreenVectorOffset);
        const int activeIndex = *reinterpret_cast<int*>(
            static_cast<char*>(manager) + kFrontendActiveIndexOffset);
        HostJoinLog("rehost: frontend manager=0x%08X screens=0x%08X vector=0x%08X "
              "index=%d active=%d usable=%d stage=%s",
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(manager)),
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(rawScreens)),
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(vectorBase)),
              index, activeIndex, RehostScreensUsable(manager) ? 1 : 0,
              RehostStageName(stage));
        g_rehostLastLoggedManager = manager;
        g_rehostLastLoggedScreen = index;
    }
    switch (stage) {
    case kRehostHostWaitFrontend:
        if (RehostScreensReady(manager) &&
            (now - g_rehostStageTick) >= kRehostFrontendSettleMs) {
            RehostSetStage(kRehostHostGoMpMenu, "frontend ready");
        }
        break;
    case kRehostHostGoMpMenu:
        if (!RehostGotoScreen(manager, static_cast<int>(kMpFrontendScreen))) {
            RehostFinish("cannot open the multiplayer menu");
            break;
        }
        RehostSetStage(kRehostHostWaitMpMenu, "opened multiplayer menu");
        break;
    case kRehostHostWaitMpMenu:
        if (screens && index == static_cast<int>(kMpFrontendScreen)) {
            void* menu = RehostGetScreen(manager, static_cast<int>(kMpFrontendScreen));
            if (menu) {
                // The real Host button (CMetaserverInterface::vtable[0], mode 4)
                // creates the session, netmgr+0x130 and the launcher exactly like
                // the vanilla dialog OK. FUN_00764B30/FUN_00767C30 are dead code
                // in 3.05, so they are only a fallback.
                if (RehostCallMetaServerHost(manager)) {
                    InterlockedExchange(&g_rehostNativeHostPressed, 1);
                    RehostSetStage(kRehostHostWaitLobby,
                                   "native host button pressed; waiting for the lobby");
                } else if (!RehostCallMenuAction(g_gameImageBase + kMpHostPrepareRva, menu)) {
                    RehostFinish("host prepare handler faulted");
                    break;
                } else {
                    RehostSetStage(kRehostHostWaitDialog, "host dialog prepared");
                }
            }
        }
        break;
    case kRehostHostWaitDialog:
        if ((now - g_rehostStageTick) >= kRehostDialogSettleMs) {
            void* menu = RehostGetScreen(manager, static_cast<int>(kMpFrontendScreen));
            if (menu) {
                if (!RehostCallMenuAction(g_gameImageBase + kMpHostConfirmRva, menu)) {
                    RehostFinish("host confirm handler faulted");
                    break;
                }
                RehostSetStage(kRehostHostWaitLobby,
                               "host confirmed; waiting for the lobby");
            }
        }
        break;
    case kRehostHostWaitLobby:
        if (screens && index == static_cast<int>(kLobbyScreen)) {
            void* lobby = RehostGetScreen(manager, static_cast<int>(kLobbyScreen));
            if (lobby && RehostPrepareLobbySession(lobby)) {
                RehostSelectSave(lobby);
                RehostSetStage(kRehostHostWaitClients,
                               "lobby session ready; waiting for clients");
                if (g_log) {
                    HostJoinLog("rehost: host lobby ready; starting the game in %u ms",
                          g_rehostHostLobbyWaitMs);
                }
            } else if (InterlockedIncrement(&g_rehostLobbySessionLogged) == 1 && g_log) {
                HostJoinLog("rehost: the lobby is open but its session is not ready yet; "
                            "retrying every frame");
            }
        } else if (screens && (now - g_rehostStageTick) >= kRehostLobbyNavFallbackMs) {
            // The native chain (Host button -> launcher -> FUN_007A73B0) normally
            // opens the lobby by itself. When it does not, navigate directly so
            // the state machine does not stall on the multiplayer menu.
            if (g_log && InterlockedIncrement(&g_rehostLobbyNavLogged) == 1) {
                HostJoinLog("rehost: the game stayed on screen %d after the host button; "
                            "opening the lobby directly", index);
            }
            if (!RehostGotoScreen(manager, static_cast<int>(kLobbyScreen))) {
                RehostFinish("cannot open the lobby after hosting");
            }
        }
        break;
    case kRehostHostWaitClients:
        if ((now - g_rehostStageTick) >= g_rehostHostLobbyWaitMs) {
            void* lobby = RehostGetScreen(manager, static_cast<int>(kLobbyScreen));
            void* session = lobby
                ? *reinterpret_cast<void**>(static_cast<char*>(lobby) + kLobbySessionOffset)
                : nullptr;
            if (!lobby || !session) {
                RehostFinish("lobby disappeared before the host could play");
                break;
            }
            // FUN_00772300 dereferences [[lobby+0x5C0]+0x1B8] without a null
            // check. A null +0x1B8 was the "play handler faulted" crash, so the
            // command is built first and Play is never called without it.
            void* command = RehostReadableBytes(
                    static_cast<char*>(session) + kSessionStartCommandOffset, sizeof(void*))
                ? *reinterpret_cast<void**>(
                      static_cast<char*>(session) + kSessionStartCommandOffset)
                : nullptr;
            if (!command) {
                RehostBuildSessionStartCommand(manager, session);
                command = RehostReadableBytes(
                        static_cast<char*>(session) + kSessionStartCommandOffset,
                        sizeof(void*))
                    ? *reinterpret_cast<void**>(
                          static_cast<char*>(session) + kSessionStartCommandOffset)
                    : nullptr;
            }
            if (!command) {
                // Stay in the lobby instead of crashing. The native play button
                // remains usable and the tick retries on the next frame.
                if (InterlockedIncrement(&g_rehostPlayMissingLogged) == 1 && g_log) {
                    HostJoinLog("rehost: session+0x%X is null, so Play is not called; the host "
                                "stays in the lobby (press Start once). Retrying each frame",
                                kSessionStartCommandOffset);
                }
                break;
            }
            // The save's draw counter is not part of the save; realign the generator from the
            // host's vector on the first comparison so the reloaded game starts in sync.
            cp::features::request_sync_realign();
            if (!RehostCallLobbyPlay(g_gameImageBase + kLobbyPlayRva, lobby)) {
                RehostFinish("play handler faulted");
                break;
            }
            RehostFinish("host started the game");
        }
        break;
    case kRehostClientDelay:
        if ((now - g_rehostStageTick) >= g_rehostClientJoinDelayMs) {
            RehostSetStage(kRehostClientGoMpMenu, "client delay elapsed");
        }
        break;
    case kRehostClientGoMpMenu:
        if (!RehostGotoScreen(manager, static_cast<int>(kMpFrontendScreen))) {
            RehostFinish("cannot open the multiplayer menu");
            break;
        }
        RehostSetStage(kRehostClientWaitMpMenu, "client opened multiplayer menu");
        break;
    case kRehostClientWaitMpMenu:
        if (screens && index == static_cast<int>(kMpFrontendScreen)) {
            void* menu = RehostGetScreen(manager, static_cast<int>(kMpFrontendScreen));
            if (menu) {
                if (!RehostCallMenuAction(g_gameImageBase + kMpJoinDialogRva, menu)) {
                    RehostFinish("join dialog handler faulted");
                    break;
                }
                RehostSetStage(kRehostClientWaitDialog, "join dialog prepared");
            }
        }
        break;
    case kRehostClientWaitDialog:
        if ((now - g_rehostStageTick) >= kRehostDialogSettleMs) {
            void* menu = RehostGetScreen(manager, static_cast<int>(kMpFrontendScreen));
            if (menu) {
                if (!RehostCallMenuAction(g_gameImageBase + kMpJoinConfirmRva, menu)) {
                    RehostFinish("join confirm handler faulted");
                    break;
                }
                RehostSetStage(kRehostClientWaitLobby,
                               "client confirmed; waiting for the lobby");
            }
        }
        break;
    case kRehostClientWaitLobby:
        if (screens && index == static_cast<int>(kLobbyScreen)) {
            void* lobby = RehostGetScreen(manager, static_cast<int>(kLobbyScreen));
            if (lobby && *reinterpret_cast<void**>(
                    static_cast<char*>(lobby) + kLobbySessionOffset)) {
                // Arm the early RNG realign for this client's first daily comparison (see sync_check).
                cp::features::request_sync_realign();
                RehostFinish("client joined the host lobby");
                if (g_log) {
                    HostJoinLog("rehost: client joined the host lobby; waiting for the host to start");
                }
            }
        }
        break;
    default:
        break;
    }
}

// Game-object per-frame hook. Records the session mode before the native update
// runs, and while the host (or a client that received the host-left order) is
// returning to the frontend forces the multiplayer return flag (0x1D22) instead
// of the main-menu flag (0x1D21).
void __fastcall v2dll_GameUpdateHook(void* self, void* edx, int arg) {
    if (g_gameImageBase) {
        // A new session re-arms the automatic rehost: after the host starts the
        // reloaded game (or a client joins it) the previous run is over.
        if (InterlockedCompareExchange(&g_rehostStage, 0, 0) ==
            static_cast<LONG>(kRehostDone)) {
            InterlockedExchange(&g_rehostStage, static_cast<LONG>(kRehostIdle));
            InterlockedExchange(&g_rehostFrontendRequested, 0);
            // The previous rehost is over: allow the button/shortcut again.
            InterlockedExchange(&g_rehostRequested, 0);
            InterlockedExchange(&g_rehostClientBlockedLogged, 0);
            // A new session means the previous host-left order is finished.
            InterlockedExchange(&g_rehostClientSessionEnded, 0);
        }
        InterlockedExchange(&g_rehostWasInGame, 1);
        // A game is running: the next return to a menu must clean the state the
        // engine leaves behind (see CleanGameStateOnMenu).
        InterlockedExchange(&g_menuCleanupArmed, 1);
        InterlockedExchange(&g_menuCleanupDone, 0);
        const int mode = *reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva);
        if (mode != static_cast<int>(InterlockedCompareExchange(&g_rehostLastMode, 0, 0))) {
            HostJoinLog("hostjoin: session role changed to %d (%s)", mode,
                        mode == 1 ? "host" : mode == 2 ? "client" : "not in a session");
        }
        InterlockedExchange(&g_rehostLastMode, mode);
        g_rehostLastGameTick = GetTickCount();
        // 0x1D22 is raised by the vanilla multiplayer session-end branch
        // (0x6553BD) when the host disappears. Clients only auto-join when it
        // is set, so quitting to the menu on purpose is not overridden. The
        // marker above already latched the value; only ever raise the flag here
        // so a native transition that clears 0x1D22 cannot cancel the order.
        if (mode == 2 && self &&
            *reinterpret_cast<char*>(static_cast<char*>(self) +
                                     kReturnToFrontendFlagOffset)) {
            InterlockedExchange(&g_rehostClientSessionEnded, 1);
        }
        const RehostStage stage =
            static_cast<RehostStage>(InterlockedCompareExchange(&g_rehostStage, 0, 0));
        if (self && stage == kRehostHostWaitFrontend) {
            // Give the session a few frames to flush the "player lost"
            // notifications before the network is torn down, otherwise the
            // clients never learn that the host left.
            if (g_rehostSettleCounter > 0) {
                --g_rehostSettleCounter;
                if (g_rehostSettleCounter == 0 && g_log) {
                    HostJoinLog("rehost: quit notifications flushed; requesting the "
                          "multiplayer frontend");
                }
            } else if (InterlockedCompareExchange(
                           &g_rehostFrontendRequested, 0, 0) == 0 ||
                       (GetTickCount() - g_rehostLastFrontendRequestTick) >= 1500) {
                // If this hook is still running the game object still exists,
                // so the previous request did not switch the app state; asking
                // again is safe. Each retry is logged and bounded.
                const LONG attempts =
                    InterlockedIncrement(&g_rehostFrontendRequests);
                if (attempts <= 6) {
                    // The landless-country check in the native update would set
                    // 0x1D21 again, and 0x1D21 is tested before 0x1D22.
                    RehostSetLandlessMenuPatch(true);
                    *reinterpret_cast<char*>(static_cast<char*>(self) +
                                             kReturnToMenuFlagOffset) = 0;
                    *reinterpret_cast<char*>(static_cast<char*>(self) +
                                             kReturnToFrontendFlagOffset) = 1;
                    InterlockedExchange(&g_rehostFrontendRequested, 1);
                    g_rehostLastFrontendRequestTick = GetTickCount();
                    if (g_log) {
                        HostJoinLog("rehost: requested the multiplayer frontend "
                              "(attempt %ld: 0x1D21=0, 0x1D22=1)", attempts);
                    }
                } else if (attempts == 7) {
                    if (g_log) {
                        HostJoinLog("rehost: the game object is still updating after 6 "
                              "frontend requests; giving up");
                    }
                    RehostFinish("could not leave the game");
                }
            }
        }
        // Client side of the same order: the host pressed Rehost, saved and left,
        // and the native teardown told every client the session ended. Send this
        // client back to the multiplayer frontend without saving anything, so it
        // reaches the menu/lobby like the host instead of staying paused on the
        // player-lost dialog.
        if (self && stage == kRehostIdle && mode == 2 && g_autoRehost &&
            InterlockedCompareExchange(&g_rehostClientSessionEnded, 0, 0) == 1) {
            if (g_rehostSettleCounter > 0) {
                --g_rehostSettleCounter;
                if (g_rehostSettleCounter == 0) {
                    HostJoinLog("rehost: client leaving the game for the menu (no save)");
                }
            } else if (InterlockedCompareExchange(
                           &g_rehostFrontendRequested, 0, 0) == 0 ||
                       (GetTickCount() - g_rehostLastFrontendRequestTick) >= 1500) {
                const LONG attempts = InterlockedIncrement(&g_rehostFrontendRequests);
                if (attempts <= 6) {
                    // Same 0x1D21/0x1D22 pair the host uses; the client never
                    // calls the save handler, it only returns to the frontend.
                    RehostSetLandlessMenuPatch(true);
                    *reinterpret_cast<char*>(static_cast<char*>(self) +
                                             kReturnToMenuFlagOffset) = 0;
                    *reinterpret_cast<char*>(static_cast<char*>(self) +
                                             kReturnToFrontendFlagOffset) = 1;
                    InterlockedExchange(&g_rehostFrontendRequested, 1);
                    g_rehostLastFrontendRequestTick = GetTickCount();
                    HostJoinLog("rehost: client requested the multiplayer frontend "
                                "(attempt %ld: 0x1D21=0, 0x1D22=1, no save)", attempts);
                } else if (attempts == 7) {
                    HostJoinLog("rehost: the client game object is still updating after 6 "
                                "frontend requests; giving up");
                    RehostFinish("client could not leave the game");
                }
            }
        }
    }
    if (g_originalGameUpdate) g_originalGameUpdate(self, edx, arg);
    // After the native update, so the shortcut works from the pause menu too and
    // never interleaves with the game's own input handling.
    RehostPollHotkey();
}

// Return-to-menu cleanup. The engine keeps CWorld (and with it every country,
// province, pop and army) alive when the player goes back to the main menu: the
// world is created once from the startup path and only destroyed at shutdown.
// The event manager singleton is in the same situation. Once a game has run,
// the first menu frame runs the engine's own world reset (the same function the
// startup path uses: destroy the old world, build a fresh one) and releases the
// event manager exactly like a save load does, so nothing from the finished game
// survives into the next one.
void CleanGameStateOnMenu(const char* where) {
    if (!g_cleanStateOnMenu || !g_gameImageBase) return;
    if (InterlockedCompareExchange(&g_menuCleanupArmed, 0, 0) == 0) return;
    // Never touch the world while a session is still alive: the network
    // teardown owns it until the session is gone.
    if (*reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva) != 0) return;
    if (InterlockedExchange(&g_menuCleanupDone, 1) != 0) return;

    void* manager = *reinterpret_cast<void**>(g_gameImageBase + kEventManagerPtrRva2);
    if (manager) {
        // Null the singleton first: if the destructor faults, nothing points at
        // the freed object and the next load creates a new manager.
        *reinterpret_cast<void**>(g_gameImageBase + kEventManagerPtrRva2) = nullptr;
        __try {
            reinterpret_cast<void(__stdcall*)(void*)>(
                g_gameImageBase + kEventManagerDtorRva)(manager);
            reinterpret_cast<void(__cdecl*)(void*)>(
                g_gameImageBase + kGameFreeRva)(manager);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            if (g_log) {
                HostJoinLog("clean_state_on_menu: releasing the event manager faulted; "
                      "the next load builds a new one");
            }
        }
    }
    __try {
        reinterpret_cast<void(__cdecl*)()>(g_gameImageBase + kWorldResetRva)();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (g_log) {
            HostJoinLog("clean_state_on_menu: the world reset faulted; the old world is kept");
        }
        return;
    }
    if (g_log) {
        HostJoinLog("clean_state_on_menu: %s: the world was rebuilt and the event manager "
              "released (cleanup %ld)", where, InterlockedIncrement(&g_menuCleanupCount));
    }
}

// Single-player main-menu per-frame hook. Hooking it is only a safety net: if
// the rehost lands there instead of the multiplayer frontend, report it once,
// restore the temporary 0x1D21 patch and end the flow cleanly. Without it the
// stage machine would wait on a manager it will never see.
void __fastcall v2dll_MainMenuUpdateHook(void* self, void* edx, int arg) {
    if (g_originalMainMenuUpdate) g_originalMainMenuUpdate(self, edx, arg);
    CleanGameStateOnMenu("main menu");
    const RehostStage stage =
        static_cast<RehostStage>(InterlockedCompareExchange(&g_rehostStage, 0, 0));
    if (stage == kRehostIdle || stage == kRehostDone) return;
    if (InterlockedIncrement(&g_rehostMainMenuLogged) == 1 && g_log) {
        HostJoinLog("rehost: the game landed on the single-player main menu instead of "
              "the multiplayer frontend (stage=%s); aborting the automatic rehost",
              RehostStageName(stage));
    }
    RehostFinish("landed on the single-player main menu");
}

// ---------------------------------------------------------------------------
// lan_scan: UDP discovery for Radmin/Hamachi lobbies.
//
// The vanilla Scan button only asks the metaserver, so direct IP play over
// Radmin/Hamachi cannot list games. The host in the lobby broadcasts a beacon
// with its player/game/checksum/mod; clients on the multiplayer frontend send
// a query and collect the answers. The results are inserted as native
// CSessionConfiguration entries into CMultiplayerMenuView+0x374 right after the
// engine's own merge, so the normal refresh builds the listbox items and the
// normal Join path connects to the address/port in the entry.
// ---------------------------------------------------------------------------

// Defined with the kick code below; reused here to read the local player name.
void CopyPlayerNameForKick(const void* player, char* out, size_t outSize,
                           uint32_t* outLength);

constexpr int kLanMaxEntries = 32;
constexpr int kLanMaxBroadcasts = 32;

struct LanScanEntry {
    char instance[48];
    char player[64];
    char game[128];
    char checksum[16];
    char mod[128];
    char ip[64];
    uint16_t port;
    uint32_t passwordHash;  // 0 = no password
    DWORD lastSeen;
};

LanScanEntry g_lanScanEntries[kLanMaxEntries] = {};
int g_lanScanEntryCount = 0;
SOCKET g_lanScanSocket = INVALID_SOCKET;
bool g_lanScanWsaStarted = false;
bool g_lanScanSocketLogged = false;
bool g_lanScanSocketFailureLogged = false;
bool g_lanScanFaultLogged = false;
DWORD g_lanScanLastSocketAttempt = 0;
DWORD g_lanScanLastQuery = 0;
DWORD g_lanScanLastBeacon = 0;
char g_lanHostPassword[128] = {};
bool g_lanHostPasswordReady = false;
bool g_lanHostDialogWasVisible = false;
bool g_lanHostPasswordFieldLoggedMissing = false;
bool g_lanHostPasswordCheckLoggedFailure = false;
// Host password window loaded from interface/password.gui. The mod's
// temp_frontend.gui cannot remove this file, so the field survives any mod.
void* g_lanPasswordWindow = nullptr;
void* g_lanPasswordWindowEdit = nullptr;
void* g_lanPasswordWindowView = nullptr;
bool g_lanPasswordWindowVisible = false;
bool g_lanHostFallbackPromptShown = false;
// One retry after the engine has created CSettings: the early V2Mod_Init call
// may run before the active mod name is readable. The files are patched on
// disk for the next launch; the current launch uses the overlay/Windows prompt.
volatile LONG g_passwordFilesPatchedAtFrontend = 0;
volatile LONG g_lanPasswordWindowMissingLogged = 0;
char g_lanScanInstance[48] = {};
// Set when the last discovered session expires so the next menu refresh rebuilds
// the engine list once and removes the stale row even if the host stopped
// hosting without the user pressing Scan.
bool g_lanScanForceMerge = false;

// The multiplayer frontend manager is captured every frame. The join gate and
// the beacon need it to reach the metaserver interface without relying on the
// register state of the engine callback that happens to be running.
void* g_frontendManager = nullptr;
// Join prompt state. `g_joinPromptHash` is the beacon hash of the row the user
// clicked; `g_joinPromptView` is the CMultiplayerMenuView to join once the
// password matches.
uint32_t g_joinPromptHash = 0;
void* g_joinPromptView = nullptr;
bool g_joinPromptActive = false;
bool g_joinPromptError = false;
unsigned char* g_joinTrampoline = nullptr;
unsigned char* g_joinConfirmTrampoline = nullptr;
unsigned char* g_directJoinTrampoline = nullptr;
bool g_joinPromptDirect = false;
char g_joinPromptIp[64] = {};
uint16_t g_joinPromptPort = 0;
bool g_directProbePending = false;
void* g_directProbeView = nullptr;
char g_directProbeTyped[64] = {};     // exactly what the user typed
char g_directProbeIp[64] = {};        // resolved dotted IPv4 used for the probe/join
DWORD g_directProbeStarted = 0;
DWORD g_directProbeSent = 0;
using JoinHandlerFn = void (__fastcall*)(void*);
using JoinConfirmFn = void (__fastcall*)(void*);

constexpr int kLanMaxDirectServers = 8;
struct LanScanDirectServer {
    char host[128];
    uint16_t port;
    uint32_t address;  // network byte order, 0 = not resolved
    bool resolved;
};
LanScanDirectServer g_lanDirectServers[kLanMaxDirectServers] = {};
int g_lanDirectServerCount = 0;
bool g_lanDirectLoaded = false;
DWORD g_lanDirectLastResolve = 0;

extern "C" {
volatile LONG g_v2dllLanEntryCount = 0;
volatile LONG g_v2dllLanBranchTake = 0;
uintptr_t g_v2dllLanNotActive = 0;
uintptr_t g_v2dllLanMergeOriginal = 0;
void __cdecl v2dll_MpMergeInsert(void* list);
}

void LanScanEnsureInstance() {
    if (g_lanScanInstance[0]) return;
    _snprintf_s(g_lanScanInstance, sizeof(g_lanScanInstance), _TRUNCATE, "%08lX-%08lX",
                static_cast<unsigned long>(GetTickCount()),
                static_cast<unsigned long>(GetCurrentProcessId()));
}

void LanScanCopyField(char* out, size_t outSize, const char* in) {
    if (!out || outSize == 0) return;
    size_t length = 0;
    for (size_t i = 0; in && in[i] && length + 1 < outSize; ++i) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c < 0x20 || c == 0x7F) c = ' ';
        out[length++] = static_cast<char>(c);
    }
    while (length > 0 && out[length - 1] == ' ') --length;
    out[length] = '\0';
    size_t start = 0;
    while (out[start] == ' ') ++start;
    if (start > 0 && out[start]) {
        memmove(out, out + start, length - start + 1);
    } else if (start > 0) {
        out[0] = '\0';
    }
}

bool LanScanEnsureSocket() {
    if (g_lanScanSocket != INVALID_SOCKET) return true;
    const DWORD now = GetTickCount();
    if (g_lanScanLastSocketAttempt &&
        now - g_lanScanLastSocketAttempt < 5000) {
        return false;
    }
    g_lanScanLastSocketAttempt = now;
    if (!g_lanScanWsaStarted) {
        WSADATA data = {};
        const int error = WSAStartup(MAKEWORD(2, 2), &data);
        if (error != 0) {
            if (!g_lanScanSocketFailureLogged) {
                g_lanScanSocketFailureLogged = true;
                HostJoinLog("lan_scan: Winsock startup failed (%d); discovery stays "
                            "disabled and the game continues normally", error);
            }
            return false;
        }
        g_lanScanWsaStarted = true;
    }
    const SOCKET socketHandle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socketHandle == INVALID_SOCKET) {
        if (!g_lanScanSocketFailureLogged) {
            g_lanScanSocketFailureLogged = true;
            HostJoinLog("lan_scan: UDP socket creation failed (%d); discovery stays "
                        "disabled and the game continues normally", WSAGetLastError());
        }
        return false;
    }
    BOOL enabled = TRUE;
    setsockopt(socketHandle, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&enabled),
               static_cast<int>(sizeof(enabled)));
    setsockopt(socketHandle, SOL_SOCKET, SO_BROADCAST,
               reinterpret_cast<const char*>(&enabled),
               static_cast<int>(sizeof(enabled)));
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(static_cast<u_short>(g_lanScanPort));
    if (bind(socketHandle, reinterpret_cast<const sockaddr*>(&address),
             static_cast<int>(sizeof(address))) == SOCKET_ERROR) {
        const int error = WSAGetLastError();
        closesocket(socketHandle);
        if (!g_lanScanSocketFailureLogged) {
            g_lanScanSocketFailureLogged = true;
            HostJoinLog("lan_scan: UDP %u bind failed (%d); discovery stays disabled "
                        "and the game continues normally",
                        static_cast<unsigned>(g_lanScanPort), error);
        }
        return false;
    }
    u_long nonBlocking = 1;
    if (ioctlsocket(socketHandle, FIONBIO, &nonBlocking) == SOCKET_ERROR) {
        const int error = WSAGetLastError();
        closesocket(socketHandle);
        HostJoinLog("lan_scan: nonblocking socket setup failed (%d); discovery skipped", error);
        return false;
    }
    g_lanScanSocket = socketHandle;
    if (!g_lanScanSocketLogged) {
        g_lanScanSocketLogged = true;
        HostJoinLog("lan_scan: discovery socket bound to UDP %u; broadcasting on every "
                    "local subnet so Radmin/Hamachi adapters are covered",
                    static_cast<unsigned>(g_lanScanPort));
    }
    return true;
}

void LanScanAddBroadcast(uint32_t* list, int* count, uint32_t address) {
    for (int i = 0; i < *count; ++i) {
        if (list[i] == address) return;
    }
    if (*count < kLanMaxBroadcasts) list[(*count)++] = address;
}

void LanScanCollectBroadcasts(uint32_t* list, int* count) {
    *count = 0;
    LanScanAddBroadcast(list, count, htonl(INADDR_BROADCAST));
    LanScanAddBroadcast(list, count, htonl(INADDR_LOOPBACK));
    ULONG size = 16 * 1024;
    PIP_ADAPTER_ADDRESSES addresses =
        reinterpret_cast<PIP_ADAPTER_ADDRESSES>(malloc(size));
    if (!addresses) return;
    ULONG result = GetAdaptersAddresses(
        AF_INET,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
        nullptr, addresses, &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        free(addresses);
        addresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(malloc(size));
        if (!addresses) return;
        result = GetAdaptersAddresses(
            AF_INET,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
            nullptr, addresses, &size);
    }
    if (result == NO_ERROR) {
        for (PIP_ADAPTER_ADDRESSES adapter = addresses; adapter;
             adapter = adapter->Next) {
            if (adapter->OperStatus != IfOperStatusUp) continue;
            for (PIP_ADAPTER_UNICAST_ADDRESS unicast = adapter->FirstUnicastAddress;
                 unicast; unicast = unicast->Next) {
                if (!unicast->Address.lpSockaddr ||
                    unicast->Address.lpSockaddr->sa_family != AF_INET) {
                    continue;
                }
                const sockaddr_in* ipv4 = reinterpret_cast<const sockaddr_in*>(
                    unicast->Address.lpSockaddr);
                const uint32_t host =
                    static_cast<uint32_t>(ntohl(ipv4->sin_addr.s_addr));
                ULONG prefix = unicast->OnLinkPrefixLength;
                if (prefix == 0 || prefix >= 31) continue;
                const uint32_t mask = (prefix == 0)
                    ? 0u
                    : (0xFFFFFFFFu << (32 - prefix));
                const uint32_t broadcast = (host & mask) | ~mask;
                if (broadcast != 0 && broadcast != 0xFFFFFFFFu) {
                    LanScanAddBroadcast(list, count, htonl(broadcast));
                }
            }
        }
    }
    free(addresses);
}

void LanScanSendPacket(const char* message, int length, const sockaddr_in* destination) {
    if (g_lanScanSocket == INVALID_SOCKET || !message || length <= 0) return;
    if (destination) {
        sendto(g_lanScanSocket, message, length, 0,
               reinterpret_cast<const sockaddr*>(destination),
               static_cast<int>(sizeof(*destination)));
        return;
    }
    uint32_t broadcasts[kLanMaxBroadcasts] = {};
    int count = 0;
    LanScanCollectBroadcasts(broadcasts, &count);
    for (int i = 0; i < count; ++i) {
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = broadcasts[i];
        address.sin_port = htons(static_cast<u_short>(g_lanScanPort));
        sendto(g_lanScanSocket, message, length, 0,
               reinterpret_cast<const sockaddr*>(&address),
               static_cast<int>(sizeof(address)));
    }
}

void LanScanSendQuery() {
    char message[160] = {};
    const int length = _snprintf_s(message, sizeof(message), _TRUNCATE,
                                   "V2DLLSCAN\037Q\037%s\n", g_lanScanInstance);
    if (length > 0) LanScanSendPacket(message, length, nullptr);
}

// Create v2dll_direct.ini next to the plugin INI the first time lan_scan runs.
// The example is active but harmless: if the host does not answer the unicast
// query, nothing is added to the list.
void LanScanEnsureDirectIni() {
    if (!g_directIniPath[0]) return;
    if (GetFileAttributesA(g_directIniPath) != INVALID_FILE_ATTRIBUTES) return;
    HANDLE file = CreateFileA(g_directIniPath, GENERIC_WRITE, FILE_SHARE_READ,
                              nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    static const char kDefaultDirectIni[] =
        "; Direct hosts probed by lan_scan.\r\n"
        "; One per line or comma separated. Use host or host:port.\r\n"
        "; The port defaults to lan_scan_port (1639).\r\n"
        "; A host only appears in the list when it answers with a beacon.\r\n"
        "[Direct]\r\n"
        "servers=victoria2.ddns.net\r\n";
    DWORD written = 0;
    WriteFile(file, kDefaultDirectIni,
              static_cast<DWORD>(strlen(kDefaultDirectIni)), &written, nullptr);
    CloseHandle(file);
    HostJoinLog("lan_scan: created direct-host list '%s'", g_directIniPath);
}

void LanScanAddDirectServer(const char* text) {
    if (!text || g_lanDirectServerCount >= kLanMaxDirectServers) return;
    char item[160] = {};
    if (strncpy_s(item, sizeof(item), text, _TRUNCATE) != 0) return;
    char* start = item;
    while (*start == ' ' || *start == '\t') ++start;
    char* end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t' ||
                           end[-1] == '\r' || end[-1] == '\n')) {
        --end;
    }
    *end = '\0';
    if (!start[0] || start[0] == ';' || start[0] == '#') return;
    uint16_t port = static_cast<uint16_t>(g_lanScanPort);
    char* colon = strrchr(start, ':');
    if (colon) {
        const int parsed = atoi(colon + 1);
        if (parsed > 0 && parsed <= 65535) {
            port = static_cast<uint16_t>(parsed);
            *colon = '\0';
        }
    }
    if (!start[0]) return;
    for (int i = 0; i < g_lanDirectServerCount; ++i) {
        if (g_lanDirectServers[i].port == port &&
            _stricmp(g_lanDirectServers[i].host, start) == 0) {
            return;
        }
    }
    LanScanDirectServer& server = g_lanDirectServers[g_lanDirectServerCount++];
    strncpy_s(server.host, sizeof(server.host), start, _TRUNCATE);
    server.port = port;
    server.address = 0;
    server.resolved = false;
}

void LanScanLoadDirectServers() {
    if (g_lanDirectLoaded) return;
    g_lanDirectLoaded = true;
    g_lanDirectServerCount = 0;
    if (!g_directIniPath[0]) return;
    LanScanEnsureDirectIni();

    char value[1024] = {};
    GetPrivateProfileStringA("Direct", "servers", "", value, sizeof(value),
                             g_directIniPath);
    char* cursor = value;
    while (*cursor) {
        while (*cursor == ',' || *cursor == ';' || *cursor == ' ' ||
               *cursor == '\t' || *cursor == '\r' || *cursor == '\n') {
            ++cursor;
        }
        if (!*cursor) break;
        char* start = cursor;
        while (*cursor && *cursor != ',' && *cursor != ';' && *cursor != ' ' &&
               *cursor != '\t' && *cursor != '\r' && *cursor != '\n') {
            ++cursor;
        }
        char token[160] = {};
        const size_t length = static_cast<size_t>(cursor - start);
        if (length > 0 && length < sizeof(token)) {
            memcpy(token, start, length);
            token[length] = '\0';
            LanScanAddDirectServer(token);
        }
        if (!*cursor) break;
        ++cursor;
    }
    for (int i = 1; i <= kLanMaxDirectServers; ++i) {
        char key[16] = {};
        _snprintf_s(key, sizeof(key), _TRUNCATE, "server%d", i);
        char item[160] = {};
        if (GetPrivateProfileStringA("Direct", key, "", item, sizeof(item),
                                     g_directIniPath) > 0) {
            LanScanAddDirectServer(item);
        }
    }
    HostJoinLog("lan_scan: %d direct host(s) from '%s'",
                g_lanDirectServerCount, g_directIniPath);
}

void LanScanResolveDirectServers(DWORD now, bool force) {
    if (g_lanDirectServerCount <= 0) return;
    if (!force && g_lanDirectLastResolve != 0 &&
        (now - g_lanDirectLastResolve) < 60000) {
        return;
    }
    g_lanDirectLastResolve = now ? now : 1;
    for (int i = 0; i < g_lanDirectServerCount; ++i) {
        LanScanDirectServer& server = g_lanDirectServers[i];
        server.address = 0;
        server.resolved = false;
        sockaddr_in parsed = {};
        if (InetPtonA(AF_INET, server.host, &parsed.sin_addr) == 1) {
            server.address = parsed.sin_addr.s_addr;
            server.resolved = true;
            continue;
        }
        addrinfo hints = {};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* result = nullptr;
        if (getaddrinfo(server.host, nullptr, &hints, &result) == 0 && result) {
            for (addrinfo* entry = result; entry; entry = entry->ai_next) {
                if (entry->ai_family == AF_INET && entry->ai_addr) {
                    server.address = reinterpret_cast<const sockaddr_in*>(
                        entry->ai_addr)->sin_addr.s_addr;
                    server.resolved = server.address != 0;
                    if (server.resolved) break;
                }
            }
            freeaddrinfo(result);
        }
    }
}

void LanScanSendDirectQueries(DWORD now) {
    LanScanLoadDirectServers();
    if (g_lanDirectServerCount <= 0) return;
    LanScanResolveDirectServers(now, false);
    char message[160] = {};
    const int length = _snprintf_s(message, sizeof(message), _TRUNCATE,
                                   "V2DLLSCAN\037Q\037%s\n", g_lanScanInstance);
    if (length <= 0) return;
    for (int i = 0; i < g_lanDirectServerCount; ++i) {
        const LanScanDirectServer& server = g_lanDirectServers[i];
        if (!server.resolved || server.address == 0) continue;
        sockaddr_in destination = {};
        destination.sin_family = AF_INET;
        destination.sin_addr.s_addr = server.address;
        destination.sin_port = htons(server.port);
        LanScanSendPacket(message, length, &destination);
    }
}

// Copy a legacy engine string for the LAN beacon. The host starts beaconing as
// soon as it enters the lobby, and at that point the engine object can still
// hold a heap pointer from a previous session. RehostReadableBytes only checks
// the struct itself, not the heap buffer, so a stale pointer used to reach
// strncpy_s and crash the host with stable_checksum=0. The whole read is under
// SEH and only short printable text is accepted; anything else is rejected so
// the caller can fall back to a safe placeholder.
bool LanScanCopyLegacyString(const LegacyEngineString* value, char* out,
                             size_t outSize, size_t maxLength) {
    if (!value || !out || outSize < 2) return false;
    out[0] = '\0';
    if (maxLength == 0 || maxLength > outSize - 1) maxLength = outSize - 1;
    bool copied = false;
    __try {
        const char* text = RehostLegacyStringText(value);
        if (text && RehostReadableBytes(text, 1)) {
            size_t length = 0;
            while (length < maxLength && text[length] >= 0x20 &&
                   text[length] <= 0x7E) {
                ++length;
            }
            if (length > 0 && text[length] == '\0') {
                memcpy(out, text, length);
                out[length] = '\0';
                copied = true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = '\0';
        copied = false;
    }
    return copied;
}

// The lobby may not expose a player list yet; CSettings keeps the name the
// player typed in the "playername" edit (+0x108, legacy engine string).
void LanScanReadSettingsPlayerName(char* out, size_t outSize) {
    if (!g_gameImageBase || !out || outSize == 0) return;
    void* settings = *reinterpret_cast<void**>(g_gameImageBase + kSettingsGlobalRva);
    if (!settings ||
        !RehostReadableBytes(settings,
                             kSettingsPlayerNameOffset + sizeof(LegacyEngineString))) {
        return;
    }
    const LegacyEngineString* stored = reinterpret_cast<const LegacyEngineString*>(
        static_cast<const char*>(settings) + kSettingsPlayerNameOffset);
    LanScanCopyLegacyString(stored, out, outSize, outSize - 1);
}

void LanScanReadPlayerName(char* out, size_t outSize) {
    if (!out || outSize == 0) return;
    out[0] = '\0';
    if (!g_gameImageBase) return;
    void* game = *reinterpret_cast<void**>(g_gameImageBase + kPlayerListGlobalRva);
    if (game && RehostReadableBytes(game, 0x40)) {
        using GetLocalPlayerFn = void* (__cdecl*)(void* list);
        const GetLocalPlayerFn getLocalPlayer = reinterpret_cast<GetLocalPlayerFn>(
            g_gameImageBase + kGetLocalPlayerRva);
        if (getLocalPlayer &&
            LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getLocalPlayer))) {
            void* node = nullptr;
            __try {
                node = getLocalPlayer(game);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                node = nullptr;
            }
            if (node && node != static_cast<char*>(game) + 0x28) {
                CopyPlayerNameForKick(node, out, outSize, nullptr);
            }
        }
    }
    if (!out[0]) LanScanReadSettingsPlayerName(out, outSize);
}

// The engine uses the active idler's vtable+0x100 checksum object while it
// activates the lobby. This fallback is only reached while answering a beacon
// query in the lobby, after the cached checksum string has been read safely.
bool LanScanReadChecksumFromIdler(char (&out)[5]) {
    memcpy(out, "????", 5);
    if (!g_gameImageBase) return false;
    __try {
        const uintptr_t appSlot = g_gameImageBase + kPlayerListGlobalRva;
        if (!RehostReadableBytes(reinterpret_cast<const void*>(appSlot),
                                 sizeof(void*))) {
            return false;
        }
        void* app = *reinterpret_cast<void**>(appSlot);
        if (!app ||
            !RehostReadableBytes(app, kAppIdlerOffset + sizeof(void*))) {
            return false;
        }
        void* idler = *reinterpret_cast<void**>(
            static_cast<char*>(app) + kAppIdlerOffset);
        if (!idler || !RehostReadableBytes(idler, sizeof(void*))) return false;
        void** vtable = *reinterpret_cast<void***>(idler);
        if (!vtable || !LooksLikeGamePointer(vtable) ||
            !RehostReadableBytes(vtable + 0x100 / sizeof(void*), sizeof(void*))) {
            return false;
        }
        using GetChecksumObjectFn = void* (__thiscall*)(void*);
        const GetChecksumObjectFn getChecksumObject =
            reinterpret_cast<GetChecksumObjectFn>(
                vtable[0x100 / sizeof(void*)]);
        if (!getChecksumObject ||
            !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getChecksumObject))) {
            return false;
        }
        void* checksumObject = getChecksumObject(idler);
        if (!checksumObject ||
            !RehostReadableBytes(static_cast<char*>(checksumObject) + 0x2C,
                                 sizeof(uint32_t) * 2)) {
            return false;
        }
        const uint32_t low =
            *reinterpret_cast<uint32_t*>(static_cast<char*>(checksumObject) + 0x2C);
        const uint32_t high =
            *reinterpret_cast<uint32_t*>(static_cast<char*>(checksumObject) + 0x30);
        lobby_checksum::Encode(low + high, out);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        memcpy(out, "????", 5);
        return false;
    }
}

void LanScanReadChecksum(char* out, size_t outSize) {
    if (!out || outSize == 0) return;
    char value[5] = "????";
    if (g_stableChecksumActive) memcpy(value, "AAAA", 5);
    else if (g_gameImageBase) {
        if (!lobby_checksum::ReadGlobal(
                g_gameImageBase + kPlayerListGlobalRva,
                kGameChecksumStringOffset, value)) {
            LanScanReadChecksumFromIdler(value);
        }
    }
    strncpy_s(out, outSize, value, _TRUNCATE);
}

void LanScanReadGameName(void* manager, char* out, size_t outSize) {
    if (!out || outSize == 0) return;
    out[0] = '\0';
    if (!manager || !g_gameImageBase) return;
    if (!RehostReadableBytes(
            static_cast<char*>(manager) + kFrontendHostConfigOffset,
            sizeof(void*))) {
        return;
    }
    void* config = *reinterpret_cast<void**>(
        static_cast<char*>(manager) + kFrontendHostConfigOffset);
    if (config && RehostReadableBytes(config, 0xA0)) {
        if (LanScanCopyLegacyString(
                reinterpret_cast<const LegacyEngineString*>(
                    static_cast<char*>(config) + kLanEntryVisibleOffset),
                out, outSize, outSize - 1)) {
            return;
        }
    }
    if (RehostReadableBytes(static_cast<char*>(manager) + kFrontendSessionNameOffset,
                            sizeof(LegacyEngineString))) {
        LanScanCopyLegacyString(
            reinterpret_cast<const LegacyEngineString*>(
                static_cast<char*>(manager) + kFrontendSessionNameOffset),
            out, outSize, outSize - 1);
    }
}

void LanScanReadModName(char* out, size_t outSize) {
    if (!g_gameImageBase || !out || outSize == 0) return;
    void* settings = *reinterpret_cast<void**>(g_gameImageBase + kSettingsGlobalRva);
    if (!settings ||
        !RehostReadableBytes(settings,
                             kSettingsModDirOffset + sizeof(LegacyEngineString))) {
        return;
    }
    LanScanCopyLegacyString(
        reinterpret_cast<const LegacyEngineString*>(
            static_cast<const char*>(settings) + kSettingsModDirOffset),
        out, outSize, outSize - 1);
}

// ---------------------------------------------------------------------------
// Hosted-session password
// ---------------------------------------------------------------------------
// FNV-1a 32 bits. 0 is reserved for "no password", so a real password never
// produces 0.
uint32_t JoinPasswordHash(const char* text) {
    if (!text || !text[0]) return 0;
    uint32_t hash = 2166136261u;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text);
         *p; ++p) {
        hash ^= *p;
        hash *= 16777619u;
    }
    return hash ? hash : 1u;
}

void LanScanFreeLegacyString(LegacyEngineString* value) {
    if (!value || !g_gameImageBase) return;
    if (value->capacity >= 16) {
        using FreeFn = void (__cdecl*)(void*);
        const FreeFn freeFunction =
            reinterpret_cast<FreeFn>(g_gameImageBase + kGameFreeRva);
        void* heap = *reinterpret_cast<void**>(value->buffer);
        if (heap && freeFunction) freeFunction(heap);
    }
    value->capacity = 15;
    value->size = 0;
    value->buffer[0] = '\0';
}

// Control text lives in the listener at control+0x54: slot 0x4C fills a
// std::string and slot 0x40 sets it (this is exactly what FUN_007A8180 does
// with HostEditBox). The slots are called through the listener vtable so the
// same helper works for every edit-box class.
bool ReadControlText(void* control, char* out, size_t outSize) {
    if (!control || !out || outSize == 0) return false;
    out[0] = '\0';
    if (!RehostReadableBytes(control, kControlListenerOffset + sizeof(void*))) {
        return false;
    }
    void* listener = static_cast<char*>(control) + kControlListenerOffset;
    if (!RehostReadableBytes(listener, sizeof(void*))) return false;
    void** vtable = *reinterpret_cast<void***>(listener);
    if (!vtable || !LooksLikeGamePointer(vtable)) return false;
    using GetTextFn = void (__thiscall*)(void*, LegacyEngineString*);
    const GetTextFn getText =
        reinterpret_cast<GetTextFn>(vtable[0x4C / sizeof(void*)]);
    if (!getText || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getText))) {
        return false;
    }
    LegacyEngineString value;
    InitLegacyEngineString(&value, "");
    __try {
        getText(listener, &value);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    strncpy_s(out, outSize, RehostLegacyStringText(&value), _TRUNCATE);
    LanScanFreeLegacyString(&value);
    return true;
}

bool SetControlText(void* control, const char* text) {
    if (!control || !text) return false;
    if (!RehostReadableBytes(control, kControlListenerOffset + sizeof(void*))) {
        return false;
    }
    void* listener = static_cast<char*>(control) + kControlListenerOffset;
    if (!RehostReadableBytes(listener, sizeof(void*))) return false;
    void** vtable = *reinterpret_cast<void***>(listener);
    if (!vtable || !LooksLikeGamePointer(vtable)) return false;
    using SetTextFn = void (__thiscall*)(void*, const LegacyEngineString*);
    const SetTextFn setText =
        reinterpret_cast<SetTextFn>(vtable[0x40 / sizeof(void*)]);
    if (!setText || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(setText))) {
        return false;
    }
    LegacyEngineString value;
    InitLegacyEngineString(&value, "");
    RehostSetString(&value, 0, text);
    __try {
        setText(listener, &value);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LanScanFreeLegacyString(&value);
        return false;
    }
    LanScanFreeLegacyString(&value);
    return true;
}

void LanScanReadHostPassword(void* manager, char* out, size_t outSize) {
    (void)manager;
    if (!out || outSize == 0) return;
    out[0] = '\0';
    if (g_lanHostPasswordReady) {
        strncpy_s(out, outSize, g_lanHostPassword, _TRUNCATE);
    }
}

// ---------------------------------------------------------------------------
// Host password window loaded from interface/password.gui.
//
// Victoria II loads every .gui file found under interface/ (base game and mod
// overlay) at startup, so a new password.gui is available even when the active
// mod replaces temp_frontend.gui. The window is created through the same GUI
// manager the native CMultiplayerMenuView constructor uses:
//   view+0x04 -> gui->vtable[0x34]() -> manager
//                gui->vtable[0x3C]() -> parent
//                manager->vtable[0x2C](name, parent) -> CFixedWindow
// The window is an overlay at the same place the old temp_frontend.gui field
// occupied; it is shown only while the native naming_window is visible.
// ---------------------------------------------------------------------------
constexpr uint32_t kMpViewGuiManagerOffset = 0x04;
constexpr uint32_t kGuiGetManagerSlot = 0x34;   // gui -> window definition manager
constexpr uint32_t kGuiGetParentSlot = 0x3C;    // gui -> parent window
constexpr uint32_t kGuiCreateWindowSlot = 0x2C; // manager -> create window by name
constexpr uint32_t kFixedWindowControlOffset = 0x18;
constexpr uint32_t kFixedWindowShowSlot = 0x2C;
constexpr uint32_t kFixedWindowHideSlot = 0x38;

using GuiNoArgFn = void* (__thiscall*)(void* object);
using GuiCreateWindowFn = void* (__thiscall*)(void* manager,
                                              const LegacyEngineString* name,
                                              void* parent);

void SetGameFixedWindowVisible(void* window, bool visible) {
    if (!window ||
        !RehostReadableBytes(static_cast<char*>(window) + kFixedWindowControlOffset,
                             sizeof(void*))) {
        return;
    }
    void* inner = *reinterpret_cast<void**>(
        static_cast<char*>(window) + kFixedWindowControlOffset);
    if (!inner || !RehostReadableBytes(inner, sizeof(void*))) return;
    void** vtable = *reinterpret_cast<void***>(inner);
    if (!vtable || !LooksLikeGamePointer(vtable)) return;
    const uint32_t slot = visible ? kFixedWindowShowSlot : kFixedWindowHideSlot;
    using ShowHideFn = void (__thiscall*)(void*);
    const ShowHideFn change = reinterpret_cast<ShowHideFn>(
        vtable[slot / sizeof(void*)]);
    if (!change || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(change))) {
        return;
    }
    __try {
        change(inner);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void* CreateGameWindowByName(void* view, const char* name) {
    if (!view || !name || !g_gameImageBase) return nullptr;
    if (!RehostReadableBytes(static_cast<char*>(view) + kMpViewGuiManagerOffset,
                             sizeof(void*))) {
        return nullptr;
    }
    void* gui = *reinterpret_cast<void**>(
        static_cast<char*>(view) + kMpViewGuiManagerOffset);
    if (!gui || !RehostReadableBytes(gui, sizeof(void*))) return nullptr;
    void** guiVtable = *reinterpret_cast<void***>(gui);
    if (!guiVtable || !LooksLikeGamePointer(guiVtable)) return nullptr;
    const GuiNoArgFn getManager = reinterpret_cast<GuiNoArgFn>(
        guiVtable[kGuiGetManagerSlot / sizeof(void*)]);
    const GuiNoArgFn getParent = reinterpret_cast<GuiNoArgFn>(
        guiVtable[kGuiGetParentSlot / sizeof(void*)]);
    if (!getManager || !getParent ||
        !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getManager)) ||
        !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getParent))) {
        return nullptr;
    }
    void* manager = nullptr;
    void* parent = nullptr;
    __try {
        manager = getManager(gui);
        parent = getParent(gui);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    if (!manager || !RehostReadableBytes(manager, sizeof(void*))) return nullptr;
    void** managerVtable = *reinterpret_cast<void***>(manager);
    if (!managerVtable || !LooksLikeGamePointer(managerVtable)) return nullptr;
    const GuiCreateWindowFn create = reinterpret_cast<GuiCreateWindowFn>(
        managerVtable[kGuiCreateWindowSlot / sizeof(void*)]);
    if (!create || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(create))) {
        return nullptr;
    }
    LegacyEngineString windowName;
    InitLegacyEngineString(&windowName, name);
    // Window names longer than the 15-byte short-string buffer borrow the
    // immutable literal, exactly like FindNamedControl does.
    const size_t length = strlen(name);
    if (length >= 16 && length <= UINT32_MAX) {
        memcpy(windowName.buffer, &name, sizeof(name));
        windowName.size = static_cast<uint32_t>(length);
        windowName.capacity = windowName.size;
    }
    void* window = nullptr;
    __try {
        window = create(manager, &windowName, parent);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        window = nullptr;
    }
    return window;
}

void HideLanPasswordWindow();

bool EnsureLanPasswordWindow(void* manager) {
    void* view = RehostGetScreen(manager, static_cast<int>(kMpFrontendScreen));
    if (!view) return false;
    if (g_lanPasswordWindow && g_lanPasswordWindowView == view) return true;
    if (g_lanPasswordWindow) {
        // The multiplayer view was rebuilt (rehost/menu reload): the old window
        // belongs to the old view. Hide it and create a fresh one.
        HideLanPasswordWindow();
        g_lanPasswordWindow = nullptr;
        g_lanPasswordWindowEdit = nullptr;
    }
    g_lanPasswordWindowView = view;
    void* window = CreateGameWindowByName(view, "v2dll_password_window");
    if (!window ||
        !RehostReadableBytes(static_cast<char*>(window) + kFixedWindowControlOffset,
                             sizeof(void*))) {
        if (InterlockedIncrement(&g_lanPasswordWindowMissingLogged) == 1 && g_log) {
            HostJoinLog("lan_host: interface/password.gui is missing or could not be "
                        "loaded; the host password falls back to temp_frontend.gui "
                        "(a mod that replaces it cannot be verified)");
        }
        return false;
    }
    g_lanPasswordWindow = window;
    g_lanPasswordWindowEdit = FindNamedControl(window, 0x40, "v2dll_password");
    if (!g_lanPasswordWindowEdit) {
        g_lanPasswordWindowEdit = FindNamedControl(window, 0x34, "v2dll_password");
    }
    SetGameFixedWindowVisible(window, false);
    g_lanPasswordWindowVisible = false;
    if (g_log) {
        HostJoinLog("lan_host: password window '%s' created (window=0x%08X edit=0x%08X)",
                    "v2dll_password_window",
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(window)),
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(
                        g_lanPasswordWindowEdit)));
    }
    return true;
}

void HideLanPasswordWindow() {
    if (g_lanPasswordWindow && g_lanPasswordWindowVisible) {
        SetGameFixedWindowVisible(g_lanPasswordWindow, false);
        g_lanPasswordWindowVisible = false;
    }
}

// The naming_window is also used to rename the player; only the Host use has a
// title that mentions the game. This keeps the Windows fallback from prompting
// during a rename.
bool TextContainsGameWord(const char* text) {
    if (!text) return false;
    static const char* const words[] = {
        "game", "partida", "partie", "spiel", "partita", "jogo", "juego",
        "игр", "游戏", "게임"};
    for (const char* word : words) {
        const size_t length = strlen(word);
        if (length == 0) continue;
        for (const char* cursor = text; *cursor; ++cursor) {
            size_t matched = 0;
            while (matched < length && cursor[matched] &&
                   tolower(static_cast<unsigned char>(cursor[matched])) ==
                       tolower(static_cast<unsigned char>(word[matched]))) {
                ++matched;
            }
            if (matched == length) return true;
        }
    }
    return false;
}

bool HostDialogTitleIsGame(void* window) {
    void* title = FindNamedControl(window, 0x3C, "Title");
    if (!title || !LooksLikeGuiControl(title)) return false;
    char text[160] = {};
    if (!ReadControlText(title, text, sizeof(text))) return false;
    return TextContainsGameWord(text);
}

// Native constructor at VA 0x00763B5E stores naming_window at menu+0x36C.
// CFixedWindow's visible CControl is embedded at +0x18 (native hide at 0x00763C26).
bool LanNamingPasswordTick(void* manager) {
    if (RehostScreenIndex(manager) != static_cast<int>(kMpFrontendScreen)) {
        HideLanPasswordWindow();
        return false;
    }
    void* menu = RehostGetScreen(manager, static_cast<int>(kMpFrontendScreen));
    if (!menu || !RehostReadableBytes(menu, 0x370)) {
        HideLanPasswordWindow();
        return false;
    }
    void* window = *reinterpret_cast<void**>(static_cast<char*>(menu) + 0x36C);
    if (!window || !RehostReadableBytes(window, 0x68) ||
        !*reinterpret_cast<unsigned char*>(static_cast<char*>(window) + 0x18 + kControlVisibleOffset)) {
        HideLanPasswordWindow();
        g_lanHostDialogWasVisible = false;
        g_lanHostFallbackPromptShown = false;
        return false;
    }

    // Prefer the field inside naming_window. EnsureTempFrontendPassword
    // inserts it into the active mod's temp_frontend.gui at startup, so this is
    // the native Host dialog layout and does not depend on a separate overlay
    // window rendering on top. Only if the mod has no such field does the
    // password.gui overlay get created.
    void* box = FindNamedControl(window, 0x40, "v2dll_password");
    if (!box || !LooksLikeGuiControl(box)) {
        box = FindNamedControl(window, 0x34, "v2dll_password");
    }
    const bool usingNativeField = box && LooksLikeGuiControl(box);
    bool usingOverlay = false;
    if (usingNativeField) {
        HideLanPasswordWindow();
        SetControlVisibleInternal(box, true, false);
        void* nativeLabel = FindNamedControl(window, 0x3C, "v2dll_passlabel");
        if (nativeLabel) SetControlVisibleInternal(nativeLabel, true, false);
    } else {
        box = nullptr;
        if (EnsureLanPasswordWindow(manager)) {
            if (!g_lanPasswordWindowVisible) {
                SetGameFixedWindowVisible(g_lanPasswordWindow, true);
                g_lanPasswordWindowVisible = true;
            }
            box = g_lanPasswordWindowEdit;
            if (!box || !LooksLikeGuiControl(box)) {
                box = FindNamedControl(g_lanPasswordWindow, 0x40, "v2dll_password");
                if (!box) box = FindNamedControl(g_lanPasswordWindow, 0x34, "v2dll_password");
                g_lanPasswordWindowEdit = box;
            }
            usingOverlay = box && LooksLikeGuiControl(box);
        }
    }
    if (!box || !LooksLikeGuiControl(box)) {
        HideLanPasswordWindow();
        // Last resort: neither the merged native field nor the overlay exists.
        // Ask with a Windows dialog so hosting still gets a password. The title
        // check avoids firing while naming_window is used to rename the player.
        if (!g_lanHostFallbackPromptShown) {
            g_lanHostFallbackPromptShown = true;
            if (HostDialogTitleIsGame(window)) {
                char typed[sizeof(g_lanHostPassword)] = {};
                if (LobbyPasswordUi::AskHostPassword(typed, sizeof(typed))) {
                    strncpy_s(g_lanHostPassword, sizeof(g_lanHostPassword),
                              typed, _TRUNCATE);
                    g_lanHostPasswordReady = true;
                    HostJoinLog("lan_host: room password set from the Windows fallback dialog");
                } else {
                    g_lanHostPassword[0] = '\0';
                    g_lanHostPasswordReady = true;
                    HostJoinLog("lan_host: fallback password dialog cancelled; "
                                "room has no password");
                }
            }
        }
        if (!g_lanHostPasswordFieldLoggedMissing) {
            g_lanHostPasswordFieldLoggedMissing = true;
            HostJoinLog("lan_host: no v2dll_password field; the mod's "
                        "temp_frontend.gui could not be merged and "
                        "interface/password.gui was not loaded (a Windows prompt "
                        "is used as a fallback)");
        }
        return false;
    }
    if (usingOverlay) {
        // The overlay is the only password field the user should see; there is
        // no native field in this window (otherwise usingNativeField was true).
        void* nativeLabel = FindNamedControl(window, 0x3C, "v2dll_passlabel");
        if (nativeLabel) SetControlVisibleInternal(nativeLabel, false, false);
    }
    if (!g_lanHostDialogWasVisible) {
        SetControlText(box, "");
        g_lanHostPassword[0] = '\0';
        g_lanHostPasswordReady = false;
        HostJoinLog("lan_host: room password field opened");
    }
    g_lanHostDialogWasVisible = true;
    char password[sizeof(g_lanHostPassword)] = {};
    if (ReadControlText(box, password, sizeof(password))) {
        strncpy_s(g_lanHostPassword, sizeof(g_lanHostPassword), password, _TRUNCATE);
        g_lanHostPasswordReady = true;
    }
    return true;
}

void LanHostPasswordFieldTick(void* manager) {
    if (!g_lanScan || !manager || !g_gameImageBase) {
        HideLanPasswordWindow();
        return;
    }
    if (LanNamingPasswordTick(manager)) return;
    void* meta = RehostMetaServer(manager);
    if (!meta ||
        !RehostReadableBytes(static_cast<char*>(meta) + kCreateMetaGameWindowOffset,
                             sizeof(void*))) {
        return;
    }
    void* window = *reinterpret_cast<void**>(
        static_cast<char*>(meta) + kCreateMetaGameWindowOffset);
    if (!window || !RehostReadableBytes(window, kControlVisibleOffset + 1) ||
        !*reinterpret_cast<unsigned char*>(
            static_cast<char*>(window) + kControlVisibleOffset)) {
        g_lanHostDialogWasVisible = false;
        return;
    }
    const bool hostDialogOpened = !g_lanHostDialogWasVisible;
    if (hostDialogOpened) {
        g_lanHostDialogWasVisible = true;
        g_lanHostPasswordReady = false;
        g_lanHostPassword[0] = '\0';
    }
    void* box = FindNamedControl(window, 0x40, "HostPassEditBox");
    if (!box) box = FindNamedControl(window, 0x34, "HostPassEditBox");
    if (!box || !LooksLikeGuiControl(box)) {
        if (!g_lanHostPasswordFieldLoggedMissing) {
            g_lanHostPasswordFieldLoggedMissing = true;
            HostJoinLog("lan_join: HostPassEditBox not found in CreateMetaGameWindow");
        }
        g_lanHostPasswordReady = false;
        return;
    }
    SetControlVisibleInternal(box, true, false);
    const char* const relatedControls[] = {
        "PasswordTextBox", "CreateMPGamePasswordTextBox"};
    for (const char* name : relatedControls) {
        void* control = FindNamedControl(window, 0x34, name);
        if (control && LooksLikeGuiControl(control)) {
            SetControlVisibleInternal(control, true, false);
        }
    }
    void* passwordCheckBox = FindNamedControl(window, 0x48, "UsePasswordCheckBox");
    if (!passwordCheckBox) {
        passwordCheckBox = FindNamedControl(window, 0x34, "UsePasswordCheckBox");
    }
    if (!passwordCheckBox || !LooksLikeGuiControl(passwordCheckBox)) {
        passwordCheckBox = nullptr;
        if (!g_lanHostPasswordCheckLoggedFailure) {
            g_lanHostPasswordCheckLoggedFailure = true;
            HostJoinLog("lan_host: UsePasswordCheckBox not found; host password may not be enabled");
        }
    } else {
        SetControlVisibleInternal(passwordCheckBox, true, false);
        if (hostDialogOpened && !SetCheckBoxCheckedInternal(passwordCheckBox, false) &&
            !g_lanHostPasswordCheckLoggedFailure) {
            g_lanHostPasswordCheckLoggedFailure = true;
            HostJoinLog("lan_host: could not initialize UsePasswordCheckBox");
        }
    }
    char password[sizeof(g_lanHostPassword)] = {};
    if (ReadControlText(box, password, sizeof(password))) {
        const bool passwordChanged = strcmp(g_lanHostPassword, password) != 0;
        strncpy_s(g_lanHostPassword, sizeof(g_lanHostPassword), password, _TRUNCATE);
        g_lanHostPasswordReady = true;
        if (passwordChanged && passwordCheckBox &&
            !SetCheckBoxCheckedInternal(passwordCheckBox, password[0] != '\0') &&
            !g_lanHostPasswordCheckLoggedFailure) {
            g_lanHostPasswordCheckLoggedFailure = true;
            HostJoinLog("lan_host: could not sync UsePasswordCheckBox with HostPassEditBox");
        }
    }
}

void LanHostPasswordFieldTickGuarded(void* manager) {
    __try {
        LanHostPasswordFieldTick(manager);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_lanHostPassword[0] = '\0';
        g_lanHostPasswordReady = false;
        if (!g_lanHostPasswordFieldLoggedMissing) {
            g_lanHostPasswordFieldLoggedMissing = true;
            HostJoinLog("lan_join: host password field access failed; LAN scanning "
                        "remains active");
        }
    }
}

// The engine joins the selected row by asking the "games" listbox for its
// current selection (FUN_007651F0). This mirrors that walk: listbox -> 0x7C ->
// 0x34 -> 0x34, then the item embeds the CSessionConfiguration at +0x98.
void* LanScanSelectedConfig(void* view) {
    if (!view || !g_gameImageBase) return nullptr;
    if (!RehostReadableBytes(static_cast<char*>(view) + kMpMenuListOffset,
                             sizeof(void*))) {
        return nullptr;
    }
    void* listbox = *reinterpret_cast<void**>(
        static_cast<char*>(view) + kMpMenuListOffset);
    if (!listbox || !RehostReadableBytes(listbox, sizeof(void*))) return nullptr;
    void** listVtable = *reinterpret_cast<void***>(listbox);
    if (!listVtable || !LooksLikeGamePointer(listVtable)) return nullptr;
    using GetSelectionFn = void* (__thiscall*)(void*, const LegacyEngineString*);
    const GetSelectionFn getSelection = reinterpret_cast<GetSelectionFn>(
        listVtable[0x7C / sizeof(void*)]);
    if (!getSelection ||
        !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getSelection))) {
        return nullptr;
    }
    LegacyEngineString empty;
    InitLegacyEngineString(&empty, "");
    void* selection = nullptr;
    __try {
        selection = getSelection(listbox, &empty);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    LanScanFreeLegacyString(&empty);
    if (!selection || !RehostReadableBytes(selection, sizeof(void*))) return nullptr;
    void** selectionVtable = *reinterpret_cast<void***>(selection);
    if (!selectionVtable || !LooksLikeGamePointer(selectionVtable)) return nullptr;
    using GetItemFn = void* (__thiscall*)(void*);
    const GetItemFn getItem = reinterpret_cast<GetItemFn>(
        selectionVtable[0x34 / sizeof(void*)]);
    if (!getItem || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getItem))) {
        return nullptr;
    }
    void* holder = nullptr;
    void* item = nullptr;
    __try {
        holder = getItem(selection);
        if (!holder || *reinterpret_cast<int*>(static_cast<char*>(holder) + 8) == 0) {
            return nullptr;
        }
        holder = getItem(selection);
        if (!holder) return nullptr;
        void* itemHolder = *reinterpret_cast<void**>(holder);
        if (!itemHolder) return nullptr;
        item = *reinterpret_cast<void**>(itemHolder);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    if (!item ||
        !RehostReadableBytes(static_cast<char*>(item) + kLanEntryConfigOffset,
                             kLanEntryPortOffset + sizeof(uint32_t))) {
        return nullptr;
    }
    return static_cast<char*>(item) + kLanEntryConfigOffset;
}

int LanScanFindEntryByEndpoint(const char* ip, uint16_t port) {
    if (!ip || !ip[0]) return -1;
    int fallback = -1;
    for (int i = 0; i < g_lanScanEntryCount; ++i) {
        if (g_lanScanEntries[i].port != port) continue;
        if (_stricmp(g_lanScanEntries[i].ip, ip) != 0) continue;
        if (g_lanScanEntries[i].passwordHash) return i;
        if (fallback < 0) fallback = i;
    }
    return fallback;
}

bool LanScanIsMyGameLabel(const char* label) {
    return label && strncmp(label, "My game ", 8) == 0;
}

void LanScanBuildVisibleLabel(const LanScanEntry& entry, char* out,
                              size_t outSize) {
    if (!out || outSize == 0) return;
    _snprintf_s(out, outSize, _TRUNCATE, "My game %s %s",
                entry.player, entry.checksum);
}

int LanScanFindEntryByVisibleLabel(const char* label) {
    if (!LanScanIsMyGameLabel(label)) return -1;
    int match = -1;
    for (int i = 0; i < g_lanScanEntryCount; ++i) {
        char candidate[224] = {};
        LanScanBuildVisibleLabel(g_lanScanEntries[i], candidate,
                                 sizeof(candidate));
        if (strcmp(candidate, label) != 0) continue;
        if (match >= 0) return -2;
        match = i;
    }
    return match;
}

int LanScanFindUniqueProtectedEntry() {
    int match = -1;
    for (int i = 0; i < g_lanScanEntryCount; ++i) {
        if (!g_lanScanEntries[i].passwordHash) continue;
        if (match >= 0) return -2;
        match = i;
    }
    return match;
}

void* JoinPasswordMeta() {
    return RehostMetaServer(g_frontendManager);
}

void* JoinPasswordWindow(void* meta) {
    if (!meta ||
        !RehostReadableBytes(static_cast<char*>(meta) + kJoinGamePasswordOffset,
                             sizeof(void*))) {
        return nullptr;
    }
    void* window = *reinterpret_cast<void**>(
        static_cast<char*>(meta) + kJoinGamePasswordOffset);
    if (!window || !RehostReadableBytes(window, 0x20)) return nullptr;
    return window;
}

void ShowJoinPasswordWindow(void* meta) {
    void* window = JoinPasswordWindow(meta);
    if (!window) return;
    void* embedded = static_cast<char*>(window) + 0x18;
    void** embeddedVtable = *reinterpret_cast<void***>(embedded);
    if (embeddedVtable && LooksLikeGamePointer(embeddedVtable)) {
        using ShowFn = void (__thiscall*)(void*);
        const ShowFn show =
            reinterpret_cast<ShowFn>(embeddedVtable[0x34 / sizeof(void*)]);
        if (show && LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(show))) {
            __try {
                show(embedded);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
    }
    void** windowVtable = *reinterpret_cast<void***>(window);
    if (windowVtable && LooksLikeGamePointer(windowVtable)) {
        using ShowFn = void (__thiscall*)(void*);
        const ShowFn show =
            reinterpret_cast<ShowFn>(windowVtable[0x2C / sizeof(void*)]);
        if (show && LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(show))) {
            __try {
                show(window);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
    }
}

void HideJoinPasswordWindow(void* meta) {
    void* window = JoinPasswordWindow(meta);
    if (!window) return;
    void* embedded = static_cast<char*>(window) + 0x18;
    void** embeddedVtable = *reinterpret_cast<void***>(embedded);
    if (!embeddedVtable || !LooksLikeGamePointer(embeddedVtable)) return;
    using HideFn = void (__thiscall*)(void*);
    const HideFn hide =
        reinterpret_cast<HideFn>(embeddedVtable[0x38 / sizeof(void*)]);
    if (!hide || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(hide))) return;
    __try {
        hide(embedded);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void* JoinPasswordEditBox(void* meta) {
    void* window = JoinPasswordWindow(meta);
    if (!window) return nullptr;
    void* box = FindNamedControl(window, 0x40, "HostEditBox");
    return box;
}

// The JoinGamePassword window ships a heading text box ("MS_JOIN_GAME"). Set it
// through the text-box getter (0x3C), not the generic/button getter.
// The heading displays the password request or the rejection message.
bool SetJoinPasswordHeading(void* meta, const char* text) {
    void* window = JoinPasswordWindow(meta);
    if (!window) return false;
    void* heading = FindNamedControl(window, 0x3C, "CreateMPGameHeadingTextBox");
    if (!heading) return false;
    return SetControlText(heading, text);
}

// The prompt state must not leak into a later native join (for example a
// vanilla host that uses the engine's own password window). Clearing it before
// every native join keeps the two paths separate.
void ResetJoinPromptState() {
    g_joinPromptIp[0] = 0;
    g_joinPromptPort = 0;
    g_joinPromptDirect = false;
    g_joinPromptActive = false;
    g_joinPromptError = false;
    g_joinPromptHash = 0;
    g_joinPromptView = nullptr;
}

void ShowJoinPasswordPrompt(void* view, uint32_t hash, bool error) {
    void* meta = JoinPasswordMeta();
    if (!meta || !JoinPasswordWindow(meta)) {
        ResetJoinPromptState();
        HostJoinLog("lan_join: password window unavailable; join suppressed");
        return;
    }
    g_joinPromptView = view;
    g_joinPromptHash = hash;
    g_joinPromptError = error;
    g_joinPromptActive = !error;
    ShowJoinPasswordWindow(meta);
    const bool headingSet =
        SetJoinPasswordHeading(meta, error ? "Name already in use" : "Password");
    void* box = JoinPasswordEditBox(meta);
    if (box) SetControlText(box, (error && !headingSet) ? "Name already in use" : "");
}

// Entry hook helper: copies the first whole instructions, appends a jump back,
// and rewrites the entry with a jump to the replacement. Used for the two join
// handlers, whose prologues are stable in 3.05.
bool InstallEntryHook(uintptr_t imageBase, uint32_t rva,
                      const unsigned char* expected, size_t copiedBytes,
                      void* replacement, unsigned char** outTrampoline) {
    if (!imageBase || !expected || !replacement || !outTrampoline ||
        copiedBytes < 5) {
        return false;
    }
    auto* entry = reinterpret_cast<unsigned char*>(imageBase + rva);
    if (memcmp(entry, expected, copiedBytes) != 0) {
        if (g_log) {
            g_log("entry hook at RVA 0x%06X differs; native behavior retained",
                  rva);
        }
        return false;
    }
    auto* trampoline = static_cast<unsigned char*>(VirtualAlloc(
        nullptr, copiedBytes + 5, MEM_COMMIT | MEM_RESERVE,
        PAGE_EXECUTE_READWRITE));
    if (!trampoline) return false;
    memcpy(trampoline, expected, copiedBytes);
    trampoline[copiedBytes] = 0xE9;
    const int64_t backDisplacement =
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(entry + copiedBytes)) -
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(
            trampoline + copiedBytes + 5));
    if (backDisplacement < INT32_MIN || backDisplacement > INT32_MAX) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    const int32_t back32 = static_cast<int32_t>(backDisplacement);
    memcpy(trampoline + copiedBytes + 1, &back32, sizeof(back32));
    FlushInstructionCache(GetCurrentProcess(), trampoline, copiedBytes + 5);

    const int64_t hookDisplacement =
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(replacement)) -
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(entry + 5));
    if (hookDisplacement < INT32_MIN || hookDisplacement > INT32_MAX) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    const int32_t hook32 = static_cast<int32_t>(hookDisplacement);

    DWORD oldProtection = 0;
    if (!VirtualProtect(entry, copiedBytes, PAGE_EXECUTE_READWRITE,
                        &oldProtection)) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    if (memcmp(entry, expected, copiedBytes) != 0) {
        DWORD ignored = 0;
        VirtualProtect(entry, copiedBytes, oldProtection, &ignored);
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    entry[0] = 0xE9;
    memcpy(entry + 1, &hook32, sizeof(hook32));
    for (size_t i = 5; i < copiedBytes; ++i) entry[i] = 0x90;
    DWORD ignored = 0;
    const BOOL restored =
        VirtualProtect(entry, copiedBytes, oldProtection, &ignored);
    const BOOL flushed =
        FlushInstructionCache(GetCurrentProcess(), entry, copiedBytes);
    if (g_log && (!restored || !flushed)) {
        g_log("join_password: hook at RVA 0x%06X protection_restored=%u "
              "cache_flushed=%u",
              rva, static_cast<unsigned>(restored),
              static_cast<unsigned>(flushed));
    }
    *outTrampoline = trampoline;
    return true;
}

// Gate on FUN_007651F0: the native join handler is entered with ECX = the
// CMultiplayerMenuView. If the selected row's beacon carries a password, show
// the native prompt instead of connecting. The duplicate-name crash is blocked
// here too, before the engine starts the handshake.
void __fastcall v2dll_JoinGate(void* self, void* edx) {
    (void)edx;
    g_joinPromptDirect = false;
    g_directProbePending = false;
    if (!g_joinTrampoline) return;
    void* view = self;
    if (!view ||
        !RehostReadableBytes(static_cast<char*>(view) + kMpMenuListOffset,
                             sizeof(void*))) {
        view = RehostGetScreen(g_frontendManager,
                               static_cast<int>(kMpFrontendScreen));
    }
    if (!view) {
        ResetJoinPromptState();
        LobbyPasswordUi::Error(L"Unable to verify room. Connection cancelled.");
        return;
    }
    void* config = LanScanSelectedConfig(view);
    char ip[64] = {};
    char visible[224] = {};
    uint16_t port = 0;
    bool visibleAvailable = false;
    if (config) {
        strncpy_s(ip, sizeof(ip),
                  RehostLegacyStringText(reinterpret_cast<const LegacyEngineString*>(
                      static_cast<char*>(config) + kLanEntryAddressOffset)),
                  _TRUNCATE);
        port = static_cast<uint16_t>(*reinterpret_cast<uint32_t*>(
            static_cast<char*>(config) + kLanEntryPortOffset));
        const auto* visibleString = reinterpret_cast<const LegacyEngineString*>(
            static_cast<char*>(config) + kLanEntryVisibleOffset);
        if (RehostReadableBytes(visibleString, sizeof(*visibleString))) {
            const char* label = RehostLegacyStringText(visibleString);
            if (label) {
                strncpy_s(visible, sizeof(visible), label, _TRUNCATE);
                visibleAvailable = visible[0] != '\0';
            }
        }
    }
    const bool pluginRow = visibleAvailable && LanScanIsMyGameLabel(visible);
    int index = -1;
    bool uniqueBeaconFallback = false;
    if (config && (!visibleAvailable || pluginRow)) {
        index = LanScanFindEntryByEndpoint(ip, port);
    }
    if (index < 0 && pluginRow) {
        index = LanScanFindEntryByVisibleLabel(visible);
    }
    if (!visibleAvailable && index < 0) {
        const int protectedIndex = LanScanFindUniqueProtectedEntry();
        if (protectedIndex >= 0) {
            index = protectedIndex;
            uniqueBeaconFallback = true;
        } else if (protectedIndex == -2) {
            ResetJoinPromptState();
            HostJoinLog("password-ui-v3: row label unavailable and multiple protected beacons; join blocked");
            LobbyPasswordUi::Error(L"Unable to identify the protected room. Refresh the server list and try again.");
            return;
        }
    }
    if (!pluginRow && index < 0) {
        ResetJoinPromptState();
        HostJoinLog(visibleAvailable
            ? "password-ui-v3: native Internet Game row; using native password flow"
            : "password-ui-v3: selected row label unavailable; using native password flow");
        reinterpret_cast<JoinHandlerFn>(g_joinTrampoline)(view);
        return;
    }
    if (index < 0) {
        ResetJoinPromptState();
        HostJoinLog("password-ui-v3: no unique room beacon for list row '%s'; join blocked",
                    visibleAvailable ? visible : "(label unavailable)");
        LobbyPasswordUi::Error(L"Unable to verify room password. Refresh the server list and use this DLL on both computers.");
        return;
    }
    const LanScanEntry entry = g_lanScanEntries[index];
    char localPlayer[64] = {};
    LanScanReadPlayerName(localPlayer, sizeof(localPlayer));
    if (localPlayer[0] && entry.player[0] && _stricmp(localPlayer, entry.player) == 0) {
        LobbyPasswordUi::Error(L"Name already in use");return;
    }
    HostJoinLog("password-ui-v3: selected room protection=%s match=%s",
                entry.passwordHash ? "protected" : "public",
                uniqueBeaconFallback ? "unique protected beacon" : "selected row");
    if (!LobbyPasswordUi::Ask(entry.passwordHash, JoinPasswordHash)) return;
    ResetJoinPromptState();
    reinterpret_cast<JoinHandlerFn>(g_joinTrampoline)(view);
}

void* DirectAddressBox(void* view);
void InvokeDirectJoin(void* view, const char* resolved);

// Gate on FUN_007A8180: the JoinGamePassword Join button. When the prompt is
// ours, compare the typed text with the beacon hash and either hide the prompt
// and run the LAN join, or leave the native window open with the error text.
void __fastcall v2dll_JoinPasswordConfirm(void* self, void* edx) {
    (void)edx;
    if (!g_joinConfirmTrampoline) return;
    void* meta = self;
    if (!g_joinPromptActive && !g_joinPromptError) {
        reinterpret_cast<JoinConfirmFn>(g_joinConfirmTrampoline)(meta);
        return;
    }
    if (g_joinPromptError) {
        g_joinPromptError = false;
        g_joinPromptActive = false;
        HideJoinPasswordWindow(meta);
        return;
    }
    char currentIp[64] = {};
    uint16_t currentPort = static_cast<uint16_t>(kLanGamePort);
    if (g_joinPromptDirect) {
        void* addressBox = DirectAddressBox(g_joinPromptView);
        if (addressBox) ReadControlText(addressBox, currentIp, sizeof(currentIp));
    } else {
        void* config = LanScanSelectedConfig(g_joinPromptView);
        if (config) {
            strncpy_s(currentIp, sizeof(currentIp),
                RehostLegacyStringText(reinterpret_cast<const LegacyEngineString*>(
                    static_cast<char*>(config) + kLanEntryAddressOffset)), _TRUNCATE);
            currentPort = static_cast<uint16_t>(*reinterpret_cast<uint32_t*>(
                static_cast<char*>(config) + kLanEntryPortOffset));
        }
    }
    if (strcmp(currentIp, g_joinPromptIp) != 0 || currentPort != g_joinPromptPort) {
        g_joinPromptError = true;
        g_joinPromptActive = false;
        SetJoinPasswordHeading(meta, "Room changed. Please join again");
        return;
    }
    void* box = JoinPasswordEditBox(meta);
    char typed[128] = {};
    if (!box || !ReadControlText(box, typed, sizeof(typed)) ||
        JoinPasswordHash(typed) != g_joinPromptHash) {
        const bool headingSet = SetJoinPasswordHeading(meta, "Incorrect Password");
        if (box) SetControlText(box, headingSet ? "" : "Incorrect Password");
        HostJoinLog("lan_join: wrong password for the selected session");
        return;
    }
    g_joinPromptActive = false;
    g_joinPromptHash = 0;
    HideJoinPasswordWindow(meta);
    void* view = g_joinPromptView;
    g_joinPromptView = nullptr;
    HostJoinLog("lan_join: password accepted; joining the selected session");
    const bool direct = g_joinPromptDirect;
    g_joinPromptDirect = false;
    if (view && direct && g_directJoinTrampoline) {
        InvokeDirectJoin(view, g_directProbeIp);
    } else if (view && g_joinTrampoline) {
        reinterpret_cast<JoinHandlerFn>(g_joinTrampoline)(view);
    }
}

// FUN_00767140 reads naming_window's "edit" field as the direct IPv4
// address and connects on 1638. Query the host asynchronously before invoking
// that routine; a missing discovery reply must not bypass the password gate.
void* DirectAddressBox(void* view) {
    if (!view || !RehostReadableBytes(static_cast<char*>(view) + 0x36C,
                                     sizeof(void*))) return nullptr;
    void* window = *reinterpret_cast<void**>(static_cast<char*>(view) + 0x36C);
    return window ? FindNamedControl(window, 0x40, "edit") : nullptr;
}

void DirectJoinError(void* view, const char* message) {
    (void)view;
    wchar_t wide[256] = {};
    MultiByteToWideChar(CP_ACP,0,message,-1,wide,256);
    LobbyPasswordUi::Error(wide);
}

// Accepts a dotted IPv4 or a host name and returns the dotted IPv4 the native
// join (FUN_00767140) must receive. getaddrinfo is synchronous; the Join button
// is the only caller, so a slow DNS answer only delays that click.
bool ResolveDirectHost(const char* typed, char* resolved, size_t resolvedSize) {
    if (!typed || !resolved || resolvedSize == 0) return false;
    resolved[0] = '\0';
    char host[128] = {};
    if (strncpy_s(host, sizeof(host), typed, _TRUNCATE) != 0) return false;
    char* start = host;
    while (*start == ' ' || *start == '\t') ++start;
    char* end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t' ||
                           end[-1] == '\r' || end[-1] == '\n')) {
        --end;
    }
    *end = '\0';
    if (!start[0]) return false;

    IN_ADDR ipv4 = {};
    if (InetPtonA(AF_INET, start, &ipv4) == 1) {
        return strncpy_s(resolved, resolvedSize, start, _TRUNCATE) == 0;
    }

    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(start, nullptr, &hints, &result) != 0 || !result) {
        return false;
    }
    bool ok = false;
    for (addrinfo* entry = result; entry; entry = entry->ai_next) {
        if (entry->ai_family != AF_INET || !entry->ai_addr) continue;
        const sockaddr_in* address =
            reinterpret_cast<const sockaddr_in*>(entry->ai_addr);
        char numeric[64] = {};
        if (InetNtopA(AF_INET, const_cast<IN_ADDR*>(&address->sin_addr),
                      numeric, sizeof(numeric))) {
            ok = strncpy_s(resolved, resolvedSize, numeric, _TRUNCATE) == 0;
            if (ok) break;
        }
    }
    freeaddrinfo(result);
    return ok;
}

// The native direct-join routine reads naming_window's "edit" text at entry and
// copies it into a local legacy string. Substitute the resolved IPv4 for that
// synchronous read, then put the typed host name back so the dialog keeps what
// the user wrote.
void InvokeDirectJoin(void* view, const char* resolved) {
    if (!view || !g_directJoinTrampoline || !resolved || !resolved[0]) return;
    void* box = DirectAddressBox(view);
    char typed[64] = {};
    bool substituted = false;
    if (box && ReadControlText(box, typed, sizeof(typed))) {
        IN_ADDR numeric = {};
        if (InetPtonA(AF_INET, typed, &numeric) != 1) {
            substituted = SetControlText(box, resolved);
            if (!substituted) {
                DirectJoinError(view, "Could not prepare the resolved address. Connection cancelled.");
                return;
            }
        }
    }
    reinterpret_cast<JoinHandlerFn>(g_directJoinTrampoline)(view);
    if (substituted) SetControlText(box, typed);
}

void __fastcall v2dll_DirectJoinGate(void* self, void* edx) {
    (void)edx;
    if (!g_directJoinTrampoline) return;
    ResetJoinPromptState();
    g_directProbePending = false;
    char address[64] = {};
    char resolved[64] = {};
    void* box = DirectAddressBox(self);
    if (!box || !ReadControlText(box, address, sizeof(address))) {
        DirectJoinError(self, "Enter an IP address or host name");
        return;
    }
    if (!ResolveDirectHost(address, resolved, sizeof(resolved))) {
        DirectJoinError(self, address[0]
            ? "Could not resolve host name. Check the address and your connection."
            : "Enter an IP address or host name");
        return;
    }
    if (!g_lanScan || !LanScanEnsureSocket()) {
        DirectJoinError(self, "Unable to verify room password");
        return;
    }
    LanScanEnsureInstance();
    strncpy_s(g_directProbeTyped, sizeof(g_directProbeTyped), address, _TRUNCATE);
    strncpy_s(g_directProbeIp, sizeof(g_directProbeIp), resolved, _TRUNCATE);
    g_directProbeView = self;
    g_directProbeStarted = GetTickCount();
    g_directProbeSent = g_directProbeStarted - 500;
    g_directProbePending = true;
    HostJoinLog("lan_join: direct host '%s' resolved to %s; probing the room",
                g_directProbeTyped, g_directProbeIp);
}

void DirectJoinProbeTick(bool onMenu, DWORD now) {
    if (!g_directProbePending) return;
    char address[64] = {};
    void* box = onMenu ? DirectAddressBox(g_directProbeView) : nullptr;
    // Changing the address or leaving/cancelling the address dialog cancels
    // this attempt. Never join a different endpoint after checking a password.
    void* window = onMenu && g_directProbeView
        ? *reinterpret_cast<void**>(static_cast<char*>(g_directProbeView) + 0x36C)
        : nullptr;
    if (!box || !window ||
        !RehostReadableBytes(static_cast<char*>(window) + 0x67, 1) ||
        !*reinterpret_cast<unsigned char*>(static_cast<char*>(window) + 0x67) ||
        !ReadControlText(box, address, sizeof(address)) ||
        strcmp(address, g_directProbeTyped) != 0) {
        g_directProbePending = false;
        return;
    }
    const int index = LanScanFindEntryByEndpoint(g_directProbeIp,
                                                static_cast<uint16_t>(kLanGamePort));
    if (index >= 0 && static_cast<LONG>(g_lanScanEntries[index].lastSeen -
                                      g_directProbeStarted) >= 0) {
        g_directProbePending = false;
        const uint32_t hash = g_lanScanEntries[index].passwordHash;
        HostJoinLog("password-ui-v3: direct room '%s' (%s) protection=%s",
                    g_directProbeTyped, g_directProbeIp,
                    hash ? "protected" : "public");
        if (LobbyPasswordUi::Ask(hash, JoinPasswordHash)) {
            ResetJoinPromptState();
            InvokeDirectJoin(g_directProbeView, g_directProbeIp);
        }
        return;
    }
    if (now - g_directProbeStarted >= 4000) {
        g_directProbePending = false;
        HostJoinLog("lan_join: direct host '%s' (%s) did not answer the discovery "
                    "query on UDP %u; check that the host is in the lobby with this "
                    "DLL and that the port is reachable",
                    g_directProbeTyped, g_directProbeIp,
                    static_cast<unsigned>(g_lanScanPort));
        DirectJoinError(g_directProbeView, "Unable to verify room password");
        return;
    }
    if (now - g_directProbeSent >= 500) {
        g_directProbeSent = now;
        sockaddr_in target = {};
        target.sin_family = AF_INET;
        target.sin_port = htons(static_cast<u_short>(g_lanScanPort));
        InetPtonA(AF_INET, g_directProbeIp, &target.sin_addr);
        char query[160] = {};
        const int length = _snprintf_s(query, sizeof(query), _TRUNCATE,
                                       "V2DLLSCAN\037Q\037%s\n", g_lanScanInstance);
        if (length > 0) LanScanSendPacket(query, length, &target);
    }
}

bool InstallJoinPasswordHooks(uintptr_t imageBase) {
    if (!imageBase) return false;
    unsigned char list[10] = {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0,0,0,0};
    unsigned char direct[10] = {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0,0,0,0};
    const uint32_t listTarget =
        static_cast<uint32_t>(imageBase + kMpJoinHandlerOperandRva);
    const uint32_t directTarget =
        static_cast<uint32_t>(imageBase + kMpJoinConfirmOperandRva);
    memcpy(list + 6, &listTarget, sizeof(listTarget));
    memcpy(direct + 6, &directTarget, sizeof(directTarget));
    if (memcmp(reinterpret_cast<const void*>(imageBase + kMpJoinHandlerRva),
               list, sizeof(list)) ||
        memcmp(reinterpret_cast<const void*>(imageBase + kMpJoinConfirmRva),
               direct, sizeof(direct))) {
        HostJoinLog("password-ui-v3: unsupported executable; hooks NOT installed");
        LobbyPasswordUi::Error(L"Password protection unavailable: incompatible game executable. Do not use this build for protected rooms.");
        return false;
    }
    if (!InstallEntryHook(imageBase, kMpJoinHandlerRva, list, sizeof(list),
                          reinterpret_cast<void*>(&v2dll_JoinGate),
                          &g_joinTrampoline) ||
        !InstallEntryHook(imageBase, kMpJoinConfirmRva, direct, sizeof(direct),
                          reinterpret_cast<void*>(&v2dll_DirectJoinGate),
                          &g_directJoinTrampoline)) {
        LobbyPasswordUi::Error(L"Could not install password protection. Do not join protected rooms with this build.");return false;
    }
    HostJoinLog("password-ui-v3: independent Windows dialog; list and direct hooks installed");
    return true;
}

void LanScanSendBeacon(const sockaddr_in* destination, void* manager) {
    char player[64] = {};
    char game[128] = {};
    char checksum[16] = {};
    char mod[128] = {};
    char password[128] = {};
    LanScanReadPlayerName(player, sizeof(player));
    LanScanReadGameName(manager, game, sizeof(game));
    LanScanReadChecksum(checksum, sizeof(checksum));
    LanScanReadModName(mod, sizeof(mod));
    LanScanReadHostPassword(manager, password, sizeof(password));
    if (!g_lanHostPasswordReady) {
        // No host dialog was seen (a rehost can create the room directly), or
        // the installation has no password field. The plugin password is empty
        // in that case; keep advertising so the room is listed. The game's own
        // password (if any) is still enforced by the native join flow.
        static bool loggedUnknown = false;
        if (g_log && !loggedUnknown) {
            loggedUnknown = true;
            HostJoinLog("lan_scan: host password not read yet; beacons advertise an "
                        "open plugin room (install interface/password.gui to set one)");
        }
        password[0] = '\0';
    }
    if (!player[0]) strncpy_s(player, sizeof(player), "Host", _TRUNCATE);
    if (!game[0]) strncpy_s(game, sizeof(game), "LobbySession", _TRUNCATE);
    const uint32_t passwordHash = JoinPasswordHash(password);
    static uint32_t lastAdvertisedHash = 0;
    if (passwordHash != lastAdvertisedHash) {
        lastAdvertisedHash = passwordHash;
        if (passwordHash) {
            HostJoinLog("lan_scan: host password set; beacon advertises hash %08X",
                        passwordHash);
        } else {
            HostJoinLog("lan_scan: host password cleared; beacon advertises no password");
        }
    }
    char message[640] = {};
    const int length = _snprintf_s(
        message, sizeof(message), _TRUNCATE,
        "V2DLLSCAN\037B\037%s\037%s\037%s\037%s\037%s\037%u\037%08X\n",
        g_lanScanInstance, player, game, checksum, mod,
        static_cast<unsigned>(kLanGamePort), passwordHash);
    if (length > 0) LanScanSendPacket(message, length, destination);
}

LanScanEntry* LanScanFindOrCreate(const char* instance) {
    for (int i = 0; i < g_lanScanEntryCount; ++i) {
        if (strcmp(g_lanScanEntries[i].instance, instance) == 0) {
            return &g_lanScanEntries[i];
        }
    }
    if (g_lanScanEntryCount < kLanMaxEntries) {
        return &g_lanScanEntries[g_lanScanEntryCount++];
    }
    int oldest = 0;
    for (int i = 1; i < g_lanScanEntryCount; ++i) {
        if (g_lanScanEntries[i].lastSeen < g_lanScanEntries[oldest].lastSeen) {
            oldest = i;
        }
    }
    return &g_lanScanEntries[oldest];
}

void LanScanHandleBeacon(char** tokens, int count, const sockaddr_in* from) {
    if (count < 9 || strlen(tokens[8]) != 8 || strspn(tokens[8], "0123456789ABCDEFabcdef") != 8) return;
    if (!tokens[2][0] || strcmp(tokens[2], g_lanScanInstance) == 0) return;
    char ip[64] = {};
    if (!InetNtopA(AF_INET, &from->sin_addr, ip, sizeof(ip))) return;
    LanScanEntry* entry = LanScanFindOrCreate(tokens[2]);
    if (!entry) return;
    const bool isNew = entry->instance[0] == '\0';
    LanScanCopyField(entry->instance, sizeof(entry->instance), tokens[2]);
    LanScanCopyField(entry->player, sizeof(entry->player), tokens[3]);
    LanScanCopyField(entry->game, sizeof(entry->game), tokens[4]);
    LanScanCopyField(entry->checksum, sizeof(entry->checksum), tokens[5]);
    LanScanCopyField(entry->mod, sizeof(entry->mod), tokens[6]);
    LanScanCopyField(entry->ip, sizeof(entry->ip), ip);
    int port = atoi(tokens[7]);
    if (port <= 0 || port > 65535) port = static_cast<int>(kLanGamePort);
    entry->port = static_cast<uint16_t>(port);
    // Field 8 is the optional password hash. Beacons from older builds stop at
    // the port, so the hash resets to 0 (no password) instead of going stale.
    entry->passwordHash = (count > static_cast<int>(kLanPasswordField))
        ? static_cast<uint32_t>(strtoul(tokens[kLanPasswordField], nullptr, 16))
        : 0u;
    entry->lastSeen = GetTickCount();
    if (isNew) {
        HostJoinLog("lan_scan: found '%s %s %s' from %s (%s) at %s:%u; password=%s",
                    entry->player, entry->game, entry->checksum, entry->player,
                    entry->mod[0] ? entry->mod : "vanilla", entry->ip,
                    static_cast<unsigned>(entry->port),
                    entry->passwordHash ? "protected" : "none");
    }
}

int LanScanSplit(char* text, char** tokens, int maxTokens) {
    int count = 0;
    char* cursor = text;
    while (cursor && count < maxTokens) {
        tokens[count++] = cursor;
        char* separator = strchr(cursor, '\037');
        if (!separator) break;
        *separator = '\0';
        cursor = separator + 1;
    }
    if (count > 0) {
        size_t length = strlen(tokens[count - 1]);
        while (length > 0 &&
               (tokens[count - 1][length - 1] == '\n' ||
                tokens[count - 1][length - 1] == '\r' ||
                tokens[count - 1][length - 1] == ' ')) {
            tokens[count - 1][--length] = '\0';
        }
    }
    return count;
}

void LanScanReceive(void* manager, bool inLobby) {
    for (int guard = 0; guard < 64; ++guard) {
        char buffer[1024] = {};
        sockaddr_in from = {};
        int fromLength = static_cast<int>(sizeof(from));
        const int received = recvfrom(
            g_lanScanSocket, buffer, static_cast<int>(sizeof(buffer)) - 1, 0,
            reinterpret_cast<sockaddr*>(&from), &fromLength);
        if (received == SOCKET_ERROR || received <= 0) break;
        buffer[received] = '\0';
        if (strncmp(buffer, "V2DLLSCAN\037", 10) != 0) continue;
        char* tokens[10] = {};
        const int count = LanScanSplit(buffer, tokens, 10);
        if (count < 2) continue;
        if (strcmp(tokens[1], "Q") == 0) {
            if (inLobby) LanScanSendBeacon(&from, manager);
        } else if (strcmp(tokens[1], "B") == 0) {
            LanScanHandleBeacon(tokens, count, &from);
        }
    }
}

void LanScanExpire(DWORD now) {
    const int before = g_lanScanEntryCount;
    int write = 0;
    for (int i = 0; i < g_lanScanEntryCount; ++i) {
        if ((now - g_lanScanEntries[i].lastSeen) <= g_lanScanTimeoutMs) {
            if (write != i) g_lanScanEntries[write] = g_lanScanEntries[i];
            ++write;
        }
    }
    g_lanScanEntryCount = write;
    if (before > 0 && write == 0) g_lanScanForceMerge = true;
}

void LanScanFreeConfigStrings(unsigned char* config) {
    if (!g_gameImageBase) return;
    using FreeFn = void (__cdecl*)(void*);
    const FreeFn freeFunction = reinterpret_cast<FreeFn>(g_gameImageBase + kGameFreeRva);
    static const uint32_t offsets[4] = {0x08, 0x24, 0x40, 0x84};
    for (int i = 0; i < 4; ++i) {
        LegacyEngineString* value =
            reinterpret_cast<LegacyEngineString*>(config + offsets[i]);
        if (value->capacity >= 16) {
            void* heap = *reinterpret_cast<void**>(value->buffer);
            if (heap) freeFunction(heap);
            value->capacity = 15;
            value->size = 0;
            value->buffer[0] = '\0';
        }
    }
}

void LanScanAppendEntry(void* list, const LanScanEntry& entry) {
    if (!list || !g_gameImageBase) return;
    alignas(4) unsigned char config[0xB0] = {};
    *reinterpret_cast<uint32_t*>(config + 0x00) =
        static_cast<uint32_t>(g_gameImageBase + kLanSessionConfigVtableRva);
    *reinterpret_cast<uint32_t*>(config + 0x04) = kLanEntryKind;
    *reinterpret_cast<uint32_t*>(config + 0x5C) = 0;
    *reinterpret_cast<uint32_t*>(config + 0x60) = 7;
    *reinterpret_cast<uint32_t*>(config + 0x64) = 1;
    *reinterpret_cast<uint32_t*>(config + kLanEntryPortOffset) =
        entry.port ? entry.port : kLanGamePort;
    *reinterpret_cast<uint32_t*>(config + 0x6C) = 0;
    *reinterpret_cast<uint32_t*>(config + 0x70) =
        static_cast<uint32_t>(g_gameImageBase + kLanVersionVtableRva);
    InitLegacyEngineString(
        reinterpret_cast<LegacyEngineString*>(config + kLanEntryNameOffset), "");
    InitLegacyEngineString(
        reinterpret_cast<LegacyEngineString*>(config + kLanEntryVisibleOffset), "");
    InitLegacyEngineString(
        reinterpret_cast<LegacyEngineString*>(config + kLanEntryAddressOffset), "");
    InitLegacyEngineString(
        reinterpret_cast<LegacyEngineString*>(config + kLanEntryModOffset), "");
    // The room name is forced so every discovered session reads the same label
    // regardless of what the host named its game. Single spaces only: the row is
    // "My game <player> <checksum>", with the checksum at the end of the line.
    char visible[224] = {};
    LanScanBuildVisibleLabel(entry, visible, sizeof(visible));
    RehostSetString(config, kLanEntryNameOffset, "LobbySession");
    RehostSetString(config, kLanEntryVisibleOffset, visible);
    RehostSetString(config, kLanEntryAddressOffset, entry.ip);
    RehostSetString(config, kLanEntryModOffset, entry.mod);
    using AppendFn = void (__thiscall*)(void* list, void* value);
    const AppendFn append = reinterpret_cast<AppendFn>(g_gameImageBase + kLanAppendRva);
    if (append) append(list, config);
    LanScanFreeConfigStrings(config);
}

// Called from the merge thunk right after FUN_007688F0 rebuilt the list. ESI at
// the call site is CMultiplayerMenuView+0x374, which the thunk forwards here.
extern "C" void __cdecl v2dll_MpMergeInsert(void* list) {
    if (!list || !g_gameImageBase) return;
    if (g_lanScanEntryCount <= 0) return;
    if (!RehostReadableBytes(list, 0x0C)) return;
    __try {
        for (int i = 0; i < g_lanScanEntryCount; ++i) {
            LanScanAppendEntry(list, g_lanScanEntries[i]);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        HostJoinLog("lan_scan: inserting the discovered sessions faulted; the native "
                    "list is kept");
    }
}

extern "C" __declspec(naked) void v2dll_MpMergeThunk() {
    // Entry: [esp] = return address, [esp+4] = incoming list, ESI = list at
    // CMultiplayerMenuView+0x374. FUN_007688F0 pops its argument with RET 4, so
    // the copy pushed here is consumed by the original and our RET 4 consumes
    // the caller's copy.
    __asm {
        pushfd
        pushad
        push dword ptr [esp + 40]
        call dword ptr [g_v2dllLanMergeOriginal]
        push esi
        call v2dll_MpMergeInsert
        add esp, 4
        popad
        popfd
        ret 4
    }
}

// Called from the scan-branch thunk. `nativeActive` is the engine's own
// "scan running" flag (AL after `test al,al`). When it turns on, the user
// pressed Scan or the engine started a scan: drop our cached sessions so the
// rebuilt list cannot keep a host that already stopped hosting. The periodic
// queries repopulate the list as soon as a host answers again.
extern "C" int __cdecl v2dll_LanScanBranch(int nativeActive) {
    static bool scanCleared = false;
    if (nativeActive) {
        if (!scanCleared) {
            scanCleared = true;
            g_lanScanEntryCount = 0;
            InterlockedExchange(&g_v2dllLanEntryCount, 0);
            g_lanScanLastQuery = 0;  // force the next tick to query immediately
            HostJoinLog("lan_scan: Scan started; cleared discovered sessions and "
                        "re-querying (hosts that stopped hosting disappear)");
        }
        return 1;
    }
    scanCleared = false;
    if (g_lanScanForceMerge) {
        g_lanScanForceMerge = false;
        return 1;
    }
    return g_lanScanEntryCount > 0 ? 1 : 0;
}

extern "C" __declspec(naked) void v2dll_MpScanBranchThunk() {
    // Replaces `je 0x7645FD` (scan inactive). The flags still hold the native
    // `test al,al`; pass AL to the C helper, which decides whether the native
    // merge runs. Returning normally executes the merge; the skip path pops the
    // CALL return address and jumps to the native "no results" branch.
    __asm {
        pushfd
        pushad
        movzx eax, al
        push eax
        call v2dll_LanScanBranch
        add esp, 4
        mov dword ptr [g_v2dllLanBranchTake], eax
        popad
        popfd
        cmp dword ptr [g_v2dllLanBranchTake], 0
        je lan_scan_branch_skip
        ret
    lan_scan_branch_skip:
        add esp, 4
        jmp dword ptr [g_v2dllLanNotActive]
    }
}

void LanScanTickFrontend(void* manager) {
    if (!g_lanScan || !manager || !g_gameImageBase) {
        InterlockedExchange(&g_v2dllLanEntryCount, 0);
        return;
    }
    LanScanEnsureInstance();
    if (!LanScanEnsureSocket()) {
        InterlockedExchange(&g_v2dllLanEntryCount, 0);
        return;
    }
    const DWORD now = GetTickCount();
    const int screen = RehostScreenIndex(manager);
    const int sessionMode =
        *reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva);
    const bool onMenu = screen == static_cast<int>(kMpFrontendScreen);
    const bool inLobby = screen == static_cast<int>(kLobbyScreen) && sessionMode == 1;

    LanScanReceive(manager, inLobby);
    DirectJoinProbeTick(onMenu, now);

    if (inLobby && (now - g_lanScanLastBeacon) >= g_lanScanIntervalMs) {
        g_lanScanLastBeacon = now;
        LanScanSendBeacon(nullptr, manager);
    }
    if (onMenu) {
        if ((now - g_lanScanLastQuery) >= g_lanScanIntervalMs) {
            g_lanScanLastQuery = now;
            LanScanSendQuery();
            LanScanSendDirectQueries(now);
        }
        LanScanExpire(now);
    } else {
        // Leaving the multiplayer frontend: drop the cached sessions and ask for
        // one merge so the next frontend frame rebuilds the list without rows
        // from the previous visit.
        if (g_lanScanEntryCount > 0) g_lanScanForceMerge = true;
        g_lanScanEntryCount = 0;
    }
    InterlockedExchange(&g_v2dllLanEntryCount, onMenu ? g_lanScanEntryCount : 0);
}

void LanScanTickFrontendGuarded(void* manager) {
    __try {
        LanScanTickFrontend(manager);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        const DWORD exceptionCode = GetExceptionCode();
        g_lanScan = false;
        g_lanScanEntryCount = 0;
        g_lanScanForceMerge = true;
        InterlockedExchange(&g_v2dllLanEntryCount, 0);
        if (g_lanScanSocket != INVALID_SOCKET) {
            closesocket(g_lanScanSocket);
            g_lanScanSocket = INVALID_SOCKET;
        }
        if (g_lanScanWsaStarted) {
            WSACleanup();
            g_lanScanWsaStarted = false;
        }
        if (!g_lanScanFaultLogged) {
            g_lanScanFaultLogged = true;
            HostJoinLog("lan_scan: guarded exception 0x%08lX; discovery disabled for "
                        "this run, native lobby/game left active",
                        static_cast<unsigned long>(exceptionCode));
        }
    }
}

bool InstallLanScan(uintptr_t imageBase) {
    if (!imageBase) return false;
    g_v2dllLanNotActive = imageBase + kLanNotActiveRva;
    static const unsigned char mergeExpected[5] = {0xE8, 0x6E, 0x45, 0x00, 0x00};
    if (!PatchCall(imageBase, kLanMergeCallRva, kLanMergeRva, mergeExpected,
                   reinterpret_cast<uintptr_t>(&v2dll_MpMergeThunk),
                   &g_v2dllLanMergeOriginal)) {
        if (g_log) {
            HostJoinLog("lan_scan: merge CALL at RVA 0x%06X not patched; discovered "
                        "games will not be listed", kLanMergeCallRva);
        }
        return false;
    }
    static const unsigned char branchExpected[6] = {0x0F, 0x84, 0xAB, 0x02, 0x00, 0x00};
    unsigned char branchReplacement[6] = {0xE8, 0x00, 0x00, 0x00, 0x00, 0x90};
    const uintptr_t thunk = reinterpret_cast<uintptr_t>(&v2dll_MpScanBranchThunk);
    const int64_t delta = static_cast<int64_t>(thunk) -
        static_cast<int64_t>(imageBase + kLanScanBranchRva + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) {
        if (g_log) {
            HostJoinLog("lan_scan: scan-branch thunk is out of call range; the "
                        "vanilla Scan button keeps its native behavior");
        }
        return false;
    }
    const int32_t delta32 = static_cast<int32_t>(delta);
    memcpy(branchReplacement + 1, &delta32, sizeof(delta32));
    if (!PatchBytes(imageBase, kLanScanBranchRva, branchExpected, branchReplacement,
                    sizeof(branchReplacement), "lan_scan_branch")) {
        if (g_log) {
            HostJoinLog("lan_scan: scan branch at RVA 0x%06X not patched; the "
                        "discovered list cannot be rendered", kLanScanBranchRva);
        }
        return false;
    }
    if (g_log) {
        HostJoinLog("lan_scan active: UDP discovery on port %u every %u ms (timeout "
                    "%u ms); hosts beacon from the lobby and clients list "
                    "'My game player checksum' on the multiplayer frontend",
                    static_cast<unsigned>(g_lanScanPort),
                    static_cast<unsigned>(g_lanScanIntervalMs),
                    static_cast<unsigned>(g_lanScanTimeoutMs));
    }
    // Unsupported binaries produce an explicit warning; this build must not be used for protected rooms if the
    // join keeps working and only the password prompt is unavailable.
    if (InstallJoinPasswordHooks(imageBase)) {
        if (g_log) {
            HostJoinLog("lan_scan: join password gate installed (join RVA 0x%06X, "
                        "confirm RVA 0x%06X); hosts advertise a hash, clients get "
                        "the independent password-ui-v3 dialog",
                        kMpJoinHandlerRva, kMetaJoinButtonHandlerRva);
        }
    } else if (g_log) {
        HostJoinLog("lan_scan: join password gate NOT installed; hosting works "
                    "without a password and the native join path is untouched");
    }
    return true;
}

// Frontend manager per-frame hook. The native update runs first so the screen
// index and lobby session are current; then the rehost stage machine advances.
void __fastcall v2dll_FrontendUpdateHook(void* self, void* edx, int arg) {
    if (g_originalFrontendUpdate) g_originalFrontendUpdate(self, edx, arg);
    // Cache the manager for the join gate and the beacon, which run from engine
    // callbacks where the manager pointer is not in a register.
    if (RehostIsFrontendManager(self)) g_frontendManager = self;
    // Before the rehost stage machine: it may press Play in this frame, and the
    // cleanup must not run after the reloaded world has been loaded.
    CleanGameStateOnMenu("multiplayer frontend");
    // Retry the password file setup once the engine has loaded CSettings and
    // the active mod name is readable. The files are used by the next launch.
    if (InterlockedExchange(&g_passwordFilesPatchedAtFrontend, 1) == 0) {
        EnsurePasswordGuiFile(g_log);
        EnsureTempFrontendPassword(g_log);
    }
    RehostTickFrontend(self);
    LanScanTickFrontendGuarded(self);
    LanHostPasswordFieldTickGuarded(self);
}

// Rehost entry point shared by the Rehost button and the Ctrl+Alt+R shortcut.
// Only the host saves and returns everyone to the frontend; a client asking for
// a rehost is ignored (the button is shared by the GUI, but the session is
// owned by the host).
void RehostBeginHost(void* app, const char* source) {
    if (!app || !g_gameImageBase) return;
    const int sessionMode = *reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva);
    if (sessionMode != 1) {
        if (InterlockedIncrement(&g_rehostClientBlockedLogged) == 1 && g_log) {
            HostJoinLog("rehost: only the host can rehost (%s ignored)", source);
        }
        return;
    }
    if (InterlockedExchange(&g_rehostRequested, 1) != 0) return;

    InterlockedExchange(&g_rehostNativeHostPressed, 0);
    InterlockedExchange(&g_rehostPlayMissingLogged, 0);
    InterlockedExchange(&g_rehostLobbySessionLogged, 0);
    InterlockedExchange(&g_rehostLobbyNavLogged, 0);

    // Undo a patch left behind by a previous run before starting a new one.
    RehostSetLandlessMenuPatch(false);

    LegacyEngineString path;
    InitLegacyEngineString(&path, "");
    ResolveRehostSavePath();
    // The path can be longer than the 15-byte short-string buffer (a mod folder
    // name is part of it), so assign it through the engine's own std::string.
    RehostSetString(&path, 0, g_rehostSavePath);
    const SaveGameFn saveGame = reinterpret_cast<SaveGameFn>(g_gameImageBase + kSaveGameRva);
    if (g_log) {
        HostJoinLog("rehost: %s by the host; saving '%s' before returning everyone to the lobby",
              source, g_rehostSavePath);
    }
    __try {
        saveGame(&path, app);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (g_log) {
            HostJoinLog("rehost: the native save handler faulted; aborting the rehost");
        }
        RehostSetStage(kRehostDone, "save faulted");
        return;
    }
    // Do NOT replay the vanilla Quit button here. That handler builds one
    // "player lost" network command (type 0x18D, FUN_009E80F0) for every entry
    // in the lost-player list; doing that from the Rehost button crashed inside
    // that constructor. The native multiplayer teardown (0x1D22 branch,
    // 0x006568C0) already closes the session and notifies the remaining
    // clients, and it also frees the dialog together with the game object.
    // The game update hook raises 0x1D22 a few frames later so the socket has
    // time to flush the disconnect before the state switch.
    g_rehostSettleCounter = static_cast<int>(g_rehostSettleFrames);
    InterlockedExchange(&g_rehostFrontendRequested, 0);
    InterlockedExchange(&g_rehostFrontendRequests, 0);
    InterlockedExchange(&g_rehostMainMenuLogged, 0);
    g_rehostLastFrontendRequestTick = GetTickCount();
    g_rehostStartTick = GetTickCount();
    g_rehostLastLoggedManager = nullptr;
    g_rehostLastLoggedScreen = -1;
    RehostSetStage(kRehostHostWaitFrontend,
                   "save written; waiting to leave the game");
    if (g_log) {
        HostJoinLog("rehost: save written; leaving the game after %u frames so the quit "
              "notifications reach every client (they return to the menu without saving); "
              "clients auto-join in %u ms and the host loads '%s' after %u ms",
              g_rehostSettleFrames, g_rehostClientJoinDelayMs, g_rehostSavePath,
              g_rehostHostLobbyWaitMs);
    }
}

// Rehost button handler: the app object is stored in the window at +4.
void __fastcall v2dll_RehostClicked(void* window) {
    if (!window || !g_gameImageBase) return;
    void* app = *reinterpret_cast<void**>(static_cast<char*>(window) + 4);
    if (!app) return;
    RehostBeginHost(app, "Rehost button");
}

// Ctrl+Alt+R shortcut, polled once per game frame. Edge detection keeps one
// press to one rehost; a short cooldown covers a key repeat or a double tap.
void RehostPollHotkey() {
    if (!g_autoRehost || !g_gameImageBase) return;
    const bool down = (GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
                      (GetAsyncKeyState(VK_MENU) & 0x8000) &&
                      (GetAsyncKeyState('R') & 0x8000);
    if (!down) {
        InterlockedExchange(&g_rehostHotkeyDown, 0);
        return;
    }
    if (InterlockedExchange(&g_rehostHotkeyDown, 1) != 0) return;
    if ((GetTickCount() - g_rehostHotkeyLastTick) < 3000) return;
    g_rehostHotkeyLastTick = GetTickCount();
    if (*reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva) != 1) return;
    if (g_log) HostJoinLog("rehost: Ctrl+Alt+R pressed by the host");
    RehostBeginHost(RehostAppObject(), "Ctrl+Alt+R");
}

// Defined below: redirects the dialog's CONT_AI button to the validated wrapper.
void InstallPlayerLostAiGuard(void* window);

// The Rehost delegate must live *outside* the player-lost window object.
// The only free area of that object is +0x70 … +0x8C (0x1C bytes), but the
// shared callback vtable reads the delegate at +0x08, +0x0C, +0x10, +0x14,
// +0x18, +0x1C, +0x20, +0x24 and +0x28 (slots 2, 4, 5, 3, 6, 8, 1, 9 and 7),
// so a 0x30-byte delegate at +0x70 reaches +0x9C and overlaps the lost-player
// list head/tail/count at +0x90/+0x94/+0x98. Once mode 5 filled that list, any
// event dispatched to slot 1/7/9 jumped to the list head/tail/count and crashed
// the game. A single static delegate is enough: old dialogs are hidden before a
// new one is built, and `self` always points at the current window.
GuiCallbackDelegate g_rehostDelegate = {};
void* g_rehostDelegateWindow = nullptr;

// Add the Rehost button to player_lost_window after the native builder has
// created the dialog and register the static delegate on the rehost_button
// control listener. `g_rehostDelegateWindow` is the "already registered on this
// very window object" marker, so a reused address for a fresh dialog still
// works while the delegate itself never lands inside the window object.
void RegisterRehostButton(void* window) {
    if (!window || !g_gameImageBase) return;
    const uintptr_t handler =
        reinterpret_cast<uintptr_t>(&v2dll_RehostClicked);
    if (g_rehostDelegateWindow == window &&
        g_rehostDelegate.handler == reinterpret_cast<void*>(handler)) {
        return;
    }
    void* windowControl = *reinterpret_cast<void**>(static_cast<char*>(window) +
                                                    kPlayerLostWindowControlOffset);
    void* button = FindNamedControl(windowControl, kWindowGetControlSlot, "rehost_button");
    if (!button) {
        if (InterlockedIncrement(&g_rehostButtonMissingLogged) == 1 && g_log) {
            HostJoinLog("rehost: player_lost_window has no rehost_button; add it to "
                  "interface/ingamelobby.gui and restart the game");
        }
        return;
    }
    g_rehostDelegate.vtable = reinterpret_cast<void*>(g_gameImageBase + kGuiCallbackVtableRva);
    g_rehostDelegate.self = window;
    g_rehostDelegate.handler = reinterpret_cast<void*>(handler);
    // The shared delegate vtable dispatches other events to +0x0C … +0x28;
    // those fields must be null so a stray event is a no-op.
    void** slots = reinterpret_cast<void**>(&g_rehostDelegate);
    const size_t slotCount = sizeof(GuiCallbackDelegate) / sizeof(void*);
    for (size_t i = 3; i < slotCount; ++i) slots[i] = nullptr;
    if (!ControlHasListener(button, &g_rehostDelegate)) {
        RegisterGuiCallback(button, &g_rehostDelegate);
    }
    g_rehostDelegateWindow = window;
    if (g_log) {
        HostJoinLog("rehost: Rehost button registered on player_lost_window (control 0x%08X, "
              "delegate 0x%08X)",
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(button)),
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(&g_rehostDelegate)));
    }
}

// Replaces the game-object player_lost_window slot. The native builder runs
// first so the vanilla pause/dialog state is unchanged; then the Rehost button
// is wired up. The button replaces the old automatic save+return behaviour.
void __fastcall v2dll_PlayerLostWindowHook(void* app) {
    if (g_originalPlayerLostWindow) g_originalPlayerLostWindow(app);
    if (!app || !g_gameImageBase) return;
    // Only the host owns this dialog (and can hand a country to the AI).
    if (*reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva) != 1) return;
    void* window = *reinterpret_cast<void**>(static_cast<char*>(app) +
                                             kPlayerLostWindowObjectOffset);
    if (!window) return;
    // Guard the AI button on every dialog, even when auto_rehost is off.
    InstallPlayerLostAiGuard(window);
    if (!g_autoRehost) return;
    // A fresh dialog is a fresh chance to rehost.
    InterlockedExchange(&g_rehostRequested, 0);
    RegisterRehostButton(window);
}

// Marks that the local client lost the host. Called from the only instruction
// that raises 0x1D22 (see kMpSessionEndFlagRva), so it cannot be confused with
// a voluntary quit to the menu.
extern "C" void __cdecl v2dll_MpSessionEndMark() {
    if (!g_gameImageBase) return;
    if (*reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva) != 2) return;
    if (InterlockedExchange(&g_rehostClientSessionEnded, 1) == 0 && g_autoRehost &&
        InterlockedCompareExchange(&g_rehostStage, 0, 0) == static_cast<LONG>(kRehostIdle)) {
        // The host pressed Rehost and the native teardown reached this client.
        // Give the "player lost" notification a few frames to flush, then the
        // game update hook sends the client to the menu without saving.
        g_rehostSettleCounter = static_cast<int>(g_rehostSettleFrames);
        InterlockedExchange(&g_rehostFrontendRequested, 0);
        InterlockedExchange(&g_rehostFrontendRequests, 0);
        HostJoinLog("rehost: host-left order received; this client will return to the "
                    "menu without saving");
    }
}

// Replaces `mov byte ptr [ebx+0x1D22], 1` (7 bytes) with a call to the marker
// plus two NOPs. EBX holds the game object; every register and the flags are
// preserved so the surrounding native code is unaffected.
extern "C" __declspec(naked) void v2dll_MpSessionEndThunk() {
    __asm {
        pushfd
        pushad
        mov byte ptr [ebx + 0x1D22], 1
        call v2dll_MpSessionEndMark
        popad
        popfd
        ret
    }
}

bool InstallAutoRehost(uintptr_t imageBase) {
    if (!imageBase) return false;
    g_gameImageBase = imageBase;
    if (g_autoRehost) {
        g_originalPlayerLostWindow =
            reinterpret_cast<PlayerLostWindowFn>(imageBase + kPlayerLostWindowRva);
        if (!PatchVtableAbsolute(imageBase, kPlayerLostWindowSlotRva,
                                 imageBase + kPlayerLostWindowRva,
                                 reinterpret_cast<uintptr_t>(&v2dll_PlayerLostWindowHook),
                                 "auto_rehost")) {
            if (g_log) {
                HostJoinLog("auto_rehost: vtable slot RVA 0x%06X does not hold the player-lost "
                      "window builder; native behavior retained", kPlayerLostWindowSlotRva);
            }
            g_originalPlayerLostWindow = nullptr;
            return false;
        }
        if (g_log) {
            HostJoinLog("auto_rehost active at player-lost vtable slot RVA 0x%06X; the host gets a "
                  "Rehost button that saves '%s' and returns to the lobby",
                  kPlayerLostWindowSlotRva, g_rehostSavePath);
        }
    }

    g_gotoFrontendScreenTarget = imageBase + kGotoFrontendScreenRva;

    // Detect the vanilla "host disconnected" path (0x1D22) so clients only
    // auto-join when the session really ended, not when they quit on purpose.
    {
        static const unsigned char sessionEndExpected[7] = {
            0xC6, 0x83, 0x22, 0x1D, 0x00, 0x00, 0x01};
        unsigned char sessionEndReplacement[7] = {
            0xE8, 0x00, 0x00, 0x00, 0x00, 0x90, 0x90};
        const uintptr_t sessionEndTarget =
            reinterpret_cast<uintptr_t>(&v2dll_MpSessionEndThunk);
        const int64_t sessionEndDelta = static_cast<int64_t>(sessionEndTarget) -
            static_cast<int64_t>(imageBase + kMpSessionEndFlagRva + 5);
        if (sessionEndDelta < INT32_MIN || sessionEndDelta > INT32_MAX) {
            if (g_log) {
                HostJoinLog("auto_rehost: session-end hook is out of call range "
                      "(delta=%lld); clients will not auto-join",
                      static_cast<long long>(sessionEndDelta));
            }
        } else {
            const int32_t delta32 = static_cast<int32_t>(sessionEndDelta);
            memcpy(sessionEndReplacement + 1, &delta32, sizeof(delta32));
            if (PatchBytes(imageBase, kMpSessionEndFlagRva, sessionEndExpected,
                           sessionEndReplacement, sizeof(sessionEndReplacement),
                           "auto_rehost_session_end")) {
                if (g_log) {
                    HostJoinLog("auto_rehost: client session-end hook active at RVA 0x%06X",
                          kMpSessionEndFlagRva);
                }
            } else if (g_log) {
                HostJoinLog("auto_rehost: session-end flag at RVA 0x%06X not patched; "
                      "clients will not auto-join", kMpSessionEndFlagRva);
            }
        }
    }

    g_originalGameUpdate = reinterpret_cast<GameUpdateFn>(imageBase + kGameUpdateRva);
    g_originalFrontendUpdate =
        reinterpret_cast<FrontendUpdateFn>(imageBase + kFrontendUpdateRva);
    if (PatchVtableAbsolute(imageBase, kGameUpdateSlotRva,
                            imageBase + kGameUpdateRva,
                            reinterpret_cast<uintptr_t>(&v2dll_GameUpdateHook),
                            "auto_rehost_game_tick")) {
        if (g_log) {
            HostJoinLog("auto_rehost: game-object frame hook active at vtable slot RVA 0x%06X",
                  kGameUpdateSlotRva);
        }
    } else {
        g_originalGameUpdate = nullptr;
        if (g_log) {
            HostJoinLog("auto_rehost: game-object frame slot RVA 0x%06X does not hold the "
                  "native update; automatic host flow disabled", kGameUpdateSlotRva);
        }
    }
    if (PatchVtableAbsolute(imageBase, kFrontendUpdateSlotRva,
                            imageBase + kFrontendUpdateRva,
                            reinterpret_cast<uintptr_t>(&v2dll_FrontendUpdateHook),
                            "auto_rehost_frontend_tick")) {
        if (g_log) {
            HostJoinLog("auto_rehost: frontend frame hook active at vtable slot RVA 0x%06X",
                  kFrontendUpdateSlotRva);
        }
    } else {
        g_originalFrontendUpdate = nullptr;
        if (g_log) {
            HostJoinLog("auto_rehost: frontend frame slot RVA 0x%06X does not hold the "
                  "native update; automatic client flow disabled", kFrontendUpdateSlotRva);
        }
    }
    // Safety net: if the host lands on the single-player main menu (vtable
    // 0x00E04CFC) instead of the multiplayer frontend, this hook restores the
    // temporary 0x1D21 patch and ends the flow instead of leaving it hanging.
    g_originalMainMenuUpdate =
        reinterpret_cast<GameUpdateFn>(imageBase + kMainMenuUpdateRva);
    if (PatchVtableAbsolute(imageBase, kMainMenuUpdateSlotRva,
                            imageBase + kMainMenuUpdateRva,
                            reinterpret_cast<uintptr_t>(&v2dll_MainMenuUpdateHook),
                            "auto_rehost_main_menu")) {
        if (g_log) {
            HostJoinLog("auto_rehost: single-player main-menu safety hook active at "
                  "vtable slot RVA 0x%06X", kMainMenuUpdateSlotRva);
        }
    } else {
        g_originalMainMenuUpdate = nullptr;
        if (g_log) {
            HostJoinLog("auto_rehost: main-menu slot RVA 0x%06X does not hold the native "
                  "update; a rehost that lands on the single-player menu will time out",
                  kMainMenuUpdateSlotRva);
        }
    }
    return true;
}

// Replacement for the CLobbyHumanItem secondary-vtable slot (FUN_00693D20).
// self is entry+0x1C; self+0x04 is the window control and self+0x0C is the
// native byte that makes the refresh hide button_kick when it is non-zero.
void __fastcall v2dll_LobbyEntryUpdateHook(void* self) {
    if (!self) return;
    if (g_hostOnlyKick && g_gameImageBase) {
        const int sessionMode = *reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva);
        if (sessionMode != 1) {
            // The native refresh hides button_kick when this byte is non-zero.
            // The previous revision zeroed it, which skipped the Hide() call and
            // left the kick button visible on every client.
            *reinterpret_cast<char*>(static_cast<char*>(self) + kLobbyEntryHideKickOffset) = 1;
        }
    }
    // The native per-row button_kick stays at its vanilla position from
    // interface/ingamelobby.gui (205,2). It used to be moved onto the player
    // flag at (23,5), which is why it looked like it was drawn over the flag
    // instead of beside the row. The in-game per-player buttons are the
    // separate `v2dll_kick` controls in menubar.gui.
    if (g_originalLobbyEntryUpdate) g_originalLobbyEntryUpdate(self);
}

bool InstallHostOnlyKick(uintptr_t imageBase) {
    if (!imageBase) return false;
    g_gameImageBase = imageBase;
    g_originalLobbyEntryUpdate =
        reinterpret_cast<LobbyEntryUpdateFn>(imageBase + kLobbyEntryUpdateRva);
    if (!PatchVtableAbsolute(imageBase, kLobbyEntryUpdateSlotRva,
                             imageBase + kLobbyEntryUpdateRva,
                             reinterpret_cast<uintptr_t>(&v2dll_LobbyEntryUpdateHook),
                             "host_only_kick")) {
        if (g_log) {
            g_log("host_only_kick: vtable slot RVA 0x%06X does not hold the expected entry refresh; native behavior retained",
                  kLobbyEntryUpdateSlotRva);
        }
        return false;
    }
    if (g_log) {
        g_log("host_only_kick active at vtable slot RVA 0x%06X; host_only=%u "
              "(row kick button keeps its .gui position)",
              kLobbyEntryUpdateSlotRva, static_cast<unsigned>(g_hostOnlyKick));
    }
    return true;
}

// Click-time guard for the native lobby kick. The visibility hook above only
// hides the control; a client that still reaches the handler (stale layout,
// another UI path, or a modified client) must not disconnect anyone. The native
// function is __stdcall and returns with RET 8.
extern "C" __declspec(naked) void v2dll_NativeKickHostGuard() {
    __asm {
        mov eax, dword ptr [g_gameImageBase]
        test eax, eax
        jz block_kick
        cmp dword ptr [eax + 0E589ACh], 1
        jne block_kick
        jmp dword ptr [g_nativeKickTrampoline]
    block_kick:
        ret 8
    }
}

bool InstallNativeKickGuard(uintptr_t imageBase) {
    static const unsigned char expected[6] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8};
    if (!InstallEntryHook(imageBase, kNativeKickRva, expected, sizeof(expected),
                          reinterpret_cast<void*>(&v2dll_NativeKickHostGuard),
                          &g_nativeKickTrampoline)) {
        if (g_log) {
            g_log("host_only_kick: native kick prologue at RVA 0x%06X differs; "
                  "click-time guard NOT installed", kNativeKickRva);
        }
        return false;
    }
    if (g_log) {
        g_log("host_only_kick: native kick click guard active at RVA 0x%06X "
              "(only session role 1 can kick)", kNativeKickRva);
    }
    return true;
}

// --- Loading screen redraw throttle -----------------------------------------
// Port of the CK2/EU4 3.5 loadscreen.cpp change ("the loading screen no longer
// redraws for every tiny step, which slowed down loading"): each loading step
// that is finished in under 50 ms is not worth a full-screen clear, background
// draw, text pass and Present. A step that also changes the background picture
// (bChangePicture) always draws, exactly like the source patch.
static ULONGLONG g_v2dllLoadScreenLastDrawTick = 0;



int __cdecl v2dll_ShouldDrawLoadScreen(int bChangePicture) {
    const ULONGLONG now = GetTickCount64();
    if (bChangePicture || g_v2dllLoadScreenLastDrawTick == 0 ||
        now - g_v2dllLoadScreenLastDrawTick >=
            static_cast<ULONGLONG>(g_loadingScreenThrottleMs)) {
        g_v2dllLoadScreenLastDrawTick = now;
        return 1;
    }
    return 0;
}

extern "C" __declspec(naked) void v2dll_LoadScreenThrottleThunk() {
    // Entry hook for ShowBasicLoadText (__thiscall, RET 0x0C). Stack on entry:
    // [esp] return, [esp+4] text, [esp+8] bClearScreen, [esp+0xc] bChangePicture.
    // Skip the native call when throttled; the callee cleans the three args.
    __asm {
        pushfd
        pushad

        mov eax, dword ptr [esp + 48]
        push eax
        call v2dll_ShouldDrawLoadScreen
        add esp, 4
        mov dword ptr [esp + 28], eax
        popad
        popfd
        test eax, eax
        jz skip_load_screen_draw
        jmp dword ptr [g_loadScreenTrampoline]
    skip_load_screen_draw:
        ret 0Ch
    }
}

// --- Fast file checksum (exact replacement for FUN_009939A0) ----------------
// FUN_006377A0 calls FUN_009DA400 for every game file during "Creating
// checksum for all files". FUN_009DA400 opens the file and invokes the stream's
// virtual checksum method FUN_009939A0, which reads 256 KiB chunks and runs a
// per-byte mod-65535 loop (two conditional subtractions per byte). That loop
// accounts for most of the ~10 s checksum phase. This replacement keeps the
// same stream calls, chunking and return value, but folds 64-byte blocks with
// SSE2 weighted sums and only reduces modulo 65535 once per block.
constexpr uint32_t kPhysfsEofRva = 0x720740;  // VA 0x00B20740
constexpr uint32_t kPhysfsReadRva = 0x7206E0; // VA 0x00B206E0
typedef int (__cdecl* V2PhysfsEofFn)(void*);
typedef int (__cdecl* V2PhysfsReadFn)(void*, void*, int, int);
V2PhysfsEofFn g_v2dllPhysfsEof = nullptr;
V2PhysfsReadFn g_v2dllPhysfsRead = nullptr;
unsigned char* g_fileChecksumTrampoline = nullptr;

alignas(16) static const short kChecksumWeights[8][8] = {
    {64, 63, 62, 61, 60, 59, 58, 57},
    {56, 55, 54, 53, 52, 51, 50, 49},
    {48, 47, 46, 45, 44, 43, 42, 41},
    {40, 39, 38, 37, 36, 35, 34, 33},
    {32, 31, 30, 29, 28, 27, 26, 25},
    {24, 23, 22, 21, 20, 19, 18, 17},
    {16, 15, 14, 13, 12, 11, 10, 9},
    {8, 7, 6, 5, 4, 3, 2, 1},
};

static inline uint32_t V2ChecksumReduceMod65535(uint64_t value) {
    value = (value & 0xFFFFu) + (value >> 16);
    value = (value & 0xFFFFu) + (value >> 16);
    if (value >= 65535u) value -= 65535u;
    return static_cast<uint32_t>(value);
}

// Fold one already-read buffer into the running pair of sums. The native
// checksum produces a = sum(bytes) and b = sum of running prefix sums, both
// modulo 65535; a 64-byte block adds weighted = sum(byte[i] * (64 - i)) to b
// and blockSum to a.
static inline void V2ChecksumConsume(const unsigned char* buffer, int got,
                                     uint32_t* pa, uint32_t* pb,
                                     bool* pAnyNonZero) {
    const __m128i zero = _mm_setzero_si128();
    const __m128i w0 = _mm_load_si128(reinterpret_cast<const __m128i*>(kChecksumWeights[0]));
    const __m128i w1 = _mm_load_si128(reinterpret_cast<const __m128i*>(kChecksumWeights[1]));
    const __m128i w2 = _mm_load_si128(reinterpret_cast<const __m128i*>(kChecksumWeights[2]));
    const __m128i w3 = _mm_load_si128(reinterpret_cast<const __m128i*>(kChecksumWeights[3]));
    const __m128i w4 = _mm_load_si128(reinterpret_cast<const __m128i*>(kChecksumWeights[4]));
    const __m128i w5 = _mm_load_si128(reinterpret_cast<const __m128i*>(kChecksumWeights[5]));
    const __m128i w6 = _mm_load_si128(reinterpret_cast<const __m128i*>(kChecksumWeights[6]));
    const __m128i w7 = _mm_load_si128(reinterpret_cast<const __m128i*>(kChecksumWeights[7]));
    uint32_t a = *pa;
    uint32_t b = *pb;
    bool anyNonZero = *pAnyNonZero;
    int offset = 0;
    while (offset + 64 <= got) {
        const unsigned char* p = buffer + offset;
        const __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
        const __m128i v1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 16));
        const __m128i v2 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 32));
        const __m128i v3 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 48));

        __m128i acc = _mm_madd_epi16(_mm_unpacklo_epi8(v0, zero), w0);
        acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_unpackhi_epi8(v0, zero), w1));
        acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_unpacklo_epi8(v1, zero), w2));
        acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_unpackhi_epi8(v1, zero), w3));
        acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_unpacklo_epi8(v2, zero), w4));
        acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_unpackhi_epi8(v2, zero), w5));
        acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_unpacklo_epi8(v3, zero), w6));
        acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_unpackhi_epi8(v3, zero), w7));
        __m128i h = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(1, 0, 3, 2)));
        h = _mm_add_epi32(h, _mm_shuffle_epi32(h, _MM_SHUFFLE(2, 3, 0, 1)));
        const uint32_t weighted = static_cast<uint32_t>(_mm_cvtsi128_si32(h));

        __m128i sad = _mm_sad_epu8(v0, zero);
        sad = _mm_add_epi64(sad, _mm_sad_epu8(v1, zero));
        sad = _mm_add_epi64(sad, _mm_sad_epu8(v2, zero));
        sad = _mm_add_epi64(sad, _mm_sad_epu8(v3, zero));
        const uint32_t blockSum =
            static_cast<uint32_t>(_mm_cvtsi128_si32(sad)) +
            static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_srli_si128(sad, 8)));
        if (blockSum != 0) anyNonZero = true;

        b = V2ChecksumReduceMod65535(
            static_cast<uint64_t>(b) + 64ull * a + weighted);
        a = V2ChecksumReduceMod65535(static_cast<uint64_t>(a) + blockSum);
        offset += 64;
    }
    for (int i = offset; i < got; ++i) {
        const uint32_t value = buffer[i];
        if (value != 0) anyNonZero = true;
        a += value;
        if (a >= 65535u) a -= 65535u;
        b += a;
        if (b >= 65535u) b -= 65535u;
    }
    *pa = a;
    *pb = b;
    *pAnyNonZero = anyNonZero;
}

int __cdecl v2dll_FastFileChecksumCall(void* self, int limit) {
    if (!self || !g_v2dllPhysfsEof || !g_v2dllPhysfsRead) return 0;
    void** vtable = *reinterpret_cast<void***>(self);
    if (!vtable) return 0;
    if (limit == -1) {
        typedef int (__thiscall* GetSizeFn)(void*);
        GetSizeFn getSize = reinterpret_cast<GetSizeFn>(vtable[0x38 / 4]);
        limit = getSize(self);
    }
    typedef void (__thiscall* RewindFn)(void*);
    RewindFn rewind = reinterpret_cast<RewindFn>(vtable[0x30 / 4]);
    rewind(self);
    unsigned char* const handleField = static_cast<unsigned char*>(self) + 0x30;

    unsigned char buffer[0x40000];
    uint32_t a = 0; // high 16-bit half of the native return value
    uint32_t b = 0; // low 16-bit half of the native return value
    bool anyNonZero = false;
    int total = 0;
    while (true) {
        if (g_v2dllPhysfsEof(*reinterpret_cast<void**>(handleField)) != 0) break;
        if (total >= limit) break;
        int want = limit - total;
        if (want > 0x40000) want = 0x40000;
        const int got = g_v2dllPhysfsRead(
            *reinterpret_cast<void**>(handleField), buffer, 1, want);
        if (got <= 0) break;
        V2ChecksumConsume(buffer, got, &a, &b, &anyNonZero);
        total += got;
    }
    // The native byte loop leaves 0xFFFF (not 0) once a half reached a
    // non-zero multiple of 65535; reproduce that exact representation.
    if (anyNonZero) {
        if (a == 0) a = 65535;
        if (b == 0) b = 65535;
    }
    return static_cast<int>((a << 16) | b);
}

extern "C" __declspec(naked) void v2dll_FastFileChecksumThunk() {
    // Entry hook for FUN_009939A0 (__thiscall(self=ECX, limit), RET 4).
    __asm {
        push dword ptr [esp + 4]
        push ecx
        call v2dll_FastFileChecksumCall
        add esp, 8
        ret 4
    }
}

// --- Cached/direct file checksum entry (exact replacement for FUN_009DA400) --
// Profiling showed the SSE2 stream method itself now runs in ~0.6 s total, while
// "Creating checksum for all files" still spends ~8 s opening and closing each
// file through PHYSFS (~1-2 ms per file on Windows). FUN_009DA400(std::string*)
// is the per-file entry used by the startup checksum pass. This hook resolves
// the virtual path to its physical file (active mod overlay, then game folder
// as PHYSFS fallback, with the native routine as fallback whenever the
// resolution is ambiguous), reads it directly with Win32 and caches the exact
// native 32-bit result per physical path + size + last-write-time in a small
// binary file next to the plugin. A cache hit never touches the file.
constexpr uint32_t kFileChecksumEntryRva = 0x5DA400;
typedef int (__fastcall* V2FileChecksumEntryFn)(void*);
static V2FileChecksumEntryFn g_fileChecksumEntryOrig = nullptr;
static unsigned char* g_fileChecksumEntryTrampoline = nullptr;

struct V2ChecksumCacheEntry {
    std::string path;
    uint64_t size;
    uint64_t mtime;
    uint32_t checksum;
    int next;
};
static const int kChecksumCacheBucketCount = 16384;
static std::vector<V2ChecksumCacheEntry> g_checksumCacheEntries;
static std::vector<int> g_checksumCacheBuckets;
static bool g_checksumCacheLoaded = false;
static bool g_checksumCacheSaveDisabled = false;
static int g_checksumCacheDirty = 0;
static char g_checksumCacheFile[MAX_PATH * 2] = {};
static std::string g_checksumGameDir;
static std::vector<std::string> g_checksumModDirs;
static std::vector<std::string> g_checksumReplacePrefixes;
static bool g_checksumPathsReady = false;

static uint32_t V2ChecksumHashString(const std::string& value) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < value.size(); ++i) {
        hash ^= static_cast<unsigned char>(value[i]);
        hash *= 16777619u;
    }
    return hash;
}

static void V2ChecksumLowerPath(const char* path, std::string* outKey) {
    if (!outKey) return;
    outKey->assign(path ? path : "");
    for (size_t i = 0; i < outKey->size(); ++i) {
        char c = (*outKey)[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        else if (c == '/') c = '\\';
        (*outKey)[i] = c;
    }
}

static void V2ChecksumCacheAddLoaded(const std::string& path, uint64_t size,
                                     uint64_t mtime, uint32_t checksum) {
    V2ChecksumCacheEntry entry;
    entry.path = path;
    entry.size = size;
    entry.mtime = mtime;
    entry.checksum = checksum;
    const int bucket = static_cast<int>(
        V2ChecksumHashString(path) & (kChecksumCacheBucketCount - 1));
    entry.next = g_checksumCacheBuckets[bucket];
    g_checksumCacheBuckets[bucket] = static_cast<int>(g_checksumCacheEntries.size());
    g_checksumCacheEntries.push_back(entry);
}

static void V2ChecksumCacheLoad() {
    g_checksumCacheBuckets.assign(kChecksumCacheBucketCount, -1);
    g_checksumCacheEntries.clear();
    g_checksumCacheLoaded = true;
    if (!g_checksumCacheFile[0]) return;
    FILE* f = nullptr;
    if (fopen_s(&f, g_checksumCacheFile, "rb") != 0 || !f) return;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return; }
    const long length = ftell(f);
    if (length < 12 || length > 64 * 1024 * 1024) { fclose(f); return; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return; }
    std::vector<unsigned char> data(static_cast<size_t>(length));
    const bool readOk = fread(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    if (!readOk) return;
    const unsigned char* p = data.data();
    const unsigned char* end = p + data.size();
    uint32_t magic = 0, version = 0, count = 0;
    memcpy(&magic, p, 4); p += 4;
    memcpy(&version, p, 4); p += 4;
    memcpy(&count, p, 4); p += 4;
    if (magic != 0x32434356u || version != 1 || count > 200000) return;
    for (uint32_t i = 0; i < count; ++i) {
        if (end - p < 22) break;
        uint16_t pathLen = 0;
        uint32_t checksum = 0;
        uint64_t size = 0, mtime = 0;
        memcpy(&pathLen, p, 2); p += 2;
        memcpy(&checksum, p, 4); p += 4;
        memcpy(&size, p, 8); p += 8;
        memcpy(&mtime, p, 8); p += 8;
        if (pathLen == 0 || pathLen > 1024 || end - p < pathLen) break;
        std::string path(reinterpret_cast<const char*>(p), pathLen);
        p += pathLen;
        V2ChecksumCacheAddLoaded(path, size, mtime, checksum);
    }
}

static void V2ChecksumCacheSave() {
    if (!g_checksumCacheLoaded || g_checksumCacheSaveDisabled ||
        !g_checksumCacheFile[0] || g_checksumCacheDirty == 0) {
        return;
    }
    std::vector<unsigned char> data;
    data.reserve(12 + g_checksumCacheEntries.size() * 64);
    auto put = [&data](const void* source, size_t bytes) {
        const unsigned char* begin = static_cast<const unsigned char*>(source);
        data.insert(data.end(), begin, begin + bytes);
    };
    const uint32_t magic = 0x32434356u;
    const uint32_t version = 1;
    const uint32_t count = static_cast<uint32_t>(g_checksumCacheEntries.size());
    put(&magic, 4);
    put(&version, 4);
    put(&count, 4);
    for (size_t i = 0; i < g_checksumCacheEntries.size(); ++i) {
        const V2ChecksumCacheEntry& entry = g_checksumCacheEntries[i];
        const uint16_t pathLen = static_cast<uint16_t>(
            entry.path.size() > 1024 ? 1024 : entry.path.size());
        put(&pathLen, 2);
        put(&entry.checksum, 4);
        put(&entry.size, 8);
        put(&entry.mtime, 8);
        put(entry.path.data(), pathLen);
    }
    char tmp[MAX_PATH * 2 + 32] = {};
    _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "%s.%lu.tmp", g_checksumCacheFile,
                static_cast<unsigned long>(GetCurrentProcessId()));
    FILE* f = nullptr;
    if (fopen_s(&f, tmp, "wb") != 0 || !f) {
        g_checksumCacheSaveDisabled = true;
        return;
    }
    const bool writeOk = fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    if (!writeOk || !MoveFileExA(tmp, g_checksumCacheFile, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileA(tmp);
        g_checksumCacheSaveDisabled = true;
        return;
    }
    g_checksumCacheDirty = 0;
}

static const V2ChecksumCacheEntry* V2ChecksumCacheFind(const std::string& path,
                                                       uint64_t size,
                                                       uint64_t mtime) {
    if (!g_checksumCacheLoaded) return nullptr;
    const int bucket = static_cast<int>(
        V2ChecksumHashString(path) & (kChecksumCacheBucketCount - 1));
    for (int i = g_checksumCacheBuckets[bucket]; i >= 0;
         i = g_checksumCacheEntries[i].next) {
        const V2ChecksumCacheEntry& entry = g_checksumCacheEntries[i];
        if (entry.size == size && entry.mtime == mtime && entry.path == path) {
            return &entry;
        }
    }
    return nullptr;
}

static void V2ChecksumCacheStore(const std::string& path, uint64_t size,
                                 uint64_t mtime, uint32_t checksum) {
    if (!g_checksumCacheLoaded) return;
    const int bucket = static_cast<int>(
        V2ChecksumHashString(path) & (kChecksumCacheBucketCount - 1));
    for (int i = g_checksumCacheBuckets[bucket]; i >= 0;
         i = g_checksumCacheEntries[i].next) {
        V2ChecksumCacheEntry& entry = g_checksumCacheEntries[i];
        if (entry.path == path) {
            entry.size = size;
            entry.mtime = mtime;
            entry.checksum = checksum;
            ++g_checksumCacheDirty;
            if (g_checksumCacheDirty >= 256) V2ChecksumCacheSave();
            return;
        }
    }
    if (g_checksumCacheEntries.size() >= 200000) return;
    V2ChecksumCacheEntry entry;
    entry.path = path;
    entry.size = size;
    entry.mtime = mtime;
    entry.checksum = checksum;
    entry.next = g_checksumCacheBuckets[bucket];
    g_checksumCacheEntries.push_back(entry);
    g_checksumCacheBuckets[bucket] =
        static_cast<int>(g_checksumCacheEntries.size() - 1);
    ++g_checksumCacheDirty;
    if (g_checksumCacheDirty >= 256) V2ChecksumCacheSave();
}

static void V2ChecksumReadReplacePaths(const std::string& modFolder) {
    char modFile[MAX_PATH * 2] = {};
    _snprintf_s(modFile, sizeof(modFile), _TRUNCATE, "%s.mod", modFolder.c_str());
    if (!PathExistsAsFile(modFile)) {
        char gameDir[MAX_PATH] = {};
        if (!GetGameDirectory(gameDir, sizeof(gameDir))) return;
        const char* scan = GetCommandLineA();
        while (scan && *scan) {
            const char* hit = nullptr;
            bool equalsForm = false;
            for (const char* q = scan; *q; ++q) {
                if (q[0] == '-' &&
                    (q[1] == 'm' || q[1] == 'M') &&
                    (q[2] == 'o' || q[2] == 'O') &&
                    (q[3] == 'd' || q[3] == 'D')) {
                    if (q[4] == '=') { hit = q; equalsForm = true; break; }
                    if (q[4] == ' ' || q[4] == '\t') { hit = q; equalsForm = false; break; }
                }
            }
            if (!hit) break;
            char token[MAX_PATH] = {};
            const char* consumed = ParseModArgValue(hit + 5, equalsForm, token,
                                                    sizeof(token));
            char candidate[MAX_PATH * 2] = {};
            if (token[0] &&
                FindModFileCandidate(token, gameDir, candidate, sizeof(candidate))) {
                char declared[MAX_PATH] = {};
                if (ReadModDeclaredPath(candidate, declared, sizeof(declared)) &&
                    declared[0]) {
                    char folder[MAX_PATH] = {};
                    if (declared[0] == '\\' ||
                        (strlen(declared) >= 2 && declared[1] == ':')) {
                        strncpy_s(folder, sizeof(folder), declared, _TRUNCATE);
                    } else {
                        _snprintf_s(folder, sizeof(folder), _TRUNCATE, "%s\\%s",
                                    gameDir, declared);
                    }
                    if (_stricmp(folder, modFolder.c_str()) == 0) {
                        strncpy_s(modFile, sizeof(modFile), candidate, _TRUNCATE);
                        break;
                    }
                }
            }
            if (!consumed || consumed <= hit) consumed = hit + 5;
            scan = consumed;
        }
    }
    if (!PathExistsAsFile(modFile)) return;
    FILE* f = nullptr;
    if (fopen_s(&f, modFile, "r") != 0 || !f) return;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (_strnicmp(p, "replace_path", 12) != 0) continue;
        char* q = p + 12;
        if (*q != ' ' && *q != '\t' && *q != '=') continue;
        while (*q == ' ' || *q == '\t') ++q;
        if (*q != '=') continue;
        ++q;
        while (*q == ' ' || *q == '\t') ++q;
        const bool quoted = (*q == '"');
        if (quoted) ++q;
        std::string prefix;
        while (*q && *q != '\r' && *q != '\n' &&
               (quoted ? *q != '"' : (*q != ' ' && *q != '\t' && *q != '#'))) {
            char c = *q++;
            if (c == '\\') c = '/';
            else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            prefix.push_back(c);
        }
        while (prefix.size() > 1 && prefix[prefix.size() - 1] == '/') {
            prefix.erase(prefix.size() - 1);
        }
        if (!prefix.empty()) g_checksumReplacePrefixes.push_back(prefix);
    }
    fclose(f);
}

// Native FUN_00992240 only applies the replace_path filter when the directory
// string it is asked to enumerate is EXACTLY a replace_path entry (top-level
// directory); nested subdirectories fall through to the normal PHYSFS union.
static bool V2ChecksumDirIsReplacedExact(const std::string& relLowerForward) {
    for (size_t i = 0; i < g_checksumReplacePrefixes.size(); ++i) {
        if (relLowerForward == g_checksumReplacePrefixes[i]) return true;
    }
    return false;
}

static void V2ChecksumEnsurePaths() {
    if (g_checksumPathsReady) return;
    g_checksumPathsReady = true;
    char gameDir[MAX_PATH] = {};
    if (GetGameDirectory(gameDir, sizeof(gameDir))) g_checksumGameDir = gameDir;
    ActiveModFolderInfo mods[8];
    const int count = CollectActiveModFolders(mods, 8);
    for (int i = 0; i < count; ++i) g_checksumModDirs.push_back(mods[i].folder);
    if (g_checksumModDirs.empty() && g_modFolderPath[0]) {
        g_checksumModDirs.push_back(g_modFolderPath);
    }
    if (!g_checksumModDirs.empty()) V2ChecksumReadReplacePaths(g_checksumModDirs[0]);
    char pluginDir[MAX_PATH] = {};
    if (GetPluginDirectory(pluginDir, sizeof(pluginDir))) {
        _snprintf_s(g_checksumCacheFile, sizeof(g_checksumCacheFile), _TRUNCATE,
                    "%s\\v2dll_checksum_cache.bin", pluginDir);
    }
    V2ChecksumCacheLoad();
}

static bool V2ChecksumGetFileInfo(const std::string& path, uint64_t* outSize,
                                  uint64_t* outMtime) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &data)) {
        return false;
    }
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    ULARGE_INTEGER size;
    size.HighPart = data.nFileSizeHigh;
    size.LowPart = data.nFileSizeLow;
    ULARGE_INTEGER mtime;
    mtime.HighPart = data.ftLastWriteTime.dwHighDateTime;
    mtime.LowPart = data.ftLastWriteTime.dwLowDateTime;
    *outSize = size.QuadPart;
    *outMtime = mtime.QuadPart;
    return true;
}

static bool V2ChecksumResolvePhysical(const char* virtualPath,
                                      std::string* outPath, uint64_t* outSize,
                                      uint64_t* outMtime) {
    if (!virtualPath || !virtualPath[0]) return false;
    char rel[MAX_PATH * 2] = {};
    const char* p = virtualPath;
    while (*p == '/' || *p == '\\') ++p;
    if (!*p) return false;
    size_t relLen = 0;
    for (; *p; ++p) {
        char c = *p;
        if (c == '/') c = '\\';
        if (c == ':' || relLen + 1 >= sizeof(rel)) return false;
        rel[relLen++] = c;
    }
    rel[relLen] = '\0';
    for (size_t i = 0; i + 1 < relLen; ++i) {
        if (rel[i] == '.' && rel[i + 1] == '.' &&
            (i == 0 || rel[i - 1] == '\\') &&
            (i + 2 == relLen || rel[i + 2] == '\\')) {
            return false;
        }
    }
    const bool singleMod = g_checksumModDirs.size() <= 1;
    std::string winner;
    uint64_t winnerSize = 0, winnerMtime = 0;
    int hits = 0;
    for (size_t i = 0; i < g_checksumModDirs.size(); ++i) {
        const std::string candidate = g_checksumModDirs[i] + "\\" + rel;
        uint64_t size = 0, mtime = 0;
        if (!V2ChecksumGetFileInfo(candidate, &size, &mtime)) continue;
        if (singleMod) {
            *outPath = candidate;
            *outSize = size;
            *outMtime = mtime;
            return true;
        }
        winner = candidate;
        winnerSize = size;
        winnerMtime = mtime;
        ++hits;
    }
    // PHYSFS keeps the base game folder visible under the mod as a fallback
    // even for replace_path directories (the mod simply overrides same-named
    // files); mirror that overlay so the enumerated file set is identical.
    if (!g_checksumGameDir.empty()) {
        const std::string candidate = g_checksumGameDir + "\\" + rel;
        uint64_t size = 0, mtime = 0;
        if (V2ChecksumGetFileInfo(candidate, &size, &mtime)) {
            if (singleMod) {
                if (hits == 0) {
                    *outPath = candidate;
                    *outSize = size;
                    *outMtime = mtime;
                    return true;
                }
            } else {
                winner = candidate;
                winnerSize = size;
                winnerMtime = mtime;
                ++hits;
            }
        }
    }
    if (!singleMod && hits == 1) {
        *outPath = winner;
        *outSize = winnerSize;
        *outMtime = winnerMtime;
        return true;
    }
    return false;
}

static bool V2ChecksumComputePhysicalFile(const char* physicalPath,
                                          uint32_t* outChecksum) {
    HANDLE h = CreateFileA(physicalPath, GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    unsigned char buffer[0x10000];
    uint32_t a = 0;
    uint32_t b = 0;
    bool anyNonZero = false;
    bool ok = true;
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(h, buffer, sizeof(buffer), &got, nullptr)) {
            ok = false;
            break;
        }
        if (got == 0) break;
        V2ChecksumConsume(buffer, static_cast<int>(got), &a, &b, &anyNonZero);
    }
    CloseHandle(h);
    if (!ok) return false;
    if (anyNonZero) {
        if (a == 0) a = 65535;
        if (b == 0) b = 65535;
    }
    *outChecksum = (a << 16) | b;
    return true;
}

static bool V2ChecksumVirtualFile(const char* virtualPath, uint32_t* outChecksum) {
    if (!virtualPath || !virtualPath[0] || !outChecksum) return false;
    V2ChecksumEnsurePaths();
    std::string physical;
    uint64_t size = 0, mtime = 0;
    if (!V2ChecksumResolvePhysical(virtualPath, &physical, &size, &mtime)) return false;
    std::string key;
    V2ChecksumLowerPath(physical.c_str(), &key);
    const V2ChecksumCacheEntry* cached = V2ChecksumCacheFind(key, size, mtime);
    if (cached) {
        *outChecksum = cached->checksum;
        return true;
    }
    uint32_t checksum = 0;
    if (!V2ChecksumComputePhysicalFile(physical.c_str(), &checksum)) return false;
    V2ChecksumCacheStore(key, size, mtime, checksum);
    *outChecksum = checksum;
    return true;
}

static int __cdecl V2ChecksumEntryCore(void* pathString) {
    if (!pathString || !g_fileChecksumEntryOrig) return 0;
    const unsigned char* bytes = static_cast<const unsigned char*>(pathString);
    uint32_t capacity = 0;
    memcpy(&capacity, bytes + 0x14, sizeof(capacity));
    const char* virtualPath = capacity >= 0x10
        ? *reinterpret_cast<const char* const*>(bytes)
        : reinterpret_cast<const char*>(bytes);
    if (!virtualPath || !virtualPath[0]) return 0;
    uint32_t checksum = 0;
    if (V2ChecksumVirtualFile(virtualPath, &checksum)) {
        return static_cast<int>(checksum);
    }
    return g_fileChecksumEntryOrig(pathString);
}

// --- Fast directory checksum walk (exact replacement for FUN_009DA4B0) ------
// FUN_009DA4B0(this, dir, ext, recursive) is called ~39 times by the startup
// checksum pass. It enumerated every directory through PHYSFS, resolved the
// real directory of each entry and built std::string paths for ~4,900 files;
// with the per-file hook cached that enumeration was nearly all the remaining
// ~5 s of the checksum phase. This replacement walks the same physical overlay
// (mod folder first, then game folder fallback, as PHYSFS exposes it even for
// replace_path directories) with FindFirstFileA, de-duplicates names
// case-insensitively, keeps the
// native extension suffix filter, and feeds each virtual path through the same
// exact cached/direct checksum. Any unexpected layout falls back to the native
// routine for the whole subtree.
constexpr uint32_t kDirChecksumRva = 0x5DA4B0;
typedef void (__fastcall* V2DirChecksumFn)(void*, void*, const char*, const char*, int);
static V2DirChecksumFn g_dirChecksumOrig = nullptr;
static unsigned char* g_dirChecksumTrampoline = nullptr;

struct V2FastDirItem {
    std::string name;
    bool isDir;
    bool fromMod;
};

static void V2FastDirScanPhysical(const std::string& physicalDir, bool fromMod,
                                  std::vector<V2FastDirItem>* items,
                                  bool* anyBase) {
    const DWORD attributes = GetFileAttributesA(physicalDir.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return;
    }
    *anyBase = true;
    const std::string pattern = physicalDir + "\\*";
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (strcmp(fd.cFileName, ".") == 0 ||
            strcmp(fd.cFileName, "..") == 0 ||
            strcmp(fd.cFileName, ".svn") == 0) {
            continue;
        }
        // PHYSFS merges mounts case-sensitively on its own list: an exact
        // same-case name is shadowed by the first (mod) mount, but a
        // case-variant name from a lower-priority mount also shows up.
        bool duplicate = false;
        for (size_t i = 0; i < items->size(); ++i) {
            if (strcmp((*items)[i].name.c_str(), fd.cFileName) == 0) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        V2FastDirItem item;
        item.name = fd.cFileName;
        item.isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        item.fromMod = fromMod;
        items->push_back(item);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static bool V2FastDirWalk(const std::string& dir, const std::string& ext,
                          bool recursive, uint32_t* sum) {
    std::string dirForward;
    dirForward.reserve(dir.size());
    for (size_t i = 0; i < dir.size(); ++i) {
        char c = dir[i];
        if (c == '\\') c = '/';
        else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        dirForward.push_back(c);
    }
    const bool modOnlyHere = V2ChecksumDirIsReplacedExact(dirForward);
    std::vector<V2FastDirItem> items;
    bool anyBase = false;
    for (size_t m = 0; m < g_checksumModDirs.size(); ++m) {
        V2FastDirScanPhysical(g_checksumModDirs[m] + "\\" + dir, true, &items, &anyBase);
    }
    if (!g_checksumGameDir.empty()) {
        V2FastDirScanPhysical(g_checksumGameDir + "\\" + dir, false, &items, &anyBase);
    }
    if (!anyBase) return false;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].isDir) continue;
        if (modOnlyHere && !items[i].fromMod) continue;
        const std::string& name = items[i].name;
        if (name.size() < ext.size() ||
            memcmp(name.data() + name.size() - ext.size(), ext.data(),
                   ext.size()) != 0) {
            continue;
        }
        const std::string virtualPath = dir + "\\" + name;
        uint32_t checksum = 0;
        if (!V2ChecksumVirtualFile(virtualPath.c_str(), &checksum)) return false;
        *sum += checksum;
    }
    if (recursive) {
        for (size_t i = 0; i < items.size(); ++i) {
            if (!items[i].isDir) continue;
            const std::string child = dir + "\\" + items[i].name;
            if (!V2FastDirWalk(child, ext, true, sum)) return false;
        }
    }
    return true;
}

static void __fastcall v2dll_FastDirChecksum(void* self, void* unusedEdx,
                                             const char* dir, const char* ext,
                                             int recursive) {
    (void)unusedEdx;
    if (!g_dirChecksumOrig) return;
    bool useFast = self && dir && dir[0] && ext && g_fastFileChecksum;
    std::string normalized;
    if (useFast) {
        V2ChecksumEnsurePaths();
        if (g_checksumModDirs.size() > 1) useFast = false;
    }
    if (useFast) {
        const char* p = dir;
        while (*p == '/' || *p == '\\') ++p;
        if (!*p) {
            useFast = false;
        } else {
            for (; *p; ++p) {
                char c = *p;
                if (c == '/') c = '\\';
                if (c == ':') { useFast = false; break; }
                normalized.push_back(c);
            }
            while (!normalized.empty() && normalized[normalized.size() - 1] == '\\') {
                normalized.erase(normalized.size() - 1);
            }
            if (normalized.empty()) useFast = false;
        }
        if (useFast) {
            for (size_t i = 0; i + 1 < normalized.size(); ++i) {
                if (normalized[i] == '.' && normalized[i + 1] == '.' &&
                    (i == 0 || normalized[i - 1] == '\\') &&
                    (i + 2 == normalized.size() || normalized[i + 2] == '\\')) {
                    useFast = false;
                    break;
                }
            }
        }
    }
    if (useFast) {
        uint32_t sum = 0;
        if (V2FastDirWalk(normalized, std::string(ext), recursive != 0, &sum)) {
            *reinterpret_cast<uint32_t*>(static_cast<char*>(self) + 0x10) += sum;
            return;
        }
    }
    g_dirChecksumOrig(self, nullptr, dir, ext, recursive);
}

extern "C" __declspec(naked) void v2dll_FileChecksumEntryThunk() {
    // Entry hook for FUN_009DA400 (__fastcall(std::string* path=ECX)).
    __asm {
        push ecx
        call V2ChecksumEntryCore
        add esp, 4
        ret
    }
}

// --- Fast texture cache (cached DDS of D3DX-created textures) ---------------
// D3DXCreateTextureFromFileInMemoryEx is called for hundreds of DDS/TGA/BMP
// images during startup (UI, map terrain, flag atlases). Patch.dll forces DXT1
// for the flag atlases; other call sites load with Format=D3DFMT_UNKNOWN and
// D3DX performs format conversion/resampling (for example the 3744x1440 DXT5
// colormap or the 24-bit 2048x2048 terrain sheets) on every start. This hook
// wraps the real d3dx9_41 export: for managed-pool, default-size, single-mip /
// from-file loads of at least 256 KiB it keeps a DDS copy of the exact texture
// D3DX produced (all mip levels, actual format, plus the D3DXIMAGE_INFO for
// the source file), keyed by a hash of the input bytes and the call parameters.
// Later starts feed that DDS to D3DX, which only copies the stored
// blocks/rows; the created texture and reported image info are identical.
typedef HRESULT (__stdcall* V2D3dxCreateTexFromMemExFn)(
    void* device, const void* data, UINT size, UINT width, UINT height,
    UINT mipLevels, DWORD usage, DWORD format, DWORD pool, DWORD filter,
    DWORD mipFilter, DWORD colorKey, void* srcInfo, void* palette,
    void** texture);

struct V2LockedRect { int Pitch; void* pBits; };

static char g_textureCacheDir[MAX_PATH * 2] = {};
static V2D3dxCreateTexFromMemExFn g_d3dxCreateTexFromMemExTrampoline = nullptr;

// Path-keyed aliases for the flag atlas TGAs: when the VFS opens a
// gfx/flags/flagfiles*.tga, an existing cached DDS (keyed by virtual path +
// source size + mtime) is served instead of the 16 MB TGA; the D3DX hook writes
// the alias after compressing/saving the atlas. The D3DX hook also restores
// the original TGA D3DXIMAGE_INFO from the cached .info sidecar.
static char g_vfsAtlasAliasKey[48] = {};
static volatile LONG g_vfsAtlasPendingTga = 0;
static char g_vfsServedDdsSidecar[MAX_PATH * 2 + 40] = {};
static volatile LONG g_vfsServedDdsPending = 0;

static char V2AsciiLower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

static bool V2VfsIsFlagAtlasVirtualPath(const char* path) {
    if (!path) return false;
    const char* p = path;
    while (*p == '/' || *p == '\\') ++p;
    static const char prefix[] = "gfx/flags/flagfiles";
    for (size_t i = 0; prefix[i]; ++i) {
        if (!p[i]) return false;
        char c = V2AsciiLower(p[i]);
        if (c == '\\') c = '/';
        if (c != prefix[i]) return false;
    }
    const size_t len = strlen(p);
    if (len < sizeof(prefix) - 1 + 4) return false;
    const char* tail = p + len - 4;
    return tail[0] == '.' && V2AsciiLower(tail[1]) == 't' &&
           V2AsciiLower(tail[2]) == 'g' && V2AsciiLower(tail[3]) == 'a';
}

static uint64_t V2VfsAtlasAliasKey(const char* virtualPath, uint64_t size,
                                   uint64_t mtime) {
    uint64_t h = 1469598103934665603ULL;
    for (const char* p = virtualPath; p && *p; ++p) {
        unsigned char c = static_cast<unsigned char>(*p);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        if (c == '/') c = '\\';
        h ^= c;
        h *= 1099511628211ULL;
    }
    h ^= size;
    h *= 0x9E3779B185EBCA87ULL;
    h ^= mtime;
    h *= 0xC2B2AE3D27D4EB4FULL;
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDULL;
    h ^= h >> 33;
    return h;
}

static bool V2VfsDdsBasenameValid(const char* s) {
    if (!s || !s[0]) return false;
    for (const char* p = s; *p; ++p) {
        const char c = *p;
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

static void V2VfsWriteAtlasAlias(const char* ddsPath) {
    if (InterlockedExchange(&g_vfsAtlasPendingTga, 0) == 0) return;
    if (!ddsPath || !g_textureCacheDir[0] || !g_vfsAtlasAliasKey[0]) return;
    const char* base = strrchr(ddsPath, '\\');
    base = base ? base + 1 : ddsPath;
    char aliasPath[MAX_PATH * 2 + 96];
    if (_snprintf_s(aliasPath, sizeof(aliasPath), _TRUNCATE, "%s\\alias_%s.txt",
                    g_textureCacheDir, g_vfsAtlasAliasKey) < 0) {
        return;
    }
    char tmp[MAX_PATH * 2 + 128];
    _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "%s.%lu.tmp", aliasPath,
                static_cast<unsigned long>(GetCurrentProcessId()));
    FILE* f = nullptr;
    if (fopen_s(&f, tmp, "wb") == 0 && f) {
        const size_t n = strlen(base);
        const bool ok = fwrite(base, 1, n, f) == n;
        fclose(f);
        if (ok) {
            MoveFileExA(tmp, aliasPath, MOVEFILE_REPLACE_EXISTING);
        } else {
            DeleteFileA(tmp);
        }
    }
}

static uint64_t V2TextureHash64(const void* data, size_t size) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    uint64_t h1 = 0x9E3779B185EBCA87ULL ^ static_cast<uint64_t>(size);
    uint64_t h2 = 0xC2B2AE3D27D4EB4FULL;
    uint64_t h3 = 0x165667B19E3779F9ULL;
    uint64_t h4 = 0x85EBCA77C2B2AE63ULL;
    size_t remaining = size;
    while (remaining >= 32) {
        uint64_t a, b, c, d;
        memcpy(&a, p, 8);
        memcpy(&b, p + 8, 8);
        memcpy(&c, p + 16, 8);
        memcpy(&d, p + 24, 8);
        h1 = (h1 ^ a) * 0x9E3779B185EBCA87ULL; h1 = (h1 << 31) | (h1 >> 33);
        h2 = (h2 ^ b) * 0xC2B2AE3D27D4EB4FULL; h2 = (h2 << 27) | (h2 >> 37);
        h3 = (h3 ^ c) * 0x165667B19E3779F9ULL; h3 = (h3 << 23) | (h3 >> 41);
        h4 = (h4 ^ d) * 0x85EBCA77C2B2AE63ULL; h4 = (h4 << 19) | (h4 >> 45);
        p += 32;
        remaining -= 32;
    }
    uint64_t h = h1 ^ (h2 * 3ULL) ^ (h3 * 5ULL) ^ (h4 * 7ULL) ^
                 (static_cast<uint64_t>(remaining) * 0x27D4EB2F165667C5ULL);
    while (remaining-- > 0) {
        h = (h ^ *p++) * 0x100000001B3ULL;
    }
    h ^= h >> 33; h *= 0xFF51AFD7ED558CCDULL;
    h ^= h >> 33; h *= 0xC4CEB9FE1A85EC53ULL;
    h ^= h >> 33;
    return h;
}

static void* V2ReadWholeFileBounded(const char* path, size_t* outSize, size_t maxSize) {
    if (!path || !outSize) return nullptr;
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) return nullptr;
    if (_fseeki64(f, 0, SEEK_END) != 0) { fclose(f); return nullptr; }
    const __int64 len = _ftelli64(f);
    if (len <= 0 || static_cast<uint64_t>(len) > static_cast<uint64_t>(maxSize)) {
        fclose(f);
        return nullptr;
    }
    if (_fseeki64(f, 0, SEEK_SET) != 0) { fclose(f); return nullptr; }
    void* buf = malloc(static_cast<size_t>(len));
    if (!buf) { fclose(f); return nullptr; }
    const size_t rd = fread(buf, 1, static_cast<size_t>(len), f);
    fclose(f);
    if (rd != static_cast<size_t>(len)) { free(buf); return nullptr; }
    *outSize = static_cast<size_t>(len);
    return buf;
}

static uint32_t V2D3dFormatRowBytes(DWORD fmt, uint32_t w, bool* outBlock) {
    if (outBlock) *outBlock = false;
    switch (fmt) {
        case 0x31545844u:  // DXT1
            if (outBlock) *outBlock = true;
            return ((w + 3) / 4) * 8;
        case 0x33545844u:  // DXT3
        case 0x34545844u:  // DXT4
        case 0x35545844u:  // DXT5
            if (outBlock) *outBlock = true;
            return ((w + 3) / 4) * 16;
        case 21u:  // A8R8G8B8
        case 22u:  // X8R8G8B8
        case 31u:  // A2B10G10R10
        case 32u:  // A8B8G8R8
        case 33u:  // X8B8G8R8
        case 35u:  // A2R10G10B10
            return w * 4;
        case 20u:  // R8G8B8
            return w * 3;
        case 23u:  // R5G6B5
        case 24u:  // X1R5G5B5
        case 25u:  // A1R5G5B5
        case 26u:  // A4R4G4B4
        case 29u:  // A8R3G3B2
        case 30u:  // X4R4G4B4
            return w * 2;
        case 28u:  // A8
            return w;
        default:
            return 0;
    }
}

static bool V2IsValidDdsBuffer(const void* dds, size_t size) {
    if (!dds || size < 128) return false;
    const unsigned char* b = static_cast<const unsigned char*>(dds);
    if (memcmp(b, "DDS ", 4) != 0) return false;
    uint32_t hdrSize = 0, h = 0, w = 0, pfSize = 0;
    memcpy(&hdrSize, b + 4, 4);
    memcpy(&h, b + 12, 4);
    memcpy(&w, b + 16, 4);
    memcpy(&pfSize, b + 76, 4);
    return hdrSize == 124 && pfSize == 32 && w > 0 && h > 0;
}

static bool V2SaveTextureDdsFull(void* texture, const char* path,
                                 uint32_t* outW, uint32_t* outH,
                                 DWORD* outFmt, uint32_t* outLevels) {
    if (!texture || !path || !path[0]) return false;
    void** vtable = *reinterpret_cast<void***>(texture);
    if (!vtable || !vtable[13] || !vtable[18] || !vtable[2]) return false;
    typedef UINT (__stdcall* GetLevelCountFn)(void*);
    typedef HRESULT (__stdcall* GetSurfaceLevelFn)(void*, UINT, void**);
    typedef HRESULT (__stdcall* LockRectFn)(void*, V2LockedRect*, const void*, DWORD);
    typedef HRESULT (__stdcall* UnlockRectFn)(void*);
    typedef HRESULT (__stdcall* GetDescFn)(void*, void*);
    typedef ULONG (__stdcall* ReleaseFn)(void*);
    const UINT levels = reinterpret_cast<GetLevelCountFn>(vtable[13])(texture);
    if (levels == 0 || levels > 32) return false;
    std::vector<unsigned char> pixels;
    DWORD baseFmt = 0;
    uint32_t baseW = 0, baseH = 0, totalLevels = 0;
    for (UINT level = 0; level < levels; ++level) {
        void* surface = nullptr;
        if (FAILED(reinterpret_cast<GetSurfaceLevelFn>(vtable[18])(texture, level, &surface)) ||
            !surface) {
            return false;
        }
        void** svt = *reinterpret_cast<void***>(surface);
        if (!svt || !svt[12] || !svt[13] || !svt[14] || !svt[2]) {
            reinterpret_cast<ReleaseFn>(vtable[2])(surface);
            return false;
        }
        unsigned char desc[32] = {};
        if (FAILED(reinterpret_cast<GetDescFn>(svt[12])(surface, desc))) {
            reinterpret_cast<ReleaseFn>(svt[2])(surface);
            return false;
        }
        DWORD fmt = 0;
        uint32_t w = 0, h = 0;
        memcpy(&fmt, desc + 0, 4);
        memcpy(&w, desc + 24, 4);
        memcpy(&h, desc + 28, 4);
        if (level == 0) {
            baseFmt = fmt;
            baseW = w;
            baseH = h;
        }
        bool isBlock = false;
        const uint32_t rowBytes = V2D3dFormatRowBytes(fmt, w, &isBlock);
        const uint32_t rows = isBlock ? ((h + 3) / 4) : h;
        if (rowBytes == 0 || rows == 0) {
            reinterpret_cast<ReleaseFn>(svt[2])(surface);
            return false;
        }
        V2LockedRect rect = {0, nullptr};
        if (FAILED(reinterpret_cast<LockRectFn>(svt[13])(surface, &rect, nullptr, 0)) ||
            !rect.pBits) {
            reinterpret_cast<ReleaseFn>(svt[2])(surface);
            return false;
        }
        const uint32_t pitch = static_cast<uint32_t>(rect.Pitch);
        bool copied = false;
        if (static_cast<int>(pitch) >= static_cast<int>(rowBytes)) {
            const size_t oldSize = pixels.size();
            pixels.resize(oldSize + static_cast<size_t>(rowBytes) * rows);
            for (uint32_t y = 0; y < rows; ++y) {
                memcpy(&pixels[oldSize + static_cast<size_t>(y) * rowBytes],
                       static_cast<const unsigned char*>(rect.pBits) +
                           static_cast<size_t>(y) * pitch,
                       rowBytes);
            }
            copied = true;
        }
        reinterpret_cast<UnlockRectFn>(svt[14])(surface);
        reinterpret_cast<ReleaseFn>(svt[2])(surface);
        if (!copied) return false;
        ++totalLevels;
    }
    if (totalLevels == 0) return false;
    unsigned char header[128] = {};
    const auto put32 = [&](size_t off, uint32_t v) { memcpy(header + off, &v, 4); };
    memcpy(header, "DDS ", 4);
    const bool block = (baseFmt == 0x31545844u || baseFmt == 0x33545844u ||
                        baseFmt == 0x34545844u || baseFmt == 0x35545844u);
    const uint32_t rowBytes0 = V2D3dFormatRowBytes(baseFmt, baseW, nullptr);
    if (rowBytes0 == 0) return false;
    const uint32_t topSize = block ? rowBytes0 * ((baseH + 3) / 4) : rowBytes0 * baseH;
    put32(4, 124);
    uint32_t flags = 0x1u | 0x2u | 0x4u | 0x1000u | 0x20000u;
    flags |= block ? 0x80000u : 0x8u;
    put32(8, flags);
    put32(12, baseH);
    put32(16, baseW);
    put32(20, block ? topSize : rowBytes0);
    put32(24, 0);
    put32(28, totalLevels);
    put32(76, 32);
    if (block) {
        put32(80, 4);  // DDPF_FOURCC
        put32(84, baseFmt);
    } else {
        uint32_t bits = 0, rm = 0, gm = 0, bm = 0, am = 0, pfflags = 0x40u;
        switch (baseFmt) {
            case 21u: bits = 32; rm = 0xFF0000; gm = 0xFF00; bm = 0xFF; am = 0xFF000000; pfflags = 0x41; break;
            case 22u: bits = 32; rm = 0xFF0000; gm = 0xFF00; bm = 0xFF; am = 0; pfflags = 0x40; break;
            case 32u: bits = 32; rm = 0xFF; gm = 0xFF00; bm = 0xFF0000; am = 0xFF000000; pfflags = 0x41; break;
            case 33u: bits = 32; rm = 0xFF; gm = 0xFF00; bm = 0xFF0000; am = 0; pfflags = 0x40; break;
            case 31u: bits = 32; rm = 0x3FF; gm = 0xFFC00; bm = 0x3FF00000; am = 0xC0000000; pfflags = 0x41; break;
            case 35u: bits = 32; rm = 0x3FF00000; gm = 0xFFC00; bm = 0x3FF; am = 0xC0000000; pfflags = 0x41; break;
            case 20u: bits = 24; rm = 0xFF0000; gm = 0xFF00; bm = 0xFF; am = 0; pfflags = 0x40; break;
            case 23u: bits = 16; rm = 0xF800; gm = 0x7E0; bm = 0x1F; am = 0; pfflags = 0x40; break;
            case 24u: bits = 16; rm = 0x7C00; gm = 0x3E0; bm = 0x1F; am = 0; pfflags = 0x40; break;
            case 25u: bits = 16; rm = 0x7C00; gm = 0x3E0; bm = 0x1F; am = 0x8000; pfflags = 0x41; break;
            case 26u: bits = 16; rm = 0xF00; gm = 0xF0; bm = 0xF; am = 0xF000; pfflags = 0x41; break;
            case 29u: bits = 16; rm = 0xE0; gm = 0x1C; bm = 0x3; am = 0xC000; pfflags = 0x41; break;
            case 30u: bits = 16; rm = 0xF00; gm = 0xF0; bm = 0xF; am = 0; pfflags = 0x40; break;
            case 28u: bits = 8; pfflags = 0x2; break;
            default: return false;
        }
        put32(80, pfflags);
        put32(88, bits);
        put32(92, rm);
        put32(96, gm);
        put32(100, bm);
        put32(104, am);
    }
    put32(108, 0x1000u | ((totalLevels > 1) ? 0x400008u : 0u));
    std::vector<unsigned char> file;
    file.resize(128 + pixels.size());
    memcpy(&file[0], header, 128);
    if (!pixels.empty()) memcpy(&file[128], &pixels[0], pixels.size());
    char tmp[MAX_PATH * 2 + 96];
    _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "%s.%lu.tmp", path,
                static_cast<unsigned long>(GetCurrentProcessId()));
    FILE* f = nullptr;
    bool ok = false;
    if (fopen_s(&f, tmp, "wb") == 0 && f) {
        const size_t wr = fwrite(&file[0], 1, file.size(), f);
        fclose(f);
        if (wr == file.size() && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) {
            ok = true;
        } else {
            DeleteFileA(tmp);
        }
    }
    if (ok) {
        if (outW) *outW = baseW;
        if (outH) *outH = baseH;
        if (outFmt) *outFmt = baseFmt;
        if (outLevels) *outLevels = totalLevels;
    }
    return ok;
}

static bool V2IsCacheableTextureCall(const void* data, UINT size, DWORD format,
                                     UINT mipLevels, UINT width, UINT height,
                                     DWORD usage, DWORD pool, const void* palette,
                                     DWORD colorKey) {
    if (!data || size < 262144u || palette || pool != 1u || usage != 0u || colorKey != 0u) {
        return false;
    }
    if (format != 0u && format != 0x31545844u) return false;
    if (mipLevels != 0xFFFFFFFDu && mipLevels != 1u) return false;
    if ((width != 0xFFFFFFFFu && width != 0xFFFFFFFEu) ||
        (height != 0xFFFFFFFFu && height != 0xFFFFFFFEu)) {
        return false;
    }
    return true;
}

static HRESULT __stdcall V2FastTextureCreateFromMemoryEx(
    void* device, const void* data, UINT size, UINT width, UINT height,
    UINT mipLevels, DWORD usage, DWORD format, DWORD pool, DWORD filter,
    DWORD mipFilter, DWORD colorKey, void* srcInfo, void* palette,
    void** texture) {
    if (!g_d3dxCreateTexFromMemExTrampoline) return E_FAIL;
    const unsigned char* magicBytes = static_cast<const unsigned char*>(data);
    const bool isDds = data && size >= 4 && magicBytes[0] == 'D' &&
                       magicBytes[1] == 'D' && magicBytes[2] == 'S' &&
                       magicBytes[3] == ' ';
    const bool isTga = data && size >= 18 && magicBytes[1] == 0 &&
                       (magicBytes[2] == 2 || magicBytes[2] == 10);
    const bool cacheable = g_fastTextureCache && g_textureCacheDir[0] &&
        !(isDds && format != 0u) &&
        V2IsCacheableTextureCall(data, size, format, mipLevels, width, height,
                                 usage, pool, palette, colorKey);
    if (!cacheable) {
        const bool servedDds = InterlockedExchange(&g_vfsServedDdsPending, 0) != 0 &&
                               isDds && format == 0x31545844u;
        char sidecar[MAX_PATH * 2 + 40] = {};
        if (servedDds) {
            strncpy_s(sidecar, sizeof(sidecar), g_vfsServedDdsSidecar, _TRUNCATE);
        }
        LARGE_INTEGER t0, t1;
        QueryPerformanceCounter(&t0);
        const HRESULT hr = g_d3dxCreateTexFromMemExTrampoline(
            device, data, size, width, height, mipLevels, usage, format, pool,
            filter, mipFilter, colorKey, srcInfo, palette, texture);
        QueryPerformanceCounter(&t1);
        if (servedDds && SUCCEEDED(hr) && srcInfo && sidecar[0]) {
            size_t infoSize = 0;
            void* info = V2ReadWholeFileBounded(sidecar, &infoSize, 28);
            if (info && infoSize >= 28) memcpy(srcInfo, info, 28);
            if (info) free(info);
        }
        return hr;
    }
    const uint64_t hash = V2TextureHash64(data, size);
    char path[MAX_PATH * 2 + 160];
    _snprintf_s(path, sizeof(path), _TRUNCATE,
                "%s\\%016llx_%08X_%08X_%08X_%08X_%08X_%08X.dds",
                g_textureCacheDir, static_cast<unsigned long long>(hash),
                static_cast<unsigned>(format), static_cast<unsigned>(mipLevels),
                static_cast<unsigned>(width), static_cast<unsigned>(height),
                static_cast<unsigned>(filter), static_cast<unsigned>(mipFilter));
    size_t ddsSize = 0;
    void* dds = V2ReadWholeFileBounded(path, &ddsSize, 64u * 1024u * 1024u);
    if (dds && V2IsValidDdsBuffer(dds, ddsSize)) {
        unsigned char tmpInfo[32] = {};
        const HRESULT hr = g_d3dxCreateTexFromMemExTrampoline(
            device, dds, static_cast<UINT>(ddsSize), width, height, mipLevels,
            usage, format, pool, filter, mipFilter, colorKey,
            srcInfo ? tmpInfo : nullptr, palette, texture);
        free(dds);
        if (SUCCEEDED(hr)) {
            if (srcInfo) {
                char infoPath[MAX_PATH * 2 + 176];
                _snprintf_s(infoPath, sizeof(infoPath), _TRUNCATE, "%s.info", path);
                size_t infoSize = 0;
                void* info = V2ReadWholeFileBounded(infoPath, &infoSize, 28);
                if (info && infoSize >= 28) {
                    memcpy(srcInfo, info, 28);
                } else {
                    memcpy(srcInfo, tmpInfo, 28);
                }
                if (info) free(info);
            }
            if (isTga && format == 0x31545844u) V2VfsWriteAtlasAlias(path);
            return hr;
        }
    } else {
        free(dds);
    }
    const HRESULT hr = g_d3dxCreateTexFromMemExTrampoline(
        device, data, size, width, height, mipLevels, usage, format, pool,
        filter, mipFilter, colorKey, srcInfo, palette, texture);
    if (SUCCEEDED(hr) && texture && *texture) {
        const bool saved = V2SaveTextureDdsFull(*texture, path,
                                                nullptr, nullptr, nullptr, nullptr);
        if (saved) {
            if (srcInfo) {
                char infoPath[MAX_PATH * 2 + 176];
                _snprintf_s(infoPath, sizeof(infoPath), _TRUNCATE, "%s.info", path);
                FILE* f = nullptr;
                if (fopen_s(&f, infoPath, "wb") == 0 && f) {
                    fwrite(srcInfo, 1, 28, f);
                    fclose(f);
                }
            }
            if (isTga && format == 0x31545844u) V2VfsWriteAtlasAlias(path);
        }
    }
    return hr;
}

static bool InstallFastTextureCache() {
    if (g_d3dxCreateTexFromMemExTrampoline) return true;
    char pluginDir[MAX_PATH] = {};
    if (!GetPluginDirectory(pluginDir, sizeof(pluginDir))) return false;
    _snprintf_s(g_textureCacheDir, sizeof(g_textureCacheDir), _TRUNCATE,
                "%s\\v2dll_texture_cache", pluginDir);
    if (!EnsureDirectoryExists(g_textureCacheDir)) {
        g_textureCacheDir[0] = '\0';
        return false;
    }
    HMODULE d3dx = GetModuleHandleA("d3dx9_41.dll");
    if (!d3dx) d3dx = LoadLibraryA("d3dx9_41.dll");
    if (!d3dx) return false;
    FARPROC proc = GetProcAddress(d3dx, "D3DXCreateTextureFromFileInMemoryEx");
    if (!proc) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(d3dx);
    const uintptr_t addr = reinterpret_cast<uintptr_t>(proc);
    if (addr < base || (addr - base) > 0xFFFFFFFFull) return false;
    static const unsigned char prologue[5] = {0x8B, 0xFF, 0x55, 0x8B, 0xEC};
    unsigned char* trampoline = nullptr;
    if (!InstallEntryHook(base, static_cast<uint32_t>(addr - base), prologue,
                          sizeof(prologue),
                          reinterpret_cast<void*>(&V2FastTextureCreateFromMemoryEx),
                          &trampoline)) {
        return false;
    }
    g_d3dxCreateTexFromMemExTrampoline =
        reinterpret_cast<V2D3dxCreateTexFromMemExFn>(trampoline);
    return true;
}

// --- Fast startup tweaks ----------------------------------------------------
// 1) FUN_009D80A0 benchmarks the CPU by busy-waiting for a full
//    QueryPerformanceFrequency period (~1 second) just to print a "CPU speed: N
//    MHz" line in the startup log; the result is only logged. Return a fixed
//    value instantly.
// 2) WinMain's initialization calls Sleep(1000) once after setting up the boot
//    screen; shorten that fixed delay to 200 ms.
static int __cdecl V2FastCpuSpeedBenchmark() {
    return 2400;
}

static bool InstallFastStartup(uintptr_t imageBase) {
    bool ok = false;
    static const unsigned char benchPrologue[6] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8};
    unsigned char* trampoline = nullptr;
    if (InstallEntryHook(imageBase, 0x5D80A0u, benchPrologue, sizeof(benchPrologue),
                         reinterpret_cast<void*>(&V2FastCpuSpeedBenchmark),
                         &trampoline)) {
        ok = true;
    }
    // Sleep(1000) call site: 68 E8 03 00 00 FF 15 <relocated IAT slot>.
    unsigned char* site = reinterpret_cast<unsigned char*>(imageBase + 0x57CAB8u);
    if (site[0] == 0x68 && site[1] == 0xE8 && site[2] == 0x03 && site[3] == 0x00 &&
        site[4] == 0x00 && site[5] == 0xFF && site[6] == 0x15) {
        DWORD old = 0;
        if (VirtualProtect(site, 11, PAGE_EXECUTE_READWRITE, &old)) {
            const uint32_t ms = 200u;
            memcpy(site + 1, &ms, 4);
            DWORD ign = 0;
            VirtualProtect(site, 11, old, &ign);
            FlushInstructionCache(GetCurrentProcess(), site, 11);
            ok = true;
        }
    }
    return ok;
}

// --- Fast virtual file I/O ---------------------------------------------------
// The engine reads data files through the linked PHYSFS library. Every
// PHYSFS_openRead resolves the virtual path against the mount points with
// attribute lookups and then opens the file; the loading phases open thousands
// of small history/common/gfx files, so those repeated PHYSFS lookups are most
// of the startup time spent in kernel file queries. The hooks below resolve
// clean relative paths directly against the engine's user folder (Documents\
// Paradox Interactive\Victoria II[\<user_dir>]), then the active mod folder,
// then the game folder (same overlay order as PHYSFS) and back read handles
// with Win32 HANDLEs. The user folder must come first: runtime map cache files
// live there and shadow the base game placeholders under map\cache. Any path
// outside that simple overlay, any unexpected error, or more than one active
// mod falls back to the native PHYSFS functions, so behavior is unchanged.
struct V2VfsHandle {
    uint32_t magic;
    uint32_t kind;
    HANDLE file;
    int64_t size;
    int64_t pos;
    unsigned char* rbuf;
    uint32_t rcap;
    uint32_t rlen;
    uint32_t roff;
};
static const uint32_t kV2VfsMagic = 0x56324648u;  // 'V2FH'
typedef void* (__cdecl* V2PhysfsOpenReadFn)(const char* fname);
typedef int64_t (__cdecl* V2PhysfsRead64Fn)(void* handle, void* buffer,
                                            uint32_t objSize, uint32_t objCount);
typedef int (__cdecl* V2PhysfsCloseFn)(void* handle);
typedef int (__cdecl* V2PhysfsSeekFn)(void* handle, uint64_t offset);
typedef int64_t (__cdecl* V2PhysfsFileLengthFn)(void* handle);
typedef int (__cdecl* V2PhysfsFlushFn)(void* handle);
typedef int (__cdecl* V2PhysfsSetBufferFn)(void* handle, uint64_t bufsize);
typedef int64_t (__cdecl* V2PhysfsWrite64Fn)(void* handle, const void* buffer,
                                             uint32_t objSize, uint32_t objCount);
typedef const char* (__cdecl* V2PhysfsGetRealDirFn)(const char* path);
typedef int (__cdecl* V2PhysfsIsDirectoryFn)(const char* path);

static V2PhysfsGetRealDirFn g_physfsGetRealDirOrig = nullptr;
static V2PhysfsIsDirectoryFn g_physfsIsDirectoryOrig = nullptr;
static V2PhysfsOpenReadFn g_physfsOpenReadOrig = nullptr;
static V2PhysfsRead64Fn g_physfsReadOrig = nullptr;
static V2PhysfsCloseFn g_physfsCloseOrig = nullptr;
static V2PhysfsSeekFn g_physfsSeekOrig = nullptr;
static V2PhysfsFileLengthFn g_physfsFileLengthOrig = nullptr;
static V2PhysfsFlushFn g_physfsFlushOrig = nullptr;
static V2PhysfsSetBufferFn g_physfsSetBufferOrig = nullptr;
static V2PhysfsWrite64Fn g_physfsWriteOrig = nullptr;
static std::vector<std::string> g_vfsRoots;
static volatile LONG g_vfsRootsState = 0;  // 0=uninit, 1=initializing, 2=done
static volatile LONG g_vfsFastUsable = 0;
static bool g_vfsUserRootFirst = false;

// Negative-cache for top-level content directories that are absent from the
// user folder (for example Documents\...\<mod>\history). The game only writes
// map/cache, logs, music, save games and generated gfx there at runtime, so
// those roots are always probed; the remaining content directories are
// read-only during a run and can be skipped after the first miss. This keeps
// the user folder first (matching PHYSFS) without paying a failed Win32 lookup
// on every history/common/gfx file when the mod keeps them in its own folder.
struct V2VfsTopDirEntry {
    char top[48];
    volatile LONG state;  // 0=empty, 1=directory exists, 2=absent
};
static V2VfsTopDirEntry g_vfsTopDirCache[64] = {};
static SRWLOCK g_vfsTopDirLock = SRWLOCK_INIT;

static bool V2VfsUserRootCouldHave(const char* rel) {
    if (!g_vfsUserRootFirst || !rel || !rel[0]) return true;
    const char* sep = strchr(rel, '\\');
    if (!sep) return true;
    const size_t topLen = static_cast<size_t>(sep - rel);
    if (topLen == 0 || topLen >= sizeof(g_vfsTopDirCache[0].top)) return true;
    char top[sizeof(g_vfsTopDirCache[0].top)];
    for (size_t i = 0; i < topLen; ++i) {
        char c = rel[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        top[i] = c;
    }
    top[topLen] = '\0';
    static const char* runtimeDirs[] = {"gfx", "map", "logs", "music",
                                        "save games", "screenshots"};
    for (size_t i = 0; i < sizeof(runtimeDirs) / sizeof(runtimeDirs[0]); ++i) {
        if (strcmp(top, runtimeDirs[i]) == 0) return true;
    }
    AcquireSRWLockExclusive(&g_vfsTopDirLock);
    int slot = -1;
    int empty = -1;
    for (int i = 0; i < 64; ++i) {
        if (g_vfsTopDirCache[i].state == 0) {
            if (empty < 0) empty = i;
            continue;
        }
        if (strcmp(g_vfsTopDirCache[i].top, top) == 0) {
            slot = i;
            break;
        }
    }
    if (slot >= 0) {
        const bool result = g_vfsTopDirCache[slot].state == 1;
        ReleaseSRWLockExclusive(&g_vfsTopDirLock);
        return result;
    }
    if (!g_vfsRoots.empty()) {
        char probePath[MAX_PATH * 2 + 64];
        if (_snprintf_s(probePath, sizeof(probePath), _TRUNCATE, "%s\\%s",
                        g_vfsRoots[0].c_str(), top) >= 0) {
            const DWORD attr = GetFileAttributesA(probePath);
            const bool exists = attr != INVALID_FILE_ATTRIBUTES &&
                                (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (empty >= 0) {
                strncpy_s(g_vfsTopDirCache[empty].top,
                          sizeof(g_vfsTopDirCache[empty].top), top, _TRUNCATE);
                g_vfsTopDirCache[empty].state = exists ? 1 : 2;
            }
            ReleaseSRWLockExclusive(&g_vfsTopDirLock);
            return exists;
        }
    }
    ReleaseSRWLockExclusive(&g_vfsTopDirLock);
    return true;
}
// Native PHYSFS mounts the engine's user folder (Documents\Paradox Interactive\
// Victoria II, plus the .mod user_dir subfolder when declared) as the first
// search path entry, ahead of the mod folder and the game folder. Runtime
// cache files (map\cache\*, save games, settings) live there, so the direct
// overlay must probe that folder first to see the same files PHYSFS sees.
static bool V2GetDocumentsDirectory(char* out, size_t outSize) {
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    typedef HRESULT (WINAPI* V2ShGetFolderPathAFn)(HWND, int, HANDLE, DWORD, LPSTR);
    static V2ShGetFolderPathAFn getPath = nullptr;
    static volatile LONG initState = 0;
    if (InterlockedCompareExchange(&initState, 1, 0) == 0) {
        HMODULE shell = GetModuleHandleA("shell32.dll");
        if (shell) {
            getPath = reinterpret_cast<V2ShGetFolderPathAFn>(
                reinterpret_cast<void*>(GetProcAddress(shell, "SHGetFolderPathA")));
        }
        InterlockedExchange(&initState, 2);
    } else {
        while (InterlockedCompareExchange(&initState, 2, 2) != 2) Sleep(0);
    }
    if (!getPath) return false;
    char docs[MAX_PATH] = {};
    if (FAILED(getPath(nullptr, 0x0005 /* CSIDL_PERSONAL */, nullptr, 0, docs)) ||
        !docs[0]) {
        return false;
    }
    size_t n = strlen(docs);
    while (n > 0 && (docs[n - 1] == '\\' || docs[n - 1] == '/')) docs[--n] = '\0';
    if (!n || n + 1 > outSize) return false;
    memcpy(out, docs, n + 1);
    return true;
}

static bool V2BuildActiveUserRoot(const ActiveModFolderInfo* mod, char* out,
                                  size_t outSize) {
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    char docs[MAX_PATH] = {};
    if (!V2GetDocumentsDirectory(docs, sizeof(docs))) return false;
    const char* userDir = (mod && mod->userDir[0]) ? mod->userDir : nullptr;
    if (userDir) {
        if (userDir[0] == '\\' || userDir[0] == '/' || strchr(userDir, ':') ||
            strstr(userDir, "..")) {
            return false;
        }
        if (_snprintf_s(out, outSize, _TRUNCATE,
                        "%s\\Paradox Interactive\\Victoria II\\%s",
                        docs, userDir) < 0) {
            out[0] = '\0';
            return false;
        }
    } else if (_snprintf_s(out, outSize, _TRUNCATE,
                           "%s\\Paradox Interactive\\Victoria II", docs) < 0) {
        out[0] = '\0';
        return false;
    }
    NormalizePathSlashes(out);
    return out[0] != '\0';
}

static bool V2VfsEnsureRoots() {
    if (InterlockedCompareExchange(&g_vfsRootsState, 1, 0) == 0) {
        char gameDir[MAX_PATH] = {};
        GetGameDirectory(gameDir, sizeof(gameDir));
        ActiveModFolderInfo mods[8];
        const int count = CollectActiveModFolders(mods, 8);
        if (count <= 1) {
            char userRoot[MAX_PATH * 2] = {};
            if (V2BuildActiveUserRoot(count == 1 ? &mods[0] : nullptr,
                                      userRoot, sizeof(userRoot))) {
                g_vfsRoots.push_back(userRoot);
                g_vfsUserRootFirst = true;
            }
            if (count == 1) {
                g_vfsRoots.push_back(mods[0].folder);
            } else if (g_modFolderPath[0]) {
                g_vfsRoots.push_back(g_modFolderPath);
            }
            if (gameDir[0]) g_vfsRoots.push_back(gameDir);
        }
        InterlockedExchange(&g_vfsFastUsable, g_vfsRoots.empty() ? 0 : 1);
        InterlockedExchange(&g_vfsRootsState, 2);
    } else {
        while (InterlockedCompareExchange(&g_vfsRootsState, 2, 2) != 2) Sleep(0);
    }
    return g_vfsFastUsable != 0;
}

static bool V2VfsMakeRel(const char* virtualPath, char* rel, size_t relCap) {
    if (!virtualPath || !rel || relCap < 2) return false;
    const char* p = virtualPath;
    while (*p == '/' || *p == '\\') ++p;
    if (!*p) return false;
    size_t n = 0;
    for (; *p; ++p) {
        char c = *p;
        if (c == '/') c = '\\';
        if (c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
            c == '>' || c == '|') {
            return false;
        }
        if (n + 1 >= relCap) return false;
        rel[n++] = c;
    }
    rel[n] = '\0';
    if (rel[0] == '\\' || rel[n - 1] == '\\') return false;
    if (rel[0] == '.' && (rel[1] == '\\' || rel[1] == '\0')) return false;
    for (size_t i = 0; i + 1 < n; ++i) {
        if (rel[i] == '.' && rel[i + 1] == '.' &&
            (i == 0 || rel[i - 1] == '\\') &&
            (i + 2 == n || rel[i + 2] == '\\')) {
            return false;
        }
    }
    return true;
}

// 1 = regular file found in one of the overlay roots, 0 = not found there,
// -1 = path not handled by the direct overlay (caller must use native PHYSFS).
static int V2VfsProbeFile(const char* virtualPath, char* outPath, size_t outCap) {
    if (!g_fastFileIo || !V2VfsEnsureRoots()) return -1;
    char rel[MAX_PATH * 2];
    if (!V2VfsMakeRel(virtualPath, rel, sizeof(rel))) return -1;
    for (size_t i = 0; i < g_vfsRoots.size(); ++i) {
        if (i == 0 && g_vfsUserRootFirst && !V2VfsUserRootCouldHave(rel)) continue;
        char path[MAX_PATH * 2 + 8];
        if (_snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\%s",
                        g_vfsRoots[i].c_str(), rel) < 0) {
            return -1;
        }
        const DWORD attr = GetFileAttributesA(path);
        if (attr != INVALID_FILE_ATTRIBUTES) {
            if (attr & FILE_ATTRIBUTE_DIRECTORY) return -1;
            if (outPath && outCap) strncpy_s(outPath, outCap, path, _TRUNCATE);
            return 1;
        }
        const DWORD err = GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) return -1;
    }
    return 0;
}

static char g_vfsLastOpenRel[MAX_PATH * 2] = {};
static volatile LONG g_vfsLastOpenRoot = -1;
static SRWLOCK g_vfsLastOpenLock = SRWLOCK_INIT;

static const char* __cdecl V2FastPhysfsGetRealDir(const char* path) {
    if (!g_physfsGetRealDirOrig) return nullptr;
    if (!g_fastFileIo || !path || !path[0] || !V2VfsEnsureRoots()) {
        return g_physfsGetRealDirOrig(path);
    }
    char rel[MAX_PATH * 2];
    if (!V2VfsMakeRel(path, rel, sizeof(rel))) return g_physfsGetRealDirOrig(path);
    if (g_vfsLastOpenRoot >= 0) {
        bool hit = false;
        LONG idx = -1;
        AcquireSRWLockExclusive(&g_vfsLastOpenLock);
        idx = g_vfsLastOpenRoot;
        if (idx >= 0 && idx < static_cast<LONG>(g_vfsRoots.size()) &&
            strcmp(g_vfsLastOpenRel, rel) == 0) {
            hit = true;
        }
        ReleaseSRWLockExclusive(&g_vfsLastOpenLock);
        if (hit) return g_vfsRoots[idx].c_str();
    }
    for (size_t i = 0; i < g_vfsRoots.size(); ++i) {
        if (i == 0 && g_vfsUserRootFirst && !V2VfsUserRootCouldHave(rel)) continue;
        char candidate[MAX_PATH * 2 + 8];
        if (_snprintf_s(candidate, sizeof(candidate), _TRUNCATE, "%s\\%s",
                        g_vfsRoots[i].c_str(), rel) < 0) {
            return g_physfsGetRealDirOrig(path);
        }
        const DWORD attr = GetFileAttributesA(candidate);
        if (attr != INVALID_FILE_ATTRIBUTES) return g_vfsRoots[i].c_str();
        const DWORD err = GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
            return g_physfsGetRealDirOrig(path);
        }
    }
    return g_physfsGetRealDirOrig(path);
}
static int __cdecl V2FastPhysfsIsDirectory(const char* path) {
    if (!g_physfsIsDirectoryOrig) return 0;
    if (!g_fastFileIo || !path || !path[0] || !V2VfsEnsureRoots()) {
        return g_physfsIsDirectoryOrig(path);
    }
    char rel[MAX_PATH * 2];
    if (!V2VfsMakeRel(path, rel, sizeof(rel))) return g_physfsIsDirectoryOrig(path);
    for (size_t i = 0; i < g_vfsRoots.size(); ++i) {
        if (i == 0 && g_vfsUserRootFirst && !V2VfsUserRootCouldHave(rel)) continue;
        char candidate[MAX_PATH * 2 + 8];
        if (_snprintf_s(candidate, sizeof(candidate), _TRUNCATE, "%s\\%s",
                        g_vfsRoots[i].c_str(), rel) < 0) {
            return g_physfsIsDirectoryOrig(path);
        }
        const DWORD attr = GetFileAttributesA(candidate);
        if (attr != INVALID_FILE_ATTRIBUTES) {
            return (attr & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        }
        const DWORD err = GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
            return g_physfsIsDirectoryOrig(path);
        }
    }
    return g_physfsIsDirectoryOrig(path);
}
static bool V2VfsIsOurs(const void* handle) {
    return handle && *reinterpret_cast<const volatile uint32_t*>(handle) == kV2VfsMagic;
}

static void* __cdecl V2FastPhysfsOpenRead(const char* fname) {
    if (!g_physfsOpenReadOrig) return nullptr;
    if (!g_fastFileIo || !fname || !fname[0] || !g_physfsReadOrig ||
        !g_physfsCloseOrig || !g_physfsSeekOrig || !g_physfsFileLengthOrig ||
        !g_physfsFlushOrig || !g_physfsSetBufferOrig || !g_physfsWriteOrig) {
        return g_physfsOpenReadOrig(fname);
    }
    if (!V2VfsEnsureRoots()) return g_physfsOpenReadOrig(fname);
    char rel[MAX_PATH * 2];
    if (!V2VfsMakeRel(fname, rel, sizeof(rel))) return g_physfsOpenReadOrig(fname);
    const bool flagAtlasPath = g_fastTextureCache && g_textureCacheDir[0] &&
                               V2VfsIsFlagAtlasVirtualPath(fname);

    char aliasKeyHex[32] = {};
    if (flagAtlasPath) {
        for (size_t i = 0; i < g_vfsRoots.size(); ++i) {
            if (i == 0 && g_vfsUserRootFirst && !V2VfsUserRootCouldHave(rel)) continue;
            char path[MAX_PATH * 2 + 8];
            if (_snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\%s",
                            g_vfsRoots[i].c_str(), rel) < 0) break;
            WIN32_FILE_ATTRIBUTE_DATA fad;
            if (!GetFileAttributesExA(path, GetFileExInfoStandard, &fad)) {
                const DWORD err = GetLastError();
                if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) continue;
                break;
            }
            if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) break;
            ULARGE_INTEGER fsz, fmt;
            fsz.LowPart = fad.nFileSizeLow;
            fsz.HighPart = fad.nFileSizeHigh;
            fmt.LowPart = fad.ftLastWriteTime.dwLowDateTime;
            fmt.HighPart = fad.ftLastWriteTime.dwHighDateTime;
            const uint64_t key = V2VfsAtlasAliasKey(fname, fsz.QuadPart, fmt.QuadPart);
            _snprintf_s(aliasKeyHex, sizeof(aliasKeyHex), _TRUNCATE, "%016llx",
                        static_cast<unsigned long long>(key));
            char aliasPath[MAX_PATH * 2 + 96];
            _snprintf_s(aliasPath, sizeof(aliasPath), _TRUNCATE, "%s\\alias_%s.txt",
                        g_textureCacheDir, aliasKeyHex);
            char baseName[128] = {};
            FILE* af = nullptr;
            if (fopen_s(&af, aliasPath, "rb") == 0 && af) {
                const size_t rd = fread(baseName, 1, sizeof(baseName) - 1, af);
                fclose(af);
                baseName[rd] = '\0';
                for (size_t k = 0; k < rd; ++k) {
                    if (baseName[k] == '\r' || baseName[k] == '\n') {
                        baseName[k] = '\0';
                        break;
                    }
                }
            }
            if (V2VfsDdsBasenameValid(baseName)) {
                char ddsPath[MAX_PATH * 2 + 160];
                if (_snprintf_s(ddsPath, sizeof(ddsPath), _TRUNCATE, "%s\\%s",
                                g_textureCacheDir, baseName) >= 0) {
                    HANDLE dh = CreateFileA(ddsPath, GENERIC_READ,
                                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                            nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN,
                                            nullptr);
                    if (dh != INVALID_HANDLE_VALUE) {
                        LARGE_INTEGER dsz;
                        if (GetFileSizeEx(dh, &dsz) && dsz.QuadPart > 128) {
                            V2VfsHandle* vf =
                                static_cast<V2VfsHandle*>(malloc(sizeof(V2VfsHandle)));
                            if (vf) {
                                vf->magic = kV2VfsMagic;
                                vf->kind = 1;
                                vf->file = dh;
                                vf->size = static_cast<int64_t>(dsz.QuadPart);
                                vf->pos = 0;
                                vf->rbuf = nullptr;
                                vf->rcap = 0;
                                vf->rlen = 0;
                                vf->roff = 0;
                                _snprintf_s(g_vfsServedDdsSidecar,
                                            sizeof(g_vfsServedDdsSidecar), _TRUNCATE,
                                            "%s.info", ddsPath);
                                InterlockedExchange(&g_vfsServedDdsPending, 1);
                                InterlockedExchange(&g_vfsAtlasPendingTga, 0);
                                return vf;
                            }
                        }
                        CloseHandle(dh);
                    }
                }
            }
            strncpy_s(g_vfsAtlasAliasKey, sizeof(g_vfsAtlasAliasKey),
                      aliasKeyHex, _TRUNCATE);
            break;
        }
    }
    for (size_t i = 0; i < g_vfsRoots.size(); ++i) {
        if (i == 0 && g_vfsUserRootFirst && !V2VfsUserRootCouldHave(rel)) continue;
        char path[MAX_PATH * 2 + 8];
        if (_snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\%s",
                        g_vfsRoots[i].c_str(), rel) < 0) {
            return g_physfsOpenReadOrig(fname);
        }
        HANDLE h = CreateFileA(path, GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN,
                               nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            const DWORD err = GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) continue;
            return g_physfsOpenReadOrig(fname);
        }
        LARGE_INTEGER sz;
        if (!GetFileSizeEx(h, &sz)) {
            CloseHandle(h);
            return g_physfsOpenReadOrig(fname);
        }
        V2VfsHandle* vf = static_cast<V2VfsHandle*>(malloc(sizeof(V2VfsHandle)));
        if (!vf) {
            CloseHandle(h);
            return g_physfsOpenReadOrig(fname);
        }
        vf->magic = kV2VfsMagic;
        vf->kind = 1;
        vf->file = h;
        vf->size = static_cast<int64_t>(sz.QuadPart);
        vf->pos = 0;
        vf->rbuf = nullptr;
        vf->rcap = 0;
        vf->rlen = 0;
        vf->roff = 0;
        if (flagAtlasPath && aliasKeyHex[0]) {
            strncpy_s(g_vfsAtlasAliasKey, sizeof(g_vfsAtlasAliasKey),
                      aliasKeyHex, _TRUNCATE);
            InterlockedExchange(&g_vfsAtlasPendingTga, 1);
            InterlockedExchange(&g_vfsServedDdsPending, 0);
        }
        AcquireSRWLockExclusive(&g_vfsLastOpenLock);
        strncpy_s(g_vfsLastOpenRel, sizeof(g_vfsLastOpenRel), rel, _TRUNCATE);
        InterlockedExchange(&g_vfsLastOpenRoot, static_cast<LONG>(i));
        ReleaseSRWLockExclusive(&g_vfsLastOpenLock);
        return vf;
    }
    return g_physfsOpenReadOrig(fname);
}

static int64_t __cdecl V2FastPhysfsRead(void* handle, void* buffer,
                                        uint32_t objSize, uint32_t objCount) {
    if (!g_physfsReadOrig) return -1;
    if (!V2VfsIsOurs(handle)) return g_physfsReadOrig(handle, buffer, objSize, objCount);
    if (objSize == 0 || objCount == 0) return 0;
    if (!buffer) return -1;
    const uint64_t total64 = static_cast<uint64_t>(objSize) * static_cast<uint64_t>(objCount);
    if (total64 > 0x20000000ull) return -1;
    V2VfsHandle* vf = static_cast<V2VfsHandle*>(handle);
    unsigned char* out = static_cast<unsigned char*>(buffer);
    size_t total = static_cast<size_t>(total64);
    size_t done = 0;
    if (vf->roff < vf->rlen) {
        const size_t avail = static_cast<size_t>(vf->rlen - vf->roff);
        const size_t take = avail < total ? avail : total;
        memcpy(out, vf->rbuf + vf->roff, take);
        vf->roff += static_cast<uint32_t>(take);
        vf->pos += static_cast<int64_t>(take);
        done += take;
    }
    if (done < total && (total - done) >= 0x10000u) {
        size_t want = total - done;
        if (want > 0x10000000u) want = 0x10000000u;
        DWORD got = 0;
        if (!ReadFile(vf->file, out + done, static_cast<DWORD>(want), &got, nullptr)) {
            if (done == 0) return -1;
            return static_cast<int64_t>(done / objSize);
        }
        vf->pos += static_cast<int64_t>(got);
        done += got;
        vf->rlen = 0;
        vf->roff = 0;
    }
    while (done < total) {
        if (!vf->rbuf) {
            vf->rbuf = static_cast<unsigned char*>(malloc(0x10000));
            if (!vf->rbuf) break;
            vf->rcap = 0x10000;
        }
        DWORD got = 0;
        if (!ReadFile(vf->file, vf->rbuf, vf->rcap, &got, nullptr)) {
            if (done == 0) return -1;
            break;
        }
        if (got == 0) break;
        vf->rlen = got;
        vf->roff = 0;
        const size_t want = total - done;
        const size_t take = static_cast<size_t>(got) < want ? static_cast<size_t>(got) : want;
        memcpy(out + done, vf->rbuf, take);
        vf->roff = static_cast<uint32_t>(take);
        vf->pos += static_cast<int64_t>(take);
        done += take;
    }
    return static_cast<int64_t>(done / objSize);
}

static int __cdecl V2FastPhysfsClose(void* handle) {
    if (!g_physfsCloseOrig) return 0;
    if (!V2VfsIsOurs(handle)) return g_physfsCloseOrig(handle);
    V2VfsHandle* vf = static_cast<V2VfsHandle*>(handle);
    if (vf->file && vf->file != INVALID_HANDLE_VALUE) CloseHandle(vf->file);
    if (vf->rbuf) free(vf->rbuf);
    vf->magic = 0;
    free(vf);
    return 1;
}

static int __cdecl V2FastPhysfsSeek(void* handle, uint64_t offset) {
    if (!g_physfsSeekOrig) return 0;
    if (!V2VfsIsOurs(handle)) return g_physfsSeekOrig(handle, offset);
    V2VfsHandle* vf = static_cast<V2VfsHandle*>(handle);
    LARGE_INTEGER li;
    li.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(vf->file, li, nullptr, FILE_BEGIN)) return 0;
    vf->pos = static_cast<int64_t>(offset);
    vf->rlen = 0;
    vf->roff = 0;
    return 1;
}

static int64_t __cdecl V2FastPhysfsFileLength(void* handle) {
    if (!g_physfsFileLengthOrig) return -1;
    if (!V2VfsIsOurs(handle)) return g_physfsFileLengthOrig(handle);
    return static_cast<V2VfsHandle*>(handle)->size;
}

static int __cdecl V2FastPhysfsFlush(void* handle) {
    if (!g_physfsFlushOrig) return 0;
    if (!V2VfsIsOurs(handle)) return g_physfsFlushOrig(handle);
    return 1;
}

static int __cdecl V2FastPhysfsSetBuffer(void* handle, uint64_t bufsize) {
    (void)bufsize;
    if (!g_physfsSetBufferOrig) return 0;
    if (!V2VfsIsOurs(handle)) return g_physfsSetBufferOrig(handle, bufsize);
    return 1;
}

static int64_t __cdecl V2FastPhysfsWrite(void* handle, const void* buffer,
                                         uint32_t objSize, uint32_t objCount) {
    if (!g_physfsWriteOrig) return -1;
    if (!V2VfsIsOurs(handle)) return g_physfsWriteOrig(handle, buffer, objSize, objCount);
    return -1;  // our handles are read-only, like native read handles
}

static bool InstallFastFileIo(uintptr_t imageBase) {
    if (g_physfsOpenReadOrig) return true;
    static const unsigned char readPrologue[7] = {0x55, 0x8B, 0xEC, 0x57, 0x8B, 0x7D, 0x08};
    static const unsigned char closePrologue[8] = {0x55, 0x8B, 0xEC, 0xA1, 0xA0, 0x0A, 0xF2, 0x00};
    static const unsigned char seekPrologue[8] = {0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0x75, 0x08};
    static const unsigned char lenPrologue[6] = {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08};
    static const unsigned char flushPrologue[7] = {0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x08};
    static const unsigned char setBufPrologue[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08};
    static const unsigned char writePrologue[7] = {0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x08};
    static const unsigned char openReadPrologue[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10};
    // CreatineCore's patch.dll hotpatches PHYSFS_openRead/read/close entries to
    // its own logging wrappers before this plugin initializes. Hook those
    // wrappers when present and validated, otherwise hook the PHYSFS entries.
    static const unsigned char patchReadPrologue[6] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8};
    static const unsigned char patchOpenReadPrologue[7] = {0x55, 0x8B, 0xEC, 0x57, 0x8B, 0x7D, 0x08};
    const uintptr_t patchBase = reinterpret_cast<uintptr_t>(GetModuleHandleA("patch.dll"));
    // cmp dword ptr [patchBase+0x31DB20], 0: the absolute address in the
    // prologue is relocated at load time, so build the expected bytes.
    unsigned char patchClosePrologue[10] = {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0, 0, 0, 0, 0x00};
    if (patchBase) {
        const uint32_t relocAddr = static_cast<uint32_t>(patchBase + 0x31DB20u);
        memcpy(&patchClosePrologue[5], &relocAddr, 4);
    }
    const auto install = [](uintptr_t base, uint32_t rva, const unsigned char* pro,
                            size_t len, void* repl, void** out) -> bool {
        unsigned char* t = nullptr;
        if (!base) return false;
        if (!InstallEntryHook(base, rva, pro, len, repl, &t)) return false;
        *out = t;
        return true;
    };
    if (!install(patchBase, 0x1E710u, patchReadPrologue, sizeof(patchReadPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsRead),
                 reinterpret_cast<void**>(&g_physfsReadOrig)) &&
        !install(imageBase, 0x7206E0u, readPrologue, sizeof(readPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsRead),
                 reinterpret_cast<void**>(&g_physfsReadOrig))) {
        return false;
    }
    if (!install(patchBase, 0x1E880u, patchClosePrologue, sizeof(patchClosePrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsClose),
                 reinterpret_cast<void**>(&g_physfsCloseOrig)) &&
        !install(imageBase, 0x7221E0u, closePrologue, sizeof(closePrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsClose),
                 reinterpret_cast<void**>(&g_physfsCloseOrig))) {
        return false;
    }
    if (!install(imageBase, 0x722360u, seekPrologue, sizeof(seekPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsSeek),
                 reinterpret_cast<void**>(&g_physfsSeekOrig))) return false;
    if (!install(imageBase, 0x7207C0u, lenPrologue, sizeof(lenPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsFileLength),
                 reinterpret_cast<void**>(&g_physfsFileLengthOrig))) return false;
    if (!install(imageBase, 0x7207E0u, flushPrologue, sizeof(flushPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsFlush),
                 reinterpret_cast<void**>(&g_physfsFlushOrig))) return false;
    if (!install(imageBase, 0x722430u, setBufPrologue, sizeof(setBufPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsSetBuffer),
                 reinterpret_cast<void**>(&g_physfsSetBufferOrig))) return false;
    if (!install(imageBase, 0x7222F0u, writePrologue, sizeof(writePrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsWrite),
                 reinterpret_cast<void**>(&g_physfsWriteOrig))) return false;
    static const unsigned char getRealDirPrologue[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C};
    static const unsigned char isDirPrologue[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10};
    if (!install(imageBase, 0x721460u, getRealDirPrologue, sizeof(getRealDirPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsGetRealDir),
                 reinterpret_cast<void**>(&g_physfsGetRealDirOrig))) return false;
    if (!install(imageBase, 0x7219E0u, isDirPrologue, sizeof(isDirPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsIsDirectory),
                 reinterpret_cast<void**>(&g_physfsIsDirectoryOrig))) return false;
    if (!install(patchBase, 0x1E5C0u, patchOpenReadPrologue, sizeof(patchOpenReadPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsOpenRead),
                 reinterpret_cast<void**>(&g_physfsOpenReadOrig)) &&
        !install(imageBase, 0x721F40u, openReadPrologue, sizeof(openReadPrologue),
                 reinterpret_cast<void*>(&V2FastPhysfsOpenRead),
                 reinterpret_cast<void**>(&g_physfsOpenReadOrig))) {
        return false;
    }
    return true;
}

// --- Fast gfx/flags metadata cache ------------------------------------------
// "Loading Flags" validates each flag atlas by walking the flag lists and
// asking PHYSFS_exists / PHYSFS_getLastModTime for every flag texture. The
// same ~hundreds of gfx/flags/*.tga paths are checked again for every flag
// atlas/ideology, and each PHYSFS query re-resolves the mod/base overlay
// through the virtual filesystem. Cache the first result per path for the
// duration of the process; gfx/flags is read-only game content that the engine
// never writes while running, so the answers are identical.
typedef int (__cdecl* V2PhysfsExistsFn)(const char* path);
typedef int64_t (__cdecl* V2PhysfsLastModTimeFn)(const char* path);

struct V2FlagFsCacheSlot {
    char path[96];
    uint64_t hash;
    int32_t exists;      // 0 = known false, 1 = known true
    int32_t existsKnown;
    int32_t mtimeKnown;
    int64_t mtime;
};

static const uint32_t kFlagFsCacheSlots = 8192;
static V2FlagFsCacheSlot g_flagFsCache[kFlagFsCacheSlots] = {};
static SRWLOCK g_flagFsCacheLock = SRWLOCK_INIT;
static V2PhysfsExistsFn g_physfsExistsOrig = nullptr;
static V2PhysfsLastModTimeFn g_physfsLastModTimeOrig = nullptr;
static volatile LONG g_flagFsCacheHits = 0;
static volatile LONG g_flagFsCacheMisses = 0;

static bool V2IsFlagsAssetPath(const char* p) {
    if (!p) return false;
    static const char prefix[] = "gfx/flags/";
    for (int i = 0; prefix[i]; ++i) {
        char c = p[i];
        if (c == '\0') return false;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != prefix[i]) return false;
    }
    return true;
}

static uint64_t V2HashFlagPath(const char* s) {
    uint64_t h = 1469598103934665603ULL;
    while (*s) {
        h ^= static_cast<unsigned char>(*s++);
        h *= 1099511628211ULL;
    }
    return h;
}

static V2FlagFsCacheSlot* V2FindFlagFsSlotLocked(const char* path, uint64_t hash,
                                                 bool create) {
    const size_t len = strlen(path);
    if (len == 0 || len >= sizeof(g_flagFsCache[0].path)) return nullptr;
    uint32_t idx = static_cast<uint32_t>(hash) & (kFlagFsCacheSlots - 1);
    for (uint32_t n = 0; n < 64; ++n) {
        V2FlagFsCacheSlot& slot = g_flagFsCache[(idx + n) & (kFlagFsCacheSlots - 1)];
        if (slot.path[0] == '\0') {
            if (!create) return nullptr;
            memcpy(slot.path, path, len + 1);
            slot.hash = hash;
            slot.exists = 0;
            slot.existsKnown = 0;
            slot.mtimeKnown = 0;
            slot.mtime = 0;
            return &slot;
        }
        if (slot.hash == hash && strcmp(slot.path, path) == 0) return &slot;
    }
    return nullptr;
}

static int V2PhysfsExistsResolved(const char* path) {
    if (!g_fastFileIo) return g_physfsExistsOrig(path);
    const int probe = V2VfsProbeFile(path, nullptr, 0);
    if (probe == 1) return 1;
    if (probe == 0 && g_fastFlagsCache && V2IsFlagsAssetPath(path)) return 0;
    return g_physfsExistsOrig(path);
}
static int64_t V2PhysfsTimeFromFileTime(const FILETIME* ft) {
    if (!ft) return -1;
    SYSTEMTIME st, local;
    if (!FileTimeToSystemTime(ft, &st)) return -1;
    TIME_ZONE_INFORMATION tz;
    const DWORD tzr = GetTimeZoneInformation(&tz);
    if (tzr == TIME_ZONE_ID_INVALID) return -1;
    if (!SystemTimeToTzSpecificLocalTime(&tz, &st, &local)) return -1;
    struct tm t = {};
    t.tm_sec = local.wSecond;
    t.tm_min = local.wMinute;
    t.tm_hour = local.wHour;
    t.tm_mday = local.wDay;
    t.tm_mon = local.wMonth - 1;
    t.tm_year = local.wYear - 1900;
    t.tm_wday = -1;
    t.tm_yday = -1;
    t.tm_isdst = -1;
    const __time64_t tt = _mktime64(&t);
    return (tt == static_cast<__time64_t>(-1)) ? -1 : static_cast<int64_t>(tt);
}

static int __cdecl V2FastPhysfsExists(const char* path) {
    if (!g_physfsExistsOrig) return 0;
    const bool cacheable = g_fastFlagsCache && V2IsFlagsAssetPath(path);
    if (!cacheable) return V2PhysfsExistsResolved(path);
    const uint64_t hash = V2HashFlagPath(path);
    AcquireSRWLockExclusive(&g_flagFsCacheLock);
    V2FlagFsCacheSlot* slot = V2FindFlagFsSlotLocked(path, hash, true);
    if (slot && slot->existsKnown) {
        const int value = slot->exists;
        ReleaseSRWLockExclusive(&g_flagFsCacheLock);
        InterlockedIncrement(&g_flagFsCacheHits);
        return value;
    }
    ReleaseSRWLockExclusive(&g_flagFsCacheLock);
    const int value = V2PhysfsExistsResolved(path);
    AcquireSRWLockExclusive(&g_flagFsCacheLock);
    slot = V2FindFlagFsSlotLocked(path, hash, true);
    if (slot && !slot->existsKnown) {
        slot->exists = value;
        slot->existsKnown = 1;
    }
    ReleaseSRWLockExclusive(&g_flagFsCacheLock);
    InterlockedIncrement(&g_flagFsCacheMisses);
    return value;
}

static int64_t __cdecl V2FastPhysfsLastModTime(const char* path) {
    if (!g_physfsLastModTimeOrig) return -1;
    if (!g_fastFlagsCache || !V2IsFlagsAssetPath(path)) {
        return g_physfsLastModTimeOrig(path);
    }
    const uint64_t hash = V2HashFlagPath(path);
    AcquireSRWLockExclusive(&g_flagFsCacheLock);
    V2FlagFsCacheSlot* slot = V2FindFlagFsSlotLocked(path, hash, true);
    if (slot && slot->mtimeKnown) {
        const int64_t value = slot->mtime;
        ReleaseSRWLockExclusive(&g_flagFsCacheLock);
        InterlockedIncrement(&g_flagFsCacheHits);
        return value;
    }
    ReleaseSRWLockExclusive(&g_flagFsCacheLock);
    int64_t value = -1;
    if (g_fastFileIo) {
        char physical[MAX_PATH * 2 + 8] = {};
        const int probe = V2VfsProbeFile(path, physical, sizeof(physical));
        if (probe == 1) {
            WIN32_FILE_ATTRIBUTE_DATA data;
            if (GetFileAttributesExA(physical, GetFileExInfoStandard, &data)) {
                value = V2PhysfsTimeFromFileTime(&data.ftLastWriteTime);
                if (value == -1) value = g_physfsLastModTimeOrig(path);
            } else {
                value = g_physfsLastModTimeOrig(path);
            }
        } else if (probe == 0) {
            value = -1;  // missing in the mod/game overlay
        } else {
            value = g_physfsLastModTimeOrig(path);
        }
    } else {
        value = g_physfsLastModTimeOrig(path);
    }
    AcquireSRWLockExclusive(&g_flagFsCacheLock);
    slot = V2FindFlagFsSlotLocked(path, hash, true);
    if (slot && !slot->mtimeKnown) {
        slot->mtime = value;
        slot->mtimeKnown = 1;
    }
    ReleaseSRWLockExclusive(&g_flagFsCacheLock);
    InterlockedIncrement(&g_flagFsCacheMisses);
    return value;
}

static bool InstallFastFlagsCache(uintptr_t imageBase) {
    const bool needExists = g_fastFlagsCache || g_fastFileIo;
    const bool needMtime = g_fastFlagsCache;
    if ((!needExists || g_physfsExistsOrig) &&
        (!needMtime || g_physfsLastModTimeOrig)) {
        return true;
    }
    static const unsigned char existsPrologue[6] = {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08};
    static const unsigned char mtimePrologue[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x14};
    if (needExists && !g_physfsExistsOrig) {
        unsigned char* trampoline = nullptr;
        if (!InstallEntryHook(imageBase, 0x721820u, existsPrologue,
                              sizeof(existsPrologue),
                              reinterpret_cast<void*>(&V2FastPhysfsExists),
                              &trampoline)) {
            return false;
        }
        g_physfsExistsOrig = reinterpret_cast<V2PhysfsExistsFn>(trampoline);
    }
    if (needMtime && !g_physfsLastModTimeOrig) {
        unsigned char* trampoline = nullptr;
        if (!InstallEntryHook(imageBase, 0x721840u, mtimePrologue,
                              sizeof(mtimePrologue),
                              reinterpret_cast<void*>(&V2FastPhysfsLastModTime),
                              &trampoline)) {
            return false;
        }
        g_physfsLastModTimeOrig = reinterpret_cast<V2PhysfsLastModTimeFn>(trampoline);
    }
    return true;
}

bool InstallFileChecksumCache(uintptr_t imageBase) {
    static const unsigned char entryPrologue[9] = {
        0x55, 0x8B, 0xEC, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00};
    if (!InstallEntryHook(imageBase, kFileChecksumEntryRva, entryPrologue,
                          sizeof(entryPrologue),
                          reinterpret_cast<void*>(&v2dll_FileChecksumEntryThunk),
                          &g_fileChecksumEntryTrampoline)) {
        return false;
    }
    g_fileChecksumEntryOrig = reinterpret_cast<V2FileChecksumEntryFn>(
        g_fileChecksumEntryTrampoline);
    return true;
}

bool InstallFastDirChecksum(uintptr_t imageBase) {
    static const unsigned char dirPrologue[5] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF};
    if (!InstallEntryHook(imageBase, kDirChecksumRva, dirPrologue,
                          sizeof(dirPrologue),
                          reinterpret_cast<void*>(&v2dll_FastDirChecksum),
                          &g_dirChecksumTrampoline)) {
        return false;
    }
    g_dirChecksumOrig = reinterpret_cast<V2DirChecksumFn>(g_dirChecksumTrampoline);
    return true;
}

bool InstallFastFileChecksum(uintptr_t imageBase) {
    static const unsigned char checksumPrologue[8] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x53, 0x56};
    V2PhysfsEofFn eof = reinterpret_cast<V2PhysfsEofFn>(imageBase + kPhysfsEofRva);
    V2PhysfsReadFn read = reinterpret_cast<V2PhysfsReadFn>(imageBase + kPhysfsReadRva);
    g_v2dllPhysfsEof = eof;
    g_v2dllPhysfsRead = read;
    if (!InstallEntryHook(imageBase, kFileChecksumRva, checksumPrologue,
                          sizeof(checksumPrologue),
                          reinterpret_cast<void*>(&v2dll_FastFileChecksumThunk),
                          &g_fileChecksumTrampoline)) {
        g_v2dllPhysfsEof = nullptr;
        g_v2dllPhysfsRead = nullptr;
        return false;
    }
    return true;
}

// --- In-game Tab-panel kick -------------------------------------------------
// The Tab player rows are rebuilt by FUN_0064F850. Each row window is built
// from `player_entry` (few players) or `short_player_entry` (many players) and
// both templates declare a `v2dll_kick` button in menubar.gui. After the native
// builder runs, walk the rows (gameObj+0x1618) and the session player list
// (DAT_012588e8+0x18) in parallel, exactly like FUN_0064F850, and register one
// delegate per row. The delegate's `self` points at a static RowKickTarget, so
// the click handler knows which player that button belongs to.
//
// Clicking a row button on the host removes the player from the session (the
// same session vtable +0x40 call the vanilla lobby kick uses) and sends
// CStartAICommand (event 0x18D, vtable 0x00E121DC) with the player's tag and
// country index so the country is handed to the AI. The kicked client receives
// the disconnect and returns to the frontend. Buttons are shown only on the
// host and never on the host's own row.

// Copy a player's legacy engine string (buffer[16], size at +0x10, capacity at
// +0x14) into a NUL-terminated buffer. The engine stores the text inline while
// size <= 15 and switches to a heap pointer afterwards.
void CopyPlayerNameForKick(const void* player, char* out, size_t outSize,
                           uint32_t* outLength) {
    if (outLength) *outLength = 0;
    if (!player || !out || outSize == 0) return;
    out[0] = '\0';
    if (!RehostReadableBytes(
            static_cast<const char*>(player) + kPlayerNameSizeOffset,
            sizeof(uint32_t))) {
        return;
    }
    __try {
        const uint32_t size = *reinterpret_cast<const uint32_t*>(
            static_cast<const char*>(player) + kPlayerNameSizeOffset);
        if (size == 0 || size > 0x1000) return;
        const char* text = size > 15
            ? *reinterpret_cast<const char* const*>(player)
            : static_cast<const char*>(player);
        if (!text) return;
        size_t length = size;
        if (length >= outSize) length = outSize - 1;
        if (!RehostReadableBytes(text, length)) return;
        memcpy(out, text, length);
        out[length] = '\0';
        if (outLength) *outLength = static_cast<uint32_t>(length);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = '\0';
        if (outLength) *outLength = 0;
    }
}

// DAT_012588e8+0xB24 is the active idler (CInGameIdler). Its vtable +0x44
// returns the object that holds the local player id at +0x6C (the same lookup
// FUN_0068B610 performs). Returns -1 when it cannot be resolved.
int32_t LocalPlayerId() {
    if (!g_gameImageBase) return -1;
    void* playerList = *reinterpret_cast<void**>(g_gameImageBase + kPlayerListGlobalRva);
    if (!playerList) return -1;
    void* localObject = *reinterpret_cast<void**>(
        static_cast<char*>(playerList) + kAppIdlerOffset);
    if (localObject) {
        void** vtable = *reinterpret_cast<void***>(localObject);
        if (vtable) {
            const GetNetworkObjectFn getLocal = reinterpret_cast<GetNetworkObjectFn>(
                vtable[0x44 / sizeof(void*)]);
            if (getLocal) {
                void* object = getLocal(localObject);
                if (object) {
                    return *reinterpret_cast<int32_t*>(
                        static_cast<char*>(object) + kLocalPlayerObjectOffset);
                }
            }
        }
    }
    // Fallback: FUN_0068B610 returns the local player node (or list+0x28 when
    // the local player is not in the list).
    using GetLocalPlayerFn = void* (__cdecl*)(void* list);
    const GetLocalPlayerFn getLocalPlayer = reinterpret_cast<GetLocalPlayerFn>(
        g_gameImageBase + kGetLocalPlayerRva);
    if (!getLocalPlayer) return -1;
    void* node = getLocalPlayer(playerList);
    if (!node || node == static_cast<char*>(playerList) + 0x28) return -1;
    return *reinterpret_cast<int32_t*>(static_cast<char*>(node) + kPlayerIdOffset);
}

// Resolve the live network session. The engine never uses the app object's own
// vtable for this: it goes through the active idler
//   DAT_012588e8 + 0xB24 -> vtable + 0x44 -> network object -> +0x38 = session
// (see FUN_0064F850 at 0x64FD04 and the native kick FUN_007746F0 at 0x77471D,
// which does the same through `[context+4]`). Using the chat/UI object vtable
// slot 0x44 returns an unrelated object, so the kick silently did nothing.
void* KickNetworkObject() {
    if (!g_gameImageBase) return nullptr;
    void* app = *reinterpret_cast<void**>(g_gameImageBase + kPlayerListGlobalRva);
    if (!app || !RehostReadableBytes(app, kAppIdlerOffset + 4)) return nullptr;
    void* holder = *reinterpret_cast<void**>(
        static_cast<char*>(app) + kAppIdlerOffset);
    if (!holder) return nullptr;
    void** vtable = *reinterpret_cast<void***>(holder);
    if (!vtable || !LooksLikeGamePointer(vtable)) return nullptr;
    const GetNetworkObjectFn getNetworkObject = reinterpret_cast<GetNetworkObjectFn>(
        vtable[0x44 / sizeof(void*)]);
    if (!getNetworkObject ||
        !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getNetworkObject))) {
        return nullptr;
    }
    void* networkObject = nullptr;
    __try {
        networkObject = getNetworkObject(holder);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    return networkObject;
}

void* KickNetworkSessionFrom(void* networkObject) {
    if (!networkObject ||
        !RehostReadableBytes(networkObject, kNetworkSessionOffset + 4)) {
        return nullptr;
    }
    void* session = *reinterpret_cast<void**>(
        static_cast<char*>(networkObject) + kNetworkSessionOffset);
    if (!session || !RehostReadableBytes(session, 4)) return nullptr;
    return session;
}

// FUN_009B1100 is the "queue this player's connection for closing" half of the
// vanilla kick (FUN_007746F0 calls it at 0x77472E, right before the session
// removal). It maps the player id to a connection id through
// `session->vtable[0x44]` and appends the connection to the network object's
// closing list at +0xE8. Without it the player is dropped from the session list
// but the socket is never torn down, so the client keeps playing. The function
// takes the network object in ESI and the player id in EDX, so a naked thunk
// sets those registers.
extern "C" __declspec(naked) void v2dll_MarkKickPlayerThunk() {
    __asm {
        push esi
        push edi
        mov esi, [esp + 12]   // network object
        mov edx, [esp + 16]   // player id
        mov eax, [g_kickMarkPlayerTarget]
        test eax, eax
        jz done
        call eax
    done:
        pop edi
        pop esi
        ret
    }
}

bool KickMarkPlayerForRemoval(void* networkObject, uint32_t playerId) {
    if (!networkObject || !g_gameImageBase) return false;
    if (!RehostReadableBytes(networkObject,
                             kNetworkClosingListOffset + 3 * sizeof(void*))) {
        return false;
    }
    if (!g_kickMarkPlayerTarget) {
        g_kickMarkPlayerTarget = g_gameImageBase + kNetworkMarkPlayerRva;
    }
    if (!LooksLikeCodeAddress(g_kickMarkPlayerTarget)) return false;
    typedef void (__cdecl* MarkPlayerFn)(void*, uint32_t);
    const MarkPlayerFn mark = reinterpret_cast<MarkPlayerFn>(
        &v2dll_MarkKickPlayerThunk);
    __try {
        mark(networkObject, playerId);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

// session->vtable[0x44] maps a player id to the connection id the network layer
// uses, and returns -1 when the id is unknown (see FUN_009B1100). Logging it
// tells apart "the session never had that player" from "the removal is
// ignored by the network layer".
int SessionConnectionIdForPlayer(void* session, uint32_t playerId) {
    if (!session || !RehostReadableBytes(session, 4)) return -1;
    void** vtable = *reinterpret_cast<void***>(session);
    if (!vtable || !LooksLikeGamePointer(vtable)) return -1;
    typedef int32_t (__thiscall* ConnectionIdFn)(void*, uint32_t);
    const ConnectionIdFn lookup = reinterpret_cast<ConnectionIdFn>(
        vtable[kSessionConnectionIdSlot / sizeof(void*)]);
    if (!lookup || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(lookup))) {
        return -1;
    }
    int32_t id = -1;
    __try {
        id = lookup(session, playerId);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        id = -1;
    }
    return id;
}

// Walks the live session player list looking for a player id. Used right after
// the removal to check whether the session really dropped the player.
bool PlayerIdStillInSession(uint32_t playerId) {
    if (!g_gameImageBase) return false;
    void* playerList = *reinterpret_cast<void**>(g_gameImageBase + kPlayerListGlobalRva);
    if (!playerList || !RehostReadableBytes(playerList, kPlayerListOffset + 4)) {
        return false;
    }
    void* node = *reinterpret_cast<void**>(
        static_cast<char*>(playerList) + kPlayerListOffset);
    uint32_t guard = 0;
    while (node && guard++ < 256) {
        if (!RehostReadableBytes(node, kPlayerNextOffset + 4)) return false;
        if (*reinterpret_cast<uint32_t*>(static_cast<char*>(node) + kPlayerIdOffset) ==
            playerId) {
            return true;
        }
        node = *reinterpret_cast<void**>(static_cast<char*>(node) + kPlayerNextOffset);
    }
    return false;
}

// The idler is the object at app+0xB24; it owns the player-lost dialog at
// +0xB54 and its vtable +0x44 returns the live network object.
void* KickIdlerObject() {
    if (!g_gameImageBase) return nullptr;
    void* app = *reinterpret_cast<void**>(g_gameImageBase + kPlayerListGlobalRva);
    if (!app || !RehostReadableBytes(app, kAppIdlerOffset + 4)) return nullptr;
    void* idler = *reinterpret_cast<void**>(
        static_cast<char*>(app) + kAppIdlerOffset);
    if (!idler || !RehostReadableBytes(idler, kPlayerLostWindowObjectOffset + 4)) {
        return nullptr;
    }
    return idler;
}

// FUN_009B0F50(networkObject, playerId): the native "player resigned /
// disconnected" handler. It appends the id to the lost queue that the
// player-lost dialog later drains.
bool KickQueueLostPlayer(void* networkObject, uint32_t playerId) {
    if (!networkObject || !g_gameImageBase) return false;
    if (!RehostReadableBytes(networkObject, kNetworkLostQueueCountOffset + 4)) {
        return false;
    }
    const uintptr_t target = g_gameImageBase + kNetworkLostPlayerRva;
    if (!LooksLikeCodeAddress(target)) return false;
    using LostPlayerFn = int32_t (__stdcall*)(void*, uint32_t);
    const LostPlayerFn mark = reinterpret_cast<LostPlayerFn>(target);
    __try {
        mark(networkObject, playerId);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

bool PlayerIdInLostQueue(void* networkObject, uint32_t playerId) {
    if (!networkObject || !g_gameImageBase) return false;
    if (!RehostReadableBytes(networkObject, kNetworkLostQueueCountOffset + 4)) {
        return false;
    }
    void* node = *reinterpret_cast<void**>(
        static_cast<char*>(networkObject) + kNetworkLostQueueOffset);
    uint32_t guard = 0;
    while (node && guard++ < 256) {
        if (!RehostReadableBytes(node, kNetworkLostNodeNextOffset + 4)) return false;
        if (*reinterpret_cast<uint32_t*>(
                static_cast<char*>(node) + kNetworkLostNodeIdOffset) == playerId) {
            return true;
        }
        node = *reinterpret_cast<void**>(
            static_cast<char*>(node) + kNetworkLostNodeNextOffset);
    }
    return false;
}

bool WindowHasLostPlayer(void* window, uint32_t playerId) {
    if (!window) return false;
    if (!RehostReadableBytes(window, kPlayerLostAiListOffset + 4)) return false;
    void* node = *reinterpret_cast<void**>(
        static_cast<char*>(window) + kPlayerLostListOffset);
    uint32_t guard = 0;
    while (node && guard++ < 256) {
        if (!RehostReadableBytes(node, kPlayerLostNodeNextOffset + 4)) return false;
        if (*reinterpret_cast<uint32_t*>(
                static_cast<char*>(node) + kPlayerLostNodeIdOffset) == playerId) {
            return true;
        }
        node = *reinterpret_cast<void**>(
            static_cast<char*>(node) + kPlayerLostNodeNextOffset);
    }
    return false;
}

// Hide a dialog left over from a previous kick. The native show/hide entry
// points are plain function pointers at control+0x34 / +0x38 (see mode 5 in
// FUN_006491D0), reached through window+0x08 -> +0x18.
void HidePlayerLostWindow(void* window) {
    if (!window || !RehostReadableBytes(window, kPlayerLostWindowControlOffset + 4)) {
        return;
    }
    void* control = *reinterpret_cast<void**>(
        static_cast<char*>(window) + kPlayerLostWindowControlOffset);
    if (!control || !RehostReadableBytes(control, 0x1C)) return;
    void* inner = *reinterpret_cast<void**>(static_cast<char*>(control) + 0x18);
    if (!inner || !RehostReadableBytes(inner, 0x3C)) return;
    void* hide = *reinterpret_cast<void**>(static_cast<char*>(inner) + 0x38);
    if (!hide || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(hide))) return;
    using HideFn = void (__fastcall*)(void*);
    __try {
        reinterpret_cast<HideFn>(hide)(inner);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Build a fresh player-lost dialog through the native slot 0x108 (which also
// runs the Rehost hook when auto_rehost is on). A previous dialog is hidden
// first: the native builder always allocates a new object, so reusing it would
// keep the names of earlier kicks in the list.
void* RebuildPlayerLostWindow(void* idler) {
    if (!idler || !g_gameImageBase) return nullptr;
    void** vtable = *reinterpret_cast<void***>(idler);
    if (!vtable || !LooksLikeGamePointer(vtable)) return nullptr;
    const uintptr_t buildTarget =
        reinterpret_cast<uintptr_t>(vtable[kPlayerLostWindowVtableSlot / sizeof(void*)]);
    if (!LooksLikeCodeAddress(buildTarget)) return nullptr;
    void* previous = *reinterpret_cast<void**>(
        static_cast<char*>(idler) + kPlayerLostWindowObjectOffset);
    if (previous) HidePlayerLostWindow(previous);
    using BuildFn = void (__fastcall*)(void*);
    __try {
        reinterpret_cast<BuildFn>(buildTarget)(idler);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    void* window = *reinterpret_cast<void**>(
        static_cast<char*>(idler) + kPlayerLostWindowObjectOffset);
    if (!window || !RehostReadableBytes(window, kPlayerLostAiListOffset + 4)) {
        return nullptr;
    }
    return window;
}

// Defined below: redirects the dialog's CONT_AI button to the validated wrapper.
void InstallPlayerLostAiGuard(void* window);

// window->vtable[1](window, 5): fills the dialog from the network lost queue,
// sends the native CAddPlayer for each player, fills the {tag,country} list that
// CONT_AI consumes and shows the window.
bool KickShowPlayerLostDialog(void* idler, uint32_t playerId) {
    void* window = RebuildPlayerLostWindow(idler);
    if (!window) return false;
    if (WindowHasLostPlayer(window, playerId)) return true;
    void** vtable = *reinterpret_cast<void***>(window);
    if (!vtable || !LooksLikeGamePointer(vtable)) return false;
    const uintptr_t modeTarget = reinterpret_cast<uintptr_t>(vtable[1]);
    if (!LooksLikeCodeAddress(modeTarget)) return false;
    using ModeFn = void (__thiscall*)(void*, int);
    __try {
        reinterpret_cast<ModeFn>(modeTarget)(window, kPlayerLostMode);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    InstallPlayerLostAiGuard(window);
    return true;
}

// ---------------------------------------------------------------------------
// "Leave the country to the AI" guard
// ---------------------------------------------------------------------------
// window+0x64 is the CButtonObserverGlue of the dialog's AI button
// ({vtable, self, handler}); the handler lives at +0x6C. The native handler
// (FUN_0064A580) sends a CStartAICommand (0x18D) for every {tag,country} pair
// in window+0xA0, and every peer applies it with FUN_00687A70:
//     *(game+0xAEC)[country] = 0;
//     (*(DAT_012587e4+4))[country]->+0x208 = ai;
// Neither the per-country "human" vector nor the country object is validated,
// so a stale pair (or a dialog built before the world is ready) writes through
// garbage and takes the game down. The glue is redirected here: the pairs are
// validated first and only then is the native handler replayed, inside
// __try/__except, so a bad dialog can no longer crash the game.
constexpr uint32_t kPlayerLostAiGlueOffset = 0x64;
constexpr uint32_t kPlayerLostAiHandlerOffset = 0x6C;
constexpr uint32_t kPlayerLostAiNodeCountryOffset = 0x04;
constexpr uint32_t kPlayerLostAiNodeNextOffset = 0x0C;
constexpr uint32_t kGameCountryAiArrayOffset = 0x0AEC;
constexpr uint32_t kGameCountryAiArrayEndOffset = 0x0AF0;
constexpr uint32_t kCountryObjectsGlobalRva = 0xE587E4; // DAT_012587e4
constexpr uint32_t kCountryAiSlotOffset = 0x208;
// FUN_00687A70(game, tag, country): the function every peer runs when the
// CStartAICommand (0x18D) arrives.
constexpr uint32_t kCountryToAiRva = 0x287A70;

// Frees whatever is left of the {tag,country} list. The native handler frees it
// itself, so this only runs when the replay was skipped or faulted.
void FreePlayerLostAiList(void* window) {
    if (!window || !g_gameImageBase) return;
    if (!RehostReadableBytes(window, kPlayerLostAiListOffset + 4)) return;
    using FreeFn = void (__cdecl*)(void*);
    const FreeFn freeBlock = reinterpret_cast<FreeFn>(g_gameImageBase + kOperatorDeleteRva);
    if (!LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(freeBlock))) return;
    void* node = *reinterpret_cast<void**>(static_cast<char*>(window) +
                                           kPlayerLostAiListOffset);
    uint32_t guard = 0;
    __try {
        while (node && guard++ < 64) {
            void* next = *reinterpret_cast<void**>(static_cast<char*>(node) +
                                                   kPlayerLostAiNodeNextOffset);
            freeBlock(node);
            node = next;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    *reinterpret_cast<void**>(static_cast<char*>(window) + kPlayerLostAiListOffset) = nullptr;
    *reinterpret_cast<void**>(static_cast<char*>(window) + kPlayerLostAiListOffset + 4) = nullptr;
    *reinterpret_cast<void**>(static_cast<char*>(window) + kPlayerLostAiListOffset + 8) = nullptr;
}

// True when every {tag,country} pair in window+0xA0 can be applied safely:
// the per-country vector exists and both the country index and the country
// object it points to are in range. `badCountry` receives the first offender.
bool PlayerLostAiPairsValid(void* window, uint32_t* badCountry) {
    if (badCountry) *badCountry = 0;
    if (!window || !g_gameImageBase) return false;
    if (!RehostReadableBytes(window, kPlayerLostAiListOffset + 0x0C)) return false;
    void* game = *reinterpret_cast<void**>(g_gameImageBase + kPlayerListGlobalRva);
    if (!game || !RehostReadableBytes(game, kGameCountryAiArrayEndOffset + 4)) return false;
    void* aiArray = *reinterpret_cast<void**>(
        static_cast<char*>(game) + kGameCountryAiArrayOffset);
    void* aiArrayEnd = *reinterpret_cast<void**>(
        static_cast<char*>(game) + kGameCountryAiArrayEndOffset);
    if (!aiArray || !aiArrayEnd ||
        reinterpret_cast<uintptr_t>(aiArrayEnd) <
            reinterpret_cast<uintptr_t>(aiArray)) {
        return false;
    }
    const uintptr_t count = (reinterpret_cast<uintptr_t>(aiArrayEnd) -
                             reinterpret_cast<uintptr_t>(aiArray)) / sizeof(void*);
    void* countryObjects = *reinterpret_cast<void**>(
        g_gameImageBase + kCountryObjectsGlobalRva);
    if (!countryObjects || !RehostReadableBytes(countryObjects, 8)) return false;
    void* countryArray = *reinterpret_cast<void**>(
        static_cast<char*>(countryObjects) + 4);
    if (!countryArray) return false;

    void* node = *reinterpret_cast<void**>(static_cast<char*>(window) +
                                           kPlayerLostAiListOffset);
    uint32_t guard = 0;
    while (node && guard++ < 64) {
        if (!RehostReadableBytes(node, kPlayerLostAiNodeNextOffset + 4)) return false;
        const uint32_t country = *reinterpret_cast<uint32_t*>(
            static_cast<char*>(node) + kPlayerLostAiNodeCountryOffset);
        if (country >= count ||
            !RehostReadableBytes(static_cast<char*>(countryArray) + country * 4, 4)) {
            if (badCountry) *badCountry = country;
            return false;
        }
        void* countryObject = *reinterpret_cast<void**>(
            static_cast<char*>(countryArray) + country * 4);
        if (!countryObject || !RehostReadableBytes(countryObject,
                                                   kCountryAiSlotOffset + 4)) {
            if (badCountry) *badCountry = country;
            return false;
        }
        node = *reinterpret_cast<void**>(static_cast<char*>(node) +
                                         kPlayerLostAiNodeNextOffset);
    }
    return true;
}

void __fastcall v2dll_PlayerLostAiClicked(void* window) {
    if (!window || !g_gameImageBase) return;
    uint32_t badCountry = 0;
    const bool valid = PlayerLostAiPairsValid(window, &badCountry);
    void* game = *reinterpret_cast<void**>(g_gameImageBase + kPlayerListGlobalRva);
    void* aiArray = nullptr;
    uintptr_t countryCount = 0;
    if (game && RehostReadableBytes(game, kGameCountryAiArrayEndOffset + 4)) {
        aiArray = *reinterpret_cast<void**>(static_cast<char*>(game) +
                                           kGameCountryAiArrayOffset);
        void* aiArrayEnd = *reinterpret_cast<void**>(static_cast<char*>(game) +
                                                    kGameCountryAiArrayEndOffset);
        if (aiArray && aiArrayEnd &&
            reinterpret_cast<uintptr_t>(aiArrayEnd) >=
                reinterpret_cast<uintptr_t>(aiArray)) {
            countryCount = (reinterpret_cast<uintptr_t>(aiArrayEnd) -
                            reinterpret_cast<uintptr_t>(aiArray)) / sizeof(void*);
        }
    }
    KickLog("CONT_AI clicked: window=0x%08X game=0x%08X ai-array=0x%08X countries=%u "
            "world-ready=%u valid=%u",
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(window)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(game)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(aiArray)),
            static_cast<unsigned>(countryCount),
            static_cast<unsigned>(game && RehostReadableBytes(
                static_cast<char*>(game) + kGameWorldReadyOffset, 1)
                ? *reinterpret_cast<unsigned char*>(static_cast<char*>(game) +
                                                    kGameWorldReadyOffset)
                : 0u),
            static_cast<unsigned>(valid ? 1u : 0u));

    // Log every pair, valid or not: this is the only way to tell a stale dialog
    // apart from a bad country index in the field.
    void* node = *reinterpret_cast<void**>(static_cast<char*>(window) +
                                           kPlayerLostAiListOffset);
    uint32_t guard = 0;
    __try {
        while (node && guard++ < 64) {
            KickLog("CONT_AI pair %u: node=0x%08X tag=0x%X country=%u",
                    static_cast<unsigned>(guard - 1),
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(node)),
                    static_cast<unsigned>(*reinterpret_cast<uint32_t*>(node)),
                    static_cast<unsigned>(*reinterpret_cast<uint32_t*>(
                        static_cast<char*>(node) + kPlayerLostAiNodeCountryOffset)));
            node = *reinterpret_cast<void**>(static_cast<char*>(node) +
                                             kPlayerLostAiNodeNextOffset);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        KickLog("CONT_AI pair walk faulted");
    }

    if (!valid) {
        KickLog("CONT_AI refused: country %u cannot be handed to the AI; the dialog is "
                "closed without sending a CStartAICommand", static_cast<unsigned>(badCountry));
        FreePlayerLostAiList(window);
        HidePlayerLostWindow(window);
        return;
    }

    const uintptr_t nativeHandler = g_gameImageBase + kPlayerLostQuitRva;
    const uintptr_t applyTarget = g_gameImageBase + kCountryToAiRva;
    if (!LooksLikeCodeAddress(nativeHandler) || !LooksLikeCodeAddress(applyTarget)) {
        KickLog("CONT_AI refused: handler 0x%08X / apply 0x%08X is not code",
                static_cast<unsigned>(nativeHandler), static_cast<unsigned>(applyTarget));
        FreePlayerLostAiList(window);
        HidePlayerLostWindow(window);
        return;
    }

    // Dry run: apply the handover locally *before* sending the event, with the
    // exact function every peer will run (FUN_00687A70). If it faults, the
    // event is never sent, so no client crashes; the state is still consistent
    // because a second call for the same country is a no-op (it returns as soon
    // as an AI with that country exists).
    using CountryToAiFn = void (__thiscall*)(void*, uint32_t, uint32_t);
    const CountryToAiFn applyCountryToAi = reinterpret_cast<CountryToAiFn>(applyTarget);
    DWORD faultCode = 0;
    void* pairNode = *reinterpret_cast<void**>(static_cast<char*>(window) +
                                               kPlayerLostAiListOffset);
    uint32_t applied = 0;
    __try {
        while (pairNode && applied < 64) {
            const uint32_t tag = *reinterpret_cast<uint32_t*>(pairNode);
            const uint32_t country = *reinterpret_cast<uint32_t*>(
                static_cast<char*>(pairNode) + kPlayerLostAiNodeCountryOffset);
            KickLog("CONT_AI applying tag=0x%X country=%u", static_cast<unsigned>(tag),
                    static_cast<unsigned>(country));
            applyCountryToAi(game, tag, country);
            ++applied;
            pairNode = *reinterpret_cast<void**>(static_cast<char*>(pairNode) +
                                                 kPlayerLostAiNodeNextOffset);
        }
    } __except ((faultCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER)) {
        KickLog("CONT_AI pre-apply faulted after %u pair(s) (code 0x%08X)",
                static_cast<unsigned>(applied), static_cast<unsigned>(faultCode));
    }
    if (faultCode != 0) {
        FreePlayerLostAiList(window);
        HidePlayerLostWindow(window);
        return;
    }

    // Replay the native handler: it re-applies the (now existing) AIs and sends
    // the CStartAICommand so every client ends up with the same state.
    using AiHandlerFn = void (__fastcall*)(void*);
    faultCode = 0;
    __try {
        reinterpret_cast<AiHandlerFn>(nativeHandler)(window);
    } __except ((faultCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER)) {
        KickLog("CONT_AI native handler faulted (code 0x%08X); dialog closed",
                static_cast<unsigned>(faultCode));
    }
    if (faultCode != 0) {
        FreePlayerLostAiList(window);
        HidePlayerLostWindow(window);
        return;
    }
    KickLog("CONT_AI applied %u country pair(s) and sent the CStartAICommand",
            static_cast<unsigned>(applied));
}

// Points the dialog's AI button glue at the guarded handler. Idempotent, and
// safe on a half-built window: a missing/unreadable glue is simply skipped.
void InstallPlayerLostAiGuard(void* window) {
    if (!window || !g_gameImageBase) return;
    if (!RehostReadableBytes(window, kPlayerLostAiHandlerOffset + 4)) return;
    void** handler = reinterpret_cast<void**>(static_cast<char*>(window) +
                                             kPlayerLostAiHandlerOffset);
    if (*handler == reinterpret_cast<void*>(&v2dll_PlayerLostAiClicked)) return;
    void* previous = *handler;
    DWORD oldProtect = 0;
    if (!VirtualProtect(handler, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
        KickLog("CONT_AI guard: VirtualProtect failed (%u)", GetLastError());
        return;
    }
    *handler = reinterpret_cast<void*>(&v2dll_PlayerLostAiClicked);
    VirtualProtect(handler, sizeof(void*), oldProtect, &oldProtect);
    KickLog("CONT_AI guard installed on window 0x%08X (glue 0x%08X, was 0x%08X)",
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(window)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(
                static_cast<char*>(window) + kPlayerLostAiGlueOffset)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(previous)));
}

// Send the kick for one row: mark the player as "lost" (the same native path a
// client takes when it resigns), show the host's player-lost dialog so the
// country can be handed to the AI, then drop the connection so the kicked
// client returns to the frontend like a normal resignation.
void SendRowKickEvent(RowKickTarget* target) {
    if (!target || !target->gameObject || !g_gameImageBase) {
        KickLog("click ignored (bad target)");
        return;
    }
    const int sessionMode = *reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva);
    if (sessionMode != 1) {
        if (InterlockedIncrement(&g_rowKickClientBlockedLogged) == 1) {
            KickLog("only the host can kick from the Tab panel; button ignored");
        }
        return;
    }
    if (static_cast<int32_t>(target->playerId) == LocalPlayerId()) {
        if (InterlockedIncrement(&g_rowKickLocalSkippedLogged) == 1) {
            KickLog("refusing to kick the local player");
        }
        return;
    }
    // The row may outlive the player (it left or was kicked meanwhile): walk the
    // session list again and refresh the stored id/tag/country from the live
    // node, so a stale pointer never reaches the network or the name copy.
    void* playerList = *reinterpret_cast<void**>(g_gameImageBase + kPlayerListGlobalRva);
    if (!playerList) {
        KickLog("click ignored (no player list)");
        return;
    }
    void* node = *reinterpret_cast<void**>(
        static_cast<char*>(playerList) + kPlayerListOffset);
    while (node && node != target->player) {
        node = *reinterpret_cast<void**>(
            static_cast<char*>(node) + kPlayerNextOffset);
    }
    if (!node) {
        if (InterlockedIncrement(&g_rowKickMissingLogged) == 1) {
            KickLog("that player is no longer in the session; click ignored");
        }
        return;
    }
    target->playerId = *reinterpret_cast<uint32_t*>(
        static_cast<char*>(node) + kPlayerIdOffset);
    target->tag = *reinterpret_cast<uint32_t*>(
        static_cast<char*>(node) + kPlayerTagOffset);
    target->country = *reinterpret_cast<uint32_t*>(
        static_cast<char*>(node) + kPlayerCountryOffset);

    // Locate the network object and its session through the active idler,
    // exactly like the engine does (see KickNetworkObject).
    void* networkObject = KickNetworkObject();
    void* session = KickNetworkSessionFrom(networkObject);
    if (!networkObject) {
        KickLog("click ignored (no network object)");
        return;
    }
    if (!session) {
        KickLog("click ignored (no network session)");
        return;
    }
    void** sessionVtable = *reinterpret_cast<void***>(session);
    if (!sessionVtable || !LooksLikeGamePointer(sessionVtable)) {
        KickLog("click ignored (no session vtable)");
        return;
    }
    const SendNetworkEventFn send = reinterpret_cast<SendNetworkEventFn>(
        sessionVtable[kSessionSendSlot / sizeof(void*)]);
    if (!send || !LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(send))) {
        KickLog("click ignored (no session send slot)");
        return;
    }

    char playerName[64] = {};
    uint32_t nameLength = 0;
    CopyPlayerNameForKick(target->player, playerName, sizeof(playerName), &nameLength);
    (void)nameLength;
    KickLog("kick target '%s' (node=0x%08X id=%u tag=0x%X country=%u)",
            playerName[0] ? playerName : "?",
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(target->player)),
            static_cast<unsigned>(target->playerId),
            static_cast<unsigned>(target->tag),
            static_cast<unsigned>(target->country));

    // Step 1: queue the connection for closing. The vanilla kick does this
    // *before* the session removal (FUN_007746F0 at 0x77472E -> 0x77474C); the
    // queue is what makes the network layer actually tear the socket down. It
    // runs before the lost-queue mark so the player-id -> connection-id lookup
    // still sees an untouched connection node.
    using RemovePlayerFn = void (__thiscall*)(void* session, uint32_t playerId);
    const RemovePlayerFn removePlayer = reinterpret_cast<RemovePlayerFn>(
        sessionVtable[kSessionRemovePlayerSlot / sizeof(void*)]);
    KickLog("network object=0x%08X vtable=0x%08X; session=0x%08X vtable=0x%08X; "
            "send=0x%08X remove=0x%08X connection-id=0x%08X",
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(networkObject)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(
                *reinterpret_cast<void**>(networkObject))),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(session)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(sessionVtable)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(send)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(removePlayer)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(
                sessionVtable[kSessionConnectionIdSlot / sizeof(void*)])));
    const bool canRemove =
        removePlayer && LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(removePlayer));
    const bool marked = canRemove && KickMarkPlayerForRemoval(networkObject, target->playerId);
    const int connectionId = SessionConnectionIdForPlayer(session, target->playerId);
    KickLog("removing player id %u (tag 0x%X, country %u, "
            "connection queued=%u, connection id=%d, net=0x%08X session=0x%08X "
            "slot=0x%08X)",
            static_cast<unsigned>(target->playerId),
            static_cast<unsigned>(target->tag),
            static_cast<unsigned>(target->country),
            static_cast<unsigned>(marked ? 1u : 0u),
            connectionId,
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(networkObject)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(session)),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(removePlayer)));

    // Step 2: queue the player in the native lost list (FUN_009B0F50). This is
    // the same handler the engine runs when a client resigns or disconnects, and
    // it is what the host's player-lost dialog consumes.
    void* idler = KickIdlerObject();
    const bool queued = KickQueueLostPlayer(networkObject, target->playerId);
    const bool inQueue = PlayerIdInLostQueue(networkObject, target->playerId);
    KickLog("lost queue: queued=%u in-queue=%u idler=0x%08X",
            static_cast<unsigned>(queued ? 1u : 0u),
            static_cast<unsigned>(inQueue ? 1u : 0u),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(idler)));

    // Step 3: build and show the player-lost dialog *before* the removal, so the
    // native mode-5 handler can still resolve the player in the session list.
    // It sends the CAddPlayer that drops the player from every client's lists
    // and fills the {tag,country} list used by the native CONT_AI button.
    bool dialogShown = false;
    if (idler && inQueue) {
        dialogShown = KickShowPlayerLostDialog(idler, target->playerId);
    }
    KickLog("player-lost dialog shown=%u for '%s' (id %u, tag 0x%X, country %u)",
            static_cast<unsigned>(dialogShown ? 1u : 0u),
            playerName[0] ? playerName : "?",
            static_cast<unsigned>(target->playerId),
            static_cast<unsigned>(target->tag),
            static_cast<unsigned>(target->country));

    // Step 4: remove the player from the session. This makes the kicked client
    // return to the frontend, exactly like pressing Resign. The country is *not*
    // handed to the AI here: the host decides with the native CONT_AI button.
    if (canRemove) {
        removePlayer(session, target->playerId);
        KickLog("after removal, player id %u still listed=%u",
                static_cast<unsigned>(target->playerId),
                static_cast<unsigned>(PlayerIdStillInSession(target->playerId) ? 1u : 0u));
    } else {
        KickLog("no session remove slot; the client may stay connected");
    }
    KickLog("kick done: '%s' (id %u, tag 0x%X, country %u); lost dialog=%u, "
            "connection closed; AI left to the host (CONT_AI)",
            playerName[0] ? playerName : "?",
            static_cast<unsigned>(target->playerId),
            static_cast<unsigned>(target->tag),
            static_cast<unsigned>(target->country),
            static_cast<unsigned>(dialogShown ? 1u : 0u));
}

// GUI callback: the delegate is {vtable 0x00E0A560, self = RowKickTarget*,
// handler} and the button-click slot calls the handler with ECX = self and no
// arguments. Every native call inside the kick is guarded: a stale row must
// never take the game down.
void __fastcall v2dll_RowKickClicked(void* self, void* unusedEdx) {
    (void)unusedEdx;
    if (!self) return;
    {
        const RowKickTarget* target = static_cast<const RowKickTarget*>(self);
        const long slot = static_cast<long>(target - &g_rowKickTargets[0]);
        KickLog("row button clicked (slot=%d self=0x%08X player=0x%08X id=%u tag=0x%X "
              "country=%u)",
              (slot >= 0 && slot < static_cast<long>(kMaxRowKickTargets))
                  ? static_cast<int>(slot) : -1,
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(self)),
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(target->player)),
              static_cast<unsigned>(target->playerId),
              static_cast<unsigned>(target->tag),
              static_cast<unsigned>(target->country));
    }
    __try {
        SendRowKickEvent(static_cast<RowKickTarget*>(self));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (InterlockedIncrement(&g_rowKickClickFaultLogged) == 1) {
            KickLog("the kick click faulted; nothing was sent");
        }
    }
}

// Called after FUN_0064F850 rebuilt the player rows. Walks the rows and the
// session players in parallel and registers one `v2dll_kick` delegate per row.
// The button is shown only on the host and never on the host's own row.
void RegisterRowKickButtonsUnsafe(void* gameObject) {
    g_rowKickCount = 0;
    void* playerList = *reinterpret_cast<void**>(g_gameImageBase + kPlayerListGlobalRva);
    if (!playerList || !RehostReadableBytes(playerList, 0x40)) return;
    void* player = *reinterpret_cast<void**>(
        static_cast<char*>(playerList) + kPlayerListOffset);
    void* row = *reinterpret_cast<void**>(
        static_cast<char*>(gameObject) + kTabEntryListOffset);
    const int sessionMode = *reinterpret_cast<int*>(g_gameImageBase + kMpSessionModeRva);
    const bool isHost = sessionMode == 1;
    const int32_t localId = LocalPlayerId();
    void* localNode = nullptr;
    {
        using GetLocalPlayerFn = void* (__cdecl*)(void* list);
        const GetLocalPlayerFn getLocalPlayer = reinterpret_cast<GetLocalPlayerFn>(
            g_gameImageBase + kGetLocalPlayerRva);
        if (getLocalPlayer && LooksLikeCodeAddress(reinterpret_cast<uintptr_t>(getLocalPlayer))) {
            localNode = getLocalPlayer(playerList);
            if (localNode == static_cast<char*>(playerList) + 0x28) localNode = nullptr;
        }
    }
    if (InterlockedIncrement(&g_rowKickWalkLogged) == 1) {
        KickLog("Tab rows=0x%08X players=0x%08X list=0x%08X host=%u localId=%d",
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(row)),
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(player)),
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(playerList)),
              static_cast<unsigned>(isHost ? 1u : 0u), static_cast<int>(localId));
    }
    // The Tab list is rebuilt by the engine; keep the detailed row mapping in
    // the log for the first few rebuilds only so the file stays readable.
    const bool logMapping = InterlockedIncrement(&g_rowKickMappingLogs) <= 12;
    uint32_t index = 0;
    while (row && player && index < kMaxRowKickTargets) {
        if (!RehostReadableBytes(row, 0x10) ||
            !RehostReadableBytes(player, kPlayerCountryOffset + 4)) {
            break;
        }
        void* rowWindow = *reinterpret_cast<void**>(row);
        // The button is a guiButtonType, so it is fetched with the button
        // getter (+0x38). +0x48 only finds checkboxes; +0x34 is create-or-find
        // and faults while the row is still being built.
        uint32_t buttonSlot = 0;
        void* button = (rowWindow && RehostReadableBytes(rowWindow, 0x38))
            ? FindRowControl(rowWindow, "v2dll_kick", &buttonSlot)
            : nullptr;
        const uint32_t playerId = *reinterpret_cast<uint32_t*>(
            static_cast<char*>(player) + kPlayerIdOffset);
        const bool isLocal =
            (localNode != nullptr && player == localNode) ||
            (localId >= 0 && static_cast<int32_t>(playerId) == localId);
        if (button) {
            // Flag only: the row list is being walked inside the engine's own
            // rebuild, so the Show/Hide virtuals (which notify the parent
            // window) must not run here.
            SetControlVisibleInternal(button, isHost && !isLocal, false);
            if (isHost && !isLocal) {
                RowKickTarget& target = g_rowKickTargets[index];
                target.gameObject = gameObject;
                target.player = player;
                target.playerId = playerId;
                target.tag = *reinterpret_cast<uint32_t*>(
                    static_cast<char*>(player) + kPlayerTagOffset);
                target.country = *reinterpret_cast<uint32_t*>(
                    static_cast<char*>(player) + kPlayerCountryOffset);
                g_rowKickDelegates[index].vtable =
                    reinterpret_cast<void*>(g_gameImageBase + kGuiCallbackVtableRva);
                g_rowKickDelegates[index].self = &g_rowKickTargets[index];
                g_rowKickDelegates[index].handler =
                    reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&v2dll_RowKickClicked));
                if (!ControlHasListener(button, &g_rowKickDelegates[index])) {
                    RegisterGuiCallback(button, &g_rowKickDelegates[index]);
                }
                g_rowKickControls[index] = button;
                if (logMapping) {
                    KickLog("row slot %u -> row=0x%08X player=0x%08X id=%u tag=0x%X "
                            "country=%u button=0x%08X (getter +0x%02X)",
                            static_cast<unsigned>(index),
                            static_cast<unsigned>(reinterpret_cast<uintptr_t>(row)),
                            static_cast<unsigned>(reinterpret_cast<uintptr_t>(player)),
                            static_cast<unsigned>(playerId),
                            static_cast<unsigned>(target.tag),
                            static_cast<unsigned>(target.country),
                            static_cast<unsigned>(reinterpret_cast<uintptr_t>(button)),
                            static_cast<unsigned>(buttonSlot));
                }
                ++index;
            } else if (isLocal) {
                if (InterlockedIncrement(&g_rowKickLocalSkippedLogged) == 1) {
                    KickLog("the local player row has no kick button");
                }
            }
        } else if (logMapping) {
            // The row exists but has no kick control. Probe one control of each
            // type through its own getter, so the log tells apart "the loaded
            // menubar.gui is not ours" from "the name lookup is wrong":
            // +0x48 checkbox, +0x44 icon, +0x3c text, +0x38 button.
            auto present = [rowWindow](uint32_t slot, const char* probeName) -> unsigned {
                if (!rowWindow) return 0;
                void* control = FindNamedControl(rowWindow, slot, probeName);
                return (control && LooksLikeGuiControl(control)) ? 1u : 0u;
            };
            const uintptr_t vtableValue = rowWindow
                ? reinterpret_cast<uintptr_t>(*reinterpret_cast<void**>(rowWindow))
                : 0;
            KickLog("row 0x%08X vt=0x%08X (rva=0x%06X) has no v2dll_kick control "
                    "(player=0x%08X id=%u; shield=%u minishield=%u name=%u "
                    "name_label=%u)",
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(row)),
                    static_cast<unsigned>(vtableValue),
                    static_cast<unsigned>(vtableValue - g_gameImageBase),
                    static_cast<unsigned>(reinterpret_cast<uintptr_t>(player)),
                    static_cast<unsigned>(playerId),
                    present(0x48, "shield"), present(0x44, "minishield_strikeout"),
                    present(0x38, "name"), present(0x3c, "name_label"));
        }
        row = *reinterpret_cast<void**>(
            static_cast<char*>(row) + kTabEntryListNextOffset);
        player = *reinterpret_cast<void**>(
            static_cast<char*>(player) + kPlayerNextOffset);
    }
    if ((row || player) && logMapping) {
        KickLog("row/player lists ended unevenly (row=0x%08X player=0x%08X slots=%u)",
                static_cast<unsigned>(reinterpret_cast<uintptr_t>(row)),
                static_cast<unsigned>(reinterpret_cast<uintptr_t>(player)),
                static_cast<unsigned>(index));
    }
    g_rowKickCount = index;
    if (index > 0) {
        if (InterlockedIncrement(&g_rowKickInstalledLogged) == 1) {
            KickLog("registered %u per-row kick button(s)", index);
        }
    } else if (isHost) {
        if (InterlockedIncrement(&g_rowKickMissingLogged) == 1) {
            KickLog("no v2dll_kick control found in the Tab player rows; "
                  "add it to player_entry and short_player_entry in interface/menubar.gui");
        }
    }
}

// The walk touches engine-owned row/player/control objects that are rebuilt by
// the native builder. Any fault here must not take the game down: the next Tab
// rebuild registers the buttons again.
void RegisterRowKickButtons(void* gameObject) {
    if (!gameObject || !g_gameImageBase) return;
    __try {
        RegisterRowKickButtonsUnsafe(gameObject);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_rowKickCount = 0;
        if (InterlockedIncrement(&g_rowKickFaultLogged) == 1) {
            KickLog("walking the Tab player rows faulted; the kick buttons "
                  "are retried on the next rebuild");
        }
    }
}

void __stdcall v2dll_TabPlayerListHook(void* gameObject) {
    if (g_originalTabPlayerList) g_originalTabPlayerList(gameObject);
    RegisterRowKickButtons(gameObject);
}

bool InstallTabKick(uintptr_t imageBase) {
    if (!imageBase) return false;
    g_gameImageBase = imageBase;
    g_originalTabPlayerList =
        reinterpret_cast<TabPlayerListFn>(imageBase + kTabPlayerListRva);
    static const unsigned char firstCall[5] = {0xE8, 0xDB, 0xA3, 0xFF, 0xFF};
    static const unsigned char secondCall[5] = {0xE8, 0x1A, 0x7A, 0xFF, 0xFF};
    uintptr_t original = 0;
    const bool first = PatchCall(imageBase, kTabPlayerListCall1Rva, kTabPlayerListRva,
                                 firstCall,
                                 reinterpret_cast<uintptr_t>(&v2dll_TabPlayerListHook),
                                 &original);
    const bool second = PatchCall(imageBase, kTabPlayerListCall2Rva, kTabPlayerListRva,
                                  secondCall,
                                  reinterpret_cast<uintptr_t>(&v2dll_TabPlayerListHook),
                                  &original);
    {
        KickLog("Tab player-list hooks first=%u second=%u; the per-row "
                "v2dll_kick buttons are wired when the Tab panel is rebuilt",
                static_cast<unsigned>(first), static_cast<unsigned>(second));
    }
    return first || second;
}
}

static bool InstallDailyHotspotHooks(
    uintptr_t imageBase, const char* modFolder, void (__cdecl* logFunction)(const char*, ...)) {
    const bool profileEnabled = IsEnabled(kProfileVariable);
    const bool prefetchEnvironmentEnabled = IsEnabled(kPrefetchVariable);
    const bool livingOnlyPrefetch = IsEnabled(kLivingOnlyVariable);
    if (!imageBase || !logFunction) {
        return false;
    }

    g_log = logFunction;
    if (!LoadTextOptions(modFolder, logFunction)) {
        return false;
    }
    if (g_disableLogging) {
        g_log = nullptr;
        logFunction = &DiscardPluginLog;
    }
    const bool prefetchEnabled = prefetchEnvironmentEnabled || g_prefetchCountryRelationsFromIni;
    if (!profileEnabled && !prefetchEnabled && !g_skipEmptyDailyUpdate && !g_skipEmptyPrePass &&
        !g_cleanupArmiesOfLandlessCountries &&
        g_renderThreadCore == 0 &&
        g_aiThreadCore == 0 &&
        !g_prefetchPopResetChain &&
        !g_prefetchPopCulture &&
        !g_prefetchPopReligion &&
        !g_prefetchCountryRelationsFromIni &&
        !g_optimizeAiTargetLookup &&
        !g_keepPuppetsWhenGreatPowers &&
        !g_blockPuppetsFromGreatPowers &&
        !g_cancelWarsWithMissingCountries &&
        !g_dateTrigger &&
        !g_fireOnTime &&
        !g_guardMissingModifiers &&
        !g_kickFeatureEnabled &&
        !g_lanScan &&
        g_greatNationsCountOverride <= 8 &&
        g_eventScanIntervalDays == 2 &&
        !g_disableMap3DSceneRender &&
        !g_throttleLoadingScreen &&
        !g_fastFileChecksum &&
        !g_fastTextureCache &&
        !g_fastFlagsCache &&
        !g_fastFileIo &&
        !g_fastStartup) {
        logFunction("v2dll_country_daily_optimizer: hooks disabled by config/environment");
        return true;
    }
    if (profileEnabled &&
        (!QueryPerformanceFrequency(&g_frequency) || g_frequency.QuadPart <= 0)) {
        logFunction("Country_DailyUpdate profiler unavailable: QueryPerformanceFrequency failed");
        return false;
    }

    g_profileEnabled = profileEnabled;
    g_prefetchEnabled = prefetchEnabled;
    g_livingOnlyPrefetch = livingOnlyPrefetch;
    g_worldGlobal = imageBase + kWorldGlobalRva;
    g_countryManagerGlobal = imageBase + kCountryManagerGlobalRva;
    g_gameImageBase = imageBase;

    bool installed = false;
    if (g_keepPuppetsWhenGreatPowers) {
        if (InstallKeepPuppetsWhenGreatPowers(imageBase)) {
            installed = true;
            logFunction("Great Power satellite retention installed at VA 0x%08X; GP status is retained and the overlord relation is preserved",
                        static_cast<unsigned>(imageBase + kGreatPowerPuppetCheckRva));
            WriteSkipLogLine("--- keep_puppets_when_great_powers enabled (opt-in); retains the satellite relation during Great Power promotion ---\r\n");
        } else {
            logFunction("Great Power satellite retention rejected by guarded-byte/protection check; native behavior retained");
        }
    }
    if (g_blockPuppetsFromGreatPowers) {
        if (InstallBlockPuppetsFromGreatPowers(imageBase)) {
            installed = true;
            logFunction("Great Power puppet exclusion installed at RVAs 0x%06X/0x%06X/0x%06X; overlord offset=0x%X province-count offset=0x%X; subjects cannot become Great Powers",
                        kGreatPowerMainEligibilityRva, kGreatPowerCandidateEligibilityRva,
                        kGreatPowerVacancyEligibilityRva, kCountryOverlordOffset,
                        kCountryProvinceCountOffset);
            WriteSkipLogLine("--- block_puppets_from_great_powers enabled; subjects with an overlord cannot become Great Powers ---\r\n");
        } else {
            logFunction("Great Power puppet exclusion rejected by guarded-byte/protection check; native behavior retained");
        }
    }
    if (g_greatNationsCountOverride > 8) {
        if (InstallGreatPowerDisplayLimit(imageBase)) {
            installed = true;
            logFunction("Great Power display limit installed for GREAT_NATIONS_COUNT=%lu (diplomacy limit=%u, production limit=%u); powers above each limit stay active but are hidden in windows without controls",
                        static_cast<unsigned long>(g_greatNationsCountOverride),
                        static_cast<unsigned>(g_v2dllGreatPowerDiplomacyDisplayLimit),
                        static_cast<unsigned>(g_v2dllGreatPowerProductionDisplayLimit));
            WriteSkipLogLine("--- great_nations_count_override > 8; display limits applied (diplomacy/production windows hide powers above their control count) ---\r\n");
            if (InstallGreatPowerCountFloor(imageBase)) {
                installed = true;
                logFunction("Great Power count floor installed at RVA 0x%06X; the economic rebuild retains at least %lu Great Powers even if defines.lua is not updated",
                            kGreatPowerCountFloorRva, static_cast<unsigned long>(g_greatNationsCountOverride));
                WriteSkipLogLine("--- Great Power count floor enabled; the economic rebuild keeps at least the configured number of Great Powers ---\r\n");
            } else {
                logFunction("Great Power count floor rejected by guarded-byte/protection check; native GREAT_NATIONS_COUNT retained");
            }
        } else {
            logFunction("Great Power display limit rejected by guarded-byte/protection check; set great_nations_count_override to 8 or lower to avoid the window crash");
        }
    }
    if (g_eventScanIntervalDays == 4) {
        if (InstallFourDayEventScan(imageBase)) {
            installed = true;
            logFunction("EventManager_DailyScan interval set to 4 days; event mean-time multipliers compensated");
            WriteSkipLogLine("--- EventManager_DailyScan interval=4 days (opt-in); some non-MTTH events can be delayed and RNG order changes ---\r\n");
        } else {
            logFunction("Four-day event scan rejected before writing: guarded bytes/protection check failed; native 2-day scan retained");
        }
    }
    if (g_prefetchPopResetChain || g_prefetchPopCulture || g_prefetchPopReligion) {
        static const unsigned char popResetCallBytes[5] = {0xE8, 0x5B, 0x4F, 0x4A, 0x00};
        uintptr_t originalPopReset = 0;
        if (PatchCall(imageBase, kPopResetCallRva, kPopResetRva, popResetCallBytes,
                      reinterpret_cast<uintptr_t>(&v2dll_PopResetPrefetchThunk),
                      &originalPopReset)) {
            g_v2dllPopResetOriginalAsm = originalPopReset;
            installed = true;
            logFunction("Pop cache prefetch installed at FUN_004B9C60: reset_chain=%u culture=%u religion=%u",
                        static_cast<unsigned>(g_prefetchPopResetChain),
                        static_cast<unsigned>(g_prefetchPopCulture),
                        static_cast<unsigned>(g_prefetchPopReligion));
            WriteSkipLogLine("--- Pop cache prefetch enabled (opt-in; reset/culture/religion settings are independent) ---\r\n");
        } else {
            logFunction("Pop reset chain prefetch rejected by guarded CALL check; native pop traversal retained");
        }
    }
    if (g_optimizeAiTargetLookup) {
        if (InstallAiTargetLookupOptimization(imageBase)) {
            installed = true;
            logFunction("AI_TargetScan indexed membership lookup installed at VA 0x%08X; native candidate logic retained",
                        static_cast<unsigned>(imageBase + kAiTargetScanRva));
            WriteSkipLogLine("--- AI_TargetScan indexed membership lookup enabled (opt-in; native candidate logic retained) ---\r\n");
        } else {
            g_originalAiTargetScan = nullptr;
            logFunction("AI_TargetScan lookup optimization rejected by guarded-byte check; native AI scan retained");
        }
    }
    if (g_aiThreadCore > 0) {
        const DWORD_PTR requestedMask = static_cast<DWORD_PTR>(1) << (g_aiThreadCore - 1);
        DWORD_PTR processMask = 0, systemMask = 0;
        if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) ||
            (processMask & requestedMask) == 0) {
            g_aiAffinityMask = 0;
            logFunction("AI_FrameUpdate logical processor %lu is unavailable in the process affinity mask; native scheduling retained",
                        static_cast<unsigned long>(g_aiThreadCore));
        } else {
            g_aiAffinityMask = requestedMask;
            if (InstallAiFrameAffinityHook(imageBase)) {
                installed = true;
                logFunction("AI_FrameUpdate pinned temporarily to logical processor %lu; the game thread affinity is restored after each call",
                            static_cast<unsigned long>(g_aiThreadCore));
                WriteSkipLogLine("--- AI_FrameUpdate temporary thread affinity enabled; simulation remains on the game thread ---\r\n");
            } else {
                g_aiAffinityMask = 0;
                logFunction("AI_FrameUpdate affinity hook rejected by guarded prologue check; native scheduling retained");
            }
        }
    }
    if (g_renderThreadCore > 0) {
        const uint32_t maxLogicalProcessors = static_cast<uint32_t>(sizeof(DWORD_PTR) * 8);
        DWORD_PTR processMask = 0, systemMask = 0;
        bool affinityReady = false;
        if (g_renderThreadCore <= maxLogicalProcessors &&
            GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask)) {
            const DWORD_PTR requestedMask = static_cast<DWORD_PTR>(1) << (g_renderThreadCore - 1);
            if ((processMask & requestedMask) != 0) {
                g_renderAffinityMask = requestedMask;
                g_originalMapRender = reinterpret_cast<MapRenderFn>(imageBase + kMapRenderRva);
                static const unsigned char mapRenderBytes[5] = {0xE8, 0x24, 0x30, 0x00, 0x00};
                uintptr_t originalRender = 0;
                if (PatchCall(imageBase, kMapRenderCallRva, kMapRenderRva, mapRenderBytes,
                              reinterpret_cast<uintptr_t>(&MapRenderAffinityThunk), &originalRender)) {
                    affinityReady = true;
                    installed = true;
                    logFunction("Render_MapFrame thread affinity enabled for logical processor %lu; only the native map-render call is pinned temporarily",
                                static_cast<unsigned long>(g_renderThreadCore));
                    WriteSkipLogLine("--- Render_MapFrame temporary thread affinity enabled; simulation thread affinity is restored after rendering ---\r\n");
                } else {
                    g_originalMapRender = nullptr;
                    g_renderAffinityMask = 0;
                    logFunction("Render thread affinity hook rejected by guarded CALL check at RVA 0x%06X",
                                kMapRenderCallRva);
                }
            }
        }
        if (!affinityReady) {
            g_originalMapRender = nullptr;
            g_renderAffinityMask = 0;
            logFunction("Render thread affinity unavailable for logical processor %lu (not in process affinity mask, invalid index, or query failed); native scheduling retained",
                        static_cast<unsigned long>(g_renderThreadCore));
        }
    }

    if (g_cleanupArmiesOfLandlessCountries) {
        static const unsigned char monthlyTickBytes[5] = {0xE8, 0x0A, 0x1F, 0x00, 0x00};
        uintptr_t originalTick = 0;
        g_originalEconomyMonthlyTick = reinterpret_cast<EconomyMonthlyTickFn>(imageBase + kEconomyMonthlyTickRva);
        g_destroyArmy = reinterpret_cast<DestroyArmyFn>(imageBase + kDestroyArmyRva);
        if (PatchCall(imageBase, kDailyTickCallRva, kEconomyMonthlyTickRva, monthlyTickBytes,
                      reinterpret_cast<uintptr_t>(&EconomyMonthlyTickCleanupThunk), &originalTick)) {
            installed = true;
            logFunction("Landless-country army cleanup enabled after daily Economy_ProcessMonthlyTick; native army destructor=0x%08X; tag REB exempt (rebel armies kept)",
                        static_cast<unsigned>(imageBase + kDestroyArmyRva));
            WriteSkipLogLine("--- Landless-country army cleanup enabled (opt-in); removes armies for registered countries with no provinces, except tag REB ---\r\n");
        } else {
            g_originalEconomyMonthlyTick = nullptr;
            g_destroyArmy = nullptr;
            logFunction("Landless army cleanup hook rejected by guarded CALL check at RVA 0x%06X",
                        kDailyTickCallRva);
        }
    }
    if (g_cancelWarsWithMissingCountries) {
        static const unsigned char warTickBytes[5] = {0xE8, 0x02, 0xE7, 0xFF, 0xFF};
        uintptr_t originalWarTick = 0;
        g_originalWarTick = reinterpret_cast<WarTickFn>(imageBase + kWarTickRva);
        g_removeWarAttacker = reinterpret_cast<WarRemoveParticipantFn>(imageBase + kWarRemoveAttackerRva);
        g_removeWarDefender = reinterpret_cast<WarRemoveParticipantFn>(imageBase + kWarRemoveDefenderRva);
        if (PatchCall(imageBase, kWarTickCallRva, kWarTickRva, warTickBytes,
                      reinterpret_cast<uintptr_t>(&WarTickCancelMissingCountriesThunk), &originalWarTick)) {
            installed = true;
            logFunction("cancel_wars_with_missing_countries: active (dead war participants are removed before the daily war tick; a war left with an empty side is cancelled by the native tick)");
            WriteSkipLogLine("--- cancel_wars_with_missing_countries enabled; wars whose side only names annexed/never-existing countries are cancelled ---\r\n");
        } else {
            g_originalWarTick = nullptr;
            g_removeWarAttacker = nullptr;
            g_removeWarDefender = nullptr;
            logFunction("cancel_wars_with_missing_countries: rejected by guarded CALL check at RVA 0x%06X; native behavior retained",
                        kWarTickCallRva);
        }
    }
    if (g_dateTrigger) {
        if (InstallDateTrigger(imageBase)) {
            installed = true;
            logFunction("date trigger active at trigger factory RVA 0x%06X; date = MM/DD/YYYY is true from that day onward",
                        kTriggerFactoryRva);
            WriteSkipLogLine("--- date trigger enabled; use date = MM/DD/YYYY in potential/allow blocks ---\r\n");
        } else {
            logFunction("date trigger rejected by guarded trigger-factory check; native behavior retained");
        }
    }
    if (g_fireOnTime) {
        if (InstallEventFireOnTime(imageBase)) {
            installed = true;
            logFunction("fire_on_time active at candidate gates RVA 0x%06X/0x%06X; date/year/month events are scanned daily instead of waiting for the next month",
                        kEventCountryGateRva, kEventProvinceGateRva);
            WriteSkipLogLine("--- fire_on_time enabled; time-gated events become eligible as soon as their date/year/month condition is reached ---\r\n");
        } else {
            logFunction("fire_on_time rejected by guarded candidate-gate check; native monthly candidate rebuild retained");
        }
    }
    if (g_guardMissingModifiers) {
        if (InstallMissingModifierGuard(imageBase)) {
            installed = true;
            logFunction("guard_missing_modifiers active; unknown modifier sets show INVALID MODIFIERS, are ignored instead of crashing the tooltip, and log 'MISSING MODIFIER <name> in <effect/trigger>'");
            WriteSkipLogLine("--- guard_missing_modifiers enabled; add/remove country/province modifier effects and has_*_modifier triggers with unknown sets are shown as INVALID MODIFIERS and the missing name is logged ---\r\n");
        } else {
            logFunction("guard_missing_modifiers rejected by vtable check; native tooltips retained");
        }
    }
    if (g_kickFeatureEnabled) {
        if (InstallHostOnlyKick(imageBase)) {
            installed = true;
            logFunction("host_only_kick active at lobby-entry vtable slot RVA 0x%06X; host_only=%u "
                        "(row kick button keeps its .gui position)",
                        kLobbyEntryUpdateSlotRva, static_cast<unsigned>(g_hostOnlyKick));
            WriteSkipLogLine("--- host_only_kick settings applied; the native per-row kick button keeps its .gui position and is host-only ---\r\n");
        } else {
            logFunction("host_only_kick rejected by vtable check; native lobby entry refresh retained");
        }
        if (InstallTabKick(imageBase)) {
            installed = true;
            logFunction("host_only_kick: in-game Tab kick installed at CALL RVA 0x%06X/0x%06X; per-row v2dll_kick buttons come from player_entry/short_player_entry in menubar.gui",
                        kTabPlayerListCall1Rva, kTabPlayerListCall2Rva);
            WriteSkipLogLine("--- host_only_kick enabled for the in-game Tab panel; the host gets one Kick button per other player (above the name/flag) ---\r\n");
        } else {
            logFunction("host_only_kick: in-game Tab kick rejected by guarded CALL check at RVA 0x%06X/0x%06X",
                        kTabPlayerListCall1Rva, kTabPlayerListCall2Rva);
        }
        if (InstallNativeKickGuard(imageBase)) {
            installed = true;
            WriteSkipLogLine("--- host_only_kick click-time guard enabled; a client cannot run the native kick even if the button is reached ---\r\n");
        } else {
            logFunction("host_only_kick: native kick click-time guard rejected; visibility-only protection retained");
        }
    }
    if (g_stableChecksum) {
        g_stableChecksumActive = InstallStableLobbyChecksum(imageBase);
        if (g_stableChecksumActive) {
            installed = true;
            logFunction("stable_checksum active: map/cache/time contribution at RVA 0x%06X is zero and the lobby checksum string is fixed to AAAA at RVA 0x%06X",
                        kLobbyChecksumTimeCallRva, kLobbyChecksumStringRva);
            WriteSkipLogLine("--- stable_checksum enabled; the lobby checksum string is always AAAA and map/cache/time is ignored, so rehosts keep the same checksum ---\r\n");
        } else {
            g_stableChecksumActive = false;
            logFunction("stable_checksum rejected by guarded byte check at RVA 0x%06X/0x%06X",
                        kLobbyChecksumTimeCallRva, kLobbyChecksumStringRva);
        }
    }
    if (g_autoRehost || g_cleanStateOnMenu || g_lanScan) {
        if (InstallAutoRehost(imageBase)) {
            installed = true;
            if (g_autoRehost) {
                logFunction("auto_rehost active at player-lost vtable slot RVA 0x%06X; the player-lost dialog gets a Rehost button that saves '%s', returns everyone to the multiplayer frontend and rehosts automatically (host_lobby_wait_ms=%lu client_join_delay_ms=%lu timeout=%lu)",
                            kPlayerLostWindowSlotRva, g_rehostSavePath,
                            static_cast<unsigned long>(g_rehostHostLobbyWaitMs),
                            static_cast<unsigned long>(g_rehostClientJoinDelayMs),
                            static_cast<unsigned long>(g_rehostTimeoutMs));
                WriteSkipLogLine("--- auto_rehost enabled; the player-lost dialog shows a Rehost button that saves and rehosts automatically for host and clients ---\r\n");
            }
            if (g_cleanStateOnMenu) {
                logFunction("clean_state_on_menu active: when a game returns to a menu the plugin rebuilds the world with the engine's own reset (RVA 0x%06X) and releases the event manager (RVA 0x%06X/0x%06X), so the finished game does not stay in memory",
                            kWorldResetRva, kEventManagerDtorRva, kGameFreeRva);
                WriteSkipLogLine("--- clean_state_on_menu enabled; returning to a menu frees the world and the event manager of the finished game ---\r\n");
            }
        } else {
            logFunction("auto_rehost rejected by vtable check; native player-lost window retained");
        }
    }
    if (g_lanScan) {
        if (InstallLanScan(imageBase)) {
            installed = true;
            logFunction("lan_scan active: UDP discovery on port %u every %u ms; hosts in "
                        "the lobby beacon and clients on the multiplayer frontend list "
                        "'My game player checksum' (Radmin/Hamachi)",
                        static_cast<unsigned>(g_lanScanPort),
                        static_cast<unsigned>(g_lanScanIntervalMs));
            WriteSkipLogLine("--- lan_scan enabled; direct-play lobbies on Radmin/Hamachi are "
                             "discovered over UDP and listed as 'My game player checksum' ---\r\n");
        } else {
            logFunction("lan_scan rejected by guarded CALL/branch check; native Scan retained");
        }
    }
    if (g_disableMap3DSceneRender) {
        // Ghidra: Render_MapFrame VA 0x006592F0 calls FUN_00999BB0 at
        // 0x006596B1. It sets an orthographic projection and submits renderer
        // batches. This suppresses the whole pass; it is NOT camera/frustum
        // culling and may remove visible map layers/effects. Keep opt-in.
        static const unsigned char mapSceneBytes[5] = {0xE8, 0xFA, 0x04, 0x34, 0x00};
        uintptr_t original = 0;
        if (PatchCall(imageBase, kMapSceneCallRva, kMapSceneRva, mapSceneBytes,
                      reinterpret_cast<uintptr_t>(&v2dll_MapSceneCallThunk), &original)) {
            g_v2dllMapSceneOriginalAsm = original;
            InterlockedExchange(&g_v2dllSkipMapSceneAsm, 1);
            installed = true;
            logFunction("Map scene batch suppression installed at CALL RVA 0x%06X; this is not camera culling",
                        kMapSceneCallRva);
            WriteSkipLogLine("--- Map scene batch suppression enabled; this is not camera culling ---\r\n");
        } else {
            logFunction("Map scene batch suppression rejected by guarded CALL check at RVA 0x%06X",
                        kMapSceneCallRva);
        }
    }
    if (g_throttleLoadingScreen) {
        // CK2/EU4 3.5 loadscreen.cpp throttle: skip redraws for loading steps
        // that finish within the interval unless the background picture changes.
        static const unsigned char loadScreenPrologue[6] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8};
        if (InstallEntryHook(imageBase, kLoadScreenShowTextRva, loadScreenPrologue,
                             sizeof(loadScreenPrologue),
                             reinterpret_cast<void*>(&v2dll_LoadScreenThrottleThunk),
                             &g_loadScreenTrampoline)) {
            installed = true;
            logFunction("Loading screen redraw throttle installed at VA 0x%08X (minimum interval %lu ms; background changes always redraw)",
                        static_cast<unsigned>(imageBase + kLoadScreenShowTextRva),
                        static_cast<unsigned long>(g_loadingScreenThrottleMs));
            WriteSkipLogLine("--- Loading screen redraw throttle enabled; loading steps shorter than the interval skip the redraw unless the background changes ---\r\n");
        } else {
            logFunction("Loading screen redraw throttle rejected by guarded prologue check at VA 0x%08X; native redraws retained",
                        static_cast<unsigned>(imageBase + kLoadScreenShowTextRva));
        }
    }
    if (g_fastFileChecksum) {
        if (InstallFastFileChecksum(imageBase)) {
            installed = true;
            logFunction("Fast file checksum active at VA 0x%08X (same checksum value, SIMD-accelerated; speeds up the loading checksum phase)",
                        static_cast<unsigned>(imageBase + kFileChecksumRva));
            if (InstallFileChecksumCache(imageBase)) {
                logFunction("Cached direct file checksum active at VA 0x%08X (mod/game overlay resolution, exact cached results)",
                            static_cast<unsigned>(imageBase + kFileChecksumEntryRva));
                if (InstallFastDirChecksum(imageBase)) {
                    logFunction("Fast directory checksum walk active at VA 0x%08X (direct overlay enumeration, native enumeration as fallback)",
                                static_cast<unsigned>(imageBase + kDirChecksumRva));
                    WriteSkipLogLine("--- Fast file checksum enabled; exact same checksum value computed with SSE2 + direct Win32 reads, fast directory walk and a per-file result cache ---\r\n");
                } else {
                    logFunction("fast directory checksum rejected by guarded prologue check at VA 0x%08X; native enumeration retained",
                                static_cast<unsigned>(imageBase + kDirChecksumRva));
                    WriteSkipLogLine("--- Fast file checksum enabled; exact same checksum value computed with SSE2 + direct Win32 reads and a per-file result cache ---\r\n");
                }
            } else {
                logFunction("file checksum cache rejected by guarded prologue check at VA 0x%08X; stream checksum retained",
                            static_cast<unsigned>(imageBase + kFileChecksumEntryRva));
                WriteSkipLogLine("--- Fast file checksum enabled; exact same checksum value computed with SSE2, loading checksum phase accelerated ---\r\n");
            }
        } else {
            logFunction("fast_file_checksum rejected by guarded prologue check at VA 0x%08X; native checksum retained",
                        static_cast<unsigned>(imageBase + kFileChecksumRva));
        }
    }
    if (g_fastTextureCache) {
        if (InstallFastTextureCache()) {
            installed = true;
            logFunction("fast_texture_cache active: DDS copies of D3DX-created textures (managed pool, default size, >=256 KiB inputs) are cached in '%s' and reloaded directly; flag atlas TGAs are served from their cached DDS through path aliases",
                        g_textureCacheDir);
            WriteSkipLogLine("--- Fast texture cache enabled; D3DX-created textures are kept as DDS and reloaded directly (flag atlases via path aliases), keeping identical textures and image info ---\r\n");
        } else {
            logFunction("fast_texture_cache not installed (D3DXCreateTextureFromFileInMemoryEx hook or cache directory unavailable); native texture loading retained");
        }
    }
    if (g_fastFlagsCache || g_fastFileIo) {
        if (InstallFastFlagsCache(imageBase)) {
            installed = true;
            if (g_fastFlagsCache) {
                logFunction("fast_flags_cache active: gfx/flags/* existence and modification-time results are cached per path; present flags are probed directly in the PHYSFS overlay (user folder, mod folder, game folder) and modification times come from Win32 file attributes (same values as PHYSFS)");
                WriteSkipLogLine("--- Fast flags metadata cache enabled; gfx/flags existence and modification-time lookups are resolved directly from the user/mod/game overlay and cached per path ---\r\n");
            }
        } else {
            logFunction("fast_flags_cache/fast_file_io exists hook not installed (guarded prologue check on PHYSFS_exists failed); native lookups retained");
        }
    }
    if (g_fastFileIo) {
        const bool ioOk = InstallFastFileIo(imageBase);
        if (ioOk) {
            installed = true;
            logFunction("fast_file_io active: clean relative paths are opened/read/seeked/closed directly with Win32 handles and 64 KiB buffering in the user-then-mod-then-game overlay (same order as PHYSFS); PHYSFS_exists/getRealDir/isDirectory also probe the overlay directly; native PHYSFS remains the fallback");
            WriteSkipLogLine("--- Fast virtual file I/O enabled; PHYSFS reads and metadata probes resolve directly against the user/mod/game overlay with Win32 handles and buffered I/O, keeping PHYSFS as fallback ---\r\n");
        } else {
            logFunction("fast_file_io not installed (guarded prologue check on PHYSFS wrappers failed); native PHYSFS I/O retained");
        }
    }
    if (g_fastStartup) {
        if (InstallFastStartup(imageBase)) {
            installed = true;
            logFunction("fast_startup active: skipped the 1 s CPU speed busy-benchmark (logged value fixed at 2400 MHz) and shortened the fixed 1000 ms boot delay to 200 ms");
            WriteSkipLogLine("--- Fast startup enabled; the CPU speed benchmark busy-wait is skipped and the fixed boot-screen Sleep(1000) is 200 ms ---\r\n");
        } else {
            logFunction("fast_startup rejected by guarded checks; native startup timing retained");
        }
    }

    uintptr_t original = 0;
    if (prefetchEnabled || g_skipEmptyPrePass) {
        static const unsigned char prePassBytes[5] = {0xE8, 0x5F, 0x29, 0xE8, 0xFF};
        g_originalPrePass = reinterpret_cast<CountryPrePassFn>(imageBase + kPrePassRva);
        if (PatchCall(imageBase, kPrePassCallRva, kPrePassRva, prePassBytes,
                      reinterpret_cast<uintptr_t>(&CountryPrePassPrefetchThunk), &original)) {
            installed = true;
            logFunction("Country_PrePass hook installed at CALL RVA 0x%06X; skip_empty=%u relation_prefetch=%u; tag REB exempt",
                        kPrePassCallRva, static_cast<unsigned>(g_skipEmptyPrePass),
                        static_cast<unsigned>(prefetchEnabled));
        } else {
            g_originalPrePass = nullptr;
            logFunction("Country_PrePass hook rejected by guarded CALL check at RVA 0x%06X",
                        kPrePassCallRva);
        }

    }

    if (prefetchEnabled) {
        static const unsigned char capacityBytes[5] = {0xE8, 0x68, 0xB8, 0x09, 0x00};
        original = 0;
        g_originalMarketCapacity = reinterpret_cast<MarketCapacityFn>(imageBase + kCapacityRva);
        if (PatchCall(imageBase, kCapacityCallRva, kCapacityRva, capacityBytes,
                      reinterpret_cast<uintptr_t>(&MarketCapacityPrefetchThunk), &original)) {
            installed = true;
            logFunction("FUN_00522CF0 relation prefetch installed at CALL RVA 0x%06X",
                        kCapacityCallRva);
        } else {
            g_originalMarketCapacity = nullptr;
            logFunction("Relation prefetch skipped FUN_00522CF0: guarded CALL patch rejected");
        }

        static const unsigned char countryPairBytes[5] = {0xE8, 0x12, 0x46, 0x02, 0x00};
        original = 0;
        g_originalCountryPairUpdate = reinterpret_cast<CountryPairUpdateFn>(imageBase + kCountryPairRva);
        if (PatchCall(imageBase, kCountryPairCallRva, kCountryPairRva, countryPairBytes,
                      reinterpret_cast<uintptr_t>(&CountryPairPrefetchThunk), &original)) {
            installed = true;
            logFunction("FUN_0052FCD0 country-pair prefetch installed at CALL RVA 0x%06X",
                        kCountryPairCallRva);
        } else {
            g_originalCountryPairUpdate = nullptr;
            logFunction("Country-pair prefetch skipped FUN_0052FCD0: guarded CALL patch rejected");
        }
    }

    if (prefetchEnabled || profileEnabled || g_skipEmptyDailyUpdate) {
        static const unsigned char dailyBytes[5] = {0xE8, 0xCA, 0x32, 0xE8, 0xFF};
        uintptr_t dailyOriginal = 0;
        g_original = reinterpret_cast<CountryDailyUpdateFn>(imageBase + kFunctionRva);
        if (PatchCall(imageBase, kCallRva, kFunctionRva, dailyBytes,
                      reinterpret_cast<uintptr_t>(&CountryDailyUpdateProfileThunk), &dailyOriginal)) {
            installed = true;
            logFunction("Country_DailyUpdate hook installed at CALL RVA 0x%06X; profile=%u relation_prefetch=%u living_only_prefetch=%u skip_empty=%u; tag REB exempt; report every %u calls",
                        kCallRva, static_cast<unsigned>(profileEnabled), static_cast<unsigned>(prefetchEnabled),
                        static_cast<unsigned>(livingOnlyPrefetch),
                        static_cast<unsigned>(g_skipEmptyDailyUpdate),
                        static_cast<unsigned>(kWindowSamples));
        } else {
            g_original = nullptr;
            logFunction("Country_DailyUpdate hook skipped: guarded CALL patch rejected at RVA 0x%06X",
                        kCallRva);
        }
    }
    // A version-guard rejection leaves the native game untouched; it should
    // not make the plugin loader treat initialization itself as a failure.
    return installed || g_eventScanIntervalDays == 4 || g_prefetchPopResetChain ||
           g_prefetchPopCulture || g_prefetchPopReligion ||
           g_prefetchCountryRelationsFromIni || g_optimizeAiTargetLookup ||
           g_keepPuppetsWhenGreatPowers || g_blockPuppetsFromGreatPowers ||
           g_cancelWarsWithMissingCountries || g_aiThreadCore > 0 || g_dateTrigger ||
           g_fireOnTime || g_guardMissingModifiers || g_kickFeatureEnabled ||
           g_stableChecksum || g_autoRehost || g_cleanStateOnMenu ||
           g_throttleLoadingScreen || g_fastFileChecksum || g_fastTextureCache ||
           g_fastFlagsCache || g_fastFileIo || g_fastStartup;
}

extern "C" __declspec(dllexport) int __cdecl V2Mod_Init(const V2ModAPI* api) {
    if (!api || api->size < sizeof(V2ModAPI) || api->apiVersion != V2MOD_API_VERSION || !api->gameBase) {
        return 0;
    }
    // Remember the mod the launcher passed (-mod=mod/<name>.mod) and resolve the
    // save folder before anything logs or writes a path. The engine saves in
    // "mod/<moddir>/save games/" while a mod is active, so a hard-coded
    // "save games/r.v2" would point at a folder the game never reads.
    // Set the image base before ActiveModDirectory() reads CSettings; it is the
    // same base the rest of the installer uses.
    g_gameImageBase = api->gameBase;
    // api->modFolder is the CreatineCore submod directory, not the game mod.
    // Keep the real active mod path for the rehost save fallback.
    g_modFolderPath[0] = '\0';
    GetActiveModFolder(g_modFolderPath, sizeof(g_modFolderPath));
    ResolveRehostSavePath();
    // The game loads interface/*.gui after the submod DLLs are initialized. Make
    // the host password available in the base game and the active mod, so a mod
    // with its own temp_frontend.gui cannot hide it.
    EnsurePasswordGuiFile(api->Log);
    EnsureTempFrontendPassword(api->Log);
    const bool optimizerInitialized = InstallDailyHotspotHooks(api->gameBase, api->modFolder, api->Log);
    // Log where the Tab kick button is expected. The engine loads the mod's
    // interface/menubar.gui instead of the game one when it exists, so both are
    // reported. api->modFolder is the submod directory, not the game mod, so
    // resolve the real active mod for the diagnostic.
    char kickModFolder[MAX_PATH] = {};
    GetActiveModFolder(kickModFolder, sizeof(kickModFolder));
    LogKickGuiOverlayCheck(kickModFolder[0] ? kickModFolder : api->modFolder);

    // The lobby save list is populated once, at startup, right after this
    // plugin returns. Seed the rehost save with the newest existing save so the
    // automatic rehost lobby always has a selectable item.
    PrepareRehostSaveCopy();

    // Install the multiplayer features from The Grand Loader in this V2DLL plugin.
    // state_checksum chains the existing daily-tick call, so the optional landless-army
    // cleanup hook above remains in the chain and still runs before the state is hashed.
    cp::hooks::set_exe_base(reinterpret_cast<const void*>(api->gameBase));
    cp::set_log(g_disableLogging ? nullptr : api->Log);
    cp::set_hostjoin_log(g_disableLogging ? nullptr : &HostJoinLog);
    cp::Config multiplayer = {};
    multiplayer.state_checksum = g_mpStateChecksum;
    multiplayer.oos_notice = g_mpOosNotice;
    multiplayer.fix_rng_resync = g_mpFixRngResync;
    multiplayer.event_seed_sync = g_mpEventSeedSync;
    multiplayer.sync_world_rng = g_mpSyncWorldRng;
    multiplayer.world_rng_private_sites = g_mpWorldRngPrivateSites;
    multiplayer.oos_test_button = g_mpOosTestButton;
    // Always on: it only writes when the daily comparison finds a difference, and its per-element
    // values are what identifies the first element (and therefore the subsystem) that diverged.
    multiplayer.oos_log = true;
    cp::features::install_state_checksum(multiplayer);
    cp::features::install_sync_check(multiplayer);
    cp::features::install_oos_log(multiplayer);
    cp::features::install_oos_notice(multiplayer);
    cp::features::install_world_rng(multiplayer);
    cp::features::install_oos_test(multiplayer);
    if (api->Log && !g_disableLogging) {
        api->Log("Multiplayer patch settings: state_checksum=%u oos_notice=%u fix_rng_resync=%u event_seed_sync=%u sync_world_rng=%u oos_test_button=%u world_rng_private_sites=%s",
                 static_cast<unsigned>(multiplayer.state_checksum),
                 static_cast<unsigned>(multiplayer.oos_notice),
                 static_cast<unsigned>(multiplayer.fix_rng_resync),
                 static_cast<unsigned>(multiplayer.event_seed_sync),
                 static_cast<unsigned>(multiplayer.sync_world_rng),
                 static_cast<unsigned>(multiplayer.oos_test_button),
                 multiplayer.world_rng_private_sites.c_str());
    }

    const bool multiplayerInitialized = g_mpStateChecksum || g_mpOosNotice || g_mpFixRngResync ||
                                        g_mpEventSeedSync || g_mpSyncWorldRng || g_mpOosTestButton;

    // Puppet / vassal diplomacy. Independent of the optimizer and multiplayer
    // blocks; each [Puppets] key installs only its own guarded sites.
    const bool puppetsInitialized = InstallPuppets(api->gameBase);
    if (api->Log && !g_disableLogging) {
        api->Log("Puppet patch settings: allow_justify_puppets=%u allow_puppet_justify=%u allow_puppet_add_wargoal=%u allow_puppet_declare=%u allow_declare_puppets=%u no_puppet_war_autocancel=%u allow_peace_with_puppets=%u allow_puppet_peace=%u allow_puppet_occupations=%u allow_puppet_ai_diplomacy=%u",
                 static_cast<unsigned>(g_allowJustifyPuppets),
                 static_cast<unsigned>(g_allowPuppetJustify),
                 static_cast<unsigned>(g_allowPuppetAddWargoal),
                 static_cast<unsigned>(g_allowPuppetDeclare),
                 static_cast<unsigned>(g_allowDeclarePuppets),
                 static_cast<unsigned>(g_noPuppetWarAutocancel),
                 static_cast<unsigned>(g_allowPeaceWithPuppets),
                 static_cast<unsigned>(g_allowPuppetPeace),
                 static_cast<unsigned>(g_allowPuppetOccupations),
                 static_cast<unsigned>(g_allowPuppetAiDiplomacy));
    }
    return optimizerInitialized || multiplayerInitialized || puppetsInitialized ? 1 : 0;
}
