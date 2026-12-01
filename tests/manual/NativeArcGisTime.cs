// 共用 NativeRasterObserver 的私有桌面及进程身份校验；只在本次可见窗口操作正常产品控件。
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Windows;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private static void ClickAt(IntPtr window, int x, int y)
    {
        var point = new NativePoint { x = x, y = y };
        Check(ScreenToClient(window, ref point), "无法定位隔离窗口上的控件");
        var pos = new IntPtr((point.y << 16) | (point.x & 65535));
        PostMessage(window, 0x200, IntPtr.Zero, pos);
        PostMessage(window, 0x201, new IntPtr(1), pos);
        PostMessage(window, 0x202, IntPtr.Zero, pos);
    }
    private static void ClickControl(IntPtr window, AutomationElement element)
    {
        var box = element.Current.BoundingRectangle;
        Check(Visible(element), "控件尚不可见：" + element.Current.Name);
        ClickAt(window, (int)(box.Left + box.Width / 2), (int)(box.Top + box.Height / 2));
    }
    private static AutomationElement ByName(IntPtr window, string name, ControlType type = null)
    {
        var root = AutomationElement.FromHandle(window);
        var found = root.FindAll(TreeScope.Descendants, new PropertyCondition(AutomationElement.NameProperty, name));
        foreach (AutomationElement element in found)
        {
            if (Visible(element) && (type == null || element.Current.ControlType == type)) return element;
        }
        return null;
    }
    private static void ExpandArcNode(IntPtr main, string name)
    {
        var node = Expect(main, "serviceBrowser", name, ControlType.TreeItem);
        object pattern;
        if (node.TryGetCurrentPattern(ExpandCollapsePattern.Pattern, out pattern))
        {
            var expand = (ExpandCollapsePattern)pattern;
            if (expand.Current.ExpandCollapseState == ExpandCollapseState.Collapsed) expand.Expand();
        }
        else
        {
            Select(main, node, "serviceBrowser");
            Key(main, 13);
        }
    }
    private static bool ExportPixels(IntPtr main, string file, int green, int blue)
    {
        var map = Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
        NativeRect window;
        Check(GetWindowRect(main, out window), "无法读取影像窗口的边界");
        using (var bitmap = new Bitmap(window.right - window.left, window.bottom - window.top))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            var context = graphics.GetHdc();
            try { Check(PrintWindow(main, context, 2), "未收到可读屏幕图像"); }
            finally { graphics.ReleaseHdc(context); }
            int x = (int)(map.Left + map.Width / 2) - window.left;
            int y = (int)(map.Top + map.Height / 2) - window.top;
            foreach (int offset in new[] { -13, 17 })
            {
                var sample = bitmap.GetPixel(x + offset, y);
                if (sample.G != green || (blue < 0 ? sample.B < 90 || sample.B > 93 : sample.B != blue) || sample.R < 19 || sample.R > 201) return false;
            }
            bitmap.Save(file, ImageFormat.Png);
            return true;
        }
    }
    private static void ObserveArcGisTime(IntPtr desktop, uint target, IntPtr main, string work)
    {
        Action<string> note = message => File.AppendAllText(Path.Combine(work, "observations.txt"), message + Environment.NewLine);
        ExpandArcNode(main, "ArcGIS REST");
        ExpandArcNode(main, "分时影像");
        var whole = Expect(main, "serviceBrowser", "整幅影像", ControlType.TreeItem);
        Select(main, whole, "serviceBrowser");
        var menu = ByName(main, "图层", ControlType.MenuItem);
        Check(menu != null, "图层菜单不可用");
        ClickControl(main, menu);
        note("selected whole image; opened layer menu");
        Until(delegate
        {
            foreach (var window in Windows(desktop, target).OrderBy(handle => handle == main ? 1 : 0))
            {
                var item = ByName(window, "选择参数并添加…", ControlType.MenuItem);
                if (item == null) continue;
                ClickControl(window, item);
                return true;
            }
            return false;
        }, "未找到选择参数并添加命令");
        IntPtr dialog = IntPtr.Zero;
        Until(delegate
        {
            foreach (var window in Windows(desktop, target))
            {
                var title = new StringBuilder(128);
                GetWindowText(window, title, title.Capacity);
                if (title.ToString() == "添加 ArcGIS 图层") { dialog = window; return true; }
            }
            return false;
        }, "正式参数对话框未打开");
        var modes = Expect(dialog, "arcGisRenderMode");
        var instant = Expect(dialog, "arcGisTimeInstant");
        Check(!instant.Current.IsEnabled, "整图缓存不应接受时间参数");
        modes.SetFocus();
        Key(dialog, 0x23); // End：列表最后一项为“按视图动态出图”
        Until(delegate { return instant.Current.IsEnabled; }, "未切换到支持时刻的动态影像方式");
        ((ValuePattern)instant.GetCurrentPattern(ValuePattern.Pattern)).SetValue("2020-01-02T08:00:00+08:00");
        var add = ByName(dialog, "添加到地图", ControlType.Button);
        Check(add != null && add.Current.IsEnabled, "明确时区的时刻未能提交");
        ClickControl(dialog, add);
        note("submitted ISO with explicit UTC+08:00 through native options dialog");
        for (int generation = 1; generation <= 2; generation++)
        {
            Until(delegate
            {
                var state = Expect(main, "mapStatus").Current.Name;
                return state.Contains("地图已完成") && state.Contains("EPSG:3857") && !state.Contains("旧图") &&
                       ExportPixels(main, Path.Combine(work, "frame-" + generation + ".png"), 95, 90 + generation);
            }, "时刻标记或刷新代的屏幕像元不匹配");
            note("matched actual day2 pixels: green=95 blue=" + (90 + generation));
            if (generation == 1) Key(main, 0x74);
        }
        var identify = ByName(main, "识别要素") ?? Find(main, "identifyFeatures");
        if (identify == null)
        {
            var elements = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
            foreach (AutomationElement item in elements)
            {
                if (!Visible(item)) continue;
                var current = item.Current;
                if (current.Name.StartsWith("识别要素") || current.HelpText.StartsWith("识别要素"))
                {
                    identify = item;
                    break;
                }
                note(current.ControlType.ProgrammaticName + " | " + current.AutomationId + " | " + current.Name);
            }
        }
        Check(identify != null, "未见识别要素工具");
        ClickControl(main, identify);
        Thread.Sleep(200);
        var bounds = Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
        ClickAt(main, (int)(bounds.Left + bounds.Width * 0.52), (int)(bounds.Top + bounds.Height * 0.50));
        Until(delegate
        {
            var items = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, Condition.TrueCondition);
            foreach (AutomationElement item in items)
            {
                if (!Visible(item)) continue;
                if (item.Current.Name.Contains("day2")) return true;
                var value = item.GetCurrentPropertyValue(ValuePattern.ValueProperty, true) as string;
                if (value != null && value.Contains("day2")) return true;
            }
            return false;
        }, "结果面板没有显示该时刻的 day2 像元值");
        note("native identify results contain day2");
    }
}
