#!/usr/bin/env python3
"""Install Comic_dll's GUI, assets and topbar block.

The button and the congress are injected into the mod's `interface/topbar.gui`
as `comic_tab`/`comic_congress` windows, so the game creates them as part of
the topbar. `Comic_dll.gui` stays installed as a standalone fallback for the
DLL. Any previous COMIC_DLL block is replaced, with a backup of the topbar.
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


def find_matching_brace(text, opening):
    depth = 0
    in_string = False
    in_comment = False
    index = opening
    while index < len(text):
        char = text[index]
        if in_comment:
            if char == "\n":
                in_comment = False
        elif in_string:
            if char == "\\":
                index += 2
                continue
            if char == '"':
                in_string = False
        elif char == "#":
            in_comment = True
        elif char == '"':
            in_string = True
        elif char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return index
        index += 1
    return -1


def topbar_window(text):
    for match in re.finditer(r"windowType\s*=\s*\{", text):
        opening = text.find("{", match.start())
        closing = find_matching_brace(text, opening)
        if closing < 0:
            continue
        if re.search(r'name\s*=\s*"topbar"', text[opening:closing + 1]):
            return opening, closing
    return None, None


def inject_block(text, fragment):
    text = strip_block(text)
    opening, closing = topbar_window(text)
    if opening is None:
        return text
    block = f"\n\t{BEGIN}\n{fragment.rstrip()}\n\t{END}\n"
    return text[:closing] + block + text[closing:]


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
        if art.name == "comic_map_germany.tga":
            continue
        actions.append((art, target / "gfx" / "interface" / art.name))
    for csv_file in sorted((MOD_FILES / "localisation").glob("*.csv")):
        actions.append((csv_file, target / "localisation" / csv_file.name))
    if args.dll:
        dll = Path(args.dll)
        if not dll.exists():
            raise SystemExit(f"DLL not found: {dll}")
        actions.append((dll, game / "z_CreatineCore" / "dll_Submods" / "Comic_dll.dll"))

    fragment = read(MOD_FILES / "interface" / "Comic_dll.gui.fragment")
    host = target / "interface" / "topbar.gui"
    if host.exists():
        topbar_source = host
        create_host = False
    else:
        topbar_source = game / "interface" / "topbar.gui"
        create_host = True
        if not topbar_source.exists():
            raise SystemExit(f"topbar.gui not found in {game / 'interface'}")

    topbar_text = inject_block(read(topbar_source), fragment)
    stale_map = target / "gfx" / "interface" / "comic_map_germany.tga"

    print(f"game:   {game}")
    print(f"target: {target}")
    if create_host:
        print(f"topbar: {host} (created from {topbar_source})")
    else:
        print(f"topbar: {host} (injected COMIC_DLL block)")
    if stale_map.exists():
        print(f"delete: {stale_map} (static map is unused)")
    for source, destination in actions:
        print(f"copy:   {source} -> {destination}")

    if args.dry_run:
        print("dry run: nothing written")
        return 0

    if host.exists() and read(host) == topbar_text:
        print(f"topbar: {host} already up to date")
    else:
        host.parent.mkdir(parents=True, exist_ok=True)
        if host.exists():
            backup = host.with_suffix(host.suffix + ".comic_backup")
            if not backup.exists():
                shutil.copy2(host, backup)
                print(f"backup: {backup}")
        write(host, topbar_text)
        print(f"written: {host}")
    if stale_map.exists():
        try:
            stale_map.unlink()
            print(f"deleted: {stale_map}")
        except OSError as error:
            print(f"delete failed: {stale_map}: {error}")
    for source, destination in actions:
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)
    print("installed. The topbar hosts the button; restart the game.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
