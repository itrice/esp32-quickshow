using QuickShowServer.Models;
using QuickShowServer.Options;
using QuickShowServer.Services;

var builder = WebApplication.CreateBuilder(args);

// 必须监听 0.0.0.0，否则 ESP32 访问不到
builder.WebHost.UseUrls(builder.Configuration["Urls"] ?? "http://0.0.0.0:5080");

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

app.MapPost("/api/gallery/cache/clear", (GalleryService gallery) =>
{
    gallery.ClearCache();
    return Results.Ok(new { cleared = true });
});

var galleryRoot = app.Services.GetRequiredService<GalleryService>().RootPath;
app.Logger.LogInformation("图片目录: {Root}", galleryRoot);
app.Logger.LogInformation("监听地址: {Urls}", builder.Configuration["Urls"] ?? "http://0.0.0.0:5080");

app.Run();

/// <summary>供测试项目引用时暴露的入口。</summary>
public partial class Program;
