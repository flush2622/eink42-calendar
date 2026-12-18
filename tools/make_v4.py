# -*- coding: utf-8 -*-
"""把 EInk42_School_c3.ino（C 版）改造成 EInk42_UI_v4.ino（新中式版）：只换字库层与版面层，网络/配置/深睡逻辑原样保留。"""
import io, os

D = 'D:/Hermes/EInk/4.2寸测试程序/日历DEMO/'
SRC = D + 'EInk42_School_c3/EInk42_School_c3.ino'
DST = D + 'EInk42_UI_v4/EInk42_UI_v4.ino'

src = io.open(SRC, encoding='utf-8').read()

# 1) 去掉旧字库头
old_inc = '''#include "cn16.h"   // 16px 中文（SimHei + FreeType MONO hinting）
#include "cn20.h"   // 20px 中文（雅黑 Bold）
#include "asc16.h"
#include "asc20.h"
#include "dig40.h"
#include "dig52.h"
#include "cup.h"
'''
assert old_inc in src
src = src.replace(old_inc, '')

# 2) 在 display 定义之后引入新字形引擎
disp = '''GxEPD2_3C<GxEPD2_420c_GDEY042Z98, 32> display(GxEPD2_420c_GDEY042Z98(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));
#endif
'''
assert disp in src
inc = disp + '''
// ---- 新中式 v4 字库：常规中文字库（Noto Serif SC）+ 艺术字模库（Serif Black 数字 / 毛笔节气 / 印章） ----
#include "gfont.h"
#include "gf_f_r11.h"
#include "gf_f_r12.h"
#include "gf_f_r13.h"
#include "gf_f_r15.h"
#include "gf_f_r18.h"
#include "gf_f_a86.h"
#include "gf_f_a36.h"
#include "gf_f_b32.h"
#include "gf_f_s16.h"
'''
src = src.replace(disp, inc)

# 3) 删掉旧字形绘制层，只保留 truncChars
i = src.index('// ================= 字形 =================')
j = src.index('// ================= 农历 / 干支 / 节气 =================')
trunc = '''static String truncChars(const String &s, uint8_t maxChars) {
  uint8_t n = 0;
  for (uint16_t i = 0; i < s.length(); i++) {
    if ((s[i] & 0xC0) != 0x80) {          // 非续字节 = 一个新字符起点
      if (n == maxChars) return s.substring(0, i);
      n++;
    }
  }
  return s;
}

'''
src = src[:i] + trunc + src[j:]

# 4) 换版面层
VALID = [
    '    // ---------- 1. 页眉墨条 + 干支 + 红印章 ----------',
    '    // ---------- 2. 左栏：红色大号衬线日期 ----------',
    '    // ---------- 3. 节气：毛笔 + 日期 + 倒数 ----------',
    '    // ---------- 4. 远山线稿 ----------',
    '    // ---------- 5. 月历 ----------',
    '    // ---------- 6. 天气 ----------',
    '    // ---------- 7. 课程表 ----------',
    '    // ---------- 8. 分隔线 ----------',
]

LAYOUT = r'''// ================= 版面（v4 新中式：墨条页眉 / 红色衬线大日期 / 毛笔节气 / 红色课表条） =================
static const char *WKS[7] = {"日", "一", "二", "三", "四", "五", "六"};
static const char *GAN_T[10] = {"甲", "乙", "丙", "丁", "戊", "己", "庚", "辛", "壬", "癸"};
static const char *ZHI_T[12] = {"子", "丑", "寅", "卯", "辰", "巳", "午", "未", "申", "酉", "戌", "亥"};
static const char *SX_T[12] = {"鼠", "牛", "虎", "兔", "龙", "蛇", "马", "羊", "猴", "鸡", "狗", "猪"};

// 取 UTF-8 串的看一个字符（返回字节数）
static uint8_t cpLen(const char *s) {
  const char *p = s;
  nextCp(p);
  return (uint8_t)(p - s);
}

// 农历月名（跳过开头的「闰」）
static const char *lunarMonthChar(const char *ltxt) {
  uint16_t cp = 0;
  const char *p = ltxt;
  cp = nextCp(p);
  if (cp == 0x95F0) return p;   // 闰
  return ltxt;
}

// 远山脊线（1-bit 细线）
static void ridge(int base, float amp, float ph, int x1) {
  int py = -1;
  for (int x = 0; x <= x1; x += 2) {
    float y = base + amp * sinf(x * 0.045f + ph) + amp * 0.30f * sinf(x * 0.11f + ph * 2.0f);
    int iy = (int)(y + 0.5f);
    if (py >= 0) display.drawLine(x - 2, py, x, iy, GxEPD_BLACK);
    py = iy;
  }
}

static void drawPage(void) {
  time_t now = time(nullptr);
  struct tm *tp = localtime(&now);
  static struct tm tmv;
  if (tp) tmv = *tp;
  int Y = tmv.tm_year + 1900, M = tmv.tm_mon + 1, Dm = tmv.tm_mday;
  int wd = dowOf(Y, M, Dm);
  char buf[64], buf2[32];

  LDate ld;
  bool hasL = lunarOf(Y, M, Dm, ld);
  char ltxt[24] = "", gz1[16] = "", gz2[16] = "";
  if (hasL) {
    lunarText(ld, ltxt, sizeof(ltxt));
    int g = (ld.year - 4) % 10, z = (ld.year - 4) % 12;
    snprintf(gz1, sizeof(gz1), "%s%s年", GAN_T[g], ZHI_T[z]);
    snprintf(gz2, sizeof(gz2), "%s年", SX_T[z]);
  }

  // 当前节气（最多往前找 20 天）与下一节气
  const char *tcur = "";
  int curM = 0, curD = 0;
  for (int k = 0; k <= 20; k++) {
    time_t tk = now - (time_t)k * 86400;
    struct tm t2;
    localtime_r(&tk, &t2);
    int idx = termOfDay(t2.tm_year + 1900, t2.tm_mon + 1, t2.tm_mday);
    if (idx >= 0) {
      tcur = TERM_NAME[idx];
      curM = t2.tm_mon + 1;
      curD = t2.tm_mday;
      break;
    }
  }
  const char *tnxt = nullptr;
  int nd = nextTerm(Y, M, Dm, &tnxt);

  display.setFullWindow();
  display.firstPage();
  do {
    display.fillScreen(GxEPD_WHITE);

    // ---------- 1. 页眉墨条 + 干支 + 红印章 ----------
    display.fillRect(6, 6, 252, 27, GxEPD_BLACK);
    snprintf(buf, sizeof(buf), "%d年%d月%d日 星期%s", Y, M, Dm, WKS[wd]);
    gfText(F_R18, 14, 20, buf, GxEPD_WHITE, 'l', 1, 1);
    gfText(F_R12, 342, 12, gz1, GxEPD_RED, 'r', 1, 0);
    gfText(F_R12, 342, 29, gz2, GxEPD_RED, 'r', 1, 0);
    display.fillRoundRect(350, 4, 39, 39, 2, GxEPD_RED);
    display.drawRect(353, 7, 33, 33, GxEPD_WHITE);
    if (hasL) {
      gfText(F_S16, 369, 15, lunarMonthChar(ltxt), GxEPD_WHITE, 'c', 1, 0);
      gfText(F_S16, 369, 30, "月", GxEPD_WHITE, 'c', 1, 0);
    }

    // ---------- 2. 左栏：红色大号衬线日期 ----------
    if (Dm < 10) snprintf(buf, sizeof(buf), "%d", Dm);
    else snprintf(buf, sizeof(buf), "%d", Dm);
    gfDraw(F_A86, 30, 118, buf, GxEPD_RED, 0);
    snprintf(buf, sizeof(buf), "星期%s", WKS[wd]);
    gfText(F_R15, 36, 133, buf, GxEPD_RED, 'l', 1, 1);
    if (hasL) {
      snprintf(buf, sizeof(buf), "农历%s%s", gz1, ltxt);
      gfText(F_R12, 32, 150, buf, GxEPD_BLACK, 'l', 1, 0);
    }

    // ---------- 3. 节气：毛笔 + 日期 + 倒数 ----------
    if (tcur && *tcur) {
      char t1[8] = "", t2[8] = "";
      uint8_t n1 = cpLen(tcur);
      memcpy(t1, tcur, n1);
      t1[n1] = 0;
      const char *r = tcur + n1;
      uint8_t n2 = cpLen(r);
      memcpy(t2, r, n2);
      t2[n2] = 0;
      gfText(F_B32, 58, 190, t1, GxEPD_BLACK, 'c', 1, 0);
      gfText(F_B32, 96, 190, t2, GxEPD_BLACK, 'c', 1, 0);
      snprintf(buf, sizeof(buf), "%d月%d日", curM, curD);
      int16_t w = gfText(F_R11, 40, 216, buf, GxEPD_BLACK, 'l', 1, 0);
      if (nd == 0 && tnxt) snprintf(buf, sizeof(buf), "今日%s", tnxt);
      else if (nd > 0 && tnxt) snprintf(buf, sizeof(buf), "%d天后%s", nd, tnxt);
      else buf[0] = 0;
      if (buf[0]) gfText(F_R11, 40 + w + 8, 216, buf, GxEPD_RED, 'l', 1, 0);
    }

    // ---------- 4. 远山线稿 ----------
    ridge(254, 9.0f, 0.4f, 146);
    ridge(272, 6.0f, 2.4f, 146);
    display.drawFastHLine(0, 288, 147, GxEPD_BLACK);

    // ---------- 5. 月历 ----------
    {
      const float x0 = 246, cw = (392 - 246) / 7.0f;
      for (uint8_t i = 0; i < 7; i++) {
        gfText(F_R11, (int16_t)(x0 + i * cw + cw / 2), 52, WKS[i],
               (i == 0 || i == 6) ? GxEPD_RED : GxEPD_BLACK, 'c', 1, 0);
      }
      display.drawFastHLine(246, 63, 392 - 246 + 1, GxEPD_BLACK);
      uint8_t first = dowOf(Y, M, 1);
      uint8_t total = daysInMonth(Y, M);
      for (uint8_t d = 1; d <= total; d++) {
        uint8_t idx = first + d - 1;
        uint8_t c = idx % 7, r = idx / 7;
        int16_t cx = (int16_t)(x0 + c * cw + cw / 2);
        int16_t cy = 75 + r * 19;
        snprintf(buf, sizeof(buf), "%d", d);
        if (d == Dm) {
          display.fillRoundRect(cx - 12, cy - 8, 25, 17, 4, GxEPD_RED);
          gfText(F_R13, cx, cy, buf, GxEPD_WHITE, 'c', 1, 0);
        } else {
          gfText(F_R13, cx, cy, buf, (c == 0 || c == 6) ? GxEPD_RED : GxEPD_BLACK, 'c', 1, 0);
        }
      }
    }

    // ---------- 6. 天气 ----------
    { String cn = truncChars(cfg.cname, 2);
      gfText(F_R13, 148, 188, cn.c_str(), GxEPD_BLACK, 'l', 1, 0); }
    if (wx.ok) {
      String ty = truncChars(wx.type, 4);
      gfText(F_R13, 182, 188, ty.c_str(), GxEPD_RED, 'l', 1, 0);

      String tpv = wx.wendu;
      int dot = tpv.indexOf('.');
      if (dot > 0) tpv = tpv.substring(0, dot);
      int16_t tw = gfDraw(F_A36, 146, 232, tpv.c_str(), GxEPD_BLACK, 0);
      gfText(F_R13, tw + 4, 220, "℃", GxEPD_BLACK, 'l', 1, 0);

      static const char *lab[2] = {"今天", "明天"};
      for (uint8_t i = 0; i < 2; i++) {
        int16_t yy = 240 + i * 25;
        gfText(F_R11, 150, yy, lab[i], GxEPD_BLACK, 'l', 1, 0);
        String ft = truncChars(wx.ftype[i], 5);
        gfText(F_R11, 172, yy, ft.c_str(), GxEPD_BLACK, 'l', 1, 0);
        String hi = wx.fhigh[i], lo = wx.flow[i];
        hi.replace("高温", ""); hi.replace("℃", ""); hi.trim();
        lo.replace("低温", ""); lo.replace("℃", ""); lo.trim();
        snprintf(buf, sizeof(buf), "%s~%s℃", lo.c_str(), hi.c_str());
        gfText(F_R11, 150, yy + 12, buf, GxEPD_BLACK, 'l', 1, 0);
      }
      snprintf(buf, sizeof(buf), "湿度%s", wx.shidu.c_str());
      int16_t hw = gfText(F_R11, 148, 290, buf, GxEPD_BLACK, 'l', 1, 0);
      snprintf(buf2, sizeof(buf2), "空气%s", wx.quality.c_str());
      int16_t aw = gfW(F_R11, buf2, 0);
      if (148 + hw + 6 + aw <= 242)
        gfText(F_R11, 148 + hw + 6, 290, buf2, GxEPD_RED, 'l', 1, 0);
      else {   // 空气轻度污染/中度污染 太长：去掉「空气」右对齐
        String q = truncChars(wx.quality, 4);
        gfText(F_R11, 242, 290, q.c_str(), GxEPD_RED, 'r', 1, 0);
      }
    } else {
      gfText(F_R13, 148, 214, "天气获取失败", GxEPD_RED, 'l', 1, 0);
    }

    // ---------- 7. 课程表 ----------
    display.fillRoundRect(248, 180, 145, 22, 3, GxEPD_RED);
    gfText(F_R13, 256, 191, "今日课程表", GxEPD_WHITE, 'l', 1, 1);
    gfText(F_R11, 386, 191, "6节", GxEPD_WHITE, 'r', 1, 0);
    if (wd == 0 || wd == 6) {
      gfText(F_R13, 320, 246, "周末愉快", GxEPD_RED, 'c', 1, 1);
    } else {
      for (uint8_t i = 0; i < 6; i++) {
        int16_t yy = 212 + i * 14;
        gfText(F_R11, 290, yy, tt.t[i], GxEPD_BLACK, 'r', 1, 0);
        gfText(F_R13, 298, yy, tt.c[i][wd - 1], GxEPD_BLACK, 'l', 1, 0);
      }
    }

    // ---------- 8. 分隔线 ----------
    display.drawFastHLine(146, 176, 392 - 146 + 1, GxEPD_BLACK);
    display.drawFastVLine(244, 40, 296 - 40 + 1, GxEPD_BLACK);
  } while (display.nextPage());
}

'''

k = src.index('// ================= 版面（C 版')
m = src.index('static void refreshScreen()')
src = src[:k] + LAYOUT + src[m:]

WIFI_FIX_OLD = "  WiFi.begin(cfg.ssid, cfg.pass);\n"
WIFI_FIX_NEW = ("  // 固定 STA 地址，避免与 DHCP 池里的静态主机（本机 WLAN 192.168.1.105）撞 IP\n"
                "  WiFi.config(IPAddress(192, 168, 1, 110), IPAddress(192, 168, 1, 1), IPAddress(255, 255, 255, 0), IPAddress(192, 168, 1, 1));\n"
                "  WiFi.begin(cfg.ssid, cfg.pass);\n")
assert src.count(WIFI_FIX_OLD) == 1, 'wifi hook not found'
src = src.replace(WIFI_FIX_OLD, WIFI_FIX_NEW, 1)

io.open(DST, 'w', encoding='utf-8', newline='\n').write(src)
print('written', DST, len(src), 'chars')
