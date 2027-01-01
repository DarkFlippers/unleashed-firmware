"""Lossless frame bank for 14x14 animations referenced only by the main menu."""

import re
from collections import defaultdict

from flipper.assets.icon import ImageTools

# A_Plugins_14 is deliberately not included: menu_add_item(NULL) is a public
# API used outside the loader. No asset outside this exact list is changed.
ICONS = {
    "125khz_14", "BadUsb_14", "Clock_14", "FileManager_14", "GPIO_14", "Infrared_14",
    "NFC_14", "Settings_14", "Sub1ghz_14", "SubGHzRemote_14", "U2F_14", "iButton_14",
}
FRAME_SIZE = 29
SHORT_DISTANCES = (1, 2, 26, 27, 29, 58)


def frame(path):
    xbm = ImageTools().png2xbm(path)
    width, height = (int(line.split()[-1]) for line in xbm.splitlines()[:2])
    assert (width, height) == (14, 14), path
    pixels = bytes(int(v, 16) for v in re.findall(rb"0x[0-9a-f]{2}", xbm, re.I))
    assert len(pixels) == FRAME_SIZE - 1, path
    return b"\x00" + pixels


def encode(data, seed_size):
    """Byte-aligned LZSS with a retained literal prefix for static fallback icons.

    00..1f: copy command+1 following literal bytes.
    20..7f: length 2..17 and one of six common back-reference distances.
    80..ff: high byte of (length-3:4 bits, distance-1:11 bits); then the low byte.
    Match lengths 3..18, distances 1..2048, matches may overlap.
    """
    n = len(data)
    indexed = defaultdict(list)
    matches = {}
    for i in range(n - 2):
        rows = indexed[data[i:i + 3]]
        if i >= seed_size:
            matches[i] = rows.copy()
        rows.append(i)
    cost = [n * 2 + 1] * n + [0]
    path = [(0, 0)] * n
    for i in range(n - 1, seed_size - 1, -1):
        for length in range(1, min(32, n - i) + 1):
            trial = length + 1 + cost[i + length]
            if trial < cost[i]:
                cost[i], path[i] = trial, (length, 0)
        for distance in SHORT_DISTANCES:
            if distance > i:
                continue
            for length in range(1, min(17, n - i) + 1):
                if data[i + length - 1] != data[i + length - 1 - distance]:
                    break
                trial = 1 + cost[i + length]
                if length >= 2 and trial < cost[i]:
                    cost[i], path[i] = trial, (length, distance)
        for j in reversed(matches.get(i, ())):
            distance = i - j
            if distance > 2048:
                break
            for length in range(3, min(18, n - i) + 1):
                if data[i + length - 1] != data[j + length - 1]:
                    break
                trial = 2 + cost[i + length]
                if trial < cost[i]:
                    cost[i], path[i] = trial, (length, distance)
    out = bytearray()
    i = seed_size
    while i < n:
        length, distance = path[i]
        if distance in SHORT_DISTANCES and length <= 17:
            out.append(0x20 + (SHORT_DISTANCES.index(distance) << 4) + length - 2)
        elif distance:
            word = 0x8000 | ((length - 3) << 11) | (distance - 1)
            out.extend(word.to_bytes(2, "big"))
        else:
            out.append(length - 1)
            out.extend(data[i:i + length])
        i += length
    return bytes(out)


def emit(originals, c, h):
    """Emit generated literals, fallback pointer objects and private bank metadata."""
    if originals.keys() != ICONS:
        raise ValueError(f"Incomplete menu icon set: {sorted(originals)}")
    groups = sorted(originals.items())
    first = list(dict.fromkeys(frames[0] for _, (frames, _) in groups))
    all_frames = list(dict.fromkeys(first + [f for _, (frames, _) in groups for f in frames]))
    if len(all_frames) > 256:
        raise ValueError("Menu bank exceeded one byte of frame indexes")
    frame_index = {f: i for i, f in enumerate(all_frames)}
    raw = b"".join(all_frames)
    prefix = b"".join(first)
    packed = encode(raw, len(prefix))
    ids = bytes(frame_index[f] for _, (frames, _) in groups for f in frames)
    c.write("\n/* Private main-menu bank and static fallbacks. */\n")
    h.write("\n/* Private main-menu bank, used only by the loader. */\n")
    for constant, value in [("ICONS", len(groups)), ("FRAMES", len(ids)), ("RAW", len(raw))]:
        h.write(f"#define MENU_BANK_{constant} {value}U\n")

    def array(name, data):
        h.write(f"extern const uint8_t {name}[{len(data)}];\n")
        c.write(f"const uint8_t {name}[{len(data)}] = {{\n")
        for off in range(0, len(data), 24):
            c.write("    " + ",".join(f"0x{v:02x}" for v in data[off:off+24]) + ",\n")
        c.write("};\n")

    array("menu_bank_seed", prefix)
    array("menu_bank_data", packed)
    array("menu_bank_ids", ids)
    array("menu_bank_short_distances", bytes(SHORT_DISTANCES))
    array("menu_bank_meta", bytes(v for _, (frames, fps) in groups for v in (len(frames), fps)))
    h.write("extern const Icon* const menu_bank_icons[MENU_BANK_ICONS];\n")
    c.write("const Icon* const menu_bank_icons[MENU_BANK_ICONS] = {\n")
    for name, _ in groups:
        c.write(f"    &A_{name},\n")
    c.write("};\n")
    for name, (frames, _) in groups:
        offset = frame_index[frames[0]] * FRAME_SIZE
        c.write(f"const uint8_t* const _A_{name}[] = {{menu_bank_seed + {offset}}};\n")
