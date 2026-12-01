// 独立的原生窗口观察，不打开系统浏览器或使用用户日常配置。
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private const string SignedConnectionName = "签名图像目录";
    private const string SignedLayerName = "签名出图示例";
    private const string SignedExportRoute = "/signed-image-fixture/native/rest/services/Atlas/MapServer/export";
    private const string SignedPictureRoute = "/signed-image-fixture/native/allowed/map.png";

    private static void SignedNote(string work, string text)
    {
        File.AppendAllText(Path.Combine(work, "signed-observations.txt"), text + Environment.NewLine);
    }

    private static void SignedOpenChild(IntPtr main, string parent, string child)
    {
        if (!Visible(Find(main, "serviceBrowser", child, ControlType.TreeItem)))
        {
            ExpandArcNode(main, parent);
        }
        Until(delegate { return Visible(Find(main, "serviceBrowser", child, ControlType.TreeItem)); },
              "未见签名地图目录的子节点：" + child);
    }

    private static void SignedAddWhole(IntPtr main, string work)
    {
        SignedOpenChild(main, "ArcGIS REST", SignedConnectionName);
        SignedOpenChild(main, SignedConnectionName, "Atlas");
        SignedOpenChild(main, "Atlas", "整张地图");
        Select(main, Expect(main, "serviceBrowser", "整张地图", ControlType.TreeItem), "serviceBrowser");
        Key(main, 13);
        Until(delegate { return Visible(Find(main, "mapLayers", SignedLayerName, ControlType.TreeItem)); }, "未添加真实的 Atlas 整图");
        SignedNote(work, "已从服务目录的 Atlas 加入整张地图");
    }

    private static bool SignedScreen(IntPtr main, string work, string label, Color expected)
    {
        var area = Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
        NativeRect window;
        Check(GetWindowRect(main, out window), "未取得签名图像窗口范围");
        using (var bitmap = new Bitmap(window.right - window.left, window.bottom - window.top))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            var context = graphics.GetHdc();
            try { Check(PrintWindow(main, context, 2), "不能读取实际窗口画面"); }
            finally { graphics.ReleaseHdc(context); }
            foreach (double column in new[] { .25, .5, .75 })
            {
                foreach (double row in new[] { .25, .5, .75 })
                {
                    var sample = bitmap.GetPixel((int)(area.Left + area.Width * column) - window.left, (int)(area.Top + area.Height * row) - window.top);
                    if (!expected.IsEmpty && (sample.R != expected.R || sample.G != expected.G || sample.B != expected.B)) return false;
                }
            }
            bitmap.Save(Path.Combine(work, "signed-" + label + ".png"), ImageFormat.Png);
            return true;
        }
    }

    private static void SignedFrame(IntPtr main, string work, string stage, Color color, int exports, int images)
    {
        Until(delegate
        {
            string status = Expect(main, "mapStatus").Current.Name;
            return status.Contains("地图已完成") && !status.Contains("旧图") && CountJournalRoute(work, SignedExportRoute) == exports &&
                   CountJournalRoute(work, SignedPictureRoute) == images && SignedScreen(main, work, stage, color);
        }, "签名图像未出现在正式自身窗口：" + stage, 16000);
        File.AppendAllText(Path.Combine(work, "signed-screen.txt"), stage + "=" + color.R + "," + color.G + "," + color.B + Environment.NewLine);
    }

    private static void SignedEditScope(IntPtr desktop, uint process, IntPtr main, string work)
    {
        var entry = Expect(main, "serviceBrowser", SignedConnectionName, ControlType.TreeItem);
        Select(main, entry, "serviceBrowser");
        ClickControl(main, ByName(main, "图层", ControlType.MenuItem));
        PopupCommand(desktop, process, main, "数据源");
        PopupCommand(desktop, process, main, "编辑连接…");
        var editor = ExpectDialog(desktop, process, "编辑连接");
        var targets = Expect(editor, "arcSignedImageTargets");
        Check(Visible(targets) && targets.Current.IsEnabled, "当前 ArcGIS 连接没有可编辑的签名图像目标范围");
        string scope = File.ReadAllText(Path.Combine(work, "signed-target.txt"), Encoding.ASCII);
        Check(scope.StartsWith("https://localhost:") && scope.EndsWith("/signed-image-fixture/native/allowed") && !scope.Contains("?"), "观察输入不是本次隔离非秘密路径");
        object pattern;
        if (targets.TryGetCurrentPattern(ValuePattern.Pattern, out pattern) && !((ValuePattern)pattern).Current.IsReadOnly)
        {
            Check(String.IsNullOrEmpty(((ValuePattern)pattern).Current.Value), "默认不应预先授权测试 CDN");
            ((ValuePattern)pattern).SetValue(scope);
        }
        else
        {
            // QPlainTextEdit 的某些原生辅助桥只提供 Document/TextPattern；只向已选中的本窗口发送字符。
            ClickControl(editor, targets);
            targets.SetFocus();
            foreach (char character in scope) PostMessage(editor, 0x102, new IntPtr(character), new IntPtr(1));
        }
        var save = ByName(editor, "保存更改", ControlType.Button);
        Check(Visible(save) && save.Current.IsEnabled, "明确的路径不能保存");
        ClickControl(editor, save);
        Until(delegate
        {
            if (FindWindowTitled(desktop, process, "编辑连接") != IntPtr.Zero) return false;
            string data = File.ReadAllText(Path.Combine(work, "connections.json"));
            return data.Contains("signedImageTargets") && data.Contains(scope);
        }, "实际编辑器没有把额外目标写回专用连接目录");
        SignedNote(work, "经实际连接编辑器保存了一个 HTTPS 路径根，没有签名查询");
    }

    private static void ObserveSignedImage(IntPtr desktop, uint process, IntPtr main, string work)
    {
        SignedAddWhole(main, work);
        Until(delegate
        {
            return Expect(main, "mapStatus").Current.Name.Contains("地图更新失败") && CountJournalRoute(work, SignedExportRoute) == 1 &&
                   CountJournalRoute(work, SignedPictureRoute) == 0 && SignedScreen(main, work, "denied", Color.Empty);
        }, "保存连接跳转至另一原点后，本应在下载图像前明确失败");
        File.AppendAllText(Path.Combine(work, "signed-screen.txt"), "denied=1,0" + Environment.NewLine);
        var failedLayer = Expect(main, "mapLayers", SignedLayerName, ControlType.TreeItem);
        Select(main, failedLayer, "mapLayers");
        Key(main, 0x2e);
        Until(delegate { return !Visible(Find(main, "mapLayers", SignedLayerName, ControlType.TreeItem)); }, "未能移除仍绑定旧授权的图层");
        SignedEditScope(desktop, process, main, work);
        SignedAddWhole(main, work);
        SignedFrame(main, work, "allowed", Color.FromArgb(63, 157, 93), 2, 1);
        MixTool(main, "刷新地图");
        SignedFrame(main, work, "refreshed", Color.FromArgb(34, 113, 167), 3, 2);
    }
}
