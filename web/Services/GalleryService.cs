using System.Collections.Concurrent;
using System.Security.Cryptography;
using System.Text;
using Microsoft.Extensions.Options;
using SixLabors.ImageSharp;
using SixLabors.ImageSharp.PixelFormats;
using QuickShowServer.Models;
using QuickShowServer.Options;

namespace QuickShowServer.Services;

public sealed class GalleryService
{
    private sealed record ImageEntry(string Id, string Name, string Path);

    public const long MaxFileBytes = 20 * 1024 * 1024;
    public const int MaxFilesPerUpload = 20;

    private readonly ImageLibraryOptions _options;
    private readonly ImageProcessingService _processor;
    private readonly string _root;
    private readonly HashSet<string> _extensions;
    private readonly object _sync = new();

    private List<ImageEntry> _items = [];
    private ConcurrentDictionary<string, byte[]> _cache = new();

    public GalleryService(
        IOptions<ImageLibraryOptions> options,
        ImageProcessingService processor,
        IWebHostEnvironment env)
    {
        _options = options.Value;
        _processor = processor;
        _extensions = _options.Extensions
            .Select(e => e.StartsWith('.') ? e : "." + e)
            .Select(e => e.ToLowerInvariant())
            .ToHashSet();
        _root = Path.IsPathRooted(_options.Directory)
            ? _options.Directory
            : Path.GetFullPath(Path.Combine(env.ContentRootPath, _options.Directory));
        Directory.CreateDirectory(_root);
        Rescan();
    }

    public string RootPath => _root;
    public int ExpectedBytes => ((_options.Width + 7) / 8) * _options.Height;

    public GalleryManifestDto GetManifest()
    {
        RescanIfNeeded();
        var items = _items
            .Select(i => new GalleryImageDto(i.Id, i.Name, ExpectedBytes))
            .ToArray();
        return new GalleryManifestDto(1, _options.Width, _options.Height, "bw1", _root, items.Length, items);
    }

    public bool TryGetRaw(string id, out byte[]? bytes)
    {
        bytes = null;
        RescanIfNeeded();
        var item = _items.FirstOrDefault(i => i.Id == id);
        if (item is null) return false;

        var path = item.Path;
        bytes = _cache.GetOrAdd(id, _ =>
            _processor.ToRaw1Bit(path, _options.Width, _options.Height, _options.Invert, IsCover));
        return true;
    }

    /// <summary>把 1-bit raw 位图渲染成 800x480 纯黑白 PNG，供手机查看与 ESP32 完全一致的效果。</summary>
    public bool TryGetEpaperPng(string id, out byte[]? png)
    {
        png = null;
        if (!TryGetRaw(id, out var raw) || raw is null) return false;

        var width = _options.Width;
        var height = _options.Height;
        var stride = (width + 7) / 8;
        using var img = new Image<L8>(width, height);
        for (var y = 0; y < height; y++)
        {
            for (var x = 0; x < width; x++)
            {
                var bit = (raw[y * stride + (x >> 3)] >> (7 - (x & 7))) & 1;
                img[x, y] = new L8(bit == 1 ? (byte)0 : (byte)255);
            }
        }

        using var ms = new MemoryStream();
        img.SaveAsPng(ms);
        png = ms.ToArray();
        return true;
    }

    /// <summary>按已保存文件名取得稳定 id，供上传响应返回。</summary>
    public string? GetIdByName(string fileName) =>
        _items.FirstOrDefault(i => string.Equals(i.Name, fileName, StringComparison.OrdinalIgnoreCase))?.Id;

    public bool TryGetPreview(string id, out string? path, out string? contentType)
    {
        path = null;
        contentType = null;
        RescanIfNeeded();
        var item = _items.FirstOrDefault(i => i.Id == id);
        if (item is null) return false;

        path = item.Path;
        contentType = Path.GetExtension(item.Path).ToLowerInvariant() switch
        {
            ".png" => "image/png",
            ".gif" => "image/gif",
            ".bmp" => "image/bmp",
            ".webp" => "image/webp",
            _ => "image/jpeg"
        };
        return true;
    }

    public void ClearCache()
    {
        lock (_sync) _cache = new ConcurrentDictionary<string, byte[]>();
    }

    /// <summary>校验上传文件名扩展名是否在白名单内。</summary>
    public bool IsAllowedExtension(string fileName) =>
        _extensions.Contains(Path.GetExtension(fileName).ToLowerInvariant());

    /// <summary>
    /// 为上传文件分配一个不重名、且位于图片目录内的安全路径。
    /// 同名文件自动追加 _1、_2 后缀，避免覆盖已有图片。
    /// </summary>
    public string ResolveUploadPath(string fileName, out string savedName)
    {
        var stem = Path.GetFileNameWithoutExtension(fileName);
        var ext = Path.GetExtension(fileName);
        if (string.IsNullOrWhiteSpace(stem)) stem = "image";

        lock (_sync)
        {
            var existing = _items.Select(i => i.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
            var candidate = stem + ext;
            var n = 1;
            while (existing.Contains(candidate) || File.Exists(Path.Combine(_root, candidate)))
                candidate = $"{stem}_{n++}{ext}";

            savedName = candidate;
            return Path.Combine(_root, candidate);
        }
    }

    /// <summary>按 id 删除图片；仅允许删除图片目录内的已登记文件。</summary>
    public bool TryDelete(string id, out string? name)
    {
        lock (_sync)
        {
            var item = _items.FirstOrDefault(i => i.Id == id);
            if (item is null)
            {
                name = null;
                return false;
            }

            var full = Path.GetFullPath(item.Path);
            var rootPrefix = Path.GetFullPath(_root).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            if (!full.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase))
            {
                name = null;
                return false;
            }

            File.Delete(full);
            name = item.Name;
            RescanLocked();
            return true;
        }
    }

    /// <summary>上传后立即重扫目录并重建缓存。</summary>
    public void Refresh() => Rescan();

    private bool IsCover => string.Equals(_options.FitMode, "cover", StringComparison.OrdinalIgnoreCase);

    private string[] EnumerateFiles()
    {
        return Directory.EnumerateFiles(_root, "*", SearchOption.TopDirectoryOnly)
            .Where(f => _extensions.Contains(Path.GetExtension(f).ToLowerInvariant()))
            .ToArray();
    }

    private void RescanIfNeeded()
    {
        var current = EnumerateFiles()
            .Select(Path.GetFileName)
            .OrderBy(n => n, StringComparer.OrdinalIgnoreCase)
            .ToArray();
        var known = _items.Select(i => i.Name).ToArray();
        if (current.SequenceEqual(known, StringComparer.OrdinalIgnoreCase)) return;
        Rescan();
    }

    private void Rescan()
    {
        lock (_sync) RescanLocked();
    }

    private void RescanLocked()
    {
        var items = EnumerateFiles()
            .OrderBy(f => Path.GetFileName(f), StringComparer.OrdinalIgnoreCase)
            .Select(f => new ImageEntry(StableId(Path.GetFileName(f)), Path.GetFileName(f), f))
            .ToList();

        // 保留未变化图片的转换缓存，只对新增/变更图片重新转换
        var validIds = items.Select(i => i.Id).ToHashSet();
        foreach (var key in _cache.Keys)
            if (!validIds.Contains(key)) _cache.TryRemove(key, out _);

        _items = items;
    }

    /// <summary>
    /// 由文件名生成稳定、URL 安全的 id（img_ + 12 位十六进制）。
    /// 上传/删除其他图片时不会改变已有图片的 id，避免客户端引用错位。
    /// </summary>
    private static string StableId(string fileName)
    {
        var hash = SHA256.HashData(Encoding.UTF8.GetBytes(fileName.ToLowerInvariant()));
        return "img_" + Convert.ToHexString(hash)[..12].ToLowerInvariant();
    }
}
