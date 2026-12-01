// 在本次专用桌面通过服务浏览树和参数对话框选择 WMTS；不观测其它程序或内部引擎。
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows.Automation;

internal static partial class NativeRasterObserver
{
    private static void WmtsTemplateMark(string work,string stage)
    {
        using(var stream=new FileStream(Path.Combine(work,"requests.jsonl"),FileMode.Open,FileAccess.Read,FileShare.ReadWrite))
        using(var reader=new StreamReader(stream))
        {
            int count=0;
            while(reader.ReadLine()!=null) count++;
            File.AppendAllText(Path.Combine(work,"wmts-template-boundaries.txt"),stage+"="+count+Environment.NewLine);
        }
    }
    private static AutomationElement WmtsTemplateLeaf(IntPtr main,string connection)
    {
        ExpandArcNode(main,connection);
        // Qt 可能将可见行作为同级 UIA 项暴露。按指定连接行与下一条连接行形成的屏幕区间识别其真正子图层，
        // 不要求关闭其它连接，也不会把已加载图层树里的同名项误作服务目录。
        AutomationElement result=null;
        Until(delegate
        {
            var parent=Expect(main,"serviceBrowser",connection,ControlType.TreeItem);
            var other=Find(main,"serviceBrowser",connection=="模板双绑定"?"模板仅 REST":"模板双绑定",ControlType.TreeItem);
            double top=parent.Current.BoundingRectangle.Bottom;
            double bottom=Visible(other) && other.Current.BoundingRectangle.Top>=top?other.Current.BoundingRectangle.Top:double.PositiveInfinity;
            var rows=AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants,new AndCondition(new PropertyCondition(AutomationElement.ControlTypeProperty,ControlType.TreeItem),
                                                                                                        new PropertyCondition(AutomationElement.NameProperty,"模板地图")));
            result=rows.Cast<AutomationElement>().Where(item=>Visible(item) && item.Current.AutomationId.EndsWith("serviceBrowser") && item.Current.BoundingRectangle.Top>=top-1 &&
                        item.Current.BoundingRectangle.Top<bottom-1).OrderBy(item=>item.Current.BoundingRectangle.Top).FirstOrDefault();
            return result!=null;
        },"没有找到当前连接行下的 WMTS 图层："+connection);
        return result;
    }
    private static void WmtsTemplateFrame(IntPtr main,string work,string stage,int red,int green,int blue)
    {
        Until(delegate
        {
            string text=Expect(main,"mapStatus").Current.Name;
            if (!text.Contains("地图已完成") || text.Contains("旧图")) return false;
            var area=Expect(main,"mapArea",null,ControlType.Group).Current.BoundingRectangle;
            NativeRect bounds;
            Check(GetWindowRect(main,out bounds),"未取得 WMTS 模板窗口边界");
            using(var bitmap=new Bitmap(bounds.right-bounds.left,bounds.bottom-bounds.top))
            using(var graphics=Graphics.FromImage(bitmap))
            {
                var context=graphics.GetHdc();
                try { Check(PrintWindow(main,context,2),"未读取本次 WMTS 模板窗口"); }
                finally { graphics.ReleaseHdc(context); }
                int y=(int)(area.Top+area.Height*.53)-bounds.top;
                var a=bitmap.GetPixel((int)(area.Left+area.Width*.43)-bounds.left,y);
                var b=bitmap.GetPixel((int)(area.Left+area.Width*.61)-bounds.left,y);
                if (a.R!=red || a.G!=green || a.B!=blue || a!=b) return false;
                bitmap.Save(Path.Combine(work,"wmts-template-"+stage+".png"),ImageFormat.Png);
                File.AppendAllText(Path.Combine(work,"wmts-template-screen.txt"),stage+"="+a.R+","+a.G+","+a.B+Environment.NewLine);
                return true;
            }
        },"未看见所选 WMTS 模板物理图色："+stage,14000);
        WmtsTemplateMark(work,stage);
    }
    private static string WmtsTemplateValue(AutomationElement combo)
    {
        string text=combo.GetCurrentPropertyValue(ValuePattern.ValueProperty,true) as string;
        if (!String.IsNullOrEmpty(text)) return text;
        object pattern;
        if (combo.TryGetCurrentPattern(SelectionPattern.Pattern,out pattern))
        {
            var items=((SelectionPattern)pattern).Current.GetSelection();
            if (items.Length>0) return items[0].Current.Name;
        }
        return "";
    }
    private static void WmtsTemplatePick(IntPtr desktop,uint target,IntPtr dialog,string name,bool last,string work)
    {
        var combo=Expect(dialog,name,null,ControlType.ComboBox);
        string role=name=="wmtsTileTemplate"?"Tile":"FeatureInfo";
        // 直接点专用弹出列表中的真实可见选项。非输入桌面上的 SetFocus() 成功不代表键盘消息会改变 Qt 组合框。
        ClickControl(dialog,combo);
        AutomationElement selected=null;
        IntPtr popup=IntPtr.Zero;
        Until(delegate
        {
            foreach(var window in Windows(desktop,target))
            {
                var root=AutomationElement.FromHandle(window);
                var items=root.FindAll(TreeScope.Descendants,Condition.TrueCondition).Cast<AutomationElement>()
                    .Where(item=>Visible(item) && item.Current.Name.StartsWith("REST · "+role+" #") && (item.Current.ControlType==ControlType.ListItem || item.Current.ControlType==ControlType.DataItem || item.Current.ControlType==ControlType.MenuItem))
                    .OrderBy(item=>item.Current.BoundingRectangle.Top).ToArray();
                if (items.Length>=2)
                {
                    popup=window;
                    selected=last?items[items.Length-1]:items[0];
                    return true;
                }
            }
            return false;
        },"WMTS 模板组合框未展开对应的原生列表："+role,7000);
        string label=selected.Current.Name;
        ClickControl(popup,selected);
        Until(delegate { return WmtsTemplateValue(combo)==label; },"原生列表点击没有改变已选模板："+label,6500);
        File.AppendAllText(Path.Combine(work,"wmts-template-ui.txt"),name+"="+WmtsTemplateValue(combo)+Environment.NewLine);
    }
    private static void ObserveWmtsTemplates(IntPtr desktop,uint target,IntPtr main,string work)
    {
        ExpandArcNode(main,"WMS/WMTS");
        var both=WmtsTemplateLeaf(main,"模板双绑定");
        Select(main,both,"serviceBrowser");
        Key(main,13);
        WmtsTemplateFrame(main,work,"automatic",20,110,55);
        // 高级参数中瓦片选择 REST B，点查另选 REST A；当前加载实例不替换、不重连。
        Select(main,both,"serviceBrowser");
        ClickControl(main,ByName(main,"图层",ControlType.MenuItem));
        PopupCommand(desktop,target,main,"选择参数并添加…");
        var advanced=ExpectDialog(desktop,target,"添加 WMTS 图层");
        WmtsTemplatePick(desktop,target,advanced,"wmtsTileTemplate",true,work);
        WmtsTemplatePick(desktop,target,advanced,"wmtsInfoTemplate0",false,work);
        ClickControl(advanced,ByName(advanced,"添加到地图",ControlType.Button));
        WmtsTemplateFrame(main,work,"explicit-rest",35,80,195);
        // 当前地图同时有两实例，明确选顶层命中，不依赖浏览树/图层树同名行的选择。
        ClickControl(main,ByName(main,"视图",ControlType.MenuItem));
        PopupCommand(desktop,target,main,"识别模式");
        PopupCommand(desktop,target,main,"自上而下，首个命中即停");
        MixTool(main,"识别要素");
        var area=Expect(main,"mapArea",null,ControlType.Group).Current.BoundingRectangle;
        ClickAt(main,(int)(area.Left+area.Width*.52),(int)(area.Top+area.Height*.46));
        Until(delegate { return MixHasText(main,"info-a"); },"点查未读取独立选择的 REST A");
        WmtsTemplateMark(work,"info-a");

        var treeRows=AutomationElement.FromHandle(main).FindAll(TreeScope.Descendants,new PropertyCondition(AutomationElement.ControlTypeProperty,ControlType.TreeItem)).Cast<AutomationElement>();
        File.AppendAllText(Path.Combine(work,"wmts-template-ui.txt"),"available="+String.Join(";",treeRows.Where(row=>Visible(row)).Select(row=>row.Current.Name).ToArray())+Environment.NewLine);
        var rest=WmtsTemplateLeaf(main,"模板仅 REST");
        Select(main,rest,"serviceBrowser");
        Key(main,13);
        var required=ExpectDialog(desktop,target,"添加 WMTS 图层");
        var add=ByName(required,"添加到地图",ControlType.Button);
        Check(Visible(add) && !add.Current.IsEnabled,"未选瓦片时不应擅自用第一项");
        WmtsTemplateMark(work,"ambiguity");
        WmtsTemplatePick(desktop,target,required,"wmtsTileTemplate",false,work);
        Until(delegate { return add.Current.IsEnabled; },"未选可选点查不应阻止添加瓦片");
        ClickControl(required,add);
        WmtsTemplateFrame(main,work,"only-rest",190,40,70);
    }
}
