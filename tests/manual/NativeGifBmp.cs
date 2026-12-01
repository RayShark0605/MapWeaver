// 在同一个原生 XYZ 视图中区分 GIF 背景、透明索引、BMP 保留字节，以及 RLE 跳过区。
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private static bool CheckGifBmpScreen(IntPtr main, string work, string layer, ref Rectangle extent)
    {
        var map = Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
        NativeRect window;
        Check(GetWindowRect(main, out window), "无法定位 GIF/BMP 原生地图窗口");
        using (var bitmap = new Bitmap(window.right - window.left, window.bottom - window.top))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            var handle = graphics.GetHdc();
            try { Check(PrintWindow(main, handle, 2), "未取得 GIF/BMP 地图屏幕像元"); }
            finally { graphics.ReleaseHdc(handle); }
            int x = (int)(map.Left + map.Width / 2) - window.left;
            int y = (int)(map.Top + map.Height / 2) - window.top;
            if (layer == "ground")
            {
                if (!WebpColor(bitmap.GetPixel(x, y), 33, 71, 107)) return false;
                int left = x, right = x, top = y, bottom = y;
                while (left > (int)map.Left - window.left && WebpColor(bitmap.GetPixel(left - 1, y), 33, 71, 107)) left--;
                while (right + 1 < (int)map.Right - window.left && WebpColor(bitmap.GetPixel(right + 1, y), 33, 71, 107)) right++;
                while (top > (int)map.Top - window.top && WebpColor(bitmap.GetPixel(x, top - 1), 33, 71, 107)) top--;
                while (bottom + 1 < (int)map.Bottom - window.top && WebpColor(bitmap.GetPixel(x, bottom + 1), 33, 71, 107)) bottom++;
                extent = new Rectangle(left, top, right-left+1, bottom-top+1);
                var diagnostic = Path.Combine(work, "ground-measurement.txt");
                if (!File.Exists(diagnostic))
                {
                    bitmap.Save(Path.Combine(work, "ground-measurement.png"), ImageFormat.Png);
                    File.WriteAllText(diagnostic, "canvas=" + map.Width + "x" + map.Height + " measured=" + extent.Width + "x" + extent.Height + " left=" + left + " top=" + top);
                }
                // 线性采样时，纯色平台从第一像元中心延伸到末像元中心；
                // 两边还有由边界覆盖率形成的渐变。用 16/8 个中心间距还原真实的 17x9 外边界。
                if (Math.Abs(extent.Width / (double)extent.Height - 16.0 / 8.0) < 0.04)
                {
                    int halfX = (int)Math.Round((extent.Width - 1) / 32.0);
                    int halfY = (int)Math.Round((extent.Height - 1) / 16.0);
                    extent.Inflate(halfX, halfY);
                }
                if (Math.Abs(extent.Width / (double)extent.Height - 17.0 / 9.0) > 0.07) return false;
            }
            var area = extent;
            Func<int,int,Color> get = (column, row) => bitmap.GetPixel(area.Left + (int)(area.Width * (column + 0.5) / 17.0), area.Top + (int)(area.Height * (row + 0.5) / 9.0));
            if (layer == "gif" && (!WebpColor(get(2,1),230,181,65) || !WebpColor(get(6,4),198,48,83) || !WebpColor(get(10,4),33,71,107))) return false;
            if (layer == "bmp" && (!WebpColor(get(2,1),30,75,142) || !WebpColor(get(15,1),183,108,50) || !WebpColor(get(2,7),71,157,88) || !WebpColor(get(15,7),156,61,135))) return false;
            bitmap.Save(Path.Combine(work, layer + ".png"), ImageFormat.Png);
            return true;
        }
    }
    private static void ObserveGifBmp(IntPtr main, string work)
    {
        ExpandArcNode(main, "XYZ");
        var extent = Rectangle.Empty;
        foreach (var item in new[] {"ground", "gif", "bmp"})
        {
            if (item == "bmp")
            {
                Select(main, Expect(main, "mapLayers", "GIF 彩色背景", ControlType.TreeItem), "mapLayers");
                Key(main, 0x2e);
                Until(delegate { return Find(main, "mapLayers", "GIF 彩色背景", ControlType.TreeItem) == null; }, "GIF 旧图层未移除");
            }
            string name = item == "ground" ? "GIF BMP 对照底图" : item == "gif" ? "GIF 彩色背景" : "BMP 保留字节";
            Select(main, Expect(main, "serviceBrowser", name, ControlType.TreeItem), "serviceBrowser");
            Key(main, 13);
            Expect(main, "mapLayers", name, ControlType.TreeItem);
            Until(delegate
            {
                var status = Expect(main, "mapStatus").Current.Name;
                if (item == "ground" && !File.Exists(Path.Combine(work, "first-ready.txt")) && status.Contains("地图已完成"))
                    File.WriteAllText(Path.Combine(work, "first-ready.txt"), "completed=" + status.Contains("地图已完成") + " preview=" + status.Contains("含静态预览"));
                return status.Contains("地图已完成") && !status.Contains("旧图") && status.Contains("含静态预览") == (item == "gif") &&
                       CheckGifBmpScreen(main, work, item, ref extent);
            }, "GIF/BMP 实际颜色、透明与预览提示不匹配：" + item);
        }
        File.WriteAllText(Path.Combine(work, "observations.txt"), "Global GIF background outside frame, transparent palette entry inside frame, and four opaque BMP colors confirmed on screen.");
    }
}
