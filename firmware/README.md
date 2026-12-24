# 预编译固件（v4 · EInk42_UI_v4）

**注意：本目录固件由脱敏源码编译**（默认 WiFi/AP 口令、和风天气 API key 均为占位符，见 `sketch/EInk42_UI_v4.ino` 的 `DEF_*` 与 `QW_KEY`），不含真实凭据。真实配置保存在设备 EEPROM。

天气源：和风天气 QWeather（`devapi.qweather.com`），HTTPS+gzip，固件内用 ESP32-C3 ROM 的 miniz 解压、独立大栈任务跑 TLS。

| 文件 | 说明 | MD5 |
|---|---|---|
| EInk42_UI_v4_4096k.bin | 整片镜像（0x0 起一次写全） | `458751e2e618736772414726ca7a0957` |
| EInk42_UI_v4.ino.bin | 应用分区（0x10000） | `ef1168f585ede8f2f1fbc489be6da246` |
| EInk42_UI_v4.ino.partitions.bin | 分区表（0x8000，default 3.x） | 见 `md5sum` |
| boot_4.4.bin | ESP32-C3 IDF4.4 bootloader（0x0） | — |

## 整片烧写

```bash
python -m esptool --port COM6 --baud 460800 write-flash \
  --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x0 EInk42_UI_v4_4096k.bin
```

## 分四段烧写（等价）

```bash
python -m esptool --port COM6 --baud 460800 write-flash \
  --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x0 boot_4.4.bin \
  0x8000 EInk42_UI_v4.ino.partitions.bin \
  0xe000 <arduino15>/packages/esp32/hardware/esp32/2.0.17/tools/partitions/boot_app0.bin \
  0x10000 EInk42_UI_v4.ino.bin
```

## 说明

- 芯片：ESP32-C3（api1 ROM，需 IDF4.4 bootloader；2.0.17 自带的 13,248 B 版会起不来，故用 12,464 B 的 `boot_4.4.bin`）
- 编译：`arduino-cli compile --fqbn "esp32:esp32:esp32c3:PartitionScheme=default" sketch` → 约 1,040 KB（79% Flash / 58 KB RAM，含 TLS+gzip 解压）
- 串口：COM6（CH343），115200
- **不要**加 `CDCOnBoot=cdc`
