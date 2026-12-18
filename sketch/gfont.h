// gfont.h —— 1-bit 字形引擎（新中式三色 UI v4）
// 字形位图：按行 r 存 ceil(w/8) 字节，MSB 为最左像素；紧凑裁切后附带 bearing。
// 索引：{cp, off(blob 字节偏移), w, h, adv, bx(左 bearing), bl(基线到字形顶的距离)}
#pragma once
#include <stdint.h>

// UTF-8 -> Unicode 码点
static uint16_t nextCp(const char *&p) {
  uint8_t b = (uint8_t)*p++;
  if (b < 0x80) return b;
  if ((b & 0xE0) == 0xC0) return ((uint16_t)(b & 0x1F) << 6) | ((uint8_t)*p++ & 0x3F);
  if ((b & 0xF0) == 0xE0) {
    uint16_t cp = (uint16_t)(b & 0x0F) << 12;
    cp |= (uint16_t)((uint8_t)*p++ & 0x3F) << 6;
    cp |= ((uint8_t)*p++ & 0x3F);
    return cp;
  }
  return 0;
}

struct GFIdx {
  uint16_t cp;
  uint16_t off;
  uint8_t w, h, adv;
  int8_t bx, bl;
};

struct GFont {
  const GFIdx *idx;
  const uint8_t *bits;
  uint16_t count;
  uint8_t asc, desc;      // getmetrics()：基线到顶 / 基线到底
};

// 返回字形索引，找不到返回 -1
static int16_t gfFind(const GFont &f, uint16_t cp) {
  for (uint16_t i = 0; i < f.count; i++)
    if (f.idx[i].cp == cp) return (int16_t)i;
  return -1;
}

static int16_t gfW(const GFont &f, const char *s, int16_t track = 0) {
  int16_t n = 0;
  while (*s) {
    uint16_t cp = nextCp(s);
    if (!cp) break;
    int16_t i = gfFind(f, cp);
    n += (i >= 0 ? f.idx[i].adv : (cp < 0x80 ? 6 : 12)) + track;
  }
  return n - track;
}

// 单个字形（不返回宽度）
static void gfChar(const GFont &f, int16_t penX, int16_t baseY, uint16_t cp, uint8_t color) {
  int16_t i = gfFind(f, cp);
  if (i < 0) return;
  const GFIdx &g = f.idx[i];
  if (g.w == 0 || g.h == 0) return;
  uint8_t bpr = (g.w + 7) / 8;
  int16_t gx = penX + g.bx, gy = baseY - g.bl;
  const uint8_t *p = f.bits + g.off;
  for (uint8_t r = 0; r < g.h; r++) {
    for (uint8_t b = 0; b < bpr; b++) {
      uint8_t v = p[r * bpr + b];
      if (!v) continue;
      for (uint8_t k = 0; k < 8; k++) {
        uint8_t c = b * 8 + k;
        if (c >= g.w) break;
        if (v & (0x80 >> k)) display.drawPixel(gx + c, gy + r, color);
      }
    }
  }
}

// 基线左对齐；返回结束 x
static int16_t gfDraw(const GFont &f, int16_t x, int16_t baseY, const char *s, uint8_t color, int16_t track = 0) {
  while (*s) {
    uint16_t cp = nextCp(s);
    if (!cp) break;
    gfChar(f, x, baseY, cp, color);
    int16_t i = gfFind(f, cp);
    x += (i >= 0 ? f.idx[i].adv : (cp < 0x80 ? 6 : 12)) + track;
  }
  return x;
}

// align: 'l' 左, 'c' 中, 'r' 右；vmode: 0 = y 作基线, 1 = y 落在 asc/desc 中线（对应 PIL 'lm' 等）
static int16_t gfText(const GFont &f, int16_t x, int16_t y, const char *s, uint8_t color,
                      char align = 'l', uint8_t vmode = 1, int16_t track = 0) {
  int16_t w = gfW(f, s, track);
  int16_t x0 = (align == 'r') ? x - w : (align == 'c') ? x - w / 2 : x;
  int16_t by = (vmode == 1) ? y + (int16_t)(f.asc - f.desc) / 2 : y;
  gfDraw(f, x0, by, s, color, track);
  return w;
}
