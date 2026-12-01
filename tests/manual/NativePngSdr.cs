// 同样的 PNG 编码样本仅改变 cICP，一个正式窗口、同一图层、一次刷新；不读取工作台内部像素。
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private static bool PngSdrClose(Color sample,int red,int green,int blue)
    {
        return Math.Abs(sample.R-red)<=1 && Math.Abs(sample.G-green)<=1 && Math.Abs(sample.B-blue)<=1;
    }

    private static void PngSdrFrame(IntPtr main,string work,bool tagged)
    {
        string label=tagged?"p3":"untagged";
        Until(delegate
        {
            var status=Expect(main,"mapStatus").Current.Name;
            if (!status.Contains("地图已完成") || status.Contains("旧图")) return false;
            var canvas=Expect(main,"mapArea",null,ControlType.Group).Current.BoundingRectangle;
            NativeRect bounds;
            Check(GetWindowRect(main,out bounds),"不能读取 PNG SDR 专用窗口边界");
            using(var bitmap=new Bitmap(bounds.right-bounds.left,bounds.bottom-bounds.top))
            using(var graphics=Graphics.FromImage(bitmap))
            {
                var dc=graphics.GetHdc();
                try { Check(PrintWindow(main,dc,2),"不能读取 PNG SDR 专用窗口表面"); }
                finally { graphics.ReleaseHdc(dc); }
                int y=(int)(canvas.Top+canvas.Height*.5)-bounds.top;
                Color left=bitmap.GetPixel((int)(canvas.Left+canvas.Width*.32)-bounds.left,y);
                Color right=bitmap.GetPixel((int)(canvas.Left+canvas.Width*.68)-bounds.left,y);
                if (!(tagged?PngSdrClose(left,141,0,0) && PngSdrClose(right,38,162,39):PngSdrClose(left,128,0,0) && PngSdrClose(right,80,160,60))) return false;
                string samples=left.R+","+left.G+","+left.B+"|"+right.R+","+right.G+","+right.B;
                File.AppendAllText(Path.Combine(work,"png-sdr-screen.txt"),label+"="+samples+Environment.NewLine);
                bitmap.Save(Path.Combine(work,"png-sdr-"+label+".png"),ImageFormat.Png);
                return true;
            }
        },"没有从正式窗口读到 PNG 色彩声明对应的像元："+label,15000);
    }

    private static void ObservePngSdr(IntPtr main,string work)
    {
        const string path="/png-sdr-fixture/native/0/0/0.png";
        ExpandArcNode(main,"XYZ");
        var source=Expect(main,"serviceBrowser","PNG 声明色彩",ControlType.TreeItem);
        Select(main,source,"serviceBrowser");
        Key(main,13);
        PngSdrFrame(main,work,true);
        Check(CountJournalRoute(work,path)==1,"已标记 PNG 首图没有独立的物理请求");
        var controls=AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants,Condition.TrueCondition);
        var refresh=controls.Cast<AutomationElement>().FirstOrDefault(item=>Visible(item) && item.Current.IsEnabled && (item.Current.Name.StartsWith("刷新地图") || item.Current.HelpText.StartsWith("刷新地图")));
        Check(refresh!=null,"PNG SDR 窗口没有可用刷新按钮");
        ClickControl(main,refresh);
        PngSdrFrame(main,work,false);
        Check(CountJournalRoute(work,path)==2,"去除颜色声明后未从同一实例获取新像元");
    }
}
