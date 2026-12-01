// 两个服务各走一次真实安装版参数目录；不依赖产品内部的渲染对象或可读令牌。
using System;
using System.IO;
using System.Linq;
using System.Drawing;
using System.Drawing.Imaging;
using System.Threading;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private static AutomationElement DpiSource(IntPtr main, bool arc)
    {
        ExpandArcNode(main, arc ? "ArcGIS REST" : "WMS/WMTS");
        ExpandArcNode(main, "制图比例地图");
        if (arc)
        {
            Select(main, Expect(main, "serviceBrowser", "交通", ControlType.TreeItem), "serviceBrowser");
            Key(main, 0x27);
            return Expect(main, "serviceBrowser", "道路", ControlType.TreeItem);
        }
        AutomationElement named = null;
        Until(delegate
        {
            named = Find(main, "serviceBrowser", "Named parent", ControlType.TreeItem);
            if (Visible(named)) return true;
            var group = Find(main, "serviceBrowser", "Unrequestable group", ControlType.TreeItem);
            if (Visible(group))
            {
                Select(main, group, "serviceBrowser");
                Key(main, 0x27);
            }
            return false;
        }, "WMS 目录没有展开已命名图层");
        return named;
    }
    private static void ChangeDpi(AutomationElement spin)
    {
        object pattern;
        if (spin.TryGetCurrentPattern(RangeValuePattern.Pattern, out pattern))
        {
            var range = (RangeValuePattern)pattern;
            Check(range.Current.Value == 144, "图层参数未沿用连接制图 DPI");
            range.SetValue(192);
            Check(range.Current.Value == 192, "参数对话框未接收覆盖值");
            return;
        }
        var input = spin.FindFirst(TreeScope.Subtree, new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.Edit));
        Check(input != null && input.TryGetCurrentPattern(ValuePattern.Pattern, out pattern), "制图 DPI 控件无可编辑值");
        var entry = (ValuePattern)pattern;
        Check(entry.Current.Value == "144", "输入框未显示连接默认 DPI");
        entry.SetValue("192");
    }
    private static void DpiPixels(IntPtr main, string work, bool arc, int green)
    {
        Until(delegate
        {
            var current = Expect(main, "mapStatus").Current.Name;
            if (!current.Contains("地图已完成") || current.Contains("旧图")) return false;
            string path = Path.Combine(work, "dpi-" + green + ".png");
            // ArcGIS may request the still-visible old layer before or after the new layer.
            return ExportPixels(main, path, green, arc ? -1 : 82);
        }, "地图未显示制图 DPI 匹配的渲染色：" + green);
    }
    private static void ObserveServiceDpi(IntPtr desktop, uint target, IntPtr main, string work, bool arc)
    {
        var leaf = DpiSource(main, arc);
        Select(main, leaf, "serviceBrowser");
        Key(main, 13);
        DpiPixels(main, work, arc, 144);
        Select(main, leaf, "serviceBrowser");
        ClickControl(main, ByName(main, "图层", ControlType.MenuItem));
        PopupCommand(desktop, target, main, "选择参数并添加…");
        var dialog = ExpectDialog(desktop, target, arc ? "添加 ArcGIS 图层" : "添加 WMS 图层");
        ChangeDpi(Expect(dialog, arc ? "arcGisLayerDpi" : "layerGeoServerDpi"));
        var add = ByName(dialog, arc ? "添加到地图" : "添加", ControlType.Button);
        Check(add != null && add.Current.IsEnabled, "不能提交图层的 DPI");
        ClickControl(dialog, add);
        DpiPixels(main, work, arc, 192);
        // 两个同名实例都可见。明确选顶层的首个命中，不把“当前图层”在没有选定项时当成顶层。
        ClickControl(main, ByName(main, "视图", ControlType.MenuItem));
        PopupCommand(desktop, target, main, "识别模式");
        PopupCommand(desktop, target, main, "自上而下，首个命中即停");
        var controls = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
        var identify = ByName(main, "识别要素") ?? Find(main, "identifyFeatures") ??
            controls.Cast<AutomationElement>().FirstOrDefault(item => Visible(item) && (item.Current.Name.StartsWith("识别要素") || item.Current.HelpText.StartsWith("识别要素")));
        Check(identify != null, "识别要素工具不可用");
        ClickControl(main, identify);
        Thread.Sleep(200);
        var map = Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
        ClickAt(main, (int)(map.Left + map.Width * 0.51), (int)(map.Top + map.Height * 0.50));
        Until(delegate
        {
            var values = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
            bool hasField = false, hasValue = false;
            foreach (AutomationElement item in values)
            {
                if (!Visible(item)) continue;
                string text = item.Current.Name + " " + (item.GetCurrentPropertyValue(ValuePattern.ValueProperty, true) as string);
                hasField |= text.Contains("serviceDpi");
                hasValue |= text.Contains(arc ? "192" : "dpi:192");
            }
            return hasField && hasValue;
        }, "点查面板没有显示刚加入图层的服务 DPI");
        File.WriteAllText(Path.Combine(work, "observations.txt"), "Saved default 144 -> layer parameter 192; both screen colors verified; identify returned serviceDpi 192.");
    }
    private static bool NativeJpegChart(IntPtr main, string work, string filename = "quality-zero.png")
    {
        var map = Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
        NativeRect window;
        Check(GetWindowRect(main, out window), "不能读取影像窗口范围");
        using (var bitmap = new Bitmap(window.right - window.left, window.bottom - window.top))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            var context = graphics.GetHdc();
            try { Check(PrintWindow(main, context, 2), "不能读取已安装窗口的影像"); }
            finally { graphics.ReleaseHdc(context); }
            int y = (int)(map.Top + map.Height / 2) - window.top;
            var left = bitmap.GetPixel((int)(map.Left + map.Width / 4) - window.left, y);
            var right = bitmap.GetPixel((int)(map.Left + 3 * map.Width / 4) - window.left, y);
            if (Math.Abs(left.R - 186) > 5 || Math.Abs(left.G - 61) > 5 || Math.Abs(left.B - 39) > 5 ||
                Math.Abs(right.R - 38) > 5 || Math.Abs(right.G - 174) > 5 || Math.Abs(right.B - 128) > 5) return false;
            bitmap.Save(Path.Combine(work, filename), ImageFormat.Png);
            return true;
        }
    }
    private static void PickRasterCombo(IntPtr desktop, uint target, IntPtr dialog, string id, string name)
    {
        var combo = Expect(dialog, id);
        Check(Visible(combo) && combo.Current.IsEnabled, "下拉列表不可操作：" + id);
        var bounds = combo.Current.BoundingRectangle;
        ClickAt(dialog, (int)(bounds.Right - Math.Min(10, bounds.Width / 3)), (int)(bounds.Top + bounds.Height / 2));
        Until(delegate
        {
            foreach (var handle in Windows(desktop, target).OrderBy(window => window == dialog ? 1 : 0))
            {
                var item = ByName(handle, name, ControlType.ListItem);
                if (item == null) continue;
                ClickControl(handle, item);
                return true;
            }
            return false;
        }, "未找到已声明的下拉选项：" + name);
    }
    private static void ObserveImageQuality(IntPtr desktop, uint target, IntPtr main, string work, bool tiff = false)
    {
        ExpandArcNode(main, "ArcGIS REST");
        ExpandArcNode(main, tiff ? "TIFF 压缩影像" : "渲染影像质量");
        Select(main, Expect(main, "serviceBrowser", "整幅影像", ControlType.TreeItem), "serviceBrowser");
        ClickControl(main, ByName(main, "图层", ControlType.MenuItem));
        PopupCommand(desktop, target, main, "选择参数并添加…");
        var dialog = ExpectDialog(desktop, target, "添加 ArcGIS 图层");
        Check(!Visible(Find(dialog, "arcGisCompressionQuality")), "未选有损格式时不应显示质量字段");
        PickRasterCombo(desktop, target, dialog, "arcGisRenderMode", "按视图动态出图");
        var format = Expect(dialog, "arcGisFormat");
        Until(delegate { return format.Current.IsEnabled; }, "动态导出格式不可用");
        PickRasterCombo(desktop, target, dialog, "arcGisFormat", tiff ? "TIFF" : "jpg");
        if (tiff)
        {
            Check(!Visible(Find(dialog, "arcGisCompressionQuality")), "仅选 TIFF 不应显示 JPEG 质量");
            PickRasterCombo(desktop, target, dialog, "arcGisTiffCompression", "JPEG");
        }
        var quality = Expect(dialog, "arcGisCompressionQuality");
        var range = (RangeValuePattern)quality.GetCurrentPattern(RangeValuePattern.Pattern);
        Check(range.Current.Value == -1, "尚未输入质量却不是服务默认");
        range.SetValue(0);
        Check(range.Current.Value == 0, "显式零值没有进入控件");
        ClickControl(dialog, ByName(dialog, "添加到地图", ControlType.Button));
        Until(delegate { return Expect(main, "mapStatus").Current.Name.Contains("地图已完成") && NativeJpegChart(main, work, "quality-zero.png"); }, "实际窗口未显示所选格式的两块有损色");
        var controls = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
        var refresh = controls.Cast<AutomationElement>().FirstOrDefault(item => Visible(item) && item.Current.IsEnabled && (item.Current.Name.StartsWith("刷新地图") || item.Current.HelpText.StartsWith("刷新地图")));
        Check(refresh != null, "未见刷新工具");
        ClickControl(main, refresh);
        Until(delegate
        {
            bool hasImage = tiff ? CountJournalRoute(work, "/gtiff-fixture/ref/2/export-jpeg0.tif") == 1 : CountJournalRoute(work, "/arcgis-output/quality/0.jpg") == 2;
            return hasImage && Expect(main, "mapStatus").Current.Name.Contains("地图已完成") && NativeJpegChart(main, work, "quality-zero-refresh.png");
        }, "刷新没有再次读取相同质量的导出图像");
        File.WriteAllText(Path.Combine(work, "observations.txt"), (tiff ? "TIFF + JPEG compression" : "Dynamic JPG") + ": service default -> explicit quality zero; real decoded colors matched on load and refresh.");
    }
}
