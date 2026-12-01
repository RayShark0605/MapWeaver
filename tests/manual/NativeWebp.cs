// 对比安装版实际合成的底图、首展示图块及半透明颜色；不访问引擎内部像素或其他窗口。
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private static bool WebpColor(Color sample, int red, int green, int blue)
    {
        return Math.Abs(sample.R - red) <= 2 && Math.Abs(sample.G - green) <= 2 && Math.Abs(sample.B - blue) <= 2;
    }
    private static bool WebpScreen(IntPtr main, string work, string stage, ref Rectangle ground)
    {
        var area = Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
        NativeRect window;
        Check(GetWindowRect(main, out window), "不能定位地图窗口");
        using (var bitmap = new Bitmap(window.right - window.left, window.bottom - window.top))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            var handle = graphics.GetHdc();
            try { Check(PrintWindow(main, handle, 2), "不能读取本次专用地图窗口"); }
            finally { graphics.ReleaseHdc(handle); }
            int centerX = (int)(area.Left + area.Width * 0.5) - window.left;
            int centerY = (int)(area.Top + area.Height * 0.5) - window.top;
            if (stage == "base")
            {
                if (!WebpColor(bitmap.GetPixel(centerX, centerY), 33, 71, 107)) return false;
                int left = centerX, right = centerX, top = centerY, bottom = centerY;
                while (left > (int)area.Left - window.left && WebpColor(bitmap.GetPixel(left - 1, centerY), 33, 71, 107)) left--;
                while (right + 1 < (int)area.Right - window.left && WebpColor(bitmap.GetPixel(right + 1, centerY), 33, 71, 107)) right++;
                while (top > (int)area.Top - window.top && WebpColor(bitmap.GetPixel(centerX, top - 1), 33, 71, 107)) top--;
                while (bottom + 1 < (int)area.Bottom - window.top && WebpColor(bitmap.GetPixel(centerX, bottom + 1), 33, 71, 107)) bottom++;
                ground = new Rectangle(left, top, right - left + 1, bottom - top + 1);
                if (ground.Width < 28 || ground.Height < 20 || Math.Abs(ground.Width / (double)ground.Height - 32.0 / 24) > 0.07) return false;
            }
            if (ground.Width <= 0 || ground.Height <= 0) return false;
            int y = ground.Top + ground.Height / 2;
            Color outside = bitmap.GetPixel(ground.Left + (int)(ground.Width * 3.5 / 32), y);
            Color solid = bitmap.GetPixel(ground.Left + (int)(ground.Width * 12.5 / 32), y);
            Color alpha = bitmap.GetPixel(ground.Left + (int)(ground.Width * 20.5 / 32), y);
            bool overlay = stage == "preview" || stage == "refresh";
            if (!WebpColor(outside, 33, 71, 107) ||
                !(overlay ? WebpColor(solid, 198, 48, 83) && WebpColor(alpha, 37, 145, 102) :
                            WebpColor(solid, 33, 71, 107) && WebpColor(alpha, 33, 71, 107))) return false;
            bitmap.Save(Path.Combine(work, "webp-" + stage + ".png"), ImageFormat.Png);
            return true;
        }
    }
    private static void ObserveWebp(IntPtr main, string work)
    {
        ExpandArcNode(main, "XYZ");
        var ground = Rectangle.Empty;
        foreach (var stage in new[] {"base", "preview", "refresh", "removed"})
        {
            bool overlay = stage == "preview" || stage == "refresh";
            if (stage == "base" || stage == "preview")
            {
                string name = stage == "base" ? "WebP 对照底图" : "WebP 静态预览";
                Select(main, Expect(main, "serviceBrowser", name, ControlType.TreeItem), "serviceBrowser");
                Key(main, 13);
                Expect(main, "mapLayers", name, ControlType.TreeItem);
            }
            else if (stage == "refresh")
            {
                var controls = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
                var refresh = controls.Cast<AutomationElement>().FirstOrDefault(item => Visible(item) && item.Current.IsEnabled && (item.Current.Name.StartsWith("刷新地图") || item.Current.HelpText.StartsWith("刷新地图")));
                Check(refresh != null, "未找到当前地图的刷新工具");
                ClickControl(main, refresh);
            }
            else
            {
                Select(main, Expect(main, "mapLayers", "WebP 静态预览", ControlType.TreeItem), "mapLayers");
                Key(main, 0x2e);
            }
            Until(delegate
            {
                var state = Expect(main, "mapStatus").Current.Name;
                if (!state.Contains("地图已完成") || state.Contains("旧图") || state.Contains("含静态预览") != overlay) return false;
                if (stage == "refresh" && CountJournalRoute(work, "/webp-fixture/xyz/0/0/0/animation.webp") < 2) return false;
                return WebpScreen(main, work, stage, ref ground);
            }, "屏幕像元、静态预览标记或显示的图层与当前步骤不符：" + stage);
        }
        File.WriteAllText(Path.Combine(work, "observations.txt"), "Canvas 32x24; positioned first 16x12 block (8,6); bottom map remains visible outside, opaque and linear-alpha samples verified. Badge appeared on add and disappeared on removal.");
    }
    private static bool ApngScreen(IntPtr main, string file, int red, int green, int blue)
    {
        var map = Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
        NativeRect window;
        Check(GetWindowRect(main, out window), "不能定位默认图窗口");
        using (var bitmap = new Bitmap(window.right - window.left, window.bottom - window.top))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            var context = graphics.GetHdc();
            try { Check(PrintWindow(main, context, 2), "未能读取当前应用的默认图"); }
            finally { graphics.ReleaseHdc(context); }
            int x = (int)(map.Left + map.Width / 2) - window.left, y = (int)(map.Top + map.Height / 2) - window.top;
            foreach (var offset in new[] {-7, 0, 6})
                if (!WebpColor(bitmap.GetPixel(x + offset, y), red, green, blue)) return false;
            bitmap.Save(file, ImageFormat.Png);
            return true;
        }
    }
    private static void ObserveApng(IntPtr main, string work)
    {
        ExpandArcNode(main, "XYZ");
        Select(main, Expect(main, "serviceBrowser", "APNG 默认图", ControlType.TreeItem), "serviceBrowser");
        Key(main, 13);
        Expect(main, "mapLayers", "APNG 默认图", ControlType.TreeItem);
        var colors = new[] {new[] {203, 39, 62}, new[] {22, 88, 194}, new[] {49, 170, 51}};
        for (int index = 0; index < colors.Length; index++)
        {
            if (index > 0)
            {
                var controls = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
                var refresh = controls.Cast<AutomationElement>().FirstOrDefault(item => Visible(item) && item.Current.IsEnabled && (item.Current.Name.StartsWith("刷新地图") || item.Current.HelpText.StartsWith("刷新地图")));
                Check(refresh != null, "未找到刷新控件");
                ClickControl(main, refresh);
            }
            var color = colors[index];
            Until(delegate
            {
                var state = Expect(main, "mapStatus").Current.Name;
                return CountJournalRoute(work, "/apng-fixture/xyz/0/0/0/default.png") == index + 1 && state.Contains("地图已完成") && !state.Contains("旧图") &&
                       state.Contains("含静态预览") == (index < 2) && ApngScreen(main, Path.Combine(work, "default-" + index + ".png"), color[0], color[1], color[2]);
            }, "当前显示的 PNG 默认图或预览标记不符：" + index);
        }
        File.WriteAllText(Path.Combine(work, "observations.txt"), "IDAT included, separate default IDAT, then static PNG; screen RGB and preview status verified in all three generations.");
    }
    private static void ObserveIcc(IntPtr main, string work, bool png)
    {
        ExpandArcNode(main, "XYZ");
        foreach (var stage in new[] {"ground", "wide", "refresh"})
        {
            if (stage != "refresh")
            {
                var name = stage == "ground" ? "ICC 对照底图" : "Display P3 半透明红";
                Select(main, Expect(main, "serviceBrowser", name, ControlType.TreeItem), "serviceBrowser");
                Key(main, 13);
                Expect(main, "mapLayers", name, ControlType.TreeItem);
            }
            else
            {
                var items = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
                var button = items.Cast<AutomationElement>().FirstOrDefault(item => Visible(item) && item.Current.IsEnabled && (item.Current.Name.StartsWith("刷新地图") || item.Current.HelpText.StartsWith("刷新地图")));
                Check(button != null, "未找到色彩样本的刷新操作");
                ClickControl(main, button);
            }
            bool plain = stage == "ground";
            Until(delegate
            {
                var state = Expect(main, "mapStatus").Current.Name;
                if (!state.Contains("地图已完成") || state.Contains("旧图") || state.Contains("含静态预览")) return false;
                if (stage == "refresh" && CountJournalRoute(work, "/icc-fixture/tiles/" + (png ? "png-red" : "warp") + "/0/0/0") < 2) return false;
                return ApngScreen(main, Path.Combine(work, "icc-" + stage + ".png"), plain ? 32 : 207, plain ? 64 : 14, plain ? 96 : 62);
            }, "屏幕没有显示按嵌入 P3 转换后、与下方地图线性合成的预期颜色：" + stage);
        }
        File.WriteAllText(Path.Combine(work, "observations.txt"), "Actual Windows display target: plain RGB(32,64,96), then half-alpha Display-P3 red at RGB(207,14,62) on load and refresh.");
    }
    private static void ObserveJpegProfile(IntPtr main, string work)
    {
        ExpandArcNode(main, "XYZ");
        Select(main, Expect(main, "serviceBrowser", "JPEG 灰度配置", ControlType.TreeItem), "serviceBrowser");
        Key(main, 13);
        Expect(main, "mapLayers", "JPEG 灰度配置", ControlType.TreeItem);
        foreach (var expected in new[] {182, 119})
        {
            if (expected == 119)
            {
                var items = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
                var refresh = items.Cast<AutomationElement>().FirstOrDefault(item => Visible(item) && item.Current.IsEnabled && (item.Current.Name.StartsWith("刷新地图") || item.Current.HelpText.StartsWith("刷新地图")));
                Check(refresh != null, "未找到 JPEG 刷新操作");
                ClickControl(main, refresh);
            }
            Until(delegate
            {
                var state = Expect(main, "mapStatus").Current.Name;
                return state.Contains("地图已完成") && !state.Contains("旧图") && !state.Contains("含静态预览") &&
                       CountJournalRoute(work, "/jpeg-icc-fixture/xyz/0/0/0/native.jpg") == (expected == 182 ? 1 : 2) &&
                       ApngScreen(main, Path.Combine(work, "gray-" + expected + ".png"), expected, expected, expected);
            }, "相同 JPEG 样本在乱序 ICC／无 ICC 两代间没有显示预期的灰色：" + expected);
        }
        File.WriteAllText(Path.Combine(work, "observations.txt"), "Same JPEG entropy-coded samples: embedded segmented linear Gray ICC displayed 182; removing only APP2 on refresh displayed 119.");
    }
    private static void ObserveGtiff(IntPtr main, string work)
    {
        ExpandArcNode(main, "XYZ");
        var colors = new[] {new[] {33,71,107}, new[] {42,113,168}, new[] {33,71,107}, new[] {186,72,101}};
        for (int step = 0; step < 4; step++)
        {
            if (step < 2)
            {
                string name = step == 0 ? "TIFF 对照底图" : "地理配准测试";
                Select(main, Expect(main, "serviceBrowser", name, ControlType.TreeItem), "serviceBrowser");
                Key(main, 13);
                Expect(main, "mapLayers", name, ControlType.TreeItem);
            }
            else
            {
                var items = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
                var button = items.Cast<AutomationElement>().FirstOrDefault(item => Visible(item) && item.Current.IsEnabled && (item.Current.Name.StartsWith("刷新地图") || item.Current.HelpText.StartsWith("刷新地图")));
                Check(button != null, "GeoTIFF 测试的刷新操作不可用");
                ClickControl(main, button);
            }
            var rgb = colors[step];
            Until(delegate
            {
                var state = Expect(main, "mapStatus").Current.Name;
                bool kind = step == 2 ? state.Contains("部分地图可用") : state.Contains("地图已完成");
                return kind && !state.Contains("旧图") && state.Contains("含静态预览") == (step == 3) &&
                       CountJournalRoute(work, "/gtiff-fixture/xyz/0/0/0/native.tif") == step &&
                       ApngScreen(main, Path.Combine(work, "gtiff-" + step + ".png"), rgb[0], rgb[1], rgb[2]);
            }, "GeoTIFF 地理声明、底图回退或主图页与该步骤不符：" + step);
        }
        File.WriteAllText(Path.Combine(work, "observations.txt"), "Matched Area, rejected physical half-pixel Point offset with ground shown, then matched Point and first main IFD with preview label.");
    }
}
