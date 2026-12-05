#!/usr/bin/env python3
"""Install the Comic_dll mod-side assets and inject its GUI fragment.

The game must be closed. The topbar.gui is backed up before the first
injection. Re-running replaces the previous Comic_dll block.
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
    # Remove the previous installation, including the blank line the injection
    # adds, so repeated installs do not grow the file.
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
            index += 1
            continue
        if in_string:
            if char == "\\":
                index += 2
                continue
            if char == '"':
                in_string = False
            index += 1
            continue
        if char == "#":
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
        body = text[opening:closing + 1]
        if re.search(r'name\s*=\s*"topbar"', body):
            return opening, closing
    return None, None


def inject(text, fragment):
    text = strip_block(text)
    opening, closing = topbar_window(text)
    if opening is None:
        raise SystemExit('no windowType with name = "topbar" found')
    block = f"\n\t{BEGIN}\n{fragment.rstrip()}\n\t{END}\n"
    return text[:closing] + block + text[closing:]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", default="/home/maxioten/Downloads/Victoria 2 3.05")
    parser.add_argument("--mod", default=None, help="mod folder name, e.g. 'The Siege of La Rochelle'")
    parser.add_argument("--target", default=None,
                        help="absolute folder to patch: <target>/topbar.gui or <target>/interface/topbar.gui")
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
        root_topbar = target / "topbar.gui"
        interface_topbar = target / "interface" / "topbar.gui"
        topbar = root_topbar if root_topbar.exists() else interface_topbar
        if not topbar.exists():
            raise SystemExit(f"topbar.gui not found under {target}")
        mirror = root_topbar if topbar == root_topbar else None
    elif args.mod:
        target = game / "mod" / args.mod
        if not target.is_dir():
            raise SystemExit(f"mod folder not found: {target}")
        topbar = target / "interface" / "topbar.gui"
        mirror = None
    else:
        target = game
        topbar = game / "interface" / "topbar.gui"
        mirror = None

    if not topbar.exists():
        # A mod without its own topbar inherits the base one: patch the base.
        base_topbar = game / "interface" / "topbar.gui"
        if args.mod and base_topbar.exists():
            print(f"note: {target} has no interface/topbar.gui; using the base topbar")
            target = game
            topbar = base_topbar
            mirror = None
        else:
            raise SystemExit(f"topbar.gui not found under {target}")

    fragment = read(MOD_FILES / "interface" / "Comic_dll.gui.fragment")
    current = read(topbar)
    updated = inject(current, fragment)

    actions = []
    actions.append((MOD_FILES / "interface" / "Comic_dll.gfx", target / "interface" / "Comic_dll.gfx"))
    for art in sorted((MOD_FILES / "gfx" / "interface").glob("*.tga")):
        actions.append((art, target / "gfx" / "interface" / art.name))
    for csv_file in sorted((MOD_FILES / "localisation").glob("*.csv")):
        actions.append((csv_file, target / "localisation" / csv_file.name))
    if args.dll:
        dll = Path(args.dll)
        if not dll.exists():
            raise SystemExit(f"DLL not found: {dll}")
        actions.append((dll, game / "z_CreatineCore" / "dll_Submods" / "Comic_dll.dll"))

    print(f"game:   {game}")
    print(f"target: {target}")
    print(f"topbar: {topbar} ({len(current)} -> {len(updated)} bytes)")
    for source, destination in actions:
        print(f"copy:   {source} -> {destination}")

    if args.dry_run:
        print("dry run: nothing written")
        return 0

    backup = topbar.with_suffix(topbar.suffix + ".comic_backup")
    if not backup.exists():
        shutil.copy2(topbar, backup)
        print(f"backup: {backup}")
    write(topbar, updated)
    if mirror:
        mirror_path = target / "interface" / "topbar.gui"
        mirror_backup = mirror_path.with_suffix(mirror_path.suffix + ".comic_backup")
        if mirror_path.exists() and not mirror_backup.exists():
            shutil.copy2(mirror_path, mirror_backup)
            print(f"backup: {mirror_backup}")
        write(mirror_path, updated)
        print(f"mirror: {mirror_path}")
    for source, destination in actions:
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)
    print("installed. Start the game and check the round button below the flag bar.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
