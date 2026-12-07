# Comic_dll

Standalone CreatineCore submod DLL for the German Confederation congress.

Status: **loadable skeleton**. It validates the `V2ModAPI`, reads
`Comic_dll.ini` next to the DLL, and logs its configuration. The round
button and the congress window are not bound yet. The vote logic and the
configuration parser are implemented and covered by host tests.

## Build

Open `Comic_dll.vcxproj` in Visual Studio (x86/Win32, Release) and build.
Output: `Comic_dll.dll`. The project uses the same `V2ModAPI` contract and
`/MT` runtime as CreatineCore's other submods.

`V2ModAPI.h` is a copy of `Source/V2/V2/V2ModAPI.h`; keep it identical when
CreatineCore's API changes.

## Hotkey and diagnostics

- **Ctrl+Alt+G** opens or closes the congress window while in game. It is a
  fallback for a missing or hidden round button; the window still has to
  exist, which means the fragment must be installed in the *active*
  `topbar.gui`.
- The round button lives in its own `comic_tab` window at `(8,140)`, below
  the flag/date/country-info area. A window can be hidden by the DLL even
  though a bare button cannot. A direct `comic_open_direct` control at the
  same position is a rendering fallback.
- **Culture visibility:** the DLL reads the player's primary culture
  (`CCountry+0xE64`) and compares it with the configured cultures resolved
  through the engine culture map. With the default `north_german south_german`,
  the button hides for France, the UK, etc. and stays for Austria, Prussia and
  the German states. The check runs every frame; switching country or loading
  a save updates it. Until the DLL is built and loaded, the `.gui` alone shows
  the button for every country.
- With `0.2.0` the CreatineCore log should contain lines such as:

```
Comic_dll: version 0.2.0 loaded
Comic_dll: UI: installing UI hooks
Comic_dll: UI: topbar-call: hook installed
Comic_dll: UI: topbar=... window=... tab=... open=... congress=... close=...
Comic_dll: UI: frame pump active; hotkey Ctrl+Alt+G
```

If `congress=00000000`, the fragment is not in the topbar that the running
mod loads. Re-run the installer against the correct mod after closing the
game.

## Install

Copy `Comic_dll.dll` to:

```
<Victoria 2>\z_CreatineCore\dll_Submods\Comic_dll.dll
```

CreatineCore loads every DLL in that folder at startup. The first load
creates `Comic_dll.ini` next to the DLL; edit it and restart the game.

To disable the submod, rename the DLL (`Comic_dll.dll.off`) or move it out
of `dll_Submods`.

## Interface assets

`mod_files/` holds the mod-side files:

```
mod_files/interface/Comic_dll.gfx          # sprite definitions
mod_files/interface/Comic_dll.gui.fragment # injected into topbar.gui
mod_files/localisation/comic_dll.csv       # comic_* text keys
mod_files/gfx/interface/comic_*.tga        # button, window, map, rows, emblem
```

The static labels use localisation keys (`comic_title`, `comic_members_label`,
and so on); the button is pure art and needs no text key. The installer copies
the CSV to the mod's `localisation/` folder.

Regenerate the art from the installed game (read-only):

```
python3 tools/gen_assets.py --game "/path/to/Victoria 2"
```

Install the assets into a mod (the game must be closed):

```
python3 tools/install.py --mod "The Siege of La Rochelle" --dry-run
python3 tools/install.py --mod "The Siege of La Rochelle"
```

The installer:

- copies `Comic_dll.gfx` and the `.tga` files into the mod;
- inserts the fragment at the end of the `topbar` window in
  `interface/topbar.gui`;
- backs up the original as `topbar.gui.comic_backup`;
- replaces its own previous block on later runs (idempotent).

The fragment is not a standalone window. The engine only creates windows
that a native window builds, so the button and the congress window are
children of `topbar`. Without the DLL, the window stays off-screen and the
button is inert.

The current map asset is a static 1836 political map generated from
`map/provinces.bmp`, `map/definition.csv`, and `history/provinces`. It
includes Austria and Bohemia. Live province recolouring is a later task.

## Configuration

```ini
[Comic]
log = 1
german_cultures = north_german south_german
default_leader = AUS
button_x = 8
button_y = 101
```

`german_cultures` decides which primary cultures count as German. The
engine's `germanic` group also contains `ashkenazi`; the default list keeps
only the two German sub-cultures. A mod that adds its own German culture can
add it here.

## Host tests

The pure logic has no Windows dependency:

```
make test
```

Expected:

```
comic_core_tests: ALL OK
comic_config_tests: ALL OK
```

## Feature document

`odd/tasks/comic-german-confederation.md` holds the specs, tasks, and log.


## Live map

`comic_map_ids.bin` (250x230 little-endian uint16 province IDs) is generated
by `tools/gen_assets.py` and copied next to `Comic_dll.dll`. `comic_map.cpp`
loads it, reads the live province controller (`CProvince+0x134`, owner fallback),
the controller tag and its primary culture, and paints an A8R8G8B8 texture over the `comic_map` icon
inside the native ordered GUI pass. The texture is rebuilt at most every
500 ms while the congress is open:

- German controller -> that country's tag colour;
- non-German controller -> neutral land (the province stops looking German);
- province border -> dark line;
- sea/padding -> transparent, the static parchment/sea shows through.

The overlay is drawn after the map icon. The ordered-entity callback receives
the icon's entity at `CIcon+0x94`, not the CIcon control itself; compare that
entity and use it as the owner-chain start. This makes the overlay follow a
dragged window. The ordered-entity hook is at
`0x599F22` (resume `0x599F29`) and the static TGA remains the background.

The standalone windows are created from `interface/Comic_dll.gui` through the
CEU3Gui factory (`context+0x34` registry, vtable slot 11 = `0x5A38F0`). The
factory context is tried on the topbar window, the topbar object, the active
idler (`world+0xB24`) and the app object. If none yields the `0xA08A44`
context, `install.py` also injects a topbar fallback block and the DLL prefers
it, so the button is always visible; the standalone `.gui` stays for the
factory path. The installer prints both paths.


## Button interaction

The topbar/native button observer is shared with other interface controls, so
any click used to invoke Close. The DLL no longer subscribes the native
observers; it polls only the visual round-button rect (the `comic_tab` window)
and the close-X rect. Other interface buttons do nothing. The tab rect uses
the window inner at `+0x494`; the close control uses the entity at `+0x94`.
