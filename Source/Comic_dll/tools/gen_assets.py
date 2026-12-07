#!/usr/bin/env python3
"""Generate the Comic_dll interface art from the installed Victoria 2 data.

Read-only with respect to the game. Writes only into
Source/Comic_dll/mod_files/gfx/interface/ and Source/Comic_dll/build/.
"""
import argparse
import csv
import struct
import os
import random
import re
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "mod_files" / "gfx" / "interface"
PREVIEW = ROOT / "build"

PARCHMENT = (238, 228, 204)
LAND = (230, 220, 196)
SEA = (206, 221, 232)
BORDER = (68, 46, 34)
GOLD = (188, 152, 82)
DARK = (62, 34, 22)
MAROON = (92, 30, 38)
TEXT_LIGHT = (246, 236, 210)

# A readable political palette for the German states, close to the reference.
PALETTE = {
    "AUS": (228, 196, 92),
    "PRU": (74, 104, 160),
    "BAV": (128, 172, 198),
    "SAX": (112, 158, 108),
    "HAN": (214, 182, 96),
    "WUR": (176, 92, 88),
    "BAD": (206, 168, 88),
    "HES": (148, 120, 168),
    "MEI": (168, 128, 100),
    "OLD": (120, 144, 168),
    "BRA": (150, 110, 90),
    "LUX": (140, 160, 120),
    "HOL": (110, 140, 170),
    "COB": (170, 140, 120),
    "NAS": (130, 150, 120),
    "WEI": (150, 130, 160),
    "ANH": (160, 150, 110),
    "LIP": (180, 140, 130),
    "MEC": (120, 130, 150),
    "FRM": (140, 120, 140),
    "HAM": (120, 150, 160),
    "BRE": (150, 130, 100),
    "LUB": (170, 120, 110),
    "DZG": (130, 140, 110),
    "HEK": (150, 140, 130),
    "MEI2": (160, 130, 120),
}
FALLBACK = [
    (196, 160, 120), (150, 176, 160), (176, 148, 176), (204, 176, 140),
    (140, 164, 196), (184, 140, 144), (160, 184, 140), (180, 160, 180),
]


def read_text(path):
    return Path(path).read_bytes().decode("cp1252", "replace")


def german_cultures(game):
    text = read_text(game / "common" / "cultures.txt")
    match = re.search(r"germanic\s*=\s*\{", text)
    if not match:
        return {"north_german", "south_german"}
    depth = 0
    start = match.end() - 1
    for index in range(start, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                block = text[start:index + 1]
                break
    else:
        return {"north_german", "south_german"}
    names = set()
    for item in re.finditer(r"^\s*([a-z_]+)\s*=\s*\{", block, re.M):
        name = item.group(1)
        if name not in ("color", "first_names", "last_names", "leader", "unit"):
            names.add(name)
    # Ashkenazi is in the engine group but is not a German state here.
    return names - {"ashkenazi"} or {"north_german", "south_german"}


def german_tags(game):
    cultures = german_cultures(game)
    tags = {}
    directory = game / "history" / "countries"
    for path in sorted(directory.glob("*.txt")):
        match = re.match(r"([A-Z]{3})\s*-\s*", path.name)
        if not match:
            continue
        text = read_text(path)
        primary = re.search(r"^primary_culture\s*=\s*([a-z_]+)", text, re.M)
        if primary and primary.group(1) in cultures:
            tags[match.group(1)] = path.name
    return tags


def province_owners(game):
    owners = {}
    for root, _, files in os.walk(game / "history" / "provinces"):
        for name in files:
            if not name.endswith(".txt"):
                continue
            match = re.match(r"(\d+)", name)
            if not match:
                continue
            province_id = int(match.group(1))
            text = read_text(Path(root) / name)
            owner = re.search(r"^owner\s*=\s*([A-Z]{3})", text, re.M)
            if owner:
                owners[province_id] = owner.group(1)
    return owners


def province_colors(game):
    colors = {}
    with open(game / "map" / "definition.csv", newline="", encoding="cp1252") as handle:
        for row in csv.reader(handle, delimiter=";"):
            if not row or row[0] == "province":
                continue
            try:
                colors[(int(row[1]), int(row[2]), int(row[3]))] = int(row[0])
            except (ValueError, IndexError):
                continue
    return colors


def tag_color(tag):
    if tag in PALETTE:
        return PALETTE[tag]
    # Stable colour per tag.
    seed = sum(ord(c) * (i + 1) for i, c in enumerate(tag))
    return FALLBACK[seed % len(FALLBACK)]


def make_map(game, width=250, height=230):
    tags = german_tags(game)
    owners = province_owners(game)
    colors = province_colors(game)
    image = Image.open(game / "map" / "provinces.bmp").convert("RGB")
    pixels = image.load()
    image_width, image_height = image.size

    min_x, min_y, max_x, max_y = image_width, image_height, 0, 0
    for y in range(image_height):
        for x in range(image_width):
            province = colors.get(pixels[x, y])
            if province is not None and owners.get(province) in tags:
                min_x = min(min_x, x)
                min_y = min(min_y, y)
                max_x = max(max_x, x)
                max_y = max(max_y, y)
    if min_x > max_x:
        raise SystemExit("no German provinces found in the game data")

    margin = 6
    min_x = max(0, min_x - margin)
    min_y = max(0, min_y - margin)
    max_x = min(image_width - 1, max_x + margin)
    max_y = min(image_height - 1, max_y + margin)

    crop_width = max_x - min_x + 1
    crop_height = max_y - min_y + 1
    render = Image.new("RGBA", (crop_width, crop_height), SEA + (255,))
    out = render.load()
    render_ids = Image.new("I;16", (crop_width, crop_height), 0)
    for y in range(crop_height):
        for x in range(crop_width):
            source = pixels[min_x + x, min_y + y]
            province = colors.get(source)
            render_ids.putpixel((x, y), province if province is not None else 0)
            if province is None:
                out[x, y] = SEA + (255,)
                continue
            owner = owners.get(province)
            if owner not in tags:
                out[x, y] = LAND + (255,)
                continue
            base = tag_color(owner)
            border = False
            province_edge = False
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = min_x + x + dx, min_y + y + dy
                if not (0 <= nx < image_width and 0 <= ny < image_height):
                    continue
                neighbour = colors.get(pixels[nx, ny])
                if neighbour == province:
                    continue
                province_edge = True
                if owners.get(neighbour) != owner:
                    border = True
                    break
            if border:
                out[x, y] = BORDER + (255,)
            elif province_edge:
                out[x, y] = tuple(max(0, c - 28) for c in base) + (255,)
            else:
                out[x, y] = base + (255,)

    scale = min(width / crop_width, height / crop_height)
    new_size = (max(1, int(crop_width * scale)), max(1, int(crop_height * scale)))
    render = render.resize(new_size, Image.NEAREST)
    render_ids = render_ids.resize(new_size, Image.NEAREST)
    offset = ((width - new_size[0]) // 2, (height - new_size[1]) // 2)
    canvas = Image.new("RGBA", (width, height), PARCHMENT + (255,))
    canvas.alpha_composite(render, offset)
    ids = Image.new("I;16", (width, height), 0)
    ids.paste(render_ids, offset)
    # provinces.bmp is stored with the opposite vertical orientation to the
    # in-game presentation; without this flip the map panel is upside down.
    flip_y = height - (offset[1] + new_size[1])
    return (canvas.transpose(Image.FLIP_TOP_BOTTOM),
            ids.transpose(Image.FLIP_TOP_BOTTOM),
            (offset[0], flip_y, new_size[0], new_size[1]))


def frame(draw, box, fill, outline=None, width=1):
    draw.rectangle(box, fill=fill, outline=outline, width=width)


def make_window(width=560, height=520):
    image = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    # Outer frame, gold trim, parchment field.
    frame(draw, (0, 0, width - 1, height - 1), DARK + (255,))
    frame(draw, (4, 4, width - 5, height - 5), GOLD + (255,), width=2)
    frame(draw, (7, 7, width - 8, height - 8), PARCHMENT + (255,))
    # Header band.
    frame(draw, (7, 7, width - 8, 72), MAROON + (255,))
    draw.line((7, 72, width - 8, 72), fill=GOLD + (255,), width=2)
    draw.line((7, 74, width - 8, 74), fill=(140, 100, 54, 255), width=1)
    # Gold corner ornaments and a vertical separator.
    for x, y in ((14, 14), (width - 30, 14), (14, height - 30), (width - 30, height - 30)):
        draw.rectangle((x, y, x + 15, y + 15), outline=GOLD + (255,), width=1)
    draw.line((274, 84, 274, height - 18), fill=(196, 170, 128, 255), width=1)
    # Subtle paper speckle, deterministic so the asset is reproducible.
    rng = random.Random(1836)
    for _ in range(900):
        x = rng.randrange(10, width - 10)
        y = rng.randrange(80, height - 10)
        shade = rng.choice((232, 236, 242))
        draw.point((x, y), fill=(shade, shade - 8, shade - 22, 255))
    draw.line((16, 82, width - 20, 82), fill=(196, 170, 128, 255), width=1)
    return image


def make_round_button(size=48):
    frames = []
    for state in range(3):
        image = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        draw = ImageDraw.Draw(image)
        inset = 2 if state != 2 else 3
        ring = GOLD if state != 1 else (222, 188, 118)
        body = (54, 36, 30) if state != 2 else (40, 26, 22)
        draw.ellipse((inset, inset, size - 1 - inset, size - 1 - inset), fill=ring + (255,))
        draw.ellipse((inset + 3, inset + 3, size - 4 - inset, size - 4 - inset), fill=body + (255,))
        draw.ellipse((inset + 7, inset + 7, size - 8 - inset, size - 8 - inset),
                     outline=(206, 170, 100, 255), width=2)
        draw.ellipse((size // 2 - 4, size // 2 - 4, size // 2 + 4, size // 2 + 4),
                     fill=(206, 170, 100, 255))
        frames.append(image)
    result = Image.new("RGBA", (size * 3, size), (0, 0, 0, 0))
    for index, item in enumerate(frames):
        result.alpha_composite(item, (index * size, 0))
    return result


def make_row(width=250, height=22):
    frames = []
    for state in range(3):
        image = Image.new("RGBA", (width, height), (0, 0, 0, 0))
        draw = ImageDraw.Draw(image)
        fill = (230, 218, 190) if state == 0 else (240, 230, 206) if state == 1 else (214, 200, 172)
        draw.rectangle((0, 0, width - 1, height - 1), fill=fill + (255,),
                       outline=(184, 160, 120, 255), width=1)
        draw.line((1, 1, width - 2, 1), fill=(250, 242, 220, 255), width=1)
        frames.append(image)
    result = Image.new("RGBA", (width * 3, height), (0, 0, 0, 0))
    for index, item in enumerate(frames):
        result.alpha_composite(item, (index * width, 0))
    return result


def make_emblem(size=36):
    image = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    draw.ellipse((0, 0, size - 1, size - 1), fill=GOLD + (255,))
    draw.ellipse((2, 2, size - 3, size - 3), fill=(20, 20, 20, 255))
    third = (size - 6) // 3
    draw.rectangle((3, 3, size - 4, 3 + third - 1), fill=(24, 24, 24, 255))
    draw.rectangle((3, 3 + third, size - 4, 3 + 2 * third - 1), fill=(150, 34, 36, 255))
    draw.rectangle((3, 3 + 2 * third, size - 4, size - 4), fill=(214, 176, 82, 255))
    draw.ellipse((0, 0, size - 1, size - 1), outline=GOLD + (255,), width=2)
    return image


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", default="/home/maxioten/Downloads/Victoria 2 3.05")
    args = parser.parse_args()
    game = Path(args.game)
    if not (game / "map" / "provinces.bmp").exists():
        raise SystemExit(f"not a Victoria 2 folder: {game}")

    OUT.mkdir(parents=True, exist_ok=True)
    PREVIEW.mkdir(parents=True, exist_ok=True)

    mapping, ids, content = make_map(game)
    mapping.save(OUT / "comic_map_germany.tga")
    mapping.save(PREVIEW / "comic_map_germany_preview.png")
    placeholder = Image.new("RGBA", (250, 230), (0, 0, 0, 0))
    placeholder.save(OUT / "comic_map_placeholder.tga")
    data = bytearray(250 * 230 * 2)
    for y in range(230):
        for x in range(250):
            struct.pack_into("<H", data, (y * 250 + x) * 2, ids.getpixel((x, y)))
    data_dir = ROOT / "mod_files" / "data"
    data_dir.mkdir(parents=True, exist_ok=True)
    header = b"CMID" + struct.pack("<HHHHHH", 250, 230, content[0], content[1],
                                   content[2], content[3])
    (data_dir / "comic_map_ids.bin").write_bytes(header + data)

    window = make_window()
    window.save(OUT / "comic_window.tga")
    window.save(PREVIEW / "comic_window_preview.png")

    button = make_round_button()
    button.save(OUT / "comic_button_round.tga")
    button.save(PREVIEW / "comic_button_round_preview.png")

    row = make_row()
    row.save(OUT / "comic_row.tga")
    row.save(PREVIEW / "comic_row_preview.png")

    emblem = make_emblem()
    emblem.save(OUT / "comic_emblem.tga")
    emblem.save(PREVIEW / "comic_emblem_preview.png")

    print(f"wrote {OUT}")
    print("previews in", PREVIEW)


if __name__ == "__main__":
    main()
