// 只查被核验的 MapWeaver 进程。真实系统浏览器由产品打开一次，观察器不读取或操作浏览器。
using System;
using System.IO;
using System.Linq;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private const string OAuthMap = "浏览器授权地图";
    [DllImport("user32")] private static extern bool SetForegroundWindow(IntPtr window);
    // 仅在操作者选择人工核验后运行。限定在本会话的普通输入桌面，不解锁、不切换桌面。
    private static void RunVisibleOAuth(string program, string config, string resources, string work)
    {
        var desktop = OpenInputDesktop(0, false, 0x41); // READOBJECTS | ENUMERATE
        var app = new ProcessHandles();
        var worker = new ProcessHandles();
        try
        {
            string name = DesktopName(desktop);
            Check(name.Equals("Default", StringComparison.OrdinalIgnoreCase) && DesktopName(GetThreadDesktop(GetCurrentThreadId())) == name, "请在当前 Windows 普通桌面准备人工核验");
            string station = "winsta0\\" + name;
            app = Start(program, new[] {"--config", config, "--resources", resources, "-platform", "windows"}, station, work);
            worker = Start(Process.GetCurrentProcess().MainModule.FileName, new[] {"--observe", app.pid.ToString(), name, work, "oauth-manual"}, station, work);
            WaitForExit(worker, 1040000);
        }
        finally
        {
            try
            {
                if (app.process != IntPtr.Zero)
                {
                    foreach (var handle in Windows(desktop, app.pid)) PostMessage(handle, 0x10, IntPtr.Zero, IntPtr.Zero);
                    WaitForExit(app, 10000);
                }
            }
            finally
            {
                if (app.process != IntPtr.Zero) CloseHandle(app.process);
                if (worker.process != IntPtr.Zero) CloseHandle(worker.process);
                if (desktop != IntPtr.Zero) CloseDesktop(desktop);
            }
        }
    }
    private static void NoteOAuth(string work, string text)
    {
        File.AppendAllText(Path.Combine(work, "observations.txt"), text + Environment.NewLine);
    }
    private static IntPtr FindWindowTitled(IntPtr desktop, uint target, string title)
    {
        foreach (var handle in Windows(desktop, target))
        {
            var name = new StringBuilder(252);
            GetWindowText(handle, name, name.Capacity);
            if (name.ToString() == title) return handle;
        }
        return IntPtr.Zero;
    }
    private static IntPtr ExpectDialog(IntPtr desktop, uint target, string title)
    {
        IntPtr result = IntPtr.Zero;
        Until(delegate { result = FindWindowTitled(desktop, target, title); return result != IntPtr.Zero; }, "未见产品对话框：" + title);
        return result;
    }
    private static void PopupCommand(IntPtr desktop, uint target, IntPtr main, string title)
    {
        Until(delegate
        {
            foreach (var window in Windows(desktop, target).OrderBy(handle => handle == main ? 1 : 0))
            {
                var item = ByName(window, title, ControlType.MenuItem);
                if (item == null || !item.Current.IsEnabled) continue;
                ClickControl(window, item);
                return true;
            }
            return false;
        }, "未见菜单命令：" + title);
    }
    private static void OAuthRoad(IntPtr main, string name)
    {
        ExpandArcNode(main, "ArcGIS REST");
        ExpandArcNode(main, name);
        // QTreeView 的尚未 materialize 的子层也能通过普通向右键展开；回车在此层会直接添加组。
        Select(main, Expect(main, "serviceBrowser", "交通", ControlType.TreeItem), "serviceBrowser");
        Key(main, 0x27);
        Select(main, Expect(main, "serviceBrowser", "道路", ControlType.TreeItem), "serviceBrowser");
        Key(main, 13);
    }
    private static void ExpectOAuthFrame(IntPtr main, string work, int number, int green)
    {
        Until(delegate
        {
            var status = Expect(main, "mapStatus").Current.Name;
            return status.Contains("地图已完成") && status.Contains("EPSG:3857") && !status.Contains("旧图") &&
                   ExportPixels(main, Path.Combine(work, "frame-" + number + ".png"), green, 90 + (number % 4));
        }, "实际窗口没有显示指定授权代的地图像元：" + number);
        NoteOAuth(work, "actual map pixels: green=" + green + " blue=" + (90 + number % 4));
    }
    private static void RefreshOAuthMap(IntPtr main, string work)
    {
        Thread.Sleep(16200);
        AutomationElement refresh = null;
        var controls = AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants, new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.Button));
        foreach (AutomationElement control in controls)
        {
            if (Visible(control) && (control.Current.Name.StartsWith("刷新地图") || control.Current.HelpText.StartsWith("刷新地图")))
            {
                refresh = control;
                break;
            }
        }
        Check(refresh != null && refresh.Current.IsEnabled, "未找到可用的刷新地图工具按钮");
        ClickControl(main, refresh);
        NoteOAuth(work, "targeted a single click on enabled refresh-map button");
        ExpectOAuthFrame(main, work, 2, 85);
    }
    private static void ObserveOAuth(IntPtr desktop, uint target, IntPtr main, string work, string scenario)
    {
        if (scenario == "oauth-stored")
        {
            OAuthRoad(main, OAuthMap);
            ExpectOAuthFrame(main, work, 1, 60);
            RefreshOAuthMap(main, work);
            return;
        }
        if (scenario == "oauth-reopen")
        {
            OAuthRoad(main, OAuthMap);
            ExpectOAuthFrame(main, work, 3, 110);
            return;
        }
        ExpandArcNode(main, "ArcGIS REST");
        Select(main, Expect(main, "serviceBrowser", OAuthMap, ControlType.TreeItem), "serviceBrowser");
        var layers = ByName(main, "图层", ControlType.MenuItem);
        Check(layers != null, "图层菜单不可用");
        ClickControl(main, layers);
        PopupCommand(desktop, target, main, "数据源");
        PopupCommand(desktop, target, main, "编辑连接…");
        var editor = ExpectDialog(desktop, target, "编辑连接");
        var configure = Expect(editor, "connectionArcGisLogin");
        Check(configure.Current.IsEnabled, "编辑器的 ArcGIS 登录入口不可用");
        configure.SetFocus();
        Until(delegate { return configure.Current.HasKeyboardFocus; }, "ArcGIS 登录按钮未取得焦点");
        Key(editor, 0x20);
        var login = ExpectDialog(desktop, target, "ArcGIS 令牌登录");
        var field = Expect(login, "oauthClientId");
        Check(((ValuePattern)field.GetCurrentPattern(ValuePattern.Pattern)).Current.Value == "installed-public-client", "部署方登记未回填");
        var button = ByName(login, "用系统浏览器登录", ControlType.Button);
        Check(button != null && button.Current.IsEnabled, "浏览器登录按钮不可用");
        Check(!Visible(Find(login, "arcLoginSecret")) && !Visible(Find(login, "arcLoginUser")), "浏览器授权错误显示了密码输入框");
        NoteOAuth(work, "native OAuth dialog: public registration restored, no password field, enabled browser action");
        if (scenario == "oauth-preflight")
        {
            Key(login, 27);
            Until(delegate { return FindWindowTitled(desktop, target, "ArcGIS 令牌登录") == IntPtr.Zero; }, "预检未关闭登录框");
            Key(editor, 27);
            Until(delegate { return FindWindowTitled(desktop, target, "编辑连接") == IntPtr.Zero; }, "预检未退出编辑器");
            OAuthRoad(main, "匿名渲染预检");
            ExpectOAuthFrame(main, work, 1, 70);
            return;
        }
        if (scenario == "oauth-manual")
        {
            SetForegroundWindow(login);
            File.WriteAllText(Path.Combine(work, "manual-ready.txt"), "Waiting for a physical user click; no automated login input.");
            bool dispatched = false;
            Until(delegate
            {
                if (FindWindowTitled(desktop, target, "ArcGIS 令牌登录") == IntPtr.Zero) return true;
                if (!dispatched && ByName(login, "请在外部浏览器完成授权；正在等待回传和换码，可取消。") != null)
                {
                    dispatched = true;
                    NoteOAuth(work, "product reported browser dispatch; waiting for callback");
                }
                Check(ByName(login, "未能请求打开系统浏览器，登录已取消") == null, "产品报告系统浏览器分派失败，未重试");
                return false;
            }, "等候人工登录超时；未代用户点击也未重试", 900000);
            // 取消登录也会关闭对话框；没有发行方验过 S256 就不能保存为已登录。
            Until(delegate { return CountJournalRoute(work, "/oauth-observed/validated-proof") == 1; }, "登录对话框关闭，但无换码回执；没有继续提交", 2000);
        }
        else
        {
            // 每个明确选择的非输入桌面运行只提交一次。绝不访问默认浏览器进程。
            button.SetFocus();
            Until(delegate { return button.Current.HasKeyboardFocus; }, "登录按钮未取得焦点；未分派浏览器");
            using (new FileStream(Path.Combine(work, "default-browser-requested.once"), FileMode.CreateNew, FileAccess.Write, FileShare.None)) { }
            Key(login, 0x20);
            Until(delegate { return FindWindowTitled(desktop, target, "ArcGIS 令牌登录") == IntPtr.Zero; }, "唯一一次默认浏览器请求后，登录未在期限内完成", 40000);
        }
        var save = ByName(editor, "保存更改", ControlType.Button);
        Check(save != null && save.Current.IsEnabled, "授权后不能保存连接");
        save.SetFocus();
        Until(delegate { return save.Current.HasKeyboardFocus; }, "保存更改按钮未取得焦点");
        Key(editor, 0x20);
        Until(delegate { return FindWindowTitled(desktop, target, "编辑连接") == IntPtr.Zero; }, "授权连接未保存");
        OAuthRoad(main, OAuthMap);
        ExpectOAuthFrame(main, work, 1, 60);
        RefreshOAuthMap(main, work);
    }
}
