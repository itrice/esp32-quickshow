# esp32-quickshow

Seeed XIAO ESP32S3 + 7.5 寸黑白电子墨水屏的照片轮播系统。仓库分两块独立模块：

- **`firmware/`** — ESP32 S3 Arduino 固件（扫码配网、NVS 持久化、HTTP 拉图并缓存到 Flash、离线回退、GxEPD2 显示、3 用户按键）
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
  wwwroot/index.html          移动优先管理页：拍照/相册上传、自动转换预览、删除
  images/                     图片目录（含 Todo 看板示例图）

docs/API.md                   API 契约
tests/check_contract.py       前后端契约自检（纯 Python）
tests/make_sample.py          生成测试图（纯 Python）
tests/make_todo_sample.py     生成 ePaper 优化的 Todo 看板图（Pillow）
```

## 快速开始

### 1. 启动 mini web site

需要 .NET 8 SDK：

```bash
cd web
dotnet restore
dotnet run
```

打开 `http://localhost:5080` 看管理 UI（**移动优先，手机浏览器直接可用**）。手机可点「拍照上传」或「相册 / 文件」选图，服务**立即自动转换成 800×480 1-bit / 48000 B 的墨水屏格式**并缓存，页面直接显示与 ESP32 一致的黑白预览；点预览图可切换查看原图，也可删除、下载 PNG 或 raw。

> 手机访问请用电脑的局域网 IP：`http://<电脑IP>:5080`（如 `http://192.168.1.5:5080`），与电脑连同一局域网并放行 5080 入站端口。

### 2. 生成测试图（可选）

```bash
python tests/make_sample.py            # 3 张 800x480 BMP，无需 Pillow
python tests/make_todo_sample.py       # 4 张 Todo 看板 PNG，需 Pillow
```

仓库已附带示例图，可跳过此步。

### 3. 编译烧录固件

1. 在 `firmware/XiaoEpdQuickShow/config.local.h` 填写 2.4GHz Wi-Fi 凭据和后端电脑局域网 IP（模板与说明见 [firmware/README.md](firmware/README.md)）。
2. 编译烧录：
   ```bash
   cd firmware
   python -m platformio run -t upload --upload-port COM5
   ```
3. 串口 115200 确认出现 `manifest OK` 和 `render img_...`。

**换 Wi-Fi 无需重烧**：按住 KEY3 3 秒清 NVS 进入配网模式（或首次无配置时自动进入），手机扫墨水屏二维码加入 `QUICKSHOW-XXXX` 热点，打开 `http://192.168.4.1` 填入新的 2.4GHz Wi-Fi 与后端地址，保存后自动重启并写入 NVS。详见 [firmware/README.md](firmware/README.md#扫码配网ap--二维码--nvs)。

**图片更新**：每次上电或按 RESET 重启，固件会主动拉取后端 manifest 并把新增/变化的 48000 字节图片缓存到 Flash（LittleFS），删除已不存在的缓存；若后端不可达则自动回退显示已缓存图片。因此在手机上传/删除图片后，按一次 RESET 即可同步，翻页直接读本地缓存、断网也能看。

### 4. 自检

```bash
python tests/check_contract.py
```

验证 API 端点、字段、字节数公式、二值化极性和 HTTP 流程是否一致。

## 关键设计

- **web 端做重活**：上传即执行图片缩放 + 灰度 + Floyd-Steinberg 抖动 + 1-bit 打包，ESP32 拿到的是 48000 字节可直接送屏幕的数据（`bit=1` 为黑，MSB 在左）；`/epaper` 端点由同一份 raw 渲染成纯黑白 PNG，手机所见即屏幕所得。
- **图片组元数据与数据分离**：`manifest` 给稳定 id 列表，`raw` 按 id 取图；上传/删除后自动重扫目录并同步更新缓存。
  > 固件在每次上电 / RESET 重启时主动同步 manifest 并缓存图片到 Flash；同步失败时回退本地缓存。上传/删除后按一次 RESET 即可刷新。
- **缓存**：web 端转换结果按稳定 id 缓存在内存，上传/删除只失效变化项；也可在 UI 点「清缓存」。ESP32 端另有 LittleFS 持久缓存（约 30 张）。
- **可配置极性**：屏幕显示反色时改 `web/appsettings.json` 的 `Invert`，不用动固件。

完整接口说明见 [docs/API.md](docs/API.md)。

## 已知限制

- 仅支持 7.5" 800x480 黑白屏；三色屏需要另做红色通道处理。
- 每次翻页为 UC8179 全屏刷新（约 4.8 秒），图片数据从 Flash 本地读取；Flash 缓存上限约 30 张，超出自动淘汰旧图。
- KEY3（EE04：D4/GPIO5；EE05：D9/GPIO8）长按 3 秒清 NVS 重新配网；板载 RESET 接 EN，仅作硬件复位（按下即重启并触发同步，软件无法检测长按）。
