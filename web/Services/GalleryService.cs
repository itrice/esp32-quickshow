using System.Collections.Concurrent;
using Microsoft.Extensions.Options;
using QuickShowServer.Models;
using QuickShowServer.Options;

namespace QuickShowServer.Services;

public sealed class GalleryService
{
    private sealed record ImageEntry(string Id, string Name, string Path);

    private readonly ImageLibraryOptions _options;
    private readonly ImageProcessingService _processor;
    private readonly string _root;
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

    private bool IsCover => string.Equals(_options.FitMode, "cover", StringComparison.OrdinalIgnoreCase);

    private string[] EnumerateFiles()
    {
        var extensions = _options.Extensions
            .Select(e => e.StartsWith('.') ? e : "." + e)
            .Select(e => e.ToLowerInvariant())
            .ToHashSet();

        return Directory.EnumerateFiles(_root, "*", SearchOption.TopDirectoryOnly)
            .Where(f => extensions.Contains(Path.GetExtension(f).ToLowerInvariant()))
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
        lock (_sync)
        {
            _items = EnumerateFiles()
                .OrderBy(f => Path.GetFileName(f), StringComparer.OrdinalIgnoreCase)
                .Select((f, i) => new ImageEntry($"img{i}", Path.GetFileName(f), f))
                .ToList();
            _cache = new ConcurrentDictionary<string, byte[]>();
        }
    }
}
