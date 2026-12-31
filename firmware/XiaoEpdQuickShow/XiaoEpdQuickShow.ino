/*
 * QuickShow - Seeed XIAO ESP32S3 + 7.5" ePaper (800x480)
 *
 * 上电：连 Wi-Fi -> 拉取 manifest -> 显示第 1 张
 * KEY1(D0): 上一张   KEY2(D1): 下一张   KEY3/KEY4: 预留
 *
 * 后端返回的是 1-bit 原始位图（48000 字节），固件无需解码，直接送屏幕。
 */

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <GxEPD2_BW.h>
#include <vector>

#include "config.h"

// ---------------------------------------------------------------- 显示
// GxEPD2 1.6.x：先构造 driver，再交给 GxEPD2_BW
EPD_DRIVER_CLASS epd(EPD_PIN_CS, EPD_PIN_DC, EPD_PIN_RST, EPD_PIN_BUSY);
typedef GxEPD2_BW<EPD_DRIVER_CLASS, EPD_DRIVER_CLASS::HEIGHT> DisplayType;
DisplayType display(epd);

static constexpr size_t FB_BYTES = (EPD_WIDTH / 8) * EPD_HEIGHT;  // 800x480 -> 48000
static uint8_t framebuf[FB_BYTES];

// ---------------------------------------------------------------- 状态
static std::vector<String> imageIds;
static int currentIndex = 0;
static bool needRender = false;

static const int keyPins[4] = { PIN_KEY1, PIN_KEY2, PIN_KEY3, PIN_KEY4 };
static int lastKeyState[4] = { HIGH, HIGH, HIGH, HIGH };
static unsigned long lastKeyTime[4] = { 0, 0, 0, 0 };
static unsigned long lastWifiCheck = 0;

// ---------------------------------------------------------------- 声明
void connectWiFi();
void ensureWiFi();
bool fetchManifest();
bool fetchRaw(const String& id);
void renderCurrent();
void handleKeys();
void onKey(int key);

// ---------------------------------------------------------------- setup
void setup()
{
    Serial.begin(115200);
    delay(200);
    Serial.println("\n[QuickShow] boot");

    for (int i = 0; i < 4; i++) pinMode(keyPins[i], INPUT_PULLUP);

    display.init(115200);
    display.setRotation(0);
    display.firstPage();
    do { display.fillScreen(GxEPD_WHITE); } while (display.nextPage());

    connectWiFi();
    if (fetchManifest()) {
        renderCurrent();
    } else {
        Serial.println("[QuickShow] manifest failed; check API_BASE_URL and server");
    }
}

// ---------------------------------------------------------------- loop
void loop()
{
    handleKeys();
    ensureWiFi();

    if (needRender) {
        needRender = false;
        renderCurrent();
    }
    delay(20);
}

// ---------------------------------------------------------------- Wi-Fi
void connectWiFi()
{
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Serial.print("[QuickShow] connecting WiFi");
    int tries = 0;
    while (WiFi.status() != WL_CONNECTED && tries++ < 60) {
        delay(500);
        Serial.print('.');
    }
    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("\n[QuickShow] IP: %s\n", WiFi.localIP().toString().c_str());
    } else {
        Serial.println("\n[QuickShow] WiFi FAILED - check WIFI_SSID / WIFI_PASSWORD");
    }
}

void ensureWiFi()
{
    unsigned long now = millis();
    if (now - lastWifiCheck < 10000) return;
    lastWifiCheck = now;
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[QuickShow] WiFi lost, reconnecting...");
        WiFi.reconnect();
    }
}

// ---------------------------------------------------------------- manifest
bool fetchManifest()
{
    if (WiFi.status() != WL_CONNECTED) return false;

    HTTPClient http;
    http.setTimeout(10000);
    String url = String(API_BASE_URL) + "/api/gallery/manifest";
    Serial.printf("[QuickShow] GET %s\n", url.c_str());
    if (!http.begin(url)) {
        Serial.println("[QuickShow] http.begin failed");
        return false;
    }

    int code = http.GET();
    if (code != 200) {
        Serial.printf("[QuickShow] manifest HTTP %d (%s)\n", code,
                      HTTPClient::errorToString(code).c_str());
        http.end();
        return false;
    }

    String payload = http.getString();
    http.end();
    Serial.printf("[QuickShow] manifest len=%d payload=%.120s\n",
                  payload.length(), payload.c_str());

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, payload);
    if (err) {
        Serial.printf("[QuickShow] manifest JSON error: %s\n", err.c_str());
        return false;
    }

    int w = doc["width"] | 0;
    int h = doc["height"] | 0;
    if (w != EPD_WIDTH || h != EPD_HEIGHT) {
        Serial.printf("[QuickShow] size mismatch: server %dx%d, firmware %dx%d\n",
                      w, h, EPD_WIDTH, EPD_HEIGHT);
        return false;
    }

    imageIds.clear();
    JsonArray items = doc["items"].as<JsonArray>();
    for (JsonObject item : items) {
        String id = item["id"].as<String>();
        if (id.length() > 0) imageIds.push_back(id);
    }

    if (currentIndex >= (int)imageIds.size()) currentIndex = 0;
    Serial.printf("[QuickShow] manifest OK: %d image(s)\n", imageIds.size());
    return true;
}

// ---------------------------------------------------------------- raw bytes
bool fetchRaw(const String& id)
{
    if (WiFi.status() != WL_CONNECTED) return false;

    HTTPClient http;
    http.setTimeout(15000);
    String url = String(API_BASE_URL) + "/api/gallery/images/" + id + "/raw";
    if (!http.begin(url)) return false;

    int code = http.GET();
    if (code != 200) {
        Serial.printf("[QuickShow] raw HTTP %d\n", code);
        http.end();
        return false;
    }

    int len = http.getSize();
    if (len > 0 && len != (int)FB_BYTES) {
        Serial.printf("[QuickShow] raw size %d, expect %d\n", len, (int)FB_BYTES);
        http.end();
        return false;
    }

    WiFiClient* stream = http.getStreamPtr();
    size_t got = 0;
    unsigned long deadline = millis() + 15000;

    while (got < FB_BYTES && millis() < deadline) {
        size_t avail = stream->available();
        if (avail > 0) {
            size_t want = avail < (FB_BYTES - got) ? avail : (FB_BYTES - got);
            int n = stream->readBytes(framebuf + got, want);
            if (n <= 0) break;
            got += (size_t)n;
        } else {
            if (!http.connected()) break;
            delay(1);
        }
    }
    http.end();

    if (got != FB_BYTES) {
        Serial.printf("[QuickShow] raw short read %d/%d\n", got, (int)FB_BYTES);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- render
void renderCurrent()
{
    if (imageIds.empty()) return;

    const String& id = imageIds[currentIndex];
    if (!fetchRaw(id)) {
        Serial.println("[QuickShow] fetch raw failed, keep previous image");
        return;
    }

    Serial.printf("[QuickShow] render %s (%d/%d)\n",
                  id.c_str(), currentIndex + 1, imageIds.size());

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        // bit=1 -> GxEPD_BLACK，与后端 bw1 格式一致
        display.drawBitmap(0, 0, framebuf, EPD_WIDTH, EPD_HEIGHT,
                           GxEPD_BLACK, GxEPD_WHITE);
    } while (display.nextPage());
}

// ---------------------------------------------------------------- keys
void handleKeys()
{
    unsigned long now = millis();
    for (int i = 0; i < 4; i++) {
        int state = digitalRead(keyPins[i]);
        // 下降沿触发，200ms 防抖，避免长按连续翻页
        if (state == LOW && lastKeyState[i] == HIGH && (now - lastKeyTime[i] > 200)) {
            lastKeyTime[i] = now;
            onKey(i);
        }
        lastKeyState[i] = state;
    }
}

void onKey(int key)
{
    if (key == 0) {  // KEY1 - 上一张
        if (!imageIds.empty()) {
            currentIndex = (currentIndex - 1 + (int)imageIds.size()) % imageIds.size();
            needRender = true;
        }
    } else if (key == 1) {  // KEY2 - 下一张
        if (!imageIds.empty()) {
            currentIndex = (currentIndex + 1) % imageIds.size();
            needRender = true;
        }
    } else if (key == 2) {
        // KEY3 预留：需要时在这里加功能（例如重新拉取 manifest）
    } else if (key == 3) {
        // KEY4 预留
    }
}
