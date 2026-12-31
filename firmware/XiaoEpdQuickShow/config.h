#pragma once
// ============================================================
// QuickShow 固件配置
// 私有凭据请放在同目录 config.local.h（已被 .gitignore 忽略），
// 本文件只放可提交的默认值；#ifndef 保证本地文件可覆盖任意项。
// ============================================================

#if __has_include("config.local.h")
#include "config.local.h"
#endif

// ---------- Wi-Fi ----------
#ifndef WIFI_SSID
#define WIFI_SSID     "YOUR_WIFI_SSID"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#endif

// ---------- 后端服务 ----------
// 运行 mini web site 的电脑在局域网内的 IP，不要用 localhost
#ifndef API_BASE_URL
#define API_BASE_URL  "http://192.168.1.5:5080"
#endif

// ---------- 扫码配网（AP 模式）----------
// 连不上 Wi-Fi 或长按 KEY3 3 秒时开启；AP 名称 = 前缀 + MAC 后 4 位
#ifndef AP_SSID_PREFIX
#define AP_SSID_PREFIX   "QuickShow"
#endif
#ifndef AP_PASSWORD
#define AP_PASSWORD      "quickshow123"   // 8~63 位，二维码内含此密码
#endif
#ifndef PROVISION_KEY_HOLD_MS
#define PROVISION_KEY_HOLD_MS 3000        // 长按 KEY3 重置并进入配网
#endif

// ---------- 屏幕 ----------
#ifndef EPD_WIDTH
#define EPD_WIDTH     800
#endif
#ifndef EPD_HEIGHT
#define EPD_HEIGHT    480
#endif

// GxEPD2 驱动类，按你的 7.5" 屏驱动 IC 选择其一（见 firmware/README.md）：
//   GxEPD2_750            (常见 SSD1675 / UC8179C)
//   GxEPD2_750_T7         (SSD1680 / GDEY075T7)
//   GxEPD2_750_GDEY075T7
#ifndef EPD_DRIVER_CLASS
#define EPD_DRIVER_CLASS GxEPD2_750
#endif

// ---------- 引脚（Seeed XIAO ESP32S3）----------
// 使用 Seeed 板卡包提供的 D0~D10 宏。若你的环境没有这些宏，
// 直接改成 GPIO 号：D0=1 D1=2 D2=3 D3=4 D4=5 D5=6 D6=7 D7=8
#ifndef EPD_PIN_CS
#define EPD_PIN_CS    D5
#endif
#ifndef EPD_PIN_DC
#define EPD_PIN_DC    D6
#endif
#ifndef EPD_PIN_RST
#define EPD_PIN_RST   D7
#endif
#ifndef EPD_PIN_BUSY
#define EPD_PIN_BUSY  D4
#endif

// 4 个按键，内部上拉，按键另一端接 GND
#ifndef PIN_KEY1
#define PIN_KEY1      D0    // 上一张
#endif
#ifndef PIN_KEY2
#define PIN_KEY2      D1    // 下一张
#endif
#ifndef PIN_KEY3
#define PIN_KEY3      D2    // 预留
#endif
#ifndef PIN_KEY4
#define PIN_KEY4      D3    // 预留
#endif
