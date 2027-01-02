# ESP32 S3 固件（Seeed XIAO）

## 依赖

**Arduino IDE 方式**
1. Arduino IDE 2.x，安装 ESP32 开发板包（3.x）。
2. 库管理器安装：
   - `GxEPD2`（zinggjm）
   - `ArduinoJson`（bblanchon，7.x）
3. 开发板选择：`XIAO ESP32S3`，端口选设备管理器中实际出现的 COM 口（XIAO ESP32S3 原生 USB 串口为 `USB JTAG/serial debug unit`，本机实测 **COM5**；若使用 CH343 转串口则为对应 COM 口）。

**PlatformIO 方式**
```bash
cd firmware
python -m platformio run -t upload --upload-port COM5
python -m platformio device monitor --port COM5 --baud 115200
```
`platformio.ini` 已声明依赖（`GxEPD2`、`ArduinoJson`、`QRCode`），并用 `src_dir = XiaoEpdQuickShow` 指定源码目录。若 `board = seeed_xiao_esp32s3` 不被你的 platform 版本识别，改用 `esp32s3dev` 并配置上传端口。

## 扫码配网（AP + 二维码 + NVS）

固件启动时按以下顺序获取配置：

1. 读取 NVS（Preferences，namespace `quickshow`）中已保存的 `ssid` / `pass` / `api`；
2. NVS 为空则回退编译期 `config.h` / `config.local.h`；
3. Wi-Fi 连不上（或没有有效 SSID）→ 自动进入配网模式。

**手动进入配网**：按住 **KEY3（EE04：D4 / GPIO5；EE05：D9 / GPIO8）3 秒**，清除 NVS 并重启进入配网模式（已缓存的图片会保留，不会清 Flash）。

> 板载 **RESET 按键直接接 XIAO 的 EN 脚**，按下瞬间芯片即复位，程序无法检测"长按 3 秒"；因此清 NVS 配网统一用 KEY3 长按。短按 RESET 重启则会触发一次后端同步，失败时自动回退 Flash 缓存。

配网模式流程：

```
设备开启 AP "QUICKSHOW-XXXX" / "quickshow123" 并在墨水屏显示二维码
  → 手机相机扫屏幕二维码，一键加入该 AP
  → 浏览器自动弹出（或手动打开 http://192.168.4.1）
  → 选择 2.4GHz Wi-Fi、填密码与后端地址（如 http://192.168.1.5:5080）
  → 提交后写入 NVS，设备重启并自动连网
```

- 二维码为标准 `WIFI:T:WPA;S:<AP名>;P:<AP密码>;;` 格式，iOS / Android 相机可直接识别。
- AP 名称前缀与密码由 `config.h` 的 `AP_SSID_PREFIX`、`AP_PASSWORD` 控制，可在 `config.local.h` 覆盖。
- NVS 配置优先于编译期默认值，因此通过配网页换 Wi-Fi 后**无需重新烧录**。

## 配置（烧录前必改）

Wi-Fi 密码等私有信息**不要写进 `config.h`**（该文件会提交到 git）。在同目录新建 `config.local.h`（已被 `.gitignore` 忽略）覆盖任意宏：

```c
#pragma once
#define WIFI_SSID     "你的2.4G Wi-Fi名"
#define WIFI_PASSWORD "你的密码"
#define API_BASE_URL  "http://192.168.1.5:5080"
```

`config.h` 保存可提交的默认配置（屏幕引脚、驱动类、800x480、占位 Wi-Fi），并使用 `#ifndef` 包裹所有宏，因此 `config.local.h` 可覆盖其中任意项。完整可调项：

| 宏 | 说明 |
|---|---|
| `WIFI_SSID` / `WIFI_PASSWORD` | 2.4GHz Wi-Fi（ESP32 不支持 5GHz） |
| `API_BASE_URL` | 后端电脑的局域网 IP，如 `http://192.168.1.23:5080`，不能用 localhost |
| `EPD_DRIVER_CLASS` | 屏幕驱动类，800x480 默认 `GxEPD2_750_T7` |
| `EPD_PIN_CS/DC/RST/BUSY/POWER` | 屏幕控制与电源使能引脚 |
| `PIN_KEY1..4` | 按键引脚；`-1` 表示未连接 |

**驱动类**：GxEPD2 1.6.x 中 `GxEPD2_750` 是 640x384（IL0371），7.5" 800x480 应使用 `GxEPD2_750_T7` 派生类 `GxEPD2_750_UC8179`（默认）。Seeed 7.5" 屏驱动 IC 为 UC8179，而 `GxEPD2_750_T7` 面向 GD7965，其 `hasFastPartialUpdate=true` 会在全刷后额外写 old RAM(0x26)，可能导致多次翻页后闪烁白屏；派生类将其设为 `false`，每次按键都做干净的全刷（约 4.8 秒）。若颜色反了，改后端 `appsettings.json` 的 `ImageLibrary:Invert=true`，无需重新烧录；若 `DEBUG_PIN_SCAN` 设为 1，可串口打印 D0~D10 电平与按键命中用于排查接线。

## 硬件引脚（Seeed XIAO ePaper Display Board EE04 / EE05）

默认配置来自 Seeed 官方 EE04/EE05 原理图 / Seeed_GFX2，适配 7.5" 800x480 黑白屏。两块扩展板的屏幕引脚完全相同：

| 信号 | ESP32-S3 GPIO | XIAO 引脚 |
|---|---|---|
| SCK | GPIO7 | D8 |
| MOSI | GPIO9 | D10 |
| CS | GPIO44 | D7 |
| DC | GPIO10 | D16 |
| RESET | GPIO38 | D11 |
| BUSY | GPIO4 | D3 |
| PWR_EN（高有效） | GPIO43 | D6 |

按键（低电平有效，外部 10k 上拉；RESET 接 EN，仅作硬件复位）：

| 程序按键 | 功能 | EE04（默认） | EE05（在 config.local.h 覆盖） |
|---|---|---|---|
| KEY1 | 短按：上一张 | KEY0 = D1 / GPIO2 | Key1 = D1 / GPIO2 |
| KEY2 | 短按：下一张 | KEY1 = D2 / GPIO3 | Key2 = D2 / GPIO3 |
| KEY3 | 长按 3 秒：清 NVS 强制配网 | KEY2 = D4 / GPIO5 | Key3 = D9 / GPIO8 |
| RESET | 短按重启 → 主动同步后端，失败用缓存 | EN（硬件复位，不可编程） | 同左 |

> 若你的扩展板是其他版本，在 `config.local.h` 覆盖 `EPD_PIN_*` 与 `PIN_KEY*` 即可，不用改主程序。确认板型的方法：上电后未按键时 D4 若为 HIGH、D9 为 LOW 的是 EE04；D9 为 HIGH 的通常是 EE05。

## 运行流程与 Flash 图片缓存

```
上电 / 按 RESET 重启
  → 挂载 LittleFS（分区 spiffs，1.5MB，约可缓存 30 张 48KB 图）
  → 读取本地缓存清单 /img/manifest.txt
  → 连 Wi-Fi
       ├─ 成功：GET /api/gallery/manifest（校验 800x480）
       │        → 逐张检查 /img/<id>.raw：缺失或尺寸不对就下载并原子写入 Flash
       │        → 删除后端已不存在的缓存文件 → 保存新清单 → 显示第 1 张
       └─ 失败：保留原清单，直接显示 Flash 中缓存的图片（断网可用）
KEY1 短按 → index-1 → 从 Flash 读 48000 字节 → 全刷
KEY2 短按 → index+1 → 从 Flash 读 48000 字节 → 全刷
KEY3 长按 3 秒 → 清 NVS（保留图片缓存）→ 重启进入扫码配网
```

- 手机在管理页上传/删除图片后，**按一次 RESET 重启设备**即可看到最新图片组；无需重新烧录，也不再需要长按 KEY1。
- 缓存空间不足时自动按文件名淘汰最旧缓存；写入先落 `.tmp` 再改名，避免断电损坏。
- Wi-Fi 连不上但本地有缓存时，设备仍可翻页查看缓存图片（串口会提示长按 KEY3 配网）；完全没有缓存时才自动进入配网模式。

## 串口调试

`115200` 波特率。正常启动应看到：

```
[QuickShow] boot
[QuickShow] connecting WiFi....
[QuickShow] IP: 192.168.1.50
[QuickShow] manifest OK: 7 image(s)
[QuickShow] sync OK: 7 image(s), downloaded 7, removed 0, failed 0
[QuickShow] render img_a1b2c3d4e5f6 (1/7) [cache]
```

| 串口信息 | 含义 / 处理 |
|---|---|
| `sync FAILED -> using N cached image(s)` | 后端不可达，已回退到 Flash 缓存；按 KEY1/KEY2 仍可翻页，恢复网络后按 RESET 重新同步 |
| `WiFi FAILED` | 有缓存则显示缓存并提示长按 KEY3 配网；无缓存则自动进入配网模式 |
| `manifest HTTP 0` | 后端没启动，或 IP/端口写错，或电脑防火墙拦截 5080 |
| `size mismatch` | 后端 `ImageLibrary:Width/Height` 与固件 `EPD_WIDTH/HEIGHT` 不一致 |
| `raw short read` | 网络不稳，或后端处理图片超时（加大 `http.setTimeout`） |
| 屏幕全白无报错 | 驱动类不对，或屏幕接线错误 |
| 显示反色 | 后端 `Invert` 改 `true` |

## 已知限制

- 图片缓存容量受 `spiffs` 分区限制（默认 1.5MB，约 30 张）；超出后自动淘汰旧缓存。
- 每次翻页仍做一次全屏刷新（UC8179 全刷约 4.8 秒），但数据直接从 Flash 读取，不依赖网络。
- 图片数量无硬编码上限，但 manifest 全部存进 ESP32 内存；几百张以上建议后端分页。
- 配网页仅在设备 AP（192.168.4.1）下可访问，无认证；AP 密码可在 `config.local.h` 修改。
- 若使用非 EE05 扩展板，需按实际原理图在 `config.local.h` 覆盖屏幕与按键引脚。
