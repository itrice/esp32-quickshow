# esp32-quickshow

Seeed XIAO ESP32S3 + 7.5 寸黑白电子墨水屏的照片轮播系统。仓库分两块独立模块：

- **`firmware/`** — ESP32 S3 Arduino 固件（扫码配网、NVS 持久化、HTTP 拉图、GxEPD2 显示、3 用户按键）
- **`web/`** — mini web site（.NET 8 Minimal API + 单页管理 UI + 图片二值化处理）

```
┌────────────────────┐   HTTP/LAN    ┌──────────────────────┐
│  mini web site     │ ────────────► │  XIAO ESP32S3        │
│  web/  .NET 8      │   manifest    │  GxEPD2 7.5" 800x480 │
│  UI + REST API     │ ◄──────────── │  KEY1 上一张         │
│  图片二值化处理     │    raw 48KB   │  KEY2 下一张         │
│  web/images/       │               │                      │
└────────────────────┘               └──────────────────────┘
```

## 目录结构

```
firmware/
  platformio.ini              PlatformIO 构建配置
  README.md                   接线表、驱动类选择、烧录与排错
  XiaoEpdQuickShow/
    XiaoEpdQuickShow.ino      主程序（含 AP 配网 / 二维码 / NVS）
    config.h                  可提交的默认配置（占位 Wi-Fi、AP 参数）
    config.local.h            本地私有配置（gitignore，放 Wi-Fi 密码）

web/
  QuickShowServer.csproj      .NET 8 项目
  appsettings.json            图片目录、800x480、二值化参数、监听地址
  Program.cs                  API 端点
  Models/ Options/ Services/  DTO、配置、GalleryService / ImageProcessingService
  wwwroot/index.html          管理页：上传 / 删除 / 预览 / API 速查
  images/                     放图片的目录（含 3 张示例 BMP）

docs/API.md                   API 契约
tests/check_contract.py       前后端契约自检（纯 Python）
tests/make_sample.py          生成测试图（纯 Python）
```

## 快速开始

### 1. 启动 mini web site

需要 .NET 8 SDK：

```bash
cd web
dotnet restore
dotnet run
```

打开 `http://localhost:5080` 看管理 UI。可以直接在页面**拖拽/多选上传图片**、**删除图片**、预览原图与 1-bit raw；也可以把图片放进 `web/images/` 后点「刷新列表」。

> 服务监听 `0.0.0.0:5080`（见 `appsettings.json` 的 `Urls`），确保电脑和 ESP32 在同一局域网并放行 5080 入站端口。

### 2. 生成测试图（可选）

```bash
python tests/make_sample.py
```

在 `web/images/` 生成 3 张 800x480 的 BMP 测试图，无需 Pillow。仓库已附带这 3 张示例图，可跳过此步。

### 3. 编译烧录固件

1. 在 `firmware/XiaoEpdQuickShow/config.local.h` 填写 2.4GHz Wi-Fi 凭据和后端电脑局域网 IP（模板与说明见 [firmware/README.md](firmware/README.md)）。
2. 编译烧录：
   ```bash
   cd firmware
   python -m platformio run -t upload --upload-port COM5
   ```
3. 串口 115200 确认出现 `manifest OK` 和 `render img_...`。

**换 Wi-Fi 无需重烧**：按住 KEY3 3 秒进入配网模式（或连不上 Wi-Fi 时自动进入），手机扫墨水屏二维码加入 `QUICKSHOW-XXXX` 热点，打开 `http://192.168.4.1` 填入新的 2.4GHz Wi-Fi 与后端地址，保存后自动重启并写入 NVS。详见 [firmware/README.md](firmware/README.md#扫码配网ap--二维码--nvs)。

### 4. 自检

```bash
python tests/check_contract.py
```

验证 API 端点、字段、字节数公式、二值化极性和 HTTP 流程是否一致。

## 关键设计

- **web 端做重活**：图片缩放 + 灰度 + Floyd-Steinberg 抖动 + 1-bit 打包，ESP32 拿到的是 48000 字节可直接送屏幕的数据（`bit=1` 为黑，MSB 在左）。
- **图片组元数据与数据分离**：`manifest` 给 id 列表，`raw` 按 id 取图；上传/删除后自动重扫目录并清缓存。
  > 固件只在启动时拉取一次 manifest，上传/删除后需重启 ESP32（或重新上电）才会看到新的图片组。
- **缓存**：处理结果按 id 缓存在内存，目录文件变化自动失效；也可在 UI 点「清除图片缓存」。
- **可配置极性**：屏幕显示反色时改 `web/appsettings.json` 的 `Invert`，不用动固件。

完整接口说明见 [docs/API.md](docs/API.md)。

## 已知限制

- 仅支持 7.5" 800x480 黑白屏；三色屏需要另做红色通道处理。
- 每页按键翻页都重新下载 + 全屏刷新，无本地缓存。
- KEY3（EE04：D4/GPIO5；EE05：D9/GPIO8）长按 3 秒用于重置配网；板载第 4 个按键为硬件 RESET。
