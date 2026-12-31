using SixLabors.ImageSharp;
using SixLabors.ImageSharp.PixelFormats;
using SixLabors.ImageSharp.Processing;

namespace QuickShowServer.Services;

/// <summary>
/// 把任意图片转换成电子墨水屏可直接显示的 1-bit 位图。
/// 输出布局：行优先，每行 width 位，高位(MSB)对应最左像素；每行字节数 = ceil(width/8)。
/// 默认 bit=1 表示黑点，与 GxEPD2 drawBitmap 的常规用法一致。
/// 缩放后使用 Floyd-Steinberg 误差扩散抖动，照片类图片效果远好于直接阈值。
/// </summary>
public sealed class ImageProcessingService
{
    public byte[] ToRaw1Bit(string path, int width, int height, bool invert, bool cover)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        if (width <= 0 || height <= 0) throw new ArgumentOutOfRangeException(nameof(width));

        using var image = Image.Load<Rgba32>(path);

        image.Mutate(ctx => ctx.Resize(new ResizeOptions
        {
            Size = new Size(width, height),
            Mode = cover ? ResizeMode.Crop : ResizeMode.Pad,
            Sampler = KnownResamplers.Lanczos3,
            PadColor = Color.White
        }));

        // 先算出 [0,1] 的浮点灰度，再原地做误差扩散
        var gray = new float[width * height];
        for (var y = 0; y < height; y++)
        {
            for (var x = 0; x < width; x++)
            {
                var p = image[x, y];
                gray[y * width + x] = (0.299f * p.R + 0.587f * p.G + 0.114f * p.B) / 255f;
            }
        }

        var stride = (width + 7) / 8;
        var output = new byte[stride * height];

        for (var y = 0; y < height; y++)
        {
            for (var x = 0; x < width; x++)
            {
                var i = y * width + x;
                var oldValue = Math.Clamp(gray[i], 0f, 1f);
                var isBlack = oldValue < 0.5f;
                var error = oldValue - (isBlack ? 0f : 1f);

                if (isBlack != invert)
                    output[i >> 3] |= (byte)(0x80 >> (i & 7));

                // Floyd-Steinberg 误差扩散
                if (x + 1 < width) gray[i + 1] += error * 7f / 16f;
                if (y + 1 < height)
                {
                    if (x > 0) gray[i + width - 1] += error * 3f / 16f;
                    gray[i + width] += error * 5f / 16f;
                    if (x + 1 < width) gray[i + width + 1] += error / 16f;
                }
            }
        }

        return output;
    }
}
