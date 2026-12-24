# EInk42 Calendar · 教室日历屏（新中式三色版）

一块 4.2 寸三色（黑白红）墨水屏的教室日历：大字日期 + 农历 + 二十四节气倒计时 + 实时天气 + 三日预报 + 小学生课表，配水墨山水、墨梅和竖排诗句的装饰版面。**刷完即深睡，每天早/中/晚三个整点自动刷新**，一块电池/充电宝能挂很久。

> 当前版本：**v4（EInk42_UI_v4）**。历史版本（8266 的 v1–v3.2、C3 移植版 School_c3）见文末「版本谱系」，不在本仓库。

![预览](assets/preview.png)

## 硬件

| 部件 | 型号 |
|---|---|
| 屏幕 | GDEY042Z98（SSD1683 驱动）400×300，黑白红三色 |
| 驱动板 | 3.3V 版驱动板 v1.3（**不能接 5V 到 3V3 脚**） |
| 主控 | ESP32-C3（也可编译 ESP8266，见 `board.h`） |

**ESP32-C3 接线**（实测接线图）：

| 信号 | SCK | MOSI/SDA | CS | DC | RST | BUSY |
|---|---|---|---|---|---|---|
| GPIO | 4 | 6 | 7 | 3 | 2 | 10 |

> GPIO2/8/9 是 strapping 脚，但实测屏线落在 2/3 上可正常用，不要在别处复用。三色全刷约 25–30 s。

## 功能

- **日历**：大号衬线艺术数字日期、星期、农历（2019–2050 表驱动）、干支生肖、二十四节气倒计时
- **天气**：和风天气 QWeather —— 实况 + 三日预报 + 湿度 + 空气 + 气象预警（原中国天气网 d1 接口已被 WAF 封）；带兜底：失败重试 3 次 + 上次成功结果写 EEPROM，抓不到也不空屏
- **课表**：小学生课表，存 EEPROM，网页可改；周末显示咖啡杯
- **装饰**：水墨山水（红日 + 远山 + 松 + 水纹 + 一叶扁舟）、墨梅枝、竖排诗句 + 落款印
  - 山水 3 组，按**日期**每天换
  - 梅花 3 组、诗句按**节气**固定（换节气才换），落款印 = 当日诗句末字
- **低功耗**：刷完 → 120 s 配网窗口 → 深睡到下一个整点档（06/12/18）
- **配网 AP**：`EInk-School`（口令见源码 `DEF_AP_PASS`）→ 手机连上后访问 `http://192.168.4.1` 改课表、看状态

## 目录结构

```
├── sketch/          Arduino 工程（EInk42_UI_v4.ino + gfont.h + gf_*.h 字库 + lunar/solarterm）
├── firmware/        预编译固件（整片镜像 + 应用 bin + 分区表 + bootloader）
├── tools/           字库烘焙管线 + 版面仿真
│   ├── gen_fonts2.py   1-bit 字库生成器（v4 主入口）
│   ├── render_ui.py    400×300 三色版面效果图渲染
│   ├── make_v4.py      School_c3 → UI_v4 的一次性改造脚本（历史，供参考）
│   └── gen_fonts.py    旧版（8266）字库生成器，历史保留
├── fonts/           自由字体（OFL）；两个大 CJK 字体经 `bash fonts/download.sh` 获取（重生成字库时才需要）
├── docs/            架构图与字库管线文档
└── assets/          预览图
```

## 快速上手

### 1. 烧录（预编译固件，一条命令）

```bash
python -m esptool --port COM6 --baud 460800 write-flash \
  --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x0 firmware/EInk42_UI_v4_4096k.bin
```

整片镜像自 `0x0` 一次写全（bootloader + 分区表 + boot_app0 + 应用），见 `firmware/README.md`。串口为 CH343，115200。

### 2. 首次配网

1. 上电后若连不上默认 WiFi，会自动进入 AP 模式
2. 手机连 `EInk-School`，浏览器开 `http://192.168.4.1`
3. 填 WiFi 名称/密码、城市代码（默认南京 `101190101`）、保存
4. 之后每天 06/08/10/12/14/16/18 点自动刷新（早 6 点到晚 6 点，每 2 小时一档）；也可访问 `/refresh` 手动刷

### 3. 重新编译

```bash
arduino-cli compile --fqbn "esp32:esp32:esp32c3:PartitionScheme=default" sketch
```

- 依赖：`GxEPD2` 库、ESP32 core 2.0.17
- **不要**加 `CDCOnBoot=cdc`（会切到未接线的原生 USB，串口全静默）

## 网页路由

| 路由 | 作用 |
|---|---|
| `/` | 课表配置页 |
| `/save` | 保存配置（WiFi/城市/课表） |
| `/refresh` | 手动刷新 |
| `/status` | 状态（时间/农历/天气/内存/复位原因） |
| `/wx` | 天气详情 |

## 字库管线

屏幕是 1-bit 三色，**没有灰阶**，字体需离线烘焙成单色位图写进 Flash。详见 [`docs/FONT_PIPELINE.md`](docs/FONT_PIPELINE.md)：

- 小字号（≤18px）：FreeType 单色栅格化 + hinting（细横不断线）
- 大字号 / 毛笔字：8× 超采样 + LANCZOS + 阈值
- 重生成：`python tools/gen_fonts2.py sketch`

## 架构

数据流、模块划分、刷新时序见 [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)（含 Mermaid 图）。

## 版本谱系

| 版本 | 平台 | 说明 |
|---|---|---|
| v1 / v2 / v3 / v3.1 / v3.2 | ESP8266 | 早期迭代，v3.2 为 8266 最终版 |
| School_c3 | ESP32-C3 | v3.2 的 C3 移植 |
| **v4 (EInk42_UI_v4)** | ESP32-C3 | 本仓库：新中式三色 UI、离线字库、按节气轮换 |

## 安全提示

- 源码默认值（`DEF_SSID`/`DEF_PASS`/`DEF_AP_PASS`）已脱敏为占位符，**请勿把真实口令提交到公开仓库**
- 真实配置保存在 EEPROM，通过网页 `/save` 修改，不写入源码

## 许可

固件与工具：MIT。字体见 [`fonts/README.md`](fonts/README.md)（均为 SIL OFL 1.1）。
