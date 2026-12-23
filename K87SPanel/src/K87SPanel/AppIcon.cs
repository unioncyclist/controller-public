using System.Drawing;
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media.Imaging;

namespace K87SPanel;

/// <summary>One drawing for the tray icon, the window/taskbar icon and dialogs.</summary>
public static class AppIcon
{
    public static Icon CreateTrayIcon()
    {
        using var bitmap = Draw(32);
        var handle = bitmap.GetHicon();
        try
        {
            using var temporary = Icon.FromHandle(handle);
            return (Icon)temporary.Clone();
        }
        finally
        {
            DestroyIcon(handle);
        }
    }

    public static System.Windows.Media.ImageSource GetWindowIcon()
    {
        using var bitmap = Draw(32);
        var handle = bitmap.GetHicon();
        try
        {
            var source = Imaging.CreateBitmapSourceFromHIcon(
                handle, Int32Rect.Empty, BitmapSizeOptions.FromEmptyOptions());
            source.Freeze();
            return source;
        }
        finally
        {
            DestroyIcon(handle);
        }
    }

    private static Bitmap Draw(int size)
    {
        var bitmap = new Bitmap(size, size);
        using var graphics = Graphics.FromImage(bitmap);
        graphics.SmoothingMode = SmoothingMode.AntiAlias;
        graphics.Clear(Color.Transparent);

        var scale = size / 32f;
        var rect = new RectangleF(1 * scale, 1 * scale, 30 * scale, 30 * scale);
        using var path = RoundedRect(rect, 8 * scale);
        using var background = new SolidBrush(Color.FromArgb(255, 16, 20, 27));
        graphics.FillPath(background, path);
        using var border = new Pen(Color.FromArgb(255, 76, 194, 255), 2.4f * scale);
        graphics.DrawPath(border, path);
        using var font = new System.Drawing.Font("Segoe UI", 15 * scale, System.Drawing.FontStyle.Bold, GraphicsUnit.Pixel);
        using var text = new SolidBrush(Color.FromArgb(255, 76, 194, 255));
        var format = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
        graphics.DrawString("K", font, text, new RectangleF(0, 0, size, size + scale), format);
        return bitmap;
    }

    private static GraphicsPath RoundedRect(RectangleF rect, float radius)
    {
        var path = new GraphicsPath();
        var d = radius * 2;
        path.AddArc(rect.X, rect.Y, d, d, 180, 90);
        path.AddArc(rect.Right - d, rect.Y, d, d, 270, 90);
        path.AddArc(rect.Right - d, rect.Bottom - d, d, d, 0, 90);
        path.AddArc(rect.X, rect.Bottom - d, d, d, 90, 90);
        path.CloseFigure();
        return path;
    }

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool DestroyIcon(IntPtr handle);
}
