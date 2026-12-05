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

## Install

Copy `Comic_dll.dll` to:

```
<Victoria 2>\z_CreatineCore\dll_Submods\Comic_dll.dll
```

CreatineCore loads every DLL in that folder at startup. The first load
creates `Comic_dll.ini` next to the DLL; edit it and restart the game.

To disable the submod, rename the DLL (`Comic_dll.dll.off`) or move it out
of `dll_Submods`.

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
