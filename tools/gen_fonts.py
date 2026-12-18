#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
墨水屏点阵字库生成器（FreeType MONO = 带 hinting 的 1bit 渲染，比 PIL 阈值清楚很多）

用法：python gen_fonts.py <输出目录>
生成：
  cn16.h  CNA     16px 中文（SimHei，回退 雅黑/宋体）
  cn20.h  CN20    20px 中文
  asc16.h ASC16   16px 拉丁/数字（变宽）
  asc20.h ASC20   20px 拉丁/数字（变宽）
  dig40.h DIG40   40px 数字（雅黑 Bold）
  dig52.h DIG52   52px 数字（雅黑 Bold）
"""
import sys, os, freetype

FONTS_CJK = ['C:/Windows/Fonts/simhei.ttf', 'C:/Windows/Fonts/msyh.ttc', 'C:/Windows/Fonts/simsun.ttc']
FONT_DIG  = ['C:/Windows/Fonts/msyhbd.ttc', 'C:/Windows/Fonts/simhei.ttf']

CJK_CHARS = ("年月日星期一二三四五六七八九十百千初正冬腊闰廿卅农历甲乙丙丁戊己庚辛壬癸"
             "子丑寅卯辰巳午未申酉戌亥鼠牛虎兔龙蛇马羊猴鸡狗猪立春分至明清谷满芒种夏暑"
             "处秋白露寒霜降雪小大语文数学习与英体育健康音乐科美术劳动信息技道德法治综合"
             "实践队会心读本晴多云阴雨雷阵雾霾风温湿度空气优良污染南京余班今课表决前末考"
             "试假放接送天更新惊蛰活级北录后周愉快预报℃°∵")
ASC_CHARS = "0123456789:/%~. -+()CkmhCKMW"
DIG_CHARS = "0123456789-.~°"

FLAGS = freetype.FT_LOAD_TARGET_MONO | freetype.FT_LOAD_RENDER


def face_for(paths, ch):
    for p in paths:
        f = freetype.Face(p)
        if f.get_char_index(ch) != 0 or ch in ' ':
            return f
    return None


def render(face, size, ch):
    face.set_pixel_sizes(0, size)
    face.load_char(ch, FLAGS)
    g = face.glyph
    bm = g.bitmap
    rows = []
    for r in range(bm.rows):
        line = []
        for c in range(bm.width):
            byte = bm.buffer[r * bm.pitch + (c >> 3)]
            line.append((byte >> (7 - (c & 7))) & 1)
        rows.append(line)
    return rows, bm.width, bm.rows, g.bitmap_left, g.bitmap_top, g.advance.x / 64.0


def probe(chars, size, paths):
    """先扫一遍，取统一基线（bitmap_top 最大值）和最大下降"""
    top, bot = 0, 0
    for ch in chars:
        f = face_for(paths, ch)
        if not f:
            continue
        rows, w, h, left, t, adv = render(f, size, ch)
        top = max(top, t)
        bot = max(bot, h - t)
    return top, bot


def pack(rows, w, h, W, H, xoff, yoff):
    """把位图塞进 W x H 的格子，返回每行整数（bit0 = 最左像素），左对齐"""
    out = []
    for r in range(H):
        v = 0
        sr = r - yoff
        if 0 <= sr < h:
            for c in range(w):
                if rows[sr][c]:
                    x = c + xoff
                    if 0 <= x < W:
                        v |= 1 << x
        out.append(v)
    return out


def fmt(v, W):
    return '0x%0*x' % ((W + 3) // 4, v)


def gen_cjk(chars, size, cell, top, out_path, hdr, struct, rows_t, comment):
    lines = [comment, '#pragma once', '#include <stdint.h>', '', f'struct {struct} {{ uint16_t code; {rows_t} rows[{cell}]; }};', '']
    body, seen, missing = [], [], []
    for ch in chars:
        f = face_for(FONTS_CJK, ch)
        if not f:
            missing.append(ch); continue
        cp = ord(ch)
        if cp > 0xFFFF or cp in seen:
            continue
        seen.append(cp)
        rows, w, h, left, t, adv = render(f, size, ch)
        # 中文按 size 宽格子，水平居中
        xoff = max(0, (cell - int(round(adv))) // 2 + left) if adv else left
        yoff = top - t
        vals = pack(rows, w, h, cell, cell, xoff, yoff)
        body.append('  {0x%04X, {%s}}, // %s' % (cp, ','.join(fmt(v, cell) for v in vals), ch))
    lines.append(f'static const {struct} {hdr}[] PROGMEM = {{')
    lines += body
    lines.append('};')
    lines.append(f'static const uint8_t {hdr}_COUNT = {len(seen)};')
    open(out_path, 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
    return len(seen), missing


def gen_asc(chars, size, cell, out_path, hdr, struct, rows_t, comment):
    top, bot = probe(chars, size, FONTS_CJK)
    lines = [comment, '#pragma once', '#include <stdint.h>', '',
             f'struct {struct} {{ char ch; uint8_t w; {rows_t} rows[{cell}]; }};', '']
    body = []
    for ch in chars:
        f = face_for(FONTS_CJK, ch)
        if not f:
            continue
        rows, w, h, left, t, adv = render(f, size, ch)
        if w == 0:                      # 空格
            body.append("  {' ', 4, {%s}}, // space" % ','.join(['0'] * cell))
            continue
        yoff = top - t
        vals = pack(rows, w, h, 32, cell, 0, yoff)
        body.append("  {'%s', %d, {%s}}, // %s" % (ch if ch != '\\' else '\\\\', w,
                                                   ','.join(fmt(v, 32) for v in vals), ch))
    lines.append(f'static const {struct} {hdr}[] PROGMEM = {{')
    lines += body
    lines.append('};')
    lines.append(f'static const uint8_t {hdr}_COUNT = {len(body)};')
    open(out_path, 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
    return len(body)


def gen_dig(chars, size, out_path, hdr, struct, comment):
    top, bot = probe(chars, size, FONT_DIG)
    cell = top + bot
    lines = [comment, '#pragma once', '#include <stdint.h>', '',
             f'struct {struct} {{ char ch; uint8_t w; uint32_t rows[{cell}]; }};', '']
    body = []
    for ch in chars:
        f = face_for(FONT_DIG, ch)
        if not f:
            continue
        rows, w, h, left, t, adv = render(f, size, ch)
        yoff = top - t
        vals = pack(rows, w, h, 32, cell, 0, yoff)
        body.append("  {'%s', %d, {%s}}, // %s" % (ch, w, ','.join(fmt(v, 32) for v in vals), ch))
    lines.append(f'static const {struct} {hdr}[] PROGMEM = {{')
    lines += body
    lines.append('};')
    lines.append(f'static const uint8_t {hdr}_COUNT = {len(body)};')
    open(out_path, 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
    return len(body), cell


if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    chars16 = [c for c in CJK_CHARS if c.strip()]
    for size, cell, hn, fn, st, rt in [(16, 16, 'CNA', 'cn16.h', 'Cn16', 'uint16_t'),
                                      (20, 20, 'CN20', 'cn20.h', 'Cn20', 'uint32_t')]:
        top, bot = probe(chars16, size, FONTS_CJK)
        if top + bot > cell:
            print(f'  ! {size}px 需要 {top + bot} 行，格子 {cell}，会裁切')
        n, miss = gen_cjk(chars16, size, cell, top, os.path.join(out, fn), hn, st, rt,
                          f'// {size}x{size} 中文点阵（SimHei + FreeType MONO hinting，{len(chars16)} 字）')
        print(f'{fn}: {n} 字  top={top} bot={bot} 缺字={miss}')
    for size, cell, hn, fn, st in [(16, 16, 'ASC16', 'asc16.h', 'Asc16'), (20, 20, 'ASC20', 'asc20.h', 'Asc20')]:
        rt = 'uint16_t' if size == 16 else 'uint32_t'
        n = gen_asc(ASC_CHARS, size, cell, os.path.join(out, fn), hn, st, rt,
                    f'// {size}px 高拉丁/数字点阵（变宽，左对齐）')
        print(f'{fn}: {n} 字')
    for size, hn, fn, st in [(40, 'DIG40', 'dig40.h', 'Dig40'), (52, 'DIG52', 'dig52.h', 'Dig52')]:
        n, cell = gen_dig(DIG_CHARS, size, os.path.join(out, fn), hn, st,
                          f'// {size}px 高数字（雅黑 Bold）+ 行数 {size} 左右')
        print(f'{fn}: {n} 字 rows={cell}')
