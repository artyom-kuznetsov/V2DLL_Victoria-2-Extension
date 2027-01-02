# Country daily optimizer

Build `v2dll_mod.vcxproj` as Win32/Release. The output is
`Release/v2dll_mod.dll`.

**Code signing:** Windows 11 Smart App Control blocks new unsigned DLLs with
`0xc0e90002` (`STATUS_SYSTEM_INTEGRITY_POLICY_VIOLATION`). The old binary only
loaded because it was already installed or had reputation; a recompiled DLL has
a new hash. For public distribution sign the compiled DLL with a trusted
code-signing certificate (OV/EV, Azure Trusted Signing or SignPath for open
source). A self-signed certificate is only useful for local tests. On Linux use
`JSIGN_JAR=/path/to/jsign.jar ./sign_release_linux.sh Release/v2dll_mod.dll cert.pfx`;
on Windows use `signtool sign /fd SHA256 /tr http://timestamp.digicert.com /td SHA256 /f cert.pfx /p PASSWORD Release\v2dll_mod.dll`.
Sign the `.dll` after building it; modifying it afterwards invalidates the
signature.

On first load, the plugin creates `v2dll_country_daily_optimizer.ini` in the
active mod folder. Edit its text values and restart the game for changes to
take effect:

```ini
[CountryDailyOptimizer]
skip_empty_country_daily_update=0
skip_empty_country_prepass=0
cleanup_armies_of_landless_countries=0
render_thread_core=0
event_scan_interval_days=2
great_nations_count_override=0
keep_puppets_when_great_powers=0
block_puppets_from_great_powers=1
prefetch_pop_reset_chain=0
disable_log=0
disable_map_3d_scene_render=0
loading_screen_throttle=1
loading_screen_throttle_ms=50
fast_file_checksum=1
fast_texture_cache=1
fast_flags_cache=1
fast_file_io=1
fast_startup=1

[Multiplayer]
state_checksum=1
oos_notice=1
fix_rng_resync=1
event_seed_sync=1
sync_world_rng=1
world_rng_private_sites=00820D18 00821F32 008387C2 00838955 0083DE11 00846408 0085599E 008569CF 0085CFBF
oos_test_button=1
host_only_kick=1
stable_checksum=1
lan_scan=1
lan_scan_port=1639
lan_scan_interval_ms=2000
lan_scan_timeout_ms=6000
hotjoin=1
hotjoin_country=auto
hotjoin_port=1640
hotjoin_timeout_ms=120000
hotjoin_auto_resume=1
hotjoin_advertise_in_game=1

[Puppets]
allow_justify_puppets=1
allow_puppet_justify=1
allow_puppet_add_wargoal=1
allow_puppet_declare=1
allow_declare_puppets=1
no_puppet_war_autocancel=1
allow_peace_with_puppets=1
allow_puppet_peace=1
allow_puppet_occupations=1
allow_puppet_ai_diplomacy=1

[Wars]
cancel_wars_with_missing_countries=1

[Events]
fire_on_time=1

[ScriptExtensions]
date_trigger=1
guard_missing_modifiers=1
```

The Multiplayer options integrate The Grand Loader's Victoria II 3.04 multiplayer fixes into this
plugin. They are enabled by default. `state_checksum` adds daily state hashes to the lockstep vector;
`oos_notice` reports recovered or persistent desyncs in chat; `fix_rng_resync` aligns the global RNG
to the host after a mismatch; `event_seed_sync` seeds the event manager from the world date instead
of `time(NULL)`, so every machine that loads the same save rolls event probabilities the same way;
`sync_world_rng` routes lockstep world-RNG draws through the shared
generator; `world_rng_private_sites` lists the draw sites that are only reached on the host (the AI)
and gives each one its own date-seeded stream so it does not move the shared counter; and
`oos_test_button` adds the Force OOS overlay and Ctrl+Shift+O test shortcut. Every
multiplayer participant must use the same checksum and RNG settings. The checksum hook chains the
optional landless-army cleanup hook already in this plugin.

`event_seed_sync` covers the reload after a rehost: the game creates the event manager with
`time(NULL)`, so two machines that load the same save seconds apart roll different events and the
simulation diverges on the first simulated day. The plugin seeds it from the world date instead
(identical in the save on every machine) and reseeds it at the first comparison after a rehost. For
diagnosis, the eight comparisons that follow a rehost also log `sync_dump:` lines with both sync
vectors element by element, the human/AI map, the three MT states, each country's money, owned
provinces and AI object, and its pop count/size; diff the host's and a client's log to find the first
differing country. A difference in the appended state hashes during normal play also arms the same
dump for that day and the next two (up to three times per session).

Every day, the shared plugin log also gets one `sync_world_rng: day … rng=… seed=… in-command draws=…
private draws=… event_mt=… <sites>` line per machine. The `draws` part lists, per redirected
world-RNG site, how many times it drew during the previous day; comparing the host's line with a
client's shows whether some code path advances the shared generator on one machine and not on the
other, which shifts every later draw of that day. The sites after `private` use their own stream
(`world_rng_private_sites`) and do not move the shared counter: the host's AI draws there, the
client usually draws none, and that is fine. `event_mt` is the event manager's generator as the
previous day left it, before the daily reseed. A difference in the counted draws or in `event_mt` is
the cause of the remaining state-only desync.

`world_rng_private_sites` is the list of those host-only sites, as hex RVAs (`420D18`) or as the VAs
the log prints (`00820D18`), separated by spaces, commas or semicolons. Each one has its own MT19937
stream seeded from the world date and the site index, so its values are identical on every machine
that runs it and a save reload or a rehost restarts the stream at the same place. The default list
is the set the 2026-11-13 log showed drawing only on the host (`00820D18 00821F32 008387C2 00838955
0083DE11 00846408 0085599E 008569CF 0085CFBF`). If a new OOS shows another site drawing on only one
machine, add its address to the list on every machine. Set it to `0`, `none` or empty to go back to
counting every in-command draw (the old behaviour). Every player must use the same list.

The kick options are host-side only and do not change the simulation. Victoria II already ships a
`button_kick` control in the pre-start lobby entry; the plugin hides it on non-host clients. In the
in-game Tab panel the plugin adds a separate `v2dll_kick` button to every player row (`player_entry`
and `short_player_entry` in `interface/menubar.gui`), one per other player, shown only on the host.

| Key | Effect |
|---|---|
| `host_only_kick` | Enables the kick feature and keeps it host-only. In the pre-start lobby the plugin patches the entry refresh (`CLobbyHumanItem` secondary-vtable slot `+0x28`, `FUN_00693D20`) and sets the entry's hide-kick byte on every client (the native refresh calls `button_kick->Hide()` when that byte is non-zero). It also installs a click-time guard on the native kick (`FUN_007746F0`) so a client cannot kick even if the control is somehow reached. In the in-game Tab panel the plugin hooks the two `FUN_0064F850` call sites, walks the rows (`gameObj+0x1618`) and the session player list (`DAT_012588e8+0x18`) in parallel, and registers one `v2dll_kick` delegate per row (the delegate object is 0x30 bytes, the size the engine's shared callback vtable needs: its other slots dispatch update/mouse events through `+0x0C … +0x28` and are left null so they are no-ops). Visibility is written straight to the control's `+0x4F` render byte instead of calling `Show()`/`Hide()`, because those notify the parent window and re-enter the layout while the rows are being rebuilt. Each button is shown only on the host and never on the host's own row; clicking it makes the kicked player follow the native resign/lost path: the plugin queues the player in the engine's lost list (`FUN_009B0F50`), builds and shows the host's player-lost dialog (`FUN_0064EF50` + dialog mode `5`) with the player's name and country, and then closes the connection (`FUN_009B1100` + session `+0x40`) so the kicked client returns to the frontend. The dialog sends the vanilla `CAddPlayer` itself; the country is handed to the AI by the host with the dialog's native `CONT_AI` button, not automatically. The role is read from `DAT_012589AC` (`1` = host/server, `2` = client, `0` = singleplayer). Set `host_only_kick=0` to disable everything. |
| `kick_button_x` | Ignored (kept for old INI files). The pre-start kick button uses the position from `interface/ingamelobby.gui` (`205,2`); the in-game per-row buttons use the `v2dll_kick` positions in `interface/menubar.gui` (`22,-13` in `player_entry`, `7,-13` in `short_player_entry`). Edit the `.gui` files to move them. |
| `kick_button_y` | Ignored (kept for old INI files). See `kick_button_x`. |
| `stable_checksum` | Makes the lobby checksum stable across rehosts. The plugin replaces the `CALL 0x009DA400` that contributes `map/cache/time` (`VA 0x00638441`) with `xor eax,eax; nop; nop; nop`, and replaces the encoder's `MOV EDI,[EAX+0x10] / ADD EDI,[EAX+0xc]` at `VA 0x009DA9C9` with `xor edi,edi; nop*4`, so the four-letter lobby string is always `AAAA`. The real file checksum (`common`, `events`, `history`, `map/default.map`, `v2game.exe`, …) is still computed and logged. Every player must use the same value. With `stable_checksum=0` the LAN beacon reports the real four-letter checksum instead; that read is guarded (SEH plus pointer validation) and falls back to `????` if the engine string is not available, so hosting with the patch disabled no longer crashes. |
| `lan_scan` | Lists direct-play lobbies on the multiplayer frontend without a metaserver, so games hosted over **Radmin VPN** or **Hamachi** show up. The host in the pre-start lobby broadcasts a UDP beacon (`V2DLLSCAN`, port `lan_scan_port`) on every local subnet; clients on screen 4 send a query and insert each answer as a native `CSessionConfiguration` into `CMultiplayerMenuView+0x374` right after the engine's own merge (`FUN_007688F0`, hooked at `VA 0x0076437D`). The engine then builds the normal listbox items, so the vanilla **Join** button connects to the discovered address/port. The visible text is `My game <player> <checksum>` (the room name is forced to `My game`); the mod name is stored in the entry's version string. A thunk at the native `JE` (`VA 0x0076434C`) keeps the vanilla Scan button working, forces the merge while discovered entries exist, and clears the cached sessions when the engine reports a scan, so pressing **Scan** re-queries and drops hosts that stopped hosting. Entries that stop receiving beacons expire after `lan_scan_timeout_ms` and the list is rebuilt without them even without pressing Scan. Requires UDP `lan_scan_port` to be allowed through the firewall. Default `1`. |
| `lan_scan_port` | UDP discovery port. Default `1639` (the game itself still connects on `1638`), clamped to 1024–65535. Every player must use the same value. |
| `lan_scan_interval_ms` | How often a host beacons and a client queries. Default `2000`, clamped to 250–60000 ms. |
| `lan_scan_timeout_ms` | How long a discovered game stays in the list without a new beacon. Default `6000`, clamped to at least `lan_scan_interval_ms` and at most 300000 ms. |
| `hotjoin` | Enables late join for running LAN/MP games (requires `lan_scan=1`; both players need this DLL and the same mod/checksum). While an MP game is running the host keeps answering the LAN discovery beacon with an `H` token and its plugin TCP port, so the hosted game stays listed on the multiplayer frontend. **Only when a new client connects** the host pauses the simulation (date-bar pause, locked so it cannot be unpaused), reopens the in-game lobby window (`ingame_lobby_window`), saves with the native save function to `mod/<mod>/save games/v2dll_hotjoin.v2` (or `save games/v2dll_hotjoin.v2`) and serves that save on `hotjoin_port`; the host's lobby chat shows the transfer progress (`Save progress: NN %`). On the client, joining a row whose beacon advertises hotjoin opens the native country-select lobby, fetches the save, writes it as `v2dll_hotjoin_rx.v2` and loads it with the native save loader (`FUN_0067F1D0`). Until the save is loaded the lobby row shows `Save progress: NN %` and country selection (list, map, Play) is blocked. After loading, the client picks **any country** in the lobby (native `CSetCountryControllerCommand`); the host sees the joiner's country, marks the player as arrived and (with `hotjoin_auto_resume=1`) sends the native START, resuming the game. The host cannot press START before the joiner has a country. Everything is logged with a `hotjoin:` prefix in the plugin log. Default `1`. |
| `hotjoin_country` | Deprecated/ignored since the joiner chooses its country in the lobby. Kept only so old INI files still parse (`auto`). |
| `hotjoin_port` | TCP port the host uses to deliver the hotjoin save to the late joiner. Default `1640`; clamped to 1024..65535 and kept different from `lan_scan_port`. Allow it through the host firewall. Every player must use the same value. |
| `hotjoin_timeout_ms` | How long the host waits at each step (client fetching the save, sending it, the client loading it and the joiner choosing a country) before aborting the flow and releasing the pause; also the client-side limit for fetching/loading the host's save. Default `120000`, clamped to 5000..600000 ms. |
| `hotjoin_auto_resume` | `1` (default): the host sends the native START as soon as the joiner has loaded the save and chosen a country in the lobby. `0`: the host keeps the paused in-game lobby open after the joiner picks a country and resumes only when the host presses START (START stays blocked while the joiner has no country). |
| `hotjoin_advertise_in_game` | `1` (default): the host keeps broadcasting the LAN beacon (with the hotjoin token and port) while the game is running. Set `0` to stop advertising the running game (late joiners no longer see it). |

`hotjoin` reuses the existing `lan_scan` discovery: the beacon format gains two optional fields at
the end (`H` and the TCP port), which older beacons simply omit. The host save written by the native
save routine lands in `Documents\Paradox Interactive\Victoria II\<user dir>\save games\` (vanilla:
`...\Victoria II\save games\`); the plugin resolves that full Windows path for the existence check,
the TCP transfer and the client copy, and still passes the engine-relative path to the save/load
routines. The in-game lobby window is looked up with the GUI getter's real `__thiscall` convention
so it can be shown on the host when a late joiner connects. While the host is in a running
game the beacon publishes the in-game session port (`0x661` = 1633, the port `CIngameLobby` writes
into the game session configuration) instead of the frontend lobby port (1638), so the native
**Join** reaches the running game instead of reporting "Game not found". The host hooks `CGame::Update`
(vtable slot RVA `0xA0A350`) for the in-game beacon and the hotjoin state machine, and
`FUN_00A60F40` ("New Client Connected", RVA `0x660F40`, entry hook with byte validation) to detect
the late joiner. The native save is written with `FUN_00675A80` and the native loader on the client
is `FUN_0067F1D0`; the joining client is still connected through the normal native multiplayer
join (`FUN_007651F0`) and the normal pre-start lobby path. The host aborts cleanly on timeout,
releasing the pause, and no native call is made without a readability check and SEH. A hotjoin
session changes the saved game state and the human-country table, so every participant must run the
same plugin and mod, and the host should keep a backup save before relying on it in a long game.
A new connection is only treated as a late join once the host game has actually been running (at least one day advanced and a few seconds elapsed since the game object appeared). During a normal multiplayer start the peers reconnect while the game is still loading; those connections stay on the native path, so the hotjoin lobby/pause flow is no longer triggered by a normal game. While the host flow is active (or a late connection is pending) the native multiplayer dialogs (player-lost state 5 and the "allow player to join" state 6) are suppressed. Once the joiner is really in the lobby (`flag bright`), the forced pause lock is lifted so the host can resume with the normal pause button/Space or with START; the host sends `GO` over the control connection when it resumes, and the joiner resets the RNG and clears the inherited pause only then, followed by the existing `request_sync_realign()` first-comparison realign so both peers enter the resumed day from the same RNG/event state. Kick/Ban in the in-game room list now also remove the target row, its pending entry and its player node immediately, and a kicked/banned client leaves through the native Abandon Game flow instead of staying as a grey row.

The plugin also guards `FUN_00694E20` and `FUN_00695950` (the in-game lobby player-arrived/left
handlers called by `CPlayerConnected::Execute`) against a null lobby: the registry lookup returns
null when the command key does not match the local key, and the native handlers would otherwise
crash on `[lobby+0xDC]`. The lobby argument is the first stack argument (`[esp+4]`, both handlers
are `ret 0xC` functions); the thunk replaces it with the local in-game lobby when it is zero, so the
native `CPlayerConnected` bookkeeping still clears the in-game lobby's pending-player counter
(`lobby+0xCC`) and the window leaves the "Waiting for players..." state; without a local lobby the
command is skipped. On auto-resume the host triggers the native in-game lobby START handler
(`FUN_00697F20`) so every peer receives `CStartGame` and leaves the paused lobby. With
`disable_log=1` the `hostjoin:` lines are not written; set `disable_log=0` to collect the hotjoin
diagnostics in the plugin log.

The `stable_checksum` option is what makes the save-and-rehost flow reliable: the host and every
client exchange the same lobby checksum (`AAAA`) even if one of them regenerated the map cache more
recently or has a different `map/cache/time`. Both guarded code sites must match before the option
is reported active; if either differs, neither patch is kept. Real mod differences are still written
to the log by the normal checksum computation. With `stable_checksum=0`, or when the guarded patch
cannot be installed, the LAN beacon reads the engine's real checksum string. If the engine string
or its fallback source is unavailable, the beacon uses `????`; unreadable/stale pointers are caught
so checksum lookup cannot crash the game.

`lan_scan` also probes a **direct-host list** stored next to the selected plugin INI in
`v2dll_direct.ini` (created automatically). Put one host per line or a comma-separated
`servers=` line, with an optional `:port` (default `lan_scan_port`, 1639). Hostnames are
resolved with DNS, so a DDNS name works, for example:

```ini
[Direct]
servers=victoria2.ddns.net
```

A host is added to the session list only when it answers the unicast query with its beacon, so
entries that cannot be joined do not appear. The list row shows `My game player checksum`. The
manual direct-IP dialog also accepts a host name (for example `machetechad.ddns.net`): the plugin
resolves it with DNS, probes that IPv4 for the room, and substitutes the resolved address only for
the native join call, so the field keeps the name the player typed.

The plugin's room password lives in the native host dialog. At startup the plugin first ensures the
game's `interface/temp_frontend.gui` contains the `v2dll_passlabel` and `v2dll_password` controls
(inserting them into `naming_window` if missing). It then scans every folder under `<game>\mod` and,
for each `interface/temp_frontend.gui` that lacks the password controls, keeps the mod's original as
`temp_frontend.gui.v2dll.bak` and replaces it with the game copy. This deliberately drops those mods'
frontend customizations in favour of the game layout; restore the `.v2dll.bak` to undo it. Mods that
already have `v2dll_password` are left untouched. Scanning every mod (instead of only the active one)
is intentional: the CreatineCore loader's `api->modFolder` points at `z_CreatineCore\dll_Submods`, so
the active mod name is not reliable at plugin-init time. `interface/password.gui` is also created in
the game and active-mod `interface/` folders as an overlay fallback for files that cannot be written;
the overlay is shown only while the native `naming_window` is visible. If neither the native field nor
the overlay is available (for example the GUI list was already read before the file was written), the
plugin shows a Windows `Room password (empty = none)` prompt when the Host dialog opens.
The native `CreateMetaGameWindow` `HostPassEditBox` and `UsePasswordCheckBox` remain the game's own
password controls; the plugin still reads them as a fallback when `password.gui` is not installed.
The host hashes the plugin password with FNV-1a and sends only the hash in the discovery beacon,
never the password itself. If no password field was ever read, the beacon advertises no plugin
password so the room is still listed; the game's own native password, if any, is still enforced by
the engine.
A client running this plugin that selects a beacon carrying a hash gets the plugin's independent
Windows password dialog before the LAN join runs. The correct password joins; a wrong one keeps the
dialog open with an error. The same gate compares the local player name with the selected host
before the engine starts the handshake and shows `Name already in use` instead, which avoids the
crash that used to happen after the native duplicate-name rejection. Older clients ignore the extra
beacon field and keep working without the prompt.
Rows created by the plugin (`My game ...`) are matched to their beacon by endpoint, then by the
exact visible label if the engine changes the address representation. If a row's label cannot be
read, the plugin checks its endpoint and, when there is exactly one protected beacon, uses that
beacon for the password prompt. If multiple protected beacons make the row ambiguous, the join is
blocked rather than silently skipping verification. Identifiable native Internet Game rows still
use the game's native join/password flow.

The reloaded game starts in sync because the plugin rebuilds the global RNG on every machine before
the first daily comparison. The generator position (`g_rngCalls`) and the MT state are runtime
globals, not part of the save: the host draws a few hundred times while it reloads and hosts again,
so on day two the game compared 11992 against 12175 draws and showed the out-of-sync dialog. The
plugin realigns the generator from the seed and the draw count the sync vector carries (the same
values on the host and on the clients, because they come from the save), using the game's own
`Rng_Resync`, and copies those two values into the local vector so the game's comparison passes too.
The log shows `sync_realign: day start does not match the host's day end: seed … advanced … draws
(was …)`.

The same realign now runs at **every** daily comparison, not only after a rehost, and it triggers on
any difference, not just a large one. A player who rejoins a running game loads the save and its
vector carries the count of the day the save was written at, while the rest of the session is a few
draws further; the old `gap > 64` threshold let those 4 draws through and the next day diverged (log
of 2026-11-12: `sum 71377/71377` on 01-11, `71377/71373` and a real OOS on 01-12). The event
manager's MT19937 is also reseeded from the world date at every day start now, because a machine
that reloads recreates it while the others keep the one they had been drawing from, and the day's
event rolls then differ. No new key: it runs whenever the `Vector_Equals` hook is installed, even if
`state_checksum` and `oos_notice` are off.

The pre-start kick button keeps the native `button_kick` click handler, so a kick uses exactly the
same removal path as resigning from the lobby. The pre-start button keeps the position declared in
`interface/ingamelobby.gui` (`205,2`); the plugin no longer moves it at runtime. On clients the
plugin sets the entry's hide-kick byte and also guards the native kick entry (`FUN_007746F0`) at
click time, so a stale layout or a modified client cannot kick. The pre-start and Tab-panel buttons
are both host-only. Set `host_only_kick=0` to disable the whole kick feature. The old
`kick_button_x` / `kick_button_y` keys are accepted but ignored: edit the `position` in the `.gui`
files instead.

In the in-game player list, the host sees one small kick button above each other player's name
(`player_entry`, few players) or flag (`short_player_entry`, many players). The button is a separate
`v2dll_kick` control, not the native `button_kick`; there is no "select a name first" step. Clicking
it makes the kicked player follow the native *resign / lost player* path: the plugin first marks the
player in the engine's lost queue (`FUN_009B0F50`), then builds and shows the host's player-lost
dialog (`FUN_0064EF50` + dialog mode `5`) with that player's name and country, and finally closes the
connection (`FUN_009B1100` + session removal) so the kicked client returns to the frontend exactly
like pressing *Resign*. The dialog sends the vanilla `CAddPlayer` itself, so every client drops the
player from its lists. The country is **not** handed to the AI automatically: the host chooses with
the dialog's native `CONT_AI` button (or `continue` to leave it unassigned). The plugin shows the
buttons only on the host, hides them on clients, and hides the host's own row. The buttons are found
through the row window's **pure find** slot (vtable `+0x48`, `0x009A4610`), not `+0x34`: that one is
create-or-find and dereferences `[window+0x30]`, which is null while the row is still being built, and
it crashed when the Tab player list opened. Visibility uses `CEU3Button`'s `Show()` (`+0x34`) and
`Hide()` (`+0x38`), which set the render byte `+0x4F` (the old code called `+0x38` to show and
`+0x64`, so the button stayed hidden). If the buttons do not appear on the host, check the plugin
log: it names the failed `v2dll_kick` lookup. Also make sure `interface/menubar.gui` contains the
`v2dll_kick` control in both `player_entry` and `short_player_entry` and that the mod does not
override `menubar.gui` with an older copy.

The dialog's `CONT_AI` button is guarded by the plugin. The native handler sends a `0x18D`
`CStartAICommand` for every `{tag,country}` pair in the dialog, and every peer applies it with
`FUN_00687A70`, which writes `(game+0xAEC)[country] = 0` and `(countryObject)[0x208] = ai` without
validating either pointer. A stale dialog (or one built before the world is loaded, where
`game+0xAEC` does not exist yet) therefore crashed the game when the host pressed the button. The
plugin now points the button's handler at a wrapper that validates the pairs, applies the AI
locally first (the same `FUN_00687A70` every peer runs, inside `__try/__except`), and only then
replays the native handler to broadcast the command. If anything is out of range it closes the
dialog without sending the command and logs `CONT_AI refused: ...`. The log also records
`CONT_AI clicked`, one `CONT_AI pair N` line per pair and `CONT_AI applying tag=... country=...`,
so a failed handover can be diagnosed from `v2dll_country_daily_optimizer.log`.

The `[Puppets]` options lift ten independent vanilla restrictions on vassals and substates. They
are enabled by default and each key patches only its own sites, so they can be mixed freely. Like
the multiplayer keys they change the simulation, so every player must use the same values. The
diplomacy patches sit on the shared engine gates (`DiplomaticAction_CanPerform`, `War_CanDeclare`,
`CMakeCBAction_CanPerform`), which the player UI, the command validator and the AI all call, so the
AI uses the same switches instead of the feature being player-only. `allow_puppet_ai_diplomacy`
additionally removes the AI-only redirections described below, so a subject AI actually picks and
acts on non-overlord targets.

| Key | Effect |
|---|---|
| `allow_justify_puppets` | A CB can be justified against a vassal or a substate. Vanilla's `CMakeCBAction_CanPerform` returns false for a recipient with `+0xCF5` (vassal) or `+0xCF4` (substate); the two jumps are NOPed. A small thunk also lets a subject through the earlier "recipient is in the actor's sphere" check at `0x00927163` while keeping that rejection for ordinary countries. The thunk deliberately does not hook `0x00927180`, because that is a shared reject label reached from several later checks with different registers. |
| `allow_puppet_justify` | A vassal/substate can justify a CB against any country, not only its overlord. Slot 29 (`+0x74`) of `CMakeCBAction`'s vtable is switched from "enforce the vassal rule" to "skip it". |
| `allow_puppet_add_wargoal` | A vassal/substate can add a war goal while at war, not only against its overlord. Slot 29 of `CAddWarGoalAction`'s vtable is switched off. This is the "add a war goal during a war" case. |
| `allow_puppet_declare` | A vassal/substate can declare war on any country, not only its overlord. Slot 29 of `CDeclareWarAction`'s vtable is switched off. |
| `allow_declare_puppets` | War can be declared on a vassal or a substate. Slot 30 (`+0x78`) of `CDeclareWarAction`'s vtable is switched off, the early exit in `War_CanDeclare` (`0x0093AB18`) is NOPed, and `War_CannotDeclareReason` no longer reports the "substate"/"vassal" reason. |
| `no_puppet_war_autocancel` | The daily tick (`FUN_006840F0`) no longer removes a vassal/substate that leads either side of a war (`War_RemoveDefender` at `0x00936070`). Both guarded calls are redirected to a no-op, so a war on a puppet (or a war led by one) is not cancelled the next day. The third `War_RemoveDefender` call is left alone: it is the empty-side war repair/dissolution path and does not look at vassal status. |
| `allow_peace_with_puppets` | Peace can be negotiated with a vassal or a substate. Slot 30 (`+0x78`) of `CPeaceAction`'s vtable (`0x00E34474`) is switched from "enforce the vassal/substate recipient rule" to "skip it" in `DiplomaticAction_CanPerform`. |
| `allow_puppet_peace` | A vassal/substate can negotiate peace with any country, not only its overlord. Slot 29 (`+0x74`) of `CPeaceAction`'s vtable is switched off. |
| `allow_puppet_occupations` | A vassal/substate keeps the provinces it occupies instead of handing them to its overlord. `FUN_004B50A0` first checks whether the besieger is a vassal (`+0xCF5`) or a substate (`+0xCF4`); the subject branch climbs to the overlord and attributes the province to it. The check at `0x004B50D4` is replaced by a jump to the ordinary-country continuation (`0x004B515B`), so the actual occupier keeps control. Ordinary countries already take that continuation, so they are unchanged. This covers the province controller; peace-time ownership transfer is a separate native step and is not modified. |
| `allow_puppet_ai_diplomacy` | A subject AI can pick CB and war targets that are not its overlord, like a human player. `AI_ScoreDiplomaticTargets` (`0x0085E0E0`) normally ascends from a subject target to its overlord; the vassal jump at `0x0085E22D` is NOPed and the exit at `0x0085E236` is forced to the ordinary-target branch (`0x0085E2E8`). `AI_GetOpinionScore` (`0x0083EC10`) normally cuts a subject's opinion of a non-overlord to `-1000`; the branch at `0x0083EF06` is forced to the ordinary continuation (`0x0083F146`). Both sites are only reached when the actor or the target is a subject. The shared diplomacy gates above already let the AI use the other switches; this key removes the two AI-only redirections that would otherwise keep it pointed at the overlord. |

The two peace switches are engine-level, not player-only: `AI_ManagePeace` builds the same
`CPeaceAction` and calls `DiplomaticAction_CanPerform` before offering peace, and
`AI_EvaluatePeaceOffer` calls that same gate before accepting an offer. Patching the vtable therefore
changes the player UI, the command validator and the AI at once.

A vassal that has military access from a country still cannot declare war on that country (the
remaining branch of `War_CanDeclare`), which is the vanilla access rule. Wars with no war goals
still get the game's normal white peace; `no_puppet_war_autocancel` only disables the vassal-leader
removal. All ten switches are guarded against the analyzed Victoria II 3.04 bytes and vtables; if a
pattern differs, that site is left native and the rejection is logged.

The `[Wars]` option is independent of the puppet block:

| Key | Effect |
|---|---|
| `cancel_wars_with_missing_countries` | Cancels a war that only exists because one side names a country that no longer exists (annexed or never created, i.e. its `CCountry` has an empty owned-province vector at `+0x9D8/+0x9DC`). A war declared by an event on such a tag keeps a valid `CCountry` in the side vector, so the native empty-side check never fires and the war stays at 100% warscore forever. The plugin hooks the call to the daily war tick (`FUN_006840F0`, call site `0x006859E9`), removes those participants with the same `War_RemoveAttacker` (`0x009351C0`) / `War_RemoveDefender` (`0x00936070`) helpers that `Country_Annex` uses, and then runs the native tick. If a side is left empty, the plugin also clears `CWar+8` (a flag the release-vassal war path sets to block automatic cancellation) and the native empty-side branch then performs the actual cancellation, clears the war goals and moves the war to the ended list. Only registered, non-null country slots are touched, so an invalid slot is never passed to the native removal helpers. |

The `[Events]` option controls when events become eligible for the daily scan:

| Key | Effect |
|---|---|
| `fire_on_time` | Events whose trigger depends on the calendar (`date`, `year`, `month`) no longer wait for the next month change. Vanilla rebuilds each country/province event candidate list only once a month (`FUN_008A78D0`) and appends an event only when its trigger is already true at that moment, so a `date = ...` condition that becomes true mid-month is not scanned until the next month. The plugin replaces the two candidate-gate `JZ` instructions with a thunk that also appends the event when its trigger tree contains a `date`, `year` or `month` leaf. The daily scan still evaluates the full trigger before firing, so this only changes eligibility, not the trigger result. Country events are scanned on odd days and province events on even days, so a time-gated event fires on the next scan day for its scope. Other trigger conditions (money, flags, war, etc.) keep the vanilla monthly candidate rebuild. |

The `[ScriptExtensions]` block adds script conditions that vanilla Victoria II does not have:

| Key | Effect |
|---|---|
| `date_trigger` | Adds `date = MM/DD/YYYY`, an exact-day version of the native `year` condition, usable in `potential`, `allow`, event `trigger` and any other trigger block. |
| `guard_missing_modifiers` | Makes `add_country_modifier`, `add_province_modifier`, `remove_country_modifier` and `remove_province_modifier` safe when the named modifier set does not exist in `common/event_modifiers.txt` (or the static modifier lists). Vanilla stores a null modifier and later crashes when the effect tooltip tries to print its name. The plugin replaces the four effect tooltip slots and the two `has_country_modifier` / `has_province_modifier` trigger tooltip slots with null-safe guards that show `INVALID MODIFIERS`; the native execute slots are already null-safe, so the effect is silently ignored. It also hooks the add/remove effect init slots to log `guard_missing_modifiers: MISSING MODIFIER '<name>' in <add/remove>_<country/province>_modifier`, so the offending script line can be found from the log. The game's own `Unknown modifier-type` log line is unchanged. |

`date = 01/21/1837` is false before 21 January 1837 and true from that
day onward (the comparison is `current game day >= target day`, like
`year`). Inside a `NOT` it is the opposite, so `NOT = { date = 02/22/1838 }`
is true only before 22 February 1838. Combine both forms to open a window, and
add a second `NOT` for a single day:

```text
potential = {
    date = 01/21/1837              # visible from 21 Jan 1837 onward
    NOT = { date = 02/22/1838 }    # ...but not from 22 Feb 1838 onward
}

allow = {
    date = 01/21/1837
    NOT = { date = 01/22/1837 }    # available only on 21 Jan 1837
}
```

The decision tooltip prints the condition as `date = 01/21/1837` (prefixed
with `NOT` inside a `NOT`), so the syntax is visible in the decision window.
Accepted forms are `MM/DD/YYYY` (`01/21/1837`, the requested order),
`YYYY.MM.DD`, `YYYY/MM/DD`, `YYYY-MM-DD`, and `DD/MM/YYYY` when the first
component is greater than 12. The game calendar has 365-day years and no leap
years, so 29 February does not exist. An invalid date is logged (the first 20
occurrences) and never becomes true on its own; inside a `NOT` it is therefore
always true, so fix the date when the log warns about it.

Implementation: `TriggerBlock_AddChild` (`FUN_008B33E0`) has no native `date`
case; the keyword is registered with token `0x2A1` for bookmarks, ideologies
and OOB history, and inside a trigger block it would otherwise be dropped as
an unknown scripted trigger (always true). The plugin hooks the factory, asks
it for a `has_country_flag` object (token `0x40A`) so the raw value text is
stored, caches the parsed game day in the object's free `+0x34` bytes and
swaps in a private copy of the `has_country_flag` vtable whose Evaluate
(slot 6) compares `world+0xB0C` / 24 with the cached day and whose tooltip
(slot 10) prints the script syntax. When the core's `FIX_PROVINCE_FLAGS` hook
is already installed at the factory entry, the plugin chains to it instead of
replacing it. Every multiplayer participant must use the same
`date_trigger` value, because it changes how the same scripts are evaluated.

Implementation of `guard_missing_modifiers`: the four effect classes are
`CAddProvinceModifierEffect` (`0x00E2ABA8`), `CAddCountryModifierEffect`
(`0x00E2ABE0`), `CRemoveProvinceModifierEffect` (`0x00E2AC18`) and
`CRemoveCountryModifierEffect` (`0x00E2AC50`); their tooltip is vtable slot
`+0x24` (`0x008814E0`, `0x00881B40`, `0x008822C0`, `0x008826B0`) and their
modifier pointer is at `+0x24` for the add effects and `+0x20` for the remove
effects. The two triggers are `CHasCountryModifierTrigger` (`0x00E30858`,
tooltip `0x004CD930`, modifier at `+0x1C`) and
`CHasProvinceModifierTrigger` (`0x00E30890`, tooltip `0x004CE000`, modifier at
`+0x1C`), with the tooltip in vtable slot `+0x28`. Each guard checks the
modifier pointer, writes `INVALID MODIFIERS` into the output string, frees the
by-value string argument of the effect tooltips exactly as the native "nothing
to say" path does, and returns. The native execute slots are already null-safe,
so the effect is ignored. Every slot is guarded against the analyzed Victoria
II 3.04 pointer; if a vtable differs, that slot is left native and the result
is logged.

The add-effect init slot `+0x10` (`FUN_00881260`) and the remove-effect init
slot `+0x1C` (`FUN_008820D0`) are also hooked. After the native init runs, the
hook reads the resolved modifier ID (`+0x24` add, `+0x20` remove). When it is
zero it logs `guard_missing_modifiers: MISSING MODIFIER '<name>' in
<add|remove>_<country|province>_modifier`, using the name still present at
`context+0x22C`. This replaces the old per-country `SKIP ... has no provinces`
lines, which were removed because they only described expected landless tags.


The country-skip switches default to `0`. Set either to `1` to omit the corresponding
native update for countries whose province vector is empty. `skip_empty_country_daily_update`
skips `Country_DailyUpdate`; `skip_empty_country_prepass` skips `Country_PrePass`.
Both switches always exempt the rebel tag `REB`: the engine models rebels as a
real `CCountry` with no provinces, so skipping it would freeze rebel logic. The
exemption uses the same three tag bytes at `CCountry+0x1C` that the game checks
at `v2game.exe` `0x00451BBF`. These options can change simulation behavior:
empty countries can still carry relations or participate in AI logic. The
plugin writes first-seen country indices and raw tags, plus skip-count
summaries, to `v2dll_country_daily_optimizer.log` in the active mod folder. It
also reports the loaded settings through the plugin log.

Set `cleanup_armies_of_landless_countries=1` to scan the country table after
each daily economy tick and remove armies from registered countries whose
province vector is empty. This uses the game's native army destruction routine
so its country, transport, and other game-owned links are updated together.
It is a diagnostic fix for orphaned armies after annexation, but applies to
*all* landless registered countries; countries that intentionally retain
landless/exiled armies are affected too. The rebel tag `REB` is always exempt:
the engine models rebels as a real `CCountry` with no provinces, so without the
exemption this option would delete rebel brigades and make uprisings vanish.
The check matches the game's own comparison of the three tag bytes at
`CCountry+0x1C` (`v2game.exe` `0x00451BBF`: `cmp 'R', 'E', 'B'`). The option
defaults to `0`. Removed country slots, raw tags, and army counts are recorded
in `v2dll_country_daily_optimizer.log`. Enable it only for a test save first.

Set `render_thread_core=2` or `3` to temporarily pin only the native
`Render_MapFrame` call to the second or third **logical processor**, then
restore the game's previous thread affinity. `0` disables the option. The
requested processor must be included in the process affinity mask. This does
not make rendering parallel or move the simulation to another processor; it
only changes where the existing render call runs. Compare frame pacing with
the same save, and return it to `0` if performance regresses.

Set `disable_log=1` to silence this plugin's file log and plugin logger messages.
The existing `.log` file is left in place but is not appended while logging is
disabled. Set it back to `0` to resume logging on the next launch.

Host/join diagnostics (LAN discovery, password UI, lobby and the
`sync_realign:` / `sync_dump:` host-comparison dumps) are written to the shared
plugin log `v2dll_country_daily_optimizer.log` in `z_CreatineCore\Logs`. The
old dedicated `hostjoin.log` file and its option were removed.

The plugin resolves every active game mod from `-mod=` / `-mod ` on the
command line (values may contain spaces without quotes; each `.mod` file's
`path` line is read) and falls back to the engine's `CSettings` string, then
reads `<game>\mod\<mod>\v2dll_country_daily_optimizer.ini`. If any active mod
(main mod or ticked submod) ships that INI, that file is always preferred. The
CreatineCore loader's `api->modFolder` points at `z_CreatineCore\dll_Submods`,
not at the game mod, so the old lookup missed the mod INI. If no active mod
ships one: `local_config=1` (default) uses/creates the local INI next to the
plugin DLL; `local_config=0` uses/creates the INI inside the active mod folder. The key is
read from the local INI when the mod has none, or from the mod INI when it
exists. The selected INI's folder also holds `v2dll_direct.ini`, and
`great_nations_count_override` writes the active mod's `common/defines.lua`.
The plugin log always goes to `z_CreatineCore\Logs`.

Set `great_nations_count_override` to `1` through `32` to replace the active
mod's `common/defines.lua` value for `GREAT_NATIONS_COUNT`. `0` disables the
override and restores the original file from the one-time backup, when present.
The plugin creates that backup at
`common/defines.lua.v2dll.bak`, replaces the assignment atomically, and reports
the result in its log. Restart Victoria II so it reads the new define. Values
above `32` are reset to `32`.

Values above `8` are supported by an additional guarded patch. The vanilla
`interface/country_diplomacy.gui` and `interface/country_production.gui` define
only `country_gp0`..`country_gp7`, `sort_by_gp0`..`sort_by_gp7` and
`sort_by_gpflag0`..`sort_by_gpflag7`. Without the patch, the window builders ask
for index `8+`, receive a `NULL` widget, and crash when the window opens or
refreshes. The plugin clamps the count loops, the two `sort_by_gpflag` loops, and
the two facts-updater loops (the non-GP branch of `FUN_00627580` and the
`FUN_0061CA40` facts loop at `0x0061F7B1`, which crashed when hovering a country)
to the controls that exist. By default the display limit is eight. Great Powers
9+ still exist and are ranked by the simulation, and the backend
`great_powers_list` can show them, but the country diplomacy and production
windows show only the first eight. If the guarded byte patterns do not match (for
example, a different game build), the patch is rejected and logged; in that case
keep the override at `8` or lower.

A mod can opt in to 16 visible Great Powers in the diplomacy window by shipping
its own `interface/country_diplomacy.gui` with the marker comment
`# v2dll_great_powers_16` and sixteen `sort_by_gp`/`sort_by_gpflag` controls.
`IGoR_puir 13.0.5` uses a compact 2-column x 8-row panel: it keeps
`diplomacy_greatpower_pos` at `30,52`, sets
`diplomacy_countpercol_and_xoffset` to `x=8` (eight rows per column) and
`y=310` (column x-offset), and shrinks `diplomacy_greatpower_info` to
`300x30` with its own small textures declared in
`interface/country_diplomacy.gfx` (`gfx/interface/diplo_gp_entry_small.tga`,
the small stat icons, and the 16x11 puppet flag). That fits two columns of
eight rows above the country filter buttons (x=30..640, y=52..292) without
covering the country list or the facts panel. The plugin detects the marker in
the active mod and raises the diplomacy limit to 16. The same 16 limit is used
by the diplomacy tab show/hide loop (`FUN_00621C10`), so the extra eight Great
Power panels disappear together with the vanilla eight when another tab (wars,
war justification, crisis) is selected. The country-list rows keep their eight `country_gp` cells in the diplomacy
window and the production window and all other mods stay at the crash-safe
limit of eight unless their own `country_production.gui` opts in.
`IGoR_puir 13.0.5` ships such a marked `interface/country_production.gui`:
sixteen `sort_by_gp`/`sort_by_gpflag` controls and sixteen compact `country_gp`
cells in `investment_country_entry` (25 px pitch, `Arial10_black`), plus
`invest_non_gp_extra_info` at `134x25` so the 4x4 investment grid fits the
original 100 px panel height. With the marker the production display limit rises
to 16 too.

The production/investment view update (`FUN_006F4A00`) walks the whole
`great_powers` vector and looks up each GP panel by index string; it now has a
guarded clamp at `VA 0x006F502E` (`mov [ebp-0x10],edx; mov [ebp-0x1c],eax;
mov [ebp-0x14],ecx`) that caps the loop to the production display limit, so
clicking the build-factory button with more than eight powers never dereferences
a NULL panel (`0x006F50EF`) on a GUI without 16 controls.

`IGoR_puir 13.0.5` also fits all 16 non-GP sphere/opinion tiles in the country
facts sidebar: `diplomacy_non_gp_wrap_count` is `x=4` and
`diplomacy_non_gp_extra_info` is `78x35` (flag `24x17`, opinion, influence and
invest stacked in `Arial10_black`, 16x16 discredited/banned icons below the
flag), keeping the vanilla `GFX_diplo_extra_bg2` background at `37,228`. The 4x4
grid occupies the same `312x140` area as the vanilla 2x4 grid, so the 16 tiles
do not overlap the diplomacy action buttons.

The GP selection dialogs (`GPSelectDiplomacyDialog`, used for actions such as
Ban Great Power's embassy, and the plugin's own GP picker) also iterate the
runtime `great_powers` vector, not `GREAT_NATIONS_COUNT`. With 16 powers the
vanilla `GPSelectOption` grid (4 per row, 2 rows) overlaps the remaining 12
entries in the second row. `IGoR_puir 13.0.5` therefore ships
`interface/diplomacydialog.gui` with a compact `GPSelectOption` (`60x110`) and
8 options per row with a 110 px row offset: 16 entries fit as two rows of
eight inside the 550 px dialog. Each option keeps the country flag (36x26
`GFX_flag_new_medium`), full wrapping country name (`Arial10`), discredited and
banned-embassy icons, opinion and influence values. The extra sprites and
textures are declared in the mod's `interface/country_diplomacy.gfx`.

Setting the option to `0` disables this override and restores
`defines.lua.v2dll.bak` when the optimizer created that backup. If no backup
exists, the mod's define file is left alone. Values `1` through `8` set the
count directly; values above `8` also enable the guarded interface patch.

Set `keep_puppets_when_great_powers=1` to preserve the overlord/satellite
relationship when a subject is promoted to Great Power. The country still gets
Great Power status; the option skips only the native relation-removal branch.
It is off by default and guarded against the analyzed Victoria II 3.04 bytes.
Some game systems may assume Great Powers cannot have an overlord, so test on a
copied save and check diplomacy, wars, and subject behavior. Set it to `0` for
the native behavior.

`block_puppets_from_great_powers` is enabled by default (`1`). When enabled, a
country with an overlord (`country+0xCFC != 0`) is treated like a one-province
country for Great Power eligibility: it cannot be promoted by the economic-list
rebuild or by the vacancy-filling paths. The plugin replaces the three native
`CMP country+0xE4C, 1` sites with guarded calls and validates all three byte
patterns against Victoria II 3.04; if any site differs, none are patched and
native behavior is retained. A subject that is already marked as a Great Power
is demoted on the next economic-list rebuild, matching the existing one-province
handling. Set it to `0` to restore the native behavior. In multiplayer, every
peer should use the same setting. If `keep_puppets_when_great_powers=1` is also
set, the exclusion takes precedence: a subject is never promoted, so the
retention hook has nothing to preserve.

`disable_map_3d_scene_render` is a legacy option name. Set it to `1` to skip the
entire renderer batch pass called from `Render_MapFrame` (VA `0x006596B1` →
`FUN_00999BB0`). Ghidra shows that pass setting an orthographic projection and
submitting renderer batches; the exact mix of map layers/effects in those
batches has not been fully identified. This is **not** camera culling and can
hide content that is in view. Each activation is logged once, then the log
records another summary every 5,000 skipped frames. Set it back to `0` and
restart to restore the native pass.

`loading_screen_throttle` (default `1`) ports the CK2/EU4 3.5 loading-screen
fix to Victoria II. It hooks `CEU3Graphics::ShowBasicLoadText`
(VA `0x007E1210`, `__thiscall` with `RET 0x0C`) and skips the full-screen
clear, background and text redraw when a loading step passes
`bChangePicture = false` and less than `loading_screen_throttle_ms` (default
`50`, clamped to `1..1000`) has elapsed since the previous drawn frame. Steps
that change the background picture always redraw, matching the source patch
("the loading screen no longer redraws for every tiny step, which slowed down
loading"). Set `loading_screen_throttle=0` and restart to retain the native
redraw on every call. The hook validates the entry prologue bytes
(`55 8B EC 83 E4 F8`); if they differ, native behavior is kept. It only affects
the loading screen and does not change game state or multiplayer checksums.

`fast_file_checksum` (default `1`) accelerates the startup "Creating checksum
for all files" pass without changing its result. It installs three guarded
hooks, each keyed to the analyzed Victoria II 3.04/3.05 bytes and falling back
to the native routine when the layout is unexpected:

- `FUN_009DA400` (VA `0x009DA400`, per-file checksum entry) resolves each
  PHYSFS virtual path against the active mod overlay and the game folder, reads
  the physical file directly with Win32, computes the same 16-bit-pair checksum
  as `FUN_009939A0`, and caches the exact 32-bit result per physical path +
  size + last-write-time in `v2dll_checksum_cache.bin` next to the plugin DLL.
- `FUN_009939A0` (VA `0x009939A0`, stream checksum) uses an exact SSE2
  reimplementation, including the `0xFFFF` special cases.
- `FUN_009DA4B0` (VA `0x009DA4B0`, directory walk) enumerates the mod/game
  overlay directly with `FindFirstFileA`, mirroring PHYSFS semantics: exact
  `replace_path` directories are filtered to mod files only, subdirectories of
  replaced paths still fall back to the base game, and case-variant names from
  different mounts are both checksummed.

The cache file is written whenever new entries are computed; delete it to force
a cold pass. The logged checksum is identical to the vanilla calculation
(`192421123` with the test mod), so it stays multiplayer compatible. Set
`fast_file_checksum=0` and restart to retain the native path. On the test
machine the checksum phase dropped from ~10.4 s to ~0.8 s cold and ~0.25 s warm.

`fast_texture_cache` (default `1`) speeds up "Loading Flags", "Initialising
Graphical Map" and "Initialise Graphics" by caching the textures created
through `D3DXCreateTextureFromFileInMemoryEx` (the real export of
`d3dx9_41.dll`, guarded by its `8B FF 55 8B EC` entry bytes). CreatineCore's
`patch.dll` redirects the game's texture call sites to its own wrapper and
forces DXT1 compression; each 2048×2048 `gfx/flags/flagfiles*.tga` atlas
(16.7 MB, 32-bit uncompressed) is therefore re-decoded and re-compressed on
every start, costing ~0.4–0.6 s per atlas. For every cacheable call (managed
pool, no usage/color key/palette, default width/height, `MipLevels` =
`D3DX_FROM_FILE (-3)` or `1`, `Format` = `UNKNOWN (0)` or `DXT1`, input of at
least 256 KiB) the first run stores the exact texture D3DX produced as a `.dds`
file in `v2dll_texture_cache\` next to the plugin DLL, keyed by a hash of the
input bytes plus the call parameters, and keeps the returned `D3DXIMAGE_INFO`
in a `.info` sidecar. Later starts feed that DDS to D3DX with the original
parameters instead of decoding/compressing the source again; the texture
format, pixels, mip chain, pool and the reported `D3DXIMAGE_INFO` (width,
height, depth, mips, source format, resource type and image file format) are
identical to the native path. For the flag atlases
(`gfx/flags/flagfiles*.tga`) a small `alias_*.txt` file keyed by virtual path +
size + mtime lets the file layer serve the cached DDS directly, skipping the
16 MB TGA read and hash. The folder is safe to delete at any time (textures
are re-created on the next start, which is slower once). Set
`fast_texture_cache=0` and restart to retain the native compression path.

`fast_flags_cache` (default `1`) answers `PHYSFS_exists` (RVA `0x721820`) and
`PHYSFS_getLastModTime` (RVA `0x721840`) for paths under `gfx/flags/` without
going through PHYSFS. "Loading Flags" validates every flag atlas by asking
those functions for each flag texture, and the same hundreds of read-only
`gfx/flags/*` paths are checked again for each flag atlas/ideology. Missing
`gfx/flags/*` paths return `0` from `exists` immediately; existing files are
probed directly in the PHYSFS overlay (user folder, mod folder, game folder),
and `getLastModTime` computes the
PHYSFS-compatible timestamp from `GetFileAttributesExA`
(`FileTimeToSystemTime` → `SystemTimeToTzSpecificLocalTime` → `_mktime64`)
with a per-path cache. The results are identical to PHYSFS; the cache is not
used for any other path. Both hooks validate their entry prologues
(`55 8B EC 8B 45 08` and `55 8B EC 83 EC 14`) and keep the native functions
when the bytes differ. Set `fast_flags_cache=0` to disable it.

`fast_file_io` (default `1`) replaces the PHYSFS calls used during loading with
direct Win32 file I/O when the active mount layout is simple (zero or one
active mod folder). It hooks the `patch.dll` PHYSFS wrappers used by the game
(`openRead`, `read`, `close`) and the PHYSFS exports `seek`, `fileLength`,
`flush`, `setBuffer`, `write`, `getRealDir`, `isDirectory`, `exists`, and
`getLastModTime`. Clean relative paths are resolved directly against the
engine's user folder (`Documents\Paradox Interactive\Victoria II`, plus the
`.mod` `user_dir` subfolder when declared), then the active mod folder, then
the game folder — the exact PHYSFS search-path order (`user`, `mod`, `game`).
Each open returns a private handle with a 64 KiB read buffer backed by
`CreateFileA`/`ReadFile`/`SetFilePointerEx`. `getRealDir` is answered from the
most recent open (or a direct attribute probe), avoiding a second overlay scan
per file. Paths that are not simple relative paths, unusual errors, or more
than one active mod fall back to native PHYSFS, so behavior is unchanged. Each
wrapper validates the analyzed bytes and is skipped if they differ. Set
`fast_file_io=0` to disable it.

Probing the user folder first is essential for mods whose map cache lives under
`Documents\Paradox Interactive\Victoria II\<user_dir>\map\cache` (for example
Divergences Expanded, Kaiserreich or TGW): the base game also contains a
placeholder `map/cache/time` (1 byte). If the overlay skipped the user folder,
that placeholder shadowed the real cache timestamp and Victoria II invalidated
the mod's map cache on every start, showing "Calculating paths..." and
"Creating texture for Quad N" and rebuilding `all_quads.bin`/`quad_textures`
each time. With the user folder first, the cache is reused like the native
game does: the first launch of a mod without a shipped `map/cache` builds it
once, and every later launch skips `Quad creation`/path calculation and loads
directly. All plugin caches (`v2dll_texture_cache`, `v2dll_checksum_cache.bin`)
are shared across mods and keyed by content or physical path, so switching mods
reuses them automatically.

`fast_startup` (default `1`) removes two fixed startup delays: the CPU speed
benchmark `FUN_009D80A0` (RVA `0x5D80A0`, a busy-wait of about one second whose
only effect is the `CPU speed: N MHz` log line) is replaced by a stub returning
`2400`, and the immediate of the `Sleep(1000)` call at RVA `0x57CAB8`
(`68 E8 03 00 00 FF 15 ...`) is changed to `200` ms. Both changes are guarded
(entry prologue `55 8B EC 83 E4 F8` and the call-site bytes; if they differ,
the native code runs). Neither affects the game state or checksum. Set
`fast_startup=0` to disable it.

On the test machine (Victoria II 3.05 + `Trail of Khans papusversion`, same
warm conditions), the boot phases dropped to: "before app init" ~0.95–1.05 s
(was ~2.75 s), "Loading .gfx files" ~0.9–1.1 s, "Initialise Graphics" ~1.9 s,
"Loading History Database" ~0.55–0.70 s (was ~2.3–4.2 s), "Loading Flags"
~0.37–0.40 s (was ~6.7–8.7 s), "Initialising Graphical Map" ~2.8–3.0 s (was
~5.2–7.7 s) and Total loadtime ~11.5–12.1 s (was 47–61 s unmodified, ~28 s
with only `fast_file_checksum`). The checksum written to `setup.log` is still
`V2 v3.04 + CreatineCore MTK v6.45 (LULV) 192421123`. The generated texture
cache is ~180 files (~125–130 MB) and can be deleted at any time; the first
start after deleting it takes ~18.7 s because the DDS files and aliases are
rebuilt.

Other mods tested with the same DLL (warm launches, cache generated once):
Divergences Expanded 2.7 ~16.5–20.2 s (checksum `JPKQ 1822854835`, identical
to native; first launch without map cache ~52.8 s, native ~72.9 s),
Kaiserreich ~18.9–19.6 s (`EAJI 536243140`), TGW 1.6 MP ~16.2 s
(`MGHO -424441562`; first launch ~65 s). In all of them the second and later
launches skip `Quad creation`, `calculate paths` drops to ~0 and the map cache
files are not rewritten (only `map/cache/map.bin` and `map/cache/time`, as in
the native game). Timings vary with background load on the test machine; an
interleaved A/B run of Trail with the previous and new builds showed no
regression.

Set `event_scan_interval_days=4` to test scanning country events every four
days and province events every four days, instead of alternating branches every
two days. The plugin adjusts the event MTTH mode multipliers along with the
schedule, preserving their approximate average probability. This reduces event
candidate scans, but some events without MTTH can fire later (up to two extra
days) and random-number consumption/order changes. Keep `2` for vanilla
behavior. In multiplayer, every peer must use the same setting. This option is
guarded against the analyzed Victoria II 3.04 instruction bytes; if they differ,
the plugin leaves the native schedule intact.

This does not reduce the number of decisions. The available profiling/reverse
engineering evidence places decision work mainly in script loading and in
building/evaluating the political decision list when that UI is used; it does
not show a full decision scan every day. Disabling or caching decisions without
following their UI invalidation and trigger dependencies could show stale or
incorrect choices, so this option only changes the confirmed daily event scan.

If a mod adds many cultures, set `prefetch_pop_reset_chain=1` to test a cache
prefetch in the measured linked-pop reset pass (`FUN_004B9C60` →
`FUN_0095EBF0`). More cultures do not by themselves prove a culture-count loop;
they can split populations into more culture-specific pops, increasing the
number of pop objects walked. The option prefetches the next pop and cache lines
the native reset routine writes, plus the cache line containing the pop's
culture (`+0x6C`) and religion (`+0x70`) pointers. It does not change pop values,
cultures, or update timing. It is off by default because prefetching can also
increase cache traffic; compare the same save and turn it back to `0` if there
is no improvement. The hook checks original call bytes and otherwise leaves the
native traversal intact.

The culture/religion update still runs on the game's simulation thread. This
plugin does not move it to logical processor 2: changing affinity would pin the
same thread, not run the update in parallel, and splitting it risks races in
shared pop and country state. `render_thread_core=2` affects only rendering.

The plugin reads these environment variables when `V2Mod_Init` runs:

| Variable | Effect |
|---|---|
| `V2DLL_PREFETCH_RELATION_HOTSPOTS=1` | Enables the optional relation and country-pair cache prefetch hooks. |
| `V2DLL_PREFETCH_LIVING_COUNTRIES_ONLY=1` | With relation prefetch enabled, skips the plugin's speculative relation prefetch for countries whose province vector is empty. Defaults off. |
| `V2DLL_PROFILE_COUNTRY_DAILY=1` | Reports `Country_DailyUpdate` timing windows to the plugin log. |

If the province-vector layout cannot be read safely, skip options fail open
(the native routine runs); the living-only prefetch option also performs its
prefetch as usual.

These switches are experimental performance options. Compare daily tick times
with the same save and speed setting before and after enabling them.

## Hotjoin (late-join) - estado actual
- Host: al detectar una conexion entrante en partida, pausa, guarda, sirve el save por TCP y muestra en el lobby la fila del invitado (bandera rebelde gris). Cuando el cliente elige pais la bandera se actualiza a ese pais en gris; solo cuando el cliente entra de verdad al lobby (CPlayerConnected nativo, conexion nueva real) la bandera pasa a clara y se habilita START.
- hotjoin_auto_resume=0 por defecto: el host pulsa START manualmente. El gate START bloquea hasta que el invitado tiene pais y ha llegado al lobby (bandera clara).
- Cliente: carga el save en la pantalla de seleccion, elige pais, entra automaticamente al lobby de la partida creando su propia sesion nativa (conexion real al host, sin simular la conexion), marca sus filas como arrived (banderas claras) y envia CPlayerConnected. El host conserva la fila/nodo del invitado durante la transicion (se ignora el leave transitorio del lobby frontend).
- Se sincronizan las banderas humanas (app+0xAEC: pais del host=1, pais del invitado=2) y se elimina el nodo de jugador obsoleto del frontend en el cliente.
- Header de transferencia de save (64 bytes, V2HJ) con identidad del host (id, pais, tag, nombre) para anadir al host al player list del cliente.

## Hotjoin - iteracion final (kick/ban, OOS, IA, lobby)
- Tab: dos botones por fila solo en el host y solo en filas ajenas: v2dll_kick (desconecta sin banear; llama a net vtable+0x40) y v2dll_ban (anade a la lista de baneados con FUN_009B1100 y luego desconecta). Las filas se emparejan con su jugador por el nombre mostrado (name/name_label), no por orden.
- El contador y cola de la lista de jugadores (app+0x1C/+0x20) se mantienen al anadir el nodo del host en el cliente y al borrar el nodo obsoleto del frontend.
- OOS: se descarta el aviso falso "(not checked)" cuando un vector solo tiene los 2 elementos del juego; al pulsar START y al entrar el cliente al lobby se reinicia el RNG global de forma determinista (semilla derivada de la fecha del mundo) en ambos lados.
- Control humano: ademas de marcar human[country], se elimina el objeto IA del pais controlado por humano usando la misma secuencia nativa (erase del vector world+0xA4, destructor y free, +0x208=0).
- El lobby del host se vuelve a mostrar periodicamente mientras el flujo hotjoin esta activo.

## Hotjoin - reapertura real del lobby y chat
- El lobby del host en partida se reabre con la misma rutina nativa que usa el juego al abrir el lobby: FUN_00694CA0 (RVA 0x294CA0) sobre el CIngameLobby (habilita background, muestra el lobby por CLobbyInterface +0x2C y enfoca lobby_chat_edit), ademas del show periodico mientras el flujo esta activo.
- Se dejo de forzar app+0x60 cada frame: ese byte es el flag de refresco de UI que CGame::Update consume cerrando/reconstruyendo la ventana de chat (FUN_00651300/FUN_0064F850). Forzarlo impedia cerrar el chat con Tab en partidas hotjoin; ahora el toggle nativo de Tab (abrir/cerrar) funciona.
- Si CStartGame::Execute falla momentaneamente en el cliente, se reintenta la entrada al lobby; y el host ya no cancela el flujo por la desaparicion breve del nodo del invitado despues de elegir pais.

## Hotjoin - kick/ban en lobby y reingreso
- ingamelobby.gui anade v2dll_ban junto a button_kick. El button_kick nativo del lobby ahora ejecuta KICK sin banear (interceptado en FUN_007746F0), el nuevo v2dll_ban banea (lista FUN_009B1100 + desconexion). En Tab siguen los dos botones.
- El host puede pulsar START aunque el invitado ya no este (tras kick/desconexion) si ya habia llegado al lobby (bandera clara); el flujo solo se cancela automaticamente si el invitado aun estaba en gris/sin llegar.
- El lobby del host se reabre con FUN_00694CA0 tambien periodicamente durante el flujo activo.

## Hotjoin - kick/ban nativo del lobby de partida
- El boton nativo button_kick del lobby de partida (FUN_00698660 -> FUN_00696360) ahora ejecuta KICK: se engancha FUN_00696360 (RVA 0x296360) y se salta solo la llamada a FUN_009B1100 (lista de baneados) mediante el hook de RVA 0x5B1100; el resto (quitar fila, desconectar con net vtable+0x40, avisos de salida) sigue siendo nativo.
- El boton nuevo v2dll_ban de ingamelobby.gui ejecuta la misma rutina nativa con el baneo activado.
- Si se expulsa a un invitado antes de que llegue (bandera gris), el flujo hotjoin se cancela y el host puede continuar/START; si ya habia llegado, el gate de START permite iniciar aunque el invitado ya no este.
- Se quito la reapertura periodica de FUN_00694CA0 para no interferir con los clics del lobby; se llama una sola vez al iniciar el flujo.
