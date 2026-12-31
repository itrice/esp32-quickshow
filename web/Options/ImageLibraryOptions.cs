namespace QuickShowServer.Options;

public sealed class ImageLibraryOptions
{
    public const string SectionName = "ImageLibrary";

    /// <summary>图片目录。相对路径基于 ContentRoot（项目根目录）。</summary>
    public string Directory { get; set; } = "images";

    /// <summary>输出位图宽度，需与屏幕一致（7.5" 为 800）。</summary>
    public int Width { get; set; } = 800;

    /// <summary>输出位图高度，需与屏幕一致（7.5" 为 480）。</summary>
    public int Height { get; set; } = 480;

    /// <summary>true 时反转黑白极性。若屏幕显示反色，改这里。</summary>
    public bool Invert { get; set; }

    /// <summary>Contain = 等比缩放留白；Cover = 等比缩放后居中裁剪填满。</summary>
    public string FitMode { get; set; } = "Contain";

    public string[] Extensions { get; set; } =
        [".jpg", ".jpeg", ".png", ".bmp", ".gif", ".webp"];
}
