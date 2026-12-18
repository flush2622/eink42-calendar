// board.h —— ESP8266 / ESP32-C3 双平台适配层
#pragma once
#include <Arduino.h>

#if defined(ESP8266)
  #include <ESP8266WiFi.h>
  #include <ESP8266WebServer.h>
  #include <ESP8266HTTPClient.h>
  #define WEB_SERVER ESP8266WebServer
  #define BOARD_NAME "ESP8266"

#elif defined(ESP32)
  #include <WiFi.h>
  #include <WebServer.h>
  #include <HTTPClient.h>
  #define WEB_SERVER WebServer
  #define BOARD_NAME "ESP32"

#else
  #error "unsupported board"
#endif

// ---------------- 屏引脚 ----------------
// ESP8266 (nodemcuv2): 与商家接线图一致
// ESP32-C3: 按用户实测接线图（2-RST / 3-DC / 4-SCK / 6-SDA / 7-CS / 10-BUSY）
// 注意：GPIO2/8/9 是 strapping，但实测屏线就落在 2/3 上，可用；别在别处复用
#if defined(ESP32)
  #define EPD_SCK   4
  #define EPD_MOSI  6
  #define EPD_CS    7
  #define EPD_DC    3
  #define EPD_RST   2
  #define EPD_BUSY  10
#else
  #define EPD_SCK   14   // D5
  #define EPD_MOSI  13   // D7
  #define EPD_CS    15   // D8
  #define EPD_DC    4    // D2
  #define EPD_RST   2    // D4
  #define EPD_BUSY  5    // D1
#endif

// ---------------- 复位原因 ----------------
#if defined(ESP32)
  #include <esp_system.h>
  static inline String resetReasonStr() { return String((int)esp_reset_reason()); }
#else
  static inline String resetReasonStr() { return ESP.getResetReason(); }
#endif

// ---------------- 时区设置 ----------------
static inline void setTimezoneCST() {
#if defined(ESP32)
  configTzTime("CST-8", "ntp.aliyun.com", "ntp.ntsc.ac.cn", "pool.ntp.org");
#else
  configTime("CST-8", "ntp.aliyun.com", "ntp.ntsc.ac.cn", "pool.ntp.org");
#endif
}
