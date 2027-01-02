using System.Text;
using QuickShowServer.Models;
using QuickShowServer.Options;
using QuickShowServer.Services;
using SixLabors.ImageSharp;

var builder = WebApplication.CreateBuilder(args);

// 必须监听 0.0.0.0，否则 ESP32 访问不到
builder.WebHost.UseUrls(builder.Configuration["Urls"] ?? "http://0.0.0.0:5080");
builder.WebHost.ConfigureKestrel(o => o.Limits.MaxRequestBodySize = 100 * 1024 * 1024);

builder.Services.Configure<ImageLibraryOptions>(
    builder.Configuration.GetSection(ImageLibraryOptions.SectionName));
builder.Services.AddSingleton<ImageProcessingService>();
builder.Services.AddSingleton<GalleryService>();

var app = builder.Build();

app.UseDefaultFiles();
app.UseStaticFiles();

app.MapGet("/api/health", () => Results.Ok(new { status = "ok", utc = DateTimeOffset.UtcNow }));

app.MapGet("/api/gallery/manifest", (GalleryService gallery) =>
    Results.Ok(gallery.GetManifest()));

app.MapGet("/api/gallery/images/{id}/raw", (string id, GalleryService gallery) =>
{
    if (!gallery.TryGetRaw(id, out var bytes) || bytes is null)
        return Results.NotFound(new { error = "image_not_found", id });
    return Results.File(bytes, "application/octet-stream");
});

app.MapGet("/api/gallery/images/{id}/preview", (string id, GalleryService gallery) =>
{
    if (!gallery.TryGetPreview(id, out var path, out var contentType) || path is null || contentType is null)
        return Results.NotFound(new { error = "image_not_found", id });
    return Results.File(path, contentType);
});

// 1-bit 转换后的黑白 PNG 预览（与 ESP32 实际收到的位图逐像素一致）
app.MapGet("/api/gallery/images/{id}/epaper", (string id, GalleryService gallery) =>
{
    if (!gallery.TryGetEpaperPng(id, out var png) || png is null)
        return Results.NotFound(new { error = "image_not_found", id });
    return Results.File(png, "image/png");
});

// 上传图片：multipart/form-data，字段名 files，支持一次多个
app.MapPost("/api/gallery/images", async (HttpRequest request, GalleryService gallery, ILogger<Program> logger) =>
{
    if (!request.HasFormContentType)
        return Results.BadRequest(new { error = "invalid_content_type", message = "需要 multipart/form-data" });

    IFormCollection form;
    try
    {
        form = await request.ReadFormAsync();
    }
    catch (Exception ex)
    {
        return Results.BadRequest(new { error = "invalid_form", message = ex.Message });
    }

    var files = form.Files.Where(f => f.Length > 0).ToArray();
    if (files.Length == 0)
        return Results.BadRequest(new { error = "no_files", message = "请选择至少一个图片文件" });
    if (files.Length > GalleryService.MaxFilesPerUpload)
        return Results.BadRequest(new { error = "too_many_files", max = GalleryService.MaxFilesPerUpload });

    var names = new List<string>();
    var errors = new List<object>();

    foreach (var file in files)
    {
        var safeName = SanitizeFileName(file.FileName);
        if (string.IsNullOrEmpty(safeName) || !gallery.IsAllowedExtension(safeName))
        {
            errors.Add(new { file = file.FileName, reason = "unsupported_type" });
            continue;
        }
        if (file.Length > GalleryService.MaxFileBytes)
        {
            errors.Add(new { file = file.FileName, reason = "too_large", maxBytes = GalleryService.MaxFileBytes });
            continue;
        }

        try
        {
            await using var ms = new MemoryStream();
            await file.CopyToAsync(ms);
            ms.Position = 0;
            Image.Identify(ms); // 验证是 ImageSharp 可解码的图片，拒绝伪装扩展名
            ms.Position = 0;

            var target = gallery.ResolveUploadPath(safeName, out var savedName);
            await using (var fs = new FileStream(target, FileMode.CreateNew, FileAccess.Write))
                await ms.CopyToAsync(fs);

            names.Add(savedName);
            logger.LogInformation("上传图片: {Name} ({Bytes} B)", savedName, file.Length);
        }
        catch (Exception ex)
        {
            errors.Add(new { file = file.FileName, reason = "invalid_image_or_io", detail = ex.Message });
        }
    }

    var converted = new List<object>();
    if (names.Count > 0)
    {
        gallery.Refresh();
        // 上传后立刻执行 1-bit 转换并写入缓存，手机端无需等待首屏拉取
        foreach (var name in names)
        {
            var id = gallery.GetIdByName(name);
            if (id is not null && gallery.TryGetRaw(id, out var raw) && raw is not null)
                converted.Add(new { id, name, bytes = raw.Length, format = "bw1" });
        }
        logger.LogInformation("自动转换完成: {Count} 张", converted.Count);
    }

    var status = names.Count > 0 ? StatusCodes.Status200OK : StatusCodes.Status400BadRequest;
    return Results.Json(new { uploaded = names.Count, converted = converted.Count, items = converted, names, errors },
                        statusCode: status);
});

// 按 id 删除图片
app.MapDelete("/api/gallery/images/{id}", (string id, GalleryService gallery, ILogger<Program> logger) =>
{
    if (!gallery.TryDelete(id, out var name) || name is null)
        return Results.NotFound(new { error = "image_not_found", id });

    logger.LogInformation("删除图片: {Name}", name);
    return Results.Ok(new { deleted = true, name });
});

app.MapPost("/api/gallery/cache/clear", (GalleryService gallery) =>
{
    gallery.ClearCache();
    return Results.Ok(new { cleared = true });
});

var galleryRoot = app.Services.GetRequiredService<GalleryService>().RootPath;
app.Logger.LogInformation("图片目录: {Root}", galleryRoot);
app.Logger.LogInformation("监听地址: {Urls}", builder.Configuration["Urls"] ?? "http://0.0.0.0:5080");

app.Run();

/// <summary>清洗上传文件名，防止路径穿越与非法字符，并限制长度同时保留扩展名。</summary>
static string? SanitizeFileName(string? raw)
{
    if (string.IsNullOrWhiteSpace(raw)) return null;

    var name = Path.GetFileName(raw.Replace('\\', '/'));
    var invalid = Path.GetInvalidFileNameChars();
    var sb = new StringBuilder(name.Length);
    foreach (var c in name)
    {
        if (c < 32 || invalid.Contains(c) || c is ':' or '*' or '?' or '"' or '<' or '>' or '|')
            sb.Append('_');
        else
            sb.Append(c);
    }

    var cleaned = sb.ToString().Trim('.', ' ');
    if (cleaned.Length == 0) return null;

    const int maxLength = 120;
    if (cleaned.Length > maxLength)
    {
        var ext = Path.GetExtension(cleaned);
        if (ext.Length >= maxLength) return null;
        cleaned = cleaned[..(maxLength - ext.Length)].TrimEnd('.', ' ') + ext;
    }

    return cleaned;
}

/// <summary>供测试项目引用时暴露的入口。</summary>
public partial class Program;
