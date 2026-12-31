namespace QuickShowServer.Models;

public sealed record GalleryImageDto(string Id, string Name, long Bytes);

public sealed record GalleryManifestDto(
    int Version,
    int Width,
    int Height,
    string Format,
    string RootPath,
    int Count,
    IReadOnlyList<GalleryImageDto> Items);
