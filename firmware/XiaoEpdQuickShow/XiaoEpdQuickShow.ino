/*
 * QuickShow - Seeed XIAO ESP32S3 + 7.5" ePaper (800x480)
 *
 * 启动：读 NVS 配置 -> 连 Wi-Fi -> 主动同步后端图片到 Flash(LittleFS) 缓存 -> 显示第 1 张；
 *       后端/网络不可达时回退显示 Flash 中已缓存的图片（断网也能翻页）。
 * 配网：首次无配置、无缓存且连不上 Wi-Fi，或长按 KEY3 3 秒清 NVS -> AP 热点 + 二维码 -> 手机配网
 * EE04 按键：KEY1(D1/GPIO2): 上一张   KEY2(D2/GPIO3): 下一张   KEY3(D4/GPIO5) 长按 3 秒: 清 NVS 重新配网
 *
 * 后端返回 1-bit 原始位图（48000 字节），固件无需解码，直接存 Flash / 送屏幕。
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <GxEPD2_BW.h>
#include <qrcode.h>
#include <vector>

#include "config.h"

// ---------------------------------------------------------------- 显示
// GxEPD2 1.6.x：先构造 driver，再交给 GxEPD2_BW
EPD_DRIVER_CLASS epd(EPD_PIN_CS, EPD_PIN_DC, EPD_PIN_RST, EPD_PIN_BUSY);
typedef GxEPD2_BW<EPD_DRIVER_CLASS, EPD_DRIVER_CLASS::HEIGHT> DisplayType;
DisplayType display(epd);

static constexpr size_t FB_BYTES = (EPD_WIDTH / 8) * EPD_HEIGHT;  // 800x480 -> 48000
static uint8_t framebuf[FB_BYTES];

// ---------------------------------------------------------------- Flash 图片缓存
static const char* CACHE_DIR = "/img";
static const char* LOCAL_MANIFEST_PATH = "/img/manifest.txt";

// ---------------------------------------------------------------- 持久化配置
static String wifiSsid;
static String wifiPass;
static String apiBaseUrl;
static String apSsid;
static bool provisioning = false;
static unsigned long restartAt = 0;

static const byte DNS_PORT = 53;
static DNSServer dnsServer;
static WebServer webServer(80);

// ---------------------------------------------------------------- 状态
static std::vector<String> imageIds;
static int currentIndex = 0;
static bool needRender = false;

static const int keyPins[4] = { PIN_KEY1, PIN_KEY2, PIN_KEY3, PIN_KEY4 };
static int lastKeyState[4] = { HIGH, HIGH, HIGH, HIGH };
static unsigned long lastKeyTime[4] = { 0, 0, 0, 0 };
static unsigned long keyDownAt[4] = { 0, 0, 0, 0 };
static bool keyLongFired[4] = { false, false, false, false };
static unsigned long lastWifiCheck = 0;

// 引脚诊断：扫描 D0~D10 电平变化，不改 pinMode，避免干扰屏幕 SPI
#if DEBUG_PIN_SCAN
static const uint8_t dbgPins[11] = { D0, D1, D2, D3, D4, D5, D6, D7, D8, D9, D10 };
static const char* dbgNames[11] = { "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "D8", "D9", "D10" };
static int dbgLast[11] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
static unsigned long dbgHits[11] = { 0 };
static unsigned long dbgReportAt = 0;

void debugPinScan()
{
    for (int i = 0; i < 11; i++) {
        int s = digitalRead(dbgPins[i]);
        if (s == LOW && dbgLast[i] != LOW) dbgHits[i]++;
        if (s != dbgLast[i]) {
            Serial.printf("[PIN] %s(GPIO%d) -> %s\n",
                          dbgNames[i], (int)dbgPins[i], s == LOW ? "LOW" : "HIGH");
            dbgLast[i] = s;
        }
    }
    if (millis() - dbgReportAt > 1000) {
        dbgReportAt = millis();
        for (int i = 0; i < 11; i++) {
            if (dbgHits[i] > 0) {
                Serial.printf("[HIT] %s(GPIO%d) pressed %lu time(s)\n",
                              dbgNames[i], (int)dbgPins[i], dbgHits[i]);
                dbgHits[i] = 0;
            }
        }
    }
}
#endif

// ---------------------------------------------------------------- 声明
void loadConfig();
void saveConfig(const String& ssid, const String& pass, const String& api);
void clearConfig();
bool connectWiFi();
void ensureWiFi();
bool fetchManifest(std::vector<String>& outIds);
bool fetchRaw(const String& id);
bool syncFromServer();
bool isValidImageId(const String& id);
String cachedRawPath(const String& id);
bool loadCachedRaw(const String& id);
bool saveCachedRaw(const String& id);
void removeCachedRaw(const String& id);
void freeCacheSpace(size_t need, const String& keepPath);
void loadLocalManifest();
void saveLocalManifest();
void renderCurrent();
void startProvisioning();
void renderProvisionPage();
String buildSetupPage();
String htmlEscape(const String& s);
void handleSave();
void handleKeys();
void onKey(int key);

// ---------------------------------------------------------------- setup
void setup()
{
    Serial.begin(115200);
    delay(200);
    Serial.println("\n[QuickShow] boot");

    for (int i = 0; i < 4; i++) {
        if (keyPins[i] >= 0) pinMode(keyPins[i], INPUT_PULLUP);
    }

#if defined(EPD_PIN_POWER) && EPD_PIN_POWER >= 0
    pinMode(EPD_PIN_POWER, OUTPUT);
    digitalWrite(EPD_PIN_POWER, HIGH);   // EE04/EE05 PWR_EN 屏幕电源使能（高有效）
#endif
    display.init(115200);
    display.setRotation(0);
    display.firstPage();
    do { display.fillScreen(GxEPD_WHITE); } while (display.nextPage());

    if (!LittleFS.begin(true)) {
        Serial.println("[QuickShow] LittleFS mount FAILED; cache disabled");
    } else {
        LittleFS.mkdir(CACHE_DIR);
        loadLocalManifest();
    }

    loadConfig();
    if (wifiSsid.isEmpty() || wifiSsid == "YOUR_WIFI_SSID") {
        Serial.println("[QuickShow] no WiFi config -> provisioning");
        startProvisioning();
        return;
    }
    if (!connectWiFi()) {
        if (!imageIds.empty()) {
            Serial.println("[QuickShow] WiFi FAILED -> using cached images (hold KEY3 3s to provision)");
            needRender = true;
        } else {
            startProvisioning();
        }
        return;
    }
    syncFromServer();   // 成功则刷新 Flash 缓存，失败则保留缓存
    needRender = true;
}

// ---------------------------------------------------------------- loop
void loop()
{
    if (restartAt && millis() >= restartAt) ESP.restart();

    handleKeys();
#if DEBUG_PIN_SCAN
    debugPinScan();
#endif

    if (provisioning) {
        dnsServer.processNextRequest();
        webServer.handleClient();
        delay(5);
        return;
    }

    ensureWiFi();
    if (needRender) {
        needRender = false;
        renderCurrent();
    }
    delay(20);
}

// ---------------------------------------------------------------- NVS 配置
void loadConfig()
{
    Preferences prefs;
    prefs.begin("quickshow", true);
    wifiSsid   = prefs.getString("ssid", "");
    wifiPass   = prefs.getString("pass", "");
    apiBaseUrl = prefs.getString("api", "");
    prefs.end();

    // NVS 没配过则回退到编译期默认值（config.h / config.local.h）
    if (wifiSsid.isEmpty())   wifiSsid   = WIFI_SSID;
    if (wifiPass.isEmpty())   wifiPass   = WIFI_PASSWORD;
    if (apiBaseUrl.isEmpty()) apiBaseUrl = API_BASE_URL;
    Serial.printf("[QuickShow] config source: %s, API=%s\n",
                  wifiSsid == WIFI_SSID ? "compiled" : "NVS", apiBaseUrl.c_str());
}

void saveConfig(const String& ssid, const String& pass, const String& api)
{
    Preferences prefs;
    prefs.begin("quickshow", false);
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    prefs.putString("api", api);
    prefs.end();
}

void clearConfig()
{
    Preferences prefs;
    prefs.begin("quickshow", false);
    prefs.clear();
    prefs.end();
}

// ---------------------------------------------------------------- Wi-Fi
bool connectWiFi()
{
    WiFi.mode(WIFI_STA);
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    Serial.printf("[QuickShow] connecting WiFi: %s\n", wifiSsid.c_str());
    int tries = 0;
    while (WiFi.status() != WL_CONNECTED && tries++ < 24) {
        delay(500);
        Serial.print('.');
    }
    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("\n[QuickShow] IP: %s\n", WiFi.localIP().toString().c_str());
        return true;
    }
    Serial.println("\n[QuickShow] WiFi FAILED");
    return false;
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

// ---------------------------------------------------------------- 配网
void startProvisioning()
{
    provisioning = true;
    uint8_t mac[6];
    WiFi.macAddress(mac);
    apSsid = String(AP_SSID_PREFIX) + "-" +
             String(mac[4], HEX) + String(mac[5], HEX);
    apSsid.toUpperCase();

    WiFi.mode(WIFI_AP);
    WiFi.softAP(apSsid.c_str(), AP_PASSWORD);
    IPAddress apIp = WiFi.softAPIP();
    Serial.printf("[QuickShow] AP: %s / %s, http://%s\n",
                  apSsid.c_str(), AP_PASSWORD, apIp.toString().c_str());

    dnsServer.start(DNS_PORT, "*", apIp);
    webServer.on("/", HTTP_GET, []() {
        webServer.send(200, "text/html; charset=utf-8", buildSetupPage());
    });
    webServer.on("/save", HTTP_POST, handleSave);
    webServer.onNotFound([]() {
        webServer.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
        webServer.send(302, "text/plain", "");
    });
    webServer.begin();

    renderProvisionPage();
}

void renderProvisionPage()
{
    // WIFI QR 格式：手机相机扫码可直接加入设备 AP
    String qrText = "WIFI:T:WPA;S:" + apSsid + ";P:" + String(AP_PASSWORD) + ";;";
    QRCode qr;
    std::vector<uint8_t> qrBuf(qrcode_getBufferSize(5));  // version 5 = 37x37
    int8_t rc = qrcode_initText(&qr, qrBuf.data(), 5, ECC_MEDIUM, qrText.c_str());
    Serial.printf("[QuickShow] QR init=%d len=%d: %s\n", rc, qrText.length(), qrText.c_str());

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        display.setCursor(40, 30);
        display.print("QuickShow WiFi Setup");
        display.setCursor(40, 55);
        display.print("Scan QR to join AP, then open http://192.168.4.1");

        if (rc == 0) {
            const int mod = 10;   // 37 * 10 = 370 px
            const int ox = 40, oy = 90;
            for (uint8_t y = 0; y < qr.size; y++) {
                for (uint8_t x = 0; x < qr.size; x++) {
                    if (qrcode_getModule(&qr, x, y)) {
                        display.fillRect(ox + x * mod, oy + y * mod, mod, mod, GxEPD_BLACK);
                    }
                }
            }
        } else {
            display.setCursor(40, 120);
            display.print("QR generation failed - join AP manually");
        }

        const int tx = 440;
        display.setCursor(tx, 100); display.print("AP SSID : " + apSsid);
        display.setCursor(tx, 125); display.print("AP PASS : " + String(AP_PASSWORD));
        display.setCursor(tx, 165); display.print("1. Scan QR with phone camera");
        display.setCursor(tx, 185); display.print("   to join this AP");
        display.setCursor(tx, 215); display.print("2. Open http://192.168.4.1");
        display.setCursor(tx, 235); display.print("   (portal opens automatically)");
        display.setCursor(tx, 265); display.print("3. Enter home WiFi & API URL");
        display.setCursor(tx, 285); display.print("4. Device saves and reboots");
        display.setCursor(tx, 335); display.print("Hold KEY3 3s to reset anytime");
    } while (display.nextPage());
}

String htmlEscape(const String& s)
{
    String out;
    out.reserve(s.length() + 16);
    for (int i = 0; i < s.length(); i++) {
        char c = s[i];
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

String buildSetupPage()
{
    String nets;
    int n = WiFi.scanNetworks(false, true);  // 异步=false, 仅显示= true
    for (int i = 0; i < n && i < 30; i++) {
        nets += "<option value=\"" + htmlEscape(WiFi.SSID(i)) + "\"></option>";
    }
    WiFi.scanDelete();

    String page = F(
        "<!doctype html><html lang='zh'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>QuickShow Setup</title>"
        "<style>body{font-family:system-ui,sans-serif;max-width:420px;margin:32px auto;padding:0 16px;color:#222}"
        "h1{font-size:20px}label{display:block;margin:14px 0 4px;font-weight:600}"
        "input{width:100%;box-sizing:border-box;padding:10px;font-size:16px;border:1px solid #bbb;border-radius:6px}"
        "button{margin-top:20px;width:100%;padding:12px;font-size:16px;border:0;border-radius:6px;background:#222;color:#fff}"
        "p{font-size:13px;color:#666}</style></head><body>"
        "<h1>QuickShow 配网</h1><p>填写 2.4GHz Wi-Fi 与 mini web site 地址，保存后设备自动重启。</p>"
        "<form action='/save' method='POST'>"
        "<label for='ssid'>Wi-Fi 名称（2.4GHz）</label>"
        "<input id='ssid' name='ssid' list='nets' required autocomplete='off'>"
        "<datalist id='nets'>");
    page += nets;
    page += F(
        "</datalist><label for='pass'>Wi-Fi 密码</label>"
        "<input id='pass' name='pass' type='password' autocomplete='off'>"
        "<label for='api'>后端地址</label>"
        "<input id='api' name='api' value='");
    page += htmlEscape(apiBaseUrl);
    page += F("' required placeholder='http://192.168.1.5:5080'>"
              "<button type='submit'>保存并重启</button></form></body></html>");
    return page;
}

void handleSave()
{
    String ssid = webServer.arg("ssid");
    String pass = webServer.arg("pass");
    String api  = webServer.arg("api");
    ssid.trim();
    api.trim();
    while (api.endsWith("/")) api.remove(api.length() - 1);

    if (ssid.isEmpty() || (!api.startsWith("http://") && !api.startsWith("https://"))) {
        webServer.send(400, "text/plain; charset=utf-8", "invalid SSID or API URL");
        return;
    }

    saveConfig(ssid, pass, api);
    Serial.printf("[QuickShow] saved config: ssid=%s api=%s\n", ssid.c_str(), api.c_str());
    webServer.send(200, "text/html; charset=utf-8",
                   F("<!doctype html><html lang='zh'><head><meta charset='utf-8'>"
                     "<title>Saved</title></head><body style='font-family:system-ui;padding:32px'>"
                     "<h2>配置已保存，设备即将重启并连接 Wi-Fi…</h2></body></html>"));
    restartAt = millis() + 1500;
}

// ---------------------------------------------------------------- manifest
bool fetchManifest(std::vector<String>& outIds)
{
    if (WiFi.status() != WL_CONNECTED) return false;

    HTTPClient http;
    http.setTimeout(10000);
    String url = apiBaseUrl + "/api/gallery/manifest";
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

    outIds.clear();
    JsonArray items = doc["items"].as<JsonArray>();
    for (JsonObject item : items) {
        String id = item["id"].as<String>();
        if (isValidImageId(id)) outIds.push_back(id);
    }

    Serial.printf("[QuickShow] manifest OK: %d image(s)\n", (int)outIds.size());
    return true;
}

// ---------------------------------------------------------------- raw bytes
bool fetchRaw(const String& id)
{
    if (WiFi.status() != WL_CONNECTED) return false;

    HTTPClient http;
    http.setTimeout(15000);
    String url = apiBaseUrl + "/api/gallery/images/" + id + "/raw";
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

// ---------------------------------------------------------------- Flash 缓存
bool isValidImageId(const String& id)
{
    if (id.length() == 0 || id.length() > 64) return false;
    for (int i = 0; i < id.length(); i++) {
        char c = id[i];
        if (!isalnum((unsigned char)c) && c != '_' && c != '-') return false;
    }
    return true;
}

String cachedRawPath(const String& id)
{
    return String(CACHE_DIR) + "/" + id + ".raw";
}

static size_t cacheFileSize(const String& path)
{
    if (!LittleFS.exists(path)) return 0;
    File f = LittleFS.open(path, "r");
    if (!f) return 0;
    size_t n = f.size();
    f.close();
    return n;
}

// 空间不足时淘汰最旧的缓存文件（按文件名字典序），保留 keepPath
void freeCacheSpace(size_t need, const String& keepPath)
{
    size_t freeBytes = LittleFS.totalBytes() - LittleFS.usedBytes();
    if (freeBytes >= need) return;

    std::vector<String> victims;
    File root = LittleFS.open(CACHE_DIR);
    if (!root) return;
    File f = root.openNextFile();
    while (f) {
        String path = String(f.name());
        if (path.length() == 0 || path[0] != '/') path = String(CACHE_DIR) + "/" + path;
        if (path.endsWith(".raw") && path != keepPath) victims.push_back(path);
        f = root.openNextFile();
    }
    root.close();

    for (size_t i = 0; i < victims.size(); i++) {
        for (size_t j = i + 1; j < victims.size(); j++) {
            if (victims[j] < victims[i]) {
                String t = victims[i]; victims[i] = victims[j]; victims[j] = t;
            }
        }
    }
    for (const String& path : victims) {
        freeBytes = LittleFS.totalBytes() - LittleFS.usedBytes();
        if (freeBytes >= need) break;
        Serial.printf("[QuickShow] evict cache %s\n", path.c_str());
        LittleFS.remove(path);
    }
}

void removeCachedRaw(const String& id)
{
    if (isValidImageId(id)) LittleFS.remove(cachedRawPath(id));
}

bool loadCachedRaw(const String& id)
{
    if (!isValidImageId(id)) return false;
    File f = LittleFS.open(cachedRawPath(id), "r");
    if (!f) return false;
    if (f.size() != FB_BYTES) {
        f.close();
        return false;
    }
    size_t got = f.read(framebuf, FB_BYTES);
    f.close();
    return got == FB_BYTES;
}

// 先写 .tmp 再替换，避免断电留下半张损坏的图
bool saveCachedRaw(const String& id)
{
    if (!isValidImageId(id) || !LittleFS.exists(CACHE_DIR)) return false;
    String path = cachedRawPath(id);
    String tmp = path + ".tmp";
    LittleFS.remove(tmp);
    freeCacheSpace(FB_BYTES + 4096, path);

    File f = LittleFS.open(tmp, "w");
    if (!f) {
        Serial.printf("[QuickShow] cache open failed: %s\n", tmp.c_str());
        return false;
    }
    size_t written = f.write(framebuf, FB_BYTES);
    f.close();
    if (written != FB_BYTES) {
        LittleFS.remove(tmp);
        return false;
    }
    LittleFS.remove(path);
    if (!LittleFS.rename(tmp, path)) {
        LittleFS.remove(tmp);
        return false;
    }
    return true;
}

void loadLocalManifest()
{
    imageIds.clear();
    File f = LittleFS.open(LOCAL_MANIFEST_PATH, "r");
    if (!f) return;
    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        if (isValidImageId(line)) imageIds.push_back(line);
    }
    f.close();
    Serial.printf("[QuickShow] local cache manifest: %d image(s)\n", (int)imageIds.size());
}

void saveLocalManifest()
{
    File f = LittleFS.open(LOCAL_MANIFEST_PATH, "w");
    if (!f) {
        Serial.println("[QuickShow] save local manifest FAILED");
        return;
    }
    for (const String& id : imageIds) {
        f.println(id);
    }
    f.close();
}

// ---------------------------------------------------------------- 启动同步
bool syncFromServer()
{
    std::vector<String> serverIds;
    if (!fetchManifest(serverIds)) {
        Serial.printf("[QuickShow] sync FAILED -> using %d cached image(s)\n", (int)imageIds.size());
        return false;
    }

    int downloaded = 0, removed = 0, failed = 0;
    for (const String& id : serverIds) {
        if (cacheFileSize(cachedRawPath(id)) == FB_BYTES) continue;  // 已是最新缓存
        if (!fetchRaw(id)) {
            Serial.printf("[QuickShow] download failed: %s\n", id.c_str());
            failed++;
            continue;
        }
        if (saveCachedRaw(id)) downloaded++;
        else {
            Serial.printf("[QuickShow] cache save failed: %s\n", id.c_str());
            failed++;
        }
    }

    // 清理后端已删除的图片缓存
    std::vector<String> stale;
    File root = LittleFS.open(CACHE_DIR);
    if (root) {
        File f = root.openNextFile();
        while (f) {
            String path = String(f.name());
            if (path.length() == 0 || path[0] != '/') path = String(CACHE_DIR) + "/" + path;
            if (path.endsWith(".raw")) {
                String name = path.substring(path.lastIndexOf('/') + 1, path.length() - 4);
                bool onServer = false;
                for (const String& id : serverIds) {
                    if (id == name) { onServer = true; break; }
                }
                if (!onServer) stale.push_back(name);
            }
            f = root.openNextFile();
        }
        root.close();
    }
    for (const String& name : stale) {
        removeCachedRaw(name);
        removed++;
        Serial.printf("[QuickShow] cache removed: %s\n", name.c_str());
    }

    imageIds = serverIds;
    saveLocalManifest();
    if (currentIndex >= (int)imageIds.size()) currentIndex = 0;
    Serial.printf("[QuickShow] sync OK: %d image(s), downloaded %d, removed %d, failed %d\n",
                  (int)imageIds.size(), downloaded, removed, failed);
    return true;
}

// ---------------------------------------------------------------- render
void renderCurrent()
{
    if (imageIds.empty()) return;

    const String& id = imageIds[currentIndex];
    bool fromCache = loadCachedRaw(id);
    if (!fromCache) {
        if (WiFi.status() == WL_CONNECTED && fetchRaw(id)) {
            saveCachedRaw(id);
        } else {
            Serial.printf("[QuickShow] image unavailable (offline & not cached): %s\n", id.c_str());
            return;
        }
    }

    Serial.printf("[QuickShow] render %s (%d/%d) [%s]\n",
                  id.c_str(), currentIndex + 1, (int)imageIds.size(),
                  fromCache ? "cache" : "http");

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
        if (keyPins[i] < 0) continue;
        int state = digitalRead(keyPins[i]);
        if (state == LOW) {
            if (lastKeyState[i] == HIGH) {
                keyDownAt[i] = now;
                keyLongFired[i] = false;
                if (now - lastKeyTime[i] > 200) {
                    lastKeyTime[i] = now;
                    onKey(i);
                }
            } else if (i == 2 && !keyLongFired[i] &&
                       (now - keyDownAt[i] >= PROVISION_KEY_HOLD_MS)) {
                keyLongFired[i] = true;
                Serial.println("[QuickShow] KEY3 long press -> clear NVS & provision (cache kept)");
                clearConfig();
                restartAt = millis() + 300;
            }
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
            Serial.printf("[QuickShow] KEY1 -> prev (%d/%u)\n",
                          currentIndex + 1, (unsigned)imageIds.size());
        }
    } else if (key == 1) {  // KEY2 - 下一张
        if (!imageIds.empty()) {
            currentIndex = (currentIndex + 1) % imageIds.size();
            needRender = true;
            Serial.printf("[QuickShow] KEY2 -> next (%d/%u)\n",
                          currentIndex + 1, (unsigned)imageIds.size());
        }
    }
    // KEY3 长按用于重置配网，KEY4 预留
}
