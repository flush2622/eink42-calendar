/*
 * 教室日历屏 v4 · 新中式三色版（EInk42_UI_v4）
 *   屏: GDEY042Z98 (SSD1683) 400x300 黑白红
 *   板: ESP32-C3（board.h 亦兼容 ESP8266）
 *   接线: ESP32-C3 → SCK=4 / MOSI=6 / CS=7 / DC=3 / RST=2 / BUSY=10
 *
 * 功能
 *  - WiFi + NTP 对时（失败退 HTTP 对时）
 *  - 天气（和风天气 QWeather），实况 + 三日预报 + 湿度 + 空气 + 预警
 *  - 农历 / 干支 / 节日（2019-2050）+ 二十四节气倒计时（表驱动）
 *  - 课表存 EEPROM，网页可改；周末显示「周末愉快」
 *  - 水墨山水 / 墨梅（按节气轮换）+ 竖排诗句（按节气选，落款印 = 诗句末字）
 *  - 配网 AP：EInk-School（口令见 DEF_AP_PASS）→ http://192.168.4.1
 *  - 每天 06/08/10/12/14/16/18 点整点刷新；网页 /refresh 手动刷
 *
 * 安全提示：WiFi / AP 口令请勿把真实值提交到公开仓库；本文件默认值已脱敏，
 * 真实配置保存在 EEPROM，可通过网页 /save 修改。
 */

#include "board.h"
#include <DNSServer.h>
#include <EEPROM.h>
#include <LittleFS.h>
#include <SPI.h>
#include <time.h>
#include <sys/time.h>
#include <esp_sleep.h>
#if defined(ESP32)
#include <WiFiClientSecure.h>
#endif
#include <GxEPD2_3C.h>
#include "lunar.h"
#include "solarterm.h"

#define DUMP_FB 0     // 1=串口导出帧缓冲（像素级验证），正式使用置 0


#if DUMP_FB
template<typename T, const uint16_t PH>
class Dev3C : public GxEPD2_3C<T, PH> {
public:
  Dev3C(T inst) : GxEPD2_3C<T, PH>(inst) {}
  const uint8_t *blackBuf() const { return this->_black_buffer; }
  const uint8_t *colorBuf() const { return this->_color_buffer; }
};
Dev3C<GxEPD2_420c_GDEY042Z98, 32> display(GxEPD2_420c_GDEY042Z98(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));
void dumpPage(uint8_t page);
#else
GxEPD2_3C<GxEPD2_420c_GDEY042Z98, 32> display(GxEPD2_420c_GDEY042Z98(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));
#endif

// ---- 新中式 v4 字库：常规中文字库（Noto Serif SC）+ 艺术字模库（Serif Black 数字 / 毛笔节气 / 印章） ----
#include "gfont.h"
#include "gf_f_r14.h"   // 正文 14px（FreeType 单色 hinting，细横不断线）
#include "gf_f_r15.h"   // 标题/星期/印章 15px
#include "gf_f_r18.h"   // 页眉反白 18px
#include "gf_f_a86.h"   // 大号日期
#include "gf_f_a36.h"   // 大号温度
#include "gf_f_b32.h"   // 毛笔节气
#include "gf_f_s17.h"   // 印章 17px 楷体（冬/月等农历月名）
#include "gf_f_b20.h"   // 毛笔诗句

struct LDate { uint16_t year; uint8_t month; uint8_t day; bool leap; };

// ---------------- 配置 ----------------
#define CFG_MAGIC 0x53434833UL
#define DEF_SSID  "your-wifi-ssid"     // 首次开机默认值；真实配置存 EEPROM，网页 /save 可改
#define DEF_PASS  "your-wifi-password" // 公开仓库不要填真实口令
#define DEF_AP_PASS "eink42-config"    // 配网 AP 口令（≥8 位）
#define DEF_CITY  "101190101"
#define DEF_CNAME "南京"

struct Cfg {
  uint32_t magic;
  char ssid[33];
  char pass[65];
  char city[12];
  char cname[16];
} cfg;

struct Timetable {
  char t[6][6];
  char c[6][5][16];
} tt;

static const char *DEF_TT[6][6] = {
  {"8:20", "英语", "数学", "语文", "数学", "语文"},
  {"9:15", "数学", "语文", "体育与健康", "语文", "数学"},
  {"10:25", "语文", "音乐", "科学", "英语", "音乐"},
  {"11:15", "体育与健康", "道德与法治", "科学", "信息科技", "美术"},
  {"13:30", "语文", "英语", "综合实践", "语文", "体育与健康"},
  {"14:45", "美术", "劳动", "道德与法治", "体育与健康", "队会/心育"},
};

WEB_SERVER server(80);
DNSServer dns;
bool apMode = false;

struct Wx {
  bool ok;
  String type, wendu, high, low, quality, shidu;
  String warn;                       // 气象预警，如「道路结冰黄色预警」
  String ftype[3], flow[3], fhigh[3];
} wx;
char updStr[8] = "--:--";
static int wxCode = 0;         // 最近一次天气 HTTP 码（和风）
static String wxSnip;          // 最近一次响应体前 300 字节，排错用
uint8_t redrawHour = 99;

// 每天 6/8/10/12/14/16/18 点整点刷新（早 6 点到晚 6 点，每 2 小时一档）
static const uint8_t REFRESH_SLOTS[] = {6, 8, 10, 12, 14, 16, 18};
static bool forceRefresh = false;   // /refresh 手动触发

// ================= 电池省电 =================
#define ENABLE_DEEP_SLEEP 1      // 1=刷新完做完配网窗口就深睡，0=常醒（USB 供电时用）
#define WAKE_WINDOW_S     120    // 醒来后保持联网的配网窗口秒数：这段时间能连 EInk-School 改课表、看 /status
static uint32_t sleepDeadline = 0;

// ================= 时间工具 =================
static long daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097L + (long)doe - 719468L;
}
static time_t epochFromYMDHMS(int y, int mo, int d, int h, int mi, int s) {
  return (time_t)(daysFromCivil(y, mo, d) * 86400L + h * 3600L + mi * 60L + s);
}
static bool isLeap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static uint8_t daysInMonth(int y, int m) {
  switch (m) {
    case 2: return isLeap(y) ? 29 : 28;
    case 4: case 6: case 9: case 11: return 30;
    default: return 31;
  }
}
static uint8_t dowOf(int y, int m, int d) {
  if (m < 3) { m += 12; y -= 1; }
  int k = y % 100, j = y / 100;
  return ((d + 13 * (m + 1) / 5 + k + k / 4 + j / 4 + 5 * j) % 7 + 6) % 7;
}

static String truncChars(const String &s, uint8_t maxChars) {
  uint8_t n = 0;
  for (uint16_t i = 0; i < s.length(); i++) {
    if ((s[i] & 0xC0) != 0x80) {          // 非续字节 = 一个新字符起点
      if (n == maxChars) return s.substring(0, i);
      n++;
    }
  }
  return s;
}

// ================= 农历 / 干支 / 节气 =================
static bool lunarOf(uint16_t sY, uint8_t sM, uint8_t sD, LDate &out) {
  long target = daysFromCivil(sY, sM, sD);
  for (int i = (int)(LUNAR_LAST - LUNAR_FIRST); i >= 0; i--) {
    LunarYear e;
    memcpy_P(&e, &LUNAR[i], sizeof(LunarYear));
    long start = daysFromCivil(e.year, e.lny / 100, e.lny % 100);
    if (target < start) continue;
    long days = target - start;
    uint8_t idx = 0;
    while (idx < 12 && days >= e.len[idx]) { days -= e.len[idx]; idx++; }
    if (e.leap && idx == e.leap - 1) out = {e.year, (uint8_t)e.leap, (uint8_t)(days + 1), true};
    else if (e.leap && idx >= e.leap) out = {e.year, (uint8_t)idx, (uint8_t)(days + 1), false};
    else out = {e.year, (uint8_t)(idx + 1), (uint8_t)(days + 1), false};
    return true;
  }
  return false;
}
static void lunarText(const LDate &d, char *buf, size_t n) {
  static const char *MN[13] = {"", "正", "二", "三", "四", "五", "六", "七", "八", "九", "十", "冬", "腊"};
  static const char *NUM[11] = {"", "一", "二", "三", "四", "五", "六", "七", "八", "九", "十"};
  char day[12];
  if (d.day == 10) snprintf(day, sizeof(day), "初十");
  else if (d.day < 10) snprintf(day, sizeof(day), "初%s", NUM[d.day]);
  else if (d.day < 20) snprintf(day, sizeof(day), "十%s", NUM[d.day % 10]);
  else if (d.day == 20) snprintf(day, sizeof(day), "二十");
  else if (d.day < 30) snprintf(day, sizeof(day), "廿%s", NUM[d.day % 10]);
  else snprintf(day, sizeof(day), "三十");
  snprintf(buf, n, "%s%s月%s", d.leap ? "闰" : "", MN[d.month], day);
}
static void ganzhiText(uint16_t lunarYear, char *buf, size_t n) {
  static const char *GAN[10] = {"甲", "乙", "丙", "丁", "戊", "己", "庚", "辛", "壬", "癸"};
  static const char *ZHI[12] = {"子", "丑", "寅", "卯", "辰", "巳", "午", "未", "申", "酉", "戌", "亥"};
  static const char *SX[12] = {"鼠", "牛", "虎", "兔", "龙", "蛇", "马", "羊", "猴", "鸡", "狗", "猪"};
  int g = (lunarYear - 4) % 10, z = (lunarYear - 4) % 12;
  snprintf(buf, n, "%s%s年 %s", GAN[g], ZHI[z], SX[z]);
}

static int termOfDay(int y, int m, int d) {
  for (uint8_t i = 0; i < TERM_COUNT; i++) {
    uint16_t yy = pgm_read_word(&TERMS[i].year);
    if (yy != (uint16_t)((m >= 2) ? y : y - 1)) continue;
    for (uint8_t k = 0; k < 24; k++) {
      uint16_t code = pgm_read_word(&TERMS[i].d[k]);
      if (code / 100 == m && code % 100 == d) return k;
    }
  }
  return -1;
}

static int nextTerm(int y, int m, int d, const char **name) {
  long today = daysFromCivil(y, m, d);
  for (uint8_t i = 0; i < TERM_COUNT; i++) {
    uint16_t yy = pgm_read_word(&TERMS[i].year);
    if (yy < (uint16_t)y || yy > (uint16_t)y + 1) continue;
    for (uint8_t k = 0; k < 24; k++) {
      uint16_t code = pgm_read_word(&TERMS[i].d[k]);
      int mm = code / 100, dd = code % 100;
      int sy = (mm >= 2) ? yy : yy + 1;
      long ord = daysFromCivil(sy, mm, dd);
      if (ord >= today) {
        *name = (const char *)TERM_NAME[k];
        return (int)(ord - today);
      }
    }
  }
  *name = "";
  return -1;
}

// ================= 节日 =================
struct SolarFest { uint8_t m, d; const char *name; };
static const SolarFest SOLAR_FEST[] = {
  {1, 1, "元旦"}, {2, 14, "情人节"}, {3, 8, "妇女节"}, {3, 12, "植树节"},
  {5, 1, "劳动节"}, {5, 4, "青年节"}, {6, 1, "儿童节"}, {7, 1, "建党节"},
  {8, 1, "建军节"}, {9, 10, "教师节"}, {10, 1, "国庆节"}, {12, 25, "圣诞节"},
};
struct LunarFest { uint8_t m, d; const char *name; };
static const LunarFest LUNAR_FEST[] = {
  {1, 1, "春节"}, {1, 15, "元宵节"}, {5, 5, "端午节"},
  {7, 7, "七夕"}, {8, 15, "中秋节"}, {9, 9, "重阳节"}, {12, 8, "腊八节"},
};
static const char *festivalOf(int y, int m, int d) {
  for (uint8_t i = 0; i < sizeof(SOLAR_FEST) / sizeof(SOLAR_FEST[0]); i++)
    if (SOLAR_FEST[i].m == m && SOLAR_FEST[i].d == d) return SOLAR_FEST[i].name;
  LDate l;
  if (lunarOf(y, m, d, l)) {
    for (uint8_t i = 0; i < sizeof(LUNAR_FEST) / sizeof(LUNAR_FEST[0]); i++)
      if (LUNAR_FEST[i].m == l.month && LUNAR_FEST[i].d == l.day && !l.leap) return LUNAR_FEST[i].name;
  }
  return nullptr;
}

// ================= 配置 / 课表 =================
static void cfgDefaults() {
  cfg.magic = CFG_MAGIC;
  strncpy(cfg.ssid, DEF_SSID, sizeof(cfg.ssid) - 1); cfg.ssid[sizeof(cfg.ssid) - 1] = 0;
  strncpy(cfg.pass, DEF_PASS, sizeof(cfg.pass) - 1); cfg.pass[sizeof(cfg.pass) - 1] = 0;
  strncpy(cfg.city, DEF_CITY, sizeof(cfg.city) - 1); cfg.city[sizeof(cfg.city) - 1] = 0;
  strncpy(cfg.cname, DEF_CNAME, sizeof(cfg.cname) - 1); cfg.cname[sizeof(cfg.cname) - 1] = 0;
}
// 天气兜底缓存：存 EEPROM（深睡不会丢；LittleFS 在这台机器上损坏挂不上，所以不用它）
struct WCache {
  uint32_t magic;
  uint8_t ok;
  char type[24], wendu[12], shidu[12], quality[24], warn[48];
  char ftype[3][20], flow[3][12], fhigh[3][12], upd[8];
};
static bool wxFromCache = false;      // true = 当前屏上是兜底缓存而非本次新抓

static void copyUtf8(char *dst, size_t cap, const String &src) {
  const char *s = src.c_str(); size_t n = src.length();
  if (n >= cap) n = cap - 1;
  size_t i = 0, last = 0;
  while (i < n) {
    uint8_t c = (uint8_t)s[i];
    size_t L = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
    if (i + L > n) break;            // 放不下整个字符就丢弃，避免半个字乱码
    i += L; last = i;
  }
  memcpy(dst, s, last); dst[last] = 0;
}

static void saveWxCache() {
  WCache c;
  memset(&c, 0, sizeof(c));
  c.magic = 0x57583143UL;            // 'WX1C'
  c.ok = wx.ok ? 1 : 0;
  copyUtf8(c.type, sizeof(c.type), wx.type);
  copyUtf8(c.wendu, sizeof(c.wendu), wx.wendu);
  copyUtf8(c.shidu, sizeof(c.shidu), wx.shidu);
  copyUtf8(c.quality, sizeof(c.quality), wx.quality);
  copyUtf8(c.warn, sizeof(c.warn), wx.warn);
  copyUtf8(c.upd, sizeof(c.upd), String(updStr));
  for (uint8_t i = 0; i < 3; i++) {
    copyUtf8(c.ftype[i], sizeof(c.ftype[i]), wx.ftype[i]);
    copyUtf8(c.flow[i], sizeof(c.flow[i]), wx.flow[i]);
    copyUtf8(c.fhigh[i], sizeof(c.fhigh[i]), wx.fhigh[i]);
  }
  EEPROM.put(sizeof(Cfg), c);
  EEPROM.commit();                   // 每次成功刷新只写一次 Flash，磨损可忽略
}

static bool loadWxCache() {
  WCache c;
  EEPROM.get(sizeof(Cfg), c);
  if (c.magic != 0x57583143UL || !c.ok) return false;
  wx.ok = true; wxFromCache = true;
  wx.type = c.type; wx.wendu = c.wendu; wx.shidu = c.shidu;
  wx.quality = c.quality; wx.warn = c.warn;
  for (uint8_t i = 0; i < 3; i++) { wx.ftype[i] = c.ftype[i]; wx.flow[i] = c.flow[i]; wx.fhigh[i] = c.fhigh[i]; }
  wx.high = wx.fhigh[0]; wx.low = wx.flow[0];
  strncpy(updStr, c.upd, sizeof(updStr) - 1); updStr[sizeof(updStr) - 1] = 0;
  Serial.printf("wx: 已载入 EEPROM 兜底天气 %s %s（观测 %s）\n", wx.type.c_str(), wx.wendu.c_str(), updStr);
  return true;
}

static void loadCfg() {
  EEPROM.begin(sizeof(Cfg) + sizeof(WCache));
  EEPROM.get(0, cfg);
  if (cfg.magic != CFG_MAGIC || cfg.ssid[0] == 0 || strlen(cfg.pass) < 8 || cfg.city[0] == 0) {
    cfgDefaults();
    EEPROM.put(0, cfg);
    EEPROM.commit();
    Serial.println(F("cfg: defaults"));
  }
  Serial.printf("cfg: %s / %s / %s\n", cfg.ssid, cfg.city, cfg.cname);
}
static void saveCfg() { EEPROM.put(0, cfg); EEPROM.commit(); }

static void ttDefaults() {
  for (uint8_t p = 0; p < 6; p++) {
    strncpy(tt.t[p], DEF_TT[p][0], sizeof(tt.t[p]) - 1); tt.t[p][sizeof(tt.t[p]) - 1] = 0;
    for (uint8_t w = 0; w < 5; w++) {
      strncpy(tt.c[p][w], DEF_TT[p][w + 1], sizeof(tt.c[p][w]) - 1);
      tt.c[p][w][sizeof(tt.c[p][w]) - 1] = 0;
    }
  }
}
static void saveTT() {
  File f = LittleFS.open("/tt.txt", "w");
  if (!f) return;
  for (uint8_t p = 0; p < 6; p++) {
    f.print(tt.t[p]);
    for (uint8_t w = 0; w < 5; w++) { f.print('|'); f.print(tt.c[p][w]); }
    f.print('\n');
  }
  f.close();
}
static void loadTT() {
  if (!LittleFS.begin()) { Serial.println(F("LittleFS fail")); ttDefaults(); return; }
  File f = LittleFS.open("/tt.txt", "r");
  if (!f) { ttDefaults(); saveTT(); Serial.println(F("tt: defaults")); return; }
  uint8_t p = 0;
  while (f.available() && p < 6) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (!line.length()) continue;
    int idx, start = 0;
    for (uint8_t k = 0; k < 6; k++) {
      idx = line.indexOf('|', start);
      String part = (idx < 0) ? line.substring(start) : line.substring(start, idx);
      part.trim();
      if (k == 0) { strncpy(tt.t[p], part.c_str(), sizeof(tt.t[p]) - 1); tt.t[p][sizeof(tt.t[p]) - 1] = 0; }
      else { strncpy(tt.c[p][k - 1], part.c_str(), sizeof(tt.c[p][k - 1]) - 1); tt.c[p][k - 1][sizeof(tt.c[p][k - 1]) - 1] = 0; }
      if (idx < 0) break;
      start = idx + 1;
    }
    p++;
  }
  f.close();
  Serial.printf("tt: loaded %d\n", p);
}

// ================= 网络 =================
static String httpGet(const String &url) {
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(9000);
  http.setReuse(false);
  String body;
  if (!http.begin(client, url)) return body;
  int code = http.GET();
  if (code == 200) body = http.getString();
  else Serial.printf("HTTP %d\n", code);
  http.end();
  return body;
}
static bool jsonField(const String &s, const char *key, String &out) {
  int i = s.indexOf(key);
  if (i < 0) return false;
  i += strlen(key);
  int j = s.indexOf('"', i);
  if (j < 0) return false;
  out = s.substring(i, j);
  return true;
}
// ---- 数据源：和风天气 QWeather（devapi.qweather.com，HTTPS JSON） ----
// 实况 /v7/weather/now  → text / temp / humidity / obsTime
// 三日 /v7/weather/3d    → daily[].textDay / tempMax / tempMin
// 空气 /v7/air/now       → now.category（优/良/…）
// 预警 /v7/warning/now   → warning[].text
// 原中国天气网 d1.weather.com.cn 的 JSON 接口已被 WAF 封（403），故换此源。
#define QW_KEY  "your-qweather-api-key"   // dev.qweather.com 免费 key，勿把真实 key 提交到公开仓库
#define QW_HOST "devapi.qweather.com"

#if defined(ESP32)
// C3 ROM 自带 miniz 的 tinfl（esp32c3.rom.ld 已导出该符号），用它解 gzip。
extern "C" size_t tinfl_decompress_mem_to_mem(void *pOut_buf, size_t out_buf_len,
                                              const void *pSrc_buf, size_t src_buf_len, int flags);
#define TINFL_DECOMPRESS_MEM_TO_MEM_FAILED ((size_t)(-1))

// gzip: [10 字节头(含可选扩展)] + raw deflate + [8 字节 CRC32/ISIZE 尾]
static String gunzipBody(const String &gz) {
  const uint8_t *p = (const uint8_t *)gz.c_str();
  size_t n = gz.length();
  if (n < 18 || p[0] != 0x1f || p[1] != 0x8b) return gz;   // 非 gzip 原样返回
  size_t off = 10;
  if (p[3] & 0x04) { if (off + 2 > n) return gz; off += 2 + (size_t)(p[off] | (p[off + 1] << 8)); }  // FEXTRA
  if (p[3] & 0x08) { while (off < n && p[off]) off++; if (off < n) off++; }   // FNAME
  if (p[3] & 0x10) { while (off < n && p[off]) off++; if (off < n) off++; }   // FCOMMENT
  if (p[3] & 0x02) off += 2;                                                   // FHCRC
  if (off + 8 > n) return String();
  static uint8_t out[12288];
  size_t wrote = tinfl_decompress_mem_to_mem(out, sizeof(out), p + off, n - off - 8, 0);  // 0 = raw deflate
  if (wrote == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED) return String();
  String r;
  r.concat((const char *)out, (unsigned int)wrote);
  return r;
}

// 共享结果（C3 单核：任务里先写 body/code，再置完成标志；主任务用 delay 让出）
static volatile bool g_fetchDone;
static volatile int  g_fetchCode;
static String g_fetchBody;

// HTTPS + gzip 解压放进独立大栈任务：mbedTLS 握手吃栈大，默认 loopTask 8KB 会栈溢出
static void qwFetchTask(void *arg) {
  String *url = (String *)arg;
  WiFiClientSecure client;
  client.setInsecure();                    // 公开天气数据，无需校验证书
  HTTPClient http;
  http.setTimeout(12000);
  http.setReuse(false);
  String body;
  int code = 0;
  if (http.begin(client, *url)) {
    http.addHeader("Accept", "application/json");
    code = http.GET();
    body = http.getString();
  }
  http.end();
  if (code == 200 && body.length() > 2 && (uint8_t)body[0] == 0x1f && (uint8_t)body[1] == 0x8b)
    body = gunzipBody(body);               // QWeather 总是返回 gzip
  g_fetchCode = code;
  g_fetchBody = body;
  g_fetchDone = true;
  vTaskDelete(NULL);
}

static String httpGetJson(const String &url) {
  String u = url;
  g_fetchDone = false;
  g_fetchCode = 0;
  g_fetchBody = String();
  xTaskCreate(qwFetchTask, "qwx", 32768, &u, 3, NULL);   // 32KB 栈，够 mbedTLS 握手
  uint32_t t0 = millis();
  while (!g_fetchDone && millis() - t0 < 20000) delay(20);   // 最多等 20s
  wxCode = g_fetchCode;
  wxSnip = g_fetchBody.substring(0, 300);
  if (wxCode != 200) Serial.printf("qw HTTP %d\n", wxCode);
  return (wxCode == 200) ? g_fetchBody : String();
}

static String qwUrl(const char *path) {
  String u = "https://" QW_HOST;
  u += path; u += "?location="; u += cfg.city; u += "&key=" QW_KEY;
  return u;
}

// 第 n 次出现的 key 之后的位置（n 从 0 起），供逐日解析 daily[] 用
static int nthAfter(const String &s, const char *needle, int n) {
  int p = 0;
  for (int i = 0; i <= n; i++) {
    p = s.indexOf(needle, p);
    if (p < 0) return -1;
    p += strlen(needle);
  }
  return p;
}
static bool readQuoted(const String &s, int at, String &out) {
  int j = s.indexOf('"', at);
  if (j < 0) return false;
  out = s.substring(at, j);
  return true;
}
#endif

static void fetchWeatherOnce() {
  wx.ok = false;
  wx.type = ""; wx.wendu = ""; wx.shidu = ""; wx.quality = ""; wx.warn = "";
  for (uint8_t i = 0; i < 3; i++) { wx.ftype[i] = ""; wx.flow[i] = ""; wx.fhigh[i] = ""; }
  strcpy(updStr, "--:--");

#if !defined(ESP32)
  Serial.println(F("qw: 需要 ESP32（HTTPS）"));
  return;
#else
  String b;

  // 实况
  b = httpGetJson(qwUrl("/v7/weather/now"));
  if (b.length()) {
    jsonField(b, "\"text\":\"", wx.type);
    jsonField(b, "\"temp\":\"", wx.wendu);
    jsonField(b, "\"humidity\":\"", wx.shidu);
    String ot;
    if (jsonField(b, "\"obsTime\":\"", ot) && ot.length() >= 16)   // "2026-12-24T09:50+08:00"
      ot.substring(11, 16).toCharArray(updStr, sizeof(updStr));       // "09:50"
  }

  // 三日预报
  b = httpGetJson(qwUrl("/v7/weather/3d"));
  if (b.length()) {
    for (int i = 0; i < 3; i++) {
      int at = nthAfter(b, "\"textDay\":\"", i);
      if (at < 0) break;
      String t; if (readQuoted(b, at, t)) wx.ftype[i] = t;
      at = nthAfter(b, "\"tempMax\":\"", i); if (at >= 0) { String v; if (readQuoted(b, at, v)) wx.fhigh[i] = v; }
      at = nthAfter(b, "\"tempMin\":\"", i); if (at >= 0) { String v; if (readQuoted(b, at, v)) wx.flow[i] = v; }
    }
  }

  // 空气
  b = httpGetJson(qwUrl("/v7/air/now"));
  if (b.length()) jsonField(b, "\"category\":\"", wx.quality);

  // 预警：拼成「类型+级别+预警」短文案（如 寒潮蓝色预警），与旧 d1 源格式一致
  b = httpGetJson(qwUrl("/v7/warning/now"));
  if (b.length()) {
    String tn, lv;
    jsonField(b, "\"typeName\":\"", tn);
    jsonField(b, "\"level\":\"", lv);
    if (tn.length()) wx.warn = tn + lv + "预警";
    else { int at = nthAfter(b, "\"text\":\"", 0); String t; if (at >= 0 && readQuoted(b, at, t)) wx.warn = t; }
  }

  wx.high = wx.fhigh[0];
  wx.low = wx.flow[0];
  wx.ok = wx.type.length() > 0;

  Serial.printf("wx: 实况 %s %s 湿度%s 空气%s%s%s\n", wx.type.c_str(), wx.wendu.c_str(),
                wx.shidu.c_str(), wx.quality.c_str(), wx.warn.length() ? " 预警:" : "", wx.warn.c_str());
  Serial.printf("  %s %s~%s | %s %s~%s | %s %s~%s\n",
                wx.ftype[0].c_str(), wx.flow[0].c_str(), wx.fhigh[0].c_str(),
                wx.ftype[1].c_str(), wx.flow[1].c_str(), wx.fhigh[1].c_str(),
                wx.ftype[2].c_str(), wx.flow[2].c_str(), wx.fhigh[2].c_str());
#endif
}

// 天气外层封装：失败重试（最多 3 次，退避 1.5/3 s）→ 仍失败则保留兜底数据（上次成功或 EEPROM 缓存）
static void fetchWeather() {
  Wx bak = wx;                                   // 备份现有数据（可能是开机加载的缓存或上次成功）
  char bakUpd[8]; memcpy(bakUpd, updStr, sizeof(updStr));
  for (uint8_t attempt = 0; attempt < 3; attempt++) {
    fetchWeatherOnce();
    if (wx.ok) {
      if (!wx.wendu.length())   wx.wendu = bak.wendu;          // 个别接口没拿到时用上次值补齐，避免留空
      if (!wx.shidu.length())   wx.shidu = bak.shidu;
      if (!wx.quality.length()) wx.quality = bak.quality;
      for (uint8_t i = 0; i < 3; i++) {
        if (!wx.ftype[i].length()) {
          wx.ftype[i] = bak.ftype[i]; wx.flow[i] = bak.flow[i]; wx.fhigh[i] = bak.fhigh[i];
        }
      }
      wx.high = wx.fhigh[0]; wx.low = wx.flow[0];
      wxFromCache = false;
      saveWxCache();
      return;
    }
    Serial.printf("wx: 第 %u 次抓取失败\n", attempt + 1);
    wx = bak; memcpy(updStr, bakUpd, sizeof(updStr));            // 恢复备份，绝不用半份数据
    if (attempt < 2) delay(1500);
  }
  if (wx.ok) {
    wxFromCache = true;
    Serial.printf("wx: 3 次均失败，兜底用缓存天气 %s %s（观测 %s）\n", wx.type.c_str(), wx.wendu.c_str(), updStr);
  } else {
    Serial.println(F("wx: 无兜底缓存可用"));
  }
}

static bool syncTimeNTP() {
  setTimezoneCST();
  uint32_t t0 = millis();
  while (time(nullptr) < 1700000000L && millis() - t0 < 12000) delay(200);
  return time(nullptr) > 1700000000L;
}
static bool syncTimeHTTP() {
  String body = httpGet("http://quan.suning.com/getSysTime.do");
  int i = body.indexOf("\"sysTime2\":\"");
  if (i < 0) return false;
  i += 13;
  if (i + 19 > (int)body.length()) return false;
  int y = body.substring(i, i + 4).toInt(), mo = body.substring(i + 5, i + 7).toInt();
  int d = body.substring(i + 8, i + 10).toInt(), h = body.substring(i + 11, i + 13).toInt();
  int mi = body.substring(i + 14, i + 16).toInt(), se = body.substring(i + 17, i + 19).toInt();
  if (y < 2020) return false;
  timeval tv;
  tv.tv_sec = epochFromYMDHMS(y, mo, d, h, mi, se) - 8 * 3600;
  tv.tv_usec = 0;
  settimeofday(&tv, nullptr);
  return true;
}

// ================= 网页 =================
static void handleRoot() {
  String h;
  h.reserve(4200);
  h += F("<!doctype html><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>");
  h += F("<title>教室日历屏</title><style>body{font-family:sans-serif;max-width:560px;margin:18px auto;padding:0 12px;font-size:15px}"
         "input{width:100%;padding:7px;margin:3px 0;box-sizing:border-box;font-size:15px}"
         "table{width:100%;border-collapse:collapse}td{padding:2px}th{font-weight:600;font-size:13px;color:#555}"
         "button{width:100%;padding:12px;background:#111;color:#fff;border:0;font-size:16px;margin-top:14px}"
         "h3{margin:18px 0 6px}.k{color:#666;font-size:13px}</style>");
  h += F("<h3>WiFi</h3><form method='post' action='/save'>");
  h += F("名称<input name='s' value='"); h += cfg.ssid; h += F("'>");
  h += F("密码<input name='p' type='password' placeholder='不改则留空'>");
  h += F("<h3>城市</h3>代码<input name='c' value='"); h += cfg.city;
  h += F("'><div class='k'>南京 101190101 · 北京 101010100 · 上海 101020100</div>");
  h += F("显示名<input name='n' value='"); h += cfg.cname; h += F("'>");

  h += F("<h3>课表（周一~周五）</h3><table><tr><th>时间</th>");
  static const char *WD[5] = {"一", "二", "三", "四", "五"};
  for (uint8_t w = 0; w < 5; w++) { h += F("<th>周"); h += WD[w]; h += F("</th>"); }
  h += F("</tr>");
  for (uint8_t p = 0; p < 6; p++) {
    h += F("<tr><td><input name='t"); h += String(p); h += F("' value='"); h += tt.t[p]; h += F("'></td>");
    for (uint8_t w = 0; w < 5; w++) {
      h += F("<td><input name='c"); h += String(p); h += F("_"); h += String(w);
      h += F("' value='"); h += tt.c[p][w]; h += F("'></td>");
    }
    h += F("</tr>");
  }
  h += F("</table><button>保存并重启</button></form>");
  h += F("<div class='k'>IP "); h += apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
  h += F(" · <a href='/refresh'>立即刷屏</a> · <a href='/status'>状态</a></div>");
  server.send(200, "text/html; charset=utf-8", h);
}

static void handleSave() {
  if (server.hasArg("s") && server.arg("s").length())
    { strncpy(cfg.ssid, server.arg("s").c_str(), sizeof(cfg.ssid) - 1); cfg.ssid[sizeof(cfg.ssid) - 1] = 0; }
  if (server.hasArg("p") && server.arg("p").length() >= 8)
    { strncpy(cfg.pass, server.arg("p").c_str(), sizeof(cfg.pass) - 1); cfg.pass[sizeof(cfg.pass) - 1] = 0; }
  if (server.hasArg("c") && server.arg("c").length())
    { strncpy(cfg.city, server.arg("c").c_str(), sizeof(cfg.city) - 1); cfg.city[sizeof(cfg.city) - 1] = 0; }
  if (server.hasArg("n") && server.arg("n").length())
    { strncpy(cfg.cname, server.arg("n").c_str(), sizeof(cfg.cname) - 1); cfg.cname[sizeof(cfg.cname) - 1] = 0; }
  cfg.magic = CFG_MAGIC;
  saveCfg();

  for (uint8_t p = 0; p < 6; p++) {
    String k = "t" + String(p);
    if (server.hasArg(k)) { strncpy(tt.t[p], server.arg(k).c_str(), sizeof(tt.t[p]) - 1); tt.t[p][sizeof(tt.t[p]) - 1] = 0; }
    for (uint8_t w = 0; w < 5; w++) {
      String kk = "c" + String(p) + "_" + String(w);
      if (server.hasArg(kk)) { strncpy(tt.c[p][w], server.arg(kk).c_str(), sizeof(tt.c[p][w]) - 1); tt.c[p][w][sizeof(tt.c[p][w]) - 1] = 0; }
    }
  }
  saveTT();
  server.send(200, "text/html; charset=utf-8", F("<meta charset='utf-8'><h3>已保存，重启中…</h3>"));
  delay(800);
  ESP.restart();
}

static void handleRefresh() {
  server.send(200, "text/html; charset=utf-8", F("<meta charset='utf-8'><h3>正在重新刷屏（约 30 秒）</h3>"));
  forceRefresh = true;
}

static void handleStatus() {
  time_t now = time(nullptr);
  struct tm *t = localtime(&now);
  LDate lt;
  bool lok = lunarOf(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, lt);
  const char *tn = nullptr;
  int nd = nextTerm(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, &tn);
  String s;
  s.reserve(420);
  s += "now=" + String(t->tm_year + 1900) + "-" + String(t->tm_mon + 1) + "-" + String(t->tm_mday);
  { char hm[8]; snprintf(hm, sizeof(hm), " %02d:%02d", t->tm_hour, t->tm_min); s += hm; }
  s += " wd=" + String(dowOf(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday));
  s += " lunar=";
  if (lok) { char b[24]; lunarText(lt, b, sizeof(b)); s += b; } else s += "FAIL";
  s += " next=" + String(nd) + (tn ? tn : "-");
  const char *f = festivalOf(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
  s += " fest=" + String(f ? f : "-");
  s += " wx=" + (wx.ok ? wx.type + " " + wx.wendu + " " + wx.shidu + " " + wx.quality + " upd " + updStr + (wxFromCache ? String("(缓存)") : String("")) : String("offline"));
  s += " warn=" + (wx.warn.length() ? wx.warn : String("-"));
  s += " ssid=" + String(cfg.ssid) + " city=" + String(cfg.city) + " name=" + String(cfg.cname);
  s += " ip=" + (apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString());
  s += " rssi=" + String(WiFi.RSSI()) + " heap=" + String(ESP.getFreeHeap()) + " up=" + String(millis() / 1000);
  s += " rst=" + resetReasonStr();
  s += "\n";
  server.send(200, "text/plain; charset=utf-8", s);
}

static void handleWxDbg() {
  fetchWeather();
  String s = "code=" + String(wxCode) + "\n";
  s += "snip=" + wxSnip + "\n";
  s += "type=" + wx.type + " temp=" + wx.wendu + " sd=" + wx.shidu + " aqi=" + wx.quality + " warn=" + wx.warn + "\n";
  for (uint8_t i = 0; i < 3; i++)
    s += String(i) + ": " + wx.ftype[i] + " " + wx.flow[i] + "~" + wx.fhigh[i] + "\n";
  server.send(200, "text/plain; charset=utf-8", s);
}

static void startWeb() {
  server.on("/", handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/refresh", handleRefresh);
  server.on("/status", handleStatus);
  server.on("/wx", handleWxDbg);
  server.onNotFound(handleRoot);
  server.begin();
}

// ================= 版面（v4 新中式：墨条页眉 / 红色衬线大日期 / 毛笔节气 / 红色课表条） =================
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

// ---------------- 水墨线稿基础图元 ----------------
static void hline(int x, int y, int w, uint8_t c) { display.drawFastHLine(x, y, w, c); }
static void vline(int x, int y, int h, uint8_t c) { display.drawFastVLine(x, y, h, c); }

// 等腰三角形（顶点 x0,y0；底边 y1 半宽 hw）——松树剪影用
static void tri(int x0, int y0, int hw, int y1, uint8_t c) {
  for (int y = y0; y <= y1; y++) {
    float t = (float)(y - y0 + 1) / (float)(y1 - y0 + 1);
    int w = (int)(hw * t + 0.5f);
    display.drawFastHLine(x0 - w, y, 2 * w + 1, c);
  }
}

// 日期种子（每次刷新按当天固定，跨天轮换山水/梅花/诗句）
static uint32_t daySeed(int Y, int M, int Dm) {
  uint32_t s = (uint32_t)Y * 372u + (uint32_t)M * 31u + (uint32_t)Dm;
  s ^= s << 13; s ^= s >> 17; s ^= s << 5;
  return s;
}

// 诗句：按节气固定（同一节气内不变，换节气才换），竖排 5 字；落款印用末字
// 春/夏/秋各 1 首，冬 4 首按节气轮（立冬/小雪→0，大雪/冬至→1，小寒/大寒→2 …）
static const char *POEM_SPR = "春眠不觉晓";
static const char *POEM_SUM = "荷风送香气";
static const char *POEM_AUT = "空山新雨后";
static const char *POEM_WIN[4] = {"晚来天欲雪", "独钓寒江雪", "风雪夜归人", "能饮一杯无"};
static const char *poemForTerm(int ti) {
  if (ti < 6) return POEM_SPR;          // 立春..谷雨
  if (ti < 12) return POEM_SUM;         // 立夏..大暑
  if (ti < 18) return POEM_AUT;         // 立秋..霜降
  return POEM_WIN[ti & 3];              // 立冬..大寒
}

// 水墨山水：红日 + 两重远山剪影 + 松 + 水纹 + 一叶扁舟（左下 1..145 × 232..296）
static void landscape(uint8_t v) {
  static const float L_FAR[3][4][3] = {
    {{30, 11, 15.0f}, {64, 9, 9.0f}, {104, 11, 13.0f}, {134, 10, 7.0f}},
    {{26, 10, 14.0f}, {72, 11, 10.0f}, {112, 9, 16.0f}, {140, 8, 6.0f}},
    {{44, 12, 17.0f}, {92, 10, 8.0f}, {122, 10, 12.0f}, {16, 7, 6.0f}},
  };
  static const float L_MID[3][4][3] = {
    {{18, 15, 8.0f}, {52, 12, 5.0f}, {90, 16, 8.0f}, {128, 12, 6.0f}},
    {{20, 13, 7.0f}, {60, 12, 9.0f}, {104, 12, 5.0f}, {138, 9, 7.0f}},
    {{32, 14, 9.0f}, {76, 12, 6.0f}, {110, 14, 10.0f}, {140, 8, 4.0f}},
  };
  static const uint8_t SUNX[3] = {120, 44, 92};
  static const uint8_t SUNY[3] = {239, 239, 236};
  static const uint8_t PINEX[3] = {30, 104, 62};
  static const uint8_t BOATX[3] = {102, 26, 66};
  const float (*FAR)[3] = L_FAR[v % 3];
  const float (*MID)[3] = L_MID[v % 3];
  int px = PINEX[v % 3], bx = BOATX[v % 3];
  display.fillCircle(SUNX[v % 3], SUNY[v % 3], 5, GxEPD_RED);   // 先画红日，远山压住下沿
  for (int x = 1; x < 146; x++) {                      // 远山：高斯峰叠加的剪影
    float s = 0;
    for (int i = 0; i < 4; i++) {
      float d = (x - FAR[i][0]) / FAR[i][1];
      s += FAR[i][2] * expf(-d * d);
    }
    int ytop = 252 - (int)(s + 0.5f);
    if (ytop < 252) display.drawFastVLine(x, ytop, 252 - ytop + 1, GxEPD_BLACK);
  }
  for (int x = 1; x < 146; x++) {                      // 中景丘陵
    float s = 0;
    for (int i = 0; i < 4; i++) {
      float d = (x - MID[i][0]) / MID[i][1];
      s += MID[i][2] * expf(-d * d);
    }
    int ytop = 275 - (int)(s + 0.5f);
    if (ytop < 275) display.drawFastVLine(x, ytop, 275 - ytop + 1, GxEPD_BLACK);
  }
  tri(px, 255, 3, 262, GxEPD_BLACK);                   // 松：三层三角剪影
  tri(px, 260, 5, 268, GxEPD_BLACK);
  tri(px, 265, 7, 274, GxEPD_BLACK);
  vline(px, 268, 9, GxEPD_BLACK);
  hline(6, 280, 33, GxEPD_BLACK);                      // 水面横断纹
  hline(50, 280, 25, GxEPD_BLACK);
  hline(22, 285, 39, GxEPD_BLACK);
  hline(88, 285, 31, GxEPD_BLACK);
  hline(50, 290, 51, GxEPD_BLACK);
  hline(10, 294, 23, GxEPD_BLACK);
  hline(72, 294, 59, GxEPD_BLACK);
  for (int i = 0; i < 14; i++) display.drawPixel(bx + i, 288, GxEPD_BLACK);     // 船身
  for (int i = 0; i < 10; i++) display.drawPixel(bx + 2 + i, 287, GxEPD_BLACK);
  for (int i = 0; i < 5; i++) display.drawPixel(bx + 4 + i, 286, GxEPD_BLACK);
  vline(bx + 6, 278, 9, GxEPD_BLACK);                  // 桅
  for (int r = 0; r < 7; r++) hline(bx + 7, 278 + r, r + 1, GxEPD_BLACK);       // 帆
}

// 墨梅枝：左上留白处的中国风细部（黑枝 + 朱红五瓣梅 + 花苞）
static void plumBranch(uint8_t v) {
  static const int PB[3][11][2] = {
    {{140,158},{138,146},{139,132},{136,118},{137,106},{133,94},{134,82},{130,70},{131,58},{127,46},{128,38}},
    {{145,158},{139,148},{133,138},{134,126},{127,114},{125,100},{119,88},{118,74},{112,62},{111,48},{112,40}},
    {{137,158},{133,146},{137,132},{128,118},{130,102},{122,90},{126,76},{120,62},{123,50},{119,42},{121,38}},
  };
  static const int SB[3][3][4] = {
    {{137,106,124,98},{138,146,126,138},{130,70,120,64}},
    {{134,126,145,118},{127,114,137,106},{118,74,128,68}},
    {{137,132,147,124},{130,102,140,94},{126,76,116,68}},
  };
  static const int FL[3][7][2] = {
    {{131,44},{124,60},{126,84},{136,100},{123,100},{141,126},{128,140}},
    {{113,42},{122,62},{114,80},{128,94},{131,110},{120,122},{135,140}},
    {{125,46},{118,64},{128,84},{119,96},{139,106},{131,120},{138,144}},
  };
  static const int BD[3][4][2] = {
    {{128,38},{120,64},{138,132},{136,112}},
    {{145,116},{116,56},{118,102},{138,122}},
    {{148,122},{120,52},{141,92},{122,112}},
  };
  uint8_t k = v % 3;
  for (int i = 0; i + 1 < 11; i++)
    display.drawLine(PB[k][i][0], PB[k][i][1], PB[k][i + 1][0], PB[k][i + 1][1], GxEPD_BLACK);
  for (int i = 0; i < 3; i++)
    display.drawLine(SB[k][i][0], SB[k][i][1], SB[k][i][2], SB[k][i][3], GxEPD_BLACK);
  // 梅花：五瓣（红）+ 花心（白）
  for (int i = 0; i < 7; i++) {
    int x = FL[k][i][0], y = FL[k][i][1];
    display.fillCircle(x, y - 2, 1, GxEPD_RED);
    display.fillCircle(x + 2, y, 1, GxEPD_RED);
    display.fillCircle(x + 1, y + 2, 1, GxEPD_RED);
    display.fillCircle(x - 1, y + 2, 1, GxEPD_RED);
    display.fillCircle(x - 2, y, 1, GxEPD_RED);
  }
  for (int i = 0; i < 4; i++) display.drawPixel(BD[k][i][0], BD[k][i][1], GxEPD_RED);   // 花苞
}

static void drawPage(void) {
  time_t now = time(nullptr);
  struct tm *tp = localtime(&now);
  static struct tm tmv;
  if (tp) tmv = *tp;
  int Y = tmv.tm_year + 1900, M = tmv.tm_mon + 1, Dm = tmv.tm_mday;
  int wd = dowOf(Y, M, Dm);
  uint32_t sd = daySeed(Y, M, Dm);        // 每日轮换：山水/梅花/诗句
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
  int curM = 0, curD = 0, curTi = 0;
  for (int k = 0; k <= 20; k++) {
    time_t tk = now - (time_t)k * 86400;
    struct tm t2;
    localtime_r(&tk, &t2);
    int idx = termOfDay(t2.tm_year + 1900, t2.tm_mon + 1, t2.tm_mday);
    if (idx >= 0) {
      tcur = TERM_NAME[idx];
      curM = t2.tm_mon + 1;
      curD = t2.tm_mday;
      curTi = idx;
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
    gfText(F_R14, 342, 13, gz1, GxEPD_RED, 'r', 1, 0);
    gfText(F_R14, 342, 29, gz2, GxEPD_RED, 'r', 1, 0);
    display.fillRoundRect(350, 4, 39, 39, 2, GxEPD_RED);
    display.drawRect(353, 7, 33, 33, GxEPD_WHITE);
    if (hasL) {
      // 印章：17px 楷体（霞鹜文楷）单色字模；只取月名的第一个字（lunarMonthChar 返回的是整串指针，
      // 直接传会把「冬月初八」4 字全按居中画在同一条线上叠成一团 → 看起来像「月月」）
      char mc[8] = {0};
      const char *ms = lunarMonthChar(ltxt);
      uint8_t mn = cpLen(ms);
      memcpy(mc, ms, mn);
      mc[mn] = 0;
      gfText(F_S17, 369, 16, mc, GxEPD_WHITE, 'c', 1, 0);
      gfText(F_S17, 369, 30, "月", GxEPD_WHITE, 'c', 1, 0);
    }

    // ---------- 2. 左栏：红色大号衬线日期 + 星期 + 农历 ----------
    snprintf(buf, sizeof(buf), "%d", Dm);
    gfDraw(F_A86, 30, 118, buf, GxEPD_RED, 0);
    snprintf(buf, sizeof(buf), "星期%s", WKS[wd]);
    gfText(F_R15, 36, 133, buf, GxEPD_RED, 'l', 1, 2);
    if (hasL) {
      snprintf(buf, sizeof(buf), "农历%s", ltxt);
      gfText(F_R14, 32, 154, buf, GxEPD_BLACK, 'l', 1, 0);
    }

    // ---------- 2b. 墨梅枝：填左上留白 ----------
    plumBranch((uint8_t)(curTi % 3));      // 梅花按节气换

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
      gfText(F_B32, 96, 190, t2, GxEPD_BLACK, 'c', 1, 1);
      snprintf(buf, sizeof(buf), "%d/%d", curM, curD);
      int16_t w = gfText(F_R14, 30, 219, buf, GxEPD_BLACK, 'l', 1, 0);
      if (nd == 0 && tnxt) snprintf(buf, sizeof(buf), "今日%s", tnxt);
      else if (nd > 0 && tnxt) snprintf(buf, sizeof(buf), "%d天后%s", nd, tnxt);
      else buf[0] = 0;
      if (buf[0]) gfText(F_R14, 30 + w + 4, 219, buf, GxEPD_RED, 'l', 1, 0);   // 整体左移，给右侧大字温度让位
    }

    // ---------- 4. 水墨山水（原曲线图位置） ----------
    landscape((uint8_t)((sd >> 17) % 3));

    // ---------- 5. 竖排诗句条 + 落款印 ----------
    vline(156, 44, 129, GxEPD_BLACK);
    {
      const char *poem = poemForTerm(curTi);   // 诗句按节气固定
      const char *p = poem;
      int i = 0;
      char last[8] = {0};
      while (*p) {
        const char *q = p;
        nextCp(p);
        char ch[8] = {0};
        memcpy(ch, q, (size_t)(p - q));
        memcpy(last, ch, sizeof(last));
        gfText(F_B20, 203, 57 + i * 21, ch, GxEPD_BLACK, 'c', 1, 0);
        i++;
      }
      display.fillRoundRect(192, 152, 22, 22, 2, GxEPD_RED);
      display.drawRect(195, 155, 16, 17, GxEPD_WHITE);
      gfText(F_R15, 202, 163, last, GxEPD_WHITE, 'c', 1, 0);   // 落款印 = 诗句末字
    }

    // ---------- 6. 月历 ----------
    {
      const float x0 = 252, cw = (392 - 252) / 7.0f;
      for (uint8_t i = 0; i < 7; i++) {
        gfText(F_R15, (int16_t)(x0 + i * cw + cw / 2), 52, WKS[i],
               (i == 0 || i == 6) ? GxEPD_RED : GxEPD_BLACK, 'c', 1, 0);
      }
      display.drawFastHLine(252, 62, 141, GxEPD_BLACK);
      uint8_t first = dowOf(Y, M, 1);
      uint8_t total = daysInMonth(Y, M);
      for (uint8_t d = 1; d <= total; d++) {
        uint8_t idx = first + d - 1;
        uint8_t c = idx % 7, r = idx / 7;
        int16_t cx = (int16_t)(x0 + c * cw + cw / 2);
        int16_t cy = 73 + r * 18;
        snprintf(buf, sizeof(buf), "%d", d);
        if (d == Dm) {
          display.fillRoundRect(cx - 10, cy - 8, 21, 17, 4, GxEPD_RED);
          gfText(F_R15, cx, cy, buf, GxEPD_WHITE, 'c', 1, 0);
        } else {
          gfText(F_R15, cx, cy, buf, (c == 0 || c == 6) ? GxEPD_RED : GxEPD_BLACK, 'c', 1, 0);
        }
      }
    }

    // ---------- 7. 天气 ----------
    { String cn = truncChars(cfg.cname, 2);
      gfText(F_R14, 148, 188, cn.c_str(), GxEPD_BLACK, 'l', 1, 0); }
    if (wx.ok) {
      String ty = truncChars(wx.type, 4);
      gfText(F_R14, 180, 188, ty.c_str(), GxEPD_RED, 'l', 1, 0);

      String tpv = wx.wendu;
      int dot = tpv.indexOf('.');
      if (dot > 0) tpv = tpv.substring(0, dot);
      int16_t tw = gfDraw(F_A36, 146, 232, tpv.c_str(), GxEPD_BLACK, 0);
      gfText(F_R14, tw + 4, 220, "℃", GxEPD_BLACK, 'l', 1, 0);

      static const char *lab[2] = {"今天", "明天"};
      for (uint8_t i = 0; i < 2; i++) {
        int16_t yy = 250 + i * 17;
        gfText(F_R14, 150, yy, lab[i], GxEPD_BLACK, 'l', 1, 0);
        String hi = wx.fhigh[i], lo = wx.flow[i];
        hi.replace("高温", ""); hi.replace("℃", ""); hi.trim();
        lo.replace("低温", ""); lo.replace("℃", ""); lo.trim();
        snprintf(buf2, sizeof(buf2), "%s~%s", lo.c_str(), hi.c_str());
        String ft2 = truncChars(wx.ftype[i], 2);
        if (181 + gfW(F_R14, ft2.c_str()) + 3 + gfW(F_R14, buf2) <= 248) {
          int16_t w2 = gfText(F_R14, 181, yy, ft2.c_str(), GxEPD_BLACK, 'l', 1, 0);
          gfText(F_R14, 181 + w2 + 3, yy, buf2, GxEPD_BLACK, 'l', 1, 0);
        } else {
          String ft4 = truncChars(wx.ftype[i], 4);
          gfText(F_R14, 181, yy, ft4.c_str(), GxEPD_BLACK, 'l', 1, 0);
        }
      }
      String sdv = wx.shidu;
      if (sdv.endsWith("%")) sdv.remove(sdv.length() - 1);
      snprintf(buf, sizeof(buf), "湿度%s%%", sdv.c_str());
      gfText(F_R14, 148, 285, buf, GxEPD_BLACK, 'l', 1, 0);
      // 空气质量简写（QWeather category 多为 4 字，原样画会压到湿度）：优/良不变，其余 X度污染 → X污
      String air = wx.quality;
      if      (air == "轻度污染") air = "轻污";
      else if (air == "中度污染") air = "中污";
      else if (air == "重度污染") air = "重污";
      else if (air == "严重污染") air = "严污";
      gfText(F_R14, 248, 285, air.c_str(), GxEPD_RED, 'r', 1, 0);   // 右对齐到 x=248，2 字起画于 220，不与左侧湿度相接
    } else {
      gfText(F_R15, 148, 214, "天气获取失败", GxEPD_RED, 'l', 1, 0);
    }

    // ---------- 8. 课程表 ----------
    display.fillRoundRect(254, 180, 138, 22, 3, GxEPD_RED);
    gfText(F_R14, 260, 191, "今日课程表", GxEPD_WHITE, 'l', 1, 1);
    gfText(F_R14, 388, 191, "6节", GxEPD_WHITE, 'r', 1, 0);
    if (wd == 0 || wd == 6) {
      gfText(F_R15, 320, 246, "周末愉快", GxEPD_RED, 'c', 1, 1);
    } else {
      for (uint8_t i = 0; i < 6; i++) {
        int16_t yy = 214 + i * 15;
        gfText(F_R14, 292, yy, tt.t[i], GxEPD_BLACK, 'r', 1, 0);
        gfText(F_R15, 296, yy, tt.c[i][wd - 1], GxEPD_BLACK, 'l', 1, 0);
      }
    }

    // ---------- 9. 分隔线 ----------
    display.drawFastHLine(146, 176, 392 - 146 + 1, GxEPD_BLACK);
    display.drawFastVLine(250, 40, 296 - 40 + 1, GxEPD_BLACK);
  } while (display.nextPage());
}

static void refreshScreen() {
  display.init(115200);
  display.epd2.selectFastFullUpdate(false);
  uint32_t t0 = millis();
  drawPage();
  Serial.printf("draw %.1f s heap=%u\n", (millis() - t0) / 1000.0, ESP.getFreeHeap());
  // 三色全刷实测 18~30 s，GxEPD2 内部只等 25 s 就返回 "Busy Timeout!"
  // 这里补等 BUSY 真正空闲（忙=HIGH），再去休眠，避免刷一半断电花屏
  pinMode(EPD_BUSY, INPUT);
  uint32_t tw = millis();
  while (digitalRead(EPD_BUSY) == HIGH && millis() - tw < 60000) delay(20);
  Serial.printf("busy wait %lu ms\n", (unsigned long)(millis() - tw));
  delay(200);
  display.hibernate();
}

// ================= 电池：睡到下一个刷新档 =================
static void sleepTillNextSlot(struct tm *t) {
  uint8_t next = REFRESH_SLOTS[0];
  for (uint8_t i = 0; i < sizeof(REFRESH_SLOTS); i++)
    if (REFRESH_SLOTS[i] > t->tm_hour) { next = REFRESH_SLOTS[i]; break; }
  int32_t secs = (next > t->tm_hour)
                   ? (int32_t)(next - t->tm_hour) * 3600L - t->tm_min * 60 - t->tm_sec
                   : (int32_t)(24 - t->tm_hour + next) * 3600L - t->tm_min * 60 - t->tm_sec;
  if (secs < 30) secs = 30;                    // 兜底，别睡死
  Serial.printf("deep sleep %ld s -> %02d:00\n", (long)secs, next);
  Serial.flush();
  display.hibernate();                         // 屏进深睡，图像保持
  dns.stop();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);                         // 关射频，省下最大的一块
  delay(50);
  esp_sleep_enable_timer_wakeup((uint64_t)secs * 1000000ULL);
  esp_deep_sleep_start();                      // 不返回
}

// ================= 启动 =================
static void connectWiFi() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("EInk-School", DEF_AP_PASS);
  dns.start(53, "*", WiFi.softAPIP());
  // 固定 STA 地址，避免与 DHCP 池里的静态主机（本机 WLAN 192.168.1.105）撞 IP
  WiFi.config(IPAddress(192, 168, 1, 110), IPAddress(192, 168, 1, 1), IPAddress(255, 255, 255, 0), IPAddress(192, 168, 1, 1));
  WiFi.begin(cfg.ssid, cfg.pass);
  Serial.printf("wifi connect %s\n", cfg.ssid);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) { delay(250); Serial.print('.'); }
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println(F("\n== school calendar v4 (EInk42_UI_v4) =="));
#if defined(ESP32)
  SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
#endif
  loadCfg();
  loadWxCache();                            // 先把上次成功的天气装上，抓不到也不空屏
  loadTT();
  connectWiFi();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print(F("ip ")); Serial.println(WiFi.localIP());
    if (!syncTimeNTP()) { Serial.println(F("ntp fail -> http")); syncTimeHTTP(); }
    fetchWeather();
  } else {
    apMode = true;
    Serial.println(F("no wifi, AP only"));
  }
  startWeb();

  time_t now = time(nullptr);
  struct tm *t = localtime(&now);
  if (t) {
    Serial.printf("now %04d-%02d-%02d %02d:%02d dow=%d\n", t->tm_year + 1900, t->tm_mon + 1,
                  t->tm_mday, t->tm_hour, t->tm_min, dowOf(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday));
    redrawHour = t->tm_hour;
  }
  refreshScreen();
  sleepDeadline = millis() + (uint32_t)WAKE_WINDOW_S * 1000UL;
  Serial.printf("wake=%d, config window %d s, heap=%u\n",
                (int)esp_sleep_get_wakeup_cause(), WAKE_WINDOW_S, ESP.getFreeHeap());
  Serial.println(F("== ready =="));
}

void loop() {
  server.handleClient();
  dns.processNextRequest();

  static uint32_t lastRetry = 0;
  if (!apMode && WiFi.status() != WL_CONNECTED && millis() - lastRetry > 30000) {
    lastRetry = millis();
    WiFi.reconnect();
  }

  time_t now = time(nullptr);
  struct tm *t = localtime(&now);
  if (!t) { delay(500); return; }

  bool slotNow = false;
  for (uint8_t i = 0; i < sizeof(REFRESH_SLOTS); i++)
    if (t->tm_hour == REFRESH_SLOTS[i]) slotNow = true;

  if (forceRefresh || (slotNow && t->tm_hour != redrawHour)) {
    bool manual = forceRefresh;
    forceRefresh = false;
    redrawHour = t->tm_hour;
    Serial.printf("%s refresh @ %02d:%02d\n", manual ? "manual" : "scheduled", t->tm_hour, t->tm_min);
    if (WiFi.status() == WL_CONNECTED) {
      if (!syncTimeNTP()) syncTimeHTTP();
      fetchWeather();
    }
    refreshScreen();
    sleepDeadline = millis() + (uint32_t)WAKE_WINDOW_S * 1000UL;
  }

  // 窗口结束就深睡（AP 模式下不睡，留给人配网）
  if (ENABLE_DEEP_SLEEP && !apMode && WiFi.status() == WL_CONNECTED &&
      sleepDeadline && (int32_t)(millis() - sleepDeadline) >= 0)
    sleepTillNextSlot(t);

  delay(400);
}
