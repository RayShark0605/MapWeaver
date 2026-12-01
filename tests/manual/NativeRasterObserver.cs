// 仅供安装版栅格核验使用：限定桌面和进程，不切换输入桌面，不发送全局按键或鼠标事件。
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Windows;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private const string SourceName = "分数倍率区域地图";
    private const string Attribution = "地图来源署名：© 区域影像 <档案>";
    private const string DesktopPrefix = "MapWeaverRaster-";
    private delegate bool WindowVisitor(IntPtr window, IntPtr parameter);
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct Startup
    {
        public int size;
        public string reserved, desktop, title;
        public int x, y, width, height, columns, rows, fill, flags;
        public short show, reservedBytes;
        public IntPtr reservedPointer, input, output, error;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct ProcessHandles { public IntPtr process, thread; public uint pid, tid; }
    [StructLayout(LayoutKind.Sequential)]
    private struct NativePoint { public int x, y; }
    [StructLayout(LayoutKind.Sequential)]
    private struct NativeRect { public int left, top, right, bottom; }
    [DllImport("user32", CharSet = CharSet.Unicode, SetLastError = true)] private static extern IntPtr CreateDesktop(string name, IntPtr device, IntPtr mode, int flags, uint access, IntPtr security);
    [DllImport("user32")] private static extern IntPtr OpenInputDesktop(int flags, bool inherit, int access);
    [DllImport("user32")] private static extern bool CloseDesktop(IntPtr desktop);
    [DllImport("user32")] private static extern IntPtr GetThreadDesktop(uint thread);
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern bool GetUserObjectInformation(IntPtr handle, int field, StringBuilder buffer, int size, out int required);
    [DllImport("user32")] private static extern bool EnumDesktopWindows(IntPtr desktop, WindowVisitor visitor, IntPtr parameter);
    [DllImport("user32")] private static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32")] private static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern int GetWindowText(IntPtr window, StringBuilder text, int size);
    [DllImport("user32")] private static extern bool GetWindowRect(IntPtr window, out NativeRect rect);
    [DllImport("user32")] private static extern bool ScreenToClient(IntPtr window, ref NativePoint point);
    [DllImport("user32")] private static extern bool PrintWindow(IntPtr window, IntPtr context, int flags);
    [DllImport("user32")] private static extern bool PostMessage(IntPtr window, uint message, IntPtr first, IntPtr second);
    [DllImport("kernel32")] private static extern uint GetCurrentThreadId();
    [DllImport("kernel32")] private static extern uint WaitForSingleObject(IntPtr handle, uint timeout);
    [DllImport("kernel32")] private static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32")] private static extern bool GetExitCodeProcess(IntPtr process, out uint exitCode);
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool CreateProcess(string program, StringBuilder command, IntPtr processSecurity, IntPtr threadSecurity, bool inherit, int flags, IntPtr environment, string directory, ref Startup startup, out ProcessHandles handles);

    private static void Check(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
    private static string DesktopName(IntPtr desktop)
    {
        var text = new StringBuilder(256);
        int required;
        Check(desktop != IntPtr.Zero && GetUserObjectInformation(desktop, 2, text, text.Capacity * 2, out required), "无法确认桌面身份");
        return text.ToString();
    }
    private static ProcessHandles Start(string program, string[] args, string desktop, string directory)
    {
        var command = new StringBuilder(string.Join(" ", new[] { program }.Concat(args).Select(delegate(string value)
        {
            Check(!value.Contains("\"") && !value.EndsWith("\\"), "无效核验参数");
            return "\"" + value + "\"";
        }).ToArray()));
        var startup = new Startup { size = Marshal.SizeOf(typeof(Startup)), desktop = desktop };
        ProcessHandles handles;
        Check(CreateProcess(program, command, IntPtr.Zero, IntPtr.Zero, false, 0x08000000, IntPtr.Zero, directory, ref startup, out handles), "不能启动隔离核验进程");
        CloseHandle(handles.thread);
        return handles;
    }
    private static IEnumerable<IntPtr> Windows(IntPtr desktop, uint target)
    {
        var result = new List<IntPtr>();
        EnumDesktopWindows(desktop, delegate(IntPtr window, IntPtr unused)
        {
            uint process;
            GetWindowThreadProcessId(window, out process);
            if (process == target && IsWindowVisible(window)) result.Add(window);
            return true;
        }, IntPtr.Zero);
        return result;
    }
    private static void WaitForExit(ProcessHandles handles, uint timeout)
    {
        uint exit;
        Check(WaitForSingleObject(handles.process, timeout) == 0 && GetExitCodeProcess(handles.process, out exit) && exit == 0, "被核验的进程没有正常退出");
    }
    private static void Run(string program, string config, string resources, string work, string scenario)
    {
        if (scenario == "oauth-manual")
        {
            RunVisibleOAuth(program, config, resources, work);
            return;
        }
        string name = DesktopPrefix + Guid.NewGuid().ToString("N");
        IntPtr desktop = CreateDesktop(name, IntPtr.Zero, IntPtr.Zero, 0, 0x01ff, IntPtr.Zero);
        var app = new ProcessHandles();
        var observer = new ProcessHandles();
        try
        {
            IntPtr input = OpenInputDesktop(0, false, 1);
            try { Check(DesktopName(desktop) == name && DesktopName(input) != name, "拒绝在用户输入桌面核验"); }
            finally { if (input != IntPtr.Zero) CloseDesktop(input); }
            app = Start(program, new[] { "--config", config, "--resources", resources, "-platform", "windows" }, name, work);
            observer = Start(Process.GetCurrentProcess().MainModule.FileName, new[] { "--observe", app.pid.ToString(), name, work, scenario }, name, work);
            WaitForExit(observer, scenario == "mixed-four" ? 180000u : 100000u);
        }
        finally
        {
            try
            {
                if (app.process != IntPtr.Zero)
                {
                    foreach (var window in Windows(desktop, app.pid)) PostMessage(window, 0x10, IntPtr.Zero, IntPtr.Zero);
                    WaitForExit(app, 10000);
                }
            }
            finally
            {
                if (app.process != IntPtr.Zero) CloseHandle(app.process);
                if (observer.process != IntPtr.Zero) CloseHandle(observer.process);
                if (desktop != IntPtr.Zero) CloseDesktop(desktop);
            }
        }
    }
    private static void Until(Func<bool> condition, string failure, int timeoutMilliseconds = 10000)
    {
        var timer = Stopwatch.StartNew();
        do
        {
            try { if (condition()) return; }
            catch (ElementNotAvailableException) { }
            Thread.Sleep(120);
        } while (timer.ElapsedMilliseconds < timeoutMilliseconds);
        throw new InvalidOperationException(failure);
    }
    private static int CountJournalRoute(string work, string route)
    {
        try
        {
            int count = 0;
            using (var stream = new FileStream(Path.Combine(work, "requests.jsonl"), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
            using (var reader = new StreamReader(stream))
            {
                for (string line = reader.ReadLine(); line != null; line = reader.ReadLine())
                    if (line.Contains("\"route\": \"" + route + "\"")) count++;
            }
            return count;
        }
        catch (IOException) { return 0; } // 正在追加或尚无首条记录；由上层带超时的观察再次核对。
    }
    private static AutomationElement Find(IntPtr main, string suffix, string name = null, ControlType type = null)
    {
        var root = AutomationElement.FromHandle(main);
        var elements = root.FindAll(TreeScope.Descendants, type == null ? Condition.TrueCondition : new PropertyCondition(AutomationElement.ControlTypeProperty, type));
        foreach (AutomationElement element in elements)
        {
            var item = element.Current;
            if ((item.AutomationId == suffix || item.AutomationId.EndsWith("." + suffix)) && (name == null || item.Name == name)) return element;
        }
        return null;
    }
    private static AutomationElement Expect(IntPtr main, string suffix, string name = null, ControlType type = null)
    {
        AutomationElement element = null;
        Until(delegate { element = Find(main, suffix, name, type); return element != null; }, "未见控件：" + suffix + " " + name);
        return element;
    }
    private static bool Visible(AutomationElement element)
    {
        return element != null && !element.Current.IsOffscreen && !element.Current.BoundingRectangle.IsEmpty && element.Current.BoundingRectangle.Width > 0;
    }
    private static void Select(IntPtr main, AutomationElement item, string tree)
    {
        var box = item.Current.BoundingRectangle;
        Check(!box.IsEmpty && box.Width > 0, "目标树项不可见");
        var point = new NativePoint { x = (int)(box.Left + box.Width / 2), y = (int)(box.Top + box.Height / 2) };
        Check(ScreenToClient(main, ref point), "无法定位树项");
        var location = new IntPtr((point.y << 16) | (point.x & 65535));
        PostMessage(main, 0x200, IntPtr.Zero, location);
        PostMessage(main, 0x201, new IntPtr(1), location);
        PostMessage(main, 0x202, IntPtr.Zero, location);
        Thread.Sleep(120);
        object pattern;
        if (item.TryGetCurrentPattern(SelectionItemPattern.Pattern, out pattern)) ((SelectionItemPattern)pattern).Select();
        Expect(main, tree, null, ControlType.Tree).SetFocus();
    }
    private static void Key(IntPtr main, int code)
    {
        bool enter = code == 13;
        PostMessage(main, 0x100, new IntPtr(code), new IntPtr(enter ? 0x001C0001 : 1));
        PostMessage(main, 0x101, new IntPtr(code), new IntPtr(enter ? 0xC01C0001L : 0xC0000001L));
    }
    private static bool Capture(IntPtr main, Rect map, string file, int blue)
    {
        NativeRect window;
        Check(GetWindowRect(main, out window), "无法读取窗口范围");
        using (var bitmap = new Bitmap(window.right - window.left, window.bottom - window.top))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            var context = graphics.GetHdc();
            try { Check(PrintWindow(main, context, 2), "无法读取独立窗口显示"); }
            finally { graphics.ReleaseHdc(context); }
            int x = (int)(map.Left + map.Width / 2) - window.left;
            int y = (int)(map.Top + map.Height / 2) - window.top;
            for (int row = 0; row < 2; row++)
            {
                for (int column = 0; column < 2; column++)
                {
                    var pixel = bitmap.GetPixel(x + (column == 0 ? -24 : 24), y + (row == 0 ? -24 : 24));
                    if (pixel.R != (column == 0 ? 28 : 130) || pixel.G != (row == 0 ? 65 : 165) || pixel.B != blue) return false;
                }
            }
            bitmap.Save(file, ImageFormat.Png);
            return true;
        }
    }
    private static void Observe(uint target, string desktopName, string work, string scenario)
    {
        IntPtr desktop = GetThreadDesktop(GetCurrentThreadId());
        Check(DesktopName(desktop) == desktopName && (scenario == "oauth-manual" ? desktopName.Equals("Default", StringComparison.OrdinalIgnoreCase) : desktopName.StartsWith(DesktopPrefix)), "观察器不在所选核验桌面");
        IntPtr main = IntPtr.Zero;
        Until(delegate
        {
            foreach (var window in Windows(desktop, target))
            {
                var title = new StringBuilder(256);
                GetWindowText(window, title, title.Capacity);
                if (title.ToString().StartsWith("MapWeaver")) { main = window; return true; }
            }
            return false;
        }, "未发现实际安装版窗口");
        if (scenario == "oauth-preflight" || scenario == "arcgis-oauth" || scenario == "oauth-manual" || scenario == "oauth-stored" || scenario == "oauth-reopen")
        {
            ObserveOAuth(desktop, target, main, work, scenario);
            return;
        }
        if (scenario == "wms-dpi" || scenario == "arcgis-dpi")
        {
            ObserveServiceDpi(desktop, target, main, work, scenario == "arcgis-dpi");
            return;
        }
        if (scenario == "image-quality" || scenario == "tiff-quality")
        {
            ObserveImageQuality(desktop, target, main, work, scenario == "tiff-quality");
            return;
        }
        if (scenario == "webp-preview")
        {
            ObserveWebp(main, work);
            return;
        }
        if (scenario == "png-sdr")
        {
            ObservePngSdr(main, work);
            return;
        }
        if (scenario == "apng-default")
        {
            ObserveApng(main, work);
            return;
        }
        if (scenario == "mixed-crs")
        {
            ObserveMixedCrs(desktop, target, main, work);
            return;
        }
        if (scenario == "wmts-templates")
        {
            ObserveWmtsTemplates(desktop, target, main, work);
            return;
        }
        if (scenario == "mixed-four")
        {
            ObserveMixedServices(desktop, target, main, work);
            return;
        }
        if (scenario == "wms-vendor")
        {
            ObserveWmsVendor(desktop, target, main, work);
            return;
        }
        if (scenario == "signed-image")
        {
            ObserveSignedImage(desktop, target, main, work);
            return;
        }
        if (scenario == "gif-bmp")
        {
            ObserveGifBmp(main, work);
            return;
        }
        if (scenario == "icc-map" || scenario == "png-icc")
        {
            ObserveIcc(main, work, scenario == "png-icc");
            return;
        }
        if (scenario == "jpeg-icc")
        {
            ObserveJpegProfile(main, work);
            return;
        }
        if (scenario == "gtiff-grid")
        {
            ObserveGtiff(main, work);
            return;
        }
        if (scenario == "arcgis-time")
        {
            ObserveArcGisTime(desktop, target, main, work);
            return;
        }
        var group = Expect(main, "serviceBrowser", "XYZ", ControlType.TreeItem);
        var expand = (ExpandCollapsePattern)group.GetCurrentPattern(ExpandCollapsePattern.Pattern);
        if (expand.Current.ExpandCollapseState == ExpandCollapseState.Collapsed) expand.Expand();
        var leaf = Expect(main, "serviceBrowser", SourceName, ControlType.TreeItem);
        Check(!Visible(Find(main, "mapAttribution")) && !File.Exists(Path.Combine(work, "requests.jsonl")), "保存连接就显示了署名或读了地图");
        Select(main, leaf, "serviceBrowser");
        Key(main, 13);
        Expect(main, "mapLayers", SourceName, ControlType.TreeItem);
        for (int generation = 1; generation <= 2; generation++)
        {
            Until(delegate
            {
                var state = Expect(main, "mapStatus").Current.Name;
                return state.Contains("地图已完成") && state.Contains("EPSG:32650") && !state.Contains("旧图");
            }, "未见当前 UTM 地图");
            var map = Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
            Until(delegate { return Capture(main, map, Path.Combine(work, "frame-" + generation + ".png"), 90 + generation); }, "四象限颜色或刷新代不匹配");
            var label = Expect(main, "mapAttribution", Attribution);
            var box = label.Current.BoundingRectangle;
            double right = map.Right - box.Right, bottom = map.Bottom - box.Bottom;
            Check(Visible(label) && map.Contains(box) && right > 0 && right <= 18 && bottom > 0 && bottom <= 18, "来源署名不在画布右下角");
            File.AppendAllText(Path.Combine(work, "observations.txt"), "generation=" + generation + " blue=" + (90 + generation) + " right=" + right + " bottom=" + bottom + Environment.NewLine);
            if (generation == 1) Key(main, 0x74);
        }
        Select(main, Expect(main, "mapLayers", SourceName, ControlType.TreeItem), "mapLayers");
        Key(main, 0x2E);
        Until(delegate { return Find(main, "mapLayers", SourceName, ControlType.TreeItem) == null && !Visible(Find(main, "mapAttribution")); }, "移除图层后署名仍然存在");
    }
    [MTAThread]
    public static int Main(string[] args)
    {
        if (args.Length != 5 || !new[] {"arcgis-time", "xyz-fractional", "wms-dpi", "arcgis-dpi", "image-quality", "webp-preview", "apng-default", "gif-bmp", "icc-map", "png-icc", "jpeg-icc", "mixed-four", "wms-vendor", "signed-image", "gtiff-grid", "tiff-quality", "png-sdr", "mixed-crs", "wmts-templates", "oauth-preflight", "arcgis-oauth", "oauth-manual", "oauth-stored", "oauth-reopen"}.Contains(args[4])) return 2;
        try
        {
            if (args[0] == "--observe") Observe(uint.Parse(args[1]), args[2], args[3], args[4]);
            else Run(args[0], args[1], args[2], args[3], args[4]);
            return 0;
        }
        catch (Exception error)
        {
            File.AppendAllText(Path.Combine(args[3], "observation-errors.txt"), error.ToString() + Environment.NewLine);
            return 1;
        }
    }
}
