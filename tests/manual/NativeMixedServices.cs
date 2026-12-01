// 只作用于本次正式 MapWeaver 在非输入桌面创建的窗口。本程序不访问默认浏览器或日用 profile。
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private const string MixRoot = "/mixed-fixture";
    private const string MixArc = "/mixed-fixture/arc/rest/services/Mixed/MapServer";
    private static readonly int MixBlue = 0x20486c, MixYellow = 0xf0c03f, MixGreen = 0x43a661, MixRed = 0xc5345c, MixOrange = 0xe26736;
    private static void MixNote(string work, string message)
    {
        File.AppendAllText(Path.Combine(work, "observations.txt"), DateTime.UtcNow.ToString("HH:mm:ss")+" "+message + Environment.NewLine);
    }
    private static int MixRgb(Bitmap bitmap, int x, int y)
    {
        return bitmap.GetPixel(x, y).ToArgb() & 0xffffff;
    }
    private static bool MixKnown(int rgb)
    {
        // 地图中线可能正好通过重采样过的上下颜色交界；只用色度辨认图案范围，
        // 不将交界的中间色误作白底。五个内部检查点仍须逐一精确匹配常量 RGB。
        int red=(rgb>>16)&255,green=(rgb>>8)&255,blue=rgb&255;
        return Math.Max(red,Math.Max(green,blue))-Math.Min(red,Math.Min(green,blue))>18;
    }
    private static Rectangle MixRead(IntPtr main, string file, int[] wanted)
    {
        var map=Expect(main, "mapArea", null, ControlType.Group).Current.BoundingRectangle;
        NativeRect whole;
        Check(GetWindowRect(main,out whole),"无法读取混合地图窗口");
        using (var bitmap=new Bitmap(whole.right-whole.left,whole.bottom-whole.top))
        using (var graphics=Graphics.FromImage(bitmap))
        {
            var context=graphics.GetHdc();
            try { Check(PrintWindow(main,context,2),"未得到实际地图窗口表面"); }
            finally { graphics.ReleaseHdc(context); }
            int x=(int)(map.Left+map.Width*.5)-whole.left, y=(int)(map.Top+map.Height*.5)-whole.top;
            if (!MixKnown(MixRgb(bitmap,x,y))) return Rectangle.Empty;
            int xmin=(int)Math.Ceiling(map.Left)-whole.left, xmax=(int)Math.Floor(map.Right)-whole.left-1;
            int ymin=(int)Math.Ceiling(map.Top)-whole.top, ymax=(int)Math.Floor(map.Bottom)-whole.top-1;
            int left=xmin,right=xmax,top=ymin,bottom=ymax;
            while(left<x && !MixKnown(MixRgb(bitmap,left,y))) left++;
            while(right>x && !MixKnown(MixRgb(bitmap,right,y))) right--;
            while(top<y && !MixKnown(MixRgb(bitmap,x,top))) top++;
            while(bottom>y && !MixKnown(MixRgb(bitmap,x,bottom))) bottom--;
            int width=right-left+1,height=bottom-top+1;
            if (width<16 || height<12) return Rectangle.Empty;
            if (wanted!=null)
            {
                // 蓝色基底、仅 WMTS、仅 ArcGIS、WMS/WMTS 交叠、WMS/ArcGIS 交叠。
                double[] xs={.12,.20,.79,.34,.69},ys={.77,.25,.25,.46,.46};
                for(int i=0;i<wanted.Length;i++)
                    if (MixRgb(bitmap,left+(int)(width*xs[i]),top+(int)(height*ys[i]))!=wanted[i])
                    {
                        if(file!=null && !File.Exists(file+".mismatch.png"))
                        {
                            bitmap.Save(file+".mismatch.png",ImageFormat.Png);
                            File.WriteAllText(file+".mismatch.txt","area "+left+","+top+" "+width+"x"+height+"; pixels "+string.Join(",",
                                Enumerable.Range(0,wanted.Length).Select(index=>MixRgb(bitmap,left+(int)(width*xs[index]),top+(int)(height*ys[index])).ToString("X6")).ToArray()));
                        }
                        return Rectangle.Empty;
                    }
            }
            if(file!=null) bitmap.Save(file,ImageFormat.Png);
            return new Rectangle(left+whole.left,top+whole.top,width,height);
        }
    }
    private static Rectangle MixWaitFrame(IntPtr main,string work,string stage,int[] wanted,bool partial=false)
    {
        Rectangle chart=Rectangle.Empty;
        try
        {
            Until(delegate
            {
                var label=Expect(main,"mapStatus").Current.Name;
                if (partial ? (!label.Contains("部分") && !Visible(Find(main,"mapRetry"))) : (!label.Contains("地图已完成") || label.Contains("旧图")))return false;
                chart=MixRead(main,Path.Combine(work,stage+".png"),wanted);
                return !chart.IsEmpty;
            },"四源实际像元或工作台状态不匹配："+stage,18000);
        }
        catch (InvalidOperationException)
        {
            var label=Expect(main,"mapStatus").Current.Name;
            var detail=Find(main,"mapStatusDetails");
            MixNote(work,"incomplete "+stage+" status="+label+" details="+(detail==null?"":detail.Current.Name));
            var area=MixRead(main,Path.Combine(work,stage+"-any.png"),null);
            MixNote(work,"geometry seen at timeout="+area);
            throw;
        }
        MixNote(work, stage+" physical chart="+chart);
        return chart;
    }
    private static void MixLayerCommand(IntPtr desktop,uint process,IntPtr main,string item)
    {
        ClickControl(main,ByName(main,"图层",ControlType.MenuItem));
        PopupCommand(desktop,process,main,item);
    }
    private static void MixTool(IntPtr main,string label)
    {
        var controls=AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants,Condition.TrueCondition);
        var button=controls.Cast<AutomationElement>().FirstOrDefault(item=>Visible(item)&&item.Current.IsEnabled &&
            (item.Current.ControlType==ControlType.Button || item.Current.ControlType==ControlType.CheckBox || item.Current.ControlType==ControlType.RadioButton) &&
            (item.Current.Name.StartsWith(label) || item.Current.HelpText.StartsWith(label)));
        if (button==null) button=ByName(main,label);
        Check(button!=null,"混合地图工具不可用："+label);
        ClickControl(main,button);
    }
    private static AutomationElement MixTree(IntPtr main,string tree,string entry)
    {
        return Expect(main,tree,entry,ControlType.TreeItem);
    }
    private static void MixAdd(IntPtr main,string group,string connection,string leaf,string layer)
    {
        ExpandArcNode(main,group);
        if (leaf!=null) ExpandArcNode(main,connection);
        if(connection=="四源 WMS")
        {
            Until(delegate
            {
                if(Visible(Find(main,"serviceBrowser",leaf,ControlType.TreeItem))) return true;
                var parent=Find(main,"serviceBrowser","Mixed WMS scope",ControlType.TreeItem);
                if(Visible(parent))
                {
                    Select(main,parent,"serviceBrowser");
                    Key(main,0x27);
                }
                return false;
            },"WMS 服务的可查询命名图层未展开");
        }
        Select(main,MixTree(main,"serviceBrowser",leaf??connection),"serviceBrowser");
        Key(main,13);
        MixTree(main,"mapLayers",layer);
    }
    private static void MixToggle(IntPtr main,string layer)
    {
        var entry=MixTree(main,"mapLayers",layer);
        Select(main,entry,"mapLayers");
        // 定位实际地图图层树的勾选列。Qt 代理可能暴露 TogglePattern 却未把请求转到模型的 CheckStateRole；
        // 本验收要观察真正的复选框交互，而不是把 UIA 方法返回当成状态改变。
        var tree=Expect(main,"mapLayers",null,ControlType.Tree).Current.BoundingRectangle;
        var bounds=entry.Current.BoundingRectangle;
        ClickAt(main,(int)tree.Left+9,(int)(bounds.Top+bounds.Height/2));
    }
    private static bool MixHasText(IntPtr main,string text)
    {
        var all=AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants,Condition.TrueCondition);
        foreach(AutomationElement item in all)
        {
            if(!Visible(item)) continue;
            if(item.Current.Name.Contains(text)) return true;
            string value=item.GetCurrentPropertyValue(ValuePattern.ValueProperty,true) as string;
            if(value!=null && value.Contains(text)) return true;
        }
        return false;
    }
    private static void MixPoint(IntPtr main,Rectangle box,double x,double y)
    {
        ClickAt(main,box.Left+(int)(box.Width*x),box.Top+(int)(box.Height*y));
    }
    private static void MixQuery(IntPtr main,string work,string layer,string route,string marker)
    {
        Select(main,MixTree(main,"mapLayers",layer),"mapLayers");
        MixTool(main,"识别要素");
        Rectangle chart=Rectangle.Empty;
        Until(delegate {chart=MixRead(main,null,null);return !chart.IsEmpty && Expect(main,"mapStatus").Current.Name.Contains("地图已完成");},"识别前没有当前已知地图");
        MixPoint(main,chart,.61,.46);
        Until(delegate {return CountJournalRoute(work,route)==1 && MixHasText(main,marker);},"当前图层点查没有收到指定来源标记："+marker,15000);
        MixNote(work,layer+" Identify -> "+marker);
    }
    private static IntPtr MixClientPoint(IntPtr main,int x,int y)
    {
        var point=new NativePoint{x=x,y=y};
        Check(ScreenToClient(main,ref point),"不能定位当前图像上的平移坐标");
        return new IntPtr((point.y<<16)|(point.x&65535));
    }
    private static void MixedCheckFourLayers(IntPtr main)
    {
        var tree = Expect(main, "mapLayers", null, ControlType.Tree);
        var rows = tree.FindAll(TreeScope.Descendants, new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.TreeItem))
                       .Cast<AutomationElement>().Where(item => Visible(item)).Select(item => item.Current.Name).ToArray();
        string[] sources = { "四源底图", "四源黄区", "四源绿区", "四源红带" };
        Check(rows.Length == 4 && sources.All(source => rows.Count(name => name == source) == 1), "四个原始图层没有一起保留在实际列表中");
    }

    private static void MixedCanvasTarget(IntPtr desktop, uint target, IntPtr main, string work)
    {
        var currentCrs = Expect(main, "currentMapCrs");
        Check(Visible(currentCrs) && currentCrs.Current.IsEnabled && currentCrs.Current.Name.Contains("3857"), "正式窗口状态栏没有初始 3857 画布入口");
        ClickControl(main, currentCrs);
        var dialog = ExpectDialog(desktop, target, "画布坐标系");
        var search = Expect(dialog, "crsSearch");
        object value;
        Check(search.TryGetCurrentPattern(ValuePattern.Pattern, out value), "原生 CRS 搜索没有输入能力");
        ((ValuePattern)value).SetValue("EPSG:4326");
        var table = Expect(dialog, "crsTable");
        AutomationElement entry = null;
        Until(delegate
        {
            entry = table.FindAll(TreeScope.Descendants, new PropertyCondition(AutomationElement.NameProperty, "4326"))
                         .Cast<AutomationElement>().FirstOrDefault(item => Visible(item));
            return entry != null;
        }, "中央表中没有搜到 EPSG:4326", 16000);
        ClickControl(dialog, entry);
        AutomationElement confirm = null;
        Until(delegate
        {
            confirm = ByName(dialog, "确定", ControlType.Button);
            return Visible(confirm) && confirm.Current.IsEnabled;
        }, "新坐标系未获得可用的应用动作");
        ClickControl(dialog, confirm);
        Until(delegate
        {
            return FindWindowTitled(desktop, target, "画布坐标系") == IntPtr.Zero && Expect(main, "mapStatus").Current.Name.Contains("EPSG:4326");
        }, "切换后工作台没有公布 EPSG:4326", 20000);
        MixNote(work, "在真实画布坐标系目录按标识选择并应用 EPSG:4326");
    }

    private static void ObserveMixedCrs(IntPtr desktop, uint target, IntPtr main, string work)
    {
        int[] blue = {MixBlue,MixBlue,MixBlue,MixBlue,MixBlue}, two = {MixBlue,MixYellow,MixBlue,MixYellow,MixBlue},
              three = {MixBlue,MixYellow,MixGreen,MixYellow,MixGreen}, original = {MixBlue,MixYellow,MixGreen,MixRed,MixRed},
              fresh = {MixBlue,MixYellow,MixGreen,MixOrange,MixOrange};
        MixAdd(main,"XYZ","四源底图",null,"四源底图");
        MixWaitFrame(main,work,"01-crs-xyz",blue);
        MixAdd(main,"WMS/WMTS","四源 WMTS","四源黄区","四源黄区");
        MixWaitFrame(main,work,"02-crs-wmts",two);
        MixAdd(main,"ArcGIS REST","四源 ArcGIS","整张地图","四源绿区");
        MixWaitFrame(main,work,"03-crs-arc",three);
        MixAdd(main,"WMS/WMTS","四源 WMS","四源红带","四源红带");
        MixWaitFrame(main,work,"04-3857",original);
        MixedCheckFourLayers(main);
        Check(Expect(main,"mapStatus").Current.Name.Contains("EPSG:3857"), "四源初始画布并非 EPSG:3857");
        MixedCanvasTarget(desktop,target,main,work);
        MixWaitFrame(main,work,"05-4326",original);
        Check(CountJournalRoute(work,"/mixed-crs-fixture/wms-map") == 2, "切换目标坐标系没有得到本代新图");
        MixedCheckFourLayers(main);
        MixTool(main,"刷新地图");
        MixWaitFrame(main,work,"06-4326-refresh",fresh);
        MixedCheckFourLayers(main);
        Check(Expect(main,"mapStatus").Current.Name.Contains("EPSG:4326") && CountJournalRoute(work,"/mixed-crs-fixture/wms-map") == 3, "刷新未保持 EPSG:4326 或没有重新读取来源");
        File.WriteAllText(Path.Combine(work,"mixed-crs-ui.json"),"{\"initial\":\"EPSG:3857\",\"switched\":\"EPSG:4326\",\"refreshed\":\"EPSG:4326\",\"visibleLayers\":4,\"sampleCountPerChart\":5}");
    }

    private static void ObserveMixedServices(IntPtr desktop,uint target,IntPtr main,string work)
    {
        int[] blue={MixBlue,MixBlue,MixBlue,MixBlue,MixBlue},two={MixBlue,MixYellow,MixBlue,MixYellow,MixBlue},
              withoutWms={MixBlue,MixYellow,MixGreen,MixYellow,MixGreen},initial={MixBlue,MixYellow,MixGreen,MixRed,MixRed},
              underArc={MixBlue,MixYellow,MixGreen,MixRed,MixGreen},updated={MixBlue,MixYellow,MixGreen,MixOrange,MixOrange};
        MixAdd(main,"XYZ","四源底图",null,"四源底图");
        MixWaitFrame(main,work,"01-xyz",blue);
        MixAdd(main,"WMS/WMTS","四源 WMTS","四源黄区","四源黄区");
        MixWaitFrame(main,work,"02-wmts",two);
        MixAdd(main,"ArcGIS REST","四源 ArcGIS","整张地图","四源绿区");
        MixWaitFrame(main,work,"03-arc",withoutWms);
        MixAdd(main,"WMS/WMTS","四源 WMS","四源红带","四源红带");
        MixWaitFrame(main,work,"04-four",initial);
        MixToggle(main,"四源红带");
        MixWaitFrame(main,work,"05-hidden",withoutWms);
        MixToggle(main,"四源红带");
        MixWaitFrame(main,work,"06-visible",initial);
        Select(main,MixTree(main,"mapLayers","四源红带"),"mapLayers");
        MixLayerCommand(desktop,target,main,"下移图层");
        MixWaitFrame(main,work,"07-sorted",underArc);
        Select(main,MixTree(main,"mapLayers","四源红带"),"mapLayers");
        MixLayerCommand(desktop,target,main,"上移图层");
        MixWaitFrame(main,work,"08-restored-order",initial);
        // “当前图层”分别查询，避免面板第一次只自动展开一个来源就误报后两个也已核验。
        MixQuery(main,work,"四源红带",MixRoot+"/wms-info","MIX_WMS");
        MixQuery(main,work,"四源黄区",MixRoot+"/wmts-info","MIX_WMTS");
        MixQuery(main,work,"四源绿区",MixArc+"/identify","MIX_ARCGIS");
        Select(main,MixTree(main,"mapLayers","四源底图"),"mapLayers");
        MixTool(main,"识别要素");
        var chart=MixWaitFrame(main,work,"09-before-xyz-pick",initial);
        MixPoint(main,chart,.61,.46);
        Until(delegate {return MixHasText(main,"没有可查询")||MixHasText(main,"未提供可查询")||MixHasText(main,"不支持识别")||MixHasText(main,"不可查询");},"XYZ 没有明确的不可查询结果",7000);
        Check(CountJournalRoute(work,MixRoot+"/wms-info")==1 && CountJournalRoute(work,MixRoot+"/wmts-info")==1 && CountJournalRoute(work,MixArc+"/identify")==1,"纯 XYZ 选择意外发出了其他服务的请求");
        MixNote(work,"XYZ current-layer click rejected locally; query counts stayed unchanged");
        MixTool(main,"放大");
        var before=MixWaitFrame(main,work,"10-before-zoom",initial);
        int mapReads=CountJournalRoute(work,MixRoot+"/wms-map");
        int beforeZoom=mapReads;
        MixPoint(main,before,.5,.5);
        Until(delegate {return CountJournalRoute(work,MixRoot+"/wms-map")>mapReads && Expect(main,"mapStatus").Current.Name.Contains("地图已完成");},"放大未生成新的地图请求");
        int afterZoom=CountJournalRoute(work,MixRoot+"/wms-map");
        MixRead(main,Path.Combine(work,"11-zoom.png"),null);
        MixTool(main,"平移");
        var canvas=Expect(main,"mapArea",null,ControlType.Group).Current.BoundingRectangle;
        int x=(int)(canvas.Left+canvas.Width*.48), y=(int)(canvas.Top+canvas.Height*.50);
        var start=MixClientPoint(main,x,y);
        var end=MixClientPoint(main,x+49,y+21);
        mapReads=CountJournalRoute(work,MixRoot+"/wms-map");
        int beforePan=mapReads;
        PostMessage(main,0x200,IntPtr.Zero,start); PostMessage(main,0x201,new IntPtr(1),start);
        Thread.Sleep(80); PostMessage(main,0x200,new IntPtr(1),end); Thread.Sleep(100); PostMessage(main,0x202,IntPtr.Zero,end);
        Until(delegate {return CountJournalRoute(work,MixRoot+"/wms-map")>mapReads && Expect(main,"mapStatus").Current.Name.Contains("地图已完成");},"平移未生成新视野");
        int afterPan=CountJournalRoute(work,MixRoot+"/wms-map");
        File.WriteAllText(Path.Combine(work,"mixed-navigation-ordinals.txt"),beforeZoom+","+afterZoom+","+beforePan+","+afterPan);
        MixRead(main,Path.Combine(work,"12-pan.png"),null);
        // 回到只有已知共同范围的“全部范围”，之后才能对临时故障与恢复重复使用同一取样位置。
        MixTool(main,"全图范围");
        MixWaitFrame(main,work,"13-full",initial);
        mapReads=CountJournalRoute(work,MixRoot+"/wms-map");
        File.WriteAllText(Path.Combine(work,"mixed-refresh.flag"),"new generation");
        MixTool(main,"刷新地图");
        MixWaitFrame(main,work,"14-refresh",updated);
        Check(CountJournalRoute(work,MixRoot+"/wms-map")>mapReads,"刷新没有新物理请求");
        File.WriteAllText(Path.Combine(work,"mixed-fail-once.flag"),"once, no replay");
        MixTool(main,"刷新地图");
        MixWaitFrame(main,work,"15-partial",withoutWms,true);
        Check(File.Exists(Path.Combine(work,"mixed-failure-served.txt")),"没有服务端故障回执");
        var retry=Expect(main,"mapRetry");
        Check(Visible(retry) && retry.Current.IsEnabled,"失败后没有可执行的重试动作");
        ClickControl(main,retry);
        MixWaitFrame(main,work,"16-recovered",updated);
        File.WriteAllText(Path.Combine(work,"mixed-ui.json"),"{\"allLayers\":true,\"visibility\":true,\"order\":true,\"identify\":true,\"xyzNoIdentify\":true,\"zoom\":true,\"pan\":true,\"freshPixels\":true,\"partial\":true,\"retry\":true}");
    }
}
