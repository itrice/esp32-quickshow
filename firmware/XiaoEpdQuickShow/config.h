#pragma once
// ============================================================
// QuickShow 固件配置
// 私有凭据请放在同目录 config.local.h（已被 .gitignore 忽略），
// 本文件只放可提交的默认值；#ifndef 保证本地文件可覆盖任意项。
//
// 默认硬件：Seeed XIAO ePaper Display Board EE04 (XIAO ESP32-S3 Plus)
//           + 7.5" 800x480 黑白 ePaper (UC8179 / GDEY075T7)
//           EE05 屏幕引脚相同，仅 KEY3 引脚改为 D9(GPIO8)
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
// 首次无配置、无缓存且连不上 Wi-Fi，或长按 KEY3 3 秒清 NVS 时开启；
// AP 名称 = 前缀 + MAC 后 4 位
#ifndef AP_SSID_PREFIX
#define AP_SSID_PREFIX   "QuickShow"
#endif
#ifndef AP_PASSWORD
#define AP_PASSWORD      "quickshow123"   // 8~63 位，二维码内含此密码
#endif
#ifndef PROVISION_KEY_HOLD_MS
#define PROVISION_KEY_HOLD_MS 3000        // 长按 KEY3 清 NVS 并强制进入配网
#endif

// ---------- 屏幕 ----------
#ifndef EPD_WIDTH
#define EPD_WIDTH     800
#endif
#ifndef EPD_HEIGHT
#define EPD_HEIGHT    480
#endif

// GxEPD2 驱动类：Seeed 7.5" 800x480 屏为 UC8179。
// GxEPD2_750_T7 面向 GD7965，默认 hasFastPartialUpdate=true 会在全刷后额外写 old RAM(0x26)，
// 在 UC8179 上可能导致多次翻页后闪烁并白屏。这里关闭快刷，每次都做干净的全刷。
class GxEPD2_750_UC8179 : public GxEPD2_750_T7
{
public:
    static const bool hasFastPartialUpdate = false;
    GxEPD2_750_UC8179(int16_t cs, int16_t dc, int16_t rst, int16_t busy)
        : GxEPD2_750_T7(cs, dc, rst, busy) {}
};
#ifndef EPD_DRIVER_CLASS
#define EPD_DRIVER_CLASS GxEPD2_750_UC8179
#endif

// ---------- EE04 / EE05 硬件引脚（官方原理图 / Seeed_GFX2）----------
// 硬件 SPI：SCK = GPIO7 (D8), MOSI = GPIO9 (D10)
#ifndef EPD_PIN_CS
#define EPD_PIN_CS    44      // GPIO44
#endif
#ifndef EPD_PIN_DC
#define EPD_PIN_DC    10      // GPIO10
#endif
#ifndef EPD_PIN_RST
#define EPD_PIN_RST   38      // GPIO38
#endif
#ifndef EPD_PIN_BUSY
#define EPD_PIN_BUSY  4       // GPIO4
#endif
#ifndef EPD_PIN_POWER
#define EPD_PIN_POWER 43      // GPIO43，高电平使能屏幕电源
#endif

// EE04 用户按键：低电平有效，外部 10k 上拉；板载 RESET 按键接 EN，
// 按下即硬件复位（软件无法检测长按），所以清 NVS 配网用 KEY3 长按实现。
// EE05 的 Key3 为 D9(GPIO8)，可通过 config.local.h 覆盖 PIN_KEY3
#ifndef PIN_KEY1
#define PIN_KEY1      D1      // GPIO2，板载 KEY0 / 程序 KEY1 -> 上一张
#endif
#ifndef PIN_KEY2
#define PIN_KEY2      D2      // GPIO3，板载 KEY1 / 程序 KEY2 -> 下一张
#endif
#ifndef PIN_KEY3
#define PIN_KEY3      D4      // GPIO5，板载 KEY2 / 程序 KEY3 -> 长按 3 秒清 NVS 重新配网
#endif
#ifndef PIN_KEY4
#define PIN_KEY4      -1      // 板载只有 3 个用户按键；-1 表示未连接
#endif

// 诊断开关：设为 1 时每秒上报 D0~D10 电平与按键命中记录
#ifndef DEBUG_PIN_SCAN
#define DEBUG_PIN_SCAN 0
#endif
