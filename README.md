**CreatineCore - Modding Toolkit** *(previously known as V2DLL//Unofficial Patch v3.05)* is a DLL-mod that brings more modding options and fixes to vanilla Victoria II.
CC features a lot of new tweaks and script extensions, as well as previously existing modifications, known as .exe-patches.
Along with modding tools, CC has a lot of performance and stability patches - most importantly, fixed multiplayer FPS and improved game speed. Also, it can fix some desyncs.

Even if you are not a modder and just play Victoria II - there is no downside in using CreatineCore (don't forget to configure it!)
Almost all of the patches were tested in MP.

**WE HAVE DISCORD!**
https://discord.gg/kkypeQukWF

## How to install CreatineCore
1. Put all the files from `CreatineCore_LATEST_INSTALL` folder into your game folder.
2. Go to `z_CreatineCore` folder and tweak `creatinecore_dll_settings.ini` for your liking - every patch is optional (some of them have to be ran in tandem though).

### dll_Submods
Every `*.dll` in `z_CreatineCore\dll_Submods\` is loaded at startup (alphabetical order, after all built-in patches), whichever mod is running.
If the author did not provide his submod with settings, to disable one, rename it (e.g. `x.dll.off`) or move it out of the folder. Submods that need mod files (a `.gui`, textures) still read those from the running mod.
  
# Feature overview
## Explaining each option in the .ini file
### Local Config
#### LOCAL_MOD_CONFIG
This option allows to use different configurations for different installed mods. All you need to do
is copy the .ini file to a mod folder, and launch the mod as usual.

### Military
#### 1. ALWAYS_ADD_WARGOALS 
Patch for enabling adding wargoals without having positive warscore (made by Zombie_Freak115).
#### 2. ARMY_FIX_BAD_REINFORCEMENT / NAVY_FIX_BAD_REINFORCEMENT
Patches to make navies and brigades inside armies and fleets reinforce separately, fixing slower than intended reinforcement under insufficient supplies (made by Zombie_Freak115).
#### 3. ARMY_BETTER_REINFORCE_ON_ALLIED_OWNED_LAND
Increases reinforce rate on allied owned land from 100% to 150% (for comparison, your own land is 200%, occupied is 100%) (made by balticšprott).
#### 5. NAVY_ALLOW_USE_ALLY_TRANSPORTS
Allows sending armies to allied transport navies in adjacent sea tile (made by balticšprott).
#### 6. COMBAT_ENABLE_ROLL_CHANGES
Enables patch for dice rolls in battle (made by balticšprott based on Zombie_Freak115 work).
#### 7. COMBAT_ROLL_MIN / COMBAT_ROLL_MAX
Min and Max dice rolls in battle (made by balticšprott).
#### 8. COMBAT_LOSSES_VISIBLE_TO_EVERYONE
Daily casualties in a battle are now visible to all countries, not just the ones participating in the battle (made by balticšprott).
#### 9. COMBAT_SECOND_LINE_SUPPORT_UNIT_PRIORITY
If there are units with support stat in reserve during battle, they will be prioritized to occupy vacant slots in the second row (made by balticšprott).
#### 10. BATTLE_SECOND_LINE_DAMAGE_REDIRECT
If enabled, units from second row will be able to damage enemy's second row units, 20% redirected from damage to the first row (made by balticšprott).
#### 11. ARMY_FIX_SATELLITE_COMMAND
The "Command army" button on a satellite is always available (vanilla: only while you fight a war together), and the command over the satellite's armies is kept after peace is made (made by balticšprott).
#### 12. AI_NAVAL_INVASION_ADAPTING
Controls the AI's minimum average brigade strength when selecting certain hostile objectives, including overseas objectives. Set `ai_invasion_min_men_per_brigade` in the active mod's `common/defines_ccore.txt` (default 2250). With this option enabled, a group at the configured threshold passes the strength comparison. Other target, access and transport conditions still apply. Set this option to 0 to ignore the setting and retain the original game comparison. (made by COUNTRY_ADJ)

### Economic
#### 1. TRADE_PRICE_DELTA_PERCENTUAL 
Prices shift by 0.25% of the base price instead of flat 0.01 per day.
Goods that must keep the flat step can be listed in `common/defines_ccore.txt` (made by balticšprott).
#### 2. TRADE_PRICE_DELTA_EXPONENTIAL 
Enables exponential price shifts instead of flat or percentual. INCOMPATIBLE with №1 (made by vesper).
Goods that must keep the flat step can be listed in `common/defines_ccore.txt`.
#### 3. TRADE_MAX_PRICE_20X_MULTIPLIER
Just changes the price ceiling from x5 of base price to x20 of it.  
Note: an overflow might occur that will break your game if prices of some factory inputs go beyond its max savings. I recommend increasing MAX_FACTORY_MONEY_SAVE define if you are using this (made by balticšprott).
#### 4. FACTORY_ALLOW_CONSTRUCTION_IN_COLONIAL
Allow construction of factories in colonial regions. Button called `hide_colonial_states` in `country_production.gui`
will toggle visibility of colonial states in the list. Need to allow some factories for construction
manually in options below (made by balticšprott).
#### 6. FACTORY_COLONIAL_ALLOW_LOCAL_SUPPLY
Allows construction factories with "limit_by_local_supply = yes" attribute to be constructed in colonies (hi vic uni) (made by balticšprott).
#### 7. FACTORY_ALLOW_UNCIV_CONSTRUCTION
Allows uncivilized countries to construct factories (made by balticšprott).
#### 8. FACTORY_COLONIAL_ALLOW_ALL
Allows construction of all factories in colonial regions, not just whitelisted (see №10) and ones with "limit_by_local_supply = yes" attribute (made by balticšprott).
#### 9. FACTORY_COLONIAL_EXTRA_WHITELIST=X
Type in production types separated by comma to allow constructing them in colonial regions, if you do not intend allowing all factories.  
Can work together with FACTORY_COLONIAL_ALLOW_LOCAL_SUPPLY (made by balticšprott).
#### 10. FACTORY_REFUND_SAVINGS_ON_CLOSE
Factory will transfer its savings to capitalists in region when closed. Money will be wasted if there are none (made by balticšprott).
#### 11. PATCH_FACTORY_AUTO_CLOSE_UNPROFITABLE
Unsubsidized unprofitable factories (income minus goods cost is negative, salaries are not included)
will be automatically closed after 60 days (configurable in `<mod>/common/defines_ccore.txt`) (made by balticšprott).
#### 12. FACTORY_AI_SPAM_FIX
AI countries expand an existing factory only if enough of its jobs are filled with workers.
Fixes vanilla AI expanding factories to ridiculous levels for no reason (made by balticšprott).
#### 13. FACTORY_FORCE_MIN_WAGE 
Factories will be forced to pay a minimum wage of X pounds per 10K workers (configurable in `<mod>/common/defines_ccore.txt`) (made by balticšprott).
#### 14. FACTORY_AI_FACTORY_PRIORITY_RULESWAP 
AI will manage factory priotities if economic policy has `factory_priority = no` instead of `delete_factory_if_no_input = yes` (made by balticšprott).
#### 15. POP_CARD_NEEDS_AFFECTED_BY_NEEDS_MODIFIERS_FIX
Pop goods consumption in pop card will now be affected by pop need modifiers (made by balticšprott).
#### 16. POP_BUDGET_PAYOUT_NEEDS_SCALED 
Budget payments to pops will scale with pop need modifiers (made by balticšprott).
#### 17. POP_FIX_NEEDS_MODIFIERS
Fixes pop need modifiers, they now do exactly what you expect (some of them were switched up) (made by balticšprott).
#### 18. ENABLE_MINTING
Every country gets a new daily income called "minting", calculated from a formula you write in `<mod>/common/defines_ccore.txt` inside your mod folder. 
`minting_inc` label in `country_budget.gui` will display the income (made by balticšprott).
#### 19. FACTORY_MAINTENANCE_IGNORE_THROUGHPUT
Factories buy maintenance goods (`efficiency` in production types) in the amount they really consume, without the throughput multiplier. Vanilla bought base x level x throughput every day but consumed only base x level, so the stock grew every day when throughput was above 100% (made by balticšprott).
#### 20. FACTORY_SUBSIDY_COVERS_TARIFF
Tariffs make factories spend more money and subsidy does not calculate for that ==> Factory can't work on 100% efficiency.  
This fix makes subsidies cover tariff expenses (made by balticšprott).
#### 21. FACTORY_DELETE_CLOSED
Closed factories will be deleted in X days (set in `<mod>/common/defines_ccore.txt`) if country has `delete_factory_if_no_input = yes` in `issues.txt`. 
Prevents AI from being stuck with closed factories filling their factory slots. Also allows AI to delete closed factories during war. Factories in occupied states won't get deleted.

### POPs
#### 1. MULTIPLE_PRIMARY_CULTURES
`MULTIPLE_PRIMARY_CULTURES=1` enables multiple ordered primary cultures, including repeated `primary_culture` entries in country history, diplomacy display, save/load and the extended culture checks and effects. The first displayed primary culture is the compatibility culture used by vanilla single-culture paths. Script extensions include `add_primary_culture`, `remove_primary_culture`, `primary_cultures_number = N` (at least N, usable under `NOT`) and the existing `primary_culture` condition extended to the full primary list. (made by COUNTRY_ADJ)

#### 2. MULTIPLE_ASSIMILATION
`MULTIPLE_ASSIMILATION=1` Allows assimilation into multiple cultures at once through various scenarios defined in the `common/defines_ccore.txt` when the two other POPs options above and under are also enabled. Otherwise culture selection follows vanilla rules. For the distribution and policy values, see `settings_explanation.md` and the comments generated in `common/defines_ccore.txt`. The spelling `propotional_assimilation_percentage` is intentional. Multiplayer players should use matching settings and defines. (made by COUNTRY_ADJ)

#### 3. ASSIMILATION_MERGE_FIX
`ASSIMILATION_MERGE_FIX=1` keeps the assimilating POP's type and religion. It merges with a compatible POP or creates one, distributes money and bank savings in proportion to transferred population, and calculates weighted militancy, consciousness and literacy for existing targets. Consolidation is guarded against merging different religions and exceeding the 2,000,000 POP size limit. With the fix off the native merge is used. All three default to 1. (made by COUNTRY_ADJ)
  
### UI 
#### 1. ENABLE_BUTTONS 
Adds support for a few new buttons:  
- FE_ACADEMIES_BDSM; must be located in tech menu; triggers decision "open_academy_decisions_dec"  
- FE_RPROJECTS_BDSM; must be located in tech menu; triggers decision "open_research_projects_dec"  
- FE_BUDGET_DIPLO_BDSM; must be located in budget menu; triggers decision "exchange_settings_dec"  
^ those decisions have to be available to be clicked for the country (potential and allow triggers have to be true) (made by balticšprott).
#### 2. ENABLE_DECISION_FILTER 
Hides abovementioned decisions from the regular decision menu (basically I'm decluttering dec menu by adding new buttons for some decs) (made by balticšprott).
#### 4. ENABLE_VERSION_LABEL 
Changes version label in main menu to `V2 v3.04 + CreatineCore MTK v*`. Also lists the loaded plugin DLLs (made by balticšprott).
#### 6. HIDE_UNAVAILABLE_LIMIT_BY_SUPPLY_FACTORIES 
Hides factories with "limit_by_local_supply = yes" from factory construction menu if there is no required supply in the region (made by balticšprott).
#### 7. HIDE_RAW_GOODS_FILTER
Hides filter buttons (in production tab) for goods that name starts with "raw_" (made by balticšprott).
#### 8. FILTER_SHOW_ALL_FACTORIES_IN_STATE
Production tab filters will now show all factories in a state with filtered factory (made by balticšprott).
#### 9. FACTORY_FILTER_BY_PRODUCERS_ONLY
Production tab filters will show only producing factories of selected good, not both producers and consumers (made by balticšprott).
#### 10. ENABLE_MUSIC_PLAYER
Buttons located in topbar called `button_fe_player_pause`, `button_fe_player_next` and a slider `fe_player_volume_slider`
will pause, skip and configure music volume. Check `Music Player Assets` folder for pre-made assets (made by balticšprott).
#### 11. GOODS_ICONS_AS_SEPARATE_FILES
On by default, does nothing until a good gets an `icon` key. Goods icons no longer have to live in the three big atlases (`gfx\interface\resources.dds`, `resources_big.dds`, `resources_small.dds`). Give a good in `common\goods.txt` a path to its own folder:
```
cotton = {
    cost = 4
    color = { 255 255 255 }
    icon = "gfx\\goods\\cotton"
}
```
and put the icons there: `big.dds` (the size of one frame of `resources_big.dds`), `normal.dds` (`resources.dds`) and `small.dds` (`resources_small.dds`); `.tga`, `.png` and `.bmp` work too. 
A missing size is made from the nearest present one by scaling; 
realistically this means you are allowed to only place the largest icon and other sized will be scaled down from it automatically. 
Goods without the key, or with nothing found, keep their frame from the atlas. 
The `icon` key is cut out of `goods.txt` before the game parses it, so the vanilla parser never sees it (made by balticšprott).
#### 12. ENABLE_RESTART_GAME_BUTTON
Button in "ESC" menu (`menubar.gui`) called `true_exit` will restart the game with the same modset (made by maxioten).
#### 13. FIX_BUDGET_TOTAL_INCOME_LABEL
The "Total income" row of the budget window did not include tariff income. This patch fixes it (made by balticšprott).
#### 14. PATCH_NEEDS_HONEST_UI
Fixes "100% needs fulfilled" in pops menu, when in reality it is not the case. With this patch, real needs fulfillment is displayed (made by balticšprott).
#### 15. ENABLE_VASSAL_COLORS=1 // VASSAL_COLOR_PERCENT=80
Satellite colour will be closer to its overlord colour by set percent. 100 = take overlord colour, 0 = keep original colour (made by maxioten).
#### 16. FACTORY_MAINTENANCE_DISPLAY_FIX
Trade window and factory window now show the same real consumption of maintenance goods (`efficiency` in production types): base x level x (1 + factory_maintenance), without the throughput multiplier (made by balticšprott).
#### 17. GOODS_NEED_TOTAL
Goods card (`trade_flow`) gets a third total, "Required": government and factory needs of the shown country for this good (factory need from the same statistics as the "Used" column) 
plus the needs of buildings with `goods_consumption` (budget expenses). Needs `total_need_text` / `total_need_value` in `trade_flow.gui` and the `TRADE_FLOW_TOTAL_NEED` localisation key (made by balticšprott).
#### 18. TRADE_WINDOW_REAL_POP_NEEDS
The population "Need" column of the trade window (and the "Total needed" of the goods card) shows the full demand pops within the country have, not the vanilla simplified estimate. 
This does not calculate for money pops have, thus needs still do not reflect real demand (made by balticšprott).
#### 19. PRODUCTION_STATE_RGO_ICONS
Adds present RGO icons next to state name in production tab. Requires modification of `country_production.gui` file in order to work.
Check `interface/Industry Tab Icons.gui.disabled` for instructions.
#### 20. FACTORY_LACK_ICON_DEBOUNCE_MS
Stops factory input goods from flashing red (as if there is a shortage) during a day-tick if there is no actual shortage (made by balticšprott).

### Miscellaneous
#### 1. PATCH_REMOVE_CONSCIOUSNESS_PLURALITY_GROWTH 
Removes plurality growth from average consciousness. In-game tooltip says otherwise though. So this patch removes this tooltip too (hi tgc) (made by balticšprott).
#### 2. PATCH_CIVILIZE_NULL_CHECK
Fixes a crash when a country that has factories civilizes (made by balticšprott).
#### 3. FIX_MEMORY_MISS_CRASHES
Fixes known issues with memory misses caused by .dll patching. Please report if you experience any crashes with CCore that don't happen in vanilla.
#### 4. PATCH_ALLOW_UNCIV_TECH_RESEARCH
Allows non-ai uncivs to research tech. (made by maxioten).
#### 5. MUSIC_FAIR_RANDOM
Music will be selected randomly (while following triggers written in songs.txt), unlimiting amount of music tracks in a mod (vanilla player can only play ~<10 tracks) (made by balticšprott).
#### 6. PATCH_TECH_NULL_CHECK_FIXES
Fixes miscellaneous crashes when opening tech tab (made by balticšprott).
#### 7. PATCH_SUPPLY_SOURCE_NULL_CHECK
Prevents game from crashing in miscellaneous scenarios with "limit_by_local_supply = yes" factories (made by balticšprott).
#### 8. PATCH_AI_NAVAL_BASE_LIMIT
When enabled, an AI country founds naval bases in at most `ai_naval_base_max_provinces_per_state` provinces of one state (`<mod>\common\defines_ccore.txt`, default 1, `0` = no limit). The vanilla AI builds a naval base in every port province. The player and capitalists are not limited.  
You don't need this if your mod only allows one naval base per state (made by balticšprott).
#### 9. LOAD_DLL_FROM_MOD_FOLDER
CreatineCore will load any .dll from an active mod. In case you want to add new patches for your mod independently (made by maxioten).
  
  
### Script Extensions
#### 1. ENABLE_ASSIMILATE_BLOCK 
Expands `assimilate` effect. Example:
```
any_pop = {
	limit = { culture = french }
	assimilate = { culture = north_german amount = 0.5 }
}
```
also works for religion
```
any_pop = {
    limit = {
        culture = french
        religion = catholic
    }
    assimilate = {
        religion = protestant
        amount = 0.3
    }
}
```
and both together
```
425 = {
    assimilate = {
        culture = north_german
        religion = protestant
        amount = 0.5
    }
}
```
(made by GODOG).
#### 2. BUILDING_GOODS_CONSUMPTION
Teaches the game the key `goods_consumption` in a building of `common\buildings.txt` (without the patch the vanilla parser mis-reads the block and the game crashes).
Adds daily consumption of set goods to country budget. You'll have to add a text label with name `naval_base_expense` to `country_budget.gui`.
Only buildings with `province = yes` are supported. Up to 16 goods per building (made by balticšprott).
Example:
```
railroad = {   
	type = infrastructure
	goods_cost =
	{
		steel = 400
	}
	goods_consumption = {
		cement = 0.5	# 8
		steel = 1		# 16
		glass = 1		# 4
		timber = 1		# 4		# TOTAL 32
	}
	time = 365
	visibility = yes
	onmap = yes
	max_level = 7
	province = yes
	
	infrastructure = 0.16
	movement_cost = -0.05
	
	pop_build_factory = yes
	spawn_railway_track = yes
}
```
#### 3. ENABLE_EVENT_SOUNDS
Enables playing sounds on certain events. Like the super-events. 
Read `z_CreatineCore\watch\music.txt` file for more information (made by maxioten). The same `watch\music.txt` + `sound\` pair inside a running mod folder is also read and takes priority over the one in `z_CreatineCore\`.
#### 3. POP_SALARY_ADDITIONAL_MULTIPLIER
Scriptable increases of all pop income sources after taxes are withdrawn (pops get +income% from thin air).  
Can be a constant increase or be a per-country modifier, configure in `<mod>/common\defines_ccore.txt`.  
Used to keep pops consuming goods and combat endgame economy crisis.  
Comes with `pop_income_modifier` for technologies and inventions, change `RGO_INPUT_TECH` localization to give the modifier a name.  
Can't be negative (you can't cut pop's salary, only raise it) (made by balticšprott).
#### 4. ENABLE_MOVE_POP_BLOCK
Expands the `move_pop` effect with a block form that moves only a share of a pop to another province. Example:
```
any_pop = {
	limit = { culture = french }
	move_pop = {
		where = 425
		amount = 0.7
	}
}
```
`where` is a province id, `amount` is a share from 0 to 1 (0.7 moves 70 percent, 1 moves the whole pop like the vanilla `move_pop = 425`). The moved part carries its share of money, bank, militancy and consciousness, jobs the remaining part loses are re-hired by the same employers.
The moved pop is never merged into a pop of another type, culture or religion in the destination (vanilla merges them). 
The effect tooltip uses the localisation key `MOVE_POP_AMOUNT_EFFECT`, you should add it to your mod's localization.
Vanilla effects (`move_pop = provid`) work the same way, nothing is broken by this patch.
Localization example: `MOVE_POP_AMOUNT_EFFECT;Move §Y$AMOUNT$§! of Pops to §Y$WHERE$§W.\n;X` (made by COUNTRY_ADJ).
#### 5. POP_BUILD_INFRASTRUCTURE_RULE
Adds a new reform rule `pop_build_infrastructure` (usable in `rules = { }` of `issues.txt`).
`pop_build_factory` now controls only capitalists building factories; `pop_build_infrastructure` controls capitalists building everything else (railways and other province buildings).
Without the new rule in your issues, capitalists will not build railways/infrastructure, so add `pop_build_infrastructure = yes/no` to your economic policies/reforms before enabling (made by balticšprott).
#### 6. ENABLE_IF_ELSE_OPERATORS
Adds `if`, `else_if`, and `else` block operators for use in event and decision effects, replacing the well-known 'If emulation' method using `random_owner = { limit = { owner = condition } owner = { effect } }`.

Now it works as:
```
if = {
    limit = { # condition }
    # Commands to execute if the conditions match
}
else_if = {
    limit = { # Other condition if previous didn't match }
    # Commands to execute if the conditions match
}
else = {
    limit = { # Additional conditions if all of the previous didn't match }
    # Commands to execute
}
```
(made by COUNTRY_ADJ)
#### 7. FIX_TECH_FACTORY_MAINTENANCE
Adds support for `factory_maintenance = x` in technologies and inventions. Vanilla only supported it in modifiers and reforms (made by balticšprott).
#### 8. ENABLE_EXTENDED_UNIT_RECRUITMENT_RULES
Adds optional recruitment restrictions to land unit definitions in `common/units`. (made by COUNTRY_ADJ)
- `primary_culture_only = yes` — recruit only from POPs of the country's primary culture.
- `accepted_culture_only = yes` — recruit only from POPs of accepted cultures other than the primary culture.
- `non_accepted_only = yes` — recruit only from POPs whose culture is neither primary nor accepted.
- `colonial_only = yes` - unit only recruitable from colonial regions
- `non_colonial_only = yes` - unit only recruitable from non-colonial regions

These custom rules do not change the vanilla `primary_culture = yes` behavior, 
which allows both primary and accepted cultures.  

Localization keys: `PRIMARY_CULTURE_ONLY_RECRUITMENT`, `ACCEPTED_CULTURE_ONLY_RECRUITMENT`, `COLONIAL_ONLY_RECRUITMENT`, `NON_COLONIAL_ONLY_RECRUITMENT` (already added to `creatinecore.csv`).(made by COUNTRY_ADJ)
#### 9. FIX_PROVINCE_FLAGS
With this patch, `has_province_flag = x`, `set_province_flag = x` and `clr_province_flag = x` work, similarly to other paradox games (made by balticšprott).
  
#### 10. NEW_COUNTRY_SCOPE_CONDITIONS
Adds the country-scope triggers `country_religion = <religion>` and `unit_enabled = <unit_type>` for event triggers and decision `potential` / `allow` blocks.

`country_religion` checks the country's state religion. `unit_enabled` checks whether the country has activated the named unit. It reflects whether the country can build that unit in principle: a shortage of eligible POPs or a brigade-limit restriction does not make the trigger false.

`NEW_COUNTRY_SCOPE_CONDITIONS=1` enables both triggers. Tooltip localization uses `CC_COUNTRY_RELIGION_IS`, `CC_COUNTRY_RELIGION_IS_NOT`, `UNIT_ENABLED_IS`, and `UNIT_ENABLED_NOT` (made by COUNTRY_ADJ).
#### 11. NEW_POP_MODIFIERS
Adds twelve POP militancy and consciousness effects, enabled together with `NEW_POP_MODIFIERS = 1` in `creatinecore_dll_settings.ini`.

Province modifier effects apply only inside the province and only to the matching POP cultures:
- `prov_non_accepted_mil_modifier` / `prov_non_accepted_con_modifier` — non-accepted cultures.
- `prov_primary_mil_modifier` / `prov_primary_con_modifier` — the country's primary culture.
- `prov_accepted_mil_modifier` / `prov_accepted_con_modifier` — accepted cultures.

Country modifier effects apply across the country, filtered to the relevant POP group:
- `primary_pop_militancy_modifier` / `primary_pop_consciousness_modifier` — primary culture.
- `accepted_pop_militancy_modifier` / `accepted_pop_consciousness_modifier` — accepted cultures.
- `colonial_pop_militancy_modifier` / `colonial_pop_consciousness_modifier` — POPs in colonial provinces.

The country effects are also supported in technology and invention effects (made by COUNTRY_ADJ).

#### 12. CHANGE_COLOR_CONSOLE
Adds the in-game console command `change_color TAG R G B` (RGB values 0–255). The chosen country color is stored in the save and remains in effect until gameplay changes the country color through its native rules. Set `CHANGE_COLOR_CONSOLE=1` in `creatinecore_settings.ini` to enable; set it to `0` to unregister the command. (made by COUNTRY_ADJ)

#### 13. ACTIVATE_DEACTIVATE_UNIT
Adds the country effects `activate_unit = <unit_type>` and `deactivate_unit = <unit_type>` for events and decisions. The same effects are supported in technology and invention effects. Use the unit type identifier from `common/units`.

The console commands `activate_unit <unit_type>` and `deactivate_unit <unit_type>` activate or deactivate that unit for the current country.

Set `ACTIVATE_DEACTIVATE_UNIT=1` in `creatinecore_settings.ini` to enable the custom unit effects, unit technology/invention fixes, and unit console commands. The separate `ACTIVATE_INVENTION` setting controls `activate_invention`. With `0`, the game's vanilla `activate_unit` in technologies and inventions still works; custom `deactivate_unit` support and both console commands are disabled. `unit_enabled` is controlled independently by `NEW_COUNTRY_SCOPE_CONDITIONS`.

Effect and tooltip localization keys include `ACTIVATE_UNIT_EFFECT`, `DEACTIVATE_UNIT_EFFECT`, and `UNIT_WILL_BE_DEACTIVATED_BY_SOURCE` (included in `creatinecore.csv`) (made by COUNTRY_ADJ).
#### 14. CREATE_SUBSTATE
Adds the country effect `create_substate = TAG`. The target country becomes an autonomous substate of the country executing the effect. Use it in event and decision effects.
The console command `create_substate TAG1 TAG2` creates the same relation directly: `TAG1` is the overlord, and `TAG2` becomes its substate. (made by COUNTRY_ADJ).

#### 15. JOIN_WAR_EFFECT
Adds the country-scope effect `join_war` for joining ongoing wars. Use `side` to select a country or countries already fighting on the side the entrant should join, and `against` to select country or countries on the opposing side. Either selector may be used alone, or both may be combined to target a specific side in a specific war. Each selector accepts country trigger conditions.

```txt
PRU = {
    join_war = {
        side = { tag = ENG }
        against = { tag = RUS }
        leader = no
    }
}
```

With only `against = { tag = RUS }`, Prussia joins the opposing side in each ongoing war where Russia is a participant. `leader = yes` requests the entrant to become war leader; omitted or `no` leaves the existing leader in place. Tooltip lines use `JOIN_WAR_SIDE_LINE` and `JOIN_WAR_AGAINST_LINE` from `creatinecore.csv`.

Set `JOIN_WAR_EFFECT=1` in `creatinecore_settings.ini` to register the effect (default: `1`). Set it to `0` to disable `join_war`. The setting is read at game startup.(made by COUNTRY_ADJ)

#### 16. ACTIVATE_INVENTION
Adds the country-scope effects `activate_invention = <invention_id>` and `deactivate_invention = <invention_id>` for events and decisions. The first unlocks the specified invention for the country executing the effect; the second removes it and reverses its invention effects. Use the identifier defined in an `inventions/` script file.

```txt
activate_invention = quantum_theory
deactivate_invention = quantum_theory
```

Set `ACTIVATE_INVENTION=1` in `creatinecore_settings.ini` to enable both effects (default: `1`); set it to `0` to disable them. This setting is independent of `ACTIVATE_DEACTIVATE_UNIT` and is read at game startup. The tooltips use `ACTIVATE_INVENTION_EFFECT` and `DEACTIVATE_INVENTION_EFFECT` with the `$NAME$` token (included in `creatinecore.csv`). After deactivation, an invention whose `limit` is met returns to the normal discovery checks and can be unlocked again through its usual chance. (made by COUNTRY_ADJ)

### Stability and Performance
#### 1. PATCH_COMPRESS_FLAG_CACHE
Compresses flag cache to reduce RAM usage (made by wyrm).
#### 2. PATCH_PREFETCH_POPS, PATCH_CULL_DECISION_CHECKS, PATCH_CULL_CB_CHECKS, PATCH_PREFETCH_RELATIONS, PATCH_PREFETCH_AI_RELATIONS, PATCH_FAST_AI_QUEUE, PATCH_PARALLEL_DECISIONS, PATCH_PARALLEL_EVENTS
Some of the performance patches made by wyrm. Should improve game speed, especially on heavy mods.
#### ccore_performance_patch.dll
Our own performance patch is now treated as a submod; go to `z_CreatineCore/dll_Submods/ccore_performance_patch.ini` for configuration
  
### Diagnostics 
#### 1. ENABLE_LOG 
Just the log used for debugging the .dll. By default it only gets patch install lines, errors and a few one-time status lines.
#### 1a. DEBUG_LOG 
Off by default. Turns on the verbose development diagnostics (per-frame / per-event records, probes, dumps: `Present` frame statistics, `IdleSpike`, ally-embark and army-selection traces, goods-filter probes, goods consumption market numbers, ...). With it on the log grows by tens of megabytes; turn it on only to investigate a problem.
#### 2. PATCH_FACTORY_DUMP_SCAN
I used this to debug overflow related to Economic №3 (didn't help much).
#### 3. ENABLE_OOS_LOG
Logs used for debugging multiplayer out-of-syncs (made by av213238).
#### 4. ENABLE_CRASH_LOG
Crash log :) (made by av213238).
#### 5. ENABLE_CRASH_DUMP
Creates Windows memory dump on game crash (made by av213238).
#### 6. PATCH_STATE_SAVINGS_CAP / STATE_SAVINGS_CAP_POUNDS 
Caps state savings to fix repeating desyncs in MP (made by balticšprott).
#### 7. MP_HOST_HUMAN_SYNC=1
Should prevent one certain miscellanous desync issue. Not confirmed.
  
Russian Victoria 2 community: https://discord.gg/f3dpWFt2bR  
Also check this out for other reverse engineering findings: https://github.com/maxioten/Victoria2-Reverse-Engineering/tree/main  
