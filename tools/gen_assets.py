"""Fonts and icons of Verilog_Debugger's LCD renderer.

outputs:
  rtl/rom/font_s.hex   small proportional font (Inter), 96 glyphs (ASCII 32..127), 2 bits per pixel,
                       address (g * FS_H + row) * FS_W + col
  rtl/rom/font_m.hex   mono font 6 x 11 (DejaVu Sans Mono, 1 bit per pixel), one 6-bit row per line,
                       address g * FM_H + row, bit c = column c
  rtl/rom/icons.hex    12 x 12 icons, 2 bits per pixel, address (i * 12 + row) * 12 + col (also appended to font_s.hex)
  rtl/rom/widths.hex   advance widths of the small font (5 bits)
  fw_la/assets.h       metrics, widths and icon numbers for the firmware
  host/assets_data.h   all bitmaps for the C reference renderer (host/raster.c)
SPDX-License-Identifier: MIT
"""
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INTER = '/usr/share/fonts/opentype/inter/Inter-Medium.otf'
MONO = '/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf'
FS_H, FS_W = 12, 9          # small font: rows, stored columns (max advance)
FM_H, FM_W = 11, 6          # mono font cell
IC = 12                     # icon size


def render_small():
    f0 = ImageFont.truetype(INTER, 11)
    bm, widths = [], []
    tab = max(int(round(f0.getlength(d))) for d in '0123456789')
    for code in range(32, 128):
        ch = chr(code) if code < 127 else '°'
        adv = f0.getlength(ch)
        w = max(1, min(FS_W, int(round(adv))))
        ox = 0
        if ch in '0123456789':
            ox = (tab - adv) / 2
            w = tab
        if adv > FS_W:                             # too wide (W, M, m, @...): condense horizontally
            wide = int(adv) + 3
            img = Image.new('L', (wide, FS_H), 0)
            ImageDraw.Draw(img).text((0, 9), ch, font=f0, fill=255, anchor='ls')
            img = img.resize((FS_W, FS_H), Image.LANCZOS)
            w = FS_W
        else:
            img = Image.new('L', (FS_W + 6, FS_H), 0)
            ImageDraw.Draw(img).text((ox, 9), ch, font=f0, fill=255, anchor='ls')
        a = np.array(img)[:, :FS_W].astype(np.int32)
        bm.append((a * 3 + 127) // 255)            # 2 bits per pixel
        widths.append(w)
    return np.array(bm), widths


def render_mono():
    f = ImageFont.truetype(MONO, 10)
    rows = []
    for code in range(32, 128):
        ch = chr(code) if code < 127 else '°'
        img = Image.new('1', (FM_W + 4, FM_H), 0)
        d = ImageDraw.Draw(img)
        d.fontmode = '1'
        d.text((0, 8), ch, font=f, fill=1, anchor='ls')
        a = np.array(img)[:, :FM_W].astype(np.int32)
        rows.append(a)
    return np.array(rows)


# ---------------------------------------------------------------- icons (drawn at 4x, box-filtered)
S = IC * 4


def canvas():
    img = Image.new('L', (S, S), 0)
    return img, ImageDraw.Draw(img)


def fin(img):
    a = np.array(img.resize((IC, IC), Image.BOX)).astype(np.int32)
    return (a * 3 + 127) // 255                     # icons: 2 bits per pixel, like the small font


def ic_zoom(kind):
    def f():
        img, d = canvas()
        d.ellipse([4, 4, 32, 32], outline=255, width=5)
        d.line([(28, 28), (44, 44)], fill=255, width=7)
        d.line([(11, 18), (25, 18)], fill=255, width=5)
        if kind == 'in':
            d.line([(18, 11), (18, 25)], fill=255, width=5)
        return fin(img)
    return f


def ic_fit():
    img, d = canvas()
    d.rectangle([2, 8, 45, 39], outline=255, width=4)
    d.line([(10, 24), (37, 24)], fill=255, width=4)
    d.polygon([(8, 24), (16, 16), (16, 32)], fill=255)
    d.polygon([(39, 24), (31, 16), (31, 32)], fill=255)
    return fin(img)


def ic_tri(direction, bar=False):
    def f():
        img, d = canvas()
        if direction == 'l':
            d.polygon([(36, 6), (12, 24), (36, 42)], fill=255)
            if bar:
                d.rectangle([4, 6, 10, 42], fill=255)
        elif direction == 'r':
            d.polygon([(12, 6), (36, 24), (12, 42)], fill=255)
            if bar:
                d.rectangle([38, 6, 44, 42], fill=255)
        elif direction == 'd':
            d.polygon([(6, 14), (42, 14), (24, 38)], fill=255)
        return fin(img)
    return f


def ic_edge(direction):
    def f():
        img, d = canvas()
        if direction == 'r':
            d.line([(2, 38), (20, 38), (20, 10), (34, 10)], fill=255, width=5, joint='curve')
            d.polygon([(32, 2), (46, 10), (32, 18)], fill=255)
        else:
            d.line([(46, 38), (28, 38), (28, 10), (14, 10)], fill=255, width=5, joint='curve')
            d.polygon([(16, 2), (2, 10), (16, 18)], fill=255)
        return fin(img)
    return f


def ic_run():
    img, d = canvas()
    d.polygon([(10, 4), (42, 24), (10, 44)], fill=255)
    return fin(img)


def ic_halt():
    img, d = canvas()
    d.rectangle([8, 6, 19, 42], fill=255)
    d.rectangle([28, 6, 39, 42], fill=255)
    return fin(img)


def ic_stepc():
    img, d = canvas()
    d.line([(2, 36), (12, 36), (12, 12), (26, 12), (26, 36), (32, 36)], fill=255, width=5)
    d.polygon([(34, 26), (46, 36), (34, 46)], fill=255)
    return fin(img)


def ic_stepi():
    img, d = canvas()
    d.arc([4, 8, 40, 44], 180, 340, fill=255, width=6)
    d.polygon([(30, 24), (46, 24), (40, 40)], fill=255)
    d.rectangle([4, 40, 18, 46], fill=255)
    return fin(img)


def ic_trig():
    img, d = canvas()
    d.line([(2, 40), (20, 40), (20, 8), (46, 8)], fill=255, width=5)
    d.ellipse([13, 17, 27, 31], fill=255)
    return fin(img)


def ic_mark():
    img, d = canvas()
    d.polygon([(10, 2), (38, 2), (24, 16)], fill=255)
    d.rectangle([21, 10, 27, 46], fill=255)
    return fin(img)


def ic_check():
    img, d = canvas()
    d.line([(6, 24), (18, 38), (42, 8)], fill=255, width=7, joint='curve')
    return fin(img)


def ic_dot():
    img, d = canvas()
    d.ellipse([10, 10, 38, 38], fill=255)
    return fin(img)


def ic_reset():
    img, d = canvas()
    d.arc([6, 6, 42, 42], 40, 330, fill=255, width=6)
    d.polygon([(30, 2), (46, 12), (30, 22)], fill=255)
    return fin(img)


def ic_pc():
    img, d = canvas()
    d.polygon([(6, 8), (40, 24), (6, 40)], fill=255)
    return fin(img)


def ic_box():
    img, d = canvas()
    d.rectangle([4, 4, 43, 43], outline=255, width=4)
    return fin(img)


def ic_menu():
    img, d = canvas()
    for y in (8, 21, 34):
        d.rectangle([4, y, 44, y + 6], fill=255)
    return fin(img)


ICONS = [('ZOUT', ic_zoom('out')), ('ZFIT', ic_fit), ('ZIN', ic_zoom('in')), ('FIRST', ic_tri('l', True)),
         ('LEFT', ic_tri('l')), ('RIGHT', ic_tri('r')), ('LAST', ic_tri('r', True)), ('EDGEL', ic_edge('l')),
         ('EDGER', ic_edge('r')), ('RUN', ic_run), ('HALT', ic_halt), ('STEPC', ic_stepc), ('STEPI', ic_stepi),
         ('TRIG', ic_trig), ('MARK', ic_mark), ('CHECK', ic_check), ('TRIR', ic_tri('r')), ('TRID', ic_tri('d')),
         ('DOT', ic_dot), ('PC', ic_pc)]                    # 20 icons: the glyph ROM is full


def main():
    os.makedirs(f'{ROOT}/rtl/rom', exist_ok=True)
    fs, ws = render_small()
    fm = render_mono()
    ic = np.array([f() for _, f in ICONS])
    assert len(ic) <= 28

    def hexfile(name, vals):
        open(f'{ROOT}/rtl/rom/{name}', 'w').write('\n'.join('%x' % v for v in vals) + '\n')
    # one glyph ROM of 16384 two-bit entries (two block RAMs): the small font (96 x 12 x 9), the icons from
    # GLYPH_IC = 10368 (20 x 12 x 12), the mono font from GLYPH_M = 13248 at one bit per pixel, two pixels per
    # entry (glyphs 0..94: 95 x 11 x 6 pixels; the degree sign is not in the mono font)
    assert len(ic) == 20
    mp = fm[:95].flatten()
    mono = [int(mp[2 * k]) | (int(mp[2 * k + 1]) << 1 if 2 * k + 1 < len(mp) else 0) for k in range((len(mp) + 1) // 2)]
    rom = np.concatenate([fs.flatten(), ic.flatten(), np.array(mono)])
    assert len(rom) <= 16384, len(rom)
    hexfile('font_s.hex', rom)
    mrows = [int(sum(int(b) << c for c, b in enumerate(r))) for g in fm for r in g]
    hexfile('font_m.hex', mrows)
    hexfile('icons.hex', ic.flatten())
    hexfile('widths.hex', ws)
    with open(f'{ROOT}/fw_la/assets.h', 'w') as fo:
        fo.write('/* generated by tools/gen_assets.py */\n#pragma once\n')
        fo.write(f'#define FONT_S_H {FS_H}\n#define FONT_S_W {FS_W}\n#define FONT_M_H {FM_H}\n#define FONT_M_W {FM_W}\n#define ICON_SZ {IC}\n')
        fo.write('static const unsigned char font_w[96] = {' + ','.join(map(str, ws)) + '};\n')
        for i, (n, _) in enumerate(ICONS):
            fo.write(f'#define IC_{n} {i}\n')
    with open(f'{ROOT}/host/assets_data.h', 'w') as fo:
        fo.write('/* generated by tools/gen_assets.py */\n#pragma once\n')
        fo.write(f'#define FONT_S_H {FS_H}\n#define FONT_S_W {FS_W}\n#define FONT_M_H {FM_H}\n#define FONT_M_W {FM_W}\n#define ICON_SZ {IC}\n')
        fo.write('static const unsigned char font_w[96] = {' + ','.join(map(str, ws)) + '};\n')
        fo.write('static const unsigned char font_s_bm[] = {' + ','.join(map(str, fs.flatten())) + '};\n')
        fo.write('static const unsigned char font_m_rows[] = {' + ','.join(map(str, mrows)) + '};\n')
        fo.write('static const unsigned char icon_bm[] = {' + ','.join(map(str, ic.flatten())) + '};\n')
    # preview
    prev = Image.new('L', (32 * 10, 3 * FS_H + 3 * FM_H + 20 + IC), 0)
    for i in range(96):
        prev.paste(Image.fromarray((fs[i] * 85).astype(np.uint8)), ((i % 32) * 10, (i // 32) * FS_H))
        prev.paste(Image.fromarray((fm[i] * 255).astype(np.uint8)), ((i % 32) * 7, 3 * FS_H + 4 + (i // 32) * FM_H))
    for i in range(len(ic)):
        prev.paste(Image.fromarray((ic[i] * 17).astype(np.uint8)), (i * 13, 3 * FS_H + 3 * FM_H + 10))
    prev.resize((prev.width * 3, prev.height * 3), Image.NEAREST).save(f'{ROOT}/tools/assets_preview.png')
    print('small font', fs.shape, 'mono', fm.shape, 'icons', ic.shape)


if __name__ == '__main__':
    main()
