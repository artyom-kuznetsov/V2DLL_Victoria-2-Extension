# Comic_dll — German Confederation congress

Objective: a new standalone submod DLL `Source/Comic_dll` (Win32, loaded through CreatineCore `V2ModAPI`) that adds a round button below the flag bar for German-culture countries and a German Confederation congress window with a leadership vote.
Branch: `feat/comic-german-confederation` (create before the first source commit).
Delivery strategy: `ask-on-risk`; work-unit commits on the feature branch, small slices.
Test runner: MSVC Win32 Release for the DLL (Windows); host-runnable pure-logic tests with `g++` on Linux where the code has no Win32 dependency; in-game acceptance by the user.

## Specs

S1 — New DLL. Create a new DLL project at `Source/Comic_dll` producing `Comic_dll.dll`. It is an independent submod DLL, loaded by CreatineCore through the `V2ModAPI`/`V2Mod_Init` contract (same shape as `Source/V2/V2/V2Mod_Template.cpp`). It must load even when the mod-side GUI assets are absent, log that condition, and disable its UI gracefully.

S2 — Round placeholder button. Add a new round button below the flag bar in the in-game top-left country UI. The button is a placeholder for now: it has no final art and no final tooltip. It must be visible only when the player's country has a German culture (by default primary culture `north_german` or `south_german`; the list is configurable so a mod that adds another German sub-culture can opt in). For any other country it must be hidden, including after switching countries or loading a save. `ashkenazi` belongs to the engine's `germanic` group but is not a German state by default.

S3 — Congress window. Clicking the button opens a new interface modeled on the supplied reference: title `DEUTSCHER BUND - VERFASSUNGSKONGRESS`, a map panel, member totals, a member list with country flags, and a vote panel. The window must close cleanly (close button, same button again, Escape where the engine allows it, and when the player country stops being German). It must not block the map or the rest of the game when closed.

S4 — Membership. Member states are the countries whose primary culture is German by the S2 list. Candidate leaders are the member states that are Great Powers in the current game state. Austria is the default leader. If Austria is not a candidate, the default falls back to the strongest German Great Power (Prussia first when eligible); if there is no German Great Power, the vote is unavailable and the window says so. Vanilla data evidence: `history/countries/AUS - Austria.txt` primary culture `south_german`; `PRU - Prussia.txt` primary culture `north_german`; both belong to `germanic` in `common/cultures.txt`. Vanilla 1836 has 30 tags with a `germanic` primary culture; the default German list is `north_german south_german`, which excludes `ashkenazi` (Israel) while keeping Austria, Prussia, and the small German states.

S5 — Voting. The player can cast one vote for one candidate. Every AI member casts one vote. AI votes follow relations and sphere: a member inside a candidate's sphere votes for that candidate; otherwise it votes for the candidate with the better bilateral opinion/relations; ties and missing data fall back to the default leader (Austria when eligible). The window shows each member's vote and the tally, and the candidate with the most votes becomes leader. A tie is resolved in favor of the default leader. One vote per country; the player's vote is visible and can be changed before the final result, in a first slice the result can be recomputed on demand.

S6 — Map panel. The map shows the German lands, including Austria and Bohemia (Austria must not be omitted). It reflects the current game state: at minimum Austria and Bohemia are always drawn as part of the German lands, member states are highlighted, and the highlight follows membership changes as the game advances. A true province-level live political map (borders/owners changing) is a separate rendering task; the first slice may use a static base map plus state-driven highlight overlays, clearly labeled as an assumption until the dynamic map is verified.

S7 — Safety. No crash when a control, flag, sprite, country, or culture is missing. Do not write engine state directly from the UI. If a game-changing effect is added, it must go through a synchronized engine path (command/decision) rather than a raw memory write; until then the vote is informational and persisted only as UI state. The DLL must not affect non-German countries or the base game.

S8 — Install and docs. Provide the mod-side assets (`.gui`/`.gfx`/localisation) and an installer or exact copy instructions for the active mod; document how to build, install, enable and disable the DLL. The DLL logs its version and whether its UI bound successfully. Assets must be reversible without touching the player's saves.

## Tasks

| ID | Spec | Route | Status | Commit / evidence |
| --- | --- | --- | --- | --- |
| T1 | S1, S8 | inline | skeleton done; Windows build pending | `Source/Comic_dll/Comic_dll.vcxproj`, `comic_dll.cpp`, `README.md`; loads via `V2Mod_Init`, reads/creates `Comic_dll.ini`, logs version |
| T2 | S2 | inline | GUI asset + installer + tab window done; DLL visibility/click pending | `mod_files/interface/Comic_dll.gui.fragment` (`comic_tab` at 8,101 with `comic_open`), `comic_button_round.tga`, `tools/install.py` |
| T3 | S3 | inline | window layout + art + open/close + hotkey implemented; Windows build/test pending | `comic_congress` window, `comic_ui.cpp` (topbar build hook, frame pump, Ctrl+Alt+G), `comic_window.tga` |
| T4 | S4 | inline | pending | Member discovery, candidate discovery, default leader |
| T5 | S5 | inline | core done, host tests pass; engine/UI integration pending | `Source/Comic_dll/comic_core.{h,cpp}`; 10 host checks pass via `make test` (sphere, relations, tie/default, self-vote, player override, provisional, no candidates, one vote each) |
| T6 | S5, S3 | inline | vote controls in the fragment; DLL binding pending | 12 member rows, pager, 4 candidate buttons, leader/member/status text boxes |
| T7 | S6 | inline | static map done (Austria + Bohemia); live map pending | `comic_map_germany.tga` generated from `provinces.bmp` + `definition.csv` + 1836 history; 250x230, sea/land/borders |
| T8 | S8 | inline | installer + docs done; Windows DLL copy pending | `tools/install.py` (idempotent injection, backup), `tools/gen_assets.py`, README |

## Log

L1 (user, verbatim):
> vamos a crear un mecanica para la dll pero va ser una nueva dll que estara en Source que se llame Comic_dll con interface nueva que con un nuevo boton redondo que por ahora sera un placeholder que esta abajo de las baderas aqui [Image 1] solo salga a paises de cultura alemana y que abra una nueva interface parecida a esta [Image 2] con un sistema de voto de la Confederacion alemana donde podes votar a los paises alemanas que sean grandes potencia para ser lider de la confedracion germanica por defecto sera Austria, que la ai vote en funcion a las relaciones y de que esfera esta

L2 (user, verbatim):
> te voy a mostrar un mejor ejemplo de como se tiene que ver la interface [Image 1] en este mapa falta austria que se muestre la parte alemana osea austria y bohemia y que el mapa se vaya actualizando mientras avanza la partida

L3 (agent, 2026-12-05): repository and game install mapped at a first level. Active development target is `${repo}/Source/Comic_dll`; reference UI is a mockup from outside the engine, so visual fidelity is bounded by the engine's GUI capabilities. Assumption A1: first slice uses a static Germany base map with Austria and Bohemia plus membership highlights; province-level dynamic borders need custom D3D rendering and are tracked as T7. Assumption A2: vote state is UI/session state until a synchronized engine command path is proven; no raw engine writes.

L4 (agent, 2026-12-05): vanilla culture group key is `germanic`; Austria is `south_german`, Prussia is `north_german`, and the group also contains `ashkenazi`. Specs S2/S4 updated to default German membership to `north_german`/`south_german`. Engram mirror pending: the Engram server resolves the session cwd as `/home/maxioten` and refuses the project write as ambiguous; local feature document is authoritative.

L5 (agent, 2026-12-05): map asset path validated outside the game. A throwaway Python render from `map/provinces.bmp` + `map/definition.csv` + `history/provinces` produced a readable 692x602 flat political map of Germany with Austria, Bohemia, and Prussia visible. Country colors were not loaded in the first preview (fallback palette), so the final asset generator must read the running mod's country colors. This makes the static base map for S6 a data-generation task, not new engine rendering; live province changes remain the T7 renderer task.

L6 (agent, 2026-12-05): started the feature branch `feat/comic-german-confederation`. Implemented the pure vote core and its host tests in `Source/Comic_dll`; `make test` prints `comic_core_tests: ALL OK` (10 checks). Assumption A4: a candidate country votes for itself; the player's own vote always overrides AI. The core returns an abstention for the player until the player votes and marks the result `provisional`.

L7 (agent, 2026-12-05): added the loadable DLL skeleton (`Comic_dll.vcxproj`, `comic_dll.cpp`, `V2ModAPI.h` copy), the INI config parser with host tests (`comic_config_tests: ALL OK`, 6 cases), and the install/readme. The DLL reads/creates `Comic_dll.ini` next to itself, logs version and config, and binds no UI yet. The project XML validates. Windows compilation and in-game load are not yet observed on this Linux host; the user must build the Win32 project.

L8 (agent, 2026-12-05): created the mod-side interface files. `tools/gen_assets.py` generated `comic_button_round.tga` (3 frames), `comic_window.tga` (560x520), `comic_map_germany.tga` (250x230, Austria and Bohemia included), `comic_row.tga` (3 frames), and `comic_emblem.tga` from the installed game data. `Comic_dll.gfx` defines the sprites. `Comic_dll.gui.fragment` injects a direct `comic_open` button at (8,101) and a `comic_congress` child window (560x520, off-screen) with title, map, totals, 12 member rows, pager, 4 candidate buttons, and vote status. `tools/install.py` copies the assets and injects the fragment into the named `topbar` window; it backs up `topbar.gui`, is idempotent (12,081-byte addition once), and passed a dry run against `mod/The Siege of La Rochelle`. The fragment brace balance is 0 and the injected block stays inside the topbar window. Nothing was installed into the game and the window was not tested in game. The DLL does not bind the button/window yet; until it does, the button is visible for every country and inert.

L9 (agent, 2026-12-05): user reports the round button does not appear below the topbar country info and asks for a hotkey fallback. Changes: the button now lives in its own `comic_tab` window at (8,101) (a window can be hidden; a bare button cannot), and `comic_ui.cpp` implements native UI glue: it chains the topbar build call (0x30D090) and vtable (0xA113D0), chains the frame-pump call (0x285727), finds `comic_tab`, `comic_open`, `comic_congress`, and `comic_close`, binds the open/close click observers, and toggles the congress with Ctrl+Alt+G. The window is centered from the screen metrics and the status line is set to the hotkey hint. Version 0.2.0. The code is not compiled or tested in game on this Linux host; the user must build the Win32 project. The UI log now prints the topbar/window/control pointers and explicitly says when `comic_congress` is missing, which distinguishes a missing fragment from a hidden button.
