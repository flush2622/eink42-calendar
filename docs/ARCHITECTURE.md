# 架构说明（EInk42_UI_v4）

本文件用 Mermaid 描述系统组成、数据流与刷新时序。Mermaid 图在 GitHub 上原生渲染。

## 1. 系统总览

```mermaid
flowchart LR
    subgraph 外部["外部服务"]
        NTP["NTP 对时<br/>(aliyun/ntsc/pool)"]
        WX["中国天气网 d1<br/>实况 + calendar_new 三日预报"]
    end

    subgraph 设备["ESP32-C3 设备"]
        direction TB
        WIFI["WiFi STA<br/>固定 192.168.1.110<br/>AP: EInk-School"]
        HTTP["WebServer :80<br/>/ /save /refresh /status /wx"]
        DNS["DNSServer :53<br/>captive portal"]
        CFG["EEPROM 配置<br/>WiFi/城市/课表"]
        RTC["time()<br/>NTP/HTTP 对时"]
        LUNAR["lunar.h / solarterm.h<br/>农历·干支·节气(2019-2050 表)"]
        FONT["gfont.h + gf_*.h<br/>1-bit 位图字库"]
        RENDER["版面绘制<br/>drawPage()"]
        EPD["GxEPD2_3C<br/>SSD1683 400x300 三色"]
        SLEEP["esp_deep_sleep<br/>到 06/12/18 点"]
    end

    NTP --> RTC
    WX --> WIFI
    WIFI --> HTTP
    DNS --> HTTP
    CFG --> WIFI
    CFG --> RENDER
    RTC --> RENDER
    LUNAR --> RENDER
    FONT --> RENDER
    RENDER --> EPD
    HTTP --> CFG
    EPD --> SLEEP
```

## 2. 模块划分（对应 `EInk42_UI_v4.ino`）

| 模块 | 代码位置 | 职责 |
|---|---|---|
| 平台适配 | `board.h` | ESP8266/ESP32-C3 双平台引脚、WebServer 别名、时区 |
| 配置 | `loadCfg()` / `/save` | EEPROM 读写 WiFi、城市、课表 |
| 时间 | `syncTimeNTP()` / `syncTimeHTTP()` | NTP 对时，失败退 HTTP 头 `Date` |
| 农历 | `lunar.h` + `lunarText()` | 农历月日、干支、生肖、节日（表驱动 2019–2050） |
| 节气 | `solarterm.h` + `termOfDay()` | 当日节气 + 倒计时 |
| 天气 | `fetchWeather()` | d1 实况 + calendar_new 三日预报，`Wx` 结构 |
| 字库 | `gfont.h` | `gfText()`/`gfChar()`/`gfW()` 查表 blit |
| 版面 | `drawPage()` | 日历/天气/课表/山水/梅花/诗句布局 |
| 网页 | `startWeb()` | 配置页与状态接口 |
| 功耗 | `sleepTillNextSlot()` | 刷完深睡到下一个刷新档 |

## 3. 启动与刷新时序

```mermaid
sequenceDiagram
    participant MCU as ESP32-C3
    participant EEPROM as EEPROM
    participant AP as 手机/配网
    participant NET as WiFi/NTP/天气
    participant EPD as 墨水屏

    MCU->>EEPROM: loadCfg() / loadTT()
    MCU->>NET: connectWiFi() 固定 192.168.1.110
    alt WiFi 连上
        MCU->>NET: syncTimeNTP()，失败退 syncTimeHTTP()
        MCU->>NET: fetchWeather() 实况 + 三日预报
    else 连不上
        MCU->>AP: AP 模式 EInk-School，等待配网
    end
    MCU->>MCU: drawPage() 绘制 400x300
    MCU->>EPD: 三色全刷（25-30s，补等 BUSY 真正空闲）
    MCU->>MCU: 120s 配网窗口（网页可改课表/刷新）
    MCU->>EPD: hibernate() + esp_deep_sleep_start()
    Note over MCU: 睡到 06/12/18 点，RTC 定时唤醒
```

## 4. 数据流：天气 → 版面

```mermaid
flowchart TD
    A["HTTP GET d1.weather.com.cn<br/>实况 JSON"] --> B["jsonField() 解析<br/>temp/SD/weather/aqi/warn"]
    C["HTTP GET calendar_new<br/>当月日历页"] --> D["calScan() 抽三日<br/>高低温/天气类型"]
    B --> E["Wx 结构"]
    D --> E
    E --> F["drawPage() 天气区<br/>大字温度 + 三日预报 + 湿度/空气/预警"]
```

## 5. 装饰内容轮换

| 元素 | 选择依据 | 变化粒度 |
|---|---|---|
| 山水 `landscape(v)` | `(daySeed >> 17) % 3` | 每天 |
| 梅花 `plumBranch(v)` | 节气序号 `% 3` | 每个节气 |
| 诗句 `poemForTerm()` | 节气（春/夏/秋/冬 → 4 组 7 首） | 每个节气 |
| 落款印 | 当日诗句末字 | 随诗句 |

`daySeed(Y,M,D)` 由年月日做 xorshift 哈希，当天固定、跨天自动变，不联网、不占存储。

## 6. 字库管线（简述）

```mermaid
flowchart LR
    TTF["TTF 字体<br/>(Noto Serif SC / Ma Shan Zheng / LXGW WenKai)"] -->|"小字号 ≤18px<br/>FreeType 单色 + hinting"| MONO["1-bit 位图"]
    TTF -->|"大字/毛笔 8x 超采样<br/>+ LANCZOS + 阈值"| SS["1-bit 位图"]
    MONO --> H["gf_*.h C 数组<br/>(adv, bx, bl) 索引"]
    SS --> H
    H --> RUN["gfont.h 运行时查表 blit<br/>颜色在运行时定(黑/红)"]
```

详见 [`FONT_PIPELINE.md`](FONT_PIPELINE.md)。
