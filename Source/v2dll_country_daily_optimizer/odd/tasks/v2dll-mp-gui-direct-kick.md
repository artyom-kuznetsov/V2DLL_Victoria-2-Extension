# v2dll multiplayer GUI / direct join / host kick

Objective: make the room-password GUI independent of the mod, accept DNS names in
the direct-IP field, list configured direct hosts, and keep kick host-only.
Branch: n/a (untracked project inside V2DLL_Victoria-2-Extension).
Runner: MSVC v143 on Windows (the user builds the DLL there).

## Specs

S1. The lobby room-password field used to host must come from a separate
`interface/password.gui` file so a mod that replaces `temp_frontend.gui` cannot
remove it. The field must still feed the LAN beacon password hash.

S2. The direct-IP join dialog must accept a host name such as
`machetechad.ddns.net` (resolve it to IPv4) as well as a numeric IPv4 address.
It must not show "Enter a valid IPv4 address" for a valid host name, and a
resolution failure must be reported as such.

S3. A host listed under `[Direct] servers=` (or `server1=`...) must appear in
the multiplayer server list when it is hosting, including when the host uses a
mod with its own `temp_frontend.gui`.

S4. A client must not be able to kick players from the pre-start lobby or the
in-game Tab panel. Only the host (session role 1) may kick. The native lobby
kick entry must be blocked at click time too, not only hidden.

## Tasks

| ID | Specs | Route | Status | Evidence |
|----|-------|-------|--------|----------|
| T1 | S1 | inline | done | `interface/password.gui`, `LanPasswordWindow*`, `CreatePasswordWindow` |
| T2 | S2 | inline | done | `ResolveDirectHost`, `InvokeDirectJoin` |
| T3 | S1,S3 | inline | done | beacon no longer waits for a password field; overlay feeds hash |
| T4 | S4 | inline | done | lobby byte fix + `v2dll_NativeKickHostGuard` |
| T5 | all | inline | done | source review; user builds with MSVC v143 |
| T6 | S1,S3 | inline | done | ensure game temp_frontend.gui has the field, replace the mod copy; password.gui + Windows prompt fallbacks |

## Log

L1 (user, verbatim):
"en el proyecto que esta en /home/maxioten/Proyectos/V2DLL_Victoria-2-Extension/v2dll_country_daily_optimizer/ hace que el gui lo que meta el pasword sea un archivo separado .gui que sea password.gui para que funcione sin importar el mod porque si no sale [Unable to verify room password] (aclarar que tanpoco salen la lista de servidores si el mod tiene su propio temp_frontend.gui por eso tiene que ser uno nuevo) aparte no puedo poner ip directa que no sea numerica porque sale [Enter a valid IPv4 address] arreglalo porque deberia funcionar y aparte aunque ponga una ip aca [Direct servers=] no aparece en la lista de servidores aparte y por ultimo puedo kickear jugadores si siendo yo no el hoster"

- L2: Root causes found: (a) the host read `v2dll_password` only from the
  mod-overridable `temp_frontend.gui`; without it `g_lanHostPasswordReady` stayed
  false and `LanScanSendBeacon` returned early, so clients could not verify the
  room and direct hosts were never listed. (b) The direct gate required
  `InetPtonA`. (c) `FUN_00693D20` hides `button_kick` when `entry+0x28 != 0`;
  the old hook zeroed it on clients, which kept the button visible.
- L6: `local_config`/mod INI detection fixed. `LoadTextOptions` now resolves
  the active mod from `CSettings`/`-mod=` and reads
  `<game>\mod\<mod>\v2dll_country_daily_optimizer.ini`; `api->modFolder` is the
  submod directory. When the mod has no INI, `local_config` is read from the
  local INI, so `local_config=0` creates/uses the mod INI instead of always
  using the local one. `great_nations_count_override` and the rehost save
  fallback also use the active mod path.
- L4: The report from a mod with its own `temp_frontend.gui` showed no field:
  the overlay file was not loaded. `V2Mod_Init` now writes the embedded
  `password.gui` into `<game>\interface` and `<game>\<mod>\interface` when it is
  missing, and if the GUI list was already read a Windows "Room password
  (empty = none)" prompt is shown when the Host dialog opens (title/button
  check avoids prompting while renaming the player).
- L5: The user explicitly requested that the mod's `temp_frontend.gui` be
  replaced with the game copy. The plugin merges the two controls into the
  game copy first, then scans every folder under `<game>\mod` and replaces
  each `interface/temp_frontend.gui` that lacks the field, backing up the mod
  file as `.v2dll.bak`. Scanning all mods avoids relying on the active mod
  name: `api->modFolder` is the submod directory in the CreatineCore loader.
  A first-frontend retry covers CSettings not being readable during
  `V2Mod_Init`; the next launch loads the replaced files.
- L3: The user compiles the DLL on a Windows PC with the existing MSVC v143
  project. The temporary Linux cross-build was only a local verification aid and
  was removed; the source keeps the original MSVC inline asm, `__declspec(thread)`
  cache, STL config and `Release/v2dll_mod.dll`. `password.gui` was copied to the
  live `interface/` folders and the build template.
