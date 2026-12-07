#!/usr/bin/env python3
"""Install Comic_dll's standalone GUI and assets.

The interface no longer lives inside topbar.gui: `Comic_dll.gui` is a
standalone file that the DLL creates by window name. Any previous
COMIC_DLL block is removed from the existing topbar files, with a backup.
"""
import argparse
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MOD_FILES = ROOT / "mod_files"
BEGIN = "# COMIC_DLL BEGIN"
END = "# COMIC_DLL END"


def read(path):
    return path.read_bytes().decode("latin-1")


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("latin-1"))


def strip_block(text):
    pattern = re.compile(
        r"\n?[ \t]*" + re.escape(BEGIN) + r".*?" + re.escape(END) + r"[^\n]*\n?",
        re.DOTALL,
    )
    return pattern.sub("", text)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", default="/home/maxioten/Downloads/Victoria 2 3.05")
    parser.add_argument("--mod", default=None, help="mod folder name, e.g. 'mod_comico'")
    parser.add_argument("--target", default=None,
                        help="absolute folder to install into (mod root)")
    parser.add_argument("--dll", default=None, help="optional built Comic_dll.dll to install")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()

    game = Path(args.game)
    if not game.is_dir():
        raise SystemExit(f"game folder not found: {game}")

    if args.target:
        target = Path(args.target)
        if not target.is_dir():
            raise SystemExit(f"target folder not found: {target}")
    elif args.mod:
        target = game / "mod" / args.mod
        if not target.is_dir():
            raise SystemExit(f"mod folder not found: {target}")
    else:
        target = game

    actions = []
    actions.append((MOD_FILES / "interface" / "Comic_dll.gui",
                    target / "interface" / "Comic_dll.gui"))
    actions.append((MOD_FILES / "interface" / "Comic_dll.gfx",
                    target / "interface" / "Comic_dll.gfx"))
    map_ids = MOD_FILES / "data" / "comic_map_ids.bin"
    if map_ids.exists():
        actions.append((map_ids, game / "z_CreatineCore" / "dll_Submods" /
                        "comic_map_ids.bin"))
        actions.append((map_ids, target / "comic_map_ids.bin"))
    for art in sorted((MOD_FILES / "gfx" / "interface").glob("*.tga")):
        actions.append((art, target / "gfx" / "interface" / art.name))
    for csv_file in sorted((MOD_FILES / "localisation").glob("*.csv")):
        actions.append((csv_file, target / "localisation" / csv_file.name))
    if args.dll:
        dll = Path(args.dll)
        if not dll.exists():
            raise SystemExit(f"DLL not found: {dll}")
        actions.append((dll, game / "z_CreatineCore" / "dll_Submods" / "Comic_dll.dll"))

    # Remove the old topbar injection from every topbar that could still carry
    # it: the target mod (root and interface) and the base game.
    topbars = [
        target / "topbar.gui",
        target / "interface" / "topbar.gui",
        game / "interface" / "topbar.gui",
    ]
    seen = set()
    topbar_updates = []
    for path in topbars:
        if not path.exists() or path in seen:
            continue
        seen.add(path)
        text = read(path)
        if BEGIN not in text:
            continue
        topbar_updates.append((path, strip_block(text)))

    print(f"game:   {game}")
    print(f"target: {target}")
    for path, text in topbar_updates:
        print(f"strip:  {path} ({len(read(path))} -> {len(text)} bytes)")
    for source, destination in actions:
        print(f"copy:   {source} -> {destination}")

    if args.dry_run:
        print("dry run: nothing written")
        return 0

    for path, text in topbar_updates:
        backup = path.with_suffix(path.suffix + ".comic_backup")
        if not backup.exists():
            shutil.copy2(path, backup)
            print(f"backup: {backup}")
        write(path, text)
    for source, destination in actions:
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)
    print("installed. The standalone Comic_dll.gui is ready; restart the game.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
