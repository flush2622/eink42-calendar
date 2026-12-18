# -*- coding: utf-8 -*-
"""400x300 三色墨水屏（黑/白/红）UI 效果图渲染器。
用法: python tools/render_ui.py [A|B|C|all]
输出: D:/Hermes/EInk/ui_preview/ui_{A,B,C}.png (400x300 真分辨率) 及 @2x 放大图。
原理: 4x 超采样绘制 -> LANCZOS 缩小 -> 阈值量化成 1-bit 黑层/红层 -> 合成 3 色。
"""
import os, sys
from PIL import Image, ImageDraw, ImageFont

W, H, SS = 400, 300, 4
HERE = os.path.dirname(os.path.abspath(__file__))
FONTDIR = os.path.join(HERE, '..', 'fonts')
def _f(name, sysname=None):
    p = os.path.join(FONTDIR, name)
    if os.path.exists(p):
        return p
    return os.path.join('C:/Windows/Fonts', sysname or name)
FP = {
    'sans':   _f('NotoSansSC-VF.ttf'),
    'serif':  _f('NotoSerifSC-VF.ttf'),
    'wenkai': _f('LXGWWenKai-Regular.ttf'),
    'smiley': _f('smiley/SmileySans-Oblique.ttf'),
    'bebas':  _f('BebasNeue-Regular.ttf'),
    'barlow': _f('Barlow-SemiBold.ttf'),
    'barlowb':_f('Barlow-Bold.ttf'),
    'brush':  _f('MaShanZheng-Regular.ttf'),
}
BLACK = (20, 20, 20)
RED = (176, 32, 32)
WHITE = (255, 255, 255)
OUT = 'D:/Hermes/EInk/ui_preview'

LOG = []


class Sheet:
    def __init__(self, w=W, h=H):
        self.w, self.h = w, h
        sz = (w * SS, h * SS)
        self.b = Image.new('L', sz, 0)
        self.r = Image.new('L', sz, 0)
        self.db = ImageDraw.Draw(self.b)
        self.dr = ImageDraw.Draw(self.r)
        self.cache = {}

    # ---------- fonts ----------
    def font(self, key, size, weight=None):
        k = (key, size, weight)
        if k in self.cache:
            return self.cache[k]
        f = ImageFont.truetype(FP[key], int(round(size * SS)))
        if weight:
            try:
                f.set_variation_by_name(weight)
            except Exception:
                pass
        self.cache[k] = f
        return f

    # ---------- primitives ----------
    def _d(self, color):
        if color == 'k':
            return self.db, 255
        if color == 'r':
            return self.dr, 255
        if color == 'knock':
            return None, 0
        raise ValueError(color)

    def _both(self, color):
        """返回 [(draw, value)] 列表；knock 同时擦除黑层与红层。"""
        if color == 'knock':
            return [(self.db, 0), (self.dr, 0)]
        d, v = self._d(color)
        return [(d, v)]

    def _put(self, x, y, s, f, color, anchor, track):
        if color == 'knock':
            targets = [(self.db, 0), (self.dr, 0)]
        else:
            d, v = self._d(color)
            targets = [(d, v)]
        for d, v in targets:
            if track == 0:
                d.text((x * SS, y * SS), s, font=f, fill=v, anchor=anchor)
            else:
                # 手动字距：按 anchor 的水平部分展开
                total = self.width(s, None, f, track)
                ha = anchor[0]
                cx = x - (total if ha == 'r' else total / 2 if ha == 'm' else 0)
                a2 = 'l' + anchor[1]
                for ch in s:
                    d.text((cx * SS, y * SS), ch, font=f, fill=v, anchor=a2)
                    cx += f.getlength(ch) / SS + track

    def text(self, x, y, s, key, size, color='k', anchor='la', weight=None, track=0):
        f = self.font(key, size, weight)
        self._put(x, y, s, f, color, anchor, track)
        self._log(x, y, s, f, anchor, track)
        return self.width(s, key, f, track)

    def width(self, s, key, f=None, track=0):
        if f is None:
            f = self.font(key, 12)
        if track == 0:
            return f.getlength(s) / SS
        return sum(f.getlength(c) / SS + track for c in s) - track

    def _log(self, x, y, s, f, anchor, track):
        try:
            bb = f.getbbox(s, anchor=anchor)
        except Exception:
            return
        x0 = x + bb[0] / SS; x1 = x + bb[2] / SS
        y0 = y + bb[1] / SS; y1 = y + bb[3] / SS
        flag = ''
        if x0 < 0 or y0 < 0 or x1 > self.w or y1 > self.h:
            flag = '  <<< OUT OF PANEL'
        LOG.append('  [%4.1f,%4.1f]-[%4.1f,%4.1f] %s%s' % (x0, y0, x1, y1, s[:16], flag))

    def rrect(self, x0, y0, x1, y1, r=0, color='k'):
        for d, v in self._both(color):
            d.rounded_rectangle([x0 * SS, y0 * SS, x1 * SS, y1 * SS], radius=r * SS, fill=v)

    def rect(self, x0, y0, x1, y1, color='k'):
        for d, v in self._both(color):
            d.rectangle([x0 * SS, y0 * SS, x1 * SS, y1 * SS], fill=v)

    def frame(self, x0, y0, x1, y1, width=1, color='k', r=0):
        for d, v in self._both(color):
            d.rounded_rectangle([x0 * SS, y0 * SS, x1 * SS, y1 * SS], radius=r * SS,
                                outline=v, width=max(1, int(round(width * SS))))

    def line(self, x0, y0, x1, y1, width=1, color='k'):
        for d, v in self._both(color):
            d.line([x0 * SS, y0 * SS, x1 * SS, y1 * SS], fill=v,
                   width=max(1, int(round(width * SS))))

    def circle(self, cx, cy, r, color='k', width=1):
        d, v = self._d(color)
        d.ellipse([(cx - r) * SS, (cy - r) * SS, (cx + r) * SS, (cy + r) * SS],
                  outline=v, width=max(1, int(round(width * SS))))

    # ---------- output ----------
    def save(self, path, thresh=110, dither=False):
        gb = self.b.resize((self.w, self.h), Image.LANCZOS)
        gr = self.r.resize((self.w, self.h), Image.LANCZOS)
        if dither:
            tb = gb.convert('1')   # Pillow 内置 Floyd-Steinberg
            tr = gr.convert('1')
        else:
            tb = gb.point(lambda v: 255 if v >= thresh else 0)
            tr = gr.point(lambda v: 255 if v >= thresh else 0)
        img = Image.new('RGB', (self.w, self.h), WHITE)
        px = img.load(); pb = tb.load(); pr = tr.load()
        for yy in range(self.h):
            for xx in range(self.w):
                if pb[xx, yy]:
                    px[xx, yy] = BLACK
                elif pr[xx, yy]:
                    px[xx, yy] = RED
        img.save(path)
        img.resize((self.w * 2, self.h * 2), Image.NEAREST).save(path.replace('.png', '@2x.png'))
        return img


# ============================ 数据 ============================
D = dict(
    y="2026年12月", day="15", wk="星期二",
    lunar="农历冬月初七", ganzhi="丙午年 · 马", term="7天后冬至",
    air="空气 优", hum="湿度 79%",
    city="南京", live="多云", temp="2",
    fc=[("今天", "小雪转暴雪", "-1~0"), ("明天", "小雨转多云", "1~5"), ("后天", "多云转晴", "2~8")],
    tt=["语文", "数学", "英语", "体育", "音乐", "美术"],
)
# 2026-12 月历：1 号是星期二(idx=2)，31 天
MONTH_FIRST, MONTH_DAYS = 2, 31
WD = ["日", "一", "二", "三", "四", "五", "六"]


# ============================ 方案 A ============================
def draw_A():
    s = Sheet()
    # 顶栏
    s.text(12, 20, D['y'], 'sans', 15, 'k', 'lm', 'Medium', track=0.5)
    s.text(388, 20, D['wk'], 'sans', 15, 'k', 'rm', 'Medium', track=0.5)
    s.line(12, 32, 388, 32, 1)

    # 左：巨号日期
    s.text(6, 124, D['day'], 'bebas', 116, 'k', 'ls')
    s.line(12, 134, 96, 134, 3, 'r')
    s.text(12, 150, D['lunar'], 'sans', 13, 'k', 'lm', 'Medium')
    s.text(12, 168, D['ganzhi'], 'sans', 12, 'k', 'lm', 'Regular')
    s.rect(12, 180, 14.5, 190, 'r')
    s.text(19, 185, D['term'], 'sans', 12, 'r', 'lm', 'Regular')

    # 右：月历
    x0, cw = 148, (388 - 148) / 7.0
    for i in range(7):
        cx = x0 + i * cw + cw / 2
        s.text(cx, 46, WD[i], 'sans', 12, 'r' if i in (0, 6) else 'k', 'mm', 'Medium')
    for d in range(1, MONTH_DAYS + 1):
        idx = MONTH_FIRST + d - 1
        c, r = idx % 7, idx // 7
        cx = x0 + c * cw + cw / 2
        cy = 58 + r * 22 + 10
        if d == int(D['day']):
            s.rrect(cx - 13, cy - 9.5, cx + 13, cy + 9.5, 5, 'r')
            s.text(cx, cy, str(d), 'barlow', 14, 'knock', 'mm')
        else:
            s.text(cx, cy, str(d), 'barlow', 14, 'r' if c in (0, 6) else 'k', 'mm')

    s.line(12, 194, 388, 194, 1)

    # 下左：天气
    s.text(12, 210, D['city'], 'sans', 15, 'k', 'lm', 'Medium')
    s.text(48, 210, D['live'], 'sans', 15, 'r', 'lm', 'Medium')
    s.text(6, 258, D['temp'], 'bebas', 46, 'k', 'ls')
    wtw = s.width(D['temp'], 'bebas', s.font('bebas', 46))
    s.text(6 + wtw + 2, 240, "℃", 'sans', 16, 'k', 'lm', 'Medium')
    s.text(78, 232, D['hum'], 'sans', 11, 'k', 'lm', 'Regular')
    s.text(78, 248, D['air'], 'sans', 11, 'r', 'lm', 'Regular')
    for i, (lab, ty, rng) in enumerate(D['fc']):
        yy = 262 + i * 13
        s.text(12, yy, lab, 'sans', 11, 'k', 'lm', 'Medium')
        s.text(40, yy, ty, 'sans', 11, 'k', 'lm', 'Regular')
        s.text(170, yy, rng, 'barlow', 12, 'k', 'rm')

    s.line(186, 198, 186, 296, 1)

    # 下右：课表
    s.text(198, 208, "今日课表", 'sans', 13, 'k', 'lm', 'Medium', track=0.5)
    s.line(198, 220, 388, 220, 1, 'r')
    for i, sub in enumerate(D['tt']):
        yy = 228 + i * 12.5
        s.text(212, yy, str(i + 1), 'bebas', 14, 'r', 'rm')
        s.text(220, yy, sub, 'sans', 13, 'k', 'lm', 'Regular')
        if i < 5:
            s.line(198, yy + 6.2, 388, yy + 6.2, 0.4, 'k')
    return s


# ============================ 方案 B ============================
def draw_B():
    s = Sheet()
    # 双线信笺边框
    s.frame(4, 4, 396, 296, 1.8, 'k')
    s.frame(9.5, 9.5, 390.5, 290.5, 0.7, 'k')

    # 页眉
    s.text(200, 26, "二〇二六年十二月", 'wenkai', 15, 'k', 'mm', track=2.5)
    s.line(120, 40, 280, 40, 0.6, 'k')

    # 左：竖排大字（农历日）
    s.text(64, 74, "初", 'wenkai', 86, 'k', 'mm')
    s.text(64, 164, "七", 'wenkai', 86, 'r', 'mm')
    # 竖线
    s.line(126, 52, 126, 280, 0.6, 'k')

    # 右上：公历 + 周
    s.text(140, 62, "15", 'wenkai', 40, 'k', 'ls')
    w15 = s.width("15", 'wenkai', s.font('wenkai', 40))
    s.text(140 + w15 + 6, 62, "日", 'wenkai', 14, 'k', 'ls')
    s.text(140, 76, D['wk'], 'wenkai', 14, 'k', 'lm', track=1)
    s.text(238, 76, D['ganzhi'], 'wenkai', 12, 'k', 'lm')

    # 节气印记（红印）
    s.rrect(330, 48, 380, 72, 4, 'r')
    s.text(355, 60, "冬至", 'wenkai', 14, 'knock', 'mm', track=1)
    s.text(355, 80, "7天后", 'wenkai', 10, 'r', 'mm')

    # 月历（小号）
    x0, cw = 140, (382 - 140) / 7.0
    for i in range(7):
        cx = x0 + i * cw + cw / 2
        s.text(cx, 104, WD[i], 'wenkai', 11, 'r' if i in (0, 6) else 'k', 'mm')
    for d in range(1, MONTH_DAYS + 1):
        idx = MONTH_FIRST + d - 1
        c, r = idx % 7, idx // 7
        cx = x0 + c * cw + cw / 2
        cy = 116 + r * 17 + 8
        if d == int(D['day']):
            s.circle(cx, cy, 8.5, 'r', 1.2)
            s.text(cx, cy, str(d), 'wenkai', 12, 'r', 'mm')
        else:
            s.text(cx, cy, str(d), 'wenkai', 12, 'r' if c in (0, 6) else 'k', 'mm')

    s.line(140, 218, 382, 218, 0.6, 'k')

    # 下左：天气
    s.text(140, 236, D['city'], 'wenkai', 15, 'k', 'lm')
    s.text(178, 236, D['live'], 'wenkai', 15, 'r', 'lm')
    s.text(238, 236, D['temp'] + "℃", 'wenkai', 15, 'k', 'lm')
    s.text(140, 256, D['fc'][0][0] + " " + D['fc'][0][1], 'wenkai', 11, 'k', 'lm')
    s.text(140, 272, D['fc'][1][0] + " " + D['fc'][1][1] + " " + D['fc'][1][2], 'wenkai', 11, 'k', 'lm')

    # 下右：课表
    s.text(268, 236, "今日课表", 'wenkai', 12, 'k', 'lm')
    s.line(268, 246, 382, 246, 0.5, 'k')
    for i, sub in enumerate(D['tt'][:4]):
        yy = 258 + i * 11
        s.text(272, yy, str(i + 1) + ".", 'wenkai', 10, 'k', 'lm')
        s.text(288, yy, sub, 'wenkai', 11, 'k', 'lm')
    return s


# ============================ 方案 C ============================
def draw_C():
    # 半分辨率 200x150 画，再硬边放大 2 倍
    hw, hh = 200, 150
    s = Sheet(hw, hh)
    # 外框
    s.frame(1.5, 1.5, hw - 1.5, hh - 1.5, 1.2, 'k')
    # 顶栏（黑底白字）
    s.rect(3, 3, hw - 3, 15, 'k')
    s.text(5, 9.5, "2026.12.15", 'bebas', 10, 'knock', 'lm')
    s.text(hw - 5, 9.5, "星期二", 'sans', 8, 'knock', 'rm', 'Bold')

    # 左：日期
    s.text(4, 52, "15", 'bebas', 52, 'k', 'ls')
    s.text(6, 62, "农历冬月初七", 'sans', 8, 'k', 'lm', 'Bold')
    s.text(6, 74, "7天后冬至", 'sans', 8, 'r', 'lm', 'Bold')
    s.text(6, 86, "丙午·马", 'sans', 8, 'k', 'lm')

    # 右：月历
    x0, cw = 84, (196 - 84) / 7.0
    for i in range(7):
        cx = x0 + i * cw + cw / 2
        s.text(cx, 30, WD[i], 'sans', 7, 'r' if i in (0, 6) else 'k', 'mm', 'Bold')
    for d in range(1, MONTH_DAYS + 1):
        idx = MONTH_FIRST + d - 1
        c, r = idx % 7, idx // 7
        cx = x0 + c * cw + cw / 2
        cy = 38 + r * 11 + 5
        if d == int(D['day']):
            s.rect(cx - 6, cy - 5, cx + 6, cy + 5, 'r')
            s.text(cx, cy, str(d), 'bebas', 10, 'knock', 'mm')
        else:
            s.text(cx, cy, str(d), 'bebas', 10, 'r' if c in (0, 6) else 'k', 'mm')

    s.line(3, 104, hw - 3, 104, 0.8, 'k')

    # 左下：天气（只留今明两天）
    s.text(5, 114, D['city'] + " " + D['live'], 'sans', 8, 'k', 'lm', 'Bold')
    s.text(5, 126, D['temp'] + "℃", 'bebas', 22, 'k', 'ls')
    s.text(44, 130, "今天 " + D['fc'][0][1], 'sans', 7.5, 'k', 'lm')
    s.text(44, 142, "明天 " + D['fc'][1][1], 'sans', 7.5, 'k', 'lm')

    s.line(104, 108, 104, hh - 3, 0.6, 'k')

    # 右下课表（5 行）
    for i, sub in enumerate(D['tt'][:5]):
        yy = 112 + i * 7.2
        s.text(110, yy, str(i + 1), 'bebas', 10, 'r', 'rm')
        s.text(114, yy, sub, 'sans', 8, 'k', 'lm', 'Bold')
    return s


# ============================ 方案 D 新中式（对齐参考图） ============================
TT_TIMES = ["8:20", "9:05", "10:25", "11:15", "13:30", "14:45"]


def _ridge(s, pts, w=0.8, color='k'):
    d, v = s._d(color)
    d.line([(x * SS, y * SS) for x, y in pts], fill=v,
           width=max(1, int(round(w * SS))), joint='curve')


def draw_D():
    import math
    s = Sheet()

    # ---------- 页眉：墨条 + 红印章 ----------
    s.rect(6, 6, 258, 33, 'k')
    s.text(14, 19.5, "2026年12月15日 星期二", 'serif', 17.5, 'knock', 'lm', 'Bold', track=0.8)
    s.rrect(350, 4, 388, 42, 2, 'r')
    s.text(369, 15.5, "冬", 'brush', 16, 'knock', 'mm')
    s.text(369, 30.5, "月", 'brush', 16, 'knock', 'mm')
    s.frame(353, 7, 385, 39, 0.7, 'knock')
    s.text(304, 14, "丙午", 'serif', 11, 'r', 'lm', 'SemiBold', track=1)
    s.text(304, 30, "马年", 'serif', 11, 'r', 'lm', 'SemiBold', track=1)

    # ---------- 左：红色大号衬线日期 ----------
    s.text(30, 118, D['day'], 'serif', 86, 'r', 'ls', 'Black')
    s.text(36, 133, D['wk'], 'serif', 14.5, 'r', 'lm', 'Bold', track=1.5)
    s.text(32, 150, "农历丙午年冬月初七", 'serif', 12, 'k', 'lm', 'Medium')

    # 节气：毛笔「大雪」+ 日期
    s.text(58, 190, "大", 'brush', 32, 'k', 'mm')
    s.text(96, 190, "雪", 'brush', 32, 'k', 'mm')
    s.text(40, 216, "12月7日", 'serif', 11, 'k', 'lm', 'Medium', track=0.4)
    s.text(104, 216, "7天后冬至", 'serif', 10.5, 'r', 'lm', 'Medium')

    # 远山线稿（左下）
    for base, amp, ph, w in ((254, 9.0, 0.4, 0.8), (272, 6.0, 2.4, 0.8)):
        pts = []
        for xi in range(0, 146, 2):
            y = base + amp * math.sin(xi * 0.045 + ph) + amp * 0.30 * math.sin(xi * 0.11 + ph * 2)
            pts.append((xi, y))
        _ridge(s, pts, w)
    _ridge(s, [(0, 288), (146, 288)], 0.5)

    # ---------- 右上：月历 ----------
    x0, cw = 246, (392 - 246) / 7.0
    for i in range(7):
        cx = x0 + i * cw + cw / 2
        s.text(cx, 52, WD[i], 'serif', 11.5, 'r' if i in (0, 6) else 'k', 'mm', 'SemiBold')
    s.line(246, 63, 392, 63, 0.6, 'k')
    for d in range(1, MONTH_DAYS + 1):
        idx = MONTH_FIRST + d - 1
        c, r = idx % 7, idx // 7
        cx = x0 + c * cw + cw / 2
        cy = 75 + r * 19
        if d == int(D['day']):
            s.rrect(cx - 12, cy - 8, cx + 12, cy + 8, 4, 'r')
            s.text(cx, cy, str(d), 'serif', 13, 'knock', 'mm', 'Bold')
        else:
            s.text(cx, cy, str(d), 'serif', 13, 'r' if c in (0, 6) else 'k', 'mm', 'SemiBold')

    s.line(146, 176, 392, 176, 0.8, 'k')
    s.line(244, 40, 244, 296, 0.8, 'k')

    # ---------- 中下：天气 ----------
    s.text(150, 188, D['city'], 'serif', 13, 'k', 'lm', 'SemiBold', track=0.5)
    s.text(182, 188, D['live'], 'serif', 13, 'r', 'lm', 'SemiBold')
    s.text(146, 232, D['temp'], 'serif', 36, 'k', 'ls', 'Black')
    wt = s.width(D['temp'], 'serif', s.font('serif', 36, 'Black'))
    s.text(146 + wt + 2, 220, "℃", 'serif', 14, 'k', 'lm', 'SemiBold')
    for i, (lab, ty, rng) in enumerate(D['fc'][:2]):
        yy = 244 + i * 26
        s.text(150, yy, lab, 'serif', 10.5, 'k', 'lm', 'SemiBold')
        s.text(172, yy, ty, 'serif', 10.5, 'k', 'lm', 'Medium')
        s.text(150, yy + 12, rng + "℃", 'serif', 10.5, 'k', 'lm', 'Medium')
    s.text(150, 292, "湿度79%  空气优", 'serif', 10.5, 'k', 'lm', 'Medium')

    # ---------- 右下：课程表（红条 + 时间 + 科目） ----------
    s.rrect(248, 180, 392, 202, 3, 'r')
    s.text(256, 191, "今日课程表", 'serif', 13.5, 'knock', 'lm', 'Bold', track=1)
    s.text(386, 191, "6节", 'serif', 10.5, 'knock', 'rm', 'SemiBold')
    for i, sub in enumerate(D['tt']):
        yy = 214 + i * 14
        s.text(290, yy, TT_TIMES[i], 'serif', 11, 'k', 'rm', 'Medium')
        s.text(298, yy, sub, 'serif', 12.5, 'k', 'lm', 'Medium')
        if i < 5:
            s.line(250, yy + 7, 390, yy + 7, 0.3, 'k')
    return s


CANVAS = {'A': draw_A, 'B': draw_B, 'C': draw_C, 'D': draw_D}


def main():
    os.makedirs(OUT, exist_ok=True)
    which = (sys.argv[1] if len(sys.argv) > 1 else 'all').upper()
    names = list(CANVAS) if which == 'ALL' else [which]
    for n in names:
        LOG.clear()
        s = CANVAS[n]()
        img = s.save(os.path.join(OUT, 'ui_%s.png' % n))
        print('=== %s  %s' % (n, ' '.join('%s' % (str(x),) for x in img.size)))
        print('\n'.join(l for l in LOG if 'OUT' in l) or '  (无越界)')
        if n == 'C':
            img2 = Image.open(os.path.join(OUT, 'ui_C.png')).resize((W, H), Image.NEAREST)
            img2.save(os.path.join(OUT, 'ui_C_400.png'))
            img2.resize((W * 2, H * 2), Image.NEAREST).save(os.path.join(OUT, 'ui_C_400@2x.png'))


if __name__ == '__main__':
    main()
