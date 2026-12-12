"""Pack reviewed UTF-8 messages and shaped Noto glyphs for the handheld renderers."""
import argparse
import json
from pathlib import Path
import re

from bidi import algorithm as bidi
import freetype as ft
import uharfbuzz as hb

CODES = ("zh-CN", "hi", "es", "ar")
FONT_FILES = ("zh.ttf", "hi.ttf", "es.ttf", "ar.ttf", "OpenDyslexic-Regular.otf")
WIDTH, HEIGHT = 512, 256
PIXELS, BASELINE = 13, 10
ARGUMENT = re.compile(r"qz(\d\d)zq", re.IGNORECASE)


class Packer:
    def __init__(self):
        self.masks, self.coverage, self.cache = [], [], {}
        self.x, self.y, self.shelf, self.page = 1, 1, 0, 0

    def mask(self, face, font_id, glyph):
        key = font_id, glyph
        if key in self.cache:
            return self.cache[key]
        face.load_glyph(glyph, ft.FT_LOAD_RENDER)
        slot = face.glyph
        w, h = slot.bitmap.width, slot.bitmap.rows
        if self.x + w >= WIDTH:
            self.x, self.y, self.shelf = 1, self.y + self.shelf, 0
        if self.y + h >= HEIGHT:
            self.x, self.y, self.shelf, self.page = 1, 1, 0, self.page + 1
        index = len(self.masks)
        metrics = index, slot.bitmap_left, slot.bitmap_top
        self.cache[key] = metrics
        self.masks.append((len(self.coverage), self.x, self.y, self.page, w, h))
        pitch = slot.bitmap.pitch
        pixels = slot.bitmap.buffer
        samples = [(pixels[y * pitch + x] + 8) // 17 for y in range(h) for x in range(w)]
        samples += [0] * (len(samples) % 2)
        self.coverage.extend(a << 4 | b for a, b in zip(samples[::2], samples[1::2]))
        self.x += w + 2
        self.shelf = max(self.shelf, h + 2)
        return metrics


def visual_runs(text, rtl):
    if not text:
        return
    storage = bidi.get_empty_storage()
    storage["base_level"] = int(rtl)
    storage["base_dir"] = "R" if rtl else "L"
    bidi.get_embedding_levels(text, storage)
    for i, char in enumerate(storage["chars"]):
        char["index"] = i
    bidi.explicit_embed_and_overrides(storage)
    for f in (bidi.resolve_weak_types, bidi.resolve_neutral_types,
              bidi.resolve_implicit_levels, bidi.reorder_resolved_levels):
        f(storage, False)
    chars = storage["chars"]
    while chars:
        level = chars[0]["level"]
        step = -1 if level % 2 else 1
        i = 1
        while i < len(chars) and chars[i]["level"] == level and chars[i]["index"] == chars[i-1]["index"] + step:
            i += 1
        run, chars = chars[:i], chars[i:]
        yield "".join(c["ch"] for c in (run[::-1] if step < 0 else run)), step < 0


def build(catalog, fonts, output):
    masks = Packer()
    positions, parts, entries = [], [], []
    resources = []
    for name in FONT_FILES:
        path = fonts / name
        face = ft.Face(str(path))
        face.set_pixel_sizes(0, PIXELS)
        font = hb.Font(hb.Face(path.read_bytes()))
        font.scale = (PIXELS * 64, PIXELS * 64)
        if path.suffix == ".ttf":
            axes = face.get_variation_info().axes
            face.set_var_design_coords([520 if axis.tag == "wght" else axis.default for axis in axes])
            font.set_variations({"wght": 520})
        resources.append((face, font))

    def pack_text(text, lang, rtl):
        face, font = resources[lang]
        advance = 0
        start = len(positions)
        for string, run_rtl in visual_runs(text, rtl):
            buf = hb.Buffer()
            buf.add_str(string)
            buf.guess_segment_properties()
            buf.direction = "rtl" if run_rtl else "ltr"
            hb.shape(font, buf)
            for info, pos in zip(buf.glyph_infos, buf.glyph_positions):
                mask, left, top = masks.mask(face, lang, info.codepoint)
                if masks.masks[mask][4]:
                    positions.append((mask, round((advance + pos.x_offset) / 4) + left * 16,
                                      (BASELINE - top) * 16 - round(pos.y_offset / 4)))
                advance += pos.x_advance
        parts.append((start, len(positions) - start, round(advance / 4), -1))

    def pack_message(message, lang):
        start = len(parts)
        # Use bidi's numeric runs to preserve punctuation in values such as 3:27.
        encoded = ARGUMENT.sub(lambda m: chr(0x1D7CE + int(m[1])), message)
        for logical, run_rtl in visual_runs(encoded, lang == 3):
            items = re.split(r"([\U0001D7CE-\U0001D7DD])", logical)
            if run_rtl:
                items.reverse()
            for item in items:
                if len(item) == 1 and 0x1D7CE <= ord(item) <= 0x1D7DD:
                    parts.append((0, 0, 0, ord(item) - 0x1D7CE))
                elif item:
                    pack_text(item, lang, run_rtl)
        return start, len(parts) - start

    ascii_starts = []
    for lang in range(len(FONT_FILES)):
        ascii_starts.append(len(parts))
        for i in range(32, 127):
            pack_text(chr(i), lang, False)

    for key, row in sorted(catalog.items()):
        if len(row) != len(CODES):
            raise ValueError(key)
        msg = [pack_message(value, lang) if value else (0, 0) for lang, value in enumerate(row + [row[2]])]
        entries.append((key, msg))

    with output.open("w", encoding="ascii") as fh:
        def array(typ, name, data):
            print(f"static const {typ} {name}[] = {{", file=fh)
            for line in data:
                print(f"    {line},", file=fh)
            print("};", file=fh)

        def struct(values):
            return "{" + ", ".join(map(str, values)) + "}"

        array("LocalMask", "masks", map(struct, masks.masks))
        array("uint8_t", "coverage", (", ".join(map(str, masks.coverage[i:i+28]))
                                      for i in range(0, len(masks.coverage), 28)))
        array("LocalGlyph", "positions", map(struct, positions))
        array("LocalPart", "parts", map(struct, parts))
        array("unsigned", "ascii_starts", ascii_starts)
        print(f"#define LOCAL_GENERATED_PAGES {masks.page + 1}", file=fh)
        array("uint16_t", "pattern_ids", (i for i, (key, _) in enumerate(entries) if "%" in key))
        array("LocalMessage", "messages", (
            "{" + json.dumps(key, ensure_ascii=True) + ", {" + ", ".join(map(struct, values)) + "}}"
            for key, values in entries))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("catalog", "fonts", "output"):
        cli.add_argument(name, type=Path)
    args = cli.parse_args()
    build(json.loads(args.catalog.read_text()), args.fonts, args.output)
