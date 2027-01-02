# QuickShow API 契约

后端监听 `http://0.0.0.0:5080`（可在 `appsettings.json` 的 `Urls` 修改）。所有响应均为 UTF-8 JSON，除 `raw` 端点外。

## 1. 图片组元数据

```
GET /api/gallery/manifest
```

```json
{
  "version": 1,
  "width": 800,
  "height": 480,
  "format": "bw1",
  "rootPath": "<repo>/web/images",
  "count": 3,
  "items": [
    { "id": "img_a1b2c3d4e5f6", "name": "01.jpg", "bytes": 48000 },
    { "id": "img_f6e5d4c3b2a1", "name": "02.png", "bytes": 48000 }
  ]
}
```

- `id`：由文件名派生的稳定标识（`img_` + 12 位十六进制哈希，URL 安全），上传或删除其他图片不会导致已有图片 id 变化；`items` 仍按文件名排序。
- `bytes`：单张 1-bit 位图字节数，恒为 `ceil(width/8) * height`。800x480 → **48000 字节**。
- `format`：`bw1` = 1-bit 黑白，行优先，MSB 在最左，`bit=1` 表示黑点（与 GxEPD2 `drawBitmap` 一致）。

## 2. 1-bit 位图字节流

```
GET /api/gallery/images/{id}/raw
```

- `200`：`application/octet-stream`，长度固定 48000 字节，无额外头、无 Base64。
- `404`：`{"error":"image_not_found","id":"..."}`。

ESP32 直接把响应体读进 `uint8_t framebuffer[48000]` 并交给屏幕驱动，无需任何解码。

## 3. 原图预览（管理 UI 用）

```
GET /api/gallery/images/{id}/preview
```

返回原始图片文件，Content-Type 按扩展名推断。ESP32 不需要调用。

## 4. 墨水屏效果预览（手机管理 UI 用）

```
GET /api/gallery/images/{id}/epaper
```

返回 800x480 纯黑白 PNG，由 1-bit raw 位图直接渲染，与 ESP32 实际收到的画面逐像素一致（无抖动麻点、无灰阶）。上传成功后即可查看，用于手机确认转换效果。

## 5. 健康检查

```
GET /api/health
→ {"status":"ok","utc":"..."}
```

## 6. 上传图片（管理 UI 用）

```
POST /api/gallery/images
Content-Type: multipart/form-data
```
表单字段名为 `files`，可一次传多个文件。限制：单张 ≤ 20MB、一次 ≤ 20 个、扩展名须在 `ImageLibrary:Extensions` 白名单内，且必须通过 ImageSharp 可解码校验。文件名做路径穿越清洗，同名文件自动追加 `_1`、`_2` 后缀，不覆盖已有图片。

**上传后自动转换**：保存成功后立即重扫目录，对每张新图执行 800x480 1-bit 转换并写入内存缓存，响应中返回稳定 `id` 与转换结果，手机端无需等待即可加载 `/epaper` 预览和 `/raw` 字节流。

成功（含部分成功）：
```json
{
  "uploaded": 2, "converted": 2,
  "items": [
    { "id": "img_a1b2c3d4e5f6", "name": "photo.png", "bytes": 48000, "format": "bw1" }
  ],
  "names": ["photo.png", "photo_1.png"],
  "errors": []
}
```
全部失败返回 `400`，`errors` 中列出每项失败原因：`unsupported_type` / `too_large` / `invalid_image_or_io`。其他错误：`no_files`、`too_many_files`、`invalid_content_type`。

## 7. 删除图片（管理 UI 用）

```
DELETE /api/gallery/images/{id}
→ {"deleted":true,"name":"photo.png"}
```
仅允许删除图片目录内已登记的文件；id 不存在返回 `404 {"error":"image_not_found","id":"..."}`。删除后自动重扫目录并清空缓存。

## 8. 清除转换缓存

```
POST /api/gallery/cache/clear
→ {"cleared":true}
```

## 图片处理规则

1. 按 `ImageLibrary:Extensions` 扫描 `ImageLibrary:Directory` 顶层目录，文件名排序。
2. 等比缩放至 800x480：`FitMode=Contain` 留白（默认），`Cover` 居中裁剪填满。
3. 转灰度后做 Floyd-Steinberg 误差扩散二值化。
4. `Invert=true` 可反转黑白极性（若屏幕显示反色时开启）。
5. 处理结果按 id 缓存；目录内文件变化时自动失效重建。

## 9. 设备配网接口（仅 AP 模式）

连不上 Wi-Fi 或长按 KEY3 3 秒后，ESP32 开启 `QUICKSHOW-XXXX` 热点（AP IP `192.168.4.1`），提供以下接口：

| 方法 | 路径 | 说明 |
|---|---|---|
| `GET` | `/` | 配网页，列出附近 2.4GHz 网络供选择 |
| `POST` | `/save` | 表单字段 `ssid`、`pass`、`api`；校验后写入 NVS 并重启设备。非法参数返回 400 |
| 任意未匹配 | `302` → `/` | Captive Portal 重定向（配合 DNSServer 通配解析） |

二维码内容为 `WIFI:T:WPA;S:<AP名>;P:<AP密码>;;`，手机相机扫码可一键加入设备 AP。NVS 保存的配置优先于编译期 `config.h` / `config.local.h`。

## ESP32 调用流程

```
上电 → GET /api/health（可选）→ GET /api/gallery/manifest → 显示 items[0]
key1 → index = (index - 1 + count) % count → GET raw → 显示
key2 → index = (index + 1) % count       → GET raw → 显示
```
