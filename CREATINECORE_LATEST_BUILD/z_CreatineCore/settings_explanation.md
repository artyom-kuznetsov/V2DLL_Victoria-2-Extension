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
Controls the AI's minimum average brigade strength when selecting certain hostile objectives, including overseas objectives. Set `ai_invasion_min_men_per_brigade` in the active mod's `common/defines_ccore.txt` (default 2250). With this option enabled, a group at the configured threshold passes the strength comparison. Other target, access and transport conditions still apply. Set this option to 0 to ignore the setting and retain the original game comparison.

#### 13. cleanup_armies_of_landless_countries
Lives in `v2dll_country_daily_optimizer.ini` (see Stability and Performance). After the daily economy tick, destroys the armies of all registered countries that have no provinces (using the game's native army destructor). Meant to remove "ghost armies" left after annexation. It can also delete legitimate forces of landless countries. Off by default.
  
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

Localization keys: `PRIMARY_CULTURE_ONLY_RECRUITMENT`, `ACCEPTED_CULTURE_ONLY_RECRUITMENT`, `COLONIAL_ONLY_RECRUITMENT`, `NON_COLONIAL_ONLY_RECRUITMENT` (already added to `creatinecore.csv`) (made by COUNTRY_ADJ).
#### 9. FIX_PROVINCE_FLAGS
With this patch, `has_province_flag = x`, `set_province_flag = x` and `clr_province_flag = x` work, similarly to other paradox games (made by balticšprott).
  
#### 10. NEW_COUNTRY_SCOPE_CONDITIONS
Adds the country-scope triggers `country_religion = <religion>` and `unit_enabled = <unit_type>` for event triggers and decision `potential` / `allow` blocks.

`country_religion` checks the country's state religion. `unit_enabled` checks whether the country has activated the named unit. It reflects whether the country can build that unit in principle: a shortage of eligible POPs or a brigade-limit restriction does not make the trigger false.

`NEW_COUNTRY_SCOPE_CONDITIONS=1` enables both triggers. Tooltip localization uses `CC_COUNTRY_RELIGION_IS`, `CC_COUNTRY_RELIGION_IS_NOT`, `UNIT_ENABLED_IS`, and `UNIT_ENABLED_NOT` (made by COUNTRY_ADJ).
#### 11. NEW_POP_MODIFIERS
Adds twelve POP militancy and consciousness effects, enabled with `NEW_POP_MODIFIERS=1`.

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
Enables the `change_color TAG R G B` console command. `TAG` is a country tag; each RGB component must be from 0 to 255. The selected color is saved with the game and is replaced when gameplay applies a native country color change. Set to `0` to disable command registration. (made by COUNTRY_ADJ)

#### 13. ACTIVATE_DEACTIVATE_UNIT
Adds the country effects `activate_unit = <unit_type>` and `deactivate_unit = <unit_type>` for events and decisions. The same effects are supported in technology and invention effects. Use the unit type identifier from `common/units`.

The console commands `activate_unit <unit_type>` and `deactivate_unit <unit_type>` activate or deactivate that unit for the current country.

Set `ACTIVATE_DEACTIVATE_UNIT=1` in `creatinecore_settings.ini` to enable the custom unit effects, unit technology/invention fixes, and unit console commands. The separate `ACTIVATE_INVENTION` setting controls `activate_invention`. With `0`, the game's vanilla `activate_unit` in technologies and inventions still works; custom `deactivate_unit` support and both console commands are disabled. `unit_enabled` is controlled independently by `NEW_COUNTRY_SCOPE_CONDITIONS`.

Effect and tooltip localization keys include `ACTIVATE_UNIT_EFFECT`, `DEACTIVATE_UNIT_EFFECT`, and `UNIT_WILL_BE_DEACTIVATED_BY_SOURCE` (included in `creatinecore.csv`) (made by COUNTRY_ADJ)
#### 14. CREATE_SUBSTATE
Adds the country effect `create_substate = TAG`; the target country becomes an autonomous substate of the country executing the effect. Use the effect in event and decision effects.

The console command `create_substate TAG1 TAG2` creates the same relation directly. `TAG1` is the overlord and `TAG2` is the country that becomes its substate.

`CREATE_SUBSTATE=1` enables the effect and console command (default: `1`). Set it to `0` to disable both. The effect tooltip uses `CREATE_SUBSTATE_EFFECT` in `creatinecore.csv`.

#### 15. JOIN_WAR_EFFECT
Registers the country-scope `join_war` effect, which can add the current country to an ongoing war. Set `JOIN_WAR_EFFECT=1` to enable it (default: `1`); set it to `0` to leave the effect unregistered. The setting is read at game startup. See the project README under Script Extensions for effect syntax and selector behavior. (made by COUNTRY_ADJ)

#### 16. ACTIVATE_INVENTION
Enables the country-scope event and decision effects `activate_invention = <invention_id>` and `deactivate_invention = <invention_id>`. The first unlocks the specified invention; the second removes it and reverses its invention effects. Use an identifier defined in an `inventions/` script file.

`ACTIVATE_INVENTION=1` enables both effects by default; set it to `0` to disable them. The setting is read at game startup and works independently of `ACTIVATE_DEACTIVATE_UNIT`. Tooltips use `ACTIVATE_INVENTION_EFFECT` and `DEACTIVATE_INVENTION_EFFECT` with the `$NAME$` token in `creatinecore.csv`. After deactivation, an invention whose `limit` is met returns to the normal discovery checks and can be unlocked again through its usual chance. (made by COUNTRY_ADJ)

### Great Powers
These options live in `v2dll_country_daily_optimizer.ini` (see Stability and Performance).
#### 1. great_nations_count_override
If non-zero (`1..32`), rewrites `GREAT_NATIONS_COUNT` in the active mod's `common/defines.lua` on startup. Creates a `defines.lua.v2dll.bak` backup the first time and requires a game restart. Above `8` it also installs a display limit, because vanilla `.gui` files only have 8 `country_gp*` / `sort_by_gp*` controls and the game crashes otherwise. Great powers 9+ stay active in the simulation but are not shown in the diplomacy and production windows. `0` = off.
#### 2. keep_puppets_when_great_powers
When a puppet is promoted to great power, it keeps its overlord instead of the native code destroying the satellite relation. Off by default. Check diplomacy, wars and save/load, since the game does not expect a great power with an overlord.
#### 3. block_puppets_from_great_powers
A country with an overlord can no longer become a great power (same exclusion the game uses for one-province countries). On by default. A puppet already marked as great power is demoted on the next economic lists rebuild. Takes priority over №2.

### Puppets
These options live in `v2dll_country_daily_optimizer.ini`, section `[Puppets]`. All of them are `0` (off, native behaviour) by default.
#### 1. allow_puppet_justify
Allows a puppet (satellite) to justify wargoals / casus belli by itself.
#### 2. allow_justify_puppets
Allows other countries to justify wargoals against a puppet.
#### 3. allow_puppet_add_wargoal
Allows a puppet to add wargoals to a war.
#### 4. allow_puppet_declare
Allows a puppet to declare wars by itself.
#### 5. allow_declare_puppets
Allows other countries to declare war on a puppet.
#### 6. no_puppet_war_autocancel
Wars involving a puppet are no longer cancelled automatically by the game.
#### 7. allow_puppet_peace
Allows a puppet to make peace by itself.
#### 8. allow_peace_with_puppets
Allows other countries to offer and sign peace with a puppet.
#### 9. allow_puppet_occupations
Allows occupation of a puppet's provinces (and by a puppet) during wars.
#### 10. allow_puppet_ai_diplomacy
Lets the AI run diplomacy for puppets instead of skipping them.

### Stability and Performance
#### 1. PATCH_COMPRESS_FLAG_CACHE
Compresses flag cache to reduce RAM usage (made by wyrm).
#### 2. PATCH_PREFETCH_POPS, PATCH_CULL_DECISION_CHECKS, PATCH_CULL_CB_CHECKS, PATCH_PREFETCH_RELATIONS, PATCH_PREFETCH_AI_RELATIONS, PATCH_FAST_AI_QUEUE, PATCH_PARALLEL_DECISIONS, PATCH_PARALLEL_EVENTS
Some of the performance patches made by wyrm. Should improve game speed, especially on heavy mods.
#### ccore_performance_patch.dll
Our own performance patch is now treated as a submod; go to `z_CreatineCore/dll_Submods/ccore_performance_patch.ini` for configuration

#### v2dll_country_daily_optimizer
These options live in `v2dll_country_daily_optimizer.ini` inside the active mod folder, section `[CountryDailyOptimizer]`. Every patch checks the exact bytes of Victoria II 3.04 before installing; if anything does not match, it is not installed and the native behaviour stays. Always test on a copy of your save.
#### Wars, ScriptExtensions and Events
Add these settings to `v2dll_country_daily_optimizer.ini`:
```ini
[Wars]
cancel_wars_with_missing_countries=1
[ScriptExtensions]
date_trigger=1
guard_missing_modifiers=1
[Events]
fire_on_time=1
```

- `cancel_wars_with_missing_countries=1`: Before the daily war update, removes participants whose countries no longer exist from each side. If that leaves a side empty, the game's normal update cancels the war. This addresses wars stuck because an event targeted a non-existent or annexed country.
- `date_trigger=1`: Adds `date = MM/DD/YYYY` support in script trigger blocks; it becomes true on that date and remains true afterward. For example, `date = 01/21/1837`.
- `guard_missing_modifiers=1`: Guards tooltips for missing country/province modifier effects and `has_*_modifier` triggers. Missing modifier names display `INVALID MODIFIERS` instead of making the tooltip dereference a missing definition.
- `fire_on_time=1`: Makes date-, year-, and month-dependent events eligible for scanning as soon as their time condition is reached, instead of waiting for the next monthly candidate rebuild. The full trigger is still checked before the event fires.

All four are enabled by the values above. Their patches are guarded for Victoria II 3.04; if the expected game bytes do not match, the patch is skipped and native behavior remains.
#### 3. skip_empty_country_daily_update
Skips `Country_DailyUpdate` for countries that have no provinces. Can skip daily logic that landless or exiled countries still need. Off by default.
#### 4. skip_empty_country_prepass
Skips `Country_PrePass` for countries that have no provinces. Can change transfers or relation logic between countries. Off by default.
#### 5. prefetch_country_relations
Experimental cache prefetch for country relations and country pairs. Does not reduce iterations and may even be slower on some CPUs. Off by default (can also be enabled with the env variable `V2DLL_PREFETCH_RELATION_HOTSPOTS=1`).
#### 6. optimize_ai_target_lookup
Replaces the linked-list membership search in `AI_TargetScan` with a temporary 683-bit set, built once per call and per thread. If the list is invalid or longer than 4096 nodes, it falls back to the native search. Off by default.
#### 7. prefetch_pop_reset_chain
Prefetches the next pop and the cache lines written during the daily pop reset pass. Does not change any values. Off by default.
#### 8. prefetch_pop_culture / prefetch_pop_religion
Separate prefetch hints for the culture (`pop+0x6C`) and religion (`pop+0x70`) pointers of pops. Independent from each other and from №7. Off by default.
#### 9. event_scan_interval_days
`2` keeps the vanilla alternating event scan, `4` scans country and province events every four days, compensating the MTTH multipliers. Events without MTTH can be delayed up to two days and the RNG sequence changes. **In multiplayer everyone must use the same value.**
#### 10. render_thread_core
Temporarily pins the current thread to the chosen logical processor (`2` = second, `3` = third) while `Render_MapFrame` runs, then restores the affinity. `0` disables it. It does not make rendering parallel and may not help.
#### 11. ai_thread_core
Same as №10 but for `AI_FrameUpdate`. Does not create a new thread.
#### 12. disable_map_3d_scene_render
Skips the batch pass `FUN_00999BB0` inside `Render_MapFrame`. This is not real culling, and it can hide visible content.
#### 13. disable_log
Silences the plugin `.log` file (`v2dll_country_daily_optimizer.log`). The existing log stays untouched but gets no new lines.
  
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
#### 8. V2DLL_PREFETCH_RELATION_HOTSPOTS=1
Environment variable of `v2dll_country_daily_optimizer`, read when the plugin starts. Enables the relation prefetch (same as `prefetch_country_relations`).
#### 9. V2DLL_PREFETCH_LIVING_COUNTRIES_ONLY=1
Environment variable. Limits that prefetch to countries that have provinces.
#### 10. V2DLL_PROFILE_COUNTRY_DAILY=1
Environment variable. Logs timing windows of `Country_DailyUpdate`.

### POPS

#### MULTIPLE_PRIMARY_CULTURES
Enables ordered multiple primary cultures and the corresponding culture checks and effects. The first displayed primary is the compatibility culture. Order is saved with the country. Defaults to 1.

#### ASSIMILATION_MERGE_FIX
Keeps source POP type and religion when assimilating, merging with a compatible target or creating one. Cash and savings follow the transferred share; consciousness, militancy and literacy are population-weighted on merge. Consolidation protects different religions and prevents merging above 2,000,000 people. Defaults to 1 and can operate independently of the other two switches.

#### MULTIPLE_ASSIMILATION
Enables multi-culture distribution when both MULTIPLE_PRIMARY_CULTURES and ASSIMILATION_MERGE_FIX are 1. Otherwise one culture is selected using vanilla rules. Defaults to 1. The source must have positive vanilla assimilation, and an eligible non-slave POP of a primary or accepted culture must exist in the same province and stratum. Already primary or accepted POPs do not assimilate.

Set the following separate entries in `common/defines_ccore.txt`:

- `assimilation_culture_policy = primary_accepted` selects both eligible categories; `exclusively_primary` targets primary cultures whenever either category enables assimilation; `only_primary` requires primary eligibility; `primary_priority` uses primary cultures when eligible and otherwise accepted cultures.
- `assimilation_distribution = equal` distributes across all cultures of selected categories. `first` uses the first culture in each applicable list and checks that first culture for eligibility, except `exclusively_primary` can target the first primary when an accepted POP enables assimilation. `vanilla` uses the native single-target selector and ignores the policy. `proportional` uses the percentages below.
- `propotional_assimilation_percentage = none` is used only with `proportional`. Provide five comma-separated nonnegative whole percentages such as `35,25,20,15,5`. The first four apply to the first four positions; the fifth is shared equally by the fifth and all later cultures. If both categories participate, half is allocated to each before applying the same percentages separately. Unused weights and any shortfall to 100 go to the first culture. Invalid values or a sum above 100 use the complete `equal` rules; `none` selects vanilla. Indivisible remainders go to the first culture.

The population tooltip omits zero-person entries. If a target cannot be prepared safely, the unsuccessful share remains in the source with its share of cash and savings.

The `first` scenario considers the first member of each category rather than skipping to a later member. `equal` and `proportional` can distribute within an eligible category to cultures that have no matching POP locally. At least one suitable POP is still required to enable assimilation.

When `defines_ccore.txt` is created from scratch it includes these three entries and their descriptions. An existing file is not automatically extended with them. Missing policy and distribution values use `primary_accepted` and `equal`; missing percentage values use `none`.
