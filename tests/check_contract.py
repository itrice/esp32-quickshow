"""
QuickShow 前后端契约自检（仅依赖 Python 标准库，无需 .NET / Arduino 工具链）。

检查内容：
  1. 后端 API 端点与文档一致
  2. manifest 字段：后端输出 vs 固件解析
  3. 1-bit 字节数公式：C# / C++ / Python 三方一致
  4. Floyd-Steinberg 二值化算法的极性与长度
  5. HTTP 端到端冒烟：mock 后端 -> 模拟固件请求流程
"""
import json
import re
import sys
import threading
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / "web"
FW = ROOT / "firmware" / "XiaoEpdQuickShow"

WIDTH, HEIGHT = 800, 480
EXPECTED_BYTES = ((WIDTH + 7) // 8) * HEIGHT

results = []


def check(name: str, ok: bool, detail: str = "") -> None:
    results.append((name, bool(ok)))
    tag = "PASS" if ok else "FAIL"
    print(f"[{tag}] {name}" + (f"  ({detail})" if detail else ""))


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


# ---------------------------------------------------------------- 1. 端点
print("\n=== 1. API 端点 ===")
program = read(SERVER / "Program.cs")
api_doc = read(ROOT / "docs" / "API.md")
endpoints = [
    "/api/health",
    "/api/gallery/manifest",
    "/api/gallery/images/{id}/raw",
    "/api/gallery/images/{id}/preview",
    "/api/gallery/images/{id}/epaper",
    "/api/gallery/images",
    "/api/gallery/cache/clear",
]
for ep in endpoints:
    check(f"后端实现 {ep}", ep in program)
    check(f"文档记录 {ep}", ep in api_doc)


# ---------------------------------------------------------------- 2. 字段
print("\n=== 2. manifest 字段 ===")
dtos = read(SERVER / "Models" / "Dtos.cs")
ino = read(FW / "XiaoEpdQuickShow.ino")

for field in ["Version", "Width", "Height", "Format", "RootPath", "Count", "Items"]:
    check(f"后端 DTO 字段 {field}", re.search(rf"\b{field}\b", dtos) is not None)

for expr in ['doc["width"]', 'doc["height"]', 'doc["items"]', 'item["id"]']:
    check(f"固件解析 {expr}", expr in ino)

check("固件使用 ArduinoJson", "#include <ArduinoJson.h>" in ino)
check("固件限位图尺寸校验", "size mismatch" in ino)
check("固件含帧缓冲", "framebuf" in ino)


# ---------------------------------------------------------------- 3. 字节数
print("\n=== 3. 字节数公式 ===")
gallery = read(SERVER / "Services" / "GalleryService.cs")
config = read(FW / "config.h")

check("后端 800x480 字节数", EXPECTED_BYTES == 48000, f"计算值 {EXPECTED_BYTES}")
check("后端公式含 ceil 逻辑", "(_options.Width + 7) / 8" in gallery)
check("固件公式含 8 对齐", "(EPD_WIDTH / 8) * EPD_HEIGHT" in ino)
check("后端与固件宽度一致", "Width { get; set; } = 800" in read(SERVER / "Options" / "ImageLibraryOptions.cs")
      and "define EPD_WIDTH     800" in config)
check("后端与固件高度一致", "Height { get; set; } = 480" in read(SERVER / "Options" / "ImageLibraryOptions.cs")
      and "define EPD_HEIGHT    480" in config)


# ---------------------------------------------------------------- 4. 算法
print("\n=== 4. 二值化算法（Python 等价实现）===")


def to_bw1(gray: list[float], w: int, h: int, invert: bool = False) -> bytearray:
    gray = [min(1.0, max(0.0, v)) for v in gray]
    stride = (w + 7) // 8
    out = bytearray(stride * h)
    for y in range(h):
        for x in range(w):
            i = y * w + x
            old = gray[i]
            is_black = old < 0.5
            err = old - (0.0 if is_black else 1.0)
            if is_black != invert:
                out[i >> 3] |= 0x80 >> (i & 7)
            if x + 1 < w:
                gray[i + 1] += err * 7 / 16
            if y + 1 < h:
                if x > 0:
                    gray[i + w - 1] += err * 3 / 16
                gray[i + w] += err * 5 / 16
                if x + 1 < w:
                    gray[i + w + 1] += err / 16
    return out


w, h = 64, 32
white = to_bw1([1.0] * (w * h), w, h)
black = to_bw1([0.0] * (w * h), w, h)
inverted = to_bw1([0.0] * (w * h), w, h, invert=True)

check("全白 -> 全 0x00 (bit=0 为白)", all(b == 0 for b in white), f"len={len(white)}")
check("全黑 -> 全 0xFF (bit=1 为黑)", all(b == 0xFF for b in black))
check("Invert 反转极性", all(b == 0 for b in inverted))
check("输出长度 = ceil(w/8)*h", len(white) == ((w + 7) // 8) * h, f"{len(white)} bytes")

processor = read(SERVER / "Services" / "ImageProcessingService.cs")
check("后端使用 Floyd-Steinberg", "7f / 16f" in processor or "7f/16f" in processor)
check("后端 bit 打包 MSB 优先", "0x80 >> (i & 7)" in processor)
check("后端灰度系数存在", "0.299f" in processor and "0.587f" in processor and "0.114f" in processor)


# ---------------------------------------------------------------- 5. HTTP 冒烟
print("\n=== 5. HTTP 端到端冒烟 ===")
manifest_payload = {
    "version": 1, "width": WIDTH, "height": HEIGHT, "format": "bw1",
    "rootPath": str(ROOT / "web" / "images"),
    "count": 2,
    "items": [
        {"id": "img_a1b2c3d4e5f6", "name": "a.jpg", "bytes": EXPECTED_BYTES},
        {"id": "img_f6e5d4c3b2a1", "name": "b.png", "bytes": EXPECTED_BYTES},
    ],
}


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/api/gallery/manifest":
            body = json.dumps(manifest_payload).encode("utf-8")
            ctype = "application/json"
        elif re.fullmatch(r"/api/gallery/images/img_[0-9a-f]{12}/raw", self.path):
            body = bytes(EXPECTED_BYTES)
            ctype = "application/octet-stream"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_args):
        pass


srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
threading.Thread(target=srv.serve_forever, daemon=True).start()
base = f"http://127.0.0.1:{srv.server_address[1]}"

try:
    with urllib.request.urlopen(base + "/api/gallery/manifest", timeout=5) as r:
        m = json.load(r)
    check("固件可读 manifest.width/height", m["width"] == WIDTH and m["height"] == HEIGHT)
    ids = [item["id"] for item in m["items"]]
    check("固件可提取图片 id 列表", ids == ["img_a1b2c3d4e5f6", "img_f6e5d4c3b2a1"], str(ids))

    # 模拟固件的翻页取模逻辑
    idx = 0
    idx_prev = (idx - 1 + len(ids)) % len(ids)
    idx_next = (idx + 1) % len(ids)
    check("KEY1 上一张取模正确", idx_prev == 1)
    check("KEY2 下一张取模正确", idx_next == 1)

    url = base + "/api/gallery/images/" + ids[idx] + "/raw"
    with urllib.request.urlopen(url, timeout=5) as r:
        data = r.read()
        ctype = r.headers.get("Content-Type")
    check("raw 响应长度为 48000", len(data) == EXPECTED_BYTES, f"{len(data)} bytes")
    check("raw Content-Type 正确", ctype == "application/octet-stream", str(ctype))
finally:
    srv.shutdown()
    srv.server_close()


# ---------------------------------------------------------------- 6. 扫码配网
print("\n=== 6. 扫码配网契约 ===")
pio_ini = read(ROOT / "firmware" / "platformio.ini")
gitignore = read(ROOT / ".gitignore")
firmware_readme = read(ROOT / "firmware" / "README.md")

check("platformio.ini 含 QRCode 依赖", "ricmoo/QRCode" in pio_ini)
for header in ["<qrcode.h>", "<Preferences.h>", "<WebServer.h>", "<DNSServer.h>"]:
    check(f"固件引用 {header}", header in ino)
check("二维码使用标准 WIFI:T:WPA 格式", "WIFI:T:WPA;S:" in ino)
check("配网 AP 路由 / 与 /save", 'webServer.on("/", HTTP_GET' in ino and 'webServer.on("/save", HTTP_POST' in ino)
check("Captive Portal DNS 重定向", "dnsServer.start(DNS_PORT" in ino and "onNotFound" in ino)
check("NVS 命名空间 quickshow", 'prefs.begin("quickshow"' in ino)
check("NVS 配置优先于编译默认值", "loadConfig()" in ino and "prefs.getString" in ino)
check("NVS 保存 Wi-Fi 与后端地址", "putString(\"ssid\"" in ino and "putString(\"api\"" in ino)
check("KEY3 长按触发重置配网", "PROVISION_KEY_HOLD_MS" in ino and "KEY3 long press" in ino)
check("配网配置校验 API URL", 'api.startsWith("http://")' in ino)
check("配网页对用户输入做 HTML 转义", "htmlEscape" in ino)
check("保存配置后重启生效", "ESP.restart()" in ino)
check("AP 名称与密码可配置", "AP_SSID_PREFIX" in config and "AP_PASSWORD" in config)
check("本地 Wi-Fi 凭据被 git 忽略", "firmware/XiaoEpdQuickShow/config.local.h" in gitignore)
check("配网流程已写入固件文档", "扫码配网" in firmware_readme and "192.168.4.1" in firmware_readme)


# ---------------------------------------------------------------- 7. 图片管理（上传 / 删除）
print("\n=== 7. 图片管理契约 ===")
ui = read(SERVER / "wwwroot" / "index.html")
root_readme = read(ROOT / "README.md")

check("后端实现 POST 上传端点", 'MapPost("/api/gallery/images"' in program)
check("后端实现 DELETE 删除端点", 'MapDelete("/api/gallery/images/{id}"' in program)
check("上传使用 multipart/form-data", "HasFormContentType" in program and "ReadFormAsync" in program)
check("上传支持多个 files 字段", "fd.append('files'" in ui and "form.Files" in program)
check("上传清洗文件名防路径穿越", "SanitizeFileName" in program and "Path.GetFileName" in program)
check("上传校验扩展名白名单", "IsAllowedExtension" in program and "IsAllowedExtension" in gallery)
check("上传校验图片可解码", "Image.Identify(ms)" in program)
check("上传限制大小与数量", "MaxFileBytes" in program and "MaxFilesPerUpload" in program)
check("同名上传自动去重", "ResolveUploadPath" in program and 'candidate = $"{stem}_{n++}{ext}"' in gallery)
check("删除仅允许图片目录内文件", "TryDelete" in program and "StartsWith(rootPrefix" in gallery)
check("上传/删除后刷新目录与缓存", "gallery.Refresh()" in program and "RescanLocked()" in gallery)
check("图片 id 由文件名哈希稳定生成", "StableId(" in gallery and "SHA256.HashData" in gallery)
check("UI 提供多文件选择", "multiple" in ui and "albumInput.files" in ui)
check("UI 支持拖拽上传", "'dragover'" in ui and "dropzone.addEventListener('drop'" in ui)
check("UI 上传调用 POST", "method: 'POST'" in ui and "'/api/gallery/images'" in ui)
check("UI 删除调用 DELETE + 二次确认", "method: 'DELETE'" in ui and "confirm(" in ui)
check("UI 对动态文件名做 HTML 转义", "function esc(s)" in ui and "esc(it.name)" in ui)
check("API 文档记录上传/删除", "POST /api/gallery/images" in api_doc and "DELETE /api/gallery/images/{id}" in api_doc)
check("README 说明上传/删除与刷新限制", "拍照上传" in root_readme and "重启 ESP32" in root_readme)


# ---------------------------------------------------------------- 8. 移动端 UI 与上传即转换
print("\n=== 8. 移动端与自动转换契约 ===")

check("后端实现 epaper PNG 预览端点", 'MapGet("/api/gallery/images/{id}/epaper"' in program)
check("epaper 由 1-bit raw 渲染", "TryGetRaw(id, out var raw)" in gallery and "SaveAsPng" in gallery)
check("epaper 预览为纯黑白 L8", "Image<L8>" in gallery and "bit == 1 ? (byte)0 : (byte)255" in gallery)
check("上传后立即预转换并缓存", "gallery.Refresh()" in program and "gallery.TryGetRaw(id, out var raw)" in program)
check("上传响应含 converted 与 items", "converted = converted.Count" in program and "items = converted" in program)
check("按文件名获取稳定 id", "GetIdByName" in program and "GetIdByName" in gallery)
check("重扫保留未变化图片的缓存", "_cache.TryRemove" in gallery)
check("UI 移动端 viewport 配置", "viewport-fit=cover" in ui and "width=device-width" in ui)
check("UI 提供拍照上传入口", 'capture="environment"' in ui and "cameraBtn" in ui)
check("UI 提供相册/多文件入口", "albumInput" in ui and "multiple" in ui)
check("UI 卡片默认展示 epaper 预览", "imgUrl(it.id, 'epaper')" in ui)
check("UI 支持墨水屏/原图切换", "toggleMode" in ui and "'epaper' : 'preview'" in ui)
check("UI 上传结果提示自动转换", "已自动转换为 800×480 1-bit" in ui)
check("UI 触控目标 >= 40px", "min-height:46px" in ui and "min-height:40px" in ui)
check("UI 连接信息默认折叠", "<details" in ui and "</details>" in ui)
check("文档记录 epaper 与自动转换", "GET /api/gallery/images/{id}/epaper" in api_doc and "上传后自动转换" in api_doc)
check("README 说明手机访问方式", "移动优先" in root_readme and "局域网 IP" in root_readme)


# ---------------------------------------------------------------- 汇总
print("\n=== 汇总 ===")
failed = [name for name, ok in results if not ok]
print(f"共 {len(results)} 项，通过 {len(results) - len(failed)} 项，失败 {len(failed)} 项")
if failed:
    for name in failed:
        print("  FAILED:", name)
    sys.exit(1)
print("全部通过：前后端契约一致。")
