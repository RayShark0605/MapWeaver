// 只读指定的安装版窗口表面，不能将请求已发出当作图像已显示。
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private static bool VendorColor(Color color, int red, int green, int blue, int tolerance)
    {
        return Math.Abs(color.R-red)<=tolerance && Math.Abs(color.G-green)<=tolerance && Math.Abs(color.B-blue)<=tolerance;
    }

    private static string VendorRgb(Color sample)
    {
        return sample.R+","+sample.G+","+sample.B;
    }

    private static void VendorFrame(IntPtr main, string work, bool jpeg)
    {
        string stage=jpeg?"jpeg":"png";
        Until(delegate
        {
            var status=Expect(main,"mapStatus").Current.Name;
            if (!status.Contains("地图已完成") || status.Contains("旧图")) return false;
            var area=Expect(main,"mapArea",null,ControlType.Group).Current.BoundingRectangle;
            NativeRect window;
            Check(GetWindowRect(main,out window),"没有 WMS 测试窗口边界");
            using(var bitmap=new Bitmap(window.right-window.left,window.bottom-window.top))
            using(var graphics=Graphics.FromImage(bitmap))
            {
                var context=graphics.GetHdc();
                try { Check(PrintWindow(main,context,2),"没有 WMS 窗口图像"); }
                finally { graphics.ReleaseHdc(context); }
                int y=(int)(area.Top+area.Height*.5)-window.top;
                Color left=bitmap.GetPixel((int)(area.Left+area.Width*.30)-window.left,y);
                Color right=bitmap.GetPixel((int)(area.Left+area.Width*.70)-window.left,y);
                string samples=VendorRgb(left)+"|"+VendorRgb(right);
                // PNG 右区是 (188,62,109,128)，在正式白底上线性合成而非不透明粉色或对 sRGB 字节直接取平均。
                if (!(jpeg ? VendorColor(left,184,56,45,5) && VendorColor(right,44,161,93,5) : VendorColor(left,30,121,183,1) && VendorColor(right,225,191,200,1)))
                    return false;
                bitmap.Save(Path.Combine(work,"wms-vendor-"+stage+".png"),ImageFormat.Png);
                File.AppendAllText(Path.Combine(work,"wms-vendor-pixels.txt"),stage+"="+samples+Environment.NewLine);
                return true;
            }
        },"未从正式窗口看到所选格式对应的地图："+stage,15000);
    }

    private static void ObserveWmsVendor(IntPtr desktop, uint target, IntPtr main, string work)
    {
        ExpandArcNode(main,"WMS/WMTS");
        ExpandArcNode(main,"混合格式地图");
        AutomationElement leaf=null;
        Until(delegate
        {
            leaf=Find(main,"serviceBrowser","格式图",ControlType.TreeItem);
            if (Visible(leaf)) return true;
            var parent=Find(main,"serviceBrowser","Format layers",ControlType.TreeItem);
            if (Visible(parent))
            {
                Select(main,parent,"serviceBrowser");
                Key(main,0x27);
            }
            return false;
        },"未出现真实服务声明的格式图层");
        Select(main,leaf,"serviceBrowser");
        ClickControl(main,ByName(main,"图层",ControlType.MenuItem));
        PopupCommand(desktop,target,main,"选择参数并添加…");
        var dialog=ExpectDialog(desktop,target,"添加 WMS 图层");
        // 正式参数窗会压缩只有一项的选择，用可见 QLabel 直接显示服务的原始 FORMAT。
        // 若布局显示组合框，也须读取其当前值，不能以控件存在代替选中这项。
        const string format="image/vnd.jpeg-png";
        Until(delegate
        {
            if (Visible(ByName(dialog,format))) return true;
            var choices=Find(dialog,"layerFormat",null,ControlType.ComboBox);
            if (!Visible(choices)) return false;
            var value=choices.GetCurrentPropertyValue(ValuePattern.ValueProperty,true) as string;
            if (value==format) return true;
            object selection;
            return choices.TryGetCurrentPattern(SelectionPattern.Pattern,out selection) && ((SelectionPattern)selection).Current.GetSelection().Any(item=>item.Current.Name==format);
        },"未见已声明的 WMS 图像格式："+format);
        var add=ByName(dialog,"添加",ControlType.Button);
        Check(add!=null && add.Current.IsEnabled,"WMS 专用格式在真实选择器中不可添加");
        ClickControl(dialog,add);
        VendorFrame(main,work,false);
        Check(CountJournalRoute(work,"/wms-format-fixture/mixed/map")==1,"首个 PNG 未对应一次实际出图");
        var controls=AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants,Condition.TrueCondition);
        var refresh=controls.Cast<AutomationElement>().FirstOrDefault(item=>Visible(item) && item.Current.IsEnabled && (item.Current.Name.StartsWith("刷新地图") || item.Current.HelpText.StartsWith("刷新地图")));
        Check(Visible(refresh) && refresh.Current.IsEnabled,"没有可操作的刷新按钮");
        ClickControl(main,refresh);
        VendorFrame(main,work,true);
        Check(CountJournalRoute(work,"/wms-format-fixture/mixed/map")==2,"同一实例刷新没有独立获取 JPEG");
    }
}
