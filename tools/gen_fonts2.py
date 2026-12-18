#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
新中式三色 UI 字库生成器（v4 · 字模管线 v2）
两条栅格化管线（1-bit 屏，不能有灰阶）：
  mono : 小字号(<=18px) 直接用 FreeType 单色栅格化(带 hinting/grid-fit)。
         旧管线(4x超采样+阈值110)会把 1px 细横(一/三/目/星期)判成白 -> 断线虚边；
         单色栅格化后每条横都是整行实像素，实测「一」在 13~15px 都是满宽 1px 横。
  ss   : 大字(36/86)与毛笔字(16/20/32) 8x 超采样 + LANCZOS 回收 + 阈值，笔锋更顺。
字形统一存为「紧凑裁切位图 + (adv,bx,bl) 索引」，运行时 gfont.h 查表 blit。

用法: python tools/gen_fonts2.py <输出目录>
"""
import sys, os
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONTDIR = os.path.join(HERE, '..', 'fonts')

SS = 8
_serif = os.path.join(FONTDIR, 'NotoSerifSC-VF.ttf')
if not os.path.exists(_serif):            # 若未随仓库提供，回退到 Windows 自带
    _serif = 'C:/Windows/Fonts/NotoSerifSC-VF.ttf'
FP = {
    'serif': _serif,
    'brush': os.path.join(FONTDIR, 'MaShanZheng-Regular.ttf'),
    'kai': os.path.join(FONTDIR, 'LXGWWenKai-Regular.ttf'),
}

WORDS = [
    # 日期 / 星期 / 干支 / 生肖
    "年月日星期一二三四五六日",
    "甲乙丙丁戊己庚辛壬癸子丑寅卯辰巳午未申酉戌亥",
    "鼠牛虎兔龙蛇马羊猴鸡狗猪",
    # 农历
    "初十廿卅七八九正冬腊闰月农历",
    # 节气 24
    "立春雨水惊蛰清明谷雨立夏小满芒种夏至小暑大暑立秋处暑白露秋分寒露霜降立冬小雪大雪冬至小寒大寒",
    # 天气
    "晴多云阴雨雷阵雾霾浮尘扬沙暴雪夹转无持续风大强微",
    "湿度空气优良轻中重度污染",
    # 预报标签 / 状态
    "今天明后更新离线今日课表节周末愉快获取失败载刷新",
    # 课程
    "语文数学英语体育与健康音乐科学美术劳动信息科技道德法治综合实践队会心育自习阅读写字书法编程手工足球篮球",
    # 城市（默认南京 + 常见）
    "南京苏州上海北京杭州无锡常州镇江扬州徐州",
    # 符号 / ASCII
    "℃°·",
    "0123456789:-~%/.,+() ",
    # 轮换诗句的末字（落款印）与新增诗句用字
    "人夜归能饮杯钓独寒江风晓",
]
REG = "".join(WORDS)

SUB15 = "星期一二三四五六日"
SUB18 = "年月日星期一二三四五六日0123456789 "

# (名字, 字体, 字号, 字重, 模式, 阈值, 字集)
ART = [
    ('F_A86', 'serif', 86, 'Black', 'ss', 110, "0123456789"),
    ('F_A36', 'serif', 36, 'Black', 'ss', 110, "0123456789-"),
    ('F_B32', 'brush', 32, None, 'ss', 110, "立春雨水惊蛰清明谷雨立夏小满芒种夏至小暑大暑立秋处暑白露秋分寒露霜降立冬小雪大雪冬至小寒大寒"),
    ('F_B20', 'brush', 20, None, 'ss', 96, "晚来天欲雪独钓寒江风雪夜归人能饮一杯无春眠不觉晓荷风送香气空山新雨后"),
]

REGULAR = [
    ('F_R14', 14, 'Medium', 'mono', 0, REG),
    ('F_R15', 15, 'Medium', 'mono', 0, REG),
    ('F_R18', 18, 'Bold', 'mono', 0, SUB18),
    ('F_S17', 17, None, 'mono', 0, "正二三四五六七八九十冬腊月"),   # 印章: 楷体 17px 单色（15px 宋体「冬」下半会断）
]


def get_font(key, size, weight):
    f = ImageFont.truetype(FP[key], int(size * SS))
    if weight:
        try:
            f.set_variation_by_name(weight)
        except Exception:
            pass
    return f


def _var(f, weight):
    if weight:
        try:
            f.set_variation_by_name(weight)
        except Exception:
            pass
    return f


def raster(key, size, weight, mode, thresh, ch):
    """返回 (w, h, bx, bl, adv, rows, asc, desc)，坐标 1x 像素，bl = 基线到字形顶部距离"""
    f1 = _var(ImageFont.truetype(FP[key], int(size)), weight)
    asc, desc = f1.getmetrics()
    adv = f1.getlength(ch)
    if mode == 'mono':
        pad = 6
        im = Image.new('1', (int(size * 2) + pad * 2, int(asc + desc) + pad * 2), 0)
        ImageDraw.Draw(im).text((pad, pad + asc), ch, font=f1, fill=1, anchor='ls')
        bb = im.getbbox()
        if bb is None:
            return 0, 0, 0, 0, adv, [], asc, desc
        x0, y0, x1, y1 = bb
        px = im.load()
        rows = [[1 if px[x, y] else 0 for x in range(x0, x1)] for y in range(y0, y1)]
        return x1 - x0, y1 - y0, x0 - pad, (pad + asc) - y0, adv, rows, asc, desc
    # ss: 8x 超采样 -> LANCZOS -> 阈值
    f8 = _var(ImageFont.truetype(FP[key], int(size * SS)), weight)
    asc8, desc8 = f8.getmetrics()
    Wpx = int(size * SS * 2.2) + 16
    Hpx = asc8 + desc8 + 24
    baseY = asc8 + 12
    im = Image.new('L', (Wpx, Hpx), 0)
    ImageDraw.Draw(im).text((16, baseY), ch, font=f8, fill=255, anchor='ls')
    small = im.resize((max(1, round(Wpx / SS)), max(1, round(Hpx / SS))), Image.LANCZOS)
    bw = small.point(lambda v: 255 if v >= thresh else 0)
    bb = bw.getbbox()
    if bb is None:
        return 0, 0, 0, 0, adv, [], asc, desc
    x0, y0, x1, y1 = bb
    rows = [[1 if bw.getpixel((x, y)) else 0 for x in range(x0, x1)] for y in range(y0, y1)]
    return x1 - x0, y1 - y0, x0 - 16 / SS, baseY / SS - y0, adv, rows, asc, desc


def emit(name, key, size, weight, mode, thresh, chars, out_dir):
    seen = set()
    blob = bytearray()
    idx = []
    asc = desc = 0
    missing = []
    for ch in chars:
        cp = ord(ch)
        if cp in seen:
            continue
        seen.add(cp)
        try:
            w, h, bx, bl, adv, rows, a, d = raster(key, size, weight, mode, thresh, ch)
        except Exception:
            missing.append(ch)
            continue
        asc, desc = int(round(a)), int(round(d))
        if w == 0 or h == 0:
            adv_i = max(1, int(round(adv)))
            idx.append((cp, len(blob), 0, 0, adv_i, 0, 0))
            continue
        bpr = (w + 7) // 8
        off = len(blob)
        for line in rows:
            b = bytearray(bpr)
            for c, v in enumerate(line):
                if v:
                    b[c >> 3] |= 0x80 >> (c & 7)
            blob += b
        idx.append((cp, off, w, h, int(round(adv)), int(round(bx)), int(round(bl))))
    bn = name.lower()
    fn = os.path.join(out_dir, 'gf_%s.h' % bn)
    L = ['// %s：%s %dpx %s，%d 字形（%s%s）' % (
        name, key, size, weight or '-', len(idx), mode,
        '' if mode == 'mono' else ' 阈值%u' % thresh), '#pragma once', '#include "gfont.h"', '']
    L.append('static const GFIdx %s_IDX[] = {' % name)
    for (cp, off, w, h, adv, bx, bl) in idx:
        L.append('  {%d,%d,%d,%d,%d,%d,%d},' % (cp, off, w, h, adv, bx, bl))
    L.append('};')
    L.append('static const uint8_t %s_BITS[] = {' % name)
    for i in range(0, len(blob), 24):
        L.append('  ' + ','.join('0x%02X' % b for b in blob[i:i + 24]) + ',')
    L.append('};')
    L.append('static const GFont %s = { %s_IDX, %s_BITS, %d, %d, %d };' % (name, name, name, len(idx), asc, desc))
    open(fn, 'w', encoding='utf-8').write('\n'.join(L) + '\n')
    print('%-6s %3d glyphs  blob %5d B  asc %d desc %d  %s' % (name, len(idx), len(blob), asc, desc, '缺:' + ''.join(missing) if missing else ''))
    return len(idx), len(blob)


if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    tot_g = tot_b = 0
    for name, size, wt, mode, th, chars in REGULAR:
        g, b = emit(name, 'serif', size, wt, mode, th, chars, out)
        tot_g += g; tot_b += b
    for name, key, size, wt, mode, th, chars in ART:
        g, b = emit(name, key, size, wt, mode, th, chars, out)
        tot_g += g; tot_b += b
    print('合计 %d 字形, 位图 %d B' % (tot_g, tot_b))
