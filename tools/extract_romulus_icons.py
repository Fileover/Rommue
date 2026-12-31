#!/usr/bin/env python3
"""Extract authentic Romulus 0.049 icons from yonailo/romulus DFMs into a C11 RGBA8 table.

Generates:
  - gui/native/romulus_icons.c (static RGBA8 buffers + rommue_icon_info / rommue_icon_copy)
  - optional contact sheet PNG (--sheet <path>) for visual verification
"""

import argparse
import io
import pathlib
import struct
import sys
import urllib.request

from PIL import Image, ImageDraw

BASE_URL = "https://raw.githubusercontent.com/yonailo/romulus/main/"
DFM_FILES = ("Umain.dfm", "Uscan.dfm", "Usettings.dfm", "Ulog.dfm")


def ensure_dfm(cache_dir: pathlib.Path, name: str) -> pathlib.Path:
    cache_dir.mkdir(parents=True, exist_ok=True)
    path = cache_dir / name
    if not path.is_file():
        print(f"Downloading {name}...")
        urllib.request.urlretrieve(BASE_URL + name, path)
    return path


def parse_dfm_objects(path: pathlib.Path):
    lines = path.read_text(encoding="latin1", errors="replace").splitlines()
    objs = {}
    i = 0
    while i < len(lines):
        s = lines[i].strip()
        if s.startswith("object "):
            parts = s.split()
            name = parts[1].rstrip(":")
            cls = parts[2] if len(parts) > 2 else ""
            props = {}
            j = i + 1
            while j < len(lines):
                t = lines[j].strip()
                if t.startswith("object ") or t == "end":
                    break
                if t.endswith("= {"):
                    k = t.split("=")[0].strip()
                    hx = []
                    j += 1
                    while j < len(lines):
                        u = lines[j].strip()
                        if u.endswith("}"):
                            hx.append(u[:-1].strip())
                            break
                        hx.append(u)
                        j += 1
                    props[k] = bytes.fromhex("".join(hx))
                elif "=" in t:
                    k, v = t.split("=", 1)
                    props[k.strip()] = v.strip()
                j += 1
            objs[name] = (cls, props)
        i += 1
    return objs


def strip_magenta(img: Image.Image) -> Image.Image:
    out = img.convert("RGBA")
    px = out.load()
    w, h = out.size
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if r >= 250 and g <= 8 and b >= 250:
                px[x, y] = (0, 0, 0, 0)
    return out


def decode_image32(raw: bytes) -> Image.Image:
    w, h = struct.unpack_from("<II", raw, 0)
    data = raw[8 : 8 + w * h * 4]
    img = Image.frombytes("RGBA", (w, h), data, "raw", "BGRA")
    if img.getchannel("A").getextrema()[1] == 0:
        img.putalpha(255)
    return strip_magenta(img)


def decode_glyph(raw: bytes) -> Image.Image:
    sz = struct.unpack_from("<I", raw, 0)[0]
    bmp = raw[4 : 4 + sz]
    img = Image.open(io.BytesIO(bmp)).convert("RGBA")
    w, h = img.size
    a_min, a_max = img.getchannel("A").getextrema()
    if a_min == 255 and a_max == 255:
        key = img.getpixel((0, h - 1))[:3]
        px = img.load()
        for y in range(h):
            for x in range(w):
                if px[x, y][:3] == key:
                    px[x, y] = (0, 0, 0, 0)
    if w >= h * 2 and w % h == 0:
        img = img.crop((0, 0, h, h))
    return strip_magenta(img)


def decode_imagelist(raw: bytes):
    if raw[:2] != b"IL":
        raise ValueError("Not an IL stream")
    _, _, count, _, _, cx, cy, _, _ = struct.unpack_from("<HHHHHHHII", raw, 0)
    bms = []
    pos = 20
    while pos < len(raw) - 54:
        if raw[pos : pos + 2] == b"BM":
            bfsize = struct.unpack_from("<I", raw, pos + 2)[0]
            bisize = struct.unpack_from("<I", raw, pos + 14)[0]
            if bisize == 40 and pos + 54 <= len(raw):
                biw, bih, _, bpp, comp, _ = struct.unpack_from("<iiHHII", raw, pos + 18)
                bms.append((pos, bfsize, biw, bih, bpp, comp))
        pos += 1
    if not bms:
        raise ValueError("No BMP found inside IL stream")
    pos1, bf1, w1, h1, bpp1, comp1 = bms[0]
    stride1 = ((w1 * bpp1 + 31) // 32) * 4
    off1 = struct.unpack_from("<I", raw, pos1 + 10)[0]
    if bpp1 in (24, 32) and comp1 == 0:
        pix = raw[pos1 + off1 :]
        img = Image.new("RGBA", (w1, abs(h1)))
        dst = img.load()
        top_down = h1 < 0
        for y in range(abs(h1)):
            sy = y if top_down else (abs(h1) - 1 - y)
            base = sy * stride1
            for x in range(w1):
                if bpp1 == 32:
                    b, g, r, a = pix[base + 4 * x : base + 4 * x + 4]
                else:
                    b, g, r = pix[base + 3 * x : base + 3 * x + 3]
                    a = 255
                dst[x, y] = (r, g, b, a)
    else:
        buf1 = bytearray(raw[pos1 : pos1 + max(bf1, 54 + stride1 * abs(h1))])
        struct.pack_into("<I", buf1, 2, len(buf1))
        img = Image.open(io.BytesIO(bytes(buf1))).convert("RGBA")

    if len(bms) >= 2:
        pos2, _, w2, h2, bpp2, _ = bms[1]
        if bpp2 == 1 and w2 == w1 and abs(h2) == abs(h1):
            off2 = struct.unpack_from("<I", raw, pos2 + 10)[0]
            stride2 = ((w2 + 31) // 32) * 4
            mpix = raw[pos2 + off2 : pos2 + off2 + stride2 * abs(h2)]
            a_min, a_max = img.getchannel("A").getextrema()
            use_mask = (a_min == 255 and a_max == 255) or (a_max == 0)
            if use_mask:
                dst = img.load()
                top_down = h2 < 0
                for y in range(abs(h2)):
                    sy = y if top_down else (abs(h2) - 1 - y)
                    base = sy * stride2
                    for x in range(w2):
                        byte = mpix[base + (x // 8)] if (base + (x // 8)) < len(mpix) else 0
                        bit = (byte >> (7 - (x % 8))) & 1
                        if bit == 1:
                            dst[x, y] = (0, 0, 0, 0)
                        elif a_max == 0:
                            r, g, b, _ = dst[x, y]
                            dst[x, y] = (r, g, b, 255)

    cols = max(1, img.size[0] // cx)
    rows = max(1, img.size[1] // cy)
    items = []
    for idx in range(count):
        r, c = divmod(idx, cols)
        if r >= rows:
            break
        items.append(strip_magenta(img.crop((c * cx, r * cy, (c + 1) * cx, (r + 1) * cy))))
    return items


def to_grayscale_tint(img: Image.Image) -> Image.Image:
    out = img.convert("RGBA")
    px = out.load()
    w, h = out.size
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a > 0:
                l = int(0.299 * r + 0.587 * g + 0.114 * b)
                v = min(255, int(l * 0.92 + 12))
                px[x, y] = (v, v, v, a)
    return out


def to_yellow_dot(img: Image.Image) -> Image.Image:
    out = img.convert("RGBA")
    px = out.load()
    w, h = out.size
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a > 0:
                # Shift green ball silhouette to warm amber-yellow preserving highlights/shading.
                px[x, y] = (min(255, g), min(255, int(g * 0.88 + r * 0.12)), min(255, int(b * 0.45)), a)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache", type=pathlib.Path, required=True, help="Directory to cache downloaded DFMs")
    ap.add_argument("--out", type=pathlib.Path, required=True, help="Output C file path")
    ap.add_argument("--sheet", type=pathlib.Path, default=None, help="Optional contact sheet PNG path")
    args = ap.parse_args()

    dfms = {name: parse_dfm_objects(ensure_dfm(args.cache, name)) for name in DFM_FILES}

    def il(dfm_name: str, obj_name: str, idx: int) -> Image.Image:
        return decode_imagelist(dfms[dfm_name][obj_name][1]["Bitmap"])[idx]

    def g(dfm_name: str, obj_name: str) -> Image.Image:
        return decode_glyph(dfms[dfm_name][obj_name][1]["Glyph.Data"])

    def m(dfm_name: str, obj_name: str) -> Image.Image:
        return decode_glyph(dfms[dfm_name][obj_name][1]["Bitmap.Data"])

    def i32(dfm_name: str, obj_name: str) -> Image.Image:
        return decode_image32(dfms[dfm_name][obj_name][1]["Bitmap.Data"])

    # Exact slot order matching `enum RomIcon` in gui/icons.blood.
    slots = [
        # Top 9 tabs (32x32 from Umain.dfm ImageList1)
        ("tab_profiles", il("Umain.dfm", "ImageList1", 0)),
        ("tab_scanner", il("Umain.dfm", "ImageList1", 1)),
        ("tab_builder", il("Umain.dfm", "ImageList1", 2)),
        ("tab_navigator", il("Umain.dfm", "ImageList1", 3)),
        ("tab_updater", il("Umain.dfm", "ImageList1", 4)),
        ("tab_statistics", il("Umain.dfm", "ImageList1", 5)),
        ("tab_community", il("Umain.dfm", "ImageList1", 6)),
        ("tab_settings", il("Umain.dfm", "ImageList1", 7)),
        ("tab_help", il("Umain.dfm", "ImageList1", 8)),
        # Profiles toolbar & actions (16x16)
        ("import_dat", g("Umain.dfm", "SpeedButton2")),
        ("import_mame", g("Umain.dfm", "SpeedButton27")),
        ("open_db", g("Umain.dfm", "SpeedButton11")),
        ("new_db", g("Umain.dfm", "SpeedButton13")),
        ("report", g("Umain.dfm", "SpeedButton7")),
        ("new_folder", m("Umain.dfm", "Addsection1").resize((16, 16), Image.NEAREST) if "Addsection1" in dfms["Umain.dfm"] else il("Umain.dfm", "ImageList2", 30)),
        ("load_profiles", m("Umain.dfm", "Loadselectedprofiles1") if "Loadselectedprofiles1" in dfms["Umain.dfm"] else il("Umain.dfm", "ImageList2", 31)),
        ("properties", g("Umain.dfm", "SpeedButton46")),
        ("delete", g("Umain.dfm", "SpeedButton50")),
        ("batch_scan", g("Umain.dfm", "SpeedButton30")),
        ("find_next", g("Umain.dfm", "SpeedButton35")),
        ("find_prev", g("Umain.dfm", "SpeedButton37")),
        # Profiles tree, rows & counters (16x16)
        ("tree_all", il("Umain.dfm", "ImageList2", 32)),
        ("tree_default", il("Umain.dfm", "ImageList2", 30)),
        ("tree_folder_closed", il("Umain.dfm", "ImageList2", 30)),
        ("tree_folder_open", il("Umain.dfm", "ImageList2", 31)),
        ("face_green", il("Umain.dfm", "ImageList2", 0)),
        ("face_yellow", il("Umain.dfm", "ImageList2", 1)),
        ("face_red", il("Umain.dfm", "ImageList2", 2)),
        ("face_gray", il("Umain.dfm", "ImageList2", 3)),
        ("dat_generic", il("Umain.dfm", "ImageList2", 16)),
        # Scanner toolbar, rail, rows & counters (16x16)
        ("scan", g("Umain.dfm", "SpeedButton6")),
        ("scan_all", g("Umain.dfm", "SpeedButton30")),
        ("rebuild", g("Umain.dfm", "SpeedButton28")),
        ("rebuild_all", g("Umain.dfm", "SpeedButton31")),
        ("fixdat", g("Umain.dfm", "SpeedButton40")),
        ("batch_fixdat", g("Umain.dfm", "SpeedButton41")),
        ("emulators", g("Umain.dfm", "SpeedButton39")),
        ("send_to_builder", g("Umain.dfm", "SpeedButton51")),
        ("close_tab", g("Umain.dfm", "SpeedButton12")),
        ("close_tabs", g("Umain.dfm", "SpeedButton10")),
        ("rail_dirs", g("Umain.dfm", "SpeedButton65")),
        ("rail_images", g("Umain.dfm", "SpeedButton33")),
        ("rail_filter", g("Umain.dfm", "SpeedButton67")),
        ("rail_updater", g("Umain.dfm", "SpeedButton34")),
        ("folder_green", il("Umain.dfm", "ImageList2", 8)),
        ("folder_yellow", il("Umain.dfm", "ImageList2", 9)),
        ("folder_red", il("Umain.dfm", "ImageList2", 10)),
        ("folder_gray", to_grayscale_tint(il("Umain.dfm", "ImageList2", 9))),
        ("set_parent", il("Umain.dfm", "ImageList2", 17)),
        ("set_clone", il("Umain.dfm", "ImageList2", 18)),
        ("dot_green", il("Umain.dfm", "ImageList2", 11)),
        ("dot_yellow", to_yellow_dot(il("Umain.dfm", "ImageList2", 11))),
        ("dot_red", il("Umain.dfm", "ImageList2", 12)),
        ("dot_gray", to_grayscale_tint(il("Umain.dfm", "ImageList2", 11))),
        ("rom_chip", il("Umain.dfm", "ImageList2", 20)),
        # Builder toolbar (16x16)
        ("hash_folder", g("Umain.dfm", "SpeedButton45")),
        ("check_md5", g("Umain.dfm", "SpeedButton42")),
        ("check_sha1", g("Umain.dfm", "SpeedButton43")),
        ("save_dat", g("Umain.dfm", "SpeedButton44")),
        ("clear_builder", g("Umain.dfm", "SpeedButton50")),
        # Scan window (Uscan.dfm)
        ("header_scan", i32("Uscan.dfm", "Image322")),
        ("header_rebuild", i32("Uscan.dfm", "Image321")),
        ("sec_profile", il("Umain.dfm", "ImageList2", 3)),
        ("sec_dirs", i32("Uscan.dfm", "Image323")),
        ("sec_options", i32("Uscan.dfm", "Image325")),
        ("sec_progress", i32("Uscan.dfm", "Image324")),
        ("btn_log", g("Uscan.dfm", "SpeedButton3")),
        ("opt_hourglass", il("Umain.dfm", "ImageList7", 1)),
        ("opt_decide", m("Uscan.dfm", "Alwaysask1")),
        ("dir_7z", il("Umain.dfm", "ImageList2", 27)),
        ("dir_zip", il("Uscan.dfm", "ImageList3", 1)),
        ("dir_add", g("Uscan.dfm", "SpeedButton1")),
        ("dir_remove", g("Uscan.dfm", "SpeedButton6")),
        ("dir_format", g("Uscan.dfm", "SpeedButton4")),
        ("browse", g("Uscan.dfm", "SpeedButton2")),
        ("btn_start", g("Uscan.dfm", "BitBtn1")),
        ("btn_stop", g("Uscan.dfm", "BitBtn2")),
        ("btn_fix", il("Ulog.dfm", "ImageList2", 0)),
        # Log window (Ulog.dfm)
        ("log_good", il("Ulog.dfm", "ImageList1", 1)),
        ("log_warn", il("Ulog.dfm", "ImageList1", 2)),
        ("log_error", il("Ulog.dfm", "ImageList1", 3)),
        ("log_fix", il("Ulog.dfm", "ImageList2", 0)),
        ("log_unneeded", il("Ulog.dfm", "ImageList2", 19)),
        ("log_autoscroll", g("Ulog.dfm", "SpeedButton3")),
        ("log_autoresize", g("Ulog.dfm", "SpeedButton4")),
        ("log_clear", g("Ulog.dfm", "SpeedButton1")),
        ("log_save", g("Ulog.dfm", "SpeedButton2")),
        # Settings window (Usettings.dfm)
        ("header_settings", i32("Usettings.dfm", "Image329")),
        ("cat_general", il("Usettings.dfm", "ImageList1", 0)),
        ("cat_directories", il("Usettings.dfm", "ImageList1", 1)),
        ("cat_updater", il("Usettings.dfm", "ImageList1", 2)),
        ("cat_community", il("Usettings.dfm", "ImageList1", 3)),
        ("cat_misc", il("Usettings.dfm", "ImageList1", 4)),
        ("cat_advanced", il("Usettings.dfm", "ImageList1", 5)),
        ("cat_information", il("Usettings.dfm", "ImageList1", 6)),
        ("cat_donate", il("Usettings.dfm", "ImageList1", 7)),
        ("flag_en", il("Usettings.dfm", "ImageList3", 0)),
        ("btn_ok", g("Usettings.dfm", "BitBtn1")),
        ("btn_apply", g("Usettings.dfm", "BitBtn2")),
        ("btn_close", g("Usettings.dfm", "BitBtn3")),
        # Status bar
        ("status_db", il("Umain.dfm", "ImageList2", 38)),
        ("status_pin", il("Umain.dfm", "ImageList2", 25)),
    ]

    # Pick exact menu bitmaps for new_folder / load_profiles if present under known names.
    for k in dfms["Umain.dfm"]:
        if k.lower().startswith("loadselected") and "Bitmap.Data" in dfms["Umain.dfm"][k][1]:
            slots[15] = ("load_profiles", m("Umain.dfm", k))
        elif k.lower().startswith("addsection") and "Bitmap.Data" in dfms["Umain.dfm"][k][1]:
            slots[14] = ("new_folder", m("Umain.dfm", k))
        elif k.lower().startswith("delete1") and "Bitmap.Data" in dfms["Umain.dfm"][k][1]:
            pass

    # Write contact sheet PNG for visual verification.
    if args.sheet is not None:
        cols = 10
        cell = 66
        rows = (len(slots) + cols - 1) // cols
        sheet = Image.new("RGBA", (cols * cell, rows * cell + 28), (240, 240, 240, 255))
        draw = ImageDraw.Draw(sheet)
        draw.text((8, 6), f"Romulus icon atlas ({len(slots)} slots)", fill=(0, 0, 0, 255))
        for idx, (name, img) in enumerate(slots):
            r, c = divmod(idx, cols)
            x0 = c * cell + 4
            y0 = 28 + r * cell + 4
            box = 36
            for by in range(0, box, 6):
                for bx in range(0, box, 6):
                    col = (224, 224, 224, 255) if ((bx // 6 + by // 6) % 2 == 0) else (255, 255, 255, 255)
                    draw.rectangle([x0 + bx, y0 + by, x0 + bx + 5, y0 + by + 5], fill=col)
            iw, ih = img.size
            ox = x0 + (box - min(iw, box)) // 2
            oy = y0 + (box - min(ih, box)) // 2
            show = img if (iw <= box and ih <= box) else img.resize((box, box), Image.NEAREST)
            sheet.alpha_composite(show, (ox, oy))
            draw.text((x0, y0 + box + 1), f"{idx}:{name[:8]}", fill=(10, 10, 10, 255))
        args.sheet.parent.mkdir(parents=True, exist_ok=True)
        sheet.save(args.sheet)
        print(f"Wrote contact sheet: {args.sheet} ({len(slots)} icons)")

    # Emit portable C11 RGBA8 table.
    out_lines = [
        "/* Generated by tools/extract_romulus_icons.py from yonailo/romulus DFMs. */",
        "/* Straight-alpha sRGB RGBA8 icon buffers uploaded per window via ui.Window.upload_image. */",
        "#include <stdint.h>",
        "#include <string.h>",
        "",
        "typedef struct RomIconEntry {",
        "    const uint8_t *rgba;",
        "    uint32_t w;",
        "    uint32_t h;",
        "    uint32_t len;",
        "} RomIconEntry;",
        "",
    ]
    for idx, (name, img) in enumerate(slots):
        rgba = img.convert("RGBA").tobytes()
        w, h = img.size
        out_lines.append(f"/* {idx}: {name} ({w}x{h}) */")
        out_lines.append(f"static const uint8_t g_icon_{idx}[] = {{")
        for off in range(0, len(rgba), 24):
            chunk = ",".join(f"0x{b:02x}" for b in rgba[off : off + 24])
            out_lines.append(f"    {chunk},")
        out_lines.append("};")
    out_lines.append("")
    out_lines.append("static const RomIconEntry g_icons[] = {")
    for idx, (name, img) in enumerate(slots):
        w, h = img.size
        out_lines.append(f"    {{ g_icon_{idx}, {w}u, {h}u, {w * h * 4}u }}, /* {idx}: {name} */")
    out_lines.append("};")
    out_lines.append("")
    out_lines.append(f"#define ROM_ICON_COUNT {len(slots)}u")
    out_lines.append("")
    out_lines.append("uint32_t rommue_icon_info(uint32_t id, uint32_t *out_w, uint32_t *out_h) {")
    out_lines.append("    if (id >= ROM_ICON_COUNT) {")
    out_lines.append("        if (out_w != NULL) *out_w = 0u;")
    out_lines.append("        if (out_h != NULL) *out_h = 0u;")
    out_lines.append("        return 0u;")
    out_lines.append("    }")
    out_lines.append("    if (out_w != NULL) *out_w = g_icons[id].w;")
    out_lines.append("    if (out_h != NULL) *out_h = g_icons[id].h;")
    out_lines.append("    return g_icons[id].len;")
    out_lines.append("}")
    out_lines.append("")
    out_lines.append("uint32_t rommue_icon_copy(uint32_t id, uint8_t *dst, uint64_t cap) {")
    out_lines.append("    if (id >= ROM_ICON_COUNT || dst == NULL || cap < (uint64_t)g_icons[id].len) {")
    out_lines.append("        return 0u;")
    out_lines.append("    }")
    out_lines.append("    memcpy(dst, g_icons[id].rgba, (size_t)g_icons[id].len);")
    out_lines.append("    return g_icons[id].len;")
    out_lines.append("}")
    out_lines.append("")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("\n".join(out_lines), encoding="utf-8")
    print(f"Wrote {args.out} ({len(slots)} icons, {args.out.stat().st_size} bytes)")
    for idx, (name, img) in enumerate(slots):
        print(f"  {idx:3d}: {name} ({img.size[0]}x{img.size[1]})")


if __name__ == "__main__":
    sys.exit(main() or 0)
